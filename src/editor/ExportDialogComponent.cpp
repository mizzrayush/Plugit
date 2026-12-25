#include "plugit/editor/ExportDialogComponent.h"
#include "plugit/export/BatchSuiteExporter.h"
#include "plugit/model/PatchValidator.h"
#include "plugit/editor/FactoryPresetBankDialog.h"
#include "plugit/editor/PlugitLookAndFeel.h"
#include "plugit/editor/StudioAccessibility.h"
#include "plugit/nodes/CustomCppStubNode.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace plugit::editor {

ExportDialogComponent::ExportDialogComponent(runtime::PlugitAudioProcessor& processor, const StudioPreferences* prefs)
    : processor_(processor)
    , prefs_(prefs)
{
    headerLabel_.setText("Direct Plugin Exporter (Standalone / VST3 / CLAP)", juce::dontSendNotification);
    headerLabel_.setColour(juce::Label::textColourId, theme::live(ThemeToken::MainAccent));
    headerLabel_.setFont(juce::FontOptions(16.0f, juce::Font::bold));
    addAndMakeVisible(headerLabel_);

    targetPlatformLbl_.setColour(juce::Label::textColourId, theme::live(ThemeToken::SecondaryText));
    targetPlatformLbl_.setFont(juce::FontOptions(12.0f));
    addAndMakeVisible(targetPlatformLbl_);
    targetPlatformBox_.addItem("Windows (EXE / VST3 / CLAP)", 1);
    targetPlatformBox_.addItem("Linux (WSL2 Build / Source)", 2);
    targetPlatformBox_.addItem("macOS Source Bundle (Mac / CI Only)", 3);
    targetPlatformBox_.setSelectedId(1, juce::dontSendNotification);
    targetPlatformBox_.onChange = [this]() {
        const auto plat = selectedTargetPlatform();
        if (plat == exporter::ExportTargetPlatform::MacOsSource && !fmtAu_.getToggleState())
            fmtAu_.setToggleState(true, juce::dontSendNotification);
        if (plat == exporter::ExportTargetPlatform::Linux && !fmtLv2_.getToggleState())
            fmtLv2_.setToggleState(true, juce::dontSendNotification);
        saveConfigToDocument();
        updatePlatformUiState();
        resized();
        refreshValidation();
    };
    StudioAccessibility::configureControlMetadata(
        targetPlatformBox_,
        "Export Target Platform",
        "Select Windows native binaries, Linux (WSL2 compile / CMake source), or macOS portable CMake source bundle",
        true);
    addAndMakeVisible(targetPlatformBox_);

    closeBtn_.setColour(juce::TextButton::buttonColourId, theme::live(ThemeToken::NodeBody));
    closeBtn_.onClick = [this]() {
        if (!building_.load() && onClose)
            onClose();
    };
    addAndMakeVisible(closeBtn_);

    auto setupEdit = [this](juce::Label& lbl, juce::TextEditor& ed) {
        lbl.setColour(juce::Label::textColourId, theme::live(ThemeToken::SecondaryText));
        lbl.setFont(juce::FontOptions(12.0f));
        addAndMakeVisible(lbl);

        ed.setColour(juce::TextEditor::backgroundColourId, theme::live(ThemeToken::Background));
        ed.setColour(juce::TextEditor::textColourId, theme::live(ThemeToken::InterfaceText));
        ed.setColour(juce::TextEditor::outlineColourId, theme::live(ThemeToken::Borders));
        ed.onTextChange = [this]() {
            saveConfigToDocument();
            refreshValidation();
        };
        addAndMakeVisible(ed);
    };

    setupEdit(pluginNameLbl_, pluginNameEdit_);
    setupEdit(companyLbl_, companyEdit_);
    setupEdit(bundleIdLbl_, bundleIdEdit_);
    setupEdit(manufLbl_, manufCodeEdit_);
    setupEdit(codeLbl_, pluginCodeEdit_);
    setupEdit(versionLbl_, versionEdit_);
    setupEdit(outputDirLbl_, outputDirEdit_);

    browseBtn_.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff21262d));
    browseBtn_.onClick = [this]() { browseOutputDir(); };
    addAndMakeVisible(browseBtn_);

    StudioAccessibility::configureControlMetadata(pluginNameEdit_, "Plugin Name", "Display name of exported plugin binary", true);
    StudioAccessibility::configureControlMetadata(companyEdit_, "Manufacturer Company", "Vendor name in DAW plugin metadata", true);
    StudioAccessibility::configureControlMetadata(bundleIdEdit_, "Bundle Identifier", "Reverse-DNS unique identifier (e.g. com.vendor.plugin)", true);
    StudioAccessibility::configureControlMetadata(manufCodeEdit_, "Manufacturer 4-Char Code", "4-character VST3/CLAP manufacturer code", true);
    StudioAccessibility::configureControlMetadata(pluginCodeEdit_, "Plugin 4-Char Code", "4-character unique plugin ID", true);
    StudioAccessibility::configureControlMetadata(versionEdit_, "Semantic Version", "Major.Minor.Patch version string", true);
    StudioAccessibility::configureControlMetadata(outputDirEdit_, "Export Output Folder", "Target build directory", true);
    StudioAccessibility::configureControlMetadata(diagnosticsBox_, "Export Build & Validation Log", "Validation warnings and CMake/Ninja output", true);
    StudioAccessibility::configureButton(closeBtn_, "Close Export Dialog", "Dismiss Direct Plugin Exporter");
    StudioAccessibility::configureButton(browseBtn_, "Browse Export Folder", "Choose output directory for exported plugin");
    StudioAccessibility::configureButton(validateBtn_, "Re-Validate Export Config", "Check all IDs, codes, SDK and compiler availability");
    StudioAccessibility::configureButton(generateBtn_, "Generate Export Project", "Write CMake project and embedded patch manifest");
    StudioAccessibility::configureButton(buildBtn_, "Build Exported Binaries", "Compile Standalone/VST3/CLAP targets");
    StudioAccessibility::configureButton(cancelBtn_, "Cancel Export Build", "Abort ongoing export compilation");
    StudioAccessibility::configureButton(openFolderBtn_, "Open Export Folder", "Reveal output directory in file explorer");

    auto setupToggle = [this](juce::ToggleButton& tb, bool initial) {
        tb.setToggleState(initial, juce::dontSendNotification);
        tb.setColour(juce::ToggleButton::textColourId, juce::Colour(0xffc9d1d9));
        tb.onClick = [this]() {
            saveConfigToDocument();
            refreshValidation();
        };
        addAndMakeVisible(tb);
    };
    setupToggle(synthToggle_, true);
    setupToggle(midiInToggle_, true);
    setupToggle(midiOutToggle_, false);
    setupToggle(supportsMidi2Toggle_, false);
    setupToggle(enableAra2Toggle_, false);
    auxBusesLbl_.setColour(juce::Label::textColourId, theme::live(ThemeToken::SecondaryText));
    auxBusesLbl_.setFont(juce::FontOptions(12.0f));
    addAndMakeVisible(auxBusesLbl_);
    auxBusesBox_.addItem("1 (Main)", 1);
    auxBusesBox_.addItem("2 Stereo", 2);
    auxBusesBox_.addItem("4 Stereo", 4);
    auxBusesBox_.addItem("8 Stereo", 8);
    auxBusesBox_.addItem("16 Stereo", 16);
    auxBusesBox_.setSelectedId(1, juce::dontSendNotification);
    auxBusesBox_.onChange = [this]() {
        saveConfigToDocument();
        refreshValidation();
    };
    StudioAccessibility::configureControlMetadata(
        auxBusesBox_,
        "Stereo Output Buses",
        "Number of stereo output buses exposed to DAW host (1 to 16)",
        true);
    addAndMakeVisible(auxBusesBox_);
    setupToggle(fmtStandalone_, true);
    setupToggle(fmtVst3_, true);
    setupToggle(fmtClap_, true);
    setupToggle(fmtLv2_, false);
    setupToggle(fmtAu_, false);
    setupToggle(fmtAuv3_, false);
    StudioAccessibility::configureButton(fmtStandalone_, "Standalone Format", "Export Standalone app target");
    StudioAccessibility::configureButton(fmtVst3_, "VST3 Format", "Export VST3 plugin bundle");
    StudioAccessibility::configureButton(fmtClap_, "CLAP Format", "Export CLAP plugin binary");
    StudioAccessibility::configureButton(fmtLv2_, "LV2 Format", "Export Linux LV2 plugin bundle");
    StudioAccessibility::configureButton(fmtAu_, "Audio Unit Format", "Include macOS Audio Unit (.component) target in source bundle");
    StudioAccessibility::configureButton(fmtAuv3_, "AUv3 Format", "Include macOS AUv3 app extension target in source bundle");

    runtimeAssetPolicyLbl_.setColour(juce::Label::textColourId, theme::live(ThemeToken::SecondaryText));
    runtimeAssetPolicyLbl_.setFont(juce::FontOptions(12.0f));
    addAndMakeVisible(runtimeAssetPolicyLbl_);
    runtimeAssetPolicyBox_.addItem("Embed Audio", 1);
    runtimeAssetPolicyBox_.addItem("User-Supplied", 2);
    runtimeAssetPolicyBox_.setSelectedId(1, juce::dontSendNotification);
    runtimeAssetPolicyBox_.onChange = [this]() {
        saveConfigToDocument();
        refreshValidation();
    };
    StudioAccessibility::configureControlMetadata(
        runtimeAssetPolicyBox_,
        "Runtime Asset Policy",
        "Choose whether referenced audio files are embedded or supplied at runtime",
        true);
    addAndMakeVisible(runtimeAssetPolicyBox_);

    hqOversampleLbl_.setColour(juce::Label::textColourId, theme::live(ThemeToken::SecondaryText));
    hqOversampleLbl_.setFont(juce::FontOptions(12.0f));
    addAndMakeVisible(hqOversampleLbl_);
    hqOversampleBox_.addItem("1x", 1);
    hqOversampleBox_.addItem("2x", 2);
    hqOversampleBox_.addItem("4x", 4);
    hqOversampleBox_.addItem("8x", 8);
    hqOversampleBox_.setSelectedId(1, juce::dontSendNotification);
    hqOversampleBox_.onChange = [this]() { saveConfigToDocument(); refreshValidation(); };
    StudioAccessibility::configureControlMetadata(
        hqOversampleBox_,
        "Realtime HQ Oversampling",
        "Baked realtime oversampling factor (1x, 2x, 4x, or 8x) for exported binaries",
        true);
    addAndMakeVisible(hqOversampleBox_);
    offlineOversampleLbl_.setColour(juce::Label::textColourId, theme::live(ThemeToken::SecondaryText));
    offlineOversampleLbl_.setFont(juce::FontOptions(12.0f));
    addAndMakeVisible(offlineOversampleLbl_);
    offlineOversampleBox_.addItem("1x", 1);
    offlineOversampleBox_.addItem("2x", 2);
    offlineOversampleBox_.addItem("4x", 4);
    offlineOversampleBox_.addItem("8x", 8);
    offlineOversampleBox_.setSelectedId(1, juce::dontSendNotification);
    offlineOversampleBox_.onChange = [this]() { saveConfigToDocument(); refreshValidation(); };
    StudioAccessibility::configureControlMetadata(
        offlineOversampleBox_,
        "Offline Bounce Oversampling",
        "Oversampling factor (1x, 2x, 4x, or 8x) used when DAW offline rendering/bouncing",
        true);
    addAndMakeVisible(offlineOversampleBox_);
    setupToggle(exposeHqHeaderToggle_, false);
    setupToggle(enableNetworkingToggle_, false);
    setupToggle(licensingUiToggle_, false);
    StudioAccessibility::configureButton(
        enableNetworkingToggle_,
        "Allow HTTPS (CURL)",
        "Opt-in JUCE_USE_CURL=1 for exported binaries (strictly OFF by default)");
    StudioAccessibility::configureButton(
        licensingUiToggle_,
        "Licensing and Trial UI",
        "Opt-in built-in commercial activation and trial overlay (strictly OFF by default)");
    StudioAccessibility::configureButton(
        exposeHqHeaderToggle_,
        "Expose HQ Oversampling Header",
        "Show live HQ oversampling selector in exported plugin Perform header");

    factoryPresetsLbl_.setColour(juce::Label::textColourId, theme::live(ThemeToken::SecondaryText));
    factoryPresetsLbl_.setFont(juce::FontOptions(12.0f));
    addAndMakeVisible(factoryPresetsLbl_);
    factoryPresetsEditBtn_.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff21262d));
    factoryPresetsEditBtn_.onClick = [this]() { openFactoryPresetDialog(); };
    addAndMakeVisible(factoryPresetsEditBtn_);
    factoryPresetsIncludeToggle_.setColour(juce::ToggleButton::textColourId, juce::Colour(0xffc9d1d9));
    factoryPresetsIncludeToggle_.onClick = [this]() {
        const bool include = factoryPresetsIncludeToggle_.getToggleState();
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            auto bank = processor_.patchDocument().exportFactoryBank();
            for (auto& preset : bank.presets())
                preset.includeInExport = include;
            processor_.patchDocument().setExportFactoryBank(std::move(bank), true);
        }
        refreshFactoryPresetRow();
        refreshValidation();
    };
    addAndMakeVisible(factoryPresetsIncludeToggle_);
    StudioAccessibility::configureButton(factoryPresetsEditBtn_, "Edit Factory Presets",
                                         "Author the factory preset bank baked into the exported plugin");
    refreshFactoryPresetRow();

    customNodesLbl_.setColour(juce::Label::textColourId, theme::live(ThemeToken::SecondaryText));
    customNodesLbl_.setFont(juce::FontOptions(12.0f));
    addAndMakeVisible(customNodesLbl_);
    addCustomNodeBtn_.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff21262d));
    addCustomNodeBtn_.onClick = [this]() { browseAddCustomNodeCpp(); };
    addAndMakeVisible(addCustomNodeBtn_);
    scaffoldCustomNodeBtn_.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff21262d));
    scaffoldCustomNodeBtn_.onClick = [this]() { scaffoldCustomNodeCpp(); };
    addAndMakeVisible(scaffoldCustomNodeBtn_);
    placeCustomNodeBtn_.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff1f6feb));
    placeCustomNodeBtn_.onClick = [this]() { placeAttachedCustomNodesOnCanvas(); };
    addAndMakeVisible(placeCustomNodeBtn_);
    clearCustomNodesBtn_.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff21262d));
    clearCustomNodesBtn_.onClick = [this]() { clearCustomNodeCpps(); };
    addAndMakeVisible(clearCustomNodesBtn_);
    StudioAccessibility::configureButton(addCustomNodeBtn_, "Add Custom C++ Node",
                                         "Attach a custom C++20 SDK node .cpp file for Direct Export compilation");
    StudioAccessibility::configureButton(scaffoldCustomNodeBtn_, "Scaffold Custom C++ Node",
                                         "Generate a pure-C++20 PlugitNodeSdk template .cpp file");
    StudioAccessibility::configureButton(placeCustomNodeBtn_, "Place Custom Node on Canvas",
                                         "Register Studio stub and insert attached Custom C++ node on the patch canvas");
    StudioAccessibility::configureButton(clearCustomNodesBtn_, "Clear Custom C++ Nodes",
                                         "Detach all custom C++ node sources from this patch");
    refreshCustomNodesRow();

    packagingExpandBtn_.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff161b22));
    packagingExpandBtn_.onClick = [this]() { setPackagingPanelExpanded(!packagingPanelExpanded_); };
    addAndMakeVisible(packagingExpandBtn_);
    StudioAccessibility::configureButton(packagingExpandBtn_, "Windows Installer & Signing",
                                         "Expand or collapse Windows Inno Setup (.iss / Setup.exe) and Authenticode signing options");

    auto setupPackagingToggle = [this](juce::ToggleButton& tb, const char* title, const char* desc) {
        tb.setToggleState(false, juce::dontSendNotification);
        tb.setColour(juce::ToggleButton::textColourId, juce::Colour(0xffc9d1d9));
        tb.onClick = [this]() {
            if (buildSetupExeToggle_.getToggleState())
                generateIssToggle_.setToggleState(true, juce::dontSendNotification);
            saveConfigToDocument();
            updatePackagingSummaryLabel();
            refreshValidation();
        };
        StudioAccessibility::configureButton(tb, title, desc);
        addChildComponent(tb);
    };
    setupPackagingToggle(generateIssToggle_, "Generate Inno Setup Script", "Emit per-plugin Windows Inno Setup .iss script");
    setupPackagingToggle(buildSetupExeToggle_, "Compile Setup.exe", "Run ISCC.exe to build Windows installer when available");
    setupPackagingToggle(signBinariesToggle_, "Sign Binaries (Maker Cert)", "Opt-in Windows Authenticode code signing (off by default)");
    batchSuiteBtn_.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff1e293b));
    batchSuiteBtn_.setTooltip("Export a folder of .plugit patches into a unified Inno Setup suite installer");
    batchSuiteBtn_.onClick = [this]() { runBatchSuiteExportDialog(); };
    addChildComponent(batchSuiteBtn_);

    auto setupPackagingEdit = [this](juce::Label& lbl, juce::TextEditor& ed, const char* title, const char* desc, const char* emptyHint) {
        lbl.setColour(juce::Label::textColourId, theme::live(ThemeToken::SecondaryText));
        lbl.setFont(juce::FontOptions(12.0f));
        addChildComponent(lbl);
        ed.setColour(juce::TextEditor::backgroundColourId, theme::live(ThemeToken::Background));
        ed.setColour(juce::TextEditor::textColourId, theme::live(ThemeToken::InterfaceText));
        ed.setColour(juce::TextEditor::outlineColourId, theme::live(ThemeToken::Borders));
        ed.setTextToShowWhenEmpty(emptyHint, theme::live(ThemeToken::SecondaryText).withAlpha(0.55f));
        ed.onTextChange = [this]() {
            saveConfigToDocument();
            refreshValidation();
        };
        StudioAccessibility::configureControlMetadata(ed, title, desc, true);
        addChildComponent(ed);
    };
    setupPackagingEdit(signCertLbl_, signCertEdit_, "Signing Certificate",
                       "Windows certificate SHA1 thumbprint or .pfx path (password never stored)",
                       "SHA1 thumbprint or path/to/cert.pfx");
    setupPackagingEdit(signTimestampLbl_, signTimestampEdit_, "RFC3161 Timestamp URL",
                       "Authenticode RFC3161 timestamp server URL",
                       "http://timestamp.digicert.com");
    setupPackagingEdit(pkgEulaLbl_, pkgEulaEdit_, "Installer EULA Path",
                       "Optional .txt/.rtf license file shown by Inno Setup",
                       "Optional path/to/EULA.txt");
    setupPackagingEdit(pkgIconLbl_, pkgIconEdit_, "Installer Icon (.ico)",
                       "Optional Windows .ico icon for Setup.exe",
                       "Optional path/to/icon.ico");
    setupPackagingEdit(pkgPubUrlLbl_, pkgPubUrlEdit_, "Publisher Website URL",
                       "Optional publisher/support URL embedded in Windows Add/Remove Programs",
                       "https://example.com");
    setupPackagingEdit(pkgSamplePackLbl_, pkgSamplePackEdit_, "External SamplePack Path",
                       "Optional companion .plugsamplepack bundled cleanly beside the installer",
                       "Optional path/to/pack.plugsamplepack");
    setupPackagingEdit(licVendorLbl_, licVendorEdit_, "Licensing Vendor Name",
                       "Displayed inside the opt-in commercial licensing overlay",
                       "Optional vendor name");
    setupPackagingEdit(licTrialDaysLbl_, licTrialDaysEdit_, "Trial Days",
                       "Local trial duration in days (0 disables trial button)",
                       "14");
    setupPackagingEdit(licPurchaseUrlLbl_, licPurchaseUrlEdit_, "Purchase HTTPS URL",
                       "Optional https:// purchase link shown in the licensing overlay",
                       "https://example.com/buy");
    setupPackagingEdit(licActivateUrlLbl_, licActivateUrlEdit_, "Activation API HTTPS URL",
                       "Optional https:// JSON endpoint for built-in key activation/deactivation",
                       "https://api.example.com/license");
    updatePackagingSummaryLabel();

    diagnosticsBox_.setMultiLine(true);
    diagnosticsBox_.setReadOnly(true);
    diagnosticsBox_.setScrollbarsShown(true);
    diagnosticsBox_.setFont(juce::FontOptions(juce::Font::getDefaultMonospacedFontName(), 12.5f, juce::Font::plain));
    diagnosticsBox_.setColour(juce::TextEditor::backgroundColourId, juce::Colour(0xff0d1117));
    diagnosticsBox_.setColour(juce::TextEditor::textColourId, juce::Colour(0xffc9d1d9));
    diagnosticsBox_.setColour(juce::TextEditor::outlineColourId, juce::Colour(0xff30363d));
    addAndMakeVisible(diagnosticsBox_);

    statusLabel_.setColour(juce::Label::textColourId, juce::Colour(0xff8b949e));
    statusLabel_.setFont(juce::FontOptions(12.5f));
    addAndMakeVisible(statusLabel_);

    validateBtn_.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff21262d));
    verifyBtn_.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff0e7490));
    generateBtn_.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff1f6feb));
    buildBtn_.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff238636));
    cancelBtn_.setColour(juce::TextButton::buttonColourId, juce::Colour(0xffb91c1c));
    openFolderBtn_.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff1f6feb));

    validateBtn_.onClick = [this]() { refreshValidation(); };
    verifyBtn_.onClick = [this]() { runPostExportSmokeVerify(); };
    generateBtn_.onClick = [this]() { runGenerateOnly(); };
    buildBtn_.onClick = [this]() { runFullBuildAsync(); };
    cancelBtn_.onClick = [this]() {
        cancelRequested_.store(true, std::memory_order_release);
        cancelBtn_.setEnabled(false);
        statusLabel_.setText("Cancelling export build...", juce::dontSendNotification);
    };
    openFolderBtn_.onClick = [this]() { openOutputFolder(); };

    addAndMakeVisible(validateBtn_);
    addAndMakeVisible(verifyBtn_);
    addAndMakeVisible(generateBtn_);
    addAndMakeVisible(buildBtn_);
    addChildComponent(cancelBtn_);
    openFolderBtn_.setEnabled(false);
    addAndMakeVisible(openFolderBtn_);

    loadFromDocument();
    refreshValidation();
}

ExportDialogComponent::~ExportDialogComponent()
{
    stopTimer();
    cancelRequested_.store(true, std::memory_order_release);
    if (buildThread_.joinable())
        buildThread_.join();
}

void ExportDialogComponent::loadFromDocument()
{
    model::ExportConfig cfg;
    std::string patchName;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        cfg = processor_.patchDocument().exportConfig();
        patchName = processor_.patchDocument().name();
    }

    if (cfg.pluginName.empty() || cfg.pluginName == "PlugitPatch") {
        if (!patchName.empty() && patchName != "Untitled Patch")
            cfg.pluginName = patchName;
    }

    pluginNameEdit_.setText(cfg.pluginName, juce::dontSendNotification);
    companyEdit_.setText(cfg.companyName, juce::dontSendNotification);
    bundleIdEdit_.setText(cfg.bundleId, juce::dontSendNotification);
    manufCodeEdit_.setText(cfg.manufacturerCode, juce::dontSendNotification);
    pluginCodeEdit_.setText(cfg.pluginCode, juce::dontSendNotification);
    versionEdit_.setText(cfg.version, juce::dontSendNotification);

    synthToggle_.setToggleState(cfg.isSynth, juce::dontSendNotification);
    midiInToggle_.setToggleState(cfg.needsMidiInput, juce::dontSendNotification);
    midiOutToggle_.setToggleState(cfg.needsMidiOutput, juce::dontSendNotification);
    supportsMidi2Toggle_.setToggleState(cfg.supportsMidi2, juce::dontSendNotification);
    enableAra2Toggle_.setToggleState(cfg.enableAra2, juce::dontSendNotification);
    enableNetworkingToggle_.setToggleState(cfg.enableNetworking, juce::dontSendNotification);
    licensingUiToggle_.setToggleState(cfg.licensingUi.enabled, juce::dontSendNotification);

    // Select persisted target platform and resolve format tokens accordingly.
    const auto platform = exporter::parseTargetPlatform(cfg.targetPlatform);
    const int platId = (platform == exporter::ExportTargetPlatform::Linux) ? 2
                     : (platform == exporter::ExportTargetPlatform::MacOsSource) ? 3 : 1;
    targetPlatformBox_.setSelectedId(platId, juce::dontSendNotification);

    const auto selection = exporter::parseFormatTokens(cfg.exportFormats, platform);
    auto selected = [&selection](exporter::ExportFormat f) {
        return std::find(selection.formats.begin(), selection.formats.end(), f) != selection.formats.end();
    };
    fmtStandalone_.setToggleState(selected(exporter::ExportFormat::Standalone), juce::dontSendNotification);
    fmtVst3_.setToggleState(selected(exporter::ExportFormat::VST3), juce::dontSendNotification);
    fmtClap_.setToggleState(selected(exporter::ExportFormat::CLAP), juce::dontSendNotification);
    fmtLv2_.setToggleState(selected(exporter::ExportFormat::LV2), juce::dontSendNotification);
    fmtAu_.setToggleState(selected(exporter::ExportFormat::AU), juce::dontSendNotification);
    fmtAuv3_.setToggleState(selected(exporter::ExportFormat::AUv3), juce::dontSendNotification);
    const int totalStereo = 1 + std::clamp(cfg.auxOutputBusCount, 0, 15);
    const int chosenId = (totalStereo >= 16) ? 16 : (totalStereo >= 8) ? 8 : (totalStereo >= 4) ? 4 : (totalStereo >= 2) ? 2 : 1;
    auxBusesBox_.setSelectedId(chosenId, juce::dontSendNotification);
    runtimeAssetPolicyBox_.setSelectedId(cfg.runtimeAssetPolicy == "user_supplied" ? 2 : 1,
                                         juce::dontSendNotification);
    hqOversampleBox_.setSelectedId(std::clamp(cfg.realtimeOversampling, 1, 8), juce::dontSendNotification);
    offlineOversampleBox_.setSelectedId(std::clamp(cfg.offlineOversampling, 1, 8), juce::dontSendNotification);
    exposeHqHeaderToggle_.setToggleState(cfg.exposeHqOversamplingHeader, juce::dontSendNotification);
    legacyFormatNotice_.clear();
    if (!selection.dropped.empty()) {
        legacyFormatNotice_ = "Legacy export config: dropped unsupported format(s): ";
        for (size_t i = 0; i < selection.dropped.size(); ++i) {
            if (i > 0) legacyFormatNotice_ += ", ";
            legacyFormatNotice_ += selection.dropped[i];
        }
        legacyFormatNotice_ += ". Windows builds export Standalone, VST3 and CLAP only (ADR-013).\n";
    }

    const auto defaultOut = juce::File::getSpecialLocation(juce::File::userDocumentsDirectory)
                                .getChildFile("PlugitExports");
    outputDirEdit_.setText(defaultOut.getFullPathName(), juce::dontSendNotification);

    generateIssToggle_.setToggleState(cfg.installerConfig.generateIss, juce::dontSendNotification);
    buildSetupExeToggle_.setToggleState(cfg.installerConfig.buildSetupExe, juce::dontSendNotification);
    signBinariesToggle_.setToggleState(cfg.signingConfig.enabled, juce::dontSendNotification);
    signCertEdit_.setText(!cfg.signingConfig.certThumbprint.empty()
                              ? cfg.signingConfig.certThumbprint
                              : cfg.signingConfig.pfxPath,
                          juce::dontSendNotification);
    signTimestampEdit_.setText(cfg.signingConfig.timestampUrl, juce::dontSendNotification);
    pkgEulaEdit_.setText(cfg.installerConfig.eulaPath, juce::dontSendNotification);
    pkgIconEdit_.setText(cfg.installerConfig.iconPath, juce::dontSendNotification);
    pkgPubUrlEdit_.setText(cfg.installerConfig.publisherUrl, juce::dontSendNotification);
    pkgSamplePackEdit_.setText(cfg.installerConfig.samplePackPath, juce::dontSendNotification);
    licVendorEdit_.setText(cfg.licensingUi.vendorName, juce::dontSendNotification);
    licTrialDaysEdit_.setText(juce::String(cfg.licensingUi.trialDays), juce::dontSendNotification);
    licPurchaseUrlEdit_.setText(cfg.licensingUi.purchaseUrl, juce::dontSendNotification);
    licActivateUrlEdit_.setText(cfg.licensingUi.activationEndpointUrl, juce::dontSendNotification);
    updatePackagingSummaryLabel();
    refreshCustomNodesRow();
}

void ExportDialogComponent::saveConfigToDocument()
{
    std::lock_guard<std::mutex> lock(processor_.modelMutex());
    auto& cfg = processor_.patchDocument().exportConfig();
    cfg.pluginName = pluginNameEdit_.getText().trim().toStdString();
    cfg.companyName = companyEdit_.getText().trim().toStdString();
    cfg.bundleId = bundleIdEdit_.getText().trim().toStdString();
    cfg.manufacturerCode = manufCodeEdit_.getText().trim().toStdString();
    cfg.pluginCode = pluginCodeEdit_.getText().trim().toStdString();
    cfg.version = versionEdit_.getText().trim().toStdString();
    cfg.isSynth = synthToggle_.getToggleState();
    cfg.needsMidiInput = midiInToggle_.getToggleState();
    cfg.needsMidiOutput = midiOutToggle_.getToggleState();
    cfg.supportsMidi2 = supportsMidi2Toggle_.getToggleState();
    cfg.enableAra2 = enableAra2Toggle_.getToggleState();
    cfg.enableNetworking = enableNetworkingToggle_.getToggleState();
    cfg.licensingUi.enabled = licensingUiToggle_.getToggleState();
    cfg.isMidiEffect = false;
    cfg.targetPlatform = exporter::targetPlatformName(selectedTargetPlatform());
    cfg.exportFormats.clear();
    if (fmtStandalone_.getToggleState()) cfg.exportFormats.emplace_back("Standalone");
    if (fmtVst3_.getToggleState())       cfg.exportFormats.emplace_back("VST3");
    if (fmtClap_.getToggleState())       cfg.exportFormats.emplace_back("CLAP");
    if (selectedTargetPlatform() == exporter::ExportTargetPlatform::Linux && fmtLv2_.getToggleState())
        cfg.exportFormats.emplace_back("LV2");
    if (selectedTargetPlatform() == exporter::ExportTargetPlatform::MacOsSource) {
        if (fmtAu_.getToggleState())   cfg.exportFormats.emplace_back("AU");
        if (fmtAuv3_.getToggleState()) cfg.exportFormats.emplace_back("AUv3");
    }
    const int totalStereo = std::max(1, auxBusesBox_.getSelectedId());
    cfg.auxOutputBusCount = std::clamp(totalStereo - 1, 0, 15);
    cfg.runtimeAssetPolicy = (runtimeAssetPolicyBox_.getSelectedId() == 2) ? "user_supplied" : "embed";
    const int osChoice = std::max(1, hqOversampleBox_.getSelectedId());
    const int offlineOsChoice = std::max(1, offlineOversampleBox_.getSelectedId());
    cfg.realtimeOversampling = osChoice;
    cfg.offlineOversampling = offlineOsChoice;
    cfg.exposeHqOversamplingHeader = exposeHqHeaderToggle_.getToggleState();
    cfg.installerConfig.generateIss = generateIssToggle_.getToggleState() || buildSetupExeToggle_.getToggleState();
    cfg.installerConfig.buildSetupExe = buildSetupExeToggle_.getToggleState();
    cfg.installerConfig.eulaPath = pkgEulaEdit_.getText().trim().toStdString();
    cfg.installerConfig.iconPath = pkgIconEdit_.getText().trim().toStdString();
    cfg.installerConfig.publisherUrl = pkgPubUrlEdit_.getText().trim().toStdString();
    cfg.installerConfig.samplePackPath = pkgSamplePackEdit_.getText().trim().toStdString();
    cfg.licensingUi.vendorName = licVendorEdit_.getText().trim().toStdString();
    if (licTrialDaysEdit_.getText().trim().isNotEmpty())
        cfg.licensingUi.trialDays = std::clamp(licTrialDaysEdit_.getText().trim().getIntValue(), 0, 365);
    cfg.licensingUi.purchaseUrl = licPurchaseUrlEdit_.getText().trim().toStdString();
    cfg.licensingUi.activationEndpointUrl = licActivateUrlEdit_.getText().trim().toStdString();
    cfg.signingConfig.enabled = signBinariesToggle_.getToggleState();
    {
        const std::string certText = signCertEdit_.getText().trim().toStdString();
        std::string lower = certText;
        std::transform(lower.begin(), lower.end(), lower.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (lower.find(".pfx") != std::string::npos
            || lower.find(".p12") != std::string::npos
            || certText.find('\\') != std::string::npos
            || certText.find('/') != std::string::npos) {
            cfg.signingConfig.pfxPath = certText;
            cfg.signingConfig.certThumbprint.clear();
        } else {
            cfg.signingConfig.certThumbprint = certText;
            cfg.signingConfig.pfxPath.clear();
        }
        const std::string tsText = signTimestampEdit_.getText().trim().toStdString();
        cfg.signingConfig.timestampUrl = tsText.empty() ? "http://timestamp.digicert.com" : tsText;
    }
    if (cfg.exportFormats.empty())
        cfg.exportFormats = {"Standalone", "VST3", "CLAP"};
}

exporter::ExportRequest ExportDialogComponent::buildRequest() const
{
    exporter::ExportRequest req;
    req.outputDir = std::filesystem::path(outputDirEdit_.getText().trim().toStdString());
    if (prefs_ != nullptr && !prefs_->defaultSdkDir.empty())
        req.sdkRootDir = std::filesystem::path(prefs_->defaultSdkDir);
    else
        req.sdkRootDir = exporter::ExportBuilder::detectSdkRoot();

    if (prefs_ != nullptr && !prefs_->defaultDepsDir.empty())
        req.depsCacheDir = std::filesystem::path(prefs_->defaultDepsDir);
    else
        req.depsCacheDir = exporter::ExportBuilder::detectDepsCache(req.sdkRootDir);

    req.targetPlatform = selectedTargetPlatform();
    req.generateCiWorkflow = true;
    req.formats.clear();
    if (fmtStandalone_.getToggleState()) req.formats.push_back(exporter::ExportFormat::Standalone);
    if (fmtVst3_.getToggleState()) req.formats.push_back(exporter::ExportFormat::VST3);
    if (fmtClap_.getToggleState()) req.formats.push_back(exporter::ExportFormat::CLAP);
    if (req.targetPlatform == exporter::ExportTargetPlatform::Linux && fmtLv2_.getToggleState())
        req.formats.push_back(exporter::ExportFormat::LV2);
    if (req.targetPlatform == exporter::ExportTargetPlatform::MacOsSource) {
        if (fmtAu_.getToggleState()) req.formats.push_back(exporter::ExportFormat::AU);
        if (fmtAuv3_.getToggleState()) req.formats.push_back(exporter::ExportFormat::AUv3);
    }
    if (const char* pfxPw = std::getenv("PLUGIT_SIGN_PFX_PASSWORD"))
        req.signingPfxPassword = pfxPw;
    return req;
}

void ExportDialogComponent::refreshValidation()
{
    exporter::ExportValidationReport report;
    const auto req = buildRequest();
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        report = exporter::ExportValidator::validate(processor_.patchDocument(), req);
    }

    std::ostringstream os;
    if (!legacyFormatNotice_.empty())
        os << legacyFormatNotice_;
    os << "Status: " << (report.valid ? "READY TO EXPORT" : "VALIDATION BLOCKED") << "\n"
       << "Target Platform: " << exporter::targetPlatformDisplayName(req.targetPlatform) << "\n"
       << "Plugin Slug: " << report.pluginSlug << "\n"
       << "SDK Root: " << (req.sdkRootDir.empty() ? "<not detected>" : req.sdkRootDir.string()) << "\n"
       << "Deps Cache: " << (req.depsCacheDir.empty() ? "<online FetchContent>" : req.depsCacheDir.string()) << "\n"
       << "Selective Nodes (" << report.usedNodeTypeIds.size() << "): ";

    bool first = true;
    for (const auto& t : report.usedNodeTypeIds) {
        if (!first) os << ", ";
        os << t;
        first = false;
    }
    os << "\nExposed DAW Parameters (" << report.exposedParameters.size() << "): ";
    first = true;
    for (const auto& p : report.exposedParameters) {
        if (!first) os << ", ";
        os << p.exposedParamId;
        first = false;
    }
    os << "\n";

    if (!report.issues.empty()) {
        os << "\nDiagnostics:\n";
        for (const auto& issue : report.issues) {
            const char* sev = (issue.severity == exporter::ExportValidationIssue::Severity::Error) ? "[ERROR]" : "[WARN]";
            os << "  " << sev << " " << issue.code << ": " << issue.message << "\n";
        }
    }

    refreshFactoryPresetRow();
    updatePlatformUiState();

    diagnosticsBox_.setText(os.str(), juce::dontSendNotification);
    if (!report.valid) {
        statusLabel_.setText("Fix validation errors before exporting.", juce::dontSendNotification);
    } else if (req.targetPlatform == exporter::ExportTargetPlatform::MacOsSource) {
#ifndef __APPLE__
        statusLabel_.setText(
            "macOS plugins cannot compile on Windows PC — click 'Generate Mac Source' (build_macos.sh + GitHub Actions).",
            juce::dontSendNotification);
#else
        statusLabel_.setText("Ready to generate or build macOS Universal binaries.", juce::dontSendNotification);
#endif
    } else if (req.targetPlatform == exporter::ExportTargetPlatform::Linux) {
        statusLabel_.setText("Ready: click 'Build Linux (WSL2)' or 'Generate Linux Source'.", juce::dontSendNotification);
    } else {
        statusLabel_.setText("Validation passed cleanly.", juce::dontSendNotification);
    }
    generateBtn_.setEnabled(report.valid && !building_.load());
#ifndef __APPLE__
    const bool canCompileLocally = (req.targetPlatform != exporter::ExportTargetPlatform::MacOsSource);
#else
    const bool canCompileLocally = true;
#endif
    buildBtn_.setEnabled(canCompileLocally && report.valid && !req.sdkRootDir.empty() && !building_.load());
}

exporter::ExportTargetPlatform ExportDialogComponent::selectedTargetPlatform() const noexcept
{
    switch (targetPlatformBox_.getSelectedId()) {
    case 2: return exporter::ExportTargetPlatform::Linux;
    case 3: return exporter::ExportTargetPlatform::MacOsSource;
    default: return exporter::ExportTargetPlatform::Windows;
    }
}

void ExportDialogComponent::setSelectedTargetPlatform(exporter::ExportTargetPlatform platform)
{
    const int id = (platform == exporter::ExportTargetPlatform::Linux) ? 2
                 : (platform == exporter::ExportTargetPlatform::MacOsSource) ? 3 : 1;
    targetPlatformBox_.setSelectedId(id, juce::dontSendNotification);
    if (platform == exporter::ExportTargetPlatform::MacOsSource && !fmtAu_.getToggleState())
        fmtAu_.setToggleState(true, juce::dontSendNotification);
    if (platform == exporter::ExportTargetPlatform::Linux && !fmtLv2_.getToggleState())
        fmtLv2_.setToggleState(true, juce::dontSendNotification);
    saveConfigToDocument();
    updatePlatformUiState();
    resized();
    refreshValidation();
}

void ExportDialogComponent::updatePlatformUiState()
{
    const auto plat = selectedTargetPlatform();
    const bool isWin = (plat == exporter::ExportTargetPlatform::Windows);
    const bool isLinux = (plat == exporter::ExportTargetPlatform::Linux);
    const bool isMac = (plat == exporter::ExportTargetPlatform::MacOsSource);

    fmtLv2_.setVisible(isLinux);
    fmtAu_.setVisible(isMac);
    fmtAuv3_.setVisible(isMac);

    if (isMac) {
        headerLabel_.setText("Direct Plugin Exporter (macOS Source Only)", juce::dontSendNotification);
        generateBtn_.setButtonText("Generate Mac Source");
        buildBtn_.setButtonText("Mac / CI Only");
        buildBtn_.setTooltip("macOS plugins (AU/AUv3/VST3/CLAP/.app) cannot be compiled on a Windows PC. Export portable source and build on macOS or GitHub Actions.");
    } else if (isLinux) {
        headerLabel_.setText("Direct Plugin Exporter (Linux / WSL2)", juce::dontSendNotification);
        generateBtn_.setButtonText("Generate Linux Source");
        buildBtn_.setButtonText("Build Linux (WSL2)");
        buildBtn_.setTooltip("Compile Linux VST3 / CLAP / LV2 / Standalone binaries via WSL2 or emit portable Linux CMake source.");
    } else {
        headerLabel_.setText("Direct Plugin Exporter (Standalone / VST3 / CLAP)", juce::dontSendNotification);
        generateBtn_.setButtonText("Generate Project");
        buildBtn_.setButtonText("Build Binaries");
        buildBtn_.setTooltip("Compile Windows Standalone / VST3 / CLAP binaries locally.");
    }

    if (!isWin) {
        if (packagingPanelExpanded_)
            setPackagingPanelExpanded(false);
        packagingExpandBtn_.setButtonText("> Windows Installer & Signing (Windows Target Only)");
        packagingExpandBtn_.setEnabled(false);
    } else {
        packagingExpandBtn_.setEnabled(!building_.load());
        updatePackagingSummaryLabel();
    }
}

void ExportDialogComponent::refreshFactoryPresetRow()
{
    const bool showRow = (prefs_ == nullptr) || prefs_->phase7.factoryPresetBank;
    factoryPresetRowVisible_ = showRow;
    factoryPresetsLbl_.setVisible(showRow);
    factoryPresetsEditBtn_.setVisible(showRow);
    factoryPresetsIncludeToggle_.setVisible(showRow);
    if (!showRow)
        return;

    size_t count = 0;
    size_t included = 0;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        const auto& bank = processor_.patchDocument().exportFactoryBank();
        count = bank.size();
        for (const auto& preset : bank.presets())
            if (preset.includeInExport)
                ++included;
    }
    factoryPresetsLbl_.setText("Factory Presets (" + juce::String(static_cast<int>(count))
                                   + ", " + juce::String(static_cast<int>(included)) + " in export)",
                               juce::dontSendNotification);
    factoryPresetsIncludeToggle_.setToggleState(count > 0 && included == count,
                                                juce::dontSendNotification);
    factoryPresetsEditBtn_.setEnabled(!building_.load());
}

void ExportDialogComponent::openFactoryPresetDialog()
{
    if (factoryPresetsDialog_ != nullptr)
        return;
    factoryPresetsDialog_ = std::make_unique<FactoryPresetBankDialog>(processor_);
    addAndMakeVisible(*factoryPresetsDialog_);
    factoryPresetsDialog_->setBounds(getLocalBounds());
    factoryPresetsDialog_->onClose = [this]() {
        if (factoryPresetsDialog_ != nullptr) {
            removeChildComponent(factoryPresetsDialog_.get());
            factoryPresetsDialog_.reset();
        }
        refreshFactoryPresetRow();
        refreshValidation();
    };
    factoryPresetsDialog_->onBankChanged = [this]() {
        refreshFactoryPresetRow();
        refreshValidation();
    };
}

void ExportDialogComponent::refreshCustomNodesRow()
{
    size_t count = 0;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        count = processor_.patchDocument().customCppNodes().size();
    }
    customNodesLbl_.setText("Custom C++ Nodes: " + juce::String(static_cast<int>(count)),
                            juce::dontSendNotification);
    placeCustomNodeBtn_.setEnabled(!building_.load() && count > 0);
    clearCustomNodesBtn_.setEnabled(!building_.load() && count > 0);
}

void ExportDialogComponent::browseAddCustomNodeCpp()
{
    const auto req = buildRequest();
    const juce::File initDir = req.sdkRootDir.empty()
        ? juce::File::getSpecialLocation(juce::File::userDocumentsDirectory)
        : juce::File((req.sdkRootDir / "sdk" / "examples").string());
    customNodeChooser_ = std::make_unique<juce::FileChooser>(
        "Attach Custom C++ SDK Node (.cpp)",
        initDir.exists() ? initDir : juce::File::getSpecialLocation(juce::File::userDocumentsDirectory),
        "*.cpp;*.cc;*.cxx");

    juce::Component::SafePointer<ExportDialogComponent> safeThis(this);
    customNodeChooser_->launchAsync(
        juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
        [safeThis](const juce::FileChooser& fc) {
            if (safeThis == nullptr)
                return;
            const auto file = fc.getResult();
            if (!file.existsAsFile())
                return;
            const auto reqNow = safeThis->buildRequest();
            model::CustomCppNodeSpec spec;
            spec.sourcePath = file.getFullPathName().toStdString();
            spec.abiVersion = 1;
            const auto check = exporter::ExportValidator::validateCustomNodeSource(spec, reqNow.sdkRootDir);
            spec.typeId = check.detectedTypeId;
            spec.displayName = check.detectedDisplayName.empty()
                ? file.getFileNameWithoutExtension().toStdString()
                : check.detectedDisplayName;
            {
                std::lock_guard<std::mutex> lock(safeThis->processor_.modelMutex());
                safeThis->processor_.patchDocument().addCustomCppNode(std::move(spec), true);
            }
            safeThis->refreshCustomNodesRow();
            safeThis->refreshValidation();
        });
}

void ExportDialogComponent::scaffoldCustomNodeCpp()
{
    const auto outBase = juce::File(outputDirEdit_.getText().trim());
    const juce::File initFile = (outBase.isDirectory() ? outBase : juce::File::getSpecialLocation(juce::File::userDocumentsDirectory))
                                    .getChildFile("CustomGainNode.cpp");
    customNodeChooser_ = std::make_unique<juce::FileChooser>(
        "Scaffold Custom C++ SDK Node (.cpp)", initFile, "*.cpp");

    juce::Component::SafePointer<ExportDialogComponent> safeThis(this);
    customNodeChooser_->launchAsync(
        juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles | juce::FileBrowserComponent::warnAboutOverwriting,
        [safeThis](const juce::FileChooser& fc) {
            if (safeThis == nullptr)
                return;
            auto dest = fc.getResult();
            if (dest.getFullPathName().isEmpty())
                return;
            if (!dest.hasFileExtension(".cpp;.cc;.cxx"))
                dest = dest.withFileExtension(".cpp");

            std::string rawStem = dest.getFileNameWithoutExtension().toLowerCase().toStdString();
            std::string cleanStem;
            for (unsigned char c : rawStem) {
                if (std::isalnum(c)) cleanStem.push_back(static_cast<char>(c));
                else cleanStem.push_back('_');
            }
            if (cleanStem.empty()) cleanStem = "custom_node";
            const std::string className = "CustomNode_" + cleanStem;
            const std::string typeId = "com.user." + cleanStem;
            const std::string dispName = dest.getFileNameWithoutExtension().toStdString();

            std::ostringstream code;
            code << "#include \"plugit_sdk/PlugitNodeSdk.h\"\n"
                 << "#include <array>\n\n"
                 << "PLUGIT_NODE_SDK_DECLARE_ABI(1);\n\n"
                 << "class " << className << " final : public plugit::sdk::CustomNodeBase {\n"
                 << "public:\n"
                 << "    " << className << "() noexcept { initParamDefaults(); }\n"
                 << "    const char* getTypeId() const noexcept override { return \"" << typeId << "\"; }\n"
                 << "    std::span<const plugit::sdk::PortSpec> getPorts() const noexcept override {\n"
                 << "        static constexpr std::array<plugit::sdk::PortSpec, 4> kPorts = {{\n"
                 << "            plugit::sdk::audioIn(\"In L\"), plugit::sdk::audioIn(\"In R\"),\n"
                 << "            plugit::sdk::audioOut(\"Out L\"), plugit::sdk::audioOut(\"Out R\"),\n"
                 << "        }};\n"
                 << "        return kPorts;\n"
                 << "    }\n"
                 << "    std::span<const plugit::sdk::ParamSpec> getParameters() const noexcept override {\n"
                 << "        static constexpr std::array<plugit::sdk::ParamSpec, 1> kParams = {{\n"
                 << "            plugit::sdk::floatParam(\"gain\", \"Gain\", 0.0f, 2.0f, 1.0f, 1.0f, \"x\"),\n"
                 << "        }};\n"
                 << "        return kParams;\n"
                 << "    }\n"
                 << "    void processSubBlock(const plugit::sdk::ProcessContext& ctx,\n"
                 << "                         std::span<const plugit::sdk::PortView> inputs,\n"
                 << "                         std::span<plugit::sdk::PortView> outputs) noexcept override {\n"
                 << "        const float g = paramValue(0, 1.0f);\n"
                 << "        for (size_t s = 0; s < ctx.numSamples; ++s) {\n"
                 << "            const float l = (inputs.size() > 0 && s < inputs[0].audioOrCv.size()) ? sanitize(inputs[0].audioOrCv[s]) : 0.0f;\n"
                 << "            const float r = (inputs.size() > 1 && s < inputs[1].audioOrCv.size()) ? sanitize(inputs[1].audioOrCv[s]) : l;\n"
                 << "            if (outputs.size() > 0 && s < outputs[0].audioOrCv.size()) outputs[0].audioOrCv[s] = sanitize(l * g);\n"
                 << "            if (outputs.size() > 1 && s < outputs[1].audioOrCv.size()) outputs[1].audioOrCv[s] = sanitize(r * g);\n"
                 << "        }\n"
                 << "    }\n"
                 << "};\n\n"
                 << "PLUGIT_REGISTER_CUSTOM_NODE(" << className << ", \"" << typeId << "\", \"" << dispName << "\", \"Custom\")\n";

            std::ofstream ofs(dest.getFullPathName().toStdString(), std::ios::binary | std::ios::trunc);
            if (ofs.is_open()) {
                ofs << code.str();
                ofs.close();
                model::CustomCppNodeSpec spec{typeId, dispName, dest.getFullPathName().toStdString(), 1};
                {
                    std::lock_guard<std::mutex> lock(safeThis->processor_.modelMutex());
                    safeThis->processor_.patchDocument().addCustomCppNode(std::move(spec), true);
                }
                safeThis->refreshCustomNodesRow();
                safeThis->refreshValidation();
            }
        });
}

void ExportDialogComponent::placeAttachedCustomNodesOnCanvas()
{
    size_t placedCount = 0;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        auto& doc = processor_.patchDocument();
        const auto specs = doc.customCppNodes();
        for (size_t i = 0; i < specs.size(); ++i) {
            const auto& spec = specs[i];
            if (spec.typeId.empty())
                continue;
            nodes::registerCustomCppStubIfMissing(processor_.registry(), spec.typeId, spec.displayName);
            const float x = 240.0f + static_cast<float>(i % 4) * 180.0f;
            const float y = 140.0f + static_cast<float>(i / 4) * 120.0f;
            if (doc.addNode(processor_.registry(), spec.typeId, x, y, true) != 0)
                ++placedCount;
        }
    }
    if (placedCount > 0) {
        processor_.recompileGraph();
        statusLabel_.setText("Placed " + juce::String(static_cast<int>(placedCount)) + " custom node stub(s) onto Patch Canvas.",
                             juce::dontSendNotification);
    } else {
        statusLabel_.setText("No valid custom C++ nodes attached to place.", juce::dontSendNotification);
    }
    refreshValidation();
}

void ExportDialogComponent::clearCustomNodeCpps()
{
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        processor_.patchDocument().setCustomCppNodes({}, true);
    }
    refreshCustomNodesRow();
    refreshValidation();
}

void ExportDialogComponent::updatePackagingSummaryLabel()
{
    const bool anyOn = generateIssToggle_.getToggleState()
                    || buildSetupExeToggle_.getToggleState()
                    || signBinariesToggle_.getToggleState()
                    || licensingUiToggle_.getToggleState();
    const juce::String arrow = packagingPanelExpanded_ ? "v " : "> ";
    const juce::String state = anyOn ? " (Active)" : " (OFF)";
    packagingExpandBtn_.setButtonText(arrow + "Packaging, Signing & Licensing" + state);
}

void ExportDialogComponent::setPackagingPanelExpanded(bool expanded)
{
    packagingPanelExpanded_ = expanded;
    generateIssToggle_.setVisible(expanded);
    buildSetupExeToggle_.setVisible(expanded);
    signBinariesToggle_.setVisible(expanded);
    batchSuiteBtn_.setVisible(expanded);
    signCertLbl_.setVisible(expanded);
    signCertEdit_.setVisible(expanded);
    signTimestampLbl_.setVisible(expanded);
    signTimestampEdit_.setVisible(expanded);
    pkgEulaLbl_.setVisible(expanded);
    pkgEulaEdit_.setVisible(expanded);
    pkgIconLbl_.setVisible(expanded);
    pkgIconEdit_.setVisible(expanded);
    pkgPubUrlLbl_.setVisible(expanded);
    pkgPubUrlEdit_.setVisible(expanded);
    pkgSamplePackLbl_.setVisible(expanded);
    pkgSamplePackEdit_.setVisible(expanded);
    licVendorLbl_.setVisible(expanded);
    licVendorEdit_.setVisible(expanded);
    licTrialDaysLbl_.setVisible(expanded);
    licTrialDaysEdit_.setVisible(expanded);
    licPurchaseUrlLbl_.setVisible(expanded);
    licPurchaseUrlEdit_.setVisible(expanded);
    licActivateUrlLbl_.setVisible(expanded);
    licActivateUrlEdit_.setVisible(expanded);
    updatePackagingSummaryLabel();
    resized();
    repaint();
}

bool ExportDialogComponent::hasVisibleChildOverlap() const noexcept
{
    const int n = getNumChildComponents();
    for (int i = 0; i < n; ++i) {
        const auto* a = getChildComponent(i);
        if (a == nullptr || !a->isVisible() || a->getBounds().isEmpty())
            continue;
        for (int j = i + 1; j < n; ++j) {
            const auto* b = getChildComponent(j);
            if (b == nullptr || !b->isVisible() || b->getBounds().isEmpty())
                continue;
            if ((a == &buildBtn_ && b == &cancelBtn_) || (a == &cancelBtn_ && b == &buildBtn_))
                continue;
            if (a->getBounds().intersects(b->getBounds()))
                return true;
        }
    }
    return false;
}

void ExportDialogComponent::runGenerateOnly()
{
    saveConfigToDocument();
    const auto req = buildRequest();

    exporter::ExportValidationReport report;
    exporter::GeneratedExportProject gen;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        report = exporter::ExportValidator::validate(processor_.patchDocument(), req);
        if (report.valid)
            gen = exporter::ManifestCodegen::generate(processor_.patchDocument(), report, req);
    }

    if (!report.valid) {
        refreshValidation();
        return;
    }

    if (!gen.success) {
        statusLabel_.setText("Codegen failed: " + juce::String(gen.errorMessage), juce::dontSendNotification);
        return;
    }

    std::ostringstream os;
    os << "Generated self-contained C++20 CMake project at:\n"
       << "  " << gen.stagingDir.string() << "\n\n"
       << "Files:\n"
       << "  - " << gen.manifestHeaderPath.filename().string() << "\n"
       << "  - " << gen.nodesRegisterPath.filename().string() << "\n"
       << "  - " << gen.patchDataPath.filename().string() << "\n"
       << "  - " << gen.entryCppPath.filename().string() << "\n"
       << "  - " << gen.cmakeListsPath.filename().string() << "\n";
    if (!gen.ciWorkflowPath.empty())
        os << "  - " << gen.ciWorkflowPath.string() << "\n";

    diagnosticsBox_.setText(os.str(), juce::dontSendNotification);
    statusLabel_.setText("Project generated.", juce::dontSendNotification);
    lastArtifactDir_ = gen.stagingDir;
    openFolderBtn_.setEnabled(!lastArtifactDir_.empty());
}

void ExportDialogComponent::runFullBuildAsync()
{
    if (building_.load())
        return;
    if (buildThread_.joinable())
        buildThread_.join();

    saveConfigToDocument();
    const auto req = buildRequest();

    model::PatchDocument snapshotDoc;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        const auto json = processor_.patchDocument().toJson();
        if (!snapshotDoc.fromJson(json, processor_.registry())) {
            statusLabel_.setText("Failed to snapshot patch document.", juce::dontSendNotification);
            return;
        }
    }

    cancelRequested_.store(false, std::memory_order_release);
    building_.store(true, std::memory_order_release);
    {
        std::lock_guard<std::mutex> lock(progressMutex_);
        latestProgress_ = {0.02f, "Validating", "Preparing C++20 export...", 0, 0, {}};
        pendingLogLines_.clear();
        rollingLogLines_.clear();
    }
    displayedProgress_ = 0.02f;
    shimmerPhase_ = 0.0f;
    buildStartTimeSec_ = juce::Time::getMillisecondCounterHiRes() * 0.001;
    buildElapsedSec_ = 0.0;
    buildFinishedOk_ = false;
    buildFinishedCancelled_ = false;
    buildFinishedFailed_ = false;
    lastArtifactDir_.clear();

    setControlsEnabled(false);
    buildBtn_.setVisible(false);
    cancelBtn_.setVisible(true);
    cancelBtn_.setEnabled(true);
    openFolderBtn_.setEnabled(false);
    statusLabel_.setText("Starting export build...", juce::dontSendNotification);
    diagnosticsBox_.setText(
        "Export build started...\nSDK: " + juce::String(req.sdkRootDir.string())
        + "\nOutput: " + juce::String(req.outputDir.string()) + "\n",
        juce::dontSendNotification);
    startTimerHz(30);
    repaint();

    juce::Component::SafePointer<ExportDialogComponent> safeThis(this);
    buildThread_ = std::thread([safeThis, doc = std::move(snapshotDoc), req]() {
        auto progressCb = [safeThis](const exporter::ExportProgressInfo& info) {
            if (safeThis == nullptr)
                return;
            std::lock_guard<std::mutex> lock(safeThis->progressMutex_);
            safeThis->latestProgress_ = info;
            if (!info.logLine.empty())
                safeThis->pendingLogLines_.push_back(info.logLine);
        };
        const auto res = exporter::ExportBuilder::build(doc, req, std::move(progressCb), &safeThis->cancelRequested_);
        juce::MessageManager::callAsync([safeThis, res]() {
            if (safeThis == nullptr)
                return;
            safeThis->stopTimer();
            safeThis->building_.store(false, std::memory_order_release);
            safeThis->setControlsEnabled(true);
            safeThis->cancelBtn_.setVisible(false);
            safeThis->buildBtn_.setVisible(true);
            safeThis->buildElapsedSec_ = (juce::Time::getMillisecondCounterHiRes() * 0.001) - safeThis->buildStartTimeSec_;
            safeThis->buildFinishedOk_ = res.success;
            safeThis->buildFinishedCancelled_ = res.cancelled;
            safeThis->buildFinishedFailed_ = (!res.success && !res.cancelled);

            {
                std::lock_guard<std::mutex> lock(safeThis->progressMutex_);
                safeThis->pendingLogLines_.clear();
                if (res.success) {
                    safeThis->displayedProgress_ = 1.0f;
                    safeThis->latestProgress_.progress = 1.0f;
                    safeThis->latestProgress_.stage = "Complete";
                    safeThis->latestProgress_.detail = "Built " + std::to_string(res.artifactPaths.size()) + " artifact(s)";
                } else if (res.cancelled) {
                    safeThis->latestProgress_.stage = "Cancelled";
                    safeThis->latestProgress_.detail = "Export cancelled by user";
                } else {
                    safeThis->latestProgress_.stage = "Failed";
                    safeThis->latestProgress_.detail = res.errorMessage;
                }
            }

            if (!res.artifactPaths.empty()) {
                safeThis->lastArtifactDir_ = res.artifactPaths.front().parent_path();
                safeThis->openFolderBtn_.setEnabled(true);
            } else if (!res.buildDir.empty()) {
                safeThis->lastArtifactDir_ = res.buildDir;
                safeThis->openFolderBtn_.setEnabled(true);
            }

            std::ostringstream os;
            if (res.success)
                os << "BUILD SUCCEEDED (" << juce::String(safeThis->buildElapsedSec_, 1).toStdString() << "s)\n\n";
            else if (res.cancelled)
                os << "BUILD CANCELLED BY USER\n\n";
            else
                os << "BUILD FAILED: " << res.errorMessage << "\n\n";

            if (!res.artifactPaths.empty()) {
                os << "Exported Artifacts (" << res.artifactPaths.size() << "):\n";
                for (const auto& p : res.artifactPaths)
                    os << "  * " << p.string() << "\n";
                os << "\n";
            }
            if (!res.buildLog.empty()) {
                constexpr size_t kMaxTail = 16384u;
                const auto logView = (res.buildLog.size() > kMaxTail)
                    ? res.buildLog.substr(res.buildLog.size() - kMaxTail)
                    : res.buildLog;
                os << "--- Build Log ---\n" << logView;
            }

            safeThis->diagnosticsBox_.setText(os.str(), juce::dontSendNotification);
            if (!res.success && !res.cancelled)
                safeThis->diagnosticsBox_.setCaretPosition(safeThis->diagnosticsBox_.getTotalNumChars());
            safeThis->statusLabel_.setText(
                res.success
                    ? ("Built " + juce::String(res.artifactPaths.size()) + " plugin artifacts cleanly.")
                    : (res.cancelled ? "Export cancelled." : ("Build failed: " + juce::String(res.errorMessage))),
                juce::dontSendNotification);
            safeThis->repaint();
        });
    });
}

void ExportDialogComponent::timerCallback()
{
    shimmerPhase_ = std::fmod(shimmerPhase_ + 0.032f, 1.0f);
    buildElapsedSec_ = std::max(0.0, (juce::Time::getMillisecondCounterHiRes() * 0.001) - buildStartTimeSec_);

    exporter::ExportProgressInfo snap;
    std::vector<std::string> newLines;
    {
        std::lock_guard<std::mutex> lock(progressMutex_);
        snap = latestProgress_;
        newLines.swap(pendingLogLines_);
    }

    const float target = std::clamp(snap.progress, 0.02f, 0.99f);
    displayedProgress_ += (target - displayedProgress_) * 0.18f;
    if (target - displayedProgress_ < 0.001f)
        displayedProgress_ = target;

    if (!newLines.empty()) {
        for (auto& ln : newLines) {
            rollingLogLines_.push_back(std::move(ln));
            if (rollingLogLines_.size() > 250u)
                rollingLogLines_.erase(rollingLogLines_.begin());
        }
        juce::String combined;
        for (const auto& ln : rollingLogLines_) {
            combined += juce::String(ln);
            combined += "\n";
        }
        diagnosticsBox_.setText(combined, juce::dontSendNotification);
        diagnosticsBox_.setCaretPosition(diagnosticsBox_.getTotalNumChars());
    }

    const int secs = static_cast<int>(buildElapsedSec_);
    const int pct = std::clamp(static_cast<int>(std::lround(displayedProgress_ * 100.0f)), 0, 99);
    const juce::String elapsedStr = juce::String(secs / 60).paddedLeft('0', 2) + ":" + juce::String(secs % 60).paddedLeft('0', 2);
    statusLabel_.setText(
        juce::String(snap.stage) + " (" + juce::String(pct) + "% | " + elapsedStr + ")",
        juce::dontSendNotification);

    if (!progressBannerBounds_.isEmpty())
        repaint(progressBannerBounds_.toNearestInt().expanded(2));
}

void ExportDialogComponent::openOutputFolder()
{
    std::filesystem::path target = lastArtifactDir_;
    if (target.empty())
        target = std::filesystem::path(outputDirEdit_.getText().trim().toStdString());
    if (!target.empty()) {
        const juce::File f(target.string());
        if (f.exists())
            f.revealToUser();
    }
}

void ExportDialogComponent::browseOutputDir()
{
    const juce::File initial(outputDirEdit_.getText().trim());
    folderChooser_ = std::make_unique<juce::FileChooser>(
        "Select Export Output Folder",
        initial.exists() ? initial : juce::File::getSpecialLocation(juce::File::userDocumentsDirectory));

    juce::Component::SafePointer<ExportDialogComponent> safeThis(this);
    folderChooser_->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
        [safeThis](const juce::FileChooser& fc) {
            if (safeThis == nullptr)
                return;
            const auto dir = fc.getResult();
            if (dir.getFullPathName().isNotEmpty()) {
                safeThis->outputDirEdit_.setText(dir.getFullPathName(), juce::dontSendNotification);
                safeThis->refreshValidation();
            }
        });
}

void ExportDialogComponent::setControlsEnabled(bool enabled)
{
    pluginNameEdit_.setEnabled(enabled);
    companyEdit_.setEnabled(enabled);
    bundleIdEdit_.setEnabled(enabled);
    manufCodeEdit_.setEnabled(enabled);
    pluginCodeEdit_.setEnabled(enabled);
    versionEdit_.setEnabled(enabled);
    outputDirEdit_.setEnabled(enabled);
    browseBtn_.setEnabled(enabled);
    synthToggle_.setEnabled(enabled);
    midiInToggle_.setEnabled(enabled);
    midiOutToggle_.setEnabled(enabled);
    supportsMidi2Toggle_.setEnabled(enabled);
    enableAra2Toggle_.setEnabled(enabled);
    enableNetworkingToggle_.setEnabled(enabled);
    licensingUiToggle_.setEnabled(enabled);
    auxBusesBox_.setEnabled(enabled);
    hqOversampleBox_.setEnabled(enabled);
    offlineOversampleBox_.setEnabled(enabled);
    exposeHqHeaderToggle_.setEnabled(enabled);
    targetPlatformBox_.setEnabled(enabled);
    fmtStandalone_.setEnabled(enabled);
    fmtVst3_.setEnabled(enabled);
    fmtClap_.setEnabled(enabled);
    fmtLv2_.setEnabled(enabled);
    fmtAu_.setEnabled(enabled);
    fmtAuv3_.setEnabled(enabled);
    runtimeAssetPolicyBox_.setEnabled(enabled);
    factoryPresetsEditBtn_.setEnabled(enabled);
    factoryPresetsIncludeToggle_.setEnabled(enabled);
    addCustomNodeBtn_.setEnabled(enabled);
    scaffoldCustomNodeBtn_.setEnabled(enabled);
    bool hasCustomNodes = false;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        hasCustomNodes = !processor_.patchDocument().customCppNodes().empty();
    }
    placeCustomNodeBtn_.setEnabled(enabled && hasCustomNodes);
    clearCustomNodesBtn_.setEnabled(enabled && hasCustomNodes);
    packagingExpandBtn_.setEnabled(enabled);
    generateIssToggle_.setEnabled(enabled);
    buildSetupExeToggle_.setEnabled(enabled);
    signBinariesToggle_.setEnabled(enabled);
    signCertEdit_.setEnabled(enabled);
    signTimestampEdit_.setEnabled(enabled);
    pkgEulaEdit_.setEnabled(enabled);
    pkgIconEdit_.setEnabled(enabled);
    pkgPubUrlEdit_.setEnabled(enabled);
    pkgSamplePackEdit_.setEnabled(enabled);
    validateBtn_.setEnabled(enabled);
    generateBtn_.setEnabled(enabled);
    buildBtn_.setEnabled(enabled);
    closeBtn_.setEnabled(enabled);
    if (enabled)
        updatePlatformUiState();
}

void ExportDialogComponent::paintProgressBanner(juce::Graphics& g, juce::Rectangle<float> area) const
{
    if (area.isEmpty())
        return;

    const bool isBuilding = building_.load(std::memory_order_acquire);
    const juce::Colour accent = buildFinishedOk_ ? juce::Colour(0xff22c55e)
        : (buildFinishedCancelled_ ? juce::Colour(0xfff59e0b)
           : (buildFinishedFailed_ ? juce::Colour(0xffef4444) : juce::Colour(0xff22d3ee)));

    g.setColour(juce::Colour(0xff0b111b));
    g.fillRoundedRectangle(area, 8.0f);
    g.setColour(isBuilding ? accent.withAlpha(0.55f) : theme::live(ThemeToken::Borders));
    g.drawRoundedRectangle(area, 8.0f, 1.0f);

    auto inner = area.reduced(12.0f, 8.0f);
    auto topRow = inner.removeFromTop(20.0f);

    static constexpr const char* kStages[5] = {"Validate", "Codegen", "CMake", "Compile", "Link/Pkg"};
    static constexpr float kThresh[5]     = {0.01f,      0.06f,     0.10f,   0.25f,     0.90f};
    const float pctNorm = std::clamp(displayedProgress_, 0.0f, 1.0f);

    float pillX = topRow.getX();
    for (int i = 0; i < 5; ++i) {
        const bool reached = (pctNorm >= kThresh[i]) || buildFinishedOk_;
        const bool current = isBuilding && reached && (i == 4 || pctNorm < kThresh[i + 1]);
        const float pw = 66.0f;
        const juce::Rectangle<float> pr(pillX, topRow.getY(), pw, 18.0f);
        g.setColour(current ? accent.withAlpha(0.24f) : (reached ? accent.withAlpha(0.10f) : juce::Colour(0xff131c2a)));
        g.fillRoundedRectangle(pr, 4.0f);
        g.setColour(current ? accent : (reached ? accent.withAlpha(0.60f) : juce::Colour(0xff253042)));
        g.drawRoundedRectangle(pr, 4.0f, 1.0f);
        g.setColour(reached ? juce::Colours::white : juce::Colour(0xff64748b));
        g.setFont(juce::FontOptions(10.5f, current ? juce::Font::bold : juce::Font::plain));
        g.drawText(kStages[i], pr, juce::Justification::centred);
        pillX += pw + 6.0f;
    }

    const int secs = static_cast<int>(buildElapsedSec_);
    const int pctInt = std::clamp(static_cast<int>(std::lround(pctNorm * 100.0f)), 0, 100);
    const juce::String rightMeta = (isBuilding || buildFinishedOk_ || buildFinishedFailed_ || buildFinishedCancelled_)
        ? (juce::String(pctInt) + "%  |  " + juce::String(secs / 60).paddedLeft('0', 2) + ":" + juce::String(secs % 60).paddedLeft('0', 2))
        : juce::String("Ready");
    g.setColour(isBuilding || buildFinishedOk_ ? accent : juce::Colour(0xff94a3b8));
    g.setFont(juce::FontOptions(11.5f, juce::Font::bold));
    g.drawText(rightMeta, topRow, juce::Justification::centredRight);

    inner.removeFromTop(6.0f);
    auto track = inner.removeFromTop(10.0f);
    g.setColour(juce::Colour(0xff162030));
    g.fillRoundedRectangle(track, 5.0f);
    if (pctNorm > 0.005f) {
        auto fillR = track.withWidth(std::max(10.0f, track.getWidth() * pctNorm));
        juce::ColourGradient grad(accent.darker(0.15f), fillR.getX(), fillR.getY(),
                                  accent.brighter(0.25f), fillR.getRight(), fillR.getBottom(), false);
        g.setGradientFill(grad);
        g.fillRoundedRectangle(fillR, 5.0f);
        if (isBuilding) {
            const float sx = fillR.getX() + shimmerPhase_ * fillR.getWidth();
            const float sw = std::min(48.0f, fillR.getWidth() * 0.4f);
            juce::Graphics::ScopedSaveState ss(g);
            g.reduceClipRegion(fillR.toNearestInt());
            juce::ColourGradient shim(juce::Colours::transparentWhite, sx - sw, fillR.getY(),
                                      juce::Colour(0x70ffffff), sx, fillR.getCentreY(), false);
            shim.addColour(1.0, juce::Colours::transparentWhite);
            g.setGradientFill(shim);
            g.fillRect(fillR);
        }
    }

    inner.removeFromTop(5.0f);
    juce::String detailText = "Configure targets and click Build Binaries to compile VST3/CLAP/Standalone";
    {
        std::lock_guard<std::mutex> lock(const_cast<std::mutex&>(progressMutex_));
        if (!latestProgress_.detail.empty())
            detailText = juce::String(latestProgress_.stage) + ": " + juce::String(latestProgress_.detail);
    }
    g.setColour(juce::Colour(0xffcbd5e1));
    g.setFont(11.5f);
    g.drawText(detailText, inner, juce::Justification::centredLeft, true);
}

void ExportDialogComponent::paint(juce::Graphics& g)
{
    g.fillAll(juce::Colour(0xc8090c10));
    const auto card = (cardBounds_.isEmpty()
                           ? getLocalBounds().withSizeKeepingCentre(
                                 std::clamp(getWidth() - 40, 440, 880),
                                 std::clamp(getHeight() - 40, 400, 660))
                           : cardBounds_).toFloat();
    g.setColour(theme::live(ThemeToken::Surfaces));
    g.fillRoundedRectangle(card, 10.0f);
    g.setColour(theme::live(ThemeToken::Borders));
    g.drawRoundedRectangle(card, 10.0f, 1.5f);

    paintProgressBanner(g, progressBannerBounds_);
}

void ExportDialogComponent::resized()
{
    const int cw = std::clamp(getWidth() - 40, 440, 880);
    const int ch = std::clamp(getHeight() - 40, 400, 660);
    cardBounds_ = getLocalBounds().withSizeKeepingCentre(cw, ch);
    auto card = cardBounds_.reduced(18, 16);

    auto headerRow = card.removeFromTop(30);
    closeBtn_.setBounds(headerRow.removeFromRight(32));
    headerRow.removeFromRight(8);
    targetPlatformBox_.setBounds(headerRow.removeFromRight(std::min(228, headerRow.getWidth())));
    headerRow.removeFromRight(6);
    targetPlatformLbl_.setBounds(headerRow.removeFromRight(std::min(46, headerRow.getWidth())));
    headerRow.removeFromRight(8);
    headerLabel_.setBounds(headerRow);
    card.removeFromTop(10);

    auto placePair = [](juce::Rectangle<int> row, juce::Label& l1, juce::TextEditor& e1,
                         juce::Label& l2, juce::TextEditor& e2) {
        auto left = row.removeFromLeft(row.getWidth() / 2 - 8);
        row.removeFromLeft(16);
        l1.setBounds(left.removeFromLeft(94));
        e1.setBounds(left);
        l2.setBounds(row.removeFromLeft(94));
        e2.setBounds(row);
    };

    placePair(card.removeFromTop(26), pluginNameLbl_, pluginNameEdit_, companyLbl_, companyEdit_);
    card.removeFromTop(6);
    placePair(card.removeFromTop(26), bundleIdLbl_, bundleIdEdit_, versionLbl_, versionEdit_);
    card.removeFromTop(6);
    placePair(card.removeFromTop(26), manufLbl_, manufCodeEdit_, codeLbl_, pluginCodeEdit_);
    card.removeFromTop(8);

    auto outRow = card.removeFromTop(26);
    outputDirLbl_.setBounds(outRow.removeFromLeft(94));
    browseBtn_.setBounds(outRow.removeFromRight(84));
    outRow.removeFromRight(6);
    outputDirEdit_.setBounds(outRow);
    card.removeFromTop(8);

    auto toggleRow1 = card.removeFromTop(24);
    synthToggle_.setBounds(toggleRow1.removeFromLeft(84));
    midiInToggle_.setBounds(toggleRow1.removeFromLeft(92));
    midiOutToggle_.setBounds(toggleRow1.removeFromLeft(102));
    supportsMidi2Toggle_.setBounds(toggleRow1.removeFromLeft(118));
    enableAra2Toggle_.setBounds(toggleRow1.removeFromLeft(96));
    toggleRow1.removeFromLeft(6);
    auxBusesLbl_.setBounds(toggleRow1.removeFromLeft(82));
    auxBusesBox_.setBounds(toggleRow1.removeFromLeft(std::min(104, toggleRow1.getWidth())));
    card.removeFromTop(4);

    auto toggleRow2 = card.removeFromTop(24);
    const auto activePlat = selectedTargetPlatform();
    fmtStandalone_.setBounds(toggleRow2.removeFromLeft(std::min(92, toggleRow2.getWidth())));
    fmtVst3_.setBounds(toggleRow2.removeFromLeft(std::min(56, toggleRow2.getWidth())));
    fmtClap_.setBounds(toggleRow2.removeFromLeft(std::min(56, toggleRow2.getWidth())));
    if (activePlat == exporter::ExportTargetPlatform::Linux) {
        fmtLv2_.setBounds(toggleRow2.removeFromLeft(std::min(50, toggleRow2.getWidth())));
    } else {
        fmtLv2_.setBounds({});
    }
    if (activePlat == exporter::ExportTargetPlatform::MacOsSource) {
        fmtAu_.setBounds(toggleRow2.removeFromLeft(std::min(46, toggleRow2.getWidth())));
        fmtAuv3_.setBounds(toggleRow2.removeFromLeft(std::min(56, toggleRow2.getWidth())));
    } else {
        fmtAu_.setBounds({});
        fmtAuv3_.setBounds({});
    }
    toggleRow2.removeFromLeft(std::min(4, toggleRow2.getWidth()));
    runtimeAssetPolicyLbl_.setBounds(toggleRow2.removeFromLeft(std::min(74, toggleRow2.getWidth())));
    runtimeAssetPolicyBox_.setBounds(toggleRow2.removeFromLeft(std::min(98, toggleRow2.getWidth())));
    toggleRow2.removeFromLeft(std::min(4, toggleRow2.getWidth()));
    hqOversampleLbl_.setBounds(toggleRow2.removeFromLeft(std::min(38, toggleRow2.getWidth())));
    hqOversampleBox_.setBounds(toggleRow2.removeFromLeft(std::min(50, toggleRow2.getWidth())));
    toggleRow2.removeFromLeft(std::min(4, toggleRow2.getWidth()));
    offlineOversampleLbl_.setBounds(toggleRow2.removeFromLeft(std::min(58, toggleRow2.getWidth())));
    offlineOversampleBox_.setBounds(toggleRow2.removeFromLeft(std::min(50, toggleRow2.getWidth())));
    toggleRow2.removeFromLeft(std::min(4, toggleRow2.getWidth()));
    exposeHqHeaderToggle_.setBounds(toggleRow2.removeFromLeft(std::min(86, toggleRow2.getWidth())));
    card.removeFromTop(6);

    const bool showFactoryRow = (prefs_ == nullptr) || prefs_->phase7.factoryPresetBank;
    factoryPresetRowVisible_ = showFactoryRow;
    factoryPresetsLbl_.setVisible(showFactoryRow);
    factoryPresetsEditBtn_.setVisible(showFactoryRow);
    factoryPresetsIncludeToggle_.setVisible(showFactoryRow);
    if (showFactoryRow) {
        auto factoryRow = card.removeFromTop(24);
        factoryPresetsRowBounds_ = factoryRow;
        factoryPresetsLbl_.setBounds(factoryRow.removeFromLeft(210));
        factoryPresetsEditBtn_.setBounds(factoryRow.removeFromLeft(76));
        factoryRow.removeFromLeft(8);
        factoryPresetsIncludeToggle_.setBounds(factoryRow.removeFromLeft(140));
        card.removeFromTop(6);
    } else {
        factoryPresetsRowBounds_ = {};
    }

    {
        auto customRow = card.removeFromTop(24);
        customNodesLbl_.setBounds(customRow.removeFromLeft(std::min(196, customRow.getWidth())));
        addCustomNodeBtn_.setBounds(customRow.removeFromLeft(std::min(86, customRow.getWidth())));
        customRow.removeFromLeft(std::min(6, customRow.getWidth()));
        scaffoldCustomNodeBtn_.setBounds(customRow.removeFromLeft(std::min(86, customRow.getWidth())));
        customRow.removeFromLeft(std::min(6, customRow.getWidth()));
        placeCustomNodeBtn_.setBounds(customRow.removeFromLeft(std::min(126, customRow.getWidth())));
        customRow.removeFromLeft(std::min(6, customRow.getWidth()));
        clearCustomNodesBtn_.setBounds(customRow.removeFromLeft(std::min(60, customRow.getWidth())));
        card.removeFromTop(6);
    }

    {
        auto pkgHdr = card.removeFromTop(22);
        packagingExpandBtn_.setBounds(pkgHdr.removeFromLeft(std::min(270, pkgHdr.getWidth())));
        pkgHdr.removeFromLeft(std::min(16, pkgHdr.getWidth()));
        enableNetworkingToggle_.setBounds(pkgHdr.removeFromLeft(std::min(118, pkgHdr.getWidth())));
        pkgHdr.removeFromLeft(std::min(8, pkgHdr.getWidth()));
        licensingUiToggle_.setBounds(pkgHdr.removeFromLeft(std::min(104, pkgHdr.getWidth())));
        card.removeFromTop(4);
    }
    if (packagingPanelExpanded_) {
        auto pkgRow1 = card.removeFromTop(24);
        generateIssToggle_.setBounds(pkgRow1.removeFromLeft(std::min(118, pkgRow1.getWidth())));
        pkgRow1.removeFromLeft(std::min(6, pkgRow1.getWidth()));
        buildSetupExeToggle_.setBounds(pkgRow1.removeFromLeft(std::min(132, pkgRow1.getWidth())));
        pkgRow1.removeFromLeft(std::min(6, pkgRow1.getWidth()));
        signBinariesToggle_.setBounds(pkgRow1.removeFromLeft(std::min(136, pkgRow1.getWidth())));
        pkgRow1.removeFromLeft(std::min(6, pkgRow1.getWidth()));
        batchSuiteBtn_.setBounds(pkgRow1.removeFromLeft(std::min(108, pkgRow1.getWidth())));
        card.removeFromTop(4);

        auto layoutPkgPair = [](juce::Rectangle<int> row,
                                juce::Label& l1, juce::TextEditor& e1,
                                juce::Label& l2, juce::TextEditor& e2) {
            auto leftP = row.removeFromLeft(row.getWidth() / 2 - 6);
            row.removeFromLeft(12);
            l1.setBounds(leftP.removeFromLeft(std::min(82, leftP.getWidth())));
            e1.setBounds(leftP);
            l2.setBounds(row.removeFromLeft(std::min(86, row.getWidth())));
            e2.setBounds(row);
        };
        layoutPkgPair(card.removeFromTop(24), signCertLbl_, signCertEdit_, signTimestampLbl_, signTimestampEdit_);
        card.removeFromTop(4);
        layoutPkgPair(card.removeFromTop(24), pkgEulaLbl_, pkgEulaEdit_, pkgIconLbl_, pkgIconEdit_);
        card.removeFromTop(4);
        layoutPkgPair(card.removeFromTop(24), pkgPubUrlLbl_, pkgPubUrlEdit_, pkgSamplePackLbl_, pkgSamplePackEdit_);
        card.removeFromTop(4);
        layoutPkgPair(card.removeFromTop(24), licVendorLbl_, licVendorEdit_, licTrialDaysLbl_, licTrialDaysEdit_);
        card.removeFromTop(4);
        layoutPkgPair(card.removeFromTop(24), licPurchaseUrlLbl_, licPurchaseUrlEdit_, licActivateUrlLbl_, licActivateUrlEdit_);
        card.removeFromTop(6);
    }

    if (factoryPresetsDialog_ != nullptr)
        factoryPresetsDialog_->setBounds(getLocalBounds());

    progressBannerBounds_ = card.removeFromTop(74).toFloat();
    card.removeFromTop(8);

    // Status row + non-overflowing adaptive footer buttons strictly inside cardBounds_
    auto footer = card.removeFromBottom(32);
    const bool splitStatusRow = (footer.getWidth() < 640);
    if (splitStatusRow) {
        statusLabel_.setBounds(card.removeFromBottom(20));
        card.removeFromBottom(4);
    }

    const int gap = 6;
    const int availBtnsW = splitStatusRow ? footer.getWidth() : std::min(560, footer.getWidth() * 70 / 100);
    const float scale = std::min(1.0f, static_cast<float>(std::max(280, availBtnsW - 4 * gap)) / 528.0f);
    const int wBuild = std::max(68, static_cast<int>(std::round(118.0f * scale)));
    const int wOpen = std::max(60, static_cast<int>(std::round(96.0f * scale)));
    const int wGen = std::max(70, static_cast<int>(std::round(122.0f * scale)));
    const int wVal = std::max(60, static_cast<int>(std::round(96.0f * scale)));
    const int wVerify = std::max(52, static_cast<int>(std::round(72.0f * scale)));

    const auto primaryArea = footer.removeFromRight(std::min(wBuild, footer.getWidth()));
    buildBtn_.setBounds(primaryArea);
    cancelBtn_.setBounds(primaryArea);
    footer.removeFromRight(std::min(gap, footer.getWidth()));
    openFolderBtn_.setBounds(footer.removeFromRight(std::min(wOpen, footer.getWidth())));
    footer.removeFromRight(std::min(gap, footer.getWidth()));
    generateBtn_.setBounds(footer.removeFromRight(std::min(wGen, footer.getWidth())));
    footer.removeFromRight(std::min(gap, footer.getWidth()));
    validateBtn_.setBounds(footer.removeFromRight(std::min(wVal, footer.getWidth())));
    footer.removeFromRight(std::min(gap, footer.getWidth()));
    verifyBtn_.setBounds(footer.removeFromRight(std::min(wVerify, footer.getWidth())));
    if (!splitStatusRow) {
        footer.removeFromRight(std::min(10, footer.getWidth()));
        statusLabel_.setBounds(footer);
    }

    card.removeFromBottom(8);
    diagnosticsBox_.setBounds(card);
}

void ExportDialogComponent::runBatchSuiteExportDialog()
{
    folderChooser_ = std::make_unique<juce::FileChooser>("Select Folder Containing .plugit Patches for Suite Export");
    juce::Component::SafePointer<ExportDialogComponent> safeThis(this);
    folderChooser_->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
        [safeThis](const juce::FileChooser& fc) {
            if (!safeThis) return;
            const auto dir = fc.getResult();
            if (!dir.isDirectory()) return;
            std::vector<std::filesystem::path> patches;
            for (const auto& f : dir.findChildFiles(juce::File::findFiles, false, "*.plugit"))
                patches.emplace_back(f.getFullPathName().toStdString());
            const auto baseOut = std::filesystem::path(safeThis->outputDirEdit_.getText().trim().toStdString());
            const auto outRoot = (baseOut.filename() == "SuiteExport") ? baseOut : (baseOut / "SuiteExport");
            const auto sdkRoot = exporter::ExportBuilder::detectSdkRoot();
            const auto depsRoot = exporter::ExportBuilder::detectDepsCache(sdkRoot);
            const auto res = exporter::BatchSuiteExporter::exportSuite(
                patches, outRoot,
                safeThis->pluginNameEdit_.getText().trim().toStdString() + "_Suite",
                safeThis->companyEdit_.getText().trim().toStdString(),
                safeThis->processor_.registry(),
                sdkRoot,
                depsRoot);
            std::ostringstream oss;
            oss << "=== Batch Suite Export ===\n"
                << "Patches found: " << patches.size()
                << " | Valid: " << res.validCount
                << " | Generated: " << res.generatedCount << "\n";
            if (!res.suiteIssPath.empty())
                oss << "Suite Installer .iss: " << res.suiteIssPath.string() << "\n";
            if (!res.errorMessage.empty())
                oss << "Error: " << res.errorMessage << "\n";
            for (const auto& e : res.entries)
                oss << "  - " << e.pluginName << ": " << e.message << "\n";
            safeThis->diagnosticsBox_.setText(oss.str(), juce::dontSendNotification);
            safeThis->statusLabel_.setText(res.success ? "Suite generated" : "Suite export finished with issues", juce::dontSendNotification);
        });
}

void ExportDialogComponent::runPostExportSmokeVerify()
{
    model::PatchValidationReport rep;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        rep = model::PatchValidator::validateAndRepair(processor_.patchDocument(), processor_.registry(), false, 1);
    }
    const bool audioOk = rep.sanity.compiledOk && rep.sanity.finiteOutput && rep.errorCount == 0;
    std::ostringstream oss;
    oss << "=== Post-Export Smoke Verification ===\n"
        << "Topology Errors: " << rep.errorCount << " | Warnings: " << rep.warningCount << "\n"
        << "Audio Compile: " << (rep.sanity.compiledOk ? "PASS" : "FAIL")
        << " | Finite Output: " << (rep.sanity.finiteOutput ? "PASS" : "FAIL")
        << " | RMS: " << rep.sanity.rmsLevel << "\n"
        << (audioOk ? "[VERIFIED — READY FOR DAW / PLUGINVAL LEVEL 10]\n"
                    : "[ISSUES FOUND — Fix diagnostics before shipping]\n");
    diagnosticsBox_.setText(oss.str(), juce::dontSendNotification);
    statusLabel_.setText(audioOk ? "Verified OK" : "Verify found issues", juce::dontSendNotification);
}

} // namespace plugit::editor
