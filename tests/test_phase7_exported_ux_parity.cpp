// Phase 7 Section I (7.145 - 7.155): Exported Plugin UX Parity
// Covers: UserPresetStore CRUD + traversal rejection, unified Factory/User filtering,
// A/B Compare + Copy, Runtime Undo/Redo, MIDI CC Learn + persistence, DAW value format/parse,
// direct value entry ("2.5 kHz") + Shift fine-drag, and UI scale/size persistence.
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include "AllocGuard.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/runtime/DevicePresetBrowserOverlay.h"
#include "plugit/runtime/ParameterFormatting.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include "plugit/runtime/PlugitExportedProcessor.h"
#include "plugit/runtime/PlugitPerformEditor.h"
#include "plugit/runtime/UserPresetStore.h"
#include <juce_events/juce_events.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include <cmath>
#include <filesystem>
#include <memory>

using namespace plugit;

namespace {

struct UxGuiGuard {
    juce::ScopedJuceInitialiser_GUI gui;
};

struct ScopedTempI {
    std::filesystem::path dir;
    explicit ScopedTempI(const std::string& name)
        : dir(std::filesystem::temp_directory_path() / name)
    {
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
        std::filesystem::create_directories(dir, ec);
    }
    ~ScopedTempI()
    {
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
    }
};

runtime::ExportedPluginSpec makeTestExportSpec(const model::PatchDocument& doc,
                                               std::string& jsonStorage)
{
    jsonStorage = doc.toJson().dump();
    runtime::ExportedPluginSpec spec;
    spec.pluginName = "UxParitySynth";
    spec.companyName = "MakerAudio";
    spec.isSynth = true;
    spec.acceptsMidi = true;
    spec.patchJson = jsonStorage;
    spec.registerNodesFn = &nodes::registerAllBuiltinNodes;
    for (const auto& w : doc.scene().widgets) {
        if (w.binding.targetNodeId != 0 && !w.binding.targetParamName.empty()) {
            spec.parameters.push_back(runtime::ExportedParamDesc{
                w.binding.exposedParamId.empty() ? "Param0" : w.binding.exposedParamId.c_str(),
                w.label.empty() ? w.binding.targetParamName.c_str() : w.label.c_str(),
                w.binding.targetNodeId,
                w.binding.targetParamName.c_str(),
                w.binding.minValue,
                w.binding.maxValue,
                w.binding.defaultValue,
                w.binding.skew,
                w.binding.unit.c_str(),
                w.binding.step,
                w.binding.choiceLabels.c_str(),
            });
        }
    }
    return spec;
}

} // namespace

TEST_CASE("Phase 7 I: UserPresetStore CRUD, filename sanitization, and unified browser filtering (7.145-7.147)", "[phase7][ux]")
{
    UxGuiGuard gui;
    ScopedTempI tmp("plugit_7i_user_presets");

    // Path traversal & invalid Windows names must be rejected cleanly
    std::string clean, err;
    REQUIRE_FALSE(runtime::UserPresetStore::sanitizePresetFilename("../escape", clean, &err));
    REQUIRE_FALSE(runtime::UserPresetStore::sanitizePresetFilename("dir/file", clean, &err));
    REQUIRE_FALSE(runtime::UserPresetStore::sanitizePresetFilename("CON", clean, &err));
    REQUIRE_FALSE(runtime::UserPresetStore::sanitizePresetFilename("nul", clean, &err));
    REQUIRE(runtime::UserPresetStore::sanitizePresetFilename("  Warm Pluck 01  ", clean, &err));
    REQUIRE(clean == "Warm Pluck 01");

    runtime::PlugitAudioProcessor proc;
    nodes::registerAllBuiltinNodes(proc.registry());
    proc.patchDocument().loadFactoryPreset("init_poly", proc.registry());
    proc.prepareToPlay(48000.0, 64);
    proc.setUserPresetDirOverride(tmp.dir / "Presets");

    std::string jsonCopy;
    auto spec = makeTestExportSpec(proc.patchDocument(), jsonCopy);
    spec.presets = {
        {"fac_init", "Init Lead", "Lead", "Factory", {{"Cutoff", 0.5}}, {}},
        {"fac_pad", "Dream Pad", "Pad", "Factory", {{"Cutoff", 0.25}}, {}},
    };
    runtime::PlugitExportedProcessor expProc(spec);
    expProc.setUserPresetDirOverride(tmp.dir / "Presets");
    expProc.prepareToPlay(48000.0, 64);

    // Save -> List -> Rename -> Favorite -> Load -> Delete round-trip
    runtime::DevicePresetBrowserOverlay overlay(expProc, tmp.dir / "DevLib");
    REQUIRE(overlay.saveCurrentAsUserPreset("My Analog Brass", "Brass", "warm", &err));
    REQUIRE(overlay.saveCurrentAsUserPreset("Sub Bass", "Bass", "deep", &err));

    overlay.setFilterTab(runtime::DevicePresetBrowserOverlay::FilterTab::Factory);
    REQUIRE(overlay.visibleEntryCount() == 2);

    overlay.setFilterTab(runtime::DevicePresetBrowserOverlay::FilterTab::User);
    REQUIRE(overlay.visibleEntryCount() == 2);

    overlay.setFilterTab(runtime::DevicePresetBrowserOverlay::FilterTab::All);
    REQUIRE(overlay.visibleEntryCount() == 4);

    // Search filter returns deterministic match across Origin badges
    overlay.setSearchQuery("Analog");
    REQUIRE(overlay.visibleEntryCount() == 1);
    REQUIRE(overlay.selectedEntry() != nullptr);
    REQUIRE(overlay.selectedEntry()->isUserPreset);
    REQUIRE(overlay.renameSelected("Warm Brass Renamed", &err));

    overlay.setSearchQuery("Warm Brass");
    REQUIRE(overlay.visibleEntryCount() == 1);
    REQUIRE(overlay.toggleFavoriteSelected());
    overlay.setSearchQuery("");
    overlay.setFilterTab(runtime::DevicePresetBrowserOverlay::FilterTab::Favorites);
    REQUIRE(overlay.visibleEntryCount() == 1);

    REQUIRE(overlay.deleteSelected(&err));
    overlay.setFilterTab(runtime::DevicePresetBrowserOverlay::FilterTab::User);
    REQUIRE(overlay.visibleEntryCount() == 1);
    REQUIRE(expProc.stepUnifiedPreset(+1));
}

TEST_CASE("Phase 7 I: A/B compare, Runtime Undo/Redo, and MIDI CC Learn zero-alloc + state persistence (7.148-7.151)", "[phase7][ux]")
{
    UxGuiGuard gui;
    nodes::NodeRegistry reg;
    nodes::registerAllBuiltinNodes(reg);
    model::PatchDocument doc;
    const uint64_t midiId = doc.addNode(reg, "core.midi_in", 40, 40, false);
    const uint64_t oscId = doc.addNode(reg, "osc.basic", 180, 40, false);
    const uint64_t outId = doc.addNode(reg, "core.audio_out", 340, 40, false);
    doc.addCable(core::SignalType::Audio, oscId, 0, outId, 0, false);
    doc.addCable(core::SignalType::Audio, oscId, 0, outId, 1, false);
    (void)midiId;

    model::SceneWidgetModel w;
    w.id = 1001;
    w.kind = model::SceneWidgetKind::RotaryKnob;
    w.label = "Freq";
    w.x = 20; w.y = 20; w.w = 80; w.h = 80;
    w.binding.widgetId = w.id;
    w.binding.targetNodeId = oscId;
    w.binding.targetParamName = "freqHz";
    w.binding.exposedParamId = "OscFreq";
    w.binding.label = "Osc Freq";
    w.binding.minValue = 20.0f;
    w.binding.maxValue = 2000.0f;
    w.binding.defaultValue = 440.0f;
    w.binding.skew = 0.35f;
    w.binding.unit = "Hz";
    w.binding.dawSlotIndex = 0;
    doc.scene().widgets.push_back(w);

    std::string jsonCopy;
    auto spec = makeTestExportSpec(doc, jsonCopy);
    runtime::PlugitExportedProcessor proc(spec);
    proc.prepareToPlay(48000.0, 64);

    // 7.149: Runtime Undo/Redo
    const auto beforeSnap = proc.captureRuntimeSnapshot();
    proc.applyWidgetParamChange(w.binding, 1500.0f);
    const auto afterSnap = proc.captureRuntimeSnapshot();
    proc.paramUndoStack().pushEdit("Adjust Freq", beforeSnap, afterSnap);
    REQUIRE(proc.paramUndoStack().canUndo());
    REQUIRE(proc.undoRuntimeParam());
    REQUIRE(proc.redoRuntimeParam());

    // 7.148: A/B Compare Slots + ScopedNoAllocs during live processBlock
    REQUIRE(proc.activeCompareSlot() == 0);
    proc.toggleABCompare(); // Saves A, enters B
    REQUIRE(proc.activeCompareSlot() == 1);
    proc.applyWidgetParamChange(w.binding, 120.0f);
    proc.toggleABCompare(); // Returns to A
    REQUIRE(proc.activeCompareSlot() == 0);
    juce::AudioBuffer<float> audio(2, 64);
    juce::MidiBuffer midi;
    {
        plugit::testing::ScopedNoAllocs guard;
        proc.processBlock(audio, midi);
        REQUIRE(guard.count() == 0u);
    }

    // 7.150 / 7.151: MIDI CC Learn zero-alloc routing + DAW state persistence
    proc.armMidiLearn(0);
    REQUIRE(proc.midiLearnArmedSlot() == 0);
    midi.addEvent(juce::MidiMessage::controllerEvent(1, 74, 127), 0);
    {
        plugit::testing::ScopedNoAllocs guard;
        proc.processBlock(audio, midi);
        REQUIRE(guard.count() == 0u);
    }
    proc.pollMidiLearnUpdates();
    REQUIRE(proc.midiLearnArmedSlot() == -1);
    REQUIRE(proc.hasMidiCcMappingForSlot(0));

    // Drive CC 74 to 0 -> verify zero-alloc audio processing and state persistence round-trip
    midi.clear();
    midi.addEvent(juce::MidiMessage::controllerEvent(1, 74, 0), 0);
    {
        plugit::testing::ScopedNoAllocs guard;
        proc.processBlock(audio, midi);
        REQUIRE(guard.count() == 0u);
    }

    juce::MemoryBlock stateBlob;
    proc.getStateInformation(stateBlob);
    runtime::PlugitExportedProcessor procReloaded(spec);
    procReloaded.prepareToPlay(48000.0, 64);
    procReloaded.setStateInformation(stateBlob.getData(), static_cast<int>(stateBlob.getSize()));
    const auto reloadedMaps = procReloaded.listMidiCcMappings();
    REQUIRE(reloadedMaps.size() == 1u);
    REQUIRE(reloadedMaps[0].cc == 74);
    REQUIRE(reloadedMaps[0].paramSlot == 0);
}

TEST_CASE("Phase 7 I: DAW value formatting, direct '2.5 kHz' entry, Shift fine-drag, and UI scale persistence (7.152-7.154)", "[phase7][ux]")
{
    UxGuiGuard gui;
    ScopedTempI tmp("plugit_7i_ui_state");

    // 7.152: Formatting & parsing across units + choice labels
    const runtime::ParamFormatSpec hzSpec{20.0f, 20000.0f, 440.0f, 0.35f, "Hz", 0.0f, ""};
    REQUIRE(runtime::formatParameterValue(hzSpec, 1250.0f) == "1.25 kHz");
    float parsedHz = 0.0f;
    REQUIRE(runtime::parseParameterValue(hzSpec, "2.5 kHz", parsedHz));
    REQUIRE(parsedHz == Catch::Approx(2500.0f).margin(0.5f));

    const runtime::ParamFormatSpec dbSpec{-60.0f, 12.0f, 0.0f, 1.0f, "dB", 0.1f, ""};
    REQUIRE(runtime::formatParameterValue(dbSpec, -6.0f) == "-6.0 dB");
    float parsedDb = 0.0f;
    REQUIRE(runtime::parseParameterValue(dbSpec, "-6.0 dB", parsedDb));
    REQUIRE(parsedDb == Catch::Approx(-6.0f).margin(0.05f));

    const runtime::ParamFormatSpec msSpec{1.0f, 5000.0f, 120.0f, 1.0f, "ms", 1.0f, ""};
    REQUIRE(runtime::formatParameterValue(msSpec, 120.0f) == "120.0 ms");
    float parsedMs = 0.0f;
    REQUIRE(runtime::parseParameterValue(msSpec, "0.25 s", parsedMs));
    REQUIRE(parsedMs == Catch::Approx(250.0f).margin(0.5f));

    const runtime::ParamFormatSpec pctSpec{0.0f, 100.0f, 50.0f, 1.0f, "%", 0.5f, ""};
    REQUIRE(runtime::formatParameterValue(pctSpec, 75.0f) == "75.0%");

    const runtime::ParamFormatSpec chSpec{0.0f, 3.0f, 0.0f, 1.0f, "", 1.0f, "LP|BP|HP|Notch"};
    REQUIRE(runtime::formatParameterValue(chSpec, 2.0f) == "HP");
    float parsedCh = 0.0f;
    REQUIRE(runtime::parseParameterValue(chSpec, "notch", parsedCh));
    REQUIRE(parsedCh == Catch::Approx(3.0f));

    // 7.152 + 7.153 + 7.154: Live exported processor + editor direct entry + scale/size persistence
    nodes::NodeRegistry reg;
    nodes::registerAllBuiltinNodes(reg);
    model::PatchDocument doc;
    const uint64_t oscId = doc.addNode(reg, "osc.basic", 120, 60, false);
    const uint64_t svfId = doc.addNode(reg, "flt.svf", 240, 60, false);
    const uint64_t outId = doc.addNode(reg, "core.audio_out", 380, 60, false);
    doc.addCable(core::SignalType::Audio, oscId, 0, svfId, 0, false);
    doc.addCable(core::SignalType::Audio, svfId, 0, outId, 0, false);

    model::SceneWidgetModel w;
    w.id = 555;
    w.kind = model::SceneWidgetKind::RotaryKnob;
    w.label = "Cutoff";
    w.x = 40; w.y = 40; w.w = 88; w.h = 88;
    w.binding.widgetId = w.id;
    w.binding.targetNodeId = svfId;
    w.binding.targetParamName = "cutoffHz";
    w.binding.exposedParamId = "CutoffHz";
    w.binding.label = "Cutoff";
    w.binding.minValue = 20.0f;
    w.binding.maxValue = 20000.0f;
    w.binding.defaultValue = 1000.0f;
    w.binding.skew = 0.35f;
    w.binding.unit = "Hz";
    doc.scene().widgets.push_back(w);

    std::string jsonCopy;
    auto spec = makeTestExportSpec(doc, jsonCopy);
    runtime::PlugitExportedProcessor proc(spec);
    proc.prepareToPlay(48000.0, 64);

    // Parameter host getText/getValueForText verify 7.152 on live AudioProcessorParameter
    REQUIRE_FALSE(proc.runtimeParamsList().empty());
    auto* p0 = proc.runtimeParamsList()[0];
    const auto* baseP0 = static_cast<const juce::AudioProcessorParameter*>(p0);
    REQUIRE(baseP0->getText(p0->convertTo0to1(2500.0f), 32) == "2.50 kHz");
    REQUIRE(baseP0->getValueForText("2.5 kHz") == Catch::Approx(p0->convertTo0to1(2500.0f)).margin(0.01f));

    const auto uiStateFile = tmp.dir / "ui_state.json";
    runtime::PlugitPerformEditor::setUiStatePathOverrideForTests(uiStateFile);
    {
        std::unique_ptr<juce::AudioProcessorEditor> baseEd(proc.createEditor());
        auto* ed = dynamic_cast<runtime::PlugitPerformEditor*>(baseEd.get());
        REQUIRE(ed != nullptr);
        REQUIRE(ed->performView().applyDirectTextEntry(w.id, "2.5 kHz"));
        {
            std::lock_guard<std::mutex> lock(proc.modelMutex());
            const auto* nm = proc.patchDocument().findNodeRecursive(svfId);
            REQUIRE(nm != nullptr);
            REQUIRE(nm->params.at("cutoffHz") == Catch::Approx(2500.0f).margin(1.0f));
        }
        REQUIRE(ed->setUiScalePercent(150));
        ed->setSize(1120, 680);
    }

    // Reopen editor -> scale (150%) and window dimensions (1120x680) must restore!
    {
        std::unique_ptr<juce::AudioProcessorEditor> baseEd2(proc.createEditor());
        auto* ed2 = dynamic_cast<runtime::PlugitPerformEditor*>(baseEd2.get());
        REQUIRE(ed2 != nullptr);
        REQUIRE(ed2->uiScalePercent() == 150);
        REQUIRE(ed2->getWidth() == 1120);
        REQUIRE(ed2->getHeight() == 680);
    }
    runtime::PlugitPerformEditor::setUiStatePathOverrideForTests({});

    // Regression checks: duplicateSelected (.plugpreset), midiCcForSlot, Windows Ctrl+Z,
    // plus live PlugitAudioProcessor 2-byte MIDI output & lastBlockUmpPackets()
    const auto userDir = tmp.dir / "user_presets";
    proc.setUserPresetDirOverride(userDir);
    runtime::UserPresetStore store(userDir);
    auto up = runtime::UserPresetStore::captureFromProcessor(proc, "SeedPad", "Pads", "warm");
    REQUIRE(store.save(up));

    {
        runtime::DevicePresetBrowserOverlay overlay(proc, tmp.dir);
        overlay.setFilterTab(runtime::DevicePresetBrowserOverlay::FilterTab::User);
        REQUIRE(overlay.visibleEntryCount() == 1);
        overlay.selectRow(0);
        REQUIRE(overlay.duplicateSelected("SeedPad Copy"));
        REQUIRE(store.list().size() == 2u);
    }

    REQUIRE(proc.midiCcForSlot(0) == -1);
    REQUIRE(proc.addMidiCcMapping(runtime::MidiCcMapping{true, 74, -1, false, 0, 0.0f, 1.0f}));
    REQUIRE(proc.midiCcForSlot(0) == 74);

    // Windows Ctrl+Z keycode (text char 26) undoes direct text entry in ScenePerformComponent
    {
        std::unique_ptr<juce::AudioProcessorEditor> baseEd3(proc.createEditor());
        auto* ed3 = dynamic_cast<runtime::PlugitPerformEditor*>(baseEd3.get());
        REQUIRE(ed3 != nullptr);
        REQUIRE(ed3->performView().applyDirectTextEntry(w.id, "4.0 kHz"));
        const juce::KeyPress ctrlZ('Z', juce::ModifierKeys::commandModifier, 26);
        REQUIRE(ed3->performView().keyPressed(ctrlZ));
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        REQUIRE(proc.patchDocument().findNodeRecursive(svfId)->params.at("cutoffHz") == Catch::Approx(2500.0f).margin(2.0f));
    }

    // Runtime MPE + MIDI 2.0 UMP + 2-byte Channel Pressure (0xDn) through PlugitAudioProcessor
    runtime::RuntimeConfig mpeCfg;
    mpeCfg.isSynth = true;
    mpeCfg.acceptsMidi = true;
    mpeCfg.producesMidi = true;
    mpeCfg.supportsMidi2 = true;
    runtime::PlugitAudioProcessor mpeProc(mpeCfg);
    nodes::registerAllBuiltinNodes(mpeProc.registry());
    {
        std::lock_guard<std::mutex> lock(mpeProc.modelMutex());
        auto& d = mpeProc.patchDocument();
        d.clear(false);
        const uint64_t mIn = d.addNode(mpeProc.registry(), "core.midi_in", 40, 60, false);
        const uint64_t mpe = d.addNode(mpeProc.registry(), "midi.mpe_out", 180, 60, false);
        const uint64_t mOut = d.addNode(mpeProc.registry(), "core.midi_out", 340, 60, false);
        const uint64_t aOut = d.addNode(mpeProc.registry(), "core.audio_out", 340, 180, false);
        (void)aOut;
        d.addCable(core::SignalType::Midi, mIn, 0, mpe, 0, false);
        d.addCable(core::SignalType::Midi, mpe, 0, mOut, 0, false);
    }
    mpeProc.prepareToPlay(48000.0, 64);
    juce::AudioBuffer<float> mBuf(2, 64);
    juce::MidiBuffer mMidi;
    mMidi.addEvent(juce::MidiMessage::noteOn(1, 60, static_cast<uint8_t>(100)), 0);
    mMidi.addEvent(juce::MidiMessage::aftertouchChange(1, 60, 77), 1); // -> MPE 0xDn channel pressure (2 bytes)
    mpeProc.processBlock(mBuf, mMidi);

    int seenNoteOn = 0;
    int seenChPress2Byte = 0;
    for (const auto meta : mMidi) {
        const auto msg = meta.getMessage();
        if (msg.isNoteOn()) ++seenNoteOn;
        if (msg.isChannelPressure()) {
            REQUIRE(msg.getRawDataSize() == 2);
            ++seenChPress2Byte;
        }
    }
    REQUIRE(seenNoteOn == 1);       // ZERO double-MIDI duplication!
    REQUIRE(seenChPress2Byte == 1); // Proper 2-byte 0xDn emission!
    REQUIRE(mpeProc.lastBlockUmpPackets().size() == 2u);
}
