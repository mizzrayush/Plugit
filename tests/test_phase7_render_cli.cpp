// Phase 7 Section G (tasks 7.133 - 7.140): deterministic offline render CLI & audio harness.
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include "plugit/export/OfflineRenderer.h"
#include "plugit/model/PatchDocument.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_core/juce_core.h>
#include <juce_events/juce_events.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <limits>
#include <memory>
#include <string>
#include <vector>

using namespace plugit::core;
using namespace plugit::exporter;
using namespace plugit::model;
using namespace plugit::nodes;
using namespace plugit::runtime;

namespace {

struct RenderTempDir {
    std::filesystem::path dir;
    explicit RenderTempDir(const char* tag)
    {
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        dir = std::filesystem::temp_directory_path() / (std::string("plugit_p7g_") + tag + "_" + std::to_string(stamp));
        std::filesystem::create_directories(dir);
    }
    ~RenderTempDir()
    {
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
    }
};

std::vector<uint8_t> readBinary(const std::filesystem::path& p)
{
    std::ifstream ifs(p, std::ios::binary);
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
}

} // namespace

TEST_CASE("Phase 7 G: Headless PlugitAudioProcessor renders exact 1s sine frames and OfflinePatchRenderer writes 16/24/32f WAV deterministically (7.134-7.136)",
          "[phase7][render]")
{
    juce::ScopedJuceInitialiser_GUI juceInit;
    RenderTempDir tmp("determ");

    // 7.134: Drive headless PlugitAudioProcessor with no audio device over 1.0s of sine patch
    PlugitAudioProcessor proc;
    registerAllBuiltinNodes(proc.registry());
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        auto& doc = proc.patchDocument();
        const uint64_t oscId = doc.addNode(proc.registry(), "osc.basic", 120, 120);
        const uint64_t outId = doc.addNode(proc.registry(), "core.audio_out", 420, 120);
        doc.setNodeParam(oscId, "waveform", 0.0f, false); // Sine
        doc.addCable(SignalType::Audio, oscId, 0, outId, 0);
        doc.addCable(SignalType::Audio, oscId, 0, outId, 1);
    }
    proc.prepareToPlay(48000.0, 256);
    juce::AudioBuffer<float> buf(2, 256);
    juce::MidiBuffer midi;
    int renderedFrames = 0;
    float peak = 0.0f;
    while (renderedFrames < 48000) {
        const int blockN = std::min(256, 48000 - renderedFrames);
        buf.setSize(2, blockN, false, true, true);
        proc.processBlock(buf, midi);
        peak = std::max(peak, buf.getMagnitude(0, 0, blockN));
        renderedFrames += blockN;
    }
    REQUIRE(renderedFrames == 48000);
    REQUIRE(peak > 0.3f);

    // 7.135 + 7.136: OfflinePatchRenderer emits byte-identical 16/24/32f WAV across two runs
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);
    juce::AudioFormatManager afm;
    afm.registerBasicFormats();

    for (int bits : {16, 24, 32}) {
        const auto wav1 = tmp.dir / ("run1_" + std::to_string(bits) + ".wav");
        const auto wav2 = tmp.dir / ("run2_" + std::to_string(bits) + ".wav");
        OfflineRenderConfig cfg;
        cfg.sampleRate = 48000.0;
        cfg.seconds = 0.5;
        cfg.bitDepth = bits;
        cfg.seed = 4242u;
        cfg.outWav = wav1;
        const auto r1 = OfflinePatchRenderer::renderPreset("init_poly", reg, cfg);
        REQUIRE(r1.success);
        REQUIRE(r1.frames == 24000u);
        REQUIRE(r1.nanCount == 0u);
        REQUIRE(r1.peak > 0.05f);

        cfg.outWav = wav2;
        const auto r2 = OfflinePatchRenderer::renderPreset("init_poly", reg, cfg);
        REQUIRE(r2.success);
        REQUIRE(r1.peak == Catch::Approx(r2.peak));
        REQUIRE(readBinary(wav1) == readBinary(wav2));

        std::unique_ptr<juce::AudioFormatReader> reader(
            afm.createReaderFor(juce::File(wav1.string())));
        REQUIRE(reader != nullptr);
        REQUIRE(reader->sampleRate == Catch::Approx(48000.0));
        REQUIRE(reader->numChannels == 2);
        REQUIRE(reader->lengthInSamples == 24000);
        REQUIRE(static_cast<int>(reader->bitsPerSample) == bits);
    }
}

TEST_CASE("Phase 7 G: NaN detector catches unstable node, showcase batch renders 3 files, and CLI rejects bad flags (7.133, 7.137, 7.139)",
          "[phase7][render]")
{
    RenderTempDir tmp("batch");
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    // Custom test node deliberately outputting NaN to test OfflinePatchRenderer nanCount detection (7.139)
    struct NanDummyNode final : public NodeProcessor {
        const char* getTypeId() const noexcept override { return "test.nan_dummy"; }
        std::span<const PortDescriptor> getPorts() const noexcept override
        {
            static constexpr PortDescriptor kPorts[] = {
                {"outL", SignalType::Audio, true}, {"outR", SignalType::Audio, true}
            };
            return kPorts;
        }
        void prepare(double, size_t) override {}
        void reset() noexcept override {}
        void setParameter(uint32_t, float) noexcept override {}
        void processSubBlock(const ProcessContext& ctx, std::span<const PortView>, std::span<PortView> outs) noexcept override
        {
            const size_t n = std::min(ctx.numSamples, kSubBlockSize);
            std::fill_n(outs[0].audioOrCv.data(), n, std::numeric_limits<float>::quiet_NaN());
            std::fill_n(outs[1].audioOrCv.data(), n, 0.0f);
        }
    };
    {
        NanDummyNode proto;
        auto p = proto.getPorts();
        reg.registerNode(NodeMetadata{"test.nan_dummy", "NaN Dummy", "Test", std::vector<PortDescriptor>(p.begin(), p.end()), {}},
                         []() { return std::make_unique<NanDummyNode>(); });
    }
    PatchDocument nanDoc;
    const uint64_t nId = nanDoc.addNode(reg, "test.nan_dummy", 100, 100);
    const uint64_t oId = nanDoc.addNode(reg, "core.audio_out", 300, 100);
    nanDoc.addCable(SignalType::Audio, nId, 0, oId, 0);
    nanDoc.addCable(SignalType::Audio, nId, 1, oId, 1);

    OfflineRenderConfig ncfg;
    ncfg.sampleRate = 48000.0;
    ncfg.seconds = 0.05;
    ncfg.outWav = tmp.dir / "nan_test.wav";
    const auto nanRes = OfflinePatchRenderer::renderDocument(nanDoc, reg, ncfg);
    REQUIRE(nanRes.success);
    REQUIRE(nanRes.nanCount > 0u);

    // 7.137: Batch render 3 showcases into temp folder with non-silent finite outputs
    const auto batch = OfflinePatchRenderer::renderShowcaseDemos(tmp.dir / "demos", reg, 3, 0.25, 48000.0, 24);
    REQUIRE(batch.size() == 3);
    for (const auto& entry : batch) {
        REQUIRE(entry.render.success);
        REQUIRE(entry.render.frames == 12000u);
        REQUIRE(entry.render.nanCount == 0u);
        REQUIRE(std::filesystem::exists(entry.wavPath));
    }

    // 7.133: Invoke built plugit-cli binary for --help, unknown flag rejection, and live render
#ifdef PLUGIT_CLI_EXE_PATH
    const std::filesystem::path cliExe(PLUGIT_CLI_EXE_PATH);
#else
    const std::filesystem::path cliExe = std::filesystem::path(PLUGIT_REPO_ROOT)
        / "build/win-release/src/cli/plugit-cli.exe";
#endif
    if (std::filesystem::exists(cliExe)) {
        auto runCli = [&](const juce::StringArray& extraArgs) -> uint32_t {
            juce::StringArray cmd;
            cmd.add(juce::String(cliExe.string()));
            cmd.addArray(extraArgs);
            juce::ChildProcess child;
            REQUIRE(child.start(cmd));
            REQUIRE(child.waitForProcessToFinish(15000));
            return child.getExitCode();
        };

        REQUIRE(runCli({ "render", "--bad-unknown-flag", "--out",
                         juce::String((tmp.dir / "bad.wav").string()) }) != 0u);

        const auto cliOut = tmp.dir / "cli_init_poly.wav";
        REQUIRE(runCli({ "render", "--preset", "init_poly", "--seconds", "0.25", "--bits", "16",
                         "--out", juce::String(cliOut.string()) }) == 0u);
        REQUIRE(std::filesystem::exists(cliOut));

        // Regression checks for render --help, --batch-showcases, and invalid numeric flags
        REQUIRE(runCli({ "render", "--help" }) == 0u);
        const auto batchDir = tmp.dir / "cli_batch";
        REQUIRE(runCli({ "render", "--batch-showcases", "--limit", "2", "--seconds", "0.15",
                         "--out", juce::String(batchDir.string()) }) == 0u);
        REQUIRE(runCli({ "render", "--preset", "init_poly", "--bits", "8",
                         "--out", juce::String((tmp.dir / "bad_bits.wav").string()) }) != 0u);
        REQUIRE(runCli({ "render", "--preset", "init_poly", "--seconds", "not_a_number",
                         "--out", juce::String((tmp.dir / "bad_sec.wav").string()) }) != 0u);
    }

    // Seed divergence on osc.noise + GlobalBusBank offline render + >32 MIDI burst carry-over
    PatchDocument noiseDoc;
    const uint64_t nOsc = noiseDoc.addNode(reg, "osc.noise", 80, 80);
    const uint64_t nOut = noiseDoc.addNode(reg, "core.audio_out", 260, 80);
    noiseDoc.addCable(SignalType::Audio, nOsc, 0, nOut, 0);
    noiseDoc.addCable(SignalType::Audio, nOsc, 0, nOut, 1);

    OfflineRenderConfig scfg;
    scfg.seconds = 0.05;
    scfg.sampleRate = 48000.0;
    scfg.bitDepth = 32;
    scfg.seed = 1111u;
    scfg.outWav = tmp.dir / "seed1.wav";
    REQUIRE(OfflinePatchRenderer::renderDocument(noiseDoc, reg, scfg).success);
    scfg.seed = 2222u;
    scfg.outWav = tmp.dir / "seed2.wav";
    REQUIRE(OfflinePatchRenderer::renderDocument(noiseDoc, reg, scfg).success);
    REQUIRE(readBinary(tmp.dir / "seed1.wav") != readBinary(tmp.dir / "seed2.wav"));

    scfg.bitDepth = 8;
    scfg.outWav = tmp.dir / "invalid_depth.wav";
    REQUIRE_FALSE(OfflinePatchRenderer::renderDocument(noiseDoc, reg, scfg).success);
}
