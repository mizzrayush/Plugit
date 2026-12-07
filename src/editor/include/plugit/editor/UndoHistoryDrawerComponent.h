#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "plugit/runtime/PlugitAudioProcessor.h"
#include <functional>
#include <string>
#include <vector>

namespace plugit::editor {

/**
 * @brief Visual Clickable Undo/Redo History Timeline Drawer (Phase 5.38).
 * Displays past undo checkpoints, current state marker, and redo future stack;
 * clicking any entry jumps directly to that checkpoint via PatchDocument::undoTo / redoTo.
 */
class UndoHistoryDrawerComponent final : public juce::Component,
                                         private juce::ListBoxModel {
public:
    explicit UndoHistoryDrawerComponent(runtime::PlugitAudioProcessor& processor);

    void refreshHistory();
    void paint(juce::Graphics& g) override;
    void resized() override;

    std::function<void()> onHistoryJumped;
    std::function<void()> onCloseRequested;

private:
    struct TimelineRow {
        enum class Kind { UndoStep, CurrentState, RedoStep };
        Kind kind = Kind::CurrentState;
        size_t stackIndex = 0;
        std::string label;
    };

    int getNumRows() override;
    void paintListBoxItem(int rowNumber, juce::Graphics& g, int width, int height, bool rowIsSelected) override;
    void listBoxItemClicked(int row, const juce::MouseEvent&) override;

    runtime::PlugitAudioProcessor& processor_;
    juce::Label titleLbl_;
    juce::TextButton clearBtn_{"Clear"};
    juce::TextButton closeBtn_{"x"};
    juce::ListBox listBox_;
    std::vector<TimelineRow> rows_;
};

} // namespace plugit::editor
