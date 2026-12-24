#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include "plugit/editor/AssistDrawerComponent.h"
#include "plugit/editor/AssistDiffDialogComponent.h"
#include "plugit/editor/BusMonitorDrawer.h"
#include "plugit/editor/StyleEditorModalComponent.h"
#include "plugit/editor/CanvasFloatingFindBar.h"
#include "plugit/editor/DatitIdeComponent.h"
#include "plugit/editor/DetachedPanelWindow.h"
#include "plugit/editor/ExportDialogComponent.h"
#include "plugit/editor/GraphDoctorDialog.h"
#include "plugit/editor/LabDrawerComponent.h"
#include "plugit/editor/LayoutMetrics.h"
#include "plugit/editor/LearnTutorialsDialog.h"
#include "plugit/editor/LeftRailComponent.h"
#include "plugit/editor/ModulePackDialog.h"
#include "plugit/editor/ModulesDrawerComponent.h"
#include "plugit/editor/NodeCanvasComponent.h"
#include "plugit/editor/NodeHelpWindow.h"
#include "plugit/editor/NodeInspectorComponent.h"
#include "plugit/editor/NodePaletteComponent.h"
#include "plugit/editor/NodesDrawerComponent.h"
#include "plugit/editor/PinnedScenePreviewWindow.h"
#include "plugit/editor/PlugitLookAndFeel.h"
#include "plugit/editor/PresetBrowserComponent.h"
#include "plugit/editor/SceneEditComponent.h"
#include "plugit/editor/SettingsDialogComponent.h"
#include "plugit/editor/ShortcutManager.h"
#include "plugit/editor/StudioPreferences.h"
#include "plugit/editor/UndoHistoryDrawerComponent.h"
#include "plugit/editor/BusMonitorDrawer.h"
#include "plugit/editor/GraphDoctorDialog.h"
#include "plugit/editor/Vst3HostWindow.h"
#include "plugit/editor/WelcomeModalComponent.h"
#include "plugit/runtime/ScenePerformComponent.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include <memory>

namespace plugit::editor {

class StudioEditor : public juce::AudioProcessorEditor,
                     public juce::DragAndDropContainer,
                     private juce::Timer {
public:
    explicit StudioEditor(runtime::PlugitAudioProcessor& processor);
    ~StudioEditor() override;

    void paint(juce::Graphics& g) override;
    void resized() override;
    void lookAndFeelChanged() override;
    void parentHierarchyChanged() override;
    bool keyPressed(const juce::KeyPress& key) override;
    bool keyStateChanged(bool isKeyDown) override;

    void refreshFromDocument();
    [[nodiscard]] bool hasBlockingModalOverlay() const noexcept
    {
        return welcomeOverlay_ != nullptr || settingsOverlay_ != nullptr || exportOverlay_ != nullptr
            || modulePackOverlay_ != nullptr || learnOverlay_ != nullptr || graphDoctorOverlay_ != nullptr
            || assistDiffOverlay_ != nullptr || styleEditorOverlay_ != nullptr;
    }
    [[nodiscard]] bool isScenePerformVisible() const noexcept { return scenePerform_.isVisible(); }
    void showWelcomeModal();
    void closeWelcomeModal();
    void openLeftDrawer(LeftRailComponent::ToolTab tab);
    [[nodiscard]] LeftRailComponent::ToolTab activeLeftDrawer() const noexcept { return leftDrawer_; }
    [[nodiscard]] int workspaceModeIndex() const noexcept { return static_cast<int>(mode_); }
    [[nodiscard]] const std::string& pendingCrashDumpNotice() const noexcept { return pendingCrashDumpNotice_; }
    [[nodiscard]] bool isDocumentDirty() const noexcept;

private:
    enum class WorkspaceMode { Patch = 0, SceneEdit = 1, Perform = 2, DatitIde = 3 };

    class MiniKeyboardBar;
    class PeakMeterBar;
    class SplitDividerBar;
    class VerticalDividerBar;
    class DockedPanelBar;

    void timerCallback() override;
    void configureTopLevelWindowButtons();
    void setWorkspaceMode(WorkspaceMode mode);
    void applyPreferences();
    void persistLayoutPreferences();
    void showPaletteAt(juce::Point<float> worldPos, juce::Point<int> localPos, uint64_t swapTargetNodeId = 0);
    void hidePalette();
    void showFindBar();
    void hideFindBar();
    void openNodeHelp(uint64_t nodeId);
    void openVst3HostWindow(uint64_t nodeId);
    void showVersionsMenu();
    void updateStatusLabel();
    void spawnNodeAtCanvasCenter(const std::string& typeId);
    void openPatchDialog();
    void savePatchInPlace(std::function<void()> onSaved = {});
    void savePatchDialog(std::function<void()> onSaved = {});
    void createNewProject();
    void confirmDiscardChangesThen(std::function<void()> action);
    void exportBundleDialog();
    void importSubgraphDialog();
    void cycleFactoryPreset(int delta);
    void openExportDialog();
    void closeExportDialog();
    void openModulePackDialog();
    void closeModulePackDialog();
    void openLearnTutorials();
    void closeLearnTutorials();
    void openGraphDoctor();
    void closeGraphDoctor();
    void openAssistDiffDialog(const std::string& prompt, const model::AssistExecutionOptions& opts);
    void closeAssistDiffDialog();
    void openStyleEditorModal(const std::filesystem::path& folder);
    void closeStyleEditorModal();
    void openContainerShowPanel(uint64_t nodeId);
    void pollMcpLiveInbox();
    void showSettingsModal();
    void closeSettingsModal();
    void retireOverlay(std::unique_ptr<juce::Component> dead);
    void showFileMenu();
    void showEditMenu();
    void showViewMenu();

    runtime::PlugitAudioProcessor& processor_;
    StudioPreferences prefs_;
    ShortcutManager shortcuts_;
    PlugitLookAndFeel lookAndFeel_;
    WorkspaceMode mode_ = WorkspaceMode::Patch;
    LeftRailComponent::ToolTab leftDrawer_ = LeftRailComponent::ToolTab::None;
    bool showSplitFrontPanel_ = true;
    bool splitPanelEditMode_ = false;
    bool showRightInspector_ = true;
    bool showUndoDrawer_ = false;
    bool showBusMonitor_ = false;
    bool showKeyboardBar_ = false;
    bool windowButtonsConfigured_ = false;
    int animationTickCounter_ = 0;
    int splitPanelHeight_ = 232;
    int explorerWidth_ = 284;
    int inspectorWidth_ = 308;

    LeftRailComponent leftRail_;
    PresetBrowserComponent presetBrowser_;
    NodesDrawerComponent nodesDrawer_;
    NodeCanvasComponent canvas_;
    NodeInspectorComponent inspector_;
    UndoHistoryDrawerComponent undoDrawer_;
    SceneEditComponent sceneEdit_;
    runtime::ScenePerformComponent scenePerform_;
    DatitIdeComponent datitIde_;

    std::unique_ptr<SplitDividerBar> splitDivider_;
    std::unique_ptr<VerticalDividerBar> explorerDivider_;
    std::unique_ptr<VerticalDividerBar> inspectorDivider_;
    std::unique_ptr<DockedPanelBar> dockedPanelBar_;
    std::vector<std::unique_ptr<juce::TextButton>> breadcrumbButtons_;
    std::unique_ptr<NodePaletteComponent> palette_;
    std::unique_ptr<ExportDialogComponent> exportOverlay_;
    std::unique_ptr<ModulePackDialog> modulePackOverlay_;
    std::unique_ptr<LearnTutorialsDialog> learnOverlay_;
    std::unique_ptr<GraphDoctorDialog> graphDoctorOverlay_;
    std::unique_ptr<AssistDiffDialogComponent> assistDiffOverlay_;
    std::unique_ptr<StyleEditorModalComponent> styleEditorOverlay_;
    std::unique_ptr<BusMonitorDrawer> busMonitorDrawer_;
    std::unique_ptr<LabDrawerComponent> labDrawer_;
    std::unique_ptr<ModulesDrawerComponent> modulesDrawer_;
    std::unique_ptr<AssistDrawerComponent> assistDrawer_;
    std::unique_ptr<WelcomeModalComponent> welcomeOverlay_;
    std::unique_ptr<SettingsDialogComponent> settingsOverlay_;
    std::vector<std::unique_ptr<juce::Component>> retiredOverlays_;
    std::unique_ptr<CanvasFloatingFindBar> findOverlay_;
    std::unique_ptr<DetachedPanelWindow> detachedPanelWin_;
    std::unique_ptr<PinnedScenePreviewWindow> pinnedPreviewWin_;
    std::unique_ptr<juce::DocumentWindow> popoutScopeWindow_;
    std::unique_ptr<NodeHelpWindow> nodeHelpWin_;
    std::unordered_map<uint64_t, std::unique_ptr<Vst3HostWindow>> vst3Windows_;
    std::unique_ptr<juce::FileChooser> fileChooser_;
    juce::File currentPatchFile_;
    std::string pendingCrashDumpNotice_;
    uint64_t savedDocRevision_ = 0;
    bool discardConfirmOpen_ = false;
    int activeFactoryPresetIdx_ = 0;
    juce::Point<float> pendingSpawnWorld_{320.0f, 200.0f};
    struct PendingCableLink {
        bool active = false;
        uint64_t nodeId = 0;
        uint32_t portIndex = 0;
        bool fromOutput = true;
        core::SignalType signalType = core::SignalType::Audio;
    } pendingCableLink_;

    // Top studio header bar
    juce::TextButton brandBtn_{"Plugit"};
    juce::TextButton fileMenuBtn_{"File"};
    juce::TextButton editMenuBtn_{"Edit"};
    juce::TextButton viewMenuBtn_{"View"};
    juce::Label titleLabel_;

    juce::TextButton patchTabBtn_{"Patch"};
    juce::TextButton sceneEditTabBtn_{"Scene"};
    juce::TextButton performTabBtn_{"Perform"};
    juce::TextButton datitTabBtn_{"Datit IDE"};

    juce::TextButton addNodeBtn_{"+ Node"};
    juce::TextButton undoBtn_{"Undo"};
    juce::TextButton redoBtn_{"Redo"};
    juce::TextButton exportBtn_{"Export"};
    juce::TextButton learnBtn_{"Learn"};
    juce::TextButton transportBtn_{"Play"};
    juce::TextButton audioEngineBtn_{"Audio On"};
    juce::TextButton headerOverflowBtn_{"..."};
    juce::TextButton subUpBtn_{"< Up"};
    juce::Label breadcrumbLabel_;

    std::unique_ptr<PeakMeterBar> meterBar_;
    std::unique_ptr<MiniKeyboardBar> keyboardBar_;
    std::unique_ptr<juce::TooltipWindow> tooltipWindow_;
    juce::Label masterVolLbl_{"", "Vol"};
    juce::Slider masterVolSlider_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(StudioEditor)
};

} // namespace plugit::editor
