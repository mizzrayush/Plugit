#include <catch2/catch_test_macros.hpp>
#include "plugit/core/dsp/SpectralFft.h"
#include "plugit/core/dsp/GranularEngine.h"
#include "plugit/core/dsp/MultibandOtt.h"
#include "plugit/core/dsp/WavLoader.h"
#include "plugit/core/dsp/ScalaTuning.h"
#include "plugit/core/NodeProcessor.h"
#include "plugit/export/ExportValidator.h"
#include "plugit/export/ManifestCodegen.h"
#include "plugit/model/PatchDocument.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/SelectiveNodes.h"
#include <array>
#include <cmath>
#include <complex>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <vector>

using namespace plugit::core;
using namespace plugit::core::dsp;
using namespace plugit::model;
using namespace plugit::nodes;
using namespace plugit::exporter;

namespace {

std::vector<uint8_t> makeTestWavBytes(uint16_t audioFormat, uint16_t channels, uint32_t sampleRate, uint16_t bitsPerSample, size_t frames)
{
    const uint32_t bytesPerSmp = bitsPerSample / 8;
    const uint32_t dataSize = static_cast<uint32_t>(frames * channels * bytesPerSmp);
    const uint32_t riffSize = 36 + dataSize;

    std::vector<uint8_t> bytes;
    bytes.reserve(44 + dataSize);
    auto pushTag = [&](const char* tag) {
        bytes.insert(bytes.end(), tag, tag + 4);
    };
    auto pushU16 = [&](uint16_t v) {
        bytes.push_back(static_cast<uint8_t>(v & 0xFF));
        bytes.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
    };
    auto pushU32 = [&](uint32_t v) {
        bytes.push_back(static_cast<uint8_t>(v & 0xFF));
        bytes.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
        bytes.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
        bytes.push_back(static_cast<uint8_t>((v >> 24) & 0xFF));
    };

    pushTag("RIFF");
    pushU32(riffSize);
    pushTag("WAVE");
    pushTag("fmt ");
    pushU32(16);
    pushU16(audioFormat);
    pushU16(channels);
    pushU32(sampleRate);
    pushU32(sampleRate * channels * bytesPerSmp);
    pushU16(static_cast<uint16_t>(channels * bytesPerSmp));
    pushU16(bitsPerSample);
    pushTag("data");
    pushU32(dataSize);

    constexpr double kTwoPi = 6.28318530717958647692;
    for (size_t i = 0; i < frames; ++i) {
        const float sL = static_cast<float>(0.5 * std::sin(kTwoPi * 440.0 * static_cast<double>(i) / static_cast<double>(sampleRate)));
        const float sR = static_cast<float>(0.25 * std::cos(kTwoPi * 220.0 * static_cast<double>(i) / static_cast<double>(sampleRate)));
        for (uint16_t ch = 0; ch < channels; ++ch) {
            const float val = (ch == 0) ? sL : sR;
            if (audioFormat == 3 && bitsPerSample == 32) {
                uint8_t raw[4];
                std::memcpy(raw, &val, 4);
                bytes.insert(bytes.end(), raw, raw + 4);
            } else {
                const int16_t pcm = static_cast<int16_t>(std::clamp(val, -1.0f, 1.0f) * 32767.0f);
                pushU16(static_cast<uint16_t>(pcm));
            }
        }
    }
    return bytes;
}

} // namespace

TEST_CASE("SpectralFftEngine achieves FFT->IFFT unity reconstruction and OLA streaming", "[phase4d][dsp][spectral]")
{
    SpectralFftEngine fft;
    fft.prepare(48000.0, 512);

    std::array<std::complex<float>, 512> buf{};
    std::array<float, 512> orig{};
    for (size_t i = 0; i < 512; ++i) {
        const float v = 0.6f * std::sin(0.13f * static_cast<float>(i)) + 0.3f * std::cos(0.41f * static_cast<float>(i));
        orig[i] = v;
        buf[i] = {v, 0.0f};
    }

    fft.computeFft(buf, false);
    fft.computeFft(buf, true);

    float maxErr = 0.0f;
    for (size_t i = 0; i < 512; ++i) {
        const float inv = buf[i].real();
        maxErr = std::max(maxErr, std::abs(inv - orig[i]));
    }
    REQUIRE(maxErr < 1.0e-4f);

    double energy = 0.0;
    for (int i = 0; i < 2048; ++i) {
        const float x = 0.5f * std::sin(0.05f * static_cast<float>(i));
        const float y = fft.processSample(x, 0.0f, [](std::span<std::complex<float>>, std::span<std::complex<float>>, size_t, double) {});
        REQUIRE(std::isfinite(y));
        if (i >= 512)
            energy += static_cast<double>(y) * static_cast<double>(y);
    }
    REQUIRE(energy > 5.0);
}

TEST_CASE("GranularCloudEngine and MultibandOttEngine produce stable stereo signal", "[phase4d][dsp]")
{
    GranularCloudEngine gran;
    gran.prepare(48000.0, 1.5);

    double granRms = 0.0;
    for (int i = 0; i < 4096; ++i) {
        const float in = 0.4f * std::sin(0.04f * static_cast<float>(i));
        float outL = 0.0f, outR = 0.0f;
        gran.processSample(in, in, 0.25f, 0.08f, 35.0f, 0.0f, 0.5f, false, outL, outR);
        REQUIRE(std::isfinite(outL));
        REQUIRE(std::isfinite(outR));
        granRms += static_cast<double>(outL * outL + outR * outR);
    }
    REQUIRE(std::sqrt(granRms / 8192.0) > 0.01);

    MultibandOttEngine ott;
    ott.prepare(48000.0);
    double ottRms = 0.0;
    for (int i = 0; i < 4096; ++i) {
        const float s = 0.35f * std::sin(0.02f * static_cast<float>(i)) + 0.15f * std::sin(0.45f * static_cast<float>(i));
        float outL = 0.0f, outR = 0.0f;
        ott.processSample(s, s, 0.8f, 1.0f, 1.0f, 1.0f, 1.0f, outL, outR);
        REQUIRE(std::isfinite(outL));
        REQUIRE(std::isfinite(outR));
        ottRms += static_cast<double>(outL * outL + outR * outR);
    }
    REQUIRE(std::sqrt(ottRms / 8192.0) > 0.05);
}

TEST_CASE("WavLoader decodes 16-bit PCM and 32-bit float RIFF WAV buffers accurately", "[phase4d][dsp][wav]")
{
    const auto wav16 = makeTestWavBytes(1, 2, 48000, 16, 256);
    const auto dec16 = WavLoader::decodeFromMemory(wav16);
    REQUIRE(dec16.valid);
    REQUIRE(dec16.sampleRate == 48000);
    REQUIRE(dec16.numChannels == 2);
    REQUIRE(dec16.left.size() == 256);
    REQUIRE(dec16.right.size() == 256);
    REQUIRE(std::abs(dec16.right[0] - 0.25f) < 1.0e-3f);

    const auto wavF32 = makeTestWavBytes(3, 1, 44100, 32, 128);
    const auto decF32 = WavLoader::decodeFromMemory(wavF32);
    REQUIRE(decF32.valid);
    REQUIRE(decF32.sampleRate == 44100);
    REQUIRE(decF32.numChannels == 1);
    REQUIRE(decF32.left.size() == 128);
    REQUIRE(std::abs(decF32.left[0]) < 1.0e-5f);
}

TEST_CASE("ScalaTuningTable parses custom 19-EDO .scl and quantizes pitch CV", "[phase4d][dsp][scala]")
{
    std::string scl19 = "! 19edo.scl\n19-Tone Equal Temperament\n19\n";
    for (int i = 1; i <= 19; ++i) {
        const double cents = (1200.0 * static_cast<double>(i)) / 19.0;
        scl19 += std::to_string(cents) + "\n";
    }

    const auto table = ScalaTuningTable::parseScl(scl19);
    REQUIRE(table.name == "19-Tone Equal Temperament");
    REQUIRE(table.ratioSemitones.size() == 19);
    REQUIRE(std::abs(table.periodSemitones - 12.0) < 0.01);

    // Step 1 in 19-EDO is 12/19 semitones = (12/19)/12 = 1/19 V/Oct
    const double targetCv = 1.0 / 19.0;
    const double quantized = table.quantizePitchCv(targetCv + 0.005, 60);
    REQUIRE(std::abs(quantized - targetCv) < 1.0e-4);

    // Octave stays invariant at 1.0 V
    REQUIRE(std::abs(table.quantizePitchCv(1.0, 60) - 1.0) < 1.0e-4);
}

TEST_CASE("Selective Direct Export links Phase 4D Advanced, Primitive, and Datit Library nodes", "[phase4d][export]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    PatchDocument doc;
    const auto oscId = doc.addNode(reg, "osc.basic", 0.0f, 0.0f);
    const auto diodeId = doc.addNode(reg, "datit.diode_ladder", 100.0f, 0.0f);
    const auto ottId = doc.addNode(reg, "fx.ott_multiband", 200.0f, 0.0f);
    const auto powId = doc.addNode(reg, "math.pow", 200.0f, 120.0f);
    const auto outId = doc.addNode(reg, "core.audio_out", 350.0f, 0.0f);

    doc.addCable(SignalType::Audio, oscId, 0, diodeId, 0);
    doc.addCable(SignalType::Audio, diodeId, 0, ottId, 0);
    doc.addCable(SignalType::Audio, ottId, 0, outId, 0);
    doc.addCable(SignalType::Audio, ottId, 1, outId, 1);
    doc.setName("Phase4DExportTest");
    doc.exportConfig().pluginName = "Phase4DExportTest";
    doc.exportConfig().pluginCode = "P4DX";
    doc.exportConfig().manufacturerCode = "Plgt";
    doc.exportConfig().isSynth = true;
    (void)powId;

    const auto tmpRoot = std::filesystem::temp_directory_path() / "plugit_phase4d_codegen_test";
    std::filesystem::remove_all(tmpRoot);

    ExportRequest req;
    req.outputDir = tmpRoot;
    req.sdkRootDir = "D:/MyApps/Plugit";
    req.formats = {ExportFormat::VST3};

    const auto report = ExportValidator::validate(doc, req);
    REQUIRE(report.valid);
    REQUIRE(report.usedNodeTypeIds.contains("datit.diode_ladder"));
    REQUIRE(report.usedNodeTypeIds.contains("fx.ott_multiband"));
    REQUIRE(report.usedNodeTypeIds.contains("math.pow"));

    const auto gen = ManifestCodegen::generate(doc, report, req);
    REQUIRE(gen.success);

    std::ifstream regFile(gen.nodesRegisterPath);
    const std::string regText((std::istreambuf_iterator<char>(regFile)), std::istreambuf_iterator<char>());
    REQUIRE(regText.find("register_datit_diode_ladder(registry);") != std::string::npos);
    REQUIRE(regText.find("register_fx_ott_multiband(registry);") != std::string::npos);
    REQUIRE(regText.find("register_math_pow(registry);") != std::string::npos);
    REQUIRE(regText.find("register_fx_spectral_freeze") == std::string::npos);

    std::error_code ec;
    std::filesystem::remove_all(tmpRoot, ec);
}
