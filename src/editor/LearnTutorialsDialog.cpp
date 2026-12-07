#include "plugit/editor/LearnTutorialsDialog.h"
#include "plugit/editor/PlugitLookAndFeel.h"
#include "plugit/editor/StudioAccessibility.h"

namespace plugit::editor {

LearnTutorialsDialog::LearnTutorialsDialog(runtime::PlugitAudioProcessor& processor, StudioPreferences& prefs)
    : processor_(processor), prefs_(prefs)
{
    titleLbl_.setFont(juce::FontOptions(16.0f, juce::Font::bold));
    titleLbl_.setColour(juce::Label::textColourId, theme::live(ThemeToken::MainAccent));
    addAndMakeVisible(titleLbl_);

    closeBtn_.onClick = [this]() { if (onDismiss) onDismiss(); };
    addAndMakeVisible(closeBtn_);

    searchEdit_.setTextToShowWhenEmpty("Search 74 lessons (convolver, EDO, 32v, waveshaper, MIDI)...", theme::live(ThemeToken::SecondaryText));
    searchEdit_.onTextChange = [this]() { refilter(); };
    addAndMakeVisible(searchEdit_);

    trackCombo_.addItem("All 10 Curriculum Tracks (74 Lessons)", 1);
    int tid = 2;
    for (const auto& t : LearnTutorialsCatalog::trackNames())
        trackCombo_.addItem(t, tid++);
    trackCombo_.setSelectedId(1, juce::dontSendNotification);
    trackCombo_.onChange = [this]() { refilter(); };
    addAndMakeVisible(trackCombo_);

    listBox_.setModel(this);
    listBox_.setRowHeight(32);
    listBox_.setColour(juce::ListBox::backgroundColourId, theme::live(ThemeToken::Background));
    addAndMakeVisible(listBox_);

    detailTitleLbl_.setFont(juce::FontOptions(15.0f, juce::Font::bold));
    detailTitleLbl_.setColour(juce::Label::textColourId, theme::live(ThemeToken::InterfaceText));
    addAndMakeVisible(detailTitleLbl_);

    detailBody_.setMultiLine(true);
    detailBody_.setReadOnly(true);
    detailBody_.setColour(juce::TextEditor::backgroundColourId, theme::live(ThemeToken::Background));
    detailBody_.setColour(juce::TextEditor::textColourId, theme::live(ThemeToken::InterfaceText));
    addAndMakeVisible(detailBody_);

    loadLessonBtn_.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff0e7490));
    loadLessonBtn_.setColour(juce::TextButton::textColourOffId, juce::Colours::white);
    loadLessonBtn_.onClick = [this]() { loadSelectedLesson(); };
    addAndMakeVisible(loadLessonBtn_);

    completedToggle_.onClick = [this]() {
        if (selectedIdx_ >= 0 && static_cast<size_t>(selectedIdx_) < filtered_.size()) {
            const std::string& lid = filtered_[static_cast<size_t>(selectedIdx_)]->id;
            const bool done = completedToggle_.getToggleState();
            const std::string key = "learn:" + lid;
            prefs_.favoriteIds.erase(key);
            if (done) prefs_.favoriteIds.insert(key);
            prefs_.save();
            refilter();
        }
    };
    addAndMakeVisible(completedToggle_);

    progressLbl_.setFont(11.5f);
    progressLbl_.setColour(juce::Label::textColourId, theme::live(ThemeToken::SecondaryText));
    addAndMakeVisible(progressLbl_);

    StudioAccessibility::configureButton(closeBtn_, "Close Tutorials", "Dismiss Interactive Curriculum dialog");
    StudioAccessibility::configureControlMetadata(searchEdit_, "Search Lessons", "Filter 74 curriculum lessons by keyword", true);
    StudioAccessibility::configureCombo(trackCombo_, "Curriculum Track Filter");
    StudioAccessibility::configureControlMetadata(listBox_, "Curriculum Lessons List", "Select a lesson to inspect steps and load example patch", true);
    StudioAccessibility::configureControlMetadata(detailBody_, "Lesson Steps Details", "Read guided build instructions for selected lesson", true);
    StudioAccessibility::configureButton(loadLessonBtn_, "Load Lesson Patch", "Instantiate selected lesson onto active patch canvas");
    StudioAccessibility::configureControlMetadata(completedToggle_, "Mark Lesson Completed", "Track curriculum completion progress", true);

    refilter();
}

void LearnTutorialsDialog::paint(juce::Graphics& g)
{
    g.fillAll(juce::Colour(0xc804070a));
    g.setColour(theme::live(ThemeToken::Surfaces));
    g.fillRoundedRectangle(dialogBounds_.toFloat(), 12.0f);
    g.setColour(theme::live(ThemeToken::Borders));
    g.drawRoundedRectangle(dialogBounds_.toFloat(), 12.0f, 1.2f);
}

void LearnTutorialsDialog::resized()
{
    const int w = std::clamp(getWidth() - 32, 460, 920);
    const int h = std::clamp(getHeight() - 32, 380, 620);
    dialogBounds_ = juce::Rectangle<int>((getWidth() - w) / 2, (getHeight() - h) / 2, w, h);
    auto area = dialogBounds_.reduced(16, 12);

    auto top = area.removeFromTop(28);
    closeBtn_.setBounds(top.removeFromRight(std::min(72, std::max(48, area.getWidth() / 8))));
    progressLbl_.setBounds(top.removeFromRight(std::min(180, std::max(100, area.getWidth() / 3))));
    titleLbl_.setBounds(top);
    area.removeFromTop(8);

    auto filterRow = area.removeFromTop(26);
    trackCombo_.setBounds(filterRow.removeFromLeft(std::clamp(filterRow.getWidth() / 2, 130, 280)));
    filterRow.removeFromLeft(8);
    searchEdit_.setBounds(filterRow);
    area.removeFromTop(10);

    auto leftCol = area.removeFromLeft(area.getWidth() * 46 / 100);
    listBox_.setBounds(leftCol);
    area.removeFromLeft(12);

    detailTitleLbl_.setBounds(area.removeFromTop(26));
    area.removeFromTop(6);
    auto bot = area.removeFromBottom(34);
    loadLessonBtn_.setBounds(bot.removeFromRight(240));
    completedToggle_.setBounds(bot);
    area.removeFromBottom(8);
    detailBody_.setBounds(area);
}

void LearnTutorialsDialog::refilter()
{
    filtered_.clear();
    const auto q = searchEdit_.getText().trim().toLowerCase().toStdString();
    const int selTrackId = trackCombo_.getSelectedId();
    const std::string trackFilter = (selTrackId > 1) ? trackCombo_.getText().toStdString() : std::string{};

    int doneCount = 0;
    for (const auto& l : LearnTutorialsCatalog::allLessons()) {
        const std::string key = "learn:" + l.id;
        if (prefs_.isFavorite(key))
            ++doneCount;

        if (!trackFilter.empty() && l.track != trackFilter) continue;
        if (!q.empty()) {
            const auto tl = juce::String(l.title).toLowerCase().toStdString();
            const auto sl = juce::String(l.summary).toLowerCase().toStdString();
            const auto nl = juce::String(l.focusNodeTypeId).toLowerCase().toStdString();
            if (tl.find(q) == std::string::npos && sl.find(q) == std::string::npos && nl.find(q) == std::string::npos)
                continue;
        }
        filtered_.push_back(&l);
    }

    progressLbl_.setText("Completed: " + juce::String(doneCount) + " / " + juce::String(LearnTutorialsCatalog::allLessons().size()),
                         juce::dontSendNotification);
    listBox_.updateContent();
    if (!filtered_.empty()) {
        selectedIdx_ = std::clamp(selectedIdx_, 0, static_cast<int>(filtered_.size()) - 1);
        listBox_.selectRow(selectedIdx_);
    } else {
        selectedIdx_ = -1;
    }
    updateLessonDetail();
}

int LearnTutorialsDialog::getNumRows() { return static_cast<int>(filtered_.size()); }

void LearnTutorialsDialog::paintListBoxItem(int row, juce::Graphics& g, int w, int h, bool sel)
{
    if (row < 0 || static_cast<size_t>(row) >= filtered_.size()) return;
    const auto* l = filtered_[static_cast<size_t>(row)];
    const std::string key = "learn:" + l->id;
    const bool done = prefs_.isFavorite(key);

    g.fillAll(sel ? juce::Colour(0xff103d52) : theme::live(ThemeToken::Background));
    g.setColour(done ? juce::Colour(0xff10b981) : theme::live(ThemeToken::MainAccent));
    g.setFont(juce::FontOptions(10.5f, juce::Font::bold));
    g.drawText((done ? "[OK] #" : "#") + juce::String(l->number), 8, 0, 56, h, juce::Justification::centredLeft);

    g.setColour(theme::live(ThemeToken::InterfaceText));
    g.setFont(11.5f);
    g.drawText(l->title, 66, 0, w - 74, h, juce::Justification::centredLeft, true);
}

void LearnTutorialsDialog::listBoxItemClicked(int row, const juce::MouseEvent&)
{
    selectedIdx_ = row;
    updateLessonDetail();
}

void LearnTutorialsDialog::selectedRowsChanged(int lastRowSelected)
{
    selectedIdx_ = lastRowSelected;
    updateLessonDetail();
}

void LearnTutorialsDialog::updateLessonDetail()
{
    if (selectedIdx_ < 0 || static_cast<size_t>(selectedIdx_) >= filtered_.size()) {
        detailTitleLbl_.setText("No matching lesson", juce::dontSendNotification);
        detailBody_.clear();
        loadLessonBtn_.setEnabled(false);
        return;
    }
    loadLessonBtn_.setEnabled(true);
    const auto* l = filtered_[static_cast<size_t>(selectedIdx_)];
    detailTitleLbl_.setText("Lesson #" + juce::String(l->number) + ": " + l->title, juce::dontSendNotification);

    const std::string key = "learn:" + l->id;
    const bool done = prefs_.isFavorite(key);
    completedToggle_.setToggleState(done, juce::dontSendNotification);

    juce::String txt;
    txt << "Track: " << l->track << "\n";
    txt << "Focus Node: " << l->focusNodeTypeId;
    if (!l->companionNodeTypeId.empty()) txt << "   |   Companion: " << l->companionNodeTypeId;
    txt << "\n\nOverview:\n" << l->summary << "\n\nLab Steps:\n";
    for (size_t i = 0; i < l->steps.size(); ++i)
        txt << "  " << static_cast<int>(i + 1) << ". " << l->steps[i] << "\n";
    detailBody_.setText(txt, false);
}

void LearnTutorialsDialog::loadSelectedLesson()
{
    if (selectedIdx_ < 0 || static_cast<size_t>(selectedIdx_) >= filtered_.size())
        return;
    const auto* l = filtered_[static_cast<size_t>(selectedIdx_)];
    bool ok = false;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        ok = LearnTutorialsCatalog::buildLessonPatch(*l, processor_.patchDocument(), processor_.registry());
    }
    if (ok) {
        processor_.recompileGraph();
        if (onPatchLoaded) onPatchLoaded();
        if (onDismiss) onDismiss();
    }
}

} // namespace plugit::editor
