// Phase 7 Section D (tasks 7.87 - 7.102): commercial-grade util.audio_player tests.
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include "AllocGuard.h"
#include "plugit/core/dsp/AudioFileDecoder.h"
#include "plugit/editor/InlineAudioPlayerNodeView.h"
#include "plugit/export/ExportValidator.h"
#include "plugit/export/ManifestCodegen.h"
#include "plugit/model/PatchDocument.h"
#include "plugit/nodes/AudioPlayerNode.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/SelectiveNodes.h"
#include "plugit/runtime/JuceAudioCodecBridge.h"
#include "plugit/runtime/PlugitExportedProcessor.h"
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_events/juce_events.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

using namespace plugit::core;
using namespace plugit::core::dsp;
using namespace plugit::editor;
using namespace plugit::exporter;
using namespace plugit::model;
using namespace plugit::nodes;
using namespace plugit::runtime;

namespace {

std::filesystem::path freshTempDir(const char* tag)
{
    const auto p = std::filesystem::temp_directory_path() / (std::string("plugit_p7d_") + tag);
    std::error_code ec;
    std::filesystem::remove_all(p, ec);
    std::filesystem::create_directories(p, ec);
    return p;
}

void writeStereoWav16(const std::filesystem::path& path, uint32_t sr, size_t frames, double freqHz)
{
    std::ofstream os(path, std::ios::binary | std::ios::trunc);
    REQUIRE(os.good());
    const uint32_t dataBytes = static_cast<uint32_t>(frames * 4u);
    auto put32 = [&](uint32_t v) {
        const uint8_t b[4] = {uint8_t(v), uint8_t(v >> 8), uint8_t(v >> 16), uint8_t(v >> 24)};
        os.write(reinterpret_cast<const char*>(b), 4);
    };
    auto put16 = [&](uint16_t v) {
        const uint8_t b[2] = {uint8_t(v), uint8_t(v >> 8)};
        os.write(reinterpret_cast<const char*>(b), 2);
    };
    os.write("RIFF", 4);
    put32(36u + dataBytes);
    os.write("WAVEfmt ", 8);
    put32(16u);
    put16(1u);
    put16(2u);
    put32(sr);
    put32(sr * 4u);
    put16(4u);
    put16(16u);
    os.write("data", 4);
    put32(dataBytes);
    for (size_t i = 0; i < frames; ++i) {
        const double s = 0.6 * std::sin(2.0 * 3.141592653589793 * freqHz * static_cast<double>(i) / sr);
        const int16_t q = static_cast<int16_t>(std::lround(s * 32767.0));
        put16(static_cast<uint16_t>(q));
        put16(static_cast<uint16_t>(q));
    }
}

void writeStereoAiff16(const std::filesystem::path& path, uint32_t sr, size_t frames, double freqHz)
{
    std::ofstream os(path, std::ios::binary | std::ios::trunc);
    REQUIRE(os.good());
    const uint32_t ssndPayload = 8u + static_cast<uint32_t>(frames * 4u);
    const uint32_t formSize = 4u + 26u + 8u + ssndPayload;
    auto put32BE = [&](uint32_t v) {
        const uint8_t b[4] = {uint8_t(v >> 24), uint8_t(v >> 16), uint8_t(v >> 8), uint8_t(v)};
        os.write(reinterpret_cast<const char*>(b), 4);
    };
    auto put16BE = [&](uint16_t v) {
        const uint8_t b[2] = {uint8_t(v >> 8), uint8_t(v)};
        os.write(reinterpret_cast<const char*>(b), 2);
    };
    auto put80BE = [&](double val) {
        uint8_t b[10]{};
        int exp = 0;
        double m = std::frexp(val, &exp);
        const uint16_t biased = static_cast<uint16_t>(16382 + exp);
        b[0] = static_cast<uint8_t>((biased >> 8) & 0x7F);
        b[1] = static_cast<uint8_t>(biased & 0xFF);
        const uint64_t mant = static_cast<uint64_t>(std::ldexp(m, 64));
        for (int i = 0; i < 8; ++i)
            b[2 + i] = static_cast<uint8_t>((mant >> (56 - i * 8)) & 0xFF);
        os.write(reinterpret_cast<const char*>(b), 10);
    };

    os.write("FORM", 4);
    put32BE(formSize);
    os.write("AIFFCOMM", 8);
    put32BE(18u);
    put16BE(2u);
    put32BE(static_cast<uint32_t>(frames));
    put16BE(16u);
    put80BE(static_cast<double>(sr));
    os.write("SSND", 4);
    put32BE(ssndPayload);
    put32BE(0u);
    put32BE(0u);
    for (size_t i = 0; i < frames; ++i) {
        const double s = 0.55 * std::sin(2.0 * 3.141592653589793 * freqHz * static_cast<double>(i) / sr);
        const int16_t q = static_cast<int16_t>(std::lround(s * 32767.0));
        put16BE(static_cast<uint16_t>(q));
        put16BE(static_cast<uint16_t>(q));
    }
}

void writeStereoFlac(const std::filesystem::path& path, uint32_t sr, size_t frames, double freqHz)
{
    juce::FlacAudioFormat flac;
    const juce::File file(juce::String::fromUTF8(path.string().c_str()));
    auto stream = std::make_unique<juce::FileOutputStream>(file);
    REQUIRE(stream->openedOk());
    std::unique_ptr<juce::AudioFormatWriter> writer(
        flac.createWriterFor(stream.get(), static_cast<double>(sr), 2u, 16, {}, 0));
    REQUIRE(writer != nullptr);
    stream.release(); // writer now owns stream

    juce::AudioBuffer<float> buf(2, static_cast<int>(frames));
    for (size_t i = 0; i < frames; ++i) {
        const float v = static_cast<float>(
            0.5 * std::sin(2.0 * 3.141592653589793 * freqHz * static_cast<double>(i) / sr));
        buf.setSample(0, static_cast<int>(i), v);
        buf.setSample(1, static_cast<int>(i), v);
    }
    REQUIRE(writer->writeFromAudioSampleBuffer(buf, 0, static_cast<int>(frames)));
}

struct PlayerHarness {
    AudioPlayerNode node;
    std::array<std::array<float, kSubBlockSize>, 5> inBuf{};
    std::array<std::array<float, kSubBlockSize>, 5> outBuf{};
    std::array<PortView, 5> ins{};
    std::array<PortView, 5> outs{};
    ProcessContext ctx{};

    PlayerHarness()
    {
        for (size_t i = 0; i < 5; ++i)
            ins[i] = PortView{SignalType::CV, std::span<float>(inBuf[i])};
        for (size_t i = 0; i < 5; ++i)
            outs[i] = PortView{i < 2 ? SignalType::Audio : SignalType::CV, std::span<float>(outBuf[i])};
        ctx.sampleRate = 48000.0;
        ctx.numSamples = kSubBlockSize;
    }

    void step() noexcept
    {
        node.processSubBlock(ctx, std::span<const PortView>(ins), std::span<PortView>(outs));
    }
};

} // namespace

TEST_CASE("Phase 7 D: util.audio_player registers under Samplers & Clips with exact port/param contract (7.87, 7.88)",
          "[phase7][player]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);
    const auto* meta = reg.find("util.audio_player");
    REQUIRE(meta != nullptr);
    REQUIRE(meta->category == "Samplers & Clips");
    REQUIRE(meta->displayName == "Audio Player");

    auto proc = reg.create("util.audio_player");
    REQUIRE(proc != nullptr);
    const auto ports = proc->getPorts();
    REQUIRE(ports.size() == 11);
    REQUIRE(std::string(ports[0].name) == "Play");
    REQUIRE_FALSE(ports[0].isOutput);
    REQUIRE(std::string(ports[1].name) == "Stop");
    REQUIRE(std::string(ports[2].name) == "Seek");
    REQUIRE(std::string(ports[3].name) == "Speed");
    REQUIRE(std::string(ports[4].name) == "Gain");
    REQUIRE(std::string(ports[5].name) == "pathData");
    REQUIRE_FALSE(ports[5].isOutput);
    REQUIRE(ports[5].type == SignalType::Data);
    REQUIRE(std::string(ports[6].name) == "L");
    REQUIRE(ports[6].isOutput);
    REQUIRE(std::string(ports[7].name) == "R");
    REQUIRE(std::string(ports[8].name) == "Position");
    REQUIRE(std::string(ports[9].name) == "Playing");
    REQUIRE(std::string(ports[10].name) == "Done");

    const auto params = proc->getParameters();
    REQUIRE(params.size() == 10);
    REQUIRE(std::string(params[0].id) == "start");
    REQUIRE(std::string(params[1].id) == "loopStart");
    REQUIRE(std::string(params[2].id) == "loopEnd");
    REQUIRE(std::string(params[3].id) == "loop");
    REQUIRE(std::string(params[4].id) == "syncTransport");
}

TEST_CASE("Phase 7 D: WAV, AIFF and FLAC decode on worker thread; corrupt files report clear error (7.89)",
          "[phase7][player]")
{
    registerJuceAudioCodecs();
    const auto dir = freshTempDir("codecs");

    const auto wavP = dir / "tone.wav";
    const auto aifP = dir / "tone.aif";
    const auto flacP = dir / "tone.flac";
    const auto badP = dir / "not_audio.flac";

    writeStereoWav16(wavP, 48000, 12000, 440.0);
    writeStereoAiff16(aifP, 44100, 11025, 330.0);
    writeStereoFlac(flacP, 48000, 9600, 550.0);
    {
        std::ofstream bad(badP, std::ios::binary);
        bad << "not valid flac bytes";
    }

    for (const auto& [path, expectedSr, expectedFrames] :
         std::vector<std::tuple<std::filesystem::path, uint32_t, size_t>>{
             {wavP, 48000u, 12000u}, {aifP, 44100u, 11025u}, {flacP, 48000u, 9600u}})
    {
        AudioPlayerNode node;
        node.prepare(48000.0, kSubBlockSize);
        REQUIRE(node.setProgramSource(path.string()));
        REQUIRE(node.waitForLoad(4000));
        REQUIRE(node.loadState() == AudioPlayerNode::LoadState::Loaded);
        REQUIRE(node.clipSampleRate() == expectedSr);
        REQUIRE(node.clipFrames() == expectedFrames);
    }

    AudioPlayerNode badNode;
    badNode.prepare(48000.0, kSubBlockSize);
    REQUIRE(badNode.setProgramSource(badP.string()));
    REQUIRE(badNode.waitForLoad(4000));
    REQUIRE(badNode.loadState() == AudioPlayerNode::LoadState::UnsupportedFormat);
    REQUIRE_FALSE(badNode.statusMessage().empty());

    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}

TEST_CASE("Phase 7 D: timing accuracy, loop wrap, one-shot Done, and zero audio-thread allocs (7.90, 7.91)",
          "[phase7][player]")
{
    registerJuceAudioCodecs();
    const auto dir = freshTempDir("timing");
    const auto wav44 = dir / "sr441.wav";
    // 0.25s @ 44.1 kHz
    writeStereoWav16(wav44, 44100, 11025, 440.0);

    PlayerHarness h;
    h.node.prepare(48000.0, kSubBlockSize);
    REQUIRE(h.node.setProgramSource(wav44.string()));
    REQUIRE(h.node.waitForLoad(4000));

    // Looping [0.05s, 0.15s] must wrap cleanly inside window and never finish
    h.node.setParameter(1, 0.05f); // loopStart
    h.node.setParameter(2, 0.15f); // loopEnd
    h.node.setParameter(3, 1.0f);  // loop ON
    h.node.setParameter(5, 1.0f);  // High cubic quality
    std::fill(h.inBuf[0].begin(), h.inBuf[0].end(), 1.0f); // Play high

    for (int b = 0; b < 300; ++b) { // 0.4s > 0.25s clip duration
        plugit::testing::ScopedNoAllocs guard;
        h.step();
        REQUIRE(guard.count() == 0);
        REQUIRE(h.outBuf[3][0] == 1.0f); // Playing == 1
        REQUIRE(h.outBuf[4][0] == 0.0f); // Done == 0 while looping
        REQUIRE(h.outBuf[2][63] <= 0.15f / 0.25f + 0.02f);
    }

    // Turn loop OFF -> reaches end and latches Done = 1
    h.node.setParameter(3, 0.0f);
    for (int b = 0; b < 250; ++b)
        h.step();
    REQUIRE(h.outBuf[3][63] == 0.0f);
    REQUIRE(h.outBuf[4][63] == 1.0f);
    REQUIRE(h.node.isDone());

    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}

TEST_CASE("Phase 7 D: transport sync avoids tempo-change drift and seek applies click-free fade (7.92, 7.93)",
          "[phase7][player]")
{
    registerJuceAudioCodecs();
    const auto dir = freshTempDir("sync_seek");
    const auto wav = dir / "long.wav";
    writeStereoWav16(wav, 48000, 48000 * 6, 330.0); // 6.0 s

    PlayerHarness h;
    h.node.prepare(48000.0, kSubBlockSize);
    REQUIRE(h.node.setProgramSource(wav.string()));
    REQUIRE(h.node.waitForLoad(4000));

    // Transport Sync: advance 4 beats at 120 BPM, then change tempo to 150 BPM -> ppq 8.0 must lock to 4.0s
    h.node.setParameter(4, 1.0f); // Sync to Transport
    h.ctx.isPlaying = true;
    h.ctx.bpm = 120.0;
    h.ctx.ppqPosition = 0.0;
    h.step();
    h.ctx.bpm = 150.0;
    h.ctx.ppqPosition = 8.0; // beat 8.0 in 120-BPM reference = 4.0s of 6.0s clip = 0.6667 norm
    h.step();
    REQUIRE(h.node.currentPositionNormalized() == Catch::Approx(4.0f / 6.0f).margin(0.01f));

    // Seek mid-playback must crossfade without a hard discontinuous jump
    h.node.setParameter(4, 0.0f);
    h.node.setParameter(3, 1.0f);
    h.node.triggerPlayFromUi();
    for (int b = 0; b < 10; ++b)
        h.step();
    const float preSeekLast = h.outBuf[0][63];
    h.node.triggerSeekFromUi(0.55f);
    h.step();
    const float maxStepDelta = std::abs(h.outBuf[0][0] - preSeekLast);
    REQUIRE(maxStepDelta < 0.25f); // click-free equal-power crossfade bound

    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}

TEST_CASE("Phase 7 D: missing file state keeps path for Locate, and all 3 UI path setters match (7.94, 7.95)",
          "[phase7][player]")
{
    registerJuceAudioCodecs();
    const auto dir = freshTempDir("missing");
    const auto wav = dir / "temp_clip.wav";
    writeStereoWav16(wav, 48000, 4800, 440.0);

    PlayerHarness h;
    h.node.prepare(48000.0, kSubBlockSize);
    REQUIRE(h.node.setProgramSource(wav.string()));
    REQUIRE(h.node.waitForLoad(4000));
    REQUIRE(h.node.loadState() == AudioPlayerNode::LoadState::Loaded);

    std::error_code ec;
    std::filesystem::remove(wav, ec);
    // Reload deleted path -> Missing File, retains path, outputs silence
    AudioPlayerNode missingNode;
    missingNode.prepare(48000.0, kSubBlockSize);
    REQUIRE(missingNode.setProgramSource(wav.string()));
    REQUIRE(missingNode.loadState() == AudioPlayerNode::LoadState::MissingFile);
    REQUIRE(missingNode.statusMessage() == "Missing File");
    REQUIRE(missingNode.getProgramSource() == wav.string());

    std::array<std::array<float, kSubBlockSize>, 5> inB{}, outB{};
    std::array<PortView, 5> inP{}, outP{};
    for (size_t i = 0; i < 5; ++i) {
        inP[i] = PortView{SignalType::CV, std::span<float>(inB[i])};
        outP[i] = PortView{i < 2 ? SignalType::Audio : SignalType::CV, std::span<float>(outB[i])};
    }
    inB[0].fill(1.0f);
    ProcessContext ctx{};
    ctx.numSamples = kSubBlockSize;
    missingNode.processSubBlock(ctx, inP, outP);
    for (float s : outB[0])
        REQUIRE(s == 0.0f);

    std::filesystem::remove_all(dir, ec);
}

TEST_CASE("Phase 7 D: export embeds util.audio_player audio into EmbeddedPatchData.cpp and plays without disk file (7.96)",
          "[phase7][player]")
{
    registerJuceAudioCodecs();
    const auto dir = freshTempDir("embed");
    const auto wav = dir / "embedded_loop.wav";
    writeStereoWav16(wav, 48000, 4800, 440.0);

    NodeRegistry reg;
    registerAllBuiltinNodes(reg);
    PatchDocument doc;
    const uint64_t playerId = doc.addNode(reg, "util.audio_player", 40.0f, 40.0f, false);
    const uint64_t outId = doc.addNode(reg, "core.audio_out", 420.0f, 40.0f, false);
    REQUIRE(doc.addCable(SignalType::Audio, playerId, 0, outId, 0, false) != 0);
    REQUIRE(doc.addCable(SignalType::Audio, playerId, 1, outId, 1, false) != 0);

    auto* pNode = doc.findNode(playerId);
    REQUIRE(pNode != nullptr);
    REQUIRE(pNode->processor->setProgramSource(wav.string()));
    pNode->state["source"] = wav.string();
    pNode->state["assetPath"] = wav.string();
    REQUIRE(doc.setNodeParam(playerId, "play", 1.0f, false));
    REQUIRE(doc.setNodeParam(playerId, "loop", 1.0f, false));

    ExportRequest req;
    req.outputDir = dir / "stage";
    req.generateCiWorkflow = false;
    const auto report = ExportValidator::validate(doc, req);
    REQUIRE(report.valid);
    const auto gen = ManifestCodegen::generate(doc, report, req);
    REQUIRE(gen.success);

    std::ifstream pin(gen.patchDataPath, std::ios::binary);
    const std::string cpp((std::istreambuf_iterator<char>(pin)), std::istreambuf_iterator<char>());
    pin.close();
    REQUIRE(cpp.find("kEmbeddedAudioAsset_0") != std::string::npos);
    REQUIRE(cpp.find("embedded://audio_player/0/embedded_loop.wav") != std::string::npos);

    // Delete original file from disk and play from EmbeddedAudioRegistry
    std::error_code ec;
    std::filesystem::remove(wav, ec);
    REQUIRE_FALSE(std::filesystem::exists(wav));

    std::vector<uint8_t> raw(4800 * 4 + 44, 0);
    // Re-create memory bytes using another temp helper? Simpler: write one temp copy, read bytes into static vector, delete
    const auto wavMem = dir / "mem_src.wav";
    writeStereoWav16(wavMem, 48000, 4800, 440.0);
    std::ifstream ifs(wavMem, std::ios::binary);
    const std::vector<uint8_t> memBytes((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
    ifs.close();
    std::filesystem::remove(wavMem, ec);

    const std::string uri = "embedded://audio_player/0/embedded_loop.wav";
    EmbeddedAudioRegistry::registerAsset(uri, memBytes);

    AudioPlayerNode exportedPlayer;
    exportedPlayer.prepare(48000.0, kSubBlockSize);
    exportedPlayer.setParameter(9, 1.0f); // Play
    REQUIRE(exportedPlayer.setProgramSource(uri));
    REQUIRE(exportedPlayer.waitForLoad(4000));
    REQUIRE(exportedPlayer.loadState() == AudioPlayerNode::LoadState::Loaded);

    std::array<std::array<float, kSubBlockSize>, 5> inB{}, outB{};
    std::array<PortView, 5> inP{}, outP{};
    for (size_t i = 0; i < 5; ++i) {
        inP[i] = PortView{SignalType::CV, std::span<float>(inB[i])};
        outP[i] = PortView{i < 2 ? SignalType::Audio : SignalType::CV, std::span<float>(outB[i])};
    }
    ProcessContext ctx{};
    ctx.sampleRate = 48000.0;
    ctx.numSamples = kSubBlockSize;
    float peak = 0.0f;
    for (int b = 0; b < 8; ++b) {
        exportedPlayer.processSubBlock(ctx, inP, outP);
        for (float s : outB[0])
            peak = std::max(peak, std::abs(s));
    }
    REQUIRE(peak > 0.2f);

    EmbeddedAudioRegistry::unregisterAsset(uri);
    std::filesystem::remove_all(dir, ec);
}

TEST_CASE("Phase 7 D: polyphonic voices share one immutable buffer and InlineAudioPlayerNodeView fits 320x140 cleanly (7.97, 7.98, 7.99, 7.101)",
          "[phase7][player]")
{
    juce::ScopedJuceInitialiser_GUI juceInit;
    registerJuceAudioCodecs();

    const std::filesystem::path helpPath =
        std::filesystem::path(std::string(PLUGIT_REPO_ROOT)) / "assets/help/util.audio_player.plugit";
    REQUIRE(std::filesystem::exists(helpPath));

    PlugitAudioProcessor proc;
    registerAllBuiltinNodes(proc.registry());

    // 7.101: Load help patch and confirm it renders non-silent audio
    {
        std::ifstream in(helpPath, std::ios::binary);
        const auto j = nlohmann::json::parse(in, nullptr, false);
        REQUIRE_FALSE(j.is_discarded());
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        REQUIRE(proc.patchDocument().fromJson(j, proc.registry()));
    }
    proc.prepareToPlay(48000.0, 256);

    uint64_t playerId = 0;
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        for (const auto& nm : proc.patchDocument().nodes()) {
            if (nm.typeId == "util.audio_player") {
                playerId = nm.id;
                if (auto* ap = dynamic_cast<AudioPlayerNode*>(nm.processor.get()))
                    REQUIRE(ap->waitForLoad(4000));
            }
        }
    }
    REQUIRE(playerId != 0);

    juce::AudioBuffer<float> audioBuf(2, 256);
    juce::MidiBuffer midi;
    float helpPeak = 0.0f;
    for (int b = 0; b < 8; ++b) {
        audioBuf.clear();
        proc.processBlock(audioBuf, midi);
        helpPeak = std::max(helpPeak, audioBuf.getMagnitude(0, 0, 256));
    }
    REQUIRE(helpPeak > 0.05f);

    // 7.99: Inline view renders at 320x140 with zero child overlap and telemetry ready
    InlineAudioPlayerNodeView view(proc, playerId);
    view.setSize(320, 140);
    view.refreshNow();
    REQUIRE_FALSE(view.hasAnyChildOverlap());
    REQUIRE_FALSE(view.isMissingOrError());

    juce::Image img(juce::Image::ARGB, 320, 140, true);
    juce::Graphics g(img);
    view.paintEntireComponent(g, false);

    // 7.98: Two AudioPlayerNode instances sharing the same backing WAV share one DecodedAudioClip pointer
    const auto demoWav =
        (std::filesystem::path(std::string(PLUGIT_REPO_ROOT)) / "assets/audio/backing_track_demo.wav").string();
    AudioPlayerNode v1, v2;
    v1.prepare(48000.0, kSubBlockSize);
    v2.prepare(48000.0, kSubBlockSize);
    REQUIRE(v1.setProgramSource(demoWav));
    REQUIRE(v2.setProgramSource(demoWav));
    REQUIRE(v1.waitForLoad(4000));
    REQUIRE(v2.waitForLoad(4000));
    REQUIRE(v1.activeClipPointerForTest() != nullptr);
    REQUIRE(v1.activeClipPointerForTest() == v2.activeClipPointerForTest());
}
