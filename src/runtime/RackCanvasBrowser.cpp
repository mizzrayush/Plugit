#include "plugit/runtime/RackCanvasRuntime.h"
#include <algorithm>
#include <set>

namespace plugit::runtime {
namespace {

class RackModuleBrowserPanel final : public juce::Component, private juce::ListBoxModel {
public:
    RackModuleBrowserPanel(
        const model::RackCanvasState& state,
        std::function<void(const std::string&)> onPick,
        std::function<void()> onCancel = {})
        : onPick_(std::move(onPick)), onCancel_(std::move(onCancel))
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

        closeBtn_.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff1e293b));
        closeBtn_.setColour(juce::TextButton::textColourOffId, juce::Colours::white);
        closeBtn_.onClick = [this]() {
            if (onCancel_) {
                auto fn = onCancel_;
                juce::MessageManager::callAsync([fn]() { fn(); });
            } else if (auto* co = findParentComponentOfClass<juce::CallOutBox>()) {
                co->exitModalState(0);
            }
        };
        addAndMakeVisible(closeBtn_);

        titleLbl_.setFont(juce::FontOptions(13.0f, juce::Font::bold));
        titleLbl_.setColour(juce::Label::textColourId, juce::Colours::white);
        addAndMakeVisible(titleLbl_);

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

        setSize(420, 400);
        refilter();
    }

    ~RackModuleBrowserPanel() override
    {
        listBox_.setModel(nullptr);
    }

    void paint(juce::Graphics& g) override
    {
        g.fillAll(juce::Colour(0xff10161e));
        g.setColour(juce::Colour(0xff293b4f));
        g.drawRect(getLocalBounds(), 1);
    }

    void resized() override
    {
        auto b = getLocalBounds().reduced(10);
        auto hdr = b.removeFromTop(24);
        closeBtn_.setBounds(hdr.removeFromRight(58));
        titleLbl_.setBounds(hdr);
        b.removeFromTop(6);

        auto top = b.removeFromTop(24);
        allBtn_.setBounds(top.removeFromLeft(52)); top.removeFromLeft(4);
        projBtn_.setBounds(top.removeFromLeft(68)); top.removeFromLeft(4);
        missBtn_.setBounds(top.removeFromLeft(68)); top.removeFromLeft(8);
        sizeSlider_.setBounds(top);
        b.removeFromTop(6);
        searchBox_.setBounds(b.removeFromTop(24));
        b.removeFromTop(6);
        auto catRow = b.removeFromTop(22);
        const int cw = std::max(44, (catRow.getWidth() - 15) / static_cast<int>(catBtns_.size()));
        for (auto& cb : catBtns_) {
            cb->setBounds(catRow.removeFromLeft(cw));
            catRow.removeFromLeft(3);
        }
        b.removeFromTop(6);
        listBox_.setBounds(b);
    }

private:
    static bool matchesCategory(const std::string& activeCat, const RackModuleTemplate& t)
    {
        if (activeCat == "All" || t.category == activeCat)
            return true;
        if (activeCat == "Oscillators" && (t.typeId.rfind("osc.", 0) == 0 || t.typeId.rfind("inst.", 0) == 0))
            return true;
        if (activeCat == "Filters" && t.typeId.rfind("flt.", 0) == 0)
            return true;
        if (activeCat == "Modulation" && t.typeId.rfind("mod.", 0) == 0)
            return true;
        if (activeCat == "Effects" && t.typeId.rfind("fx.", 0) == 0)
            return true;
        if (activeCat == "MIDI & Core" && (t.typeId.rfind("midi.", 0) == 0 || t.typeId.rfind("core.", 0) == 0 || t.typeId.rfind("util.", 0) == 0))
            return true;
        return false;
    }

    void refilter()
    {
        filtered_.clear();
        const auto q = searchBox_.getText().trim().toLowerCase().toStdString();
        for (const auto& t : RackCanvasRuntime::moduleCatalog()) {
            if (scope_ == 1 && !projectTypes_.contains(t.typeId)) continue;
            if (scope_ == 2 && !missingTypes_.contains(t.typeId)) continue;
            if (!matchesCategory(activeCat_, t)) continue;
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
        g.drawText(t->title, 16, 2, w - 118, h - 4, juce::Justification::centredLeft, true);
        g.setColour(juce::Colour(0xff8b9bb0));
        g.setFont(10.0f);
        g.drawText(juce::String(t->widthHp) + " HP | " + t->category, w - 104, 2, 96, h - 4, juce::Justification::centredRight, true);
    }

    void listBoxItemClicked(int row, const juce::MouseEvent&) override
    {
        if (row < 0 || row >= static_cast<int>(filtered_.size())) return;
        const auto tid = filtered_[static_cast<size_t>(row)]->typeId;
        auto cb = onPick_;
        if (auto* co = findParentComponentOfClass<juce::CallOutBox>())
            co->exitModalState(0);
        if (cb)
            juce::MessageManager::callAsync([cb, tid]() { cb(tid); });
    }

    std::function<void(const std::string&)> onPick_;
    std::function<void()> onCancel_;
    std::set<std::string> projectTypes_, missingTypes_;
    int scope_ = 0;
    std::string activeCat_{"All"};
    std::vector<const RackModuleTemplate*> filtered_;
    juce::Label titleLbl_{"", "Add Eurorack Module (Click to Insert)"};
    juce::TextButton closeBtn_{"Close"};
    juce::TextButton allBtn_{"All"}, projBtn_{"Project"}, missBtn_{"Missing"};
    juce::TextEditor searchBox_;
    juce::Slider sizeSlider_;
    std::vector<std::unique_ptr<juce::TextButton>> catBtns_;
    juce::ListBox listBox_;
};

class RackBrowserModalBackdrop final : public juce::Component {
public:
    RackBrowserModalBackdrop(std::unique_ptr<juce::Component> panel, std::function<void()> onDismiss)
        : panel_(std::move(panel)), onDismiss_(std::move(onDismiss))
    {
        if (panel_) addAndMakeVisible(*panel_);
        setWantsKeyboardFocus(true);
    }
    ~RackBrowserModalBackdrop() override { panel_.reset(); }

    void paint(juce::Graphics& g) override { g.fillAll(juce::Colour(0xb005090e)); }
    void resized() override
    {
        if (!panel_) return;
        const int pw = std::min(460, std::max(260, getWidth() - 40));
        const int ph = std::min(420, std::max(240, getHeight() - 40));
        panel_->setBounds((getWidth() - pw) / 2, (getHeight() - ph) / 2, pw, ph);
    }
    void mouseDown(const juce::MouseEvent& e) override
    {
        if (panel_ && !panel_->getBounds().contains(e.getPosition())) {
            if (onDismiss_) {
                auto fn = onDismiss_;
                juce::MessageManager::callAsync([fn]() { fn(); });
            }
        }
    }
    bool keyPressed(const juce::KeyPress& key) override
    {
        if (key == juce::KeyPress::escapeKey) {
            if (onDismiss_) {
                auto fn = onDismiss_;
                juce::MessageManager::callAsync([fn]() { fn(); });
            }
            return true;
        }
        return false;
    }

private:
    std::unique_ptr<juce::Component> panel_;
    std::function<void()> onDismiss_;
};

} // namespace

std::unique_ptr<juce::Component> RackCanvasRuntime::createModuleBrowserComponent(
    const model::RackCanvasState& state,
    std::function<void(const std::string& typeId)> onModuleChosen,
    std::function<void()> onCancel)
{
    auto panel = std::make_unique<RackModuleBrowserPanel>(state, std::move(onModuleChosen), onCancel);
    return std::make_unique<RackBrowserModalBackdrop>(std::move(panel), std::move(onCancel));
}

void RackCanvasRuntime::launchModuleBrowser(
    juce::Component* /*target*/,
    const juce::Rectangle<int>& anchorScreenBounds,
    const model::RackCanvasState& state,
    std::function<void(const std::string& typeId)> onModuleChosen)
{
    juce::Rectangle<int> safeArea = anchorScreenBounds;
    if (safeArea.isEmpty())
        safeArea = juce::Rectangle<int>(200, 160, 120, 28);
    if (const auto* disp = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay()) {
        const auto userArea = disp->userArea;
        if (!userArea.isEmpty())
            safeArea = safeArea.constrainedWithin(userArea);
    }
    auto comp = std::make_unique<RackModuleBrowserPanel>(state, std::move(onModuleChosen));
    // Launch as an independent temporary desktop popup (nullptr parent) so active OpenGL children are never polluted.
    juce::CallOutBox::launchAsynchronously(std::move(comp), safeArea, nullptr);
}

} // namespace plugit::runtime
