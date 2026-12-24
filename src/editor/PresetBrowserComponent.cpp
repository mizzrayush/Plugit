#include "plugit/editor/PresetBrowserComponent.h"
#include "plugit/editor/PlugitLookAndFeel.h"
#include "plugit/editor/StudioAccessibility.h"
#include "plugit/model/PatchBundle.h"
#include <algorithm>
#include <cmath>

namespace plugit::editor {

PresetBrowserComponent::PresetBrowserComponent(runtime::PlugitAudioProcessor& processor, StudioPreferences* prefs)
    : processor_(processor)
    , prefs_(prefs)
{
    formatManager_.registerBasicFormats();

    headerLabel_.setText("FILES & LIBRARY", juce::dontSendNotification);
    headerLabel_.setFont(juce::FontOptions(12.0f, juce::Font::bold));
    headerLabel_.setColour(juce::Label::textColourId, theme::live(ThemeToken::MainAccent));
    addAndMakeVisible(headerLabel_);

    searchBox_.setTextToShowWhenEmpty("Search patches, tags, samples...", theme::live(ThemeToken::SecondaryText).withAlpha(0.7f));
    searchBox_.onTextChange = [this]() { refilter(); };
    addAndMakeVisible(searchBox_);

    auto setupTab = [this](juce::TextButton& b, ScopeFilter f) {
        b.onClick = [this, f]() { scope_ = f; refilter(); };
        addAndMakeVisible(b);
    };
    setupTab(tabAllBtn_, ScopeFilter::All);
    setupTab(tabFactoryBtn_, ScopeFilter::Factory);
    setupTab(tabUserBtn_, ScopeFilter::User);
    setupTab(tabFavBtn_, ScopeFilter::Favorites);
    setupTab(tabRecentBtn_, ScopeFilter::Recent);
    setupTab(tabSamplesBtn_, ScopeFilter::Samples);

    viewModeBtn_.setTooltip("Switch List / Cards View");
    viewModeBtn_.onClick = [this]() {
        cardsView_ = !cardsView_;
        viewModeBtn_.setButtonText(cardsView_ ? "List" : "Cards");
        listBox_.setRowHeight(cardsView_ ? std::max(58, itemSize_ + 24) : std::max(28, itemSize_));
        listBox_.updateContent();
        repaint();
    };
    addAndMakeVisible(viewModeBtn_);

    sizeSlider_.setRange(28.0, 84.0, 2.0);
    sizeSlider_.setValue(36.0, juce::dontSendNotification);
    sizeSlider_.setSliderStyle(juce::Slider::LinearHorizontal);
    sizeSlider_.setTextBoxStyle(juce::Slider::NoTextBox, true, 0, 0);
    sizeSlider_.setTooltip("Item Size");
    sizeSlider_.onValueChange = [this]() {
        itemSize_ = static_cast<int>(sizeSlider_.getValue());
        listBox_.setRowHeight(cardsView_ ? std::max(58, itemSize_ + 20) : itemSize_);
        listBox_.updateContent();
    };
    addAndMakeVisible(sizeSlider_);

    savePresetBtn_.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff0e7490));
    savePresetBtn_.setColour(juce::TextButton::textColourOffId, juce::Colours::white);
    savePresetBtn_.onClick = [this]() { saveToUserBank(); };
    addAndMakeVisible(savePresetBtn_);

    bundleBtn_.setTooltip("Collect All & Export (.plugitbundle)");
    bundleBtn_.onClick = [this]() { exportPlugitBundle(); };
    addAndMakeVisible(bundleBtn_);

    refreshBtn_.onClick = [this]() { refreshUserPresets(); };
    addAndMakeVisible(refreshBtn_);

    tagsBtn_.setTooltip("Filter presets by multiple tags");
    tagsBtn_.onClick = [this]() { showTagsFilterMenu(); };
    addAndMakeVisible(tagsBtn_);

    versionsBtn_.setTooltip("Save or restore named patch version snapshots");
    versionsBtn_.onClick = [this]() { showVersionsMenu(); };
    addAndMakeVisible(versionsBtn_);

    sortCombo_.addItemList({"Sort: A-Z", "Sort: Z-A", "Sort: Category", "Sort: Recent"}, 1);
    sortCombo_.setSelectedId(1, juce::dontSendNotification);
    sortCombo_.onChange = [this]() {
        setSortMode(static_cast<SortMode>(std::max(0, sortCombo_.getSelectedId() - 1)));
    };
    addAndMakeVisible(sortCombo_);

    purposeCombo_.addItemList({"Purpose: All", "Instrument", "Effect", "MIDI / Seq"}, 1);
    purposeCombo_.setSelectedId(1, juce::dontSendNotification);
    purposeCombo_.onChange = [this]() {
        setPurposeFilter(static_cast<PurposeFilter>(std::max(0, purposeCombo_.getSelectedId() - 1)));
    };
    addAndMakeVisible(purposeCombo_);

    listBox_.setModel(this);
    listBox_.setRowHeight(itemSize_);
    listBox_.setColour(juce::ListBox::backgroundColourId, theme::live(ThemeToken::Surfaces));
    addAndMakeVisible(listBox_);

    StudioAccessibility::configureControlMetadata(searchBox_, "Search Presets & Samples", "Filter factory, user, favorite, recent patches and samples", true);
    StudioAccessibility::configureSlider(sizeSlider_, "Preset Row Size", "px");
    StudioAccessibility::configureCombo(sortCombo_, "Sort Order");
    StudioAccessibility::configureCombo(purposeCombo_, "Purpose Filter");
    StudioAccessibility::configureControlMetadata(listBox_, "Library Presets List", "Double-click to load patch or click sample to audition", true);
    StudioAccessibility::configureButton(savePresetBtn_, "Save User Preset", "Save current patch to User bank");
    StudioAccessibility::configureButton(bundleBtn_, "Export .plugitbundle", "Collect samples and export self-contained bundle");
    StudioAccessibility::configureButton(refreshBtn_, "Refresh Library", "Rescan local patch and sample folders");
    StudioAccessibility::configureButton(viewModeBtn_, "Toggle List or Cards View", "Switch row presentation density");

    playPreviewBtn_.setTooltip("Play / Stop Sample Preview (Non-blocking)");
    playPreviewBtn_.onClick = [this]() {
        if (previewPlaying_) {
            stopSamplePreview();
        } else if (previewAudioBuf_.getNumSamples() > 0) {
            if (previewReadPos_ >= previewAudioBuf_.getNumSamples())
                previewReadPos_ = 0;
            processor_.clearPreviewAudio();
            processor_.setPreviewGain(static_cast<float>(previewVolSlider_.getValue()));
            previewPlaying_ = true;
            playPreviewBtn_.setButtonText("Stop");
            startTimerHz(40);
            repaint();
        }
    };
    addAndMakeVisible(playPreviewBtn_);

    autoPreviewToggle_.setToggleState(true, juce::dontSendNotification);
    autoPreviewToggle_.setTooltip("Auto-Preview Samples on Click");
    addAndMakeVisible(autoPreviewToggle_);

    previewVolSlider_.setRange(0.0, 1.0, 0.02);
    previewVolSlider_.setValue(0.8, juce::dontSendNotification);
    previewVolSlider_.setSliderStyle(juce::Slider::LinearHorizontal);
    previewVolSlider_.setTextBoxStyle(juce::Slider::NoTextBox, true, 0, 0);
    previewVolSlider_.setTooltip("Preview Volume");
    previewVolSlider_.onValueChange = [this]() {
        processor_.setPreviewGain(static_cast<float>(previewVolSlider_.getValue()));
    };
    addAndMakeVisible(previewVolSlider_);

    refreshUserPresets();
}

PresetBrowserComponent::~PresetBrowserComponent()
{
    stopTimer();
    processor_.clearPreviewAudio();
}

void PresetBrowserComponent::lookAndFeelChanged()
{
    headerLabel_.setColour(juce::Label::textColourId, theme::live(ThemeToken::MainAccent));
    searchBox_.setTextToShowWhenEmpty("Search patches, tags, samples...", theme::live(ThemeToken::SecondaryText).withAlpha(0.7f));
    listBox_.setColour(juce::ListBox::backgroundColourId, theme::live(ThemeToken::Surfaces));
    refilter();
}

namespace {
std::string inferPresetPurpose(const std::string& category, const std::string& name)
{
    const auto hay = juce::String(category + " " + name).toLowerCase();
    if (hay.contains("midi") || hay.contains("arp") || hay.contains("seq")
        || hay.contains("euclidean") || hay.contains("groove") || hay.contains("turing")
        || hay.contains("markov") || hay.contains("lattice"))
        return "Midi";
    if (hay.contains("fx") || hay.contains("reverb") || hay.contains("delay") || hay.contains("chorus")
        || hay.contains("dist") || hay.contains("eq") || hay.contains("comp") || hay.contains("filter")
        || hay.contains("spectral") || hay.contains("mastering") || hay.contains("tube")
        || hay.contains("tape lab") || hay.contains("transient") || hay.contains("lo-fi")
        || hay.contains("vocoder") || hay.contains("limiter") || hay.contains("lufs")
        || hay.contains("nacre") || hay.contains("pluja") || hay.contains("space")
        || hay.contains("blur"))
        return "Effect";
    return "Instrument";
}
} // namespace

void PresetBrowserComponent::setSortMode(SortMode mode)
{
    sortMode_ = mode;
    if (sortCombo_.getSelectedId() != static_cast<int>(mode) + 1)
        sortCombo_.setSelectedId(static_cast<int>(mode) + 1, juce::dontSendNotification);
    refilter();
}

void PresetBrowserComponent::setPurposeFilter(PurposeFilter purpose)
{
    purposeFilter_ = purpose;
    if (purposeCombo_.getSelectedId() != static_cast<int>(purpose) + 1)
        purposeCombo_.setSelectedId(static_cast<int>(purpose) + 1, juce::dontSendNotification);
    refilter();
}

void PresetBrowserComponent::refreshUserPresets()
{
    allRows_.clear();
    for (const auto& fp : model::PatchDocument::factoryPresets())
        allRows_.push_back(PresetRow{true, false, false, fp.id, fp.name, fp.category,
                                     inferPresetPurpose(fp.category, fp.name)});

    const auto projDir = prefs_ ? prefs_->resolvedProjectsDir() : StudioPreferences::userPresetsDir();
    const auto userDir = StudioPreferences::userPresetsDir();
    auto scanPlugits = [&](const juce::File& dir) {
        if (!dir.isDirectory()) return;
        for (const auto& f : dir.findChildFiles(juce::File::findFiles, true, "*.plugit")) {
            const auto full = f.getFullPathName().toStdString();
            bool dup = false;
            for (const auto& r : allRows_) if (r.idOrPath == full) { dup = true; break; }
            if (!dup) {
                const auto nm = f.getFileNameWithoutExtension().toStdString();
                allRows_.push_back(PresetRow{false, false, false, full, nm, "User",
                                             inferPresetPurpose("User", nm)});
            }
        }
    };
    scanPlugits(userDir);
    scanPlugits(projDir);
    const auto showcaseDir = juce::File::getCurrentWorkingDirectory().getChildFile("assets").getChildFile("showcase");
    if (showcaseDir.isDirectory()) {
        for (const auto& f : showcaseDir.findChildFiles(juce::File::findFiles, false, "*.plugit")) {
            const auto stem = f.getFileNameWithoutExtension().toStdString();
            const auto full = f.getFullPathName().toStdString();
            bool dup = false;
            for (const auto& r : allRows_) {
                if (r.idOrPath == full || (r.isFactory && r.idOrPath == stem)) {
                    dup = true;
                    break;
                }
            }
            if (!dup)
                allRows_.push_back(PresetRow{true, false, false, full, stem, "Flagship Showcases",
                                             inferPresetPurpose("Flagship Showcases", stem)});
        }
    }

    // Scan local audio samples (.wav, .aiff, .flac) from user library & assets/
    auto scanSamples = [&](const juce::File& dir) {
        if (!dir.isDirectory()) return;
        for (const auto& f : dir.findChildFiles(juce::File::findFiles, true, "*.wav;*.aiff;*.aif;*.flac")) {
            const auto full = f.getFullPathName().toStdString();
            allRows_.push_back(PresetRow{false, true, false, full, f.getFileName().toStdString(), "Sample", "All"});
        }
    };
    scanSamples(StudioPreferences::libraryRootDir());
    scanSamples(juce::File::getCurrentWorkingDirectory().getChildFile("assets"));

    refilter();
}

void PresetBrowserComponent::refilter()
{
    filteredRows_.clear();
    const auto q = searchBox_.getText().trim().toLowerCase();

    auto styleTab = [this](juce::TextButton& b, ScopeFilter f) {
        const bool on = (scope_ == f);
        b.setColour(juce::TextButton::buttonColourId,
                    on ? theme::live(ThemeToken::MainAccent).withAlpha(0.22f).overlaidWith(theme::live(ThemeToken::NodeBody))
                       : theme::live(ThemeToken::NodeBody));
        b.setColour(juce::TextButton::textColourOffId,
                    on ? theme::live(ThemeToken::MainAccent) : theme::live(ThemeToken::SecondaryText));
    };
    styleTab(tabAllBtn_, ScopeFilter::All);
    styleTab(tabFactoryBtn_, ScopeFilter::Factory);
    styleTab(tabUserBtn_, ScopeFilter::User);
    styleTab(tabFavBtn_, ScopeFilter::Favorites);
    styleTab(tabRecentBtn_, ScopeFilter::Recent);
    styleTab(tabSamplesBtn_, ScopeFilter::Samples);

    auto matchesPurpose = [this](const PresetRow& r) {
        if (purposeFilter_ == PurposeFilter::All || r.isSample) return true;
        if (purposeFilter_ == PurposeFilter::Instrument) return r.purpose == "Instrument";
        if (purposeFilter_ == PurposeFilter::Effect) return r.purpose == "Effect";
        if (purposeFilter_ == PurposeFilter::Midi) return r.purpose == "Midi";
        return true;
    };

    auto matchesTags = [this](const PresetRow& r) {
        if (activeTags_.empty()) return true;
        std::vector<std::string> rowTags = {r.category, r.purpose};
        if (prefs_) {
            if (const auto it = prefs_->presetCustomTags.find(r.idOrPath); it != prefs_->presetCustomTags.end())
                rowTags.insert(rowTags.end(), it->second.begin(), it->second.end());
        }
        for (const auto& need : activeTags_) {
            const auto needLow = juce::String(need).toLowerCase();
            bool found = false;
            for (const auto& rt : rowTags) {
                if (juce::String(rt).toLowerCase() == needLow) { found = true; break; }
            }
            if (!found) return false;
        }
        return true;
    };

    if (scope_ == ScopeFilter::Recent && prefs_) {
        for (const auto& rec : prefs_->recentPatches) {
            const bool missing = (!rec.isFactory && !juce::File(rec.idOrPath).existsAsFile());
            if (q.isNotEmpty()
                && !juce::String(rec.name).toLowerCase().contains(q)
                && !juce::String(rec.category).toLowerCase().contains(q))
                continue;
            PresetRow row{rec.isFactory, false, missing, rec.idOrPath, rec.name,
                          missing ? "MISSING" : rec.category,
                          inferPresetPurpose(rec.category, rec.name)};
            if (matchesPurpose(row))
                filteredRows_.push_back(std::move(row));
        }
    } else {
        for (const auto& r : allRows_) {
            if (scope_ == ScopeFilter::Factory && (!r.isFactory || r.isSample)) continue;
            if (scope_ == ScopeFilter::User && (r.isFactory || r.isSample)) continue;
            if (scope_ == ScopeFilter::Samples && !r.isSample) continue;
            if (scope_ == ScopeFilter::All && r.isSample) continue;
            if (scope_ == ScopeFilter::Favorites && (!prefs_ || !prefs_->isFavorite(r.idOrPath))) continue;
            if (!matchesPurpose(r)) continue;
            if (!matchesTags(r)) continue;
            if (q.isNotEmpty()
                && !juce::String(r.name).toLowerCase().contains(q)
                && !juce::String(r.category).toLowerCase().contains(q))
                continue;
            filteredRows_.push_back(r);
        }
    }

    auto lowStr = [](const std::string& s) { return juce::String(s).toLowerCase(); };
    if (sortMode_ == SortMode::AToZ) {
        std::stable_sort(filteredRows_.begin(), filteredRows_.end(),
                         [&](const PresetRow& a, const PresetRow& b) { return lowStr(a.name) < lowStr(b.name); });
    } else if (sortMode_ == SortMode::ZToA) {
        std::stable_sort(filteredRows_.begin(), filteredRows_.end(),
                         [&](const PresetRow& a, const PresetRow& b) { return lowStr(a.name) > lowStr(b.name); });
    } else if (sortMode_ == SortMode::Category) {
        std::stable_sort(filteredRows_.begin(), filteredRows_.end(), [&](const PresetRow& a, const PresetRow& b) {
            if (a.category != b.category) return lowStr(a.category) < lowStr(b.category);
            return lowStr(a.name) < lowStr(b.name);
        });
    } else if (sortMode_ == SortMode::Recent && prefs_) {
        auto recTimestamp = [&](const std::string& key) -> int64_t {
            for (const auto& rec : prefs_->recentPatches) {
                if (rec.idOrPath == key) return rec.timestampSec;
            }
            return 0;
        };
        std::stable_sort(filteredRows_.begin(), filteredRows_.end(), [&](const PresetRow& a, const PresetRow& b) {
            return recTimestamp(a.idOrPath) > recTimestamp(b.idOrPath);
        });
    }

    listBox_.updateContent();
    repaint();
    if (auto* handler = getAccessibilityHandler())
        handler->notifyAccessibilityEvent(juce::AccessibilityEvent::structureChanged);
}

void PresetBrowserComponent::previewSampleFile(const juce::File& f)
{
    stopSamplePreview();
    sampleWaveform_.fill(0.0f);
    previewAudioBuf_.setSize(0, 0);
    previewSampleName_ = f.getFileName();
    if (std::unique_ptr<juce::AudioFormatReader> reader(formatManager_.createReaderFor(f)); reader != nullptr) {
        const double srcRate = std::max(8000.0, reader->sampleRate);
        const double dstRate = std::max(8000.0, processor_.currentSampleRateHz());
        const int64_t maxSrc = static_cast<int64_t>(srcRate * 60.0);
        const int srcFrames = static_cast<int>(std::min<int64_t>(reader->lengthInSamples, maxSrc));
        if (srcFrames > 0) {
            const int srcCh = std::max<int>(1, std::min<int>(2, static_cast<int>(reader->numChannels)));
            juce::AudioBuffer<float> raw(srcCh, srcFrames);
            reader->read(&raw, 0, srcFrames, 0, true, srcCh > 1);

            const int dstFrames = std::max(1, static_cast<int>(std::llround(static_cast<double>(srcFrames) * (dstRate / srcRate))));
            previewAudioBuf_.setSize(2, dstFrames);
            const double ratio = static_cast<double>(srcFrames - 1) / static_cast<double>(std::max(1, dstFrames - 1));
            const float* inL = raw.getReadPointer(0);
            const float* inR = (srcCh > 1) ? raw.getReadPointer(1) : inL;
            float* outL = previewAudioBuf_.getWritePointer(0);
            float* outR = previewAudioBuf_.getWritePointer(1);
            for (int i = 0; i < dstFrames; ++i) {
                const double pos = static_cast<double>(i) * ratio;
                const int idx0 = std::clamp(static_cast<int>(pos), 0, srcFrames - 1);
                const int idx1 = std::min(idx0 + 1, srcFrames - 1);
                const float frac = static_cast<float>(pos - static_cast<double>(idx0));
                outL[i] = inL[idx0] + (inL[idx1] - inL[idx0]) * frac;
                outR[i] = inR[idx0] + (inR[idx1] - inR[idx0]) * frac;
            }

            const int wfStep = std::max(1, dstFrames / static_cast<int>(sampleWaveform_.size()));
            for (size_t i = 0; i < sampleWaveform_.size(); ++i) {
                const int s0 = static_cast<int>(i) * wfStep;
                if (s0 >= dstFrames) break;
                const int count = std::min(wfStep, dstFrames - s0);
                sampleWaveform_[i] = std::max(previewAudioBuf_.getMagnitude(0, s0, count),
                                              previewAudioBuf_.getMagnitude(1, s0, count));
            }
        }
        if (autoPreviewToggle_.getToggleState() && previewAudioBuf_.getNumSamples() > 0) {
            processor_.setPreviewGain(static_cast<float>(previewVolSlider_.getValue()));
            previewPlaying_ = true;
            previewPhase_ = 0.0f;
            previewReadPos_ = 0;
            playPreviewBtn_.setButtonText("Stop");
            startTimerHz(40);
        }
    }
    repaint();
}

void PresetBrowserComponent::stopSamplePreview()
{
    previewPlaying_ = false;
    previewPhase_ = 0.0f;
    previewReadPos_ = 0;
    processor_.clearPreviewAudio();
    playPreviewBtn_.setButtonText("Play");
    stopTimer();
    repaint();
}

void PresetBrowserComponent::timerCallback()
{
    if (!previewPlaying_ || previewAudioBuf_.getNumSamples() <= 0) {
        stopSamplePreview();
        return;
    }
    const int total = previewAudioBuf_.getNumSamples();
    const int freeSpace = processor_.previewAudioFreeSpace();
    const int want = std::min({4096, freeSpace, total - previewReadPos_});
    if (want > 0) {
        const int pushed = processor_.pushPreviewAudio(
            previewAudioBuf_.getReadPointer(0) + previewReadPos_,
            previewAudioBuf_.getReadPointer(1) + previewReadPos_,
            want);
        previewReadPos_ += pushed;
    }
    previewPhase_ = static_cast<float>(previewReadPos_) / static_cast<float>(std::max(1, total));
    if (previewReadPos_ >= total && freeSpace >= runtime::PreviewAudioFifo::kCapacity - 256)
        stopSamplePreview();
    else
        repaint();
}

void PresetBrowserComponent::mouseDown(const juce::MouseEvent& e)
{
    if (previewWaveBounds_.contains(e.getPosition()) && previewAudioBuf_.getNumSamples() > 0) {
        const float rel = std::clamp(
            (e.position.x - static_cast<float>(previewWaveBounds_.getX()))
                / std::max(1.0f, static_cast<float>(previewWaveBounds_.getWidth())),
            0.0f, 0.999f);
        previewReadPos_ = static_cast<int>(rel * static_cast<float>(previewAudioBuf_.getNumSamples()));
        previewPhase_ = rel;
        processor_.clearPreviewAudio();
        if (!previewPlaying_) {
            processor_.setPreviewGain(static_cast<float>(previewVolSlider_.getValue()));
            previewPlaying_ = true;
            playPreviewBtn_.setButtonText("Stop");
            startTimerHz(40);
        }
        repaint();
    }
}

void PresetBrowserComponent::saveToUserBank()
{
    const auto dir = StudioPreferences::userPresetsDir();
    dir.createDirectory();

    std::string patchName;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        patchName = processor_.patchDocument().name();
    }
    const auto safeName = juce::File::createLegalFileName(juce::String(patchName).isEmpty() ? "UserPatch" : juce::String(patchName));
    const auto target = dir.getNonexistentChildFile(safeName, ".plugit");
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        processor_.patchDocument().saveToFile(target.getFullPathName().toStdString());
    }
    if (prefs_)
        prefs_->recordRecentPatch(false, target.getFullPathName().toStdString(), target.getFileNameWithoutExtension().toStdString(), "User");
    refreshUserPresets();
}

void PresetBrowserComponent::exportPlugitBundle()
{
    fileChooser_ = std::make_unique<juce::FileChooser>(
        "Collect All & Export (.plugitbundle)", StudioPreferences::userPresetsDir(), "*.plugitbundle");
    juce::Component::SafePointer<PresetBrowserComponent> safeThis(this);
    fileChooser_->launchAsync(juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles,
        [safeThis](const juce::FileChooser& fc) {
            if (!safeThis) return;
            auto dest = fc.getResult();
            if (dest == juce::File{}) return;
            if (!dest.hasFileExtension(".plugitbundle"))
                dest = dest.withFileExtension(".plugitbundle");
            model::BundleExportResult res;
            {
                std::lock_guard<std::mutex> lock(safeThis->processor_.modelMutex());
                res = model::PatchBundle::exportBundle(
                    safeThis->processor_.patchDocument(),
                    std::filesystem::path(dest.getFullPathName().toStdString()));
            }
            if (res.ok) {
                juce::AlertWindow::showMessageBoxAsync(
                    juce::AlertWindow::InfoIcon,
                    "Bundle Export Complete",
                    "Exported portable bundle to:\n" + dest.getFullPathName()
                        + "\n\nEmbedded Assets: " + juce::String(res.assetsBundled)
                        + " (" + juce::String(static_cast<double>(res.totalAssetBytes) / 1024.0, 1) + " KB)"
                        + (res.missingAssets > 0 ? ("\nMissing asset files skipped: " + juce::String(res.missingAssets)) : ""));
            } else {
                juce::AlertWindow::showMessageBoxAsync(
                    juce::AlertWindow::WarningIcon, "Bundle Export Failed", juce::String(res.error));
            }
        });
}

void PresetBrowserComponent::editPatchInfoDialog(const PresetRow& r)
{
    if (r.isFactory || r.isSample) return;
    const juce::File f(r.idOrPath);
    if (!f.existsAsFile()) return;
    auto j = nlohmann::json::parse(f.loadFileAsString().toStdString(), nullptr, false);
    if (!j.is_object()) return;

    auto* aw = new juce::AlertWindow("Edit Patch Info", "Update patch metadata:", juce::AlertWindow::NoIcon);
    aw->addTextEditor("name", j.value("meta", nlohmann::json::object()).value("name", r.name), "Name:");
    aw->addTextEditor("author", j.value("meta", nlohmann::json::object()).value("author", "User"), "Author:");
    aw->addTextEditor("cat", j.value("meta", nlohmann::json::object()).value("category", r.category), "Category:");
    aw->addButton("Save", 1, juce::KeyPress(juce::KeyPress::returnKey));
    aw->addButton("Cancel", 0, juce::KeyPress(juce::KeyPress::escapeKey));
    juce::Component::SafePointer<PresetBrowserComponent> safeThis(this);
    aw->enterModalState(true, juce::ModalCallbackFunction::create([safeThis, aw, f, j](int res) mutable {
        std::unique_ptr<juce::AlertWindow> cleanup(aw);
        if (res != 1 || !safeThis) return;
        j["meta"]["name"] = aw->getTextEditorContents("name").trim().toStdString();
        j["meta"]["author"] = aw->getTextEditorContents("author").trim().toStdString();
        j["meta"]["category"] = aw->getTextEditorContents("cat").trim().toStdString();
        f.replaceWithText(j.dump(2));
        safeThis->refreshUserPresets();
    }));
}

void PresetBrowserComponent::locateMissingPatch(const PresetRow& r)
{
    fileChooser_ = std::make_unique<juce::FileChooser>("Locate Missing .plugit Patch", StudioPreferences::userPresetsDir(), "*.plugit");
    juce::Component::SafePointer<PresetBrowserComponent> safeThis(this);
    fileChooser_->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
        [safeThis, oldPath = r.idOrPath](const juce::FileChooser& fc) {
            if (!safeThis || !safeThis->prefs_) return;
            const auto f = fc.getResult();
            if (!f.existsAsFile()) return;
            for (auto& rec : safeThis->prefs_->recentPatches) {
                if (rec.idOrPath == oldPath) {
                    rec.idOrPath = f.getFullPathName().toStdString();
                    rec.name = f.getFileNameWithoutExtension().toStdString();
                    break;
                }
            }
            safeThis->prefs_->save();
            safeThis->refreshUserPresets();
        });
}

void PresetBrowserComponent::selectRowForInspection(int row)
{
    if (row < 0 || row >= static_cast<int>(filteredRows_.size()))
        return;
    listBox_.selectRow(row);
    const auto rowCopy = filteredRows_[static_cast<size_t>(row)];
    if (rowCopy.isSample)
        previewSampleFile(juce::File(rowCopy.idOrPath));
}

void PresetBrowserComponent::confirmAndLoadRow(const PresetRow& r)
{
    if (r.isSample || r.isMissing) {
        loadRow(r);
        return;
    }
    bool dirty = false;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        dirty = processor_.patchDocument().isDirty();
    }
    if (!dirty) {
        loadRow(r);
        return;
    }
    auto* aw = new juce::AlertWindow(
        "Unsaved Patch Changes",
        "Discard unsaved edits in the current patch and load \"" + juce::String(r.name) + "\"?",
        juce::MessageBoxIconType::QuestionIcon);
    aw->addButton("Discard & Load", 1, juce::KeyPress(juce::KeyPress::returnKey));
    aw->addButton("Cancel", 0, juce::KeyPress(juce::KeyPress::escapeKey));
    juce::Component::SafePointer<PresetBrowserComponent> safeThis(this);
    aw->enterModalState(true, juce::ModalCallbackFunction::create([safeThis, aw, r](int res) {
        std::unique_ptr<juce::AlertWindow> cleanup(aw);
        if (safeThis && res == 1)
            safeThis->loadRow(r);
    }), false);
}

void PresetBrowserComponent::promptTrashUserPreset(const PresetRow& r)
{
    if (r.isFactory || r.isSample)
        return;
    const juce::File target(r.idOrPath);
    if (!target.existsAsFile()) {
        refreshUserPresets();
        return;
    }
    auto* aw = new juce::AlertWindow(
        "Move Patch to Trash?",
        "Move \"" + target.getFileName() + "\" to the system Trash / Recycle Bin?\n\n" + target.getFullPathName(),
        juce::MessageBoxIconType::WarningIcon);
    aw->addButton("Move to Trash", 1);
    aw->addButton("Cancel", 0, juce::KeyPress(juce::KeyPress::escapeKey));
    juce::Component::SafePointer<PresetBrowserComponent> safeThis(this);
    aw->enterModalState(true, juce::ModalCallbackFunction::create([safeThis, aw, target](int res) {
        std::unique_ptr<juce::AlertWindow> cleanup(aw);
        if (!safeThis || res != 1)
            return;
        if (!target.moveToTrash()) {
            juce::AlertWindow::showMessageBoxAsync(
                juce::MessageBoxIconType::WarningIcon,
                "Move to Trash Failed",
                "Could not move patch file to Trash:\n" + target.getFullPathName());
            return;
        }
        safeThis->refreshUserPresets();
    }), false);
}

void PresetBrowserComponent::loadRow(const PresetRow& r)
{
    if (r.isSample) {
        previewSampleFile(juce::File(r.idOrPath));
        return;
    }
    if (r.isMissing) {
        locateMissingPatch(r);
        return;
    }
    bool ok = false;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        if (r.isFactory)
            ok = processor_.patchDocument().loadFactoryPreset(r.idOrPath, processor_.registry());
        else
            ok = processor_.patchDocument().loadFromFile(r.idOrPath, processor_.registry());
    }
    if (ok) {
        if (prefs_)
            prefs_->recordRecentPatch(r.isFactory, r.idOrPath, r.name, r.category);
        processor_.recompileGraph();
        if (onPresetLoaded) onPresetLoaded();
    }
}

void PresetBrowserComponent::paint(juce::Graphics& g)
{
    g.fillAll(theme::live(ThemeToken::Surfaces));
    g.setColour(theme::live(ThemeToken::Borders));
    g.drawLine(static_cast<float>(getWidth()) - 0.5f, 0.0f, static_cast<float>(getWidth()) - 0.5f, static_cast<float>(getHeight()), 1.0f);

    if (!previewWaveBounds_.isEmpty()) {
        const auto wb = previewWaveBounds_.toFloat();
        g.setColour(theme::live(ThemeToken::Background));
        g.fillRoundedRectangle(wb, 4.0f);
        g.setColour(theme::live(ThemeToken::Borders));
        g.drawRoundedRectangle(wb, 4.0f, 1.0f);

        const float midY = wb.getCentreY();
        const float halfH = wb.getHeight() * 0.44f;
        g.setColour(theme::live(ThemeToken::MainAccent).withAlpha(0.8f));
        for (size_t i = 0; i < sampleWaveform_.size(); ++i) {
            const float x = wb.getX() + 3.0f + (static_cast<float>(i) / static_cast<float>(sampleWaveform_.size())) * (wb.getWidth() - 6.0f);
            const float amp = std::clamp(sampleWaveform_[i], 0.0f, 1.0f) * halfH;
            g.drawVerticalLine(static_cast<int>(x), midY - amp, midY + amp);
        }
        if (previewPlaying_) {
            const float px = wb.getX() + 3.0f + previewPhase_ * (wb.getWidth() - 6.0f);
            g.setColour(theme::live(ThemeToken::InterfaceText));
            g.drawVerticalLine(static_cast<int>(px), wb.getY() + 2.0f, wb.getBottom() - 2.0f);
        }
        g.setColour(theme::live(ThemeToken::SecondaryText));
        g.setFont(9.5f);
        g.drawText(previewSampleName_.isEmpty() ? "Click a .wav/.aiff sample to audition" : previewSampleName_,
                   wb.reduced(6.0f, 1.0f), juce::Justification::topLeft, true);
    }
}

void PresetBrowserComponent::resized()
{
    auto area = getLocalBounds().reduced(8, 8);
    auto top = area.removeFromTop(22);
    refreshBtn_.setBounds(top.removeFromRight(40));
    top.removeFromRight(3);
    viewModeBtn_.setBounds(top.removeFromRight(46));
    headerLabel_.setBounds(top);
    area.removeFromTop(5);

    searchBox_.setBounds(area.removeFromTop(24));
    area.removeFromTop(5);

    auto tabs = area.removeFromTop(22);
    const int tw = (tabs.getWidth() - 15) / 6;
    tabAllBtn_.setBounds(tabs.removeFromLeft(tw)); tabs.removeFromLeft(3);
    tabFactoryBtn_.setBounds(tabs.removeFromLeft(tw)); tabs.removeFromLeft(3);
    tabUserBtn_.setBounds(tabs.removeFromLeft(tw)); tabs.removeFromLeft(3);
    tabFavBtn_.setBounds(tabs.removeFromLeft(tw)); tabs.removeFromLeft(3);
    tabRecentBtn_.setBounds(tabs.removeFromLeft(tw)); tabs.removeFromLeft(3);
    tabSamplesBtn_.setBounds(tabs);
    area.removeFromTop(5);

    auto actions = area.removeFromTop(24);
    savePresetBtn_.setBounds(actions.removeFromLeft(52));
    actions.removeFromLeft(3);
    bundleBtn_.setBounds(actions.removeFromLeft(52));
    actions.removeFromLeft(3);
    tagsBtn_.setBounds(actions.removeFromLeft(46));
    actions.removeFromLeft(3);
    versionsBtn_.setBounds(actions.removeFromLeft(34));
    actions.removeFromLeft(4);
    sizeSlider_.setBounds(actions);
    area.removeFromTop(4);

    auto filterRow = area.removeFromTop(22);
    const int halfF = std::max(40, (filterRow.getWidth() - 4) / 2);
    sortCombo_.setBounds(filterRow.removeFromLeft(halfF));
    filterRow.removeFromLeft(4);
    purposeCombo_.setBounds(filterRow);
    area.removeFromTop(5);

    // Non-blocking sample audition footer
    auto audBtns = area.removeFromBottom(22);
    playPreviewBtn_.setBounds(audBtns.removeFromLeft(46));
    audBtns.removeFromLeft(4);
    autoPreviewToggle_.setBounds(audBtns.removeFromLeft(56));
    audBtns.removeFromLeft(4);
    previewVolSlider_.setBounds(audBtns);
    area.removeFromBottom(4);
    previewWaveBounds_ = area.removeFromBottom(38);
    area.removeFromBottom(5);

    listBox_.setBounds(area);
}

int PresetBrowserComponent::getNumRows() { return static_cast<int>(filteredRows_.size()); }

void PresetBrowserComponent::paintListBoxItem(int rowNumber, juce::Graphics& g, int width, int height, bool rowIsSelected)
{
    if (rowNumber < 0 || rowNumber >= static_cast<int>(filteredRows_.size())) return;
    const auto& r = filteredRows_[static_cast<size_t>(rowNumber)];

    const auto card = juce::Rectangle<float>(2.0f, 2.0f, static_cast<float>(width) - 4.0f, static_cast<float>(height) - 4.0f);
    if (cardsView_) {
        g.setColour(rowIsSelected ? theme::live(ThemeToken::Hover) : theme::live(ThemeToken::NodeBody));
        g.fillRoundedRectangle(card, 6.0f);
        g.setColour(rowIsSelected ? theme::live(ThemeToken::MainAccent) : theme::live(ThemeToken::Borders));
        g.drawRoundedRectangle(card, 6.0f, 1.0f);
    } else if (rowIsSelected) {
        g.setColour(theme::live(ThemeToken::Hover));
        g.fillRoundedRectangle(card, 4.0f);
    }

    const bool fav = (prefs_ != nullptr && prefs_->isFavorite(r.idOrPath));
    g.setColour(fav ? theme::live(ThemeToken::WireAudio) : theme::live(ThemeToken::SecondaryText));
    g.setFont(13.0f);
    g.drawText(fav ? juce::String::charToString(0x2605) : juce::String::charToString(0x2606),
               6, 4, 16, 20, juce::Justification::centred);

    g.setColour(r.isMissing ? juce::Colour(0xfff43f5eu) : theme::live(ThemeToken::InterfaceText));
    g.setFont(juce::FontOptions(cardsView_ ? 12.6f : 12.0f, cardsView_ ? juce::Font::bold : juce::Font::plain));
    g.drawText(r.name, 24, cardsView_ ? 6 : 2, std::max(40, width - 104), cardsView_ ? 20 : (height - 4), juce::Justification::centredLeft, true);

    const bool isUserBadge = (!r.isFactory && !r.isSample && !r.isMissing);
    const juce::String badgeText = r.isMissing ? "MISSING" : (isUserBadge ? "USER" : juce::String(r.category));
    const auto badgeRect = juce::Rectangle<int>(width - 74, cardsView_ ? 7 : 4, 68, cardsView_ ? 18 : std::max(16, height - 8));
    if (r.isMissing) {
        g.setColour(juce::Colour(0xfff43f5eu).withAlpha(0.24f));
        g.fillRoundedRectangle(badgeRect.toFloat(), 4.0f);
        g.setColour(juce::Colour(0xfffda4afu));
    } else if (isUserBadge) {
        // MNodes-style high-visibility USER badge pill
        g.setColour(juce::Colour(0xff10b981u).withAlpha(0.28f));
        g.fillRoundedRectangle(badgeRect.toFloat(), 4.0f);
        g.setColour(juce::Colour(0xff10b981u));
        g.drawRoundedRectangle(badgeRect.toFloat(), 4.0f, 1.0f);
        g.setColour(juce::Colour(0xff6ee7b7u));
    } else {
        g.setColour(r.isSample ? theme::live(ThemeToken::SceneNodes) : theme::live(ThemeToken::MainAccent));
    }
    g.setFont(juce::FontOptions(isUserBadge || r.isMissing ? 9.5f : 10.0f,
                                 (isUserBadge || r.isMissing) ? juce::Font::bold : juce::Font::plain));
    g.drawText(badgeText, badgeRect, juce::Justification::centred, true);

    if (cardsView_) {
        g.setColour(theme::live(ThemeToken::SecondaryText));
        g.setFont(9.8f);
        g.drawText(r.isSample ? "Audio Sample • Click to Audition" : (r.isFactory ? "Factory Plugit Patch" : juce::File(r.idOrPath).getParentDirectory().getFileName()),
                   24, 28, width - 32, height - 32, juce::Justification::topLeft, true);
    }
}

std::unique_ptr<juce::AccessibilityHandler> PresetBrowserComponent::createAccessibilityHandler()
{
    class PresetBrowserA11y final : public juce::AccessibilityHandler {
    public:
        explicit PresetBrowserA11y(PresetBrowserComponent& pb)
            : juce::AccessibilityHandler(pb, juce::AccessibilityRole::list), pb_(pb) {}
        juce::String getTitle() const override { return "Files & Preset Library Browser"; }
        juce::String getDescription() const override
        {
            return "Visible presets: " + juce::String(pb_.filteredRowCount());
        }
    private:
        PresetBrowserComponent& pb_;
    };
    return std::make_unique<PresetBrowserA11y>(*this);
}

void PresetBrowserComponent::listBoxItemClicked(int row, const juce::MouseEvent& e)
{
    if (row < 0 || row >= static_cast<int>(filteredRows_.size())) return;
    const auto rowCopy = filteredRows_[static_cast<size_t>(row)];

    if (e.mods.isLeftButtonDown() && e.position.x <= 22.0f && prefs_) {
        prefs_->toggleFavorite(rowCopy.idOrPath);
        refilter();
        return;
    }

    if (e.mods.isRightButtonDown()) {
        juce::PopupMenu m;
        m.addItem(1, rowCopy.isSample ? "Audition Sample" : "Load Patch");
        if (!rowCopy.isSample && !rowCopy.isMissing)
            m.addItem(10, "Audition Patch Audio (1.2s)");
        m.addItem(2, (prefs_ && prefs_->isFavorite(rowCopy.idOrPath)) ? "Remove Favorite" : "Add to Favorites");
        m.addItem(3, "Save Current to User Bank");
        m.addItem(9, "Collect All & Export (.plugitbundle)...");
        if (!rowCopy.isFactory && !rowCopy.isSample) {
            m.addSeparator();
            if (rowCopy.isMissing) {
                m.addItem(8, "Locate Missing File...");
            } else {
                m.addItem(6, "Duplicate Patch");
                m.addItem(7, "Edit Patch Info...");
                m.addItem(4, "Reveal in File Explorer");
                m.addItem(5, "Move Patch to Trash...");
            }
        } else if (rowCopy.isSample) {
            m.addSeparator();
            m.addItem(4, "Reveal Sample in Explorer");
        }
        juce::Component::SafePointer<PresetBrowserComponent> safeThis(this);
        m.showMenuAsync(juce::PopupMenu::Options(), [safeThis, rowCopy](int res) {
            if (safeThis == nullptr) return;
            if (res == 1) safeThis->confirmAndLoadRow(rowCopy);
            else if (res == 10 && !rowCopy.isSample && !rowCopy.isMissing) {
                model::PatchDocument tmpDoc;
                const bool loaded = rowCopy.isFactory
                    ? tmpDoc.loadFactoryPreset(rowCopy.idOrPath, safeThis->processor_.registry())
                    : tmpDoc.loadFromFile(rowCopy.idOrPath, safeThis->processor_.registry());
                if (loaded) {
                    const juce::File wav = juce::File::getSpecialLocation(juce::File::tempDirectory)
                        .getNonexistentChildFile("plugit_preset_audition", ".wav");
                    if (PresetBrowserComponent::renderPresetPreviewWav(
                            safeThis->processor_.registry(), tmpDoc, wav, safeThis->processor_.currentSampleRateHz())) {
                        safeThis->previewSampleFile(wav);
                        (void)wav.deleteFile();
                    }
                }
            }
            else if (res == 2 && safeThis->prefs_) { safeThis->prefs_->toggleFavorite(rowCopy.idOrPath); safeThis->refilter(); }
            else if (res == 3) safeThis->saveToUserBank();
            else if (res == 4) juce::File(rowCopy.idOrPath).revealToUser();
            else if (res == 5 && !rowCopy.isFactory) {
                safeThis->promptTrashUserPreset(rowCopy);
            } else if (res == 6 && !rowCopy.isFactory) {
                const juce::File src(rowCopy.idOrPath);
                const auto dst = src.getParentDirectory().getNonexistentChildFile(src.getFileNameWithoutExtension() + " Copy", ".plugit");
                src.copyFileTo(dst);
                safeThis->refreshUserPresets();
            } else if (res == 7) safeThis->editPatchInfoDialog(rowCopy);
            else if (res == 8) safeThis->locateMissingPatch(rowCopy);
            else if (res == 9) safeThis->exportPlugitBundle();
        });
        return;
    }

    selectRowForInspection(row);
}

void PresetBrowserComponent::listBoxItemDoubleClicked(int row, const juce::MouseEvent&)
{
    if (row < 0 || row >= static_cast<int>(filteredRows_.size())) return;
    confirmAndLoadRow(filteredRows_[static_cast<size_t>(row)]);
}

} // namespace plugit::editor
