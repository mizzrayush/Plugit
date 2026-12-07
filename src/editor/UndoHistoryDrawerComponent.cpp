#include "plugit/editor/UndoHistoryDrawerComponent.h"
#include "plugit/editor/PlugitLookAndFeel.h"

namespace plugit::editor {

UndoHistoryDrawerComponent::UndoHistoryDrawerComponent(runtime::PlugitAudioProcessor& processor)
    : processor_(processor)
{
    titleLbl_.setText("UNDO HISTORY", juce::dontSendNotification);
    titleLbl_.setFont(juce::FontOptions(12.0f, juce::Font::bold));
    titleLbl_.setColour(juce::Label::textColourId, juce::Colour(theme::kAccentCyan));
    addAndMakeVisible(titleLbl_);

    clearBtn_.setTooltip("Clear Undo / Redo History");
    clearBtn_.onClick = [this]() {
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            processor_.patchDocument().clearHistory();
        }
        refreshHistory();
    };
    addAndMakeVisible(clearBtn_);

    closeBtn_.onClick = [this]() { if (onCloseRequested) onCloseRequested(); };
    addAndMakeVisible(closeBtn_);

    listBox_.setModel(this);
    listBox_.setRowHeight(26);
    listBox_.setColour(juce::ListBox::backgroundColourId, juce::Colour(theme::kBgDeep));
    addAndMakeVisible(listBox_);

    refreshHistory();
}

void UndoHistoryDrawerComponent::refreshHistory()
{
    rows_.clear();
    std::vector<std::string> undos;
    std::vector<std::string> redos;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        undos = processor_.patchDocument().undoDescriptions();
        redos = processor_.patchDocument().redoDescriptions();
    }

    // Display oldest -> newest undo steps, then Current State, then redo steps
    for (size_t i = 0; i < undos.size(); ++i) {
        rows_.push_back({TimelineRow::Kind::UndoStep, i, undos[i]});
    }
    rows_.push_back({TimelineRow::Kind::CurrentState, 0, "Current Patch State"});
    for (size_t i = 0; i < redos.size(); ++i) {
        rows_.push_back({TimelineRow::Kind::RedoStep, i, redos[i]});
    }

    listBox_.updateContent();
    if (!undos.empty())
        listBox_.scrollToEnsureRowIsOnscreen(static_cast<int>(undos.size()));
    repaint();
}

void UndoHistoryDrawerComponent::paint(juce::Graphics& g)
{
    g.fillAll(juce::Colour(theme::kBgPanel));
    g.setColour(juce::Colour(theme::kBorderBright));
    g.drawRect(getLocalBounds(), 1);
}

void UndoHistoryDrawerComponent::resized()
{
    auto b = getLocalBounds().reduced(8, 8);
    auto top = b.removeFromTop(24);
    closeBtn_.setBounds(top.removeFromRight(24));
    top.removeFromRight(4);
    clearBtn_.setBounds(top.removeFromRight(48));
    titleLbl_.setBounds(top);
    b.removeFromTop(6);
    listBox_.setBounds(b);
}

int UndoHistoryDrawerComponent::getNumRows()
{
    return static_cast<int>(rows_.size());
}

void UndoHistoryDrawerComponent::paintListBoxItem(int rowNumber, juce::Graphics& g, int width, int height, bool rowIsSelected)
{
    if (rowNumber < 0 || rowNumber >= static_cast<int>(rows_.size())) return;
    const auto& r = rows_[static_cast<size_t>(rowNumber)];

    if (r.kind == TimelineRow::Kind::CurrentState) {
        g.setColour(juce::Colour(0xff103d52));
        g.fillRoundedRectangle(2.0f, 1.0f, static_cast<float>(width) - 4.0f, static_cast<float>(height) - 2.0f, 4.0f);
        g.setColour(juce::Colour(theme::kAccentCyan));
        g.setFont(juce::FontOptions(11.5f, juce::Font::bold));
        g.drawText("• " + juce::String(r.label), 8, 0, width - 16, height, juce::Justification::centredLeft, true);
        return;
    }

    if (rowIsSelected) {
        g.setColour(juce::Colour(0x3322d3ee));
        g.fillRoundedRectangle(2.0f, 1.0f, static_cast<float>(width) - 4.0f, static_cast<float>(height) - 2.0f, 4.0f);
    }

    const bool isRedo = (r.kind == TimelineRow::Kind::RedoStep);
    g.setColour(isRedo ? juce::Colour(theme::kTextMuted) : juce::Colour(theme::kTextPrimary));
    g.setFont(11.5f);
    const juce::String prefix = isRedo ? "-> " : (juce::String(static_cast<int>(r.stackIndex + 1)) + ". ");
    g.drawText(prefix + juce::String(r.label), 8, 0, width - 16, height, juce::Justification::centredLeft, true);
}

void UndoHistoryDrawerComponent::listBoxItemClicked(int row, const juce::MouseEvent&)
{
    if (row < 0 || row >= static_cast<int>(rows_.size())) return;
    const auto item = rows_[static_cast<size_t>(row)];
    if (item.kind == TimelineRow::Kind::CurrentState) return;

    bool changed = false;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        auto& doc = processor_.patchDocument();
        if (item.kind == TimelineRow::Kind::UndoStep)
            changed = doc.undoTo(item.stackIndex, processor_.registry());
        else
            changed = doc.redoTo(item.stackIndex, processor_.registry());
    }
    if (changed) {
        processor_.recompileGraph();
        refreshHistory();
        if (onHistoryJumped) onHistoryJumped();
    }
}

} // namespace plugit::editor
