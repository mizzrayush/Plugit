#pragma once
#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_gui_extra/juce_gui_extra.h>
#include "plugit/editor/ShortcutManager.h"
#include "plugit/editor/StudioPreferences.h"
#include "plugit/editor/StudioTheme.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include <array>
#include <atomic>
#include <functional>
#include <memory>
#include <thread>

namespace plugit::editor {

class SettingsDialogComponent final : public juce::Component {
public:
    SettingsDialogComponent(StudioPreferences& prefs,
                            runtime::PlugitAudioProcessor& processor,
                            ShortcutManager* shortcuts = nullptr,
                            juce::AudioDeviceManager* standaloneDeviceManager = nullptr);
    ~SettingsDialogComponent() override;

    void paint(juce::Graphics& g) override;
    void resized() override;
    bool keyPressed(const juce::KeyPress& key) override;
    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override;

    enum class Tab { General = 0, Graph = 1, AudioMidi = 2, Library = 3, Appearance = 4, Shortcuts = 5, Vst3Plugins = 6, AiAssist = 7 };
    void selectTab(Tab t);
    [[nodiscard]] Tab activeTab() const noexcept { return activeTab_; }

    std::function<void()> onPreferencesApplied;
    std::function<void()> onRescanLibrary;
    std::function<void()> onClose;

private:
    class AppearanceTabPanel;
    class ShortcutsTabPanel;

    void buildGeneralAndGraphTabs();
    void buildAudioMidiAndLibraryTabs();
    void applyAndSave(bool closeAfter);
    void pickLibraryFolder(int slotIndex);
    void resetLibraryFolder(int slotIndex);
    void refreshLibraryFolderLabels();
    void ensureAudioSelectorCreated();

    StudioPreferences& prefs_;
    runtime::PlugitAudioProcessor& processor_;
    ShortcutManager ownedShortcuts_;
    ShortcutManager* shortcuts_ = nullptr;
    juce::AudioDeviceManager* externalDeviceManager_ = nullptr;
    std::unique_ptr<juce::AudioDeviceManager> fallbackDeviceManager_;
    Tab activeTab_ = Tab::General;

    // Header + left sidebar navigation (MNodes Settings PDF 6-tab sidebar)
    juce::Label titleLbl_{"", "Settings"};
    juce::TextButton closeBtn_{"x"};
    juce::TextButton tabGeneralBtn_{"General"};
    juce::TextButton tabGraphBtn_{"Graph"};
    juce::TextButton tabAudioBtn_{"Audio & MIDI"};
    juce::TextButton tabLibBtn_{"Library"};
    juce::TextButton tabAppearBtn_{"Appearance"};
    juce::TextButton tabShortcutsBtn_{"Shortcuts"};
    juce::TextButton tabVst3Btn_{"VST3 Plugins"};
    juce::TextButton tabAiAssistBtn_{"AI & MCP"};

    // Tab 0: General
    juce::ToggleButton skipWelcomeToggle_{"Skip Start Screen on startup"};
    juce::ToggleButton openPerformToggle_{"Open projects in Perform Mode by default"};
    juce::ToggleButton middleC4Toggle_{"Pitch Convention: C4 = Middle C (unchecked = C3, 261.63 Hz)"};
    juce::ToggleButton splitPanelToggle_{"Dock live Scene Front Panel below Canvas"};
    juce::ToggleButton minimapToggle_{"Show Canvas Minimap by default"};
    juce::ToggleButton statsToggle_{"Show Graph Stats HUD by default"};
    juce::ToggleButton showTooltipsToggle_{"Show interface & control tooltips"};
    juce::ToggleButton cableTooltipsToggle_{"Show live telemetry tooltips on cables & pins"};
    juce::Label startWithLbl_{"", "Start New / Boot With"};
    juce::ComboBox startWithCombo_;
    juce::Label uiScaleLbl_{"", "UI Scale Factor"};
    juce::ComboBox uiScaleCombo_;
    juce::Label fontScaleLbl_{"", "Font Scale"};
    juce::ComboBox fontScaleCombo_;
    juce::ToggleButton highContrastToggle_{"High-Contrast Accessibility Mode (WCAG AAA)"};
    juce::ToggleButton reducedMotionToggle_{"Reduce Motion & Visual Pulse Effects"};
    juce::ToggleButton screenReaderToggle_{"Screen Reader & Live Focus Announcements"};
    juce::ToggleButton optInUpdatesToggle_{"Enable manual update check (opt-in, no telemetry)"};
    juce::Label updateFeedLbl_{"", "Update Feed URL"};
    juce::TextEditor updateFeedEdit_;
    juce::ToggleButton optInCrashDumpsToggle_{"Write local crash minidumps on Windows (never uploaded)"};
    juce::TextButton checkUpdatesBtn_{"Check for Updates..."};
    juce::TextButton revealCrashReportsBtn_{"Crash Reports Folder"};
    juce::TextButton revealLogsBtn_{"Plugin Logs Folder"};
    std::thread updateThread_;
    std::atomic<bool> updateCheckInFlight_{false};

    // Tab 1: Graph
    juce::ToggleButton snapToggle_{"Snap canvas nodes to grid"};
    juce::ToggleButton snapCablesToggle_{"Drag-align nodes to straight cables (Ctrl+Shift overrides)"};
    juce::ToggleButton gridLinesToggle_{"Render full grid lines (instead of dots)"};
    juce::ToggleButton cablesOnTopToggle_{"Draw cables on top of nodes"};
    juce::ToggleButton highlightCablesToggle_{"Fade unrelated cables when a node is selected"};
    juce::ToggleButton showCpuToggle_{"Show per-node CPU % badge"};
    juce::ToggleButton showLatencyToggle_{"Show per-node latency badge"};
    juce::Label gridStepLbl_{"", "Canvas Grid Step (px)"};
    juce::ComboBox gridStepCombo_;
    juce::Label tensionLbl_{"", "Cable Curve <-> Straight Tension"};
    juce::Slider tensionSlider_;
    juce::Label fadedLbl_{"", "Faded Cable Opacity"};
    juce::Slider fadedSlider_;

    // Tab 2: Audio & MIDI (Standalone Device Selector + Test Ping + Gamepad Status)
    juce::Label audioHeaderLbl_{"", "Standalone Audio & MIDI Hardware (1..8 Channels, ASIO/WASAPI/CoreAudio)"};
    juce::TextButton audioTestBtn_{"Test Tone (440 Hz)"};
    juce::Label gamepadStatusLbl_{"", "Gamepads (1..4): XInput / HID Ready (plug controller to use util.gamepad)"};
    juce::Viewport audioViewport_;
    std::unique_ptr<juce::AudioDeviceSelectorComponent> audioSelector_;

    // Tab 3: Library, Versions & Export
    static constexpr size_t kLibFolderCount = 5;
    std::array<juce::Label, kLibFolderCount> libFolderNames_;
    std::array<juce::Label, kLibFolderCount> libFolderPaths_;
    std::array<juce::TextButton, kLibFolderCount> libFolderPickBtns_;
    std::array<juce::TextButton, kLibFolderCount> libFolderResetBtns_;
    juce::TextButton rescanFoldersBtn_{"Rescan folders"};
    juce::ToggleButton keepVersionsToggle_{"Keep a version at every save (<= 50 / 256 MB)"};
    juce::ToggleButton readableJsonToggle_{"Readable project files (Git-friendly JSON)"};
    juce::Label sdkLbl_{"", "Direct Export SDK Root"};
    juce::TextEditor sdkEdit_;
    juce::Label depsLbl_{"", "Direct Export _deps Cache"};
    juce::TextEditor depsEdit_;

    // Tab 4, Tab 5, Tab 6 modular panels
    std::unique_ptr<juce::Component> appearancePanel_;
    std::unique_ptr<juce::Component> shortcutsPanel_;
    std::unique_ptr<juce::Component> vst3Panel_;
    std::unique_ptr<juce::Component> aiAssistPanel_;

    // Footer
    juce::Label infoLbl_;
    juce::TextButton clearRecentBtn_{"Clear Recent"};
    juce::TextButton resetDefaultsBtn_{"Reset Defaults"};
    juce::TextButton applyCloseBtn_{"Apply & Save"};

    std::unique_ptr<juce::FileChooser> fileChooser_;
    juce::Rectangle<int> dialogBounds_;
};

} // namespace plugit::editor
