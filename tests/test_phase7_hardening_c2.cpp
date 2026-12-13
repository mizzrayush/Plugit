// Phase 7 Section C2 (tasks 7.79 - 7.86): commercial hardening regression
// gates for Factory Preset Bank UI/export/recall and util.recorder/WavStreamWriter.
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include "AllocGuard.h"
#include "plugit/editor/ExportDialogComponent.h"
#include "plugit/editor/FactoryPresetBankDialog.h"
#include "plugit/editor/InlineRecorderNodeView.h"
#include "plugit/editor/StudioPreferences.h"
#include "plugit/export/ExportValidator.h"
#include "plugit/export/ManifestCodegen.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/RecorderNode.h"
#include "plugit/nodes/SelectiveNodes.h"
#include "plugit/runtime/PlugitExportedProcessor.h"
#include <juce_events/juce_events.h>
#include <array>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <vector>

using namespace plugit::core;
using namespace plugit::editor;
using namespace plugit::exporter;
using namespace plugit::model;
using namespace plugit::nodes;
using namespace plugit::runtime;

namespace {

uint32_t rd32(const uint8_t* b, size_t at)
{
    return static_cast<uint32_t>(b[at]) | (static_cast<uint32_t>(b[at + 1]) << 8)
        | (static_cast<uint32_t>(b[at + 2]) << 16) | (static_cast<uint32_t>(b[at + 3]) << 24);
}

uint16_t rd16(const uint8_t* b, size_t at)
{
    return static_cast<uint16_t>(b[at]) | static_cast<uint16_t>(b[at + 1] << 8);
}

uint64_t rd64(const uint8_t* b, size_t at)
{
    uint64_t v = 0;
    for (size_t i = 0; i < 8; ++i)
        v |= static_cast<uint64_t>(b[at + i]) << (i * 8);
    return v;
}

class GestureRecorderListener final : public juce::AudioProcessorListener {
public:
    void audioProcessorParameterChanged(juce::AudioProcessor*, int, float) override { ++changedCount; }
    void audioProcessorChanged(juce::AudioProcessor*, const ChangeDetails&) override {}
    void audioProcessorParameterChangeGestureBegin(juce::AudioProcessor*, int idx) override
    {
        ++openGestures;
        ++begins;
        lastIdx = idx;
    }
    void audioProcessorParameterChangeGestureEnd(juce::AudioProcessor*, int idx) override
    {
        if (openGestures > 0)
            --openGestures;
        ++ends;
        lastIdx = idx;
    }

    int begins = 0;
    int ends = 0;
    int openGestures = 0;
    int changedCount = 0;
    int lastIdx = -1;
};

} // namespace

TEST_CASE("Phase 7 C2: FactoryPresetBankDialog preview/cancel never deadlocks and inherits company author (7.79, 7.80)",
          "[phase7][c2]")
{
    juce::ScopedJuceInitialiser_GUI juceInit;
    PlugitAudioProcessor proc;
    registerAllBuiltinNodes(proc.registry());
    uint64_t oscId = 0;
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        auto& doc = proc.patchDocument();
        doc.exportConfig().companyName = "Apex Audio Labs";
        oscId = doc.addNode(proc.registry(), "osc.basic", 40.0f, 40.0f, false);
        REQUIRE(oscId != 0);
        SceneWidgetModel w;
        w.kind = SceneWidgetKind::RotaryKnob;
        w.label = "Level";
        w.binding.targetNodeId = oscId;
        w.binding.targetParamName = "level";
        w.binding.exposedParamId = "Level";
        w.binding.dawSlotIndex = 0;
        w.binding.minValue = 0.0f;
        w.binding.maxValue = 1.0f;
        REQUIRE(doc.addSceneWidget(std::move(w), false) != 0);
        REQUIRE(doc.setNodeParam(oscId, "level", 0.15f, false));
    }
    proc.recompileGraph();

    FactoryPresetBankDialog dlg(proc);
    REQUIRE(dlg.captureCurrentState("Quiet", "Init"));
    REQUIRE(dlg.bank().size() == 1);
    REQUIRE(dlg.bank().presets()[0].author == "Apex Audio Labs");

    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        REQUIRE(proc.patchDocument().setNodeParam(oscId, "level", 0.85f, false));
    }
    REQUIRE(dlg.captureCurrentState("Loud", "Lead"));
    REQUIRE(dlg.bank().size() == 2);

    // Selecting row 0 ("Quiet") and previewing / cancelling must not deadlock.
    dlg.selectRow(0);
    REQUIRE(dlg.previewSelected());
    REQUIRE(dlg.hasActivePreview());
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        REQUIRE(proc.patchDocument().findNodeRecursive(oscId)->params.at("level")
                == Catch::Approx(0.15f).margin(1.0e-5f));
    }

    dlg.cancelPreview();
    REQUIRE_FALSE(dlg.hasActivePreview());
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        REQUIRE(proc.patchDocument().findNodeRecursive(oscId)->params.at("level")
                == Catch::Approx(0.85f).margin(1.0e-5f));
    }

    // Save As updates revealTargetPath() to the saved .plugfactorybank file.
    const auto bankPath = std::filesystem::temp_directory_path() / "plugit_c2_test_bank.plugfactorybank";
    std::error_code ec;
    std::filesystem::remove(bankPath, ec);
    REQUIRE(dlg.saveBankToFile(bankPath));
    REQUIRE(dlg.revealTargetPath() == bankPath);
    std::filesystem::remove(bankPath, ec);
}

TEST_CASE("Phase 7 C2: exported preset recall restores non-exposed widgets, text labels, and balanced host gestures (7.81)",
          "[phase7][c2]")
{
    juce::ScopedJuceInitialiser_GUI juceInit;
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    PatchDocument doc;
    const uint64_t oscId = doc.addNode(reg, "osc.basic", 40.0f, 40.0f, false);
    REQUIRE(oscId != 0);
    const uint64_t outId = doc.addNode(reg, "core.audio_out", 400.0f, 40.0f, false);
    REQUIRE(outId != 0);
    REQUIRE(doc.addCable(SignalType::Audio, oscId, 0, outId, 0, false) != 0);

    // 1 exposed knob ("level")
    SceneWidgetModel exposedKnob;
    exposedKnob.kind = SceneWidgetKind::RotaryKnob;
    exposedKnob.label = "Level";
    exposedKnob.binding.targetNodeId = oscId;
    exposedKnob.binding.targetParamName = "level";
    exposedKnob.binding.exposedParamId = "Level";
    exposedKnob.binding.dawSlotIndex = 0;
    exposedKnob.binding.minValue = 0.0f;
    exposedKnob.binding.maxValue = 1.0f;
    REQUIRE(doc.addSceneWidget(std::move(exposedKnob), false) != 0);

    // 1 non-exposed slider ("pulseWidth", unbound DAW slot / no exposedParamId)
    SceneWidgetModel unexposedPw;
    unexposedPw.kind = SceneWidgetKind::HorizontalSlider;
    unexposedPw.label = "PW";
    unexposedPw.binding.targetNodeId = oscId;
    unexposedPw.binding.targetParamName = "pulseWidth";
    unexposedPw.binding.dawSlotIndex = -1;
    unexposedPw.binding.minValue = 0.05f;
    unexposedPw.binding.maxValue = 0.95f;
    const uint64_t pwWidgetId = doc.addSceneWidget(std::move(unexposedPw), false);
    REQUIRE(pwWidgetId != 0);

    // 1 TextInput widget
    SceneWidgetModel textWidget;
    textWidget.kind = SceneWidgetKind::TextInput;
    textWidget.label = "Warm Sub Notes";
    const uint64_t textWidgetId = doc.addSceneWidget(std::move(textWidget), false);
    REQUIRE(textWidgetId != 0);

    REQUIRE(doc.setNodeParam(oscId, "level", 0.35f, false));
    REQUIRE(doc.setNodeParam(oscId, "pulseWidth", 0.72f, false));

    FactoryPresetSpec presetSpec;
    presetSpec.id = "p_c2";
    presetSpec.name = "Rich Pulse";
    presetSpec.category = "Bass";
    presetSpec.author = "QA";
    const auto cap = captureFactoryPreset(doc, presetSpec);
    REQUIRE(cap.exposedCaptured == 1);
    REQUIRE(presetSpec.widgets.size() == 2); // unexposedPw + textWidget (exposedKnob is in params)

    FactoryPresetBank bank;
    REQUIRE(bank.addPreset(presetSpec));
    doc.setExportFactoryBank(bank, false);

    ExportRequest req;
    req.outputDir = std::filesystem::temp_directory_path() / "plugit_phase7_c2_widgets";
    const auto report = ExportValidator::validate(doc, req);
    REQUIRE(report.valid);
    const std::string header = ManifestCodegen::renderManifestHeader(report);
    REQUIRE(header.find("FactoryPresetWidgetSpec") != std::string::npos);
    REQUIRE(header.find("kFactoryPresetWidgets_0") != std::string::npos);
    REQUIRE(header.find("Warm Sub Notes") != std::string::npos);

    // Mutate patch to different starting values before constructing exported processor.
    REQUIRE(doc.setNodeParam(oscId, "level", 0.9f, false));
    REQUIRE(doc.setNodeParam(oscId, "pulseWidth", 0.15f, false));
    doc.scene().findWidget(textWidgetId)->label = "Default Label";
    const std::string patchJson = doc.toJson().dump();

    std::vector<ExportedParamDesc> params;
    for (const auto& ep : report.exposedParameters) {
        params.push_back(ExportedParamDesc{
            ep.exposedParamId.c_str(), ep.label.c_str(), ep.targetNodeId, ep.targetParamName.c_str(),
            ep.minValue, ep.maxValue, ep.defaultValue, ep.skew, ep.unit.c_str(), ep.step});
    }

    ExportedPresetDesc exportedPreset;
    exportedPreset.id = presetSpec.id.c_str();
    exportedPreset.name = presetSpec.name.c_str();
    exportedPreset.category = presetSpec.category.c_str();
    exportedPreset.author = presetSpec.author.c_str();
    for (const auto& pv : presetSpec.params)
        exportedPreset.values.push_back({pv.exposedId.c_str(), pv.normalizedValue});
    for (const auto& wv : presetSpec.widgets) {
        exportedPreset.widgets.push_back({
            wv.widgetId, wv.targetParamName.c_str(), wv.value, wv.textValue.c_str(), wv.hasTextValue});
    }

    ExportedPluginSpec spec;
    spec.pluginName = "C2WidgetRecall";
    spec.patchJson = patchJson;
    spec.registerNodesFn = &registerAllBuiltinNodes;
    spec.parameters = std::move(params);
    spec.presets.push_back(std::move(exportedPreset));
    spec.defaultPresetIndex = -1;

    PlugitExportedProcessor exported(std::move(spec));
    exported.prepareToPlay(48000.0, 256);

    GestureRecorderListener listener;
    exported.addListener(&listener);

    REQUIRE(exported.applyRuntimeFactoryPreset("p_c2"));
    REQUIRE(listener.begins == 1);
    REQUIRE(listener.ends == 1);
    REQUIRE(listener.openGestures == 0);

    {
        std::lock_guard<std::mutex> lock(exported.modelMutex());
        const auto* osc = exported.patchDocument().findNodeRecursive(oscId);
        REQUIRE(osc != nullptr);
        REQUIRE(osc->params.at("level") == Catch::Approx(0.35f).margin(1.0e-5f));
        REQUIRE(osc->params.at("pulseWidth") == Catch::Approx(0.72f).margin(1.0e-5f));
        REQUIRE(exported.patchDocument().scene().findWidget(textWidgetId)->label == "Warm Sub Notes");
    }

    juce::AudioBuffer<float> buf(2, 256);
    juce::MidiBuffer midi;
    buf.clear();
    {
        plugit::testing::ScopedNoAllocs guard;
        exported.processBlock(buf, midi);
        REQUIRE(guard.count() == 0);
    }
    exported.removeListener(&listener);
}

TEST_CASE("Phase 7 C2: InlineRecorderNodeView uses real meter telemetry and full reveal path (7.82)",
          "[phase7][c2]")
{
    juce::ScopedJuceInitialiser_GUI juceInit;
    PlugitAudioProcessor proc;
    registerAllBuiltinNodes(proc.registry());
    uint64_t recId = 0;
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        recId = proc.patchDocument().addNode(proc.registry(), "util.recorder", 80.0f, 80.0f, false);
        REQUIRE(recId != 0);
    }
    proc.prepareToPlay(48000.0, kSubBlockSize);

    const auto dir = std::filesystem::temp_directory_path() / "plugit_c2_inline_rec";
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);

    RecorderNode* recPtr = nullptr;
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        recPtr = dynamic_cast<RecorderNode*>(proc.patchDocument().findNodeRecursive(recId)->processor.get());
        REQUIRE(recPtr != nullptr);
        recPtr->setDestination(dir, "inline_take");
    }

    InlineRecorderNodeView view(proc, recId);
    view.setSize(240, 88);
    view.refreshNow();
    for (float b : view.meterBins())
        REQUIRE(b == 0.0f);

    std::array<std::array<float, kSubBlockSize>, 12> inStorage{};
    std::array<std::array<float, kSubBlockSize>, 4> outStorage{};
    std::array<DataAtom, kMaxEventsPerSubBlock> dataBuf{};
    size_t dataCount = 0;
    std::array<PortView, 12> inputs{};
    std::array<PortView, 5> outputs{};
    for (size_t i = 0; i < 12; ++i) {
        inputs[i] = PortView{i < 8 ? SignalType::Audio : SignalType::CV, std::span<float>(inStorage[i])};
    }
    for (size_t i = 0; i < 4; ++i)
        outputs[i] = PortView{SignalType::CV, std::span<float>(outStorage[i])};
    outputs[4] = PortView{SignalType::Data, {}, {}, nullptr, std::span<DataAtom>(dataBuf), &dataCount};

    std::fill(inStorage[0].begin(), inStorage[0].end(), 0.75f);
    std::fill(inStorage[8].begin(), inStorage[8].end(), 1.0f);  // Arm
    std::fill(inStorage[9].begin(), inStorage[9].end(), 1.0f);  // Record
    ProcessContext ctx{};
    ctx.sampleRate = 48000.0;
    ctx.numSamples = kSubBlockSize;

    for (int b = 0; b < 8; ++b)
        recPtr->processSubBlock(ctx, inputs, outputs);
    std::fill(inStorage[10].begin(), inStorage[10].end(), 1.0f); // Stop
    recPtr->processSubBlock(ctx, inputs, outputs);
    REQUIRE(recPtr->waitForIdle(4000));

    view.refreshNow();
    float maxBin = 0.0f;
    for (float v : view.meterBins())
        maxBin = std::max(maxBin, v);
    REQUIRE(maxBin == Catch::Approx(0.75f).margin(1.0e-4f));
    REQUIRE(view.revealFilePath() == recPtr->lastFilePath());
    REQUIRE(view.revealFilePath().parent_path() == dir);

    juce::Image img(juce::Image::ARGB, 240, 88, true);
    juce::Graphics g(img);
    view.paintEntireComponent(g, false);

    std::filesystem::remove_all(dir, ec);
}

TEST_CASE("Phase 7 C2: RecorderNode fills all 64 CV samples and emits File Data pin events (7.83)",
          "[phase7][c2]")
{
    const auto dir = std::filesystem::temp_directory_path() / "plugit_c2_cv_data";
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);

    RecorderNode rec;
    rec.prepare(48000.0, kSubBlockSize);
    rec.setDestination(dir, "cvtest");
    rec.setParameter(1, 2.0f);

    std::array<std::array<float, kSubBlockSize>, 12> inStorage{};
    std::array<std::array<float, kSubBlockSize>, 4> outStorage{};
    std::array<DataAtom, kMaxEventsPerSubBlock> dataBuf{};
    size_t dataCount = 0;
    std::array<PortView, 12> inputs{};
    std::array<PortView, 5> outputs{};
    for (size_t i = 0; i < 12; ++i)
        inputs[i] = PortView{i < 8 ? SignalType::Audio : SignalType::CV, std::span<float>(inStorage[i])};
    for (size_t i = 0; i < 4; ++i)
        outputs[i] = PortView{SignalType::CV, std::span<float>(outStorage[i])};
    outputs[4] = PortView{SignalType::Data, {}, {}, nullptr, std::span<DataAtom>(dataBuf), &dataCount};

    std::fill(inStorage[0].begin(), inStorage[0].end(), 0.25f);
    std::fill(inStorage[8].begin(), inStorage[8].end(), 1.0f);
    std::fill(inStorage[9].begin(), inStorage[9].end(), 1.0f);

    ProcessContext ctx{};
    ctx.sampleRate = 48000.0;
    ctx.numSamples = kSubBlockSize;

    size_t totalDataAtoms = 0;
    for (int b = 0; b < 8; ++b) {
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
        plugit::testing::ScopedNoAllocs guard;
        rec.processSubBlock(ctx, inputs, outputs);
        REQUIRE(guard.count() == 0);
        totalDataAtoms += dataCount;
        for (size_t i = 0; i < kSubBlockSize; ++i) {
            REQUIRE(outStorage[0][i] == 1.0f);
            REQUIRE(outStorage[1][i] == outStorage[1][0]);
            REQUIRE(outStorage[2][i] == outStorage[2][0]);
            REQUIRE(outStorage[3][i] == outStorage[3][0]);
        }
    }
    REQUIRE(totalDataAtoms >= 1); // take start emitted on File Data pin

    std::fill(inStorage[10].begin(), inStorage[10].end(), 1.0f);
    rec.processSubBlock(ctx, inputs, outputs);
    REQUIRE(rec.waitForIdle(4000));
    rec.processSubBlock(ctx, inputs, outputs);
    totalDataAtoms += dataCount;
    REQUIRE(totalDataAtoms >= 2); // take close emitted on File Data pin

    std::filesystem::remove_all(dir, ec);
}

TEST_CASE("Phase 7 C2: WavStreamWriter produces compliant ds64 RF64 headers and unclamped Float32 (7.84)",
          "[phase7][c2]")
{
    const uint64_t fiveGb = 5ull * 1024ull * 1024ull * 1024ull;
    const auto hdr = WavStreamWriter::buildHeaderBytes(fiveGb, 48000.0, 2, WavStreamWriter::Format::Float32);
    REQUIRE(std::memcmp(hdr.data(), "RF64", 4) == 0);
    REQUIRE(rd32(hdr.data(), 4) == 0xFFFFFFFFu);
    REQUIRE(std::memcmp(hdr.data() + 8, "WAVE", 4) == 0);
    REQUIRE(std::memcmp(hdr.data() + 12, "ds64", 4) == 0);
    REQUIRE(rd32(hdr.data(), 16) == 28u);
    REQUIRE(rd64(hdr.data(), 20) == fiveGb + (WavStreamWriter::kReservedHeaderBytes - 8u));
    REQUIRE(rd64(hdr.data(), 28) == fiveGb);
    REQUIRE(rd64(hdr.data(), 36) == fiveGb / 8u);
    REQUIRE(rd32(hdr.data(), 44) == 0u);
    REQUIRE(std::memcmp(hdr.data() + 48, "fmt ", 4) == 0);
    REQUIRE(rd32(hdr.data(), 52) == 16u);
    REQUIRE(rd16(hdr.data(), 56) == 3u);
    REQUIRE(rd16(hdr.data(), 58) == 2u);
    REQUIRE(std::memcmp(hdr.data() + 72, "data", 4) == 0);
    REQUIRE(rd32(hdr.data(), 76) == 0xFFFFFFFFu);

    // Unclamped +6 dBFS Float32 write + NaN sanitize round-trip
    const auto path = std::filesystem::temp_directory_path() / "plugit_c2_float32_headroom.wav";
    std::error_code ec;
    std::filesystem::remove(path, ec);

    {
        WavStreamWriter w;
        REQUIRE(w.open(path, 48000.0, 1, WavStreamWriter::Format::Float32));
        const float samples[4] = {2.0f, -1.75f, std::numeric_limits<float>::quiet_NaN(), 0.5f};
        REQUIRE(w.appendInterleaved(samples, 4));
        REQUIRE(w.close());
    }

    std::ifstream in(path, std::ios::binary);
    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    REQUIRE(bytes.size() == WavStreamWriter::kReservedHeaderBytes + 16u);
    REQUIRE(std::memcmp(bytes.data(), "RIFF", 4) == 0);
    REQUIRE(std::memcmp(bytes.data() + 12, "JUNK", 4) == 0);
    REQUIRE(std::memcmp(bytes.data() + 72, "data", 4) == 0);
    REQUIRE(rd32(bytes.data(), 76) == 16u);

    float decoded[4]{};
    std::memcpy(decoded, bytes.data() + WavStreamWriter::kReservedHeaderBytes, 16u);
    REQUIRE(decoded[0] == Catch::Approx(2.0f));
    REQUIRE(decoded[1] == Catch::Approx(-1.75f));
    REQUIRE(decoded[2] == 0.0f);
    REQUIRE(decoded[3] == Catch::Approx(0.5f));

    in.close();
    std::filesystem::remove(path, ec);
}

TEST_CASE("Phase 7 C2: ExportDialogComponent gates Factory Presets row on Phase7FeatureFlags (7.85)",
          "[phase7][c2]")
{
    juce::ScopedJuceInitialiser_GUI juceInit;
    PlugitAudioProcessor proc;

    StudioPreferences prefsOff;
    prefsOff.phase7.factoryPresetBank = false;
    ExportDialogComponent dlgOff(proc, &prefsOff);
    dlgOff.setSize(860, 620);
    REQUIRE_FALSE(dlgOff.isFactoryPresetRowVisible());

    StudioPreferences prefsOn;
    prefsOn.phase7.factoryPresetBank = true;
    ExportDialogComponent dlgOn(proc, &prefsOn);
    dlgOn.setSize(860, 620);
    REQUIRE(dlgOn.isFactoryPresetRowVisible());
}
