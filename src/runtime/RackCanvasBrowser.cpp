#include "plugit/runtime/RackCanvasRuntime.h"
#include <algorithm>
#include <set>

namespace plugit::runtime {
namespace {

class RackModuleBrowserCallout final : public juce::Component, private juce::ListBoxModel {
public:
    RackModuleBrowserCallout(const model::RackCanvasState& state, std::function<void(const std::string&)> onPick)
        : onPick_(std::move(onPick))
    {
        for (const auto& m : state.modules) {
            projectTypes_.insert(m.moduleTypeId);
            if (m.missing) missingTypes_.insert(m.moduleTypeId);
        }

        auto setupTab = [this](juce::TextButton& b, int s) {
            b.onClick = [this, s]() { scope_ = s; refilter(); };
            addAndMakeVisible(b);
        };
        setupTab(allBtn_, 0);
        setupTab(projBtn_, 1);
        setupTab(missBtn_, 2);

        searchBox_.setTextToShowWhenEmpty("Search rack modules...", juce::Colour(0xff64748b));
        searchBox_.onTextChange = [this]() { refilter(); };
        addAndMakeVisible(searchBox_);

        sizeSlider_.setRange(26.0, 56.0, 2.0);
        sizeSlider_.setValue(34.0, juce::dontSendNotification);
        sizeSlider_.setSliderStyle(juce::Slider::LinearHorizontal);
        sizeSlider_.setTextBoxStyle(juce::Slider::NoTextBox, true, 0, 0);
        sizeSlider_.onValueChange = [this]() { listBox_.setRowHeight(static_cast<int>(sizeSlider_.getValue())); };
        addAndMakeVisible(sizeSlider_);

        static constexpr const char* kCats[] = {"All", "Oscillators", "Filters", "Modulation", "Effects", "MIDI & Core"};
        for (const char* c : kCats) {
            auto b = std::make_unique<juce::TextButton>(c);
            const std::string cs(c);
            b->onClick = [this, cs]() { activeCat_ = cs; refilter(); };
            addAndMakeVisible(*b);
            catBtns_.push_back(std::move(b));
        }

        listBox_.setModel(this);
        listBox_.setRowHeight(34);
        listBox_.setColour(juce::ListBox::backgroundColourId, juce::Colour(0xff0b1016));
        addAndMakeVisible(listBox_);

        setSize(360, 360);
        refilter();
    }

    void paint(juce::Graphics& g) override { g.fillAll(juce::Colour(0xff10161e)); }

    void resized() override
    {
        auto b = getLocalBounds().reduced(8);
        auto top = b.removeFromTop(24);
        allBtn_.setBounds(top.removeFromLeft(52)); top.removeFromLeft(4);
        projBtn_.setBounds(top.removeFromLeft(68)); top.removeFromLeft(4);
        missBtn_.setBounds(top.removeFromLeft(68)); top.removeFromLeft(8);
        sizeSlider_.setBounds(top);
        b.removeFromTop(4);
        searchBox_.setBounds(b.removeFromTop(24));
        b.removeFromTop(4);
        auto catRow = b.removeFromTop(22);
        const int cw = std::max(44, (catRow.getWidth() - 15) / static_cast<int>(catBtns_.size()));
        for (auto& cb : catBtns_) {
            cb->setBounds(catRow.removeFromLeft(cw));
            catRow.removeFromLeft(3);
        }
        b.removeFromTop(4);
        listBox_.setBounds(b);
    }

private:
    void refilter()
    {
        filtered_.clear();
        const auto q = searchBox_.getText().trim().toLowerCase().toStdString();
        for (const auto& t : RackCanvasRuntime::moduleCatalog()) {
            if (scope_ == 1 && !projectTypes_.contains(t.typeId)) continue;
            if (scope_ == 2 && !missingTypes_.contains(t.typeId)) continue;
            if (activeCat_ != "All" && t.category != activeCat_) continue;
            if (!q.empty()) {
                auto tl = juce::String(t.title).toLowerCase().toStdString();
                auto idl = juce::String(t.typeId).toLowerCase().toStdString();
                if (tl.find(q) == std::string::npos && idl.find(q) == std::string::npos) continue;
            }
            filtered_.push_back(&t);
        }
        listBox_.updateContent();
    }

    int getNumRows() override { return static_cast<int>(filtered_.size()); }

    void paintListBoxItem(int row, juce::Graphics& g, int w, int h, bool sel) override
    {
        if (row < 0 || row >= static_cast<int>(filtered_.size())) return;
        const auto* t = filtered_[static_cast<size_t>(row)];
        g.setColour(juce::Colour(sel ? 0xff162938u : 0xff121a24u));
        g.fillRoundedRectangle(2.0f, 1.0f, static_cast<float>(w) - 4.0f, static_cast<float>(h) - 2.0f, 4.0f);
        g.setColour(juce::Colour(t->accentColor));
        g.fillRect(6, 6, 4, h - 12);
        g.setColour(juce::Colours::white);
        g.setFont(12.0f);
        g.drawText(t->title, 16, 2, w - 108, h - 4, juce::Justification::centredLeft, true);
        g.setColour(juce::Colour(0xff8b9bb0));
        g.setFont(10.0f);
        g.drawText(juce::String(t->widthHp) + " HP | " + t->category, w - 94, 2, 86, h - 4, juce::Justification::centredRight, true);
    }

    void listBoxItemClicked(int row, const juce::MouseEvent&) override
    {
        if (row < 0 || row >= static_cast<int>(filtered_.size())) return;
        const auto tid = filtered_[static_cast<size_t>(row)]->typeId;
        if (onPick_) onPick_(tid);
        if (auto* co = findParentComponentOfClass<juce::CallOutBox>())
            co->exitModalState(0);
    }

    std::function<void(const std::string&)> onPick_;
    std::set<std::string> projectTypes_, missingTypes_;
    int scope_ = 0;
    std::string activeCat_{"All"};
    std::vector<const RackModuleTemplate*> filtered_;
    juce::TextButton allBtn_{"All"}, projBtn_{"Project"}, missBtn_{"Missing"};
    juce::TextEditor searchBox_;
    juce::Slider sizeSlider_;
    std::vector<std::unique_ptr<juce::TextButton>> catBtns_;
    juce::ListBox listBox_;
};

} // namespace

void RackCanvasRuntime::launchModuleBrowser(
    juce::Component* target,
    const juce::Rectangle<int>& anchorScreenBounds,
    const model::RackCanvasState& state,
    std::function<void(const std::string& typeId)> onModuleChosen)
{
    auto comp = std::make_unique<RackModuleBrowserCallout>(state, std::move(onModuleChosen));
    juce::CallOutBox::launchAsynchronously(std::move(comp), anchorScreenBounds, target);
}

} // namespace plugit::runtime
