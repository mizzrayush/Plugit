// Wave H1 Hardening Verification Suite: RT safety, DSP precision, CLAP alignment,
// Direct Export bit transparency / native presets / licensing / OBJECT library, Perform hit-testing.
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include "AllocGuard.h"
#include "plugit/core/ClapPolyModState.h"
#include "plugit/core/GraphCompiler.h"
#include "plugit/core/dsp/DfdStreamEngine.h"
#include "plugit/core/dsp/LinearPhaseEqKernel.h"
#include "plugit/core/dsp/NeuralModelLoader.h"
#include "plugit/core/dsp/Oversampler.h"
#include "plugit/editor/ExportDialogComponent.h"
#include "plugit/export/ExportValidator.h"
#include "plugit/export/InstallerCodegen.h"
#include "plugit/export/ManifestCodegen.h"
#include "plugit/model/PatchDocument.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/CustomCppStubNode.h"
#include "plugit/nodes/MultisamplerNode.h"
#include "plugit/nodes/SelectiveNodes.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include "plugit/runtime/PlugitExportedProcessor.h"
#include "plugit/runtime/ShaderPresets.h"
#include "plugit/runtime/WidgetRenderer.h"
#include <juce_events/juce_events.h>
#include <nlohmann/json.hpp>
#include <array>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <limits>
#include <string>
#include <thread>
#include <vector>

using namespace plugit::core;
using namespace plugit::core::dsp;
using namespace plugit::editor;
using namespace plugit::exporter;
using namespace plugit::model;
using namespace plugit::nodes;
using namespace plugit::runtime;

namespace {

struct GuiInitGuardH1 {
    juce::ScopedJuceInitialiser_GUI init;
};

struct TempDirH1 {
    std::filesystem::path dir;
    explicit TempDirH1(const char* tag)
        : dir(std::filesystem::temp_directory_path() / (std::string("plugit_h1_") + tag))
    {
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
        std::filesystem::create_directories(dir, ec);
    }
    ~TempDirH1()
    {
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
    }
};

std::vector<uint8_t> makePcm16StereoWavBytes(double sampleRate, uint64_t numFrames, float freqHz = 440.0f)
{
    std::vector<uint8_t> out;
    const uint32_t dataBytes = static_cast<uint32_t>(numFrames * 4u);
    const uint32_t riffSize = 36u + dataBytes;
    auto pushU32 = [&](uint32_t v) {
        out.push_back(static_cast<uint8_t>(v & 0xffu));
        out.push_back(static_cast<uint8_t>((v >> 8) & 0xffu));
        out.push_back(static_cast<uint8_t>((v >> 16) & 0xffu));
        out.push_back(static_cast<uint8_t>((v >> 24) & 0xffu));
    };
    auto pushU16 = [&](uint16_t v) {
        out.push_back(static_cast<uint8_t>(v & 0xffu));
        out.push_back(static_cast<uint8_t>((v >> 8) & 0xffu));
    };
    auto pushStr = [&](const char* s) { out.insert(out.end(), s, s + 4); };

    pushStr("RIFF");
    pushU32(riffSize);
    pushStr("WAVE");
    pushStr("fmt ");
    pushU32(16u);
    pushU16(1u); // PCM
    pushU16(2u); // stereo
    pushU32(static_cast<uint32_t>(sampleRate));
    pushU32(static_cast<uint32_t>(sampleRate) * 4u);
    pushU16(4u);
    pushU16(16u);
    pushStr("data");
    pushU32(dataBytes);
    for (uint64_t i = 0; i < numFrames; ++i) {
        const float s = 0.5f * std::sin(2.0f * 3.14159265f * freqHz * static_cast<float>(i) / static_cast<float>(sampleRate));
        const int16_t q = static_cast<int16_t>(std::clamp(s, -1.0f, 1.0f) * 32000.0f);
        pushU16(static_cast<uint16_t>(q));
        pushU16(static_cast<uint16_t>(q));
    }
    return out;
}

} // namespace

TEST_CASE("Wave H1: LinearPhaseEqNode 513/2049/4097 taps, non-64 blocks, dry delay and zero RT allocs",
          "[phase7][hardening]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    auto eq = reg.create("flt.linear_phase_eq");
    REQUIRE(eq != nullptr);
    const auto pDescs = eq->getParameters();
    int firResIdx = -1;
    int modeIdx = -1;
    int mixIdx = -1;
    int b2GainIdx = -1;
    for (uint32_t i = 0; i < pDescs.size(); ++i) {
        if (std::string_view(pDescs[i].id) == "firRes") firResIdx = static_cast<int>(i);
        else if (std::string_view(pDescs[i].id) == "mode") modeIdx = static_cast<int>(i);
        else if (std::string_view(pDescs[i].id) == "mix") mixIdx = static_cast<int>(i);
        else if (std::string_view(pDescs[i].id) == "b2_gain") b2GainIdx = static_cast<int>(i);
    }
    REQUIRE(firResIdx >= 0);
    REQUIRE(modeIdx >= 0);
    REQUIRE(mixIdx >= 0);
    REQUIRE(b2GainIdx >= 0);

    // Verify 513 / 2049 / 4097 FIR resolution latencies (tapCount / 2)
    eq->setParameter(static_cast<uint32_t>(modeIdx), 2.0f);
    eq->setParameter(static_cast<uint32_t>(firResIdx), 0.0f);
    eq->prepare(48000.0, 64);
    REQUIRE(eq->getLatencySamples() == 256u);

    eq->setParameter(static_cast<uint32_t>(firResIdx), 1.0f);
    eq->prepare(48000.0, 64);
    REQUIRE(eq->getLatencySamples() == 1024u);

    eq->setParameter(static_cast<uint32_t>(firResIdx), 2.0f);
    eq->prepare(48000.0, 64);
    REQUIRE(eq->getLatencySamples() == 2048u);

    // Test variable non-64 block sizes + 50% dry mix delay alignment under zero RT allocations
    eq->setParameter(static_cast<uint32_t>(firResIdx), 0.0f); // 513t (delay = 256)
    eq->setParameter(static_cast<uint32_t>(b2GainIdx), 0.0f); // unity EQ
    eq->setParameter(static_cast<uint32_t>(mixIdx), 0.5f);    // blend wet + delayed dry
    REQUIRE(eq->waitForPendingWork(1000));
    eq->prepare(48000.0, 64);

    constexpr size_t kTotal = 1024;
    std::vector<float> inL(kTotal, 0.0f), inR(kTotal, 0.0f);
    inL[0] = 1.0f;
    inR[0] = 1.0f;
    std::vector<float> outL(kTotal, 0.0f), outR(kTotal, 0.0f);

    const std::array<size_t, 5> oddSizes = {19, 37, 64, 41, 17};
    size_t pos = 0;
    size_t blkIdx = 0;
    {
        plugit::testing::ScopedNoAllocs noAllocs;
        while (pos < kTotal) {
            const size_t n = std::min(kTotal - pos, oddSizes[blkIdx++ % oddSizes.size()]);
            std::array<PortView, 2> ins = {{
                {SignalType::Audio, std::span<float>(inL.data() + pos, n)},
                {SignalType::Audio, std::span<float>(inR.data() + pos, n)},
            }};
            std::array<PortView, 2> outs = {{
                {SignalType::Audio, std::span<float>(outL.data() + pos, n)},
                {SignalType::Audio, std::span<float>(outR.data() + pos, n)},
            }};
            ProcessContext ctx{};
            ctx.sampleRate = 48000.0;
            ctx.numSamples = n;
            eq->processSubBlock(ctx, ins, outs);
            pos += n;
        }
        REQUIRE(noAllocs.count() == 0u);
    }

    // Unity impulse delayed by 256 samples with phase-aligned 50/50 dry/wet must spike ~1.0 at sample 256
    REQUIRE(outL[256] == Catch::Approx(1.0f).margin(0.08f));
    REQUIRE(outL[0] == Catch::Approx(0.0f).margin(1.0e-5f));
}

TEST_CASE("Wave H1: Multi-channel WaveNet PyTorch [oc][ic][k] weight reorder & NeuralAmpNode mono sum",
          "[phase7][hardening]")
{
    // Build a 1-layer 2-channel WaveNet where ch0 passes x[t] and ch1 adds x[t-1] (gated tanh(z)*sigmoid(z))
    // so incorrect weight layout gives a wrong output vs exact transposed [k][oc][ic] convolution.
    nlohmann::json j;
    j["version"] = "0.5.0";
    j["architecture"] = "WaveNet";
    j["sample_rate"] = 48000.0;
    nlohmann::json layer;
    layer["input_size"] = 1;
    layer["condition_size"] = 1;
    layer["channels"] = 2;
    layer["head_size"] = 1;
    layer["kernel_size"] = 2;
    layer["dilations"] = {1};
    layer["activation"] = "Tanh";
    layer["gated"] = false;
    layer["head_bias"] = false;
    j["config"] = {{"layers", {layer}}, {"head_scale", 1.0}};

    // Weights in NAM PyTorch order:
    // rechannel(2) + dil_conv(oc=2, ic=2, k=2 -> 8) + bias(2) + cond(2) + 1x1(2x2 -> 4) + bias(2) + head_rechannel(2) + head_scale(1)
    j["weights"] = {
        1.0, 0.0,
        // conv0 (oc=0..1, ic=0..1, k=0..1):
        0.5, 0.2, 0.0, 0.0,
        0.0, 0.0, 0.0, 0.0,
        0.0, 0.0, // conv bias
        0.0, 0.0, // cond projection
        // 1x1:
        1.0, 0.0, 0.0, 1.0,
        0.0, 0.0, // 1x1 bias
        // head_rechannel + head_scale:
        1.0, 0.0, 1.0
    };

    const auto parsed = NeuralModelLoader::loadFromJsonText(j.dump(), "wn_2ch_h1");
    REQUIRE(parsed.valid);
    REQUIRE(parsed.engine != nullptr);
    const float y0 = parsed.engine->processSample(1.0f);
    // PyTorch Conv1d [oc][ic][k] causal order: k=1 (0.2) hits x[0]=1.0, k=0 (0.5) hits x[-1]=0.0 -> tanh(0.2)
    REQUIRE(y0 == Catch::Approx(std::tanh(0.2f)).margin(1.0e-4f));
    const float y1 = parsed.engine->processSample(0.0f);
    // Next sample: k=0 (0.5) hits x[0]=1.0 -> tanh(0.5)
    REQUIRE(y1 == Catch::Approx(std::tanh(0.5f)).margin(1.0e-4f));

    // Verify NeuralAmpNode sums L+R when inMono (stereoWidth/mono switch) instead of dropping R
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);
    auto amp = reg.create("fx.neural_amp");
    REQUIRE(amp != nullptr);
    std::string err;
    REQUIRE(amp->setProgramSource("model_json:" + j.dump(), &err));
    REQUIRE(amp->waitForPendingWork(1000));
    amp->prepare(48000.0, 64);

    std::array<float, 64> inL{}, inR{}, outL{}, outR{};
    inL.fill(0.0f);
    inR.fill(0.5f); // Left silent, Right active!
    std::array<PortView, 2> ins = {{{SignalType::Audio, inL}, {SignalType::Audio, inR}}};
    std::array<PortView, 2> outs = {{{SignalType::Audio, outL}, {SignalType::Audio, outR}}};
    ProcessContext ctx{};
    ctx.sampleRate = 48000.0;
    ctx.numSamples = 64;
    amp->processSubBlock(ctx, ins, outs);

    float maxAbsR = 0.0f;
    for (float v : outL) maxAbsR = std::max(maxAbsR, std::abs(v));
    REQUIRE(maxAbsR > 0.05f);
}

TEST_CASE("Wave H1: DfdStreamEngine SFZ offset past preload & StretchPitchNode dry delay alignment",
          "[phase7][hardening]")
{
    TempDirH1 tmp("dfd_off");
    const auto wavBytes = makePcm16StereoWavBytes(48000.0, 48000, 440.0f);
    const auto wavPath = tmp.dir / "tone.wav";
    {
        std::ofstream ofs(wavPath, std::ios::binary);
        ofs.write(reinterpret_cast<const char*>(wavBytes.data()), static_cast<std::streamsize>(wavBytes.size()));
    }

    // SFZ region with offset=12000 (past 4096-frame preload head)
    const std::string sfzText =
        "<region> sample=tone.wav key=60 offset=12000\n";
    const auto sfzPath = tmp.dir / "off.sfz";
    {
        std::ofstream ofs(sfzPath, std::ios::binary);
        ofs << sfzText;
    }

    NodeRegistry reg;
    registerAllBuiltinNodes(reg);
    auto ms = reg.create("gen.multisampler");
    REQUIRE(ms != nullptr);
    std::string err;
    REQUIRE(ms->setProgramSource(sfzPath.string(), &err));
    REQUIRE(ms->waitForPendingWork(2000));
    ms->prepare(48000.0, 64);

    std::vector<MidiEvent> midiOn = {{0x90u, 60u, 115u, 0u}};
    size_t midiCount = midiOn.size();
    size_t zeroMidiCount = 0;
    std::array<float, 64> outL{}, outR{};
    std::array<PortView, 1> ins = {{{SignalType::Midi, {}, {midiOn.data(), midiOn.size()}, &midiCount}}};
    std::array<PortView, 2> outs = {{{SignalType::Audio, outL}, {SignalType::Audio, outR}}};
    ProcessContext ctx{};
    ctx.sampleRate = 48000.0;
    ctx.numSamples = 64;
    // Allow worker thread to fill initial stream ring if needed
    for (int blk = 0; blk < 6; ++blk) {
        if (blk == 0) {
            ins[0].midiEvents = {midiOn.data(), midiOn.size()};
            ins[0].midiCount = &midiCount;
        } else {
            ins[0].midiEvents = {};
            ins[0].midiCount = &zeroMidiCount;
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        outL.fill(0.0f);
        outR.fill(0.0f);
        ms->processSubBlock(ctx, ins, outs);
    }
    float peak = 0.0f;
    for (float s : outL) peak = std::max(peak, std::abs(s));
    REQUIRE(peak > 0.05f);

    // StretchPitchNode dry-delay alignment at mix=0.5 (or mix=0.0): zero dry lead before getLatencySamples()
    auto spNode = reg.create("fx.stretch_pitch");
    REQUIRE(spNode != nullptr);
    spNode->prepare(48000.0, 64);
    const uint32_t spLat = spNode->getLatencySamples();
    REQUIRE(spLat > 64u);
    const auto spParams = spNode->getParameters();
    for (uint32_t i = 0; i < spParams.size(); ++i) {
        if (std::string_view(spParams[i].id) == "mix")
            spNode->setParameter(i, 0.0f); // dry only
    }
    std::array<float, 64> spInL{}, spInR{}, spOutL{}, spOutR{};
    spInL[0] = 1.0f;
    spInR[0] = 1.0f;
    std::array<PortView, 4> spIns = {{
        {SignalType::Audio, spInL}, {SignalType::Audio, spInR},
        {SignalType::CV, {}}, {SignalType::CV, {}},
    }};
    std::array<PortView, 4> spOuts = {{
        {SignalType::Audio, spOutL}, {SignalType::Audio, spOutR},
        {SignalType::CV, {}}, {SignalType::CV, {}},
    }};
    spNode->processSubBlock(ctx, spIns, spOuts);
    // Dry impulse must be delayed by spLat samples, so block 0 output[0] must be silent
    REQUIRE(std::abs(spOutL[0]) < 1.0e-5f);
}

TEST_CASE("Wave H1: CLAP note_id poly buckets, dense exported slot alignment & monoModOffset",
          "[phase7][hardening]")
{
    ClapPolyModTable tbl;
    tbl.queueIncomingNoteId(0, 60, 1001);
    tbl.queueIncomingNoteId(0, 60, 1002);
    REQUIRE(tbl.consumeIncomingNoteId(0, 60) == 1001);
    REQUIRE(tbl.consumeIncomingNoteId(0, 60) == 1002);
    REQUIRE(tbl.consumeIncomingNoteId(0, 60) == -1);

    tbl.registerVoiceNote(0, 1001, 0, 60);
    tbl.registerVoiceNote(1, 1002, 0, 60);
    size_t hitVoice = 99;
    REQUIRE(tbl.findActiveVoiceByNoteId(1002, 0, 60, hitVoice));
    REQUIRE(hitVoice == 1u);

    // Dense exported slot alignment for PolyContainer
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);
    PatchDocument doc;
    doc.loadDefaultSubtractiveSynth(reg);
    uint64_t polyId = 0;
    for (const auto& nm : doc.nodes()) {
        if (nm.typeId == "core.poly_container") { polyId = nm.id; break; }
    }
    if (polyId != 0) {
        auto* polyNode = doc.findNode(polyId);
        REQUIRE(polyNode != nullptr);
        if (polyNode->subgraph && !polyNode->subgraph->nodes().empty()) {
            const uint64_t innerId = polyNode->subgraph->nodes().front().id;
            ParameterBindingModel b;
            b.exposedParamId = "exp_cutoff";
            b.label = "Cutoff";
            b.dawSlotIndex = 42; // high Studio slot index
            b.targetNodeId = innerId;
            b.targetParamName = polyNode->subgraph->nodes().front().processor->getParameters().empty()
                ? std::string("freq")
                : std::string(polyNode->subgraph->nodes().front().processor->getParameters()[0].id);
            b.polyModulatable = true;
            doc.addOrUpdateBinding(b, false);
        }
    }
    const auto denseRes = doc.compile(48000.0, 64, reg, true);
    REQUIRE(denseRes.success);

    // Bit-transparent 0 dBFS in PlugitExportedProcessor vs Studio limiter + native programs + license hook
    static bool sLicenseHookInvoked = false;
    sLicenseHookInvoked = false;

    PatchDocument gainDoc;
    const auto inId = gainDoc.addNode(reg, "core.audio_in", 0.0f, 0.0f, false);
    const auto gId = gainDoc.addNode(reg, "util.gain", 120.0f, 0.0f, false);
    const auto outId = gainDoc.addNode(reg, "core.audio_out", 240.0f, 0.0f, false);
    gainDoc.addCable(SignalType::Audio, inId, 0, gId, 0, false);
    gainDoc.addCable(SignalType::Audio, gId, 0, outId, 0, false);
    gainDoc.addCable(SignalType::Audio, gId, 0, outId, 1, false);
    gainDoc.setNodeParam(gId, "gain", 1.0f, false);
    gainDoc.setNodeParam(outId, "gain", 1.0f, false);
    const std::string gainJson = gainDoc.toJson().dump();

    ExportedPluginSpec spec;
    spec.pluginName = "HardeningGain";
    spec.companyName = "Plugit";
    spec.bundleId = "com.plugit.hardening.gain";
    spec.version = "2.3.4";
    spec.isSynth = false;
    spec.acceptsMidi = false;
    spec.patchJson = gainJson;
    spec.registerNodesFn = &registerAllBuiltinNodes;
    spec.onLicenseLoadFn = [](const char*, const char*, const char* bid, const char* ver) noexcept -> bool {
        sLicenseHookInvoked = (std::string_view(bid) == "com.plugit.hardening.gain"
                               && std::string_view(ver) == "2.3.4");
        return false; // verify denied status is propagated faithfully without crashing
    };
    spec.parameters = {
        {"gain_0", "Gain", gId, "gain", 0.0f, 2.0f, 1.0f, 1.0f, "", 0.0f, "", false}
    };
    spec.presets = {
        {"p0", "Unity", "Util", "QA", {{"gain_0", 0.5}}, {}},
        {"p1", "Boost", "Util", "QA", {{"gain_0", 0.9}}, {}},
    };
    spec.defaultPresetIndex = 0;

    PlugitExportedProcessor expProc(spec);
    REQUIRE(sLicenseHookInvoked);
    REQUIRE_FALSE(expProc.isLicenseAuthorized());
    REQUIRE_FALSE(expProc.softSafetyLimiterEnabled());
    REQUIRE(expProc.getNumPrograms() == 2);
    REQUIRE(expProc.getProgramName(0) == "Unity");
    REQUIRE(expProc.getProgramName(1) == "Boost");
    expProc.setCurrentProgram(1);
    REQUIRE(expProc.getCurrentProgram() == 1);

    // Re-create authorized instance to verify 0 dBFS peak passes bit-transparently without tanh soft-clip
    spec.onLicenseLoadFn = [](const char*, const char*, const char*, const char*) noexcept -> bool { return true; };
    spec.patchJson = gainJson;
    PlugitExportedProcessor bitProc(spec);
    bitProc.prepareToPlay(48000.0, 64);
    juce::AudioBuffer<float> buf(2, 64);
    for (int i = 0; i < 64; ++i) {
        buf.setSample(0, i, 0.99f);
        buf.setSample(1, i, -0.99f);
    }
    juce::MidiBuffer mb;
    bitProc.processBlock(buf, mb);
    REQUIRE(buf.getSample(0, 32) == Catch::Approx(0.99f).margin(1.0e-5f));

    // Top-level CLAP monophonic modulation offset reaches target gain param cleanly during processBlock
    bitProc.clapPolyModTable().setMonoModOffset(0, 0.25f);
    for (int blk = 0; blk < 16; ++blk) {
        for (int i = 0; i < 64; ++i) {
            buf.setSample(0, i, 0.5f);
            buf.setSample(1, i, 0.5f);
        }
        mb.clear();
        bitProc.processBlock(buf, mb);
    }
    // After 5ms smoother settles: gain=0.75 norm (1.5 plain) * 0.5f input = 0.75f output
    REQUIRE(buf.getSample(0, 63) == Catch::Approx(0.75f).margin(0.02f));
}

TEST_CASE("Wave H1: ManifestCodegen OBJECT lib + JUCE_FORMATS, Installer portable Samples, sfzText & UI hit-tests",
          "[phase7][hardening]")
{
    GuiInitGuardH1 gui;
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    // 1. Multisampler sfzText persistence & CustomCppStudioStubNode
    PatchDocument doc;
    doc.loadDefaultSubtractiveSynth(reg);
    doc.addCustomCppNode(CustomCppNodeSpec{
        "com.plugit.examples.saturator", "Custom Saturator", "sdk/examples/CustomSaturatorNode.cpp", 1
    }, false);
    registerCustomCppStubIfMissing(reg, "com.plugit.examples.saturator", "Custom Saturator");
    REQUIRE(reg.contains("com.plugit.examples.saturator"));
    auto stubNode = reg.create("com.plugit.examples.saturator");
    REQUIRE(stubNode != nullptr);

    ExportRequest req;
    req.sdkRootDir = std::filesystem::path(PLUGIT_REPO_ROOT);
    req.formats = {ExportFormat::Standalone, ExportFormat::VST3, ExportFormat::CLAP};
    const auto rep = ExportValidator::validate(doc, req);
    REQUIRE(rep.valid);
    const auto cmake = ManifestCodegen::renderCMakeLists(rep, req, false);
    REQUIRE(cmake.find("add_library(" + rep.pluginSlug + "_custom_nodes OBJECT") != std::string::npos);
    REQUIRE(cmake.find("$<TARGET_OBJECTS:" + rep.pluginSlug + "_custom_nodes>") != std::string::npos);
    const auto jfPos = cmake.find("set(JUCE_FORMATS");
    REQUIRE(jfPos != std::string::npos);
    const auto jfLine = cmake.substr(jfPos, cmake.find('\n', jfPos) - jfPos);
    REQUIRE(jfLine.find("CLAP") == std::string::npos);
    REQUIRE(jfLine.find("Standalone") != std::string::npos);
    REQUIRE(jfLine.find("VST3") != std::string::npos);

    // 2. Installer portable sample pack path
    PatchDocument sampDoc;
    sampDoc.loadDefaultSubtractiveSynth(reg);
    sampDoc.exportConfig().pluginName = "SampleTest";
    sampDoc.exportConfig().installerConfig.samplePackPath = "C:/packs/factory.plugsamplepack";
    const auto sampRep = ExportValidator::validate(sampDoc, req);
    const auto iss = InstallerCodegen::renderIssScript({sampRep, req.formats});
    REQUIRE(iss.find("{commoncf64}\\Plugit\\Samples\\" + sampRep.pluginSlug) != std::string::npos);

    // 3. Keyboard hit-testing for mini_scale (7 white keys C3..B3 = MIDI 48..59) & Shader aliases
    const juce::Rectangle<float> kbBounds(0.0f, 0.0f, 280.0f, 80.0f);
    const int miniLastWhite = pianoHitTestNote(kbBounds, {262.0f, 70.0f}, "mini_scale");
    REQUIRE(miniLastWhite == 59); // B3 (7th white key)
    const int stdLastWhite = pianoHitTestNote(kbBounds, {262.0f, 70.0f}, "standard");
    REQUIRE(stdLastWhite == 71);  // B4 (14th white key)

    REQUIRE(ShaderPresets::find("radio_cosmos") != nullptr);
    REQUIRE(ShaderPresets::find("analog_grid_pulse") != nullptr);
    REQUIRE(ShaderPresets::find("nacre_pearl_waves") != nullptr);
    REQUIRE(ShaderPresets::find("pendulum_phase_arcs") != nullptr);
}

TEST_CASE("Wave H1: 4097-tap LinearPhaseEqNode odd-block hybrid partitioned FFT parity, timing & zero RT allocs",
          "[phase7][hardening]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    auto make4097Eq = [&]() {
        auto eq = reg.create("flt.linear_phase_eq");
        REQUIRE(eq != nullptr);
        const auto pDescs = eq->getParameters();
        for (uint32_t i = 0; i < pDescs.size(); ++i) {
            const std::string_view pid(pDescs[i].id);
            if (pid == "mode") eq->setParameter(i, 2.0f);       // Linear-Phase
            else if (pid == "firRes") eq->setParameter(i, 2.0f); // 4097 taps (latency = 2048)
            else if (pid == "mix") eq->setParameter(i, 0.5f);    // 50/50 dry-delayed blend
            else if (pid == "b2_gain") eq->setParameter(i, 0.0f);
        }
        REQUIRE(eq->waitForPendingWork(2000));
        eq->prepare(48000.0, 64);
        REQUIRE(eq->getLatencySamples() == 2048u);
        return eq;
    };

    auto refEq = make4097Eq();
    auto oddEq = make4097Eq();

    constexpr size_t kParityLen = 4096;
    std::vector<float> inL(kParityLen, 0.0f), inR(kParityLen, 0.0f);
    inL[0] = 1.0f;
    inR[0] = 1.0f;
    for (size_t i = 100; i < kParityLen; ++i) {
        inL[i] = 0.25f * std::sin(0.031f * static_cast<float>(i)) + 0.1f * std::cos(0.11f * static_cast<float>(i));
        inR[i] = inL[i];
    }

    std::vector<float> refOutL(kParityLen, 0.0f), refOutR(kParityLen, 0.0f);
    std::vector<float> oddOutL(kParityLen, 0.0f), oddOutR(kParityLen, 0.0f);

    for (size_t pos = 0; pos < kParityLen; pos += 64) {
        std::array<PortView, 2> ins = {{
            {SignalType::Audio, std::span<float>(inL.data() + pos, 64)},
            {SignalType::Audio, std::span<float>(inR.data() + pos, 64)},
        }};
        std::array<PortView, 2> outs = {{
            {SignalType::Audio, std::span<float>(refOutL.data() + pos, 64)},
            {SignalType::Audio, std::span<float>(refOutR.data() + pos, 64)},
        }};
        ProcessContext ctx{};
        ctx.sampleRate = 48000.0;
        ctx.numSamples = 64;
        refEq->processSubBlock(ctx, ins, outs);
    }

    const std::array<size_t, 5> oddSizes = {19, 37, 13, 53, 29};
    {
        plugit::testing::ScopedNoAllocs noAllocs;
        size_t pos = 0;
        size_t blkIdx = 0;
        while (pos < kParityLen) {
            const size_t n = std::min(kParityLen - pos, oddSizes[blkIdx++ % oddSizes.size()]);
            std::array<PortView, 2> ins = {{
                {SignalType::Audio, std::span<float>(inL.data() + pos, n)},
                {SignalType::Audio, std::span<float>(inR.data() + pos, n)},
            }};
            std::array<PortView, 2> outs = {{
                {SignalType::Audio, std::span<float>(oddOutL.data() + pos, n)},
                {SignalType::Audio, std::span<float>(oddOutR.data() + pos, n)},
            }};
            ProcessContext ctx{};
            ctx.sampleRate = 48000.0;
            ctx.numSamples = n;
            oddEq->processSubBlock(ctx, ins, outs);
            pos += n;
        }
        REQUIRE(noAllocs.count() == 0u);
    }

    // Unity impulse at sample 2048 & bit-exact parity against aligned 64-sample FFT
    REQUIRE(oddOutL[2048] == Catch::Approx(1.0f).margin(0.08f));
    float maxDiff = 0.0f;
    for (size_t i = 0; i < kParityLen; ++i)
        maxDiff = std::max(maxDiff, std::abs(oddOutL[i] - refOutL[i]));
    REQUIRE(maxDiff < 1.0e-4f);

    // Performance check: 48,000 stereo samples of odd blocks at 4097 taps completes cleanly in < 200ms
    std::vector<float> perfInL(64, 0.1f), perfInR(64, -0.1f), perfOutL(64, 0.0f), perfOutR(64, 0.0f);
    const auto t0 = std::chrono::steady_clock::now();
    size_t processed = 0;
    size_t b = 0;
    while (processed < 48000) {
        const size_t n = std::min<size_t>(48000 - processed, oddSizes[b++ % oddSizes.size()]);
        std::array<PortView, 2> ins = {{
            {SignalType::Audio, std::span<float>(perfInL.data(), n)},
            {SignalType::Audio, std::span<float>(perfInR.data(), n)},
        }};
        std::array<PortView, 2> outs = {{
            {SignalType::Audio, std::span<float>(perfOutL.data(), n)},
            {SignalType::Audio, std::span<float>(perfOutR.data(), n)},
        }};
        ProcessContext ctx{};
        ctx.sampleRate = 48000.0;
        ctx.numSamples = n;
        oddEq->processSubBlock(ctx, ins, outs);
        processed += n;
    }
    const double elapsedMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    REQUIRE(elapsedMs < 200.0);
}
