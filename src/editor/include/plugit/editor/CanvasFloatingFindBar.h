#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "plugit/editor/PlugitLookAndFeel.h"
#include "plugit/model/PatchDocument.h"
#include <functional>

namespace plugit::editor {

/**
 * @brief Ctrl+F Deep Graph & Subgraph Node Search Overlay.
 */
class CanvasFloatingFindBar final : public juce::Component {
public:
    explicit CanvasFloatingFindBar(const model::PatchDocument& rootDoc)
        : rootDoc_(rootDoc)
    {
        searchBox_.setTextToShowWhenEmpty("Find node across root & subgraphs... (Enter / Click)", juce::Colour(theme::kTextMuted));
        searchBox_.onTextChange = [this]() { refreshResults(); };
        searchBox_.onReturnKey = [this]() {
            if (!hits_.empty() && onJumpToHit) onJumpToHit(hits_.front());
        };
        addAndMakeVisible(searchBox_);

        closeBtn_.onClick = [this]() { if (onClose) onClose(); };
        addAndMakeVisible(closeBtn_);

        listModel_ = std::make_unique<HitListModel>(*this);
        resultsList_.setModel(listModel_.get());
        resultsList_.setRowHeight(24);
        resultsList_.setColour(juce::ListBox::backgroundColourId, juce::Colour(theme::kBgDeep));
        addAndMakeVisible(resultsList_);
        refreshResults();
    }

    void focusInput() { searchBox_.grabKeyboardFocus(); }

    void paint(juce::Graphics& g) override
    {
        const auto r = getLocalBounds().toFloat().reduced(0.5f);
        g.setColour(juce::Colour(0xf20b1219));
        g.fillRoundedRectangle(r, 8.0f);
        g.setColour(juce::Colour(theme::kAccentCyan));
        g.drawRoundedRectangle(r, 8.0f, 1.4f);
    }

    void resized() override
    {
        auto b = getLocalBounds().reduced(8);
        auto top = b.removeFromTop(26);
        closeBtn_.setBounds(top.removeFromRight(26));
        top.removeFromRight(4);
        searchBox_.setBounds(top);
        b.removeFromTop(6);
        resultsList_.setBounds(b);
    }

    std::function<void(const model::PatchSearchHit&)> onJumpToHit;
    std::function<void()> onClose;

private:
    class HitListModel final : public juce::ListBoxModel {
    public:
        explicit HitListModel(CanvasFloatingFindBar& o) : owner_(o) {}
        int getNumRows() override { return static_cast<int>(owner_.hits_.size()); }
        void paintListBoxItem(int row, juce::Graphics& g, int w, int h, bool sel) override
        {
            if (row < 0 || row >= static_cast<int>(owner_.hits_.size())) return;
            const auto& hit = owner_.hits_[static_cast<size_t>(row)];
            g.fillAll(sel ? juce::Colour(0xff103244) : juce::Colour(theme::kBgDeep));
            g.setColour(juce::Colours::white);
            g.setFont(12.0f);
            const juce::String depthTag = hit.subgraphPath.empty() ? "[Root] " : ("[Sub x" + juce::String(hit.subgraphPath.size()) + "] ");
            g.drawText(depthTag + juce::String(hit.label) + "  (" + juce::String(hit.typeId) + ")",
                       8, 0, w - 16, h, juce::Justification::centredLeft, true);
        }
        void listBoxItemClicked(int row, const juce::MouseEvent&) override
        {
            if (row >= 0 && row < static_cast<int>(owner_.hits_.size()) && owner_.onJumpToHit)
                owner_.onJumpToHit(owner_.hits_[static_cast<size_t>(row)]);
        }
    private:
        CanvasFloatingFindBar& owner_;
    };

    void refreshResults()
    {
        hits_ = rootDoc_.findNodesDeep(searchBox_.getText().trim().toStdString());
        resultsList_.updateContent();
    }

    const model::PatchDocument& rootDoc_;
    std::vector<model::PatchSearchHit> hits_;
    juce::TextEditor searchBox_;
    juce::TextButton closeBtn_{"x"};
    juce::ListBox resultsList_;
    std::unique_ptr<HitListModel> listModel_;
};

} // namespace plugit::editor
