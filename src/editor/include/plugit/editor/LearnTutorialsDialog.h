#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "plugit/editor/LearnTutorialsCatalog.h"
#include "plugit/editor/StudioPreferences.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include <functional>
#include <set>
#include <vector>

namespace plugit::editor {

class LearnTutorialsDialog final : public juce::Component,
                                   private juce::ListBoxModel {
public:
    LearnTutorialsDialog(runtime::PlugitAudioProcessor& processor, StudioPreferences& prefs);

    void paint(juce::Graphics& g) override;
    void resized() override;

    std::function<void()> onDismiss;
    std::function<void()> onPatchLoaded;

private:
    int getNumRows() override;
    void paintListBoxItem(int rowNumber, juce::Graphics& g, int width, int height, bool rowIsSelected) override;
    void listBoxItemClicked(int row, const juce::MouseEvent&) override;
    void selectedRowsChanged(int lastRowSelected) override;

    void refilter();
    void updateLessonDetail();
    void loadSelectedLesson();

    runtime::PlugitAudioProcessor& processor_;
    StudioPreferences& prefs_;
    std::vector<const LearnLesson*> filtered_;
    int selectedIdx_ = 0;

    juce::Label titleLbl_{"", "Plugit Interactive Curriculum (74 Guided Lessons)"};
    juce::TextButton closeBtn_{"Close"};
    juce::TextEditor searchEdit_;
    juce::ComboBox trackCombo_;
    juce::ListBox listBox_;
    juce::Label detailTitleLbl_;
    juce::TextEditor detailBody_;
    juce::TextButton loadLessonBtn_{"Load Lesson Patch onto Canvas"};
    juce::ToggleButton completedToggle_{"Mark Lesson Completed"};
    juce::Label progressLbl_;
    juce::Rectangle<int> dialogBounds_;
};

} // namespace plugit::editor
