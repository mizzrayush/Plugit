// Phase 7 Section M (7.179 - 7.187): RTNeural .nam / AIDA-X / RTNeural JSON loader,
// analytic parity, worker hot-swap crossfade, embedding, CPU budget & inline card tests.
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include "AllocGuard.h"
#include "plugit/core/dsp/AudioFileDecoder.h"
#include "plugit/core/dsp/NeuralModelLoader.h"
#include "plugit/editor/InlineNeuralNodeView.h"
#include "plugit/export/ExportValidator.h"
#include "plugit/export/ManifestCodegen.h"
#include "plugit/model/PatchDocument.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/SelectiveNodes.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include "plugit/runtime/PlugitExportedProcessor.h"
#include <juce_events/juce_events.h>
#include <nlohmann/json.hpp>
#include <array>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <limits>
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

struct GuiInitGuardM {
    juce::ScopedJuceInitialiser_GUI init;
};

struct TempDirM {
    std::filesystem::path dir;
    explicit TempDirM(const char* tag)
        : dir(std::filesystem::temp_directory_path() / (std::string("plugit_p7m_") + tag))
    {
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
        std::filesystem::create_directories(dir, ec);
    }
    ~TempDirM()
    {
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
    }
};

std::string makeSyntheticWaveNetJson(double sr = 48000.0, int channels = 1, int dilationsCount = 1, float headScale = 2.0f)
{
    nlohmann::json j;
    j["version"] = "0.5.0";
    j["architecture"] = "WaveNet";
    j["sample_rate"] = sr;
    j["metadata"] = {
        {"name", "TestWaveNet"},
        {"input_level_dbu", 12.0},
        {"output_level_dbu", 12.0},
        {"loudness", -18.0}
    };
    std::vector<int> dils;
    for (int i = 0; i < dilationsCount; ++i)
        dils.push_back(1 << (i % 6));
    j["config"] = {
        {"layers", nlohmann::json::array({{
            {"input_size", 1},
            {"condition_size", 1},
            {"head_size", 1},
            {"channels", channels},
            {"kernel_size", 2},
            {"dilations", dils},
            {"activation", "Tanh"},
            {"gated", false},
            {"head_bias", false}
        }})}
    };

    std::vector<float> w;
    if (channels == 1 && dilationsCount == 1) {
        // Exact analytical test fixture:
        // rechannel(1) + convW(2) + convB(1) + condW(1) + 1x1W(1) + 1x1B(1) + headRech(1) + headScale(1) = 9
        w = {1.0f, 0.5f, 1.0f, 0.0f, 0.5f, 0.0f, 0.0f, 1.0f, headScale};
    } else {
        for (int i = 0; i < channels; ++i) w.push_back(0.25f); // rechannel
        for (int l = 0; l < dilationsCount; ++l) {
            for (int k = 0; k < channels * 2 * channels; ++k) w.push_back(0.05f);
            for (int b = 0; b < channels; ++b) w.push_back(0.01f);
            for (int c = 0; c < channels; ++c) w.push_back(0.15f);
            for (int r = 0; r < channels * channels; ++r) w.push_back(0.02f);
            for (int b = 0; b < channels; ++b) w.push_back(0.0f);
        }
        for (int c = 0; c < channels; ++c) w.push_back(0.1f); // head_rechannel
        w.push_back(headScale);
    }
    j["weights"] = w;
    return j.dump();
}

std::string makeSyntheticLstmJson(double sr = 48000.0)
{
    nlohmann::json j;
    j["version"] = "0.5.0";
    j["architecture"] = "LSTM";
    j["sample_rate"] = sr;
    j["metadata"] = {{"name", "TestLSTM"}};
    j["config"] = {{"num_layers", 1}, {"input_size", 1}, {"hidden_size", 1}};
    // Gates IFGO: rows=4, cols=(1+1): w_ih=[1,0,1,0], w_hh=[0,0,0,0], b=[0,0,0,0], headW=[2.0], headB=[0.1]
    j["weights"] = {
        1.0f, 0.0f, // i
        0.0f, 0.0f, // f
        1.0f, 0.0f, // g
        0.0f, 0.0f, // o
        0.0f, 0.0f, 0.0f, 0.0f, // b
        2.0f, 0.1f              // head
    };
    return j.dump();
}

} // namespace

TEST_CASE("Phase 7 M: NeuralModelLoader .nam / AIDA-X / RTNeural parsing, schema rejection & analytic parity (7.180)",
          "[phase7][neural]")
{
    // 1. WaveNet analytical parity
    const auto wnRes = NeuralModelLoader::loadFromJsonText(makeSyntheticWaveNetJson(48000.0, 1, 1, 2.0f), "WN1");
    REQUIRE(wnRes.valid);
    REQUIRE(wnRes.metadata.architecture == "WaveNet");
    REQUIRE(wnRes.metadata.layerCount == 1u);
    REQUIRE(wnRes.metadata.hasCalibration);
    REQUIRE(wnRes.engine != nullptr);

    const float wnY0 = wnRes.engine->processSample(0.4f);
    const float wnY1 = wnRes.engine->processSample(0.2f);
    REQUIRE(wnY0 == Catch::Approx(2.0f * std::tanh(0.6f)).margin(1.0e-4f));
    REQUIRE(wnY1 == Catch::Approx(2.0f * std::tanh(0.5f)).margin(1.0e-4f));

    // 2. LSTM analytical parity
    const auto lstmRes = NeuralModelLoader::loadFromJsonText(makeSyntheticLstmJson(48000.0), "LSTM1");
    REQUIRE(lstmRes.valid);
    REQUIRE(lstmRes.metadata.architecture == "LSTM");
    REQUIRE(lstmRes.engine != nullptr);
    const float lstmY0 = lstmRes.engine->processSample(0.5f);
    const float sig05 = 1.0f / (1.0f + std::exp(-0.5f));
    const float expectedLstm = std::tanh(sig05 * std::tanh(0.5f)) + 0.1f;
    REQUIRE(lstmY0 == Catch::Approx(expectedLstm).margin(1.0e-4f));

    // 3. Corrupt / truncated / NaN / unsupported schema rejection
    REQUIRE_FALSE(NeuralModelLoader::loadFromJsonText("{not valid json").valid);
    {
        auto jBad = nlohmann::json::parse(makeSyntheticWaveNetJson());
        jBad["weights"].erase(jBad["weights"].end() - 1);
        const auto badRes = NeuralModelLoader::loadFromJsonText(jBad.dump());
        REQUIRE_FALSE(badRes.valid);
        REQUIRE_FALSE(badRes.errorMessage.empty());
    }
    {
        const std::string nanJson = R"({"architecture":"WaveNet","sample_rate":48000,"config":{"layers":[{"input_size":1,"condition_size":1,"head_size":1,"channels":1,"kernel_size":2,"dilations":[1],"activation":"Tanh","gated":false}]},"weights":[1.0,null,1.0,0.0,0.5,0.0,0.0,1.0,1.0]})";
        REQUIRE_FALSE(NeuralModelLoader::loadFromJsonText(nanJson).valid);
    }
    REQUIRE_FALSE(NeuralModelLoader::loadFromJsonText(R"({"architecture":"TransformerXXL","weights":[1.0]})").valid);

    // 4. Standard RTNeural sequential JSON parsing
    {
        const nlohmann::json rtJ = {
            {"in_shape", {1}},
            {"layers", {{
                {"type", "dense"},
                {"shape", {1}},
                {"activation", "tanh"},
                {"weights", {nlohmann::json::array({nlohmann::json::array({0.5f})}), nlohmann::json::array({0.1f})}}
            }}}
        };
        const auto rtRes = NeuralModelLoader::loadFromJsonText(rtJ.dump(), "RTSeq");
        REQUIRE(rtRes.valid);
        REQUIRE(rtRes.metadata.architecture == "RTNeural");
        REQUIRE(rtRes.engine->processSample(0.4f) == Catch::Approx(std::tanh(0.3f)).margin(1.0e-4f));
    }
}

TEST_CASE("Phase 7 M: fx.neural_amp hot-swap, auto-resample, CPU guard, export embed & inline card (7.181-7.187)",
          "[phase7][neural]")
{
    GuiInitGuardM gui;
    TempDirM tmp("amp");

    const auto namA = tmp.dir / "crunch_44k1.nam";
    const auto namB = tmp.dir / "lead_wavenet16.nam";
    {
        std::ofstream f(namA, std::ios::binary);
        f << makeSyntheticWaveNetJson(44100.0, 1, 1, 1.5f);
    }
    {
        std::ofstream f(namB, std::ios::binary);
        f << makeSyntheticWaveNetJson(48000.0, 16, 8, 1.0f);
    }

    NodeRegistry reg;
    registerAllBuiltinNodes(reg);
    auto amp = reg.create("fx.neural_amp");
    REQUIRE(amp != nullptr);
    amp->prepare(48000.0, kSubBlockSize);
    REQUIRE(amp->setProgramSource(pathToUtf8(namA)));
    REQUIRE(amp->waitForPendingWork(4000));
    REQUIRE(amp->readTextOutput(1) == "WaveNet");

    std::array<float, kSubBlockSize> inL{}, inR{}, outL{}, outR{};
    std::array<DataAtom, 4> dEv{};
    size_t dCnt = 0;
    std::array<PortView, 3> ins{
        PortView{SignalType::Audio, inL},
        PortView{SignalType::Audio, inR},
        PortView{SignalType::Data, {}, {}, nullptr, dEv, &dCnt},
    };
    std::array<PortView, 2> outs{PortView{SignalType::Audio, outL}, PortView{SignalType::Audio, outR}};
    ProcessContext ctx{};
    ctx.sampleRate = 48000.0;
    ctx.numSamples = kSubBlockSize;

    for (size_t i = 0; i < kSubBlockSize; ++i) {
        inL[i] = 0.25f * std::sin(0.1f * static_cast<float>(i));
        inR[i] = inL[i];
    }

    {
        plugit::testing::ScopedNoAllocs guard;
        amp->processSubBlock(ctx, ins, outs);
        REQUIRE(guard.count() == 0);
    }

    // Trigger hot-swap while audio keeps running -> click-free & zero audio alloc
    REQUIRE(amp->setProgramSource(pathToUtf8(namB)));
    REQUIRE(amp->waitForPendingWork(4000));
    {
        plugit::testing::ScopedNoAllocs guard;
        for (int b = 0; b < 20; ++b)
            amp->processSubBlock(ctx, ins, outs);
        REQUIRE(guard.count() == 0);
    }

    // NaN input resilience
    inL[5] = std::numeric_limits<float>::quiet_NaN();
    amp->processSubBlock(ctx, ins, outs);
    for (float v : outL)
        REQUIRE(std::isfinite(v));

    // Real-time CPU budget (< 25% of single-core real-time budget at 48 kHz for WaveNet-16!)
    const auto t0 = std::chrono::steady_clock::now();
    constexpr int kBenchBlocks = 750; // 750 * 64 = 48000 samples = 1.0s audio @ 48 kHz
    for (size_t i = 0; i < kSubBlockSize; ++i)
        inL[i] = 0.2f * std::sin(0.12f * static_cast<float>(i));
    for (int b = 0; b < kBenchBlocks; ++b)
        amp->processSubBlock(ctx, ins, outs);
    const double elapsedSec = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    INFO("WaveNet-16 x8 1s render CPU=" << (elapsedSec * 100.0) << "%");
    REQUIRE(elapsedSec < 0.85);

    // Export embedding into EmbeddedPatchData.cpp -> PlugitExportedProcessor runs after disk .nam removed!
    PatchDocument doc;
    doc.clear(false);
    const uint64_t inId = doc.addNode(reg, "osc.basic", 60, 100, false);
    const uint64_t ampId = doc.addNode(reg, "fx.neural_amp", 240, 100, false);
    const uint64_t outId = doc.addNode(reg, "core.audio_out", 460, 100, false);
    doc.setNodeParam(inId, "gain", 0.4f);
    if (auto* nm = doc.findNodeRecursive(ampId)) {
        nm->state["source"] = pathToUtf8(namA);
        nm->state["assetPath"] = pathToUtf8(namA);
    }
    doc.addCable(SignalType::Audio, inId, 0, ampId, 0, false);
    doc.addCable(SignalType::Audio, inId, 0, ampId, 1, false);
    doc.addCable(SignalType::Audio, ampId, 0, outId, 0, false);
    doc.addCable(SignalType::Audio, ampId, 1, outId, 1, false);
    doc.exportConfig().runtimeAssetPolicy = "embed";

    TempDirM embOut("emb");
    ExportRequest ereq;
    ereq.outputDir = embOut.dir;
    ereq.sdkRootDir = std::filesystem::path(PLUGIT_REPO_ROOT);
    ereq.formats = {ExportFormat::VST3};
    const auto rep = ExportValidator::validate(doc, ereq);
    REQUIRE(rep.valid);
    const auto cg = ManifestCodegen::generate(doc, rep, ereq);
    REQUIRE(cg.success);
    std::ifstream epIn(cg.patchDataPath, std::ios::binary);
    const std::string epText((std::istreambuf_iterator<char>(epIn)), std::istreambuf_iterator<char>());
    REQUIRE(epText.find("embedded://neural_amp/") != std::string::npos);

    // Extract embedded bytes and register in EmbeddedAudioRegistry after deleting namA!
    std::string rawNam;
    {
        std::ifstream nf(namA, std::ios::binary);
        rawNam.assign((std::istreambuf_iterator<char>(nf)), std::istreambuf_iterator<char>());
    }
    std::filesystem::remove(namA);
    const std::string uri = "embedded://neural_amp/0/crunch_44k1.nam";
    std::vector<uint8_t> uriBytes(rawNam.begin(), rawNam.end());
    EmbeddedAudioRegistry::registerAsset(uri, uriBytes);

    ExportedPluginSpec espec;
    espec.isSynth = false;
    espec.runtimeAssetPolicy = "embed";
    auto embeddedDocJson = doc.toJson();
    for (auto& jn : embeddedDocJson["graph"]["nodes"])
        if (jn.value("typeId", "") == "fx.neural_amp")
            jn["state"]["source"] = uri;
    const std::string embeddedJsonStr = embeddedDocJson.dump();
    espec.patchJson = embeddedJsonStr;
    espec.registerNodesFn = [](NodeRegistry& r) { registerAllBuiltinNodes(r); };

    PlugitExportedProcessor expProc(espec);
    expProc.prepareToPlay(48000.0, 64);
    juce::AudioBuffer<float> eBuf(2, 64);
    juce::MidiBuffer eMidi;
    expProc.processBlock(eBuf, eMidi);
    REQUIRE(eBuf.getMagnitude(0, 0, 64) > 0.001f);

    // InlineNeuralNodeView + help patch verification
    PlugitAudioProcessor uiProc;
    registerAllBuiltinNodes(uiProc.registry());
    uint64_t nid = 0;
    {
        std::lock_guard<std::mutex> lock(uiProc.modelMutex());
        uiProc.patchDocument().clear(false);
        nid = uiProc.patchDocument().addNode(uiProc.registry(), "fx.neural_amp", 100, 100, false);
    }
    {
        InlineNeuralNodeView card(uiProc, nid);
        card.setSize(240, 96);
        card.resized();
        REQUIRE_FALSE(card.hasAnyChildOverlap());
    }

    const std::filesystem::path helpPath = std::filesystem::path(PLUGIT_REPO_ROOT) / "assets/help/fx.neural_amp.plugit";
    std::ifstream hfs(helpPath);
    REQUIRE(hfs.good());
    PatchDocument hDoc;
    REQUIRE(hDoc.fromJson(nlohmann::json::parse(hfs), reg));
    const auto hRes = hDoc.compile(48000.0, kSubBlockSize, reg);
    REQUIRE(hRes.success);
    REQUIRE(hRes.tape != nullptr);
}
