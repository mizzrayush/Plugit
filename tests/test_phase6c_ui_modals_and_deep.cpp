#include <catch2/catch_test_macros.hpp>
#include <juce_events/juce_events.h>
#include "plugit/editor/AssistDiffDialogComponent.h"
#include "plugit/editor/AssistDrawerComponent.h"
#include "plugit/editor/LabDrawerComponent.h"
#include "plugit/editor/SettingsAiAssistTab.h"
#include "plugit/editor/StandaloneAudioBridge.h"
#include "plugit/editor/StudioEditor.h"
#include "plugit/editor/StyleEditorModalComponent.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include <filesystem>

using namespace plugit::editor;
using namespace plugit::model;
using namespace plugit::nodes;

namespace {
struct DeepUi6CGuard {
    std::unique_ptr<juce::ScopedJuceInitialiser_GUI> init;
    DeepUi6CGuard()
    {
        if (juce::MessageManager::getInstanceWithoutCreating() == nullptr)
            init = std::make_unique<juce::ScopedJuceInitialiser_GUI>();
    }
};
} // namespace

TEST_CASE("Phase 6C UI Modals: AssistDiffDialogComponent previews diff, auditions MIDI & applies 1 Undo", "[phase6c][ui][diff]")
{
    DeepUi6CGuard guard;
    plugit::runtime::PlugitAudioProcessor proc;
    registerAllBuiltinNodes(proc.registry());
    proc.prepareToPlay(48000.0, 64);

    StudioPreferences prefs;
    prefs.suppressDiskSave = true;
    prefs.assistEngineMode = "Deterministic";
    prefs.assistByokProvider = "Offline";
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        LabRecipe baseR;
        baseR.source = LabSourceType::Subtractive;
        baseR.seed = 9001;
        LabGenerator::generate(proc.patchDocument(), nullptr, 0, baseR, proc.registry(), false);
    }

    AssistExecutionOptions opts;
    opts.effort = AssistEffortTier::Standard;
    AssistDiffDialogComponent dlg(proc, prefs, "add phaser and shimmer reverb", opts);
    dlg.setSize(760, 520);

    REQUIRE(dlg.previewRecord().validation.valid);
    REQUIRE(dlg.patchDiff().addedNodes.size() >= 1);
    REQUIRE(dlg.renderedLineCount() >= 1);

    dlg.auditionNote(); // Safely queues MIDI into lock-free FIFO without alloc/crash
    bool appliedCb = false;
    dlg.onApplied = [&](const AssistTurnRecord&) { appliedCb = true; };
    dlg.applyCandidateToStudio();
    REQUIRE(appliedCb);
    REQUIRE(proc.patchDocument().canUndo());
}

TEST_CASE("Phase 6C UI Modals: StyleEditorModalComponent edits hex/prose rules, lints YAML & hot-reloads", "[phase6c][ui][stylemodal]")
{
    DeepUi6CGuard guard;
    const auto dir = std::filesystem::temp_directory_path() / "plugit_test_style_editor_modal";
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);

    StudioPreferences prefs;
    prefs.suppressDiskSave = true;
    prefs.assistEngineMode = "Deterministic";
    prefs.assistByokProvider = "Offline";
    REQUIRE_FALSE(prefs.assistStyleEnabled);
    StyleEditorModalComponent editor(prefs, dir);
    editor.setSize(780, 560);

    editor.applyBuiltinStarter("warm_hardware");
    REQUIRE(editor.loadedProfile().styleFileFound);
    REQUIRE_FALSE(editor.hasYamlFenceWarning());

    bool savedCb = false;
    editor.onSaved = [&](const StyleProfile& prof) {
        savedCb = true;
        REQUIRE(prof.styleFileFound);
        REQUIRE(prof.folderExists);
    };
    REQUIRE(editor.saveToDiskAndReload());
    REQUIRE(savedCb);
    REQUIRE(std::filesystem::exists(dir / "style.md", ec));
    REQUIRE(prefs.assistStyleFolder == dir.string());

    std::filesystem::remove_all(dir, ec);
}

TEST_CASE("Phase 6C Deep UI: LabDrawer Presets, AssistDrawer callbacks, SettingsAiAssistTab & StudioEditor overlays", "[phase6c][ui][deep]")
{
    DeepUi6CGuard guard;
    plugit::runtime::PlugitAudioProcessor proc;
    registerAllBuiltinNodes(proc.registry());
    proc.prepareToPlay(48000.0, 64);

    StudioPreferences prefs;
    prefs.suppressDiskSave = true;
    prefs.skipWelcomeOnStartup = true;
    prefs.assistEngineMode = "Deterministic";
    prefs.assistByokProvider = "Offline";

    LabDrawerComponent lab(proc, prefs);
    lab.setSize(284, 640);
    lab.applyPresetById("acid_303_mono");
    REQUIRE_FALSE(lab.areVoiceButtonsEnabled());
    REQUIRE(lab.currentRecipe().mode == LabMode::Instrument);

    lab.applyPresetById("dub_echo_rack");
    REQUIRE(lab.currentRecipe().mode == LabMode::FxChain);
    REQUIRE(lab.currentRecipe().wrapFxInSubgraph);

    lab.triggerGenerate();
    REQUIRE(lab.lastSummary().success);
    REQUIRE(lab.lastSummary().sanity.nonSilent);

    AssistDrawerComponent assist(proc, prefs);
    assist.setSize(300, 640);
    REQUIRE_FALSE(AssistEngine::examplePrompts().empty());
    assist.setPromptText(AssistEngine::examplePrompts().front().second);
    assist.submitPrompt(false);
    REQUIRE(assist.history().size() == 1);

    SettingsAiAssistTab tab(prefs, proc);
    tab.setSize(620, 480);
    tab.applyPreferences();
    REQUIRE(prefs.assistByokProvider == "Offline");

    StudioEditor studio(proc);
    studio.setSize(1280, 760);
    studio.closeWelcomeModal();
    studio.openLeftDrawer(LeftRailComponent::ToolTab::Assist);
    REQUIRE(studio.activeLeftDrawer() == LeftRailComponent::ToolTab::Assist);
    REQUIRE_FALSE(studio.hasBlockingModalOverlay());

    // Wave 3 Lab Variation +/-15% + A/B seed revert
    const uint32_t seedBefore = lab.currentSeed();
    lab.triggerVariation();
    REQUIRE(lab.hasPrevSeed());
    const uint32_t seedVaried = lab.currentSeed();
    REQUIRE(seedVaried != seedBefore);
    lab.toggleAbSeed();
    REQUIRE(lab.lastSummary().success);

    // Wave 3 Assist clickable swatches (left-click copy + right-click restyle)
    REQUIRE(assist.renderedSwatchCount() >= 5);
    REQUIRE(assist.clickSwatchAtIndex(0, false));
    REQUIRE(assist.lastSwatchActionText().startsWith("Copied #"));
    REQUIRE(assist.clickSwatchAtIndex(1, true));
    REQUIRE(assist.lastSwatchActionText().startsWith("Restyled #"));
    REQUIRE(assist.history().size() == 2);
}

TEST_CASE("StandaloneAudioBridge close confirmation guard and preferences disk isolation", "[phase6c][ui]")
{
    DeepUi6CGuard guiGuard;

    // 1. Default handler runs proceedToClose immediately.
    StandaloneAudioBridge::setCloseConfirmHandler({});
    int closedCount = 0;
    StandaloneAudioBridge::requestCloseWithConfirm([&]() { ++closedCount; });
    REQUIRE(closedCount == 1);

    // 2. StudioEditor registers/unregisters close handler cleanly across lifetime.
    plugit::runtime::PlugitAudioProcessor proc;
    registerAllBuiltinNodes(proc.registry());
    proc.prepareToPlay(48000.0, 256);

    auto studio = std::make_unique<StudioEditor>(proc);
    studio->setSize(1280, 760);
    REQUIRE_FALSE(studio->isDocumentDirty());

    StandaloneAudioBridge::requestCloseWithConfirm([&]() { ++closedCount; });
    REQUIRE(closedCount == 2);

    // Mutate document to become dirty and verify headless requestCloseWithConfirm path remains non-blocking.
    {
        std::lock_guard<std::mutex> lk(proc.modelMutex());
        const uint64_t nid = proc.patchDocument().addNode(proc.registry(), "core.audio_out", 240.0f, 240.0f, true);
        REQUIRE(nid != 0);
    }
    REQUIRE(studio->isDocumentDirty());
    StandaloneAudioBridge::requestCloseWithConfirm([&]() { ++closedCount; });
    REQUIRE(closedCount == 3);

    // After ~StudioEditor(), handler must be unregistered cleanly (never dangling).
    studio.reset();
    StandaloneAudioBridge::requestCloseWithConfirm([&]() { ++closedCount; });
    REQUIRE(closedCount == 4);

    // 3. Simulating "Cancel" in a close confirmation handler blocks proceedToClose.
    StandaloneAudioBridge::setCloseConfirmHandler([](std::function<void()> /*proceedToClose*/) {
        // User chose Cancel: intentionally do not invoke proceedToClose.
    });
    StandaloneAudioBridge::requestCloseWithConfirm([&]() { ++closedCount; });
    REQUIRE(closedCount == 4);
    StandaloneAudioBridge::setCloseConfirmHandler({});

    // 4. StudioPreferences suppressDiskSave isolates %APPDATA% during parallel tests.
    const auto prefsFile = StudioPreferences::prefsFile();
    const bool existedBefore = prefsFile.existsAsFile();
    const auto mtimeBefore = existedBefore ? prefsFile.getLastModificationTime() : juce::Time{};

    StudioPreferences isolated;
    isolated.suppressDiskSave = true;
    isolated.assistEngineMode = "Local";
    isolated.assistByokProvider = "LocalGguf";
    isolated.save();

    REQUIRE(prefsFile.existsAsFile() == existedBefore);
    if (existedBefore)
        REQUIRE(prefsFile.getLastModificationTime() == mtimeBefore);
}
