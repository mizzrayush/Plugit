#include "plugit/editor/SettingsVst3Tab.h"
#include "plugit/editor/PlugitLookAndFeel.h"

namespace plugit::editor {

SettingsVst3Tab::SettingsVst3Tab(StudioPreferences& prefs, runtime::PlugitAudioProcessor& processor)
    : prefs_(prefs), processor_(processor)
{
    if (prefs_.vst3SearchFolders.empty()) {
        prefs_.vst3SearchFolders = runtime::Vst3PluginScanner::defaultSystemVst3Folders();
    }

    auto styleHeader = [this](juce::Label& l) {
        l.setFont(juce::FontOptions(12.0f, juce::Font::bold));
        l.setColour(juce::Label::textColourId, theme::live(ThemeToken::MainAccent));
        addAndMakeVisible(l);
    };
    styleHeader(foldersHeader_);
    styleHeader(blacklistHeader_);

    foldersList_.setModel(this);
    foldersList_.setRowHeight(22);
    foldersList_.setColour(juce::ListBox::backgroundColourId, theme::live(ThemeToken::Background));
    addAndMakeVisible(foldersList_);

    addFolderBtn_.onClick = [this]() {
        fileChooser_ = std::make_unique<juce::FileChooser>(
            "Add VST3 Search Folder", juce::File("C:\\Program Files\\Common Files\\VST3"));
        juce::Component::SafePointer<SettingsVst3Tab> safeThis(this);
        fileChooser_->launchAsync(
            juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
            [safeThis](const juce::FileChooser& fc) {
                if (!safeThis) return;
                const auto dir = fc.getResult();
                if (!dir.isDirectory()) return;
                const auto p = dir.getFullPathName().toStdString();
                if (std::find(safeThis->prefs_.vst3SearchFolders.begin(),
                              safeThis->prefs_.vst3SearchFolders.end(), p)
                    == safeThis->prefs_.vst3SearchFolders.end()) {
                    safeThis->prefs_.vst3SearchFolders.push_back(p);
                }
                if (auto* sc = safeThis->processor_.vst3Scanner()) {
                    sc->setSearchFolders(safeThis->prefs_.vst3SearchFolders);
                }
                safeThis->foldersList_.updateContent();
            });
    };
    addAndMakeVisible(addFolderBtn_);

    removeFolderBtn_.onClick = [this]() {
        const int r = foldersList_.getSelectedRow();
        if (r >= 0 && static_cast<size_t>(r) < prefs_.vst3SearchFolders.size()) {
            prefs_.vst3SearchFolders.erase(prefs_.vst3SearchFolders.begin() + r);
            if (auto* sc = processor_.vst3Scanner()) sc->setSearchFolders(prefs_.vst3SearchFolders);
            foldersList_.updateContent();
        }
    };
    addAndMakeVisible(removeFolderBtn_);

    resetFoldersBtn_.onClick = [this]() {
        prefs_.vst3SearchFolders = runtime::Vst3PluginScanner::defaultSystemVst3Folders();
        if (auto* sc = processor_.vst3Scanner()) sc->setSearchFolders(prefs_.vst3SearchFolders);
        foldersList_.updateContent();
    };
    addAndMakeVisible(resetFoldersBtn_);

    scanNewBtn_.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff0e7490u));
    scanNewBtn_.onClick = [this]() {
        if (auto* sc = processor_.vst3Scanner()) {
            sc->setSearchFolders(prefs_.vst3SearchFolders);
            sc->startBackgroundScan(true);
        }
    };
    addAndMakeVisible(scanNewBtn_);

    rescanAllBtn_.onClick = [this]() {
        if (auto* sc = processor_.vst3Scanner()) {
            sc->setSearchFolders(prefs_.vst3SearchFolders);
            sc->startBackgroundScan(false);
        }
    };
    addAndMakeVisible(rescanAllBtn_);

    cancelScanBtn_.onClick = [this]() {
        if (auto* sc = processor_.vst3Scanner()) sc->cancelScan();
    };
    addAndMakeVisible(cancelScanBtn_);

    addAndMakeVisible(progressBar_);
    scanStatusLbl_.setFont(juce::FontOptions(11.0f));
    scanStatusLbl_.setColour(juce::Label::textColourId, theme::live(ThemeToken::SecondaryText));
    addAndMakeVisible(scanStatusLbl_);

    sandboxLbl_.setFont(juce::FontOptions(11.5f));
    sandboxLbl_.setColour(juce::Label::textColourId, theme::live(ThemeToken::InterfaceText));
    addAndMakeVisible(sandboxLbl_);

    isolationCombo_.addItem("Isolated Process Per-Plugin (Maximum Crash Isolation)", 1);
    isolationCombo_.addItem("Shared Worker Pool (Lower Memory Overhead)", 2);
    isolationCombo_.setSelectedId(prefs_.vst3IsolationMode == 1 ? 2 : 1, juce::dontSendNotification);
    addAndMakeVisible(isolationCombo_);

    autoRecoverToggle_.setToggleState(prefs_.vst3AutoRecoverOnCrash, juce::dontSendNotification);
    addAndMakeVisible(autoRecoverToggle_);

    blacklistBox_.setModel(&blacklistModel_);
    blacklistBox_.setRowHeight(32);
    blacklistBox_.setColour(juce::ListBox::backgroundColourId, theme::live(ThemeToken::Background));
    addAndMakeVisible(blacklistBox_);

    retryBlBtn_.onClick = [this]() {
        const int row = blacklistBox_.getSelectedRow();
        if (row >= 0 && static_cast<size_t>(row) < cachedBlacklist_.size()) {
            if (auto* sc = processor_.vst3Scanner()) {
                (void)sc->retryBlacklistedPlugin(cachedBlacklist_[static_cast<size_t>(row)].filePath);
                refreshFromScanner();
            }
        }
    };
    addAndMakeVisible(retryBlBtn_);

    ignoreBlBtn_.onClick = [this]() {
        const int row = blacklistBox_.getSelectedRow();
        if (row >= 0 && static_cast<size_t>(row) < cachedBlacklist_.size()) {
            if (auto* sc = processor_.vst3Scanner()) {
                const auto& e = cachedBlacklist_[static_cast<size_t>(row)];
                sc->setBlacklistedIgnored(e.filePath, !e.ignoredByUser);
                refreshFromScanner();
            }
        }
    };
    addAndMakeVisible(ignoreBlBtn_);

    clearBlBtn_.onClick = [this]() {
        if (auto* sc = processor_.vst3Scanner()) {
            sc->clearBlacklist();
            refreshFromScanner();
        }
    };
    addAndMakeVisible(clearBlBtn_);

    refreshFromScanner();
    startTimerHz(10);
}

SettingsVst3Tab::~SettingsVst3Tab()
{
    stopTimer();
}

void SettingsVst3Tab::applyPreferences()
{
    prefs_.vst3IsolationMode = (isolationCombo_.getSelectedId() == 2) ? 1 : 0;
    prefs_.vst3AutoRecoverOnCrash = autoRecoverToggle_.getToggleState();
    if (auto* sc = processor_.vst3Scanner()) sc->setSearchFolders(prefs_.vst3SearchFolders);
    if (auto* sup = processor_.vst3Supervisor()) {
        sup->setAutoRecoverOnCrash(prefs_.vst3AutoRecoverOnCrash);
        sup->setDefaultIsolationMode(prefs_.vst3IsolationMode == 1
                                         ? core::host::WorkerIsolationMode::SharedWorkerPool
                                         : core::host::WorkerIsolationMode::IsolatedPerPlugin);
    }
}

void SettingsVst3Tab::refreshFromScanner()
{
    auto* sc = processor_.vst3Scanner();
    if (!sc) return;
    const auto prog = sc->progress();
    const auto cat = sc->catalogSnapshot();
    const auto bl = sc->blacklistSnapshot();

    if (prog.scanning) {
        progressValue_ = prog.totalDiscovered > 0
                             ? static_cast<double>(prog.processedCount) / static_cast<double>(prog.totalDiscovered)
                             : -1.0;
        scanStatusLbl_.setText("Scanning (" + juce::String(prog.processedCount) + "/"
                                   + juce::String(prog.totalDiscovered) + "): "
                                   + juce::String(prog.currentPluginName),
                               juce::dontSendNotification);
    } else {
        progressValue_ = 0.0;
        scanStatusLbl_.setText("Indexed: " + juce::String(cat.plugins.size())
                                   + " VST3 plugins | Quarantined: "
                                   + juce::String(bl.entries.size()),
                               juce::dontSendNotification);
    }
    cancelScanBtn_.setEnabled(prog.scanning);

    if (bl.entries.size() != cachedBlacklist_.size()) {
        cachedBlacklist_ = bl.entries;
        blacklistBox_.updateContent();
    } else {
        cachedBlacklist_ = bl.entries;
        blacklistBox_.repaint();
    }
}

void SettingsVst3Tab::timerCallback()
{
    if (isVisible()) refreshFromScanner();
}

int SettingsVst3Tab::getNumRows()
{
    return static_cast<int>(prefs_.vst3SearchFolders.size());
}

void SettingsVst3Tab::paintListBoxItem(int row, juce::Graphics& g, int w, int h, bool selected)
{
    if (row < 0 || static_cast<size_t>(row) >= prefs_.vst3SearchFolders.size()) return;
    if (selected) g.fillAll(theme::live(ThemeToken::Hover));
    g.setColour(theme::live(ThemeToken::InterfaceText));
    g.setFont(11.5f);
    g.drawText(prefs_.vst3SearchFolders[static_cast<size_t>(row)],
               6, 0, w - 12, h, juce::Justification::centredLeft, true);
}

int SettingsVst3Tab::BlacklistModel::getNumRows()
{
    return static_cast<int>(owner_.cachedBlacklist_.size());
}

void SettingsVst3Tab::BlacklistModel::paintListBoxItem(int row, juce::Graphics& g, int w, int h, bool selected)
{
    if (row < 0 || static_cast<size_t>(row) >= owner_.cachedBlacklist_.size()) return;
    const auto& e = owner_.cachedBlacklist_[static_cast<size_t>(row)];
    if (selected) g.fillAll(theme::live(ThemeToken::Hover));
    g.setColour(e.ignoredByUser ? theme::live(ThemeToken::SecondaryText) : juce::Colour(0xfff87171u));
    g.setFont(juce::FontOptions(11.5f, juce::Font::bold));
    g.drawText(e.pluginName + " [" + e.lastErrorCode + (e.ignoredByUser ? " | IGNORED" : "") + "]",
               6, 2, w - 12, 15, juce::Justification::centredLeft, true);
    g.setColour(theme::live(ThemeToken::SecondaryText));
    g.setFont(10.5f);
    g.drawText(e.reason, 6, 16, w - 12, 14, juce::Justification::centredLeft, true);
}

void SettingsVst3Tab::paint(juce::Graphics&)
{
}

void SettingsVst3Tab::resized()
{
    auto b = getLocalBounds();
    foldersHeader_.setBounds(b.removeFromTop(20));
    b.removeFromTop(4);
    foldersList_.setBounds(b.removeFromTop(84));
    b.removeFromTop(4);

    auto fBtns = b.removeFromTop(24);
    addFolderBtn_.setBounds(fBtns.removeFromLeft(110)); fBtns.removeFromLeft(6);
    removeFolderBtn_.setBounds(fBtns.removeFromLeft(84)); fBtns.removeFromLeft(6);
    resetFoldersBtn_.setBounds(fBtns.removeFromLeft(116));
    b.removeFromTop(8);

    auto sRow = b.removeFromTop(26);
    scanNewBtn_.setBounds(sRow.removeFromLeft(96)); sRow.removeFromLeft(6);
    rescanAllBtn_.setBounds(sRow.removeFromLeft(96)); sRow.removeFromLeft(6);
    cancelScanBtn_.setBounds(sRow.removeFromLeft(78)); sRow.removeFromLeft(8);
    progressBar_.setBounds(sRow.reduced(0, 4));
    b.removeFromTop(4);
    scanStatusLbl_.setBounds(b.removeFromTop(18));
    b.removeFromTop(8);

    auto isoRow = b.removeFromTop(24);
    sandboxLbl_.setBounds(isoRow.removeFromLeft(110));
    isolationCombo_.setBounds(isoRow);
    b.removeFromTop(4);
    autoRecoverToggle_.setBounds(b.removeFromTop(24));
    b.removeFromTop(8);

    blacklistHeader_.setBounds(b.removeFromTop(20));
    b.removeFromTop(4);
    auto blFooter = b.removeFromBottom(24);
    b.removeFromBottom(4);
    blacklistBox_.setBounds(b);

    retryBlBtn_.setBounds(blFooter.removeFromLeft(116)); blFooter.removeFromLeft(6);
    ignoreBlBtn_.setBounds(blFooter.removeFromLeft(116)); blFooter.removeFromLeft(6);
    clearBlBtn_.setBounds(blFooter.removeFromLeft(116));
}

} // namespace plugit::editor
