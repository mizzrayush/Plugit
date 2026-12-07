#pragma once
#include "plugit/editor/StudioPreferences.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include "plugit/runtime/Vst3PluginScanner.h"
#include "plugit/runtime/Vst3WorkerSupervisor.h"
#include <juce_gui_basics/juce_gui_basics.h>
#include <memory>
#include <vector>

namespace plugit::editor {

// Settings -> VST3 Plugins tab managing search paths, incremental/full out-of-process scans,
// live progress bar, worker isolation preferences, and quarantine blacklist Retry/Ignore controls.
class SettingsVst3Tab final : public juce::Component,
                              private juce::Timer,
                              private juce::ListBoxModel {
public:
    SettingsVst3Tab(StudioPreferences& prefs, runtime::PlugitAudioProcessor& processor);
    ~SettingsVst3Tab() override;

    void applyPreferences();
    void refreshFromScanner();

    void paint(juce::Graphics& g) override;
    void resized() override;

private:
    void timerCallback() override;
    int getNumRows() override;
    void paintListBoxItem(int row, juce::Graphics& g, int w, int h, bool selected) override;

    class BlacklistModel final : public juce::ListBoxModel {
    public:
        explicit BlacklistModel(SettingsVst3Tab& owner) : owner_(owner) {}
        int getNumRows() override;
        void paintListBoxItem(int row, juce::Graphics& g, int w, int h, bool selected) override;
    private:
        SettingsVst3Tab& owner_;
    };

    StudioPreferences& prefs_;
    runtime::PlugitAudioProcessor& processor_;

    juce::Label foldersHeader_{"", "VST3 Search Folders"};
    juce::ListBox foldersList_;
    juce::TextButton addFolderBtn_{"Add Folder..."};
    juce::TextButton removeFolderBtn_{"Remove"};
    juce::TextButton resetFoldersBtn_{"Reset Defaults"};

    juce::TextButton scanNewBtn_{"Scan New"};
    juce::TextButton rescanAllBtn_{"Rescan All"};
    juce::TextButton cancelScanBtn_{"Cancel"};
    double progressValue_ = 0.0;
    juce::ProgressBar progressBar_{progressValue_};
    juce::Label scanStatusLbl_{"", "Catalog ready."};

    juce::Label sandboxLbl_{"", "Sandbox Mode:"};
    juce::ComboBox isolationCombo_;
    juce::ToggleButton autoRecoverToggle_{"Auto-Recover Crashed VST3 Workers (Restore Last State)"};

    juce::Label blacklistHeader_{"", "Quarantine Blacklist (Crashed or Timed-Out Plugins)"};
    BlacklistModel blacklistModel_{*this};
    juce::ListBox blacklistBox_;
    juce::TextButton retryBlBtn_{"Retry Selected"};
    juce::TextButton ignoreBlBtn_{"Toggle Ignore"};
    juce::TextButton clearBlBtn_{"Clear Blacklist"};

    std::vector<core::host::BlacklistedVst3Entry> cachedBlacklist_;
    std::unique_ptr<juce::FileChooser> fileChooser_;
};

} // namespace plugit::editor
