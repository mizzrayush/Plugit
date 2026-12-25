#include "plugit/editor/SettingsDialogComponent.h"
#include "plugit/editor/CrashReporter.h"
#include "plugit/editor/PlugitLookAndFeel.h"
#include "plugit/editor/SettingsAiAssistTab.h"
#include "plugit/editor/SettingsVst3Tab.h"
#include "plugit/editor/StudioAccessibility.h"
#include "plugit/editor/UpdateChecker.h"
#include "plugit/model/FactoryLibraryInstaller.h"
#include <algorithm>
#include <cmath>
#include <filesystem>

namespace plugit::editor {

SettingsDialogComponent::SettingsDialogComponent(
    StudioPreferences& prefs,
    runtime::PlugitAudioProcessor& processor,
    ShortcutManager* shortcuts,
    juce::AudioDeviceManager* standaloneDeviceManager)
    : prefs_(prefs)
    , processor_(processor)
    , shortcuts_(shortcuts != nullptr ? shortcuts : &ownedShortcuts_)
    , externalDeviceManager_(standaloneDeviceManager)
{
    if (shortcuts == nullptr)
        ownedShortcuts_.loadOverrides(prefs_.customShortcuts);

    setWantsKeyboardFocus(true);

    titleLbl_.setFont(juce::FontOptions(17.0f, juce::Font::bold));
    titleLbl_.setColour(juce::Label::textColourId, theme::live(ThemeToken::InterfaceText));
    addAndMakeVisible(titleLbl_);

    closeBtn_.onClick = [this]() { if (onClose) onClose(); };
    addAndMakeVisible(closeBtn_);

    auto wireNav = [this](juce::TextButton& btn, Tab tab) {
        btn.onClick = [this, tab]() { selectTab(tab); };
        addAndMakeVisible(btn);
    };
    wireNav(tabGeneralBtn_, Tab::General);
    wireNav(tabGraphBtn_, Tab::Graph);
    wireNav(tabAudioBtn_, Tab::AudioMidi);
    wireNav(tabLibBtn_, Tab::Library);
    wireNav(tabAppearBtn_, Tab::Appearance);
    wireNav(tabShortcutsBtn_, Tab::Shortcuts);
    wireNav(tabVst3Btn_, Tab::Vst3Plugins);
    wireNav(tabAiAssistBtn_, Tab::AiAssist);

    buildGeneralAndGraphTabs();
    buildAudioMidiAndLibraryTabs();

    infoLbl_.setFont(11.0f);
    infoLbl_.setColour(juce::Label::textColourId, theme::live(ThemeToken::MainAccent));
    infoLbl_.setText("Engine: 64-sample Fixed Sub-Block | Registered Nodes: "
                         + juce::String(processor_.registry().count())
                         + " | Standalone Desktop (ADR-005)",
                     juce::dontSendNotification);
    addAndMakeVisible(infoLbl_);

    clearRecentBtn_.onClick = [this]() {
        prefs_.clearRecentPatches();
        clearRecentBtn_.setButtonText("Cleared (" + juce::String(prefs_.recentPatches.size()) + ")");
        if (onPreferencesApplied) onPreferencesApplied();
    };
    addAndMakeVisible(clearRecentBtn_);

    resetDefaultsBtn_.onClick = [this]() {
        prefs_.resetToDefaults();
        shortcuts_->resetAllToDefaults();
        StudioTheme::instance().apply(prefs_.themeColors, prefs_.textContrast);
        StudioTheme::instance().setFontScale(prefs_.fontScale);
        StudioTheme::instance().setHighContrast(prefs_.highContrastMode);
        refreshLibraryFolderLabels();
        if (onPreferencesApplied) onPreferencesApplied();
        selectTab(activeTab_);
    };
    addAndMakeVisible(resetDefaultsBtn_);

    applyCloseBtn_.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff0e7490));
    applyCloseBtn_.setColour(juce::TextButton::textColourOffId, juce::Colours::white);
    applyCloseBtn_.onClick = [this]() { applyAndSave(true); };
    addAndMakeVisible(applyCloseBtn_);

    StudioAccessibility::configureControlMetadata(sdkEdit_, "Plugit SDK Directory", "Root path containing Plugit CMake source for Direct Export", true);
    StudioAccessibility::configureControlMetadata(depsEdit_, "Dependencies Directory", "Path containing CMake _deps cache", true);
    StudioAccessibility::configureCombo(startWithCombo_, "Startup Patch Template");
    StudioAccessibility::configureCombo(uiScaleCombo_, "UI HiDPI Scale Factor");
    StudioAccessibility::configureCombo(fontScaleCombo_, "UI Font Scale Factor");
    StudioAccessibility::configureCombo(gridStepCombo_, "Canvas Snap Grid Step");
    StudioAccessibility::configureSlider(tensionSlider_, "Cable Tension");
    StudioAccessibility::configureSlider(fadedSlider_, "Faded Cable Opacity");
    StudioAccessibility::configureButton(clearRecentBtn_, "Clear Recent Patches", "Clear local recent patches list");
    StudioAccessibility::configureButton(resetDefaultsBtn_, "Reset All Preferences", "Restore default preferences and shortcuts");
    StudioAccessibility::configureButton(applyCloseBtn_, "Apply & Close Settings", "Save preferences and close settings dialog");
    StudioAccessibility::configureButton(closeBtn_, "Close Settings", "Dismiss settings dialog");
    StudioAccessibility::configureButton(checkUpdatesBtn_, "Check for Updates", "Manually check configured release feed URL when opted in");
    StudioAccessibility::configureButton(revealCrashReportsBtn_, "Crash Reports Folder", "Open local crash reports folder");
    StudioAccessibility::configureButton(revealLogsBtn_, "Plugin Logs Folder", "Open local plugin logs folder");
    StudioAccessibility::configureControlMetadata(optInUpdatesToggle_, "Opt-in Update Check", "Allow manual update check without background telemetry", true);
    StudioAccessibility::configureControlMetadata(updateFeedEdit_, "Update Feed URL", "HTTPS URL for manual update check feed", true);
    StudioAccessibility::configureControlMetadata(optInCrashDumpsToggle_, "Opt-in Local Crash Minidumps", "Write Windows minidumps locally on crash without uploading", true);

    selectTab(Tab::General);
}

SettingsDialogComponent::~SettingsDialogComponent()
{
    if (updateThread_.joinable())
        updateThread_.join();
}

void SettingsDialogComponent::buildGeneralAndGraphTabs()
{
    auto initToggle = [this](juce::ToggleButton& b, bool state) {
        b.setToggleState(state, juce::dontSendNotification);
        addChildComponent(b);
    };
    initToggle(skipWelcomeToggle_, prefs_.skipWelcomeOnStartup);
    initToggle(openPerformToggle_, prefs_.openInPerformDefault);
    initToggle(middleC4Toggle_, prefs_.middleC4Convention);
    initToggle(splitPanelToggle_, prefs_.showSplitFrontPanel);
    initToggle(minimapToggle_, prefs_.showMinimap);
    initToggle(statsToggle_, prefs_.showGraphStats);
    initToggle(showTooltipsToggle_, prefs_.showTooltips);
    initToggle(cableTooltipsToggle_, prefs_.showCableTooltips);

    auto initLabel = [this](juce::Label& l) {
        l.setColour(juce::Label::textColourId, theme::live(ThemeToken::SecondaryText));
        addChildComponent(l);
    };
    initLabel(startWithLbl_);
    startWithCombo_.addItem("Blank Patch", 1);
    int swId = 2;
    int selectedSwId = (prefs_.startWithTemplate == "blank") ? 1 : 0;
    for (const auto& fp : model::PatchDocument::factoryPresets()) {
        startWithCombo_.addItem(fp.name + " (" + fp.category + ")", swId);
        if (prefs_.startWithTemplate == fp.id)
            selectedSwId = swId;
        ++swId;
    }
    startWithCombo_.setSelectedId(selectedSwId > 0 ? selectedSwId : 2, juce::dontSendNotification);
    addChildComponent(startWithCombo_);

    initLabel(uiScaleLbl_);
    uiScaleCombo_.addItem("90%", 90);
    uiScaleCombo_.addItem("100% (Native)", 100);
    uiScaleCombo_.addItem("110%", 110);
    uiScaleCombo_.addItem("125%", 125);
    uiScaleCombo_.addItem("150%", 150);
    uiScaleCombo_.addItem("175%", 175);
    uiScaleCombo_.addItem("200%", 200);
    uiScaleCombo_.setSelectedId(static_cast<int>(std::round(prefs_.uiScale * 100.0f)), juce::dontSendNotification);
    if (uiScaleCombo_.getSelectedId() == 0) uiScaleCombo_.setSelectedId(100, juce::dontSendNotification);
    addChildComponent(uiScaleCombo_);

    initLabel(fontScaleLbl_);
    fontScaleCombo_.addItem("90%", 90);
    fontScaleCombo_.addItem("100%", 100);
    fontScaleCombo_.addItem("115%", 115);
    fontScaleCombo_.addItem("130%", 130);
    fontScaleCombo_.addItem("150%", 150);
    fontScaleCombo_.setSelectedId(static_cast<int>(std::round(prefs_.fontScale * 100.0f)), juce::dontSendNotification);
    if (fontScaleCombo_.getSelectedId() == 0) fontScaleCombo_.setSelectedId(100, juce::dontSendNotification);
    addChildComponent(fontScaleCombo_);

    initToggle(highContrastToggle_, prefs_.highContrastMode);
    initToggle(reducedMotionToggle_, prefs_.reducedMotion);
    initToggle(screenReaderToggle_, prefs_.screenReaderAnnouncements);
    initToggle(optInUpdatesToggle_, prefs_.phase7.updateCheck);
    initToggle(optInCrashDumpsToggle_, prefs_.phase7.crashReporter);
    initLabel(updateFeedLbl_);
    updateFeedEdit_.setTextToShowWhenEmpty("https://...", juce::Colour(theme::kTextMuted));
    updateFeedEdit_.setText(juce::String::fromUTF8(prefs_.updateCheckUrl.c_str()), juce::dontSendNotification);
    updateFeedEdit_.setColour(juce::TextEditor::backgroundColourId, theme::live(ThemeToken::Background));
    updateFeedEdit_.setColour(juce::TextEditor::textColourId, theme::live(ThemeToken::InterfaceText));
    updateFeedEdit_.setColour(juce::TextEditor::outlineColourId, theme::live(ThemeToken::Borders));
    addChildComponent(updateFeedEdit_);

    checkUpdatesBtn_.onClick = [this]() {
        if (updateCheckInFlight_.exchange(true, std::memory_order_acq_rel))
            return;
        if (updateThread_.joinable())
            updateThread_.join();

        UpdateCheckConfig cfg;
        cfg.optInEnabled = optInUpdatesToggle_.getToggleState();
        cfg.feedUrl = updateFeedEdit_.getText().trim().toStdString();
#ifdef PLUGIT_APP_VERSION
        cfg.currentVersion = PLUGIT_APP_VERSION;
#else
        cfg.currentVersion = "1.0.0";
#endif
        checkUpdatesBtn_.setEnabled(false);
        checkUpdatesBtn_.setButtonText("Checking...");
        juce::Component::SafePointer<SettingsDialogComponent> safeThis(this);
        updateThread_ = std::thread([safeThis, cfg]() {
            UpdateChecker checker;
            const auto res = checker.checkManually(cfg);
            juce::MessageManager::callAsync([safeThis, res, checker]() {
                if (!safeThis)
                    return;
                safeThis->updateCheckInFlight_.store(false, std::memory_order_release);
                safeThis->checkUpdatesBtn_.setEnabled(true);
                safeThis->checkUpdatesBtn_.setButtonText("Check for Updates...");
                safeThis->infoLbl_.setText(juce::String::fromUTF8(res.message.c_str()), juce::dontSendNotification);
                if (res.updateAvailable && !res.releaseUrl.empty())
                    (void)checker.openReleasePage(res.releaseUrl);
            });
        });
    };
    addChildComponent(checkUpdatesBtn_);

    revealCrashReportsBtn_.onClick = [this]() {
        const auto dir = prefs_.crashDumpDir.empty()
            ? StudioPreferences::crashReportsDir()
            : juce::File(juce::String(prefs_.crashDumpDir));
        dir.createDirectory();
        dir.revealToUser();
    };
    addChildComponent(revealCrashReportsBtn_);

    revealLogsBtn_.onClick = []() {
        auto dir = StudioPreferences::logsDir();
        dir.createDirectory();
        dir.revealToUser();
    };
    addChildComponent(revealLogsBtn_);

    initToggle(snapToggle_, prefs_.snapToGrid);
    initToggle(snapCablesToggle_, prefs_.snapNodesToCables);
    initToggle(gridLinesToggle_, prefs_.gridLinesMode);
    initToggle(cablesOnTopToggle_, prefs_.cablesOnTop);
    initToggle(highlightCablesToggle_, prefs_.highlightSelectedCables);
    initToggle(showCpuToggle_, prefs_.showNodeCpu);
    initToggle(showLatencyToggle_, prefs_.showNodeLatency);

    initLabel(gridStepLbl_);
    gridStepCombo_.addItem("8 px (Ultra-Fine)", 8);
    gridStepCombo_.addItem("12 px (Fine)", 12);
    gridStepCombo_.addItem("16 px", 16);
    gridStepCombo_.addItem("24 px (Standard)", 24);
    gridStepCombo_.addItem("32 px (Coarse)", 32);
    gridStepCombo_.addItem("48 px (Wide)", 48);
    gridStepCombo_.setSelectedId(prefs_.gridStep, juce::dontSendNotification);
    if (gridStepCombo_.getSelectedId() == 0) gridStepCombo_.setSelectedId(24, juce::dontSendNotification);
    addChildComponent(gridStepCombo_);

    initLabel(tensionLbl_);
    tensionSlider_.setRange(0.0, 1.0, 0.05);
    tensionSlider_.setValue(prefs_.cableTension, juce::dontSendNotification);
    tensionSlider_.setTextBoxStyle(juce::Slider::TextBoxRight, false, 48, 22);
    addChildComponent(tensionSlider_);

    initLabel(fadedLbl_);
    fadedSlider_.setRange(0.05, 1.0, 0.05);
    fadedSlider_.setValue(prefs_.fadedCableOpacity, juce::dontSendNotification);
    fadedSlider_.setTextBoxStyle(juce::Slider::TextBoxRight, false, 48, 22);
    addChildComponent(fadedSlider_);
}

void SettingsDialogComponent::buildAudioMidiAndLibraryTabs()
{
    audioHeaderLbl_.setFont(juce::FontOptions(12.5f, juce::Font::bold));
    audioHeaderLbl_.setColour(juce::Label::textColourId, theme::live(ThemeToken::MainAccent));
    addChildComponent(audioHeaderLbl_);

    audioTestBtn_.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff0f5132));
    audioTestBtn_.setColour(juce::TextButton::textColourOffId, juce::Colours::white);
    audioTestBtn_.onClick = [this]() {
        if (auto* dm = externalDeviceManager_ != nullptr ? externalDeviceManager_ : fallbackDeviceManager_.get())
            dm->playTestSound();
        processor_.pushEditorMidi(0x90u, 69u, 100u); // A4 = 440 Hz ping
        juce::Component::SafePointer<SettingsDialogComponent> safeThis(this);
        juce::Timer::callAfterDelay(260, [safeThis]() {
            if (safeThis)
                safeThis->processor_.pushEditorMidi(0x80u, 69u, 0u);
        });
    };
    addChildComponent(audioTestBtn_);

    gamepadStatusLbl_.setFont(11.5f);
    gamepadStatusLbl_.setColour(juce::Label::textColourId, theme::live(ThemeToken::SecondaryText));
    addChildComponent(gamepadStatusLbl_);

    audioViewport_.setScrollBarsShown(true, false);
    StudioAccessibility::configureControlMetadata(audioViewport_, "Audio and MIDI Settings Viewport", "Scrollable hardware device configuration", true);
    addChildComponent(audioViewport_);

    static constexpr const char* kLibTitles[kLibFolderCount] = {
        "Projects", "Node Presets", "Subgraphs", "Modules", "Fonts"
    };
    for (size_t i = 0; i < kLibFolderCount; ++i) {
        libFolderNames_[i].setText(kLibTitles[i], juce::dontSendNotification);
        libFolderNames_[i].setFont(juce::FontOptions(12.0f, juce::Font::bold));
        addChildComponent(libFolderNames_[i]);

        libFolderPaths_[i].setFont(11.0f);
        libFolderPaths_[i].setColour(juce::Label::textColourId, theme::live(ThemeToken::SecondaryText));
        addChildComponent(libFolderPaths_[i]);

        libFolderPickBtns_[i].setButtonText("Folder...");
        libFolderPickBtns_[i].onClick = [this, idx = static_cast<int>(i)]() { pickLibraryFolder(idx); };
        addChildComponent(libFolderPickBtns_[i]);

        libFolderResetBtns_[i].setButtonText("Reset");
        libFolderResetBtns_[i].onClick = [this, idx = static_cast<int>(i)]() { resetLibraryFolder(idx); };
        addChildComponent(libFolderResetBtns_[i]);
    }
    refreshLibraryFolderLabels();

    rescanFoldersBtn_.onClick = [this]() {
        const auto modsDir = std::filesystem::path(prefs_.resolvedModulesDir().getFullPathName().toStdString());
        const auto presetsDir = std::filesystem::path(prefs_.resolvedNodePresetsDir().getFullPathName().toStdString());
        (void)model::FactoryLibraryInstaller::installIfNeeded(modsDir, processor_.registry(), nullptr, nullptr, presetsDir);
        prefs_.rescanDiskNodePresets();
        if (onRescanLibrary) onRescanLibrary();
        rescanFoldersBtn_.setButtonText("Rescanned!");
    };
    StudioAccessibility::configureButton(rescanFoldersBtn_, "Rescan Library & Factory Packs", "Rescans user presets and ensures 8 Factory Packs are installed");
    addChildComponent(rescanFoldersBtn_);

    keepVersionsToggle_.setToggleState(prefs_.keepVersionsOnSave, juce::dontSendNotification);
    addChildComponent(keepVersionsToggle_);
    readableJsonToggle_.setToggleState(prefs_.readableProjectFiles, juce::dontSendNotification);
    addChildComponent(readableJsonToggle_);

    sdkLbl_.setColour(juce::Label::textColourId, theme::live(ThemeToken::SecondaryText));
    addChildComponent(sdkLbl_);
    sdkEdit_.setTextToShowWhenEmpty("Auto-detect Plugit SDK root (or set PLUGIT_SDK_DIR)", juce::Colour(theme::kTextMuted));
    sdkEdit_.setText(prefs_.defaultSdkDir, juce::dontSendNotification);
    addChildComponent(sdkEdit_);

    depsLbl_.setColour(juce::Label::textColourId, theme::live(ThemeToken::SecondaryText));
    addChildComponent(depsLbl_);
    depsEdit_.setTextToShowWhenEmpty("Auto-detect build/win-release/_deps", juce::Colour(theme::kTextMuted));
    depsEdit_.setText(prefs_.defaultDepsDir, juce::dontSendNotification);
    addChildComponent(depsEdit_);
}

void SettingsDialogComponent::ensureAudioSelectorCreated()
{
    if (audioSelector_ != nullptr) return;
    juce::AudioDeviceManager* dm = externalDeviceManager_;
    if (dm != nullptr) {
        audioHeaderLbl_.setText(
            "Standalone Hardware Audio & MIDI (Live Device Manager — 1..8 Channels)",
            juce::dontSendNotification);
    } else {
        fallbackDeviceManager_ = std::make_unique<juce::AudioDeviceManager>();
        fallbackDeviceManager_->initialiseWithDefaultDevices(0, 2);
        dm = fallbackDeviceManager_.get();
        audioHeaderLbl_.setText(
            "Audio & MIDI Device Preview (Test / Host-Managed Mode)",
            juce::dontSendNotification);
    }
    audioSelector_ = std::make_unique<juce::AudioDeviceSelectorComponent>(
        *dm, 0, 8, 2, 8, true, true, true, false);
    audioSelector_->setSize(520, 460);
    audioViewport_.setViewedComponent(audioSelector_.get(), false);
}

void SettingsDialogComponent::refreshLibraryFolderLabels()
{
    libFolderPaths_[0].setText(prefs_.resolvedProjectsDir().getFullPathName(), juce::dontSendNotification);
    libFolderPaths_[1].setText(prefs_.resolvedNodePresetsDir().getFullPathName(), juce::dontSendNotification);
    libFolderPaths_[2].setText(prefs_.resolvedSubgraphsDir().getFullPathName(), juce::dontSendNotification);
    libFolderPaths_[3].setText(prefs_.resolvedModulesDir().getFullPathName(), juce::dontSendNotification);
    libFolderPaths_[4].setText(prefs_.resolvedFontsDir().getFullPathName(), juce::dontSendNotification);
}

void SettingsDialogComponent::pickLibraryFolder(int slotIndex)
{
    fileChooser_ = std::make_unique<juce::FileChooser>("Choose Library Folder", StudioPreferences::libraryRootDir());
    juce::Component::SafePointer<SettingsDialogComponent> safeThis(this);
    fileChooser_->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
        [safeThis, slotIndex](const juce::FileChooser& fc) {
            if (!safeThis) return;
            const auto dir = fc.getResult();
            if (!dir.isDirectory()) return;
            const auto p = dir.getFullPathName().toStdString();
            if (slotIndex == 0) safeThis->prefs_.customFolderProjects = p;
            else if (slotIndex == 1) safeThis->prefs_.customFolderNodePresets = p;
            else if (slotIndex == 2) safeThis->prefs_.customFolderSubgraphs = p;
            else if (slotIndex == 3) safeThis->prefs_.customFolderModules = p;
            else if (slotIndex == 4) safeThis->prefs_.customFolderFonts = p;
            safeThis->prefs_.rescanDiskNodePresets();
            safeThis->refreshLibraryFolderLabels();
            if (safeThis->onRescanLibrary) safeThis->onRescanLibrary();
        });
}

void SettingsDialogComponent::resetLibraryFolder(int slotIndex)
{
    if (slotIndex == 0) prefs_.customFolderProjects.clear();
    else if (slotIndex == 1) prefs_.customFolderNodePresets.clear();
    else if (slotIndex == 2) prefs_.customFolderSubgraphs.clear();
    else if (slotIndex == 3) prefs_.customFolderModules.clear();
    else if (slotIndex == 4) prefs_.customFolderFonts.clear();
    refreshLibraryFolderLabels();
}

void SettingsDialogComponent::applyAndSave(bool closeAfter)
{
    prefs_.skipWelcomeOnStartup = skipWelcomeToggle_.getToggleState();
    prefs_.openInPerformDefault = openPerformToggle_.getToggleState();
    prefs_.middleC4Convention = middleC4Toggle_.getToggleState();
    prefs_.showSplitFrontPanel = splitPanelToggle_.getToggleState();
    prefs_.showMinimap = minimapToggle_.getToggleState();
    prefs_.showGraphStats = statsToggle_.getToggleState();
    prefs_.showTooltips = showTooltipsToggle_.getToggleState();
    prefs_.showCableTooltips = cableTooltipsToggle_.getToggleState();
    {
        const int swIdx = startWithCombo_.getSelectedId();
        if (swIdx == 1) {
            prefs_.startWithTemplate = "blank";
        } else if (swIdx >= 2) {
            const auto& fps = model::PatchDocument::factoryPresets();
            const size_t idx = static_cast<size_t>(swIdx - 2);
            if (idx < fps.size())
                prefs_.startWithTemplate = fps[idx].id;
        }
    }
    prefs_.uiScale = std::clamp(static_cast<float>(std::max(90, uiScaleCombo_.getSelectedId())) * 0.01f, 0.90f, 2.0f);
    prefs_.fontScale = std::clamp(static_cast<float>(std::max(85, fontScaleCombo_.getSelectedId())) * 0.01f, 0.85f, 1.50f);
    prefs_.highContrastMode = highContrastToggle_.getToggleState();
    prefs_.reducedMotion = reducedMotionToggle_.getToggleState();
    prefs_.screenReaderAnnouncements = screenReaderToggle_.getToggleState();
    prefs_.phase7.updateCheck = optInUpdatesToggle_.getToggleState();
    prefs_.updateCheckUrl = updateFeedEdit_.getText().trim().toStdString();
    prefs_.phase7.crashReporter = optInCrashDumpsToggle_.getToggleState();

    prefs_.snapToGrid = snapToggle_.getToggleState();
    prefs_.snapNodesToCables = snapCablesToggle_.getToggleState();
    prefs_.gridLinesMode = gridLinesToggle_.getToggleState();
    prefs_.cablesOnTop = cablesOnTopToggle_.getToggleState();
    prefs_.highlightSelectedCables = highlightCablesToggle_.getToggleState();
    prefs_.showNodeCpu = showCpuToggle_.getToggleState();
    prefs_.showNodeLatency = showLatencyToggle_.getToggleState();
    prefs_.gridStep = std::max(8, gridStepCombo_.getSelectedId());
    prefs_.cableTension = static_cast<float>(tensionSlider_.getValue());
    prefs_.fadedCableOpacity = static_cast<float>(fadedSlider_.getValue());

    prefs_.keepVersionsOnSave = keepVersionsToggle_.getToggleState();
    prefs_.readableProjectFiles = readableJsonToggle_.getToggleState();
    prefs_.defaultSdkDir = sdkEdit_.getText().trim().toStdString();
    prefs_.defaultDepsDir = depsEdit_.getText().trim().toStdString();
    prefs_.customShortcuts = shortcuts_->exportOverrides();
    if (auto* v3 = dynamic_cast<SettingsVst3Tab*>(vst3Panel_.get())) {
        v3->applyPreferences();
    }
    if (auto* ai = dynamic_cast<SettingsAiAssistTab*>(aiAssistPanel_.get())) {
        ai->applyPreferences();
    }

    StudioTheme::instance().apply(prefs_.themeColors, prefs_.textContrast);
    StudioTheme::instance().setFontScale(prefs_.fontScale);
    StudioTheme::instance().setHighContrast(prefs_.highContrastMode);
    prefs_.save();
    if (onPreferencesApplied) onPreferencesApplied();
    if (closeAfter && onClose) onClose();
}

std::unique_ptr<juce::AccessibilityHandler> SettingsDialogComponent::createAccessibilityHandler()
{
    class SettingsA11y final : public juce::AccessibilityHandler {
    public:
        explicit SettingsA11y(SettingsDialogComponent& s)
            : AccessibilityHandler(s, juce::AccessibilityRole::dialogWindow), s_(s) {}
        juce::String getTitle() const override { return "Plugit Studio Preferences"; }
        juce::String getDescription() const override { return "Configure audio, MIDI, graph, library paths, appearance, shortcuts, VST3, and AI Assist"; }
    private:
        SettingsDialogComponent& s_;
    };
    return std::make_unique<SettingsA11y>(*this);
}

void SettingsDialogComponent::paint(juce::Graphics& g)
{
    g.fillAll(juce::Colour(0xc804070a));
    const auto r = dialogBounds_.toFloat();
    g.setColour(theme::live(ThemeToken::Surfaces));
    g.fillRoundedRectangle(r, 10.0f);

    // Sidebar backdrop
    auto side = r.withWidth(156.0f);
    g.setColour(theme::live(ThemeToken::Chrome));
    g.fillRoundedRectangle(side, 10.0f);

    g.setColour(theme::live(ThemeToken::Borders));
    g.drawRoundedRectangle(r, 10.0f, 1.2f);
    g.drawVerticalLine(dialogBounds_.getX() + 156, r.getY() + 1.0f, r.getBottom() - 1.0f);
}

void SettingsDialogComponent::resized()
{
    dialogBounds_ = getLocalBounds().withSizeKeepingCentre(
        std::clamp(getWidth() - 28, 480, 840),
        std::clamp(getHeight() - 28, 400, 640));

    const int navW = std::clamp(dialogBounds_.getWidth() / 5, 118, 156);
    auto leftNav = dialogBounds_.withWidth(navW).reduced(10, 14);
    titleLbl_.setBounds(leftNav.removeFromTop(28));
    leftNav.removeFromTop(10);
    auto placeNav = [&leftNav](juce::TextButton& b) {
        b.setBounds(leftNav.removeFromTop(30));
        leftNav.removeFromTop(4);
    };
    placeNav(tabGeneralBtn_);
    placeNav(tabGraphBtn_);
    placeNav(tabAudioBtn_);
    placeNav(tabLibBtn_);
    placeNav(tabAppearBtn_);
    placeNav(tabShortcutsBtn_);
    placeNav(tabVst3Btn_);
    placeNav(tabAiAssistBtn_);

    auto b = dialogBounds_.withTrimmedLeft(navW).reduced(16, 14);
    auto topRow = b.removeFromTop(24);
    closeBtn_.setBounds(topRow.removeFromRight(24));
    b.removeFromTop(6);

    auto footer = b.removeFromBottom(30);
    applyCloseBtn_.setBounds(footer.removeFromRight(120));
    footer.removeFromRight(8);
    resetDefaultsBtn_.setBounds(footer.removeFromRight(116));
    clearRecentBtn_.setBounds(footer.removeFromLeft(116));
    b.removeFromBottom(6);
    infoLbl_.setBounds(b.removeFromBottom(18));
    b.removeFromBottom(8);

    if (activeTab_ == Tab::General) {
        skipWelcomeToggle_.setBounds(b.removeFromTop(22));
        openPerformToggle_.setBounds(b.removeFromTop(22));
        middleC4Toggle_.setBounds(b.removeFromTop(22));
        splitPanelToggle_.setBounds(b.removeFromTop(22));
        minimapToggle_.setBounds(b.removeFromTop(22));
        statsToggle_.setBounds(b.removeFromTop(22));
        showTooltipsToggle_.setBounds(b.removeFromTop(22));
        cableTooltipsToggle_.setBounds(b.removeFromTop(22));
        b.removeFromTop(4);
        auto r0 = b.removeFromTop(22);
        startWithLbl_.setBounds(r0.removeFromLeft(140));
        startWithCombo_.setBounds(r0.removeFromLeft(std::min(220, r0.getWidth())));
        b.removeFromTop(4);
        auto r1 = b.removeFromTop(22);
        uiScaleLbl_.setBounds(r1.removeFromLeft(110));
        uiScaleCombo_.setBounds(r1.removeFromLeft(std::min(132, r1.getWidth())));
        r1.removeFromLeft(10);
        fontScaleLbl_.setBounds(r1.removeFromLeft(78));
        fontScaleCombo_.setBounds(r1.removeFromLeft(std::min(96, r1.getWidth())));
        b.removeFromTop(4);
        highContrastToggle_.setBounds(b.removeFromTop(21));
        reducedMotionToggle_.setBounds(b.removeFromTop(21));
        screenReaderToggle_.setBounds(b.removeFromTop(21));
        b.removeFromTop(5);
        auto diagBtns = b.removeFromTop(23);
        revealCrashReportsBtn_.setBounds(diagBtns.removeFromLeft(166));
        diagBtns.removeFromLeft(8);
        revealLogsBtn_.setBounds(diagBtns.removeFromLeft(158));
        diagBtns.removeFromLeft(8);
        checkUpdatesBtn_.setBounds(diagBtns.removeFromLeft(std::min(156, diagBtns.getWidth())));
        b.removeFromTop(4);
        optInUpdatesToggle_.setBounds(b.removeFromTop(21));
        auto rFeed = b.removeFromTop(22);
        updateFeedLbl_.setBounds(rFeed.removeFromLeft(126));
        updateFeedEdit_.setBounds(rFeed);
        b.removeFromTop(3);
        optInCrashDumpsToggle_.setBounds(b.removeFromTop(21));
    } else if (activeTab_ == Tab::Graph) {
        snapToggle_.setBounds(b.removeFromTop(25));
        snapCablesToggle_.setBounds(b.removeFromTop(25));
        gridLinesToggle_.setBounds(b.removeFromTop(25));
        cablesOnTopToggle_.setBounds(b.removeFromTop(25));
        highlightCablesToggle_.setBounds(b.removeFromTop(25));
        showCpuToggle_.setBounds(b.removeFromTop(25));
        showLatencyToggle_.setBounds(b.removeFromTop(25));
        b.removeFromTop(8);
        auto r1 = b.removeFromTop(26); gridStepLbl_.setBounds(r1.removeFromLeft(200)); gridStepCombo_.setBounds(r1);
        b.removeFromTop(6);
        auto r2 = b.removeFromTop(26); tensionLbl_.setBounds(r2.removeFromLeft(200)); tensionSlider_.setBounds(r2);
        b.removeFromTop(6);
        auto r3 = b.removeFromTop(26); fadedLbl_.setBounds(r3.removeFromLeft(200)); fadedSlider_.setBounds(r3);
    } else if (activeTab_ == Tab::AudioMidi) {
        auto hdr = b.removeFromTop(28);
        audioTestBtn_.setBounds(hdr.removeFromRight(142));
        hdr.removeFromRight(8);
        audioHeaderLbl_.setBounds(hdr);
        b.removeFromTop(6);
        gamepadStatusLbl_.setBounds(b.removeFromBottom(24));
        b.removeFromBottom(6);
        audioViewport_.setBounds(b);
        if (audioSelector_)
            audioSelector_->setSize(std::max(420, b.getWidth() - 18), std::max(440, audioSelector_->getHeight()));
    } else if (activeTab_ == Tab::Library) {
        for (size_t i = 0; i < kLibFolderCount; ++i) {
            auto row = b.removeFromTop(28);
            libFolderNames_[i].setBounds(row.removeFromLeft(96));
            libFolderResetBtns_[i].setBounds(row.removeFromRight(54));
            row.removeFromRight(4);
            libFolderPickBtns_[i].setBounds(row.removeFromRight(72));
            row.removeFromRight(6);
            libFolderPaths_[i].setBounds(row);
            b.removeFromTop(4);
        }
        rescanFoldersBtn_.setBounds(b.removeFromTop(26).removeFromLeft(140));
        b.removeFromTop(10);
        keepVersionsToggle_.setBounds(b.removeFromTop(24));
        readableJsonToggle_.setBounds(b.removeFromTop(24));
        b.removeFromTop(8);
        auto r1 = b.removeFromTop(26); sdkLbl_.setBounds(r1.removeFromLeft(168)); sdkEdit_.setBounds(r1);
        b.removeFromTop(6);
        auto r2 = b.removeFromTop(26); depsLbl_.setBounds(r2.removeFromLeft(168)); depsEdit_.setBounds(r2);
    } else if (activeTab_ == Tab::Appearance && appearancePanel_) {
        appearancePanel_->setBounds(b);
    } else if (activeTab_ == Tab::Shortcuts && shortcutsPanel_) {
        shortcutsPanel_->setBounds(b);
    } else if (activeTab_ == Tab::Vst3Plugins && vst3Panel_) {
        vst3Panel_->setBounds(b);
    } else if (activeTab_ == Tab::AiAssist && aiAssistPanel_) {
        aiAssistPanel_->setBounds(b);
    }
}

} // namespace plugit::editor
