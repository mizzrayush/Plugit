#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "plugit/export/ExportBuilder.h"
#include "plugit/export/ExportValidator.h"
#include "plugit/export/ManifestCodegen.h"
#include "plugit/editor/StudioPreferences.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include <atomic>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace plugit::editor {

class FactoryPresetBankDialog;

// Modal overlay for configuring, validating, generating, and compiling direct plugin exports.
class ExportDialogComponent final : public juce::Component,
                                    private juce::Timer {
public:
    explicit ExportDialogComponent(runtime::PlugitAudioProcessor& processor,
                                   const StudioPreferences* prefs = nullptr);
    ~ExportDialogComponent() override;

    std::function<void()> onClose;

    [[nodiscard]] exporter::ExportRequest buildRequest() const;
    [[nodiscard]] bool isFactoryPresetRowVisible() const noexcept { return factoryPresetRowVisible_; }

    void paint(juce::Graphics& g) override;
    void resized() override;

private:
    void timerCallback() override;
    void paintProgressBanner(juce::Graphics& g, juce::Rectangle<float> area) const;
    void loadFromDocument();
    void saveConfigToDocument();
    void refreshValidation();
    void runGenerateOnly();
    void runFullBuildAsync();
    void browseOutputDir();
    void openOutputFolder();
    void setControlsEnabled(bool enabled);
    void updatePlatformUiState();
    void refreshFactoryPresetRow();
    void openFactoryPresetDialog();
    void refreshCustomNodesRow();
    void browseAddCustomNodeCpp();
    void scaffoldCustomNodeCpp();
    void placeAttachedCustomNodesOnCanvas();
    void clearCustomNodeCpps();
    void updatePackagingSummaryLabel();

    runtime::PlugitAudioProcessor& processor_;
    const StudioPreferences* prefs_ = nullptr;

    juce::Label headerLabel_;
    juce::Label targetPlatformLbl_{"", "Target"};
    juce::ComboBox targetPlatformBox_;
    juce::TextButton closeBtn_{"X"};

    juce::Label pluginNameLbl_{"", "Plugin Name"};
    juce::Label companyLbl_{"", "Company"};
    juce::Label bundleIdLbl_{"", "Bundle ID"};
    juce::Label manufLbl_{"", "Manuf (4-ch)"};
    juce::Label codeLbl_{"", "Code (4-ch)"};
    juce::Label versionLbl_{"", "Version"};
    juce::Label outputDirLbl_{"", "Export Folder"};

    juce::TextEditor pluginNameEdit_;
    juce::TextEditor companyEdit_;
    juce::TextEditor bundleIdEdit_;
    juce::TextEditor manufCodeEdit_;
    juce::TextEditor pluginCodeEdit_;
    juce::TextEditor versionEdit_;
    juce::TextEditor outputDirEdit_;
    juce::TextButton browseBtn_{"Browse..."};

    juce::ToggleButton synthToggle_{"Is Synth"};
    juce::ToggleButton midiInToggle_{"MIDI Input"};
    juce::ToggleButton midiOutToggle_{"MIDI Output"};
    juce::ToggleButton supportsMidi2Toggle_{"MIDI 2.0 / UMP"};
    juce::ToggleButton enableAra2Toggle_{"ARA2 VST3"};
    juce::Label auxBusesLbl_{"", "Stereo Buses"};
    juce::ComboBox auxBusesBox_;

    juce::ToggleButton fmtStandalone_{"Standalone"};
    juce::ToggleButton fmtVst3_{"VST3"};
    juce::ToggleButton fmtClap_{"CLAP"};
    juce::ToggleButton fmtLv2_{"LV2"};
    juce::ToggleButton fmtAu_{"AU"};
    juce::ToggleButton fmtAuv3_{"AUv3"};
    juce::Label runtimeAssetPolicyLbl_{"", "Runtime Assets"};
    juce::ComboBox runtimeAssetPolicyBox_;
    juce::Label hqOversampleLbl_{"", "RT OS"};
    juce::ComboBox hqOversampleBox_;
    juce::Label offlineOversampleLbl_{"", "Offline OS"};
    juce::ComboBox offlineOversampleBox_;
    juce::ToggleButton exposeHqHeaderToggle_{"HQ Header"};
    juce::ToggleButton enableNetworkingToggle_{"HTTPS (CURL)"};
    juce::ToggleButton licensingUiToggle_{"License UI"};

    // Phase 7 (7.30): factory preset bank row.
    juce::Label factoryPresetsLbl_{"", "Factory Presets"};
    juce::TextButton factoryPresetsEditBtn_{"Edit..."};
    juce::ToggleButton factoryPresetsIncludeToggle_{"Include in Export"};
    std::unique_ptr<FactoryPresetBankDialog> factoryPresetsDialog_;
    juce::Rectangle<int> factoryPresetsRowBounds_;
    bool factoryPresetRowVisible_ = true;

    // Phase 7 Section P (7.214): custom native C++ SDK node row.
    juce::Label customNodesLbl_{"", "Custom C++ Nodes: 0"};
    juce::TextButton addCustomNodeBtn_{"Add .cpp..."};
    juce::TextButton scaffoldCustomNodeBtn_{"Scaffold..."};
    juce::TextButton placeCustomNodeBtn_{"+ Place on Canvas"};
    juce::TextButton clearCustomNodesBtn_{"Clear"};
    std::unique_ptr<juce::FileChooser> customNodeChooser_;

    // Phase 7 Section Q (7.219): collapsible Windows Installer & Signing controls.
    juce::TextButton packagingExpandBtn_{"> Windows Installer & Signing (OFF)"};
    juce::ToggleButton generateIssToggle_{"Generate .iss"};
    juce::ToggleButton buildSetupExeToggle_{"Build Setup.exe"};
    juce::ToggleButton signBinariesToggle_{"Sign Binaries"};
    juce::TextButton batchSuiteBtn_{"Batch Suite..."};
    juce::Label signCertLbl_{"", "Thumb/.pfx"};
    juce::TextEditor signCertEdit_;
    juce::Label signTimestampLbl_{"", "Timestamp"};
    juce::TextEditor signTimestampEdit_;
    juce::Label pkgEulaLbl_{"", "EULA File"};
    juce::TextEditor pkgEulaEdit_;
    juce::Label pkgIconLbl_{"", "Icon (.ico)"};
    juce::TextEditor pkgIconEdit_;
    juce::Label pkgPubUrlLbl_{"", "Publisher URL"};
    juce::TextEditor pkgPubUrlEdit_;
    juce::Label pkgSamplePackLbl_{"", "SamplePack"};
    juce::TextEditor pkgSamplePackEdit_;
    juce::Label licVendorLbl_{"", "Lic Vendor"};
    juce::TextEditor licVendorEdit_;
    juce::Label licTrialDaysLbl_{"", "Trial Days"};
    juce::TextEditor licTrialDaysEdit_;
    juce::Label licPurchaseUrlLbl_{"", "Buy HTTPS"};
    juce::TextEditor licPurchaseUrlEdit_;
    juce::Label licActivateUrlLbl_{"", "API HTTPS"};
    juce::TextEditor licActivateUrlEdit_;
    bool packagingPanelExpanded_ = false;

    juce::TextEditor diagnosticsBox_;
    juce::Label statusLabel_;

    juce::TextButton validateBtn_{"Re-Validate"};
    juce::TextButton verifyBtn_{"Verify"};
    juce::TextButton generateBtn_{"Generate Project"};
    juce::TextButton buildBtn_{"Build Binaries"};
    juce::TextButton cancelBtn_{"Cancel Build"};
    juce::TextButton openFolderBtn_{"Open Folder"};
    void runBatchSuiteExportDialog();
    void runPostExportSmokeVerify();

    std::unique_ptr<juce::FileChooser> folderChooser_;
public:
    void setSelectedTargetPlatform(exporter::ExportTargetPlatform platform);
    [[nodiscard]] exporter::ExportTargetPlatform selectedTargetPlatform() const noexcept;
    [[nodiscard]] bool isBuildButtonEnabled() const noexcept { return buildBtn_.isEnabled(); }
    [[nodiscard]] juce::String buildButtonText() const { return buildBtn_.getButtonText(); }
    [[nodiscard]] juce::String diagnosticsText() const { return diagnosticsBox_.getText(); }
    [[nodiscard]] juce::String customNodesSummaryText() const { return customNodesLbl_.getText(); }
    void setPackagingPanelExpanded(bool expanded);
    [[nodiscard]] bool isPackagingPanelExpanded() const noexcept { return packagingPanelExpanded_; }
    [[nodiscard]] bool hasVisibleChildOverlap() const noexcept;
private:
    std::atomic<bool> building_{false};
    std::atomic<bool> cancelRequested_{false};
    std::thread buildThread_;

    std::mutex progressMutex_;
    exporter::ExportProgressInfo latestProgress_{};
    std::vector<std::string> pendingLogLines_;
    std::vector<std::string> rollingLogLines_;
    float displayedProgress_ = 0.0f;
    float shimmerPhase_ = 0.0f;
    double buildStartTimeSec_ = 0.0;
    double buildElapsedSec_ = 0.0;
    bool buildFinishedOk_ = false;
    bool buildFinishedCancelled_ = false;
    bool buildFinishedFailed_ = false;
    std::filesystem::path lastArtifactDir_;
    std::string legacyFormatNotice_; // One line when an old config carried AU/macOS formats
    juce::Rectangle<float> progressBannerBounds_;
    juce::Rectangle<int> cardBounds_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(ExportDialogComponent)
};

} // namespace plugit::editor
