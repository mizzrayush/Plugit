#include "plugit/editor/LabDrawerComponent.h"
#include <algorithm>
#include <array>

namespace plugit::editor {

class LabDrawerComponent::MNodesLabLookAndFeel final : public juce::LookAndFeel_V4 {
public:
    void drawToggleButton(juce::Graphics& g, juce::ToggleButton& b, bool isHovered, bool) override
    {
        const auto r = b.getLocalBounds().toFloat();
        const float ringD = 14.0f;
        const float rx = r.getX() + 2.0f;
        const float ry = r.getCentreY() - ringD * 0.5f;
        const auto acc = theme::live(ThemeToken::MainAccent);
        const bool on = b.getToggleState();

        if (on) {
            g.setColour(acc.withAlpha(0.22f));
            g.fillEllipse(rx - 2.5f, ry - 2.5f, ringD + 5.0f, ringD + 5.0f);
            g.setColour(acc);
            g.drawEllipse(rx, ry, ringD, ringD, 1.8f);
            g.fillEllipse(rx + 4.0f, ry + 4.0f, ringD - 8.0f, ringD - 8.0f);
        } else {
            g.setColour(theme::live(ThemeToken::Borders).brighter(isHovered ? 0.35f : 0.08f));
            g.drawEllipse(rx, ry, ringD, ringD, 1.4f);
        }

        g.setFont(juce::FontOptions(11.5f));
        g.setColour(on ? theme::live(ThemeToken::InterfaceText) : theme::live(ThemeToken::SecondaryText));
        g.drawFittedText(b.getButtonText(),
                           juce::Rectangle<int>(static_cast<int>(rx + ringD + 8.0f), 0,
                                                std::max(10, b.getWidth() - static_cast<int>(ringD + 12.0f)), b.getHeight()),
                           juce::Justification::centredLeft, 1);
    }

    void drawLinearSlider(juce::Graphics& g, int x, int y, int w, int h,
                          float sliderPos, float, float, const juce::Slider::SliderStyle, juce::Slider&) override
    {
        const float cy = static_cast<float>(y) + static_cast<float>(h) * 0.5f;
        const float left = static_cast<float>(x) + 4.0f;
        const float right = static_cast<float>(x + w) - 4.0f;
        const float trackW = std::max(4.0f, right - left);
        const float clampedPos = std::clamp(sliderPos, left, right);
        const auto acc = theme::live(ThemeToken::MainAccent);

        g.setColour(theme::live(ThemeToken::NodeBody).darker(0.15f));
        g.fillRoundedRectangle(left, cy - 2.5f, trackW, 5.0f, 2.5f);

        g.setColour(acc.withAlpha(0.28f));
        g.fillRoundedRectangle(left, cy - 3.5f, clampedPos - left, 7.0f, 3.5f);
        g.setColour(acc);
        g.fillRoundedRectangle(left, cy - 2.0f, clampedPos - left, 4.0f, 2.0f);

        g.setColour(acc.withAlpha(0.32f));
        g.fillEllipse(clampedPos - 8.0f, cy - 8.0f, 16.0f, 16.0f);
        g.setColour(juce::Colours::white);
        g.fillEllipse(clampedPos - 5.0f, cy - 5.0f, 10.0f, 10.0f);
        g.setColour(acc);
        g.drawEllipse(clampedPos - 5.0f, cy - 5.0f, 10.0f, 10.0f, 1.5f);
    }

    void drawButtonBackground(juce::Graphics& g, juce::Button& b, const juce::Colour& bg, bool hovered, bool down) override
    {
        if (!b.getProperties().getWithDefault("labAccordion", false)) {
            LookAndFeel_V4::drawButtonBackground(g, b, bg, hovered, down);
            return;
        }
        const auto r = b.getLocalBounds().toFloat();
        if (hovered) {
            g.setColour(theme::live(ThemeToken::Surfaces).brighter(0.15f));
            g.fillRoundedRectangle(r, 4.0f);
        }
        g.setColour(theme::live(ThemeToken::Borders).withAlpha(0.65f));
        g.drawHorizontalLine(b.getHeight() - 1, 2.0f, static_cast<float>(b.getWidth() - 2));

        const bool expanded = static_cast<bool>(b.getProperties().getWithDefault("labExpanded", true));
        juce::Path chev;
        const float cx = static_cast<float>(b.getWidth() - 14);
        const float cy = r.getCentreY();
        if (expanded) {
            chev.addTriangle(cx - 4.0f, cy - 2.0f, cx + 4.0f, cy - 2.0f, cx, cy + 3.0f);
        } else {
            chev.addTriangle(cx - 2.0f, cy - 4.0f, cx - 2.0f, cy + 4.0f, cx + 3.0f, cy);
        }
        g.setColour(theme::live(ThemeToken::SecondaryText));
        g.fillPath(chev);
    }

    void drawButtonText(juce::Graphics& g, juce::TextButton& b, bool, bool) override
    {
        if (!b.getProperties().getWithDefault("labAccordion", false)) {
            LookAndFeel_V4::drawButtonText(g, b, false, false);
            return;
        }
        g.setFont(juce::FontOptions(11.5f, juce::Font::bold));
        g.setColour(theme::live(ThemeToken::InterfaceText));
        g.drawFittedText(b.getButtonText(), 6, 0, std::max(10, b.getWidth() - 26), b.getHeight(),
                           juce::Justification::centredLeft, 1);
    }
};

class LabDrawerComponent::CardsContent final : public juce::Component {
public:
    explicit CardsContent(LabDrawerComponent& o) : owner_(o) {}
    void paint(juce::Graphics& g) override
    {
        g.fillAll(theme::live(ThemeToken::Chrome));
    }

    int layoutAll(int availW)
    {
        const int w = std::max(196, availW);
        int y = 4;

        auto drawHeaderBtn = [&](juce::TextButton& hdr, bool expanded) {
            hdr.setBounds(6, y, w - 12, 24);
            y += 28;
            return expanded;
        };

        auto placeComboRow = [&](juce::Label& l, juce::ComboBox& c) {
            l.setBounds(8, y, 56, 23);
            c.setBounds(66, y, std::max(72, w - 74), 23);
            y += 28;
        };

        // 1. Recipe Card
        if (drawHeaderBtn(owner_.cardRecipeHdr_, owner_.recipeExpanded_)) {
            owner_.presetLbl_.setVisible(true);
            owner_.presetCombo_.setVisible(true);
            placeComboRow(owner_.presetLbl_, owner_.presetCombo_);

            const bool isInst = (owner_.mode_ == model::LabMode::Instrument);
            owner_.voicingLbl_.setVisible(isInst); owner_.voicingCombo_.setVisible(isInst);
            owner_.voicesLbl_.setVisible(isInst);  owner_.voicesCombo_.setVisible(isInst);
            owner_.glideLbl_.setVisible(isInst);   owner_.glideCombo_.setVisible(isInst);
            owner_.sourceLbl_.setVisible(isInst);  owner_.sourceCombo_.setVisible(isInst);

            if (isInst) {
                placeComboRow(owner_.voicingLbl_, owner_.voicingCombo_);
                placeComboRow(owner_.voicesLbl_, owner_.voicesCombo_);
                placeComboRow(owner_.glideLbl_, owner_.glideCombo_);
                placeComboRow(owner_.sourceLbl_, owner_.sourceCombo_);
            }

            owner_.tagsLbl_.setVisible(true);
            owner_.tagsLbl_.setBounds(8, y, w - 16, 18);
            y += 20;

            auto& activeChips = isInst ? owner_.instrTagButtons_ : owner_.fxTagButtons_;
            auto& inactiveChips = isInst ? owner_.fxTagButtons_ : owner_.instrTagButtons_;
            for (auto& b : inactiveChips) b->setVisible(false);

            const int cols = (w < 245) ? 2 : 3;
            const int chipW = std::max(54, (w - 16 - (cols - 1) * 4) / cols);
            int col = 0;
            for (size_t i = 0; i < activeChips.size(); ++i) {
                activeChips[i]->setVisible(true);
                activeChips[i]->setBounds(8 + col * (chipW + 4), y, chipW, 22);
                if (++col >= cols) { col = 0; y += 26; }
            }
            if (col > 0) y += 26;

            owner_.complexityLbl_.setVisible(true);
            owner_.complexityValLbl_.setVisible(true);
            owner_.complexitySlider_.setVisible(true);
            owner_.complexityLbl_.setBounds(8, y, (w - 16) / 2, 18);
            owner_.complexityValLbl_.setBounds(8 + (w - 16) / 2, y, (w - 16) / 2, 18);
            y += 19;
            owner_.complexitySlider_.setBounds(8, y, w - 16, 22);
            y += 28;
        } else {
            for (juce::Component* c : std::initializer_list<juce::Component*>{
                     &owner_.presetLbl_, &owner_.presetCombo_,
                     &owner_.voicingLbl_, &owner_.voicingCombo_,
                     &owner_.voicesLbl_, &owner_.voicesCombo_,
                     &owner_.glideLbl_, &owner_.glideCombo_,
                     &owner_.sourceLbl_, &owner_.sourceCombo_,
                     &owner_.tagsLbl_, &owner_.complexityLbl_, &owner_.complexityValLbl_, &owner_.complexitySlider_})
                c->setVisible(false);
            for (auto& b : owner_.instrTagButtons_) b->setVisible(false);
            for (auto& b : owner_.fxTagButtons_) b->setVisible(false);
        }

        // 2. Build Card (Ring toggles + 2-row non-overlapping Seed strip)
        if (drawHeaderBtn(owner_.cardBuildHdr_, owner_.buildExpanded_)) {
            for (juce::Component* c : std::initializer_list<juce::Component*>{
                     &owner_.createNewToggle_, &owner_.wrapFxToggle_, &owner_.replaceSubToggle_,
                     &owner_.seedLbl_, &owner_.seedEdit_, &owner_.diceBtn_, &owner_.varyBtn_, &owner_.abSeedBtn_,
                     &owner_.sanityBadgeLbl_})
                c->setVisible(true);

            owner_.createNewToggle_.setBounds(8, y, w - 16, 22); y += 24;
            owner_.wrapFxToggle_.setBounds(8, y, w - 16, 22); y += 24;
            owner_.replaceSubToggle_.setBounds(8, y, w - 16, 22); y += 26;

            owner_.seedLbl_.setBounds(8, y, 42, 24);
            owner_.seedEdit_.setBounds(52, y, std::max(60, w - 60), 24);
            y += 28;

            const int btnGap = 4;
            const int bw = std::max(46, (w - 16 - btnGap * 2) / 3);
            owner_.diceBtn_.setBounds(8, y, bw, 24);
            owner_.varyBtn_.setBounds(8 + bw + btnGap, y, bw, 24);
            owner_.abSeedBtn_.setBounds(8 + (bw + btnGap) * 2, y, std::max(40, w - 16 - (bw + btnGap) * 2), 24);
            y += 28;

            owner_.sanityBadgeLbl_.setBounds(8, y, w - 16, 20);
            y += 26;
        } else {
            for (juce::Component* c : std::initializer_list<juce::Component*>{
                     &owner_.createNewToggle_, &owner_.wrapFxToggle_, &owner_.replaceSubToggle_,
                     &owner_.seedLbl_, &owner_.seedEdit_, &owner_.diceBtn_, &owner_.varyBtn_, &owner_.abSeedBtn_,
                     &owner_.sanityBadgeLbl_})
                c->setVisible(false);
        }

        // 3. Front Panel Card
        if (drawHeaderBtn(owner_.cardPanelHdr_, owner_.panelExpanded_)) {
            for (juce::Component* c : std::initializer_list<juce::Component*>{
                     &owner_.generatePanelToggle_,
                     &owner_.creativityLbl_, &owner_.creativityValLbl_, &owner_.creativitySlider_,
                     &owner_.panelThemeLbl_, &owner_.themeCombo_, &owner_.regenPanelBtn_})
                c->setVisible(true);

            owner_.generatePanelToggle_.setBounds(8, y, w - 16, 22);
            y += 26;
            owner_.creativityLbl_.setBounds(8, y, (w - 16) / 2, 18);
            owner_.creativityValLbl_.setBounds(8 + (w - 16) / 2, y, (w - 16) / 2, 18);
            y += 19;
            owner_.creativitySlider_.setBounds(8, y, w - 16, 22);
            y += 28;
            placeComboRow(owner_.panelThemeLbl_, owner_.themeCombo_);
            owner_.regenPanelBtn_.setBounds(8, y, w - 16, 26);
            y += 34;
        } else {
            for (juce::Component* c : std::initializer_list<juce::Component*>{
                     &owner_.generatePanelToggle_,
                     &owner_.creativityLbl_, &owner_.creativityValLbl_, &owner_.creativitySlider_,
                     &owner_.panelThemeLbl_, &owner_.themeCombo_, &owner_.regenPanelBtn_})
                c->setVisible(false);
        }

        setSize(w, y + 6);
        return y + 6;
    }

private:
    LabDrawerComponent& owner_;
};

void LabDrawerComponent::initCardsViewport()
{
    labLnf_ = std::make_unique<MNodesLabLookAndFeel>();
    cardsContent_ = std::make_unique<CardsContent>(*this);
    viewport_.setScrollBarsShown(true, false);
    viewport_.setViewedComponent(cardsContent_.get(), false);
    viewport_.setTitle("Lab Options Cards");
    viewport_.setDescription("Scrollable synthesis and FX configuration options");
    addAndMakeVisible(viewport_);
}

void LabDrawerComponent::addCardChild(juce::Component& c)
{
    if (cardsContent_)
        cardsContent_->addAndMakeVisible(c);
}

void LabDrawerComponent::paint(juce::Graphics& g)
{
    const auto acc = theme::live(ThemeToken::MainAccent);
    const auto bg = theme::live(ThemeToken::Chrome);
    g.fillAll(bg);

    // MNodes PDF Constellation Node-Mesh Artwork Header
    const juce::Rectangle<float> hero(0.0f, 0.0f, static_cast<float>(getWidth()), 62.0f);
    juce::ColourGradient grad(acc.withAlpha(0.14f), 0.0f, 0.0f, bg, static_cast<float>(getWidth()), 62.0f, false);
    g.setGradientFill(grad);
    g.fillRect(hero);

    static constexpr std::array<juce::Point<float>, 5> kNodes = {{
        {14.0f, 16.0f}, {38.0f, 12.0f}, {58.0f, 28.0f}, {26.0f, 44.0f}, {52.0f, 50.0f}
    }};
    g.setColour(acc.withAlpha(0.32f));
    auto drawLink = [&](size_t a, size_t b) {
        juce::Path p;
        p.startNewSubPath(kNodes[a]);
        const float mx = (kNodes[a].x + kNodes[b].x) * 0.5f;
        p.cubicTo(mx, kNodes[a].y, mx, kNodes[b].y, kNodes[b].x, kNodes[b].y);
        g.strokePath(p, juce::PathStrokeType(1.3f));
    };
    drawLink(0, 1); drawLink(1, 2); drawLink(0, 3); drawLink(3, 4); drawLink(2, 4);
    for (size_t i = 0; i < kNodes.size(); ++i) {
        g.setColour(acc.withAlpha(0.24f));
        g.fillRoundedRectangle(kNodes[i].x - 5.0f, kNodes[i].y - 3.5f, 10.0f, 7.0f, 2.5f);
        g.setColour(acc.withAlpha(0.75f));
        g.drawRoundedRectangle(kNodes[i].x - 5.0f, kNodes[i].y - 3.5f, 10.0f, 7.0f, 2.5f, 1.0f);
    }

    g.setColour(theme::live(ThemeToken::Borders));
    g.drawHorizontalLine(62, 0.0f, static_cast<float>(getWidth()));
    g.drawVerticalLine(getWidth() - 1, 0.0f, static_cast<float>(getHeight()));

    const int footerTop = std::max(64, getHeight() - 78);
    g.setColour(theme::live(ThemeToken::Surfaces));
    g.fillRect(0, footerTop, getWidth() - 1, getHeight() - footerTop);
    g.setColour(theme::live(ThemeToken::Borders));
    g.drawHorizontalLine(footerTop, 0.0f, static_cast<float>(getWidth() - 1));
}

void LabDrawerComponent::resized()
{
    auto b = getLocalBounds();
    b.removeFromTop(62);
    const int heroW = std::max(40, getWidth() - 76);
    subtitleLbl_.setBounds(68, 6, heroW, 14);
    titleLbl_.setBounds(68, 22, heroW, 36);

    b.removeFromTop(6);
    auto typeRow = b.removeFromTop(24).reduced(8, 0);
    patchTypeLbl_.setBounds(typeRow.removeFromLeft(58));
    patchTypeCombo_.setBounds(typeRow);
    b.removeFromTop(6);

    auto footer = b.removeFromBottom(74).reduced(8, 4);
    targetCaptionLbl_.setBounds(footer.removeFromTop(28));
    footer.removeFromTop(4);
    generateBtn_.setBounds(footer.removeFromTop(32));

    viewport_.setBounds(b.reduced(4, 0));
    if (cardsContent_)
        static_cast<CardsContent*>(cardsContent_.get())->layoutAll(std::max(180, viewport_.getWidth() - 10));
}

bool LabDrawerComponent::hasOverlappingVisibleChildren() const noexcept
{
    auto checkList = [](const juce::Component& parent) {
        std::vector<juce::Rectangle<int>> visibleRects;
        for (int i = 0; i < parent.getNumChildComponents(); ++i) {
            const auto* ch = parent.getChildComponent(i);
            if (!ch || !ch->isVisible())
                continue;
            const auto r = ch->getBounds();
            if (r.isEmpty())
                return true;
            for (const auto& prev : visibleRects) {
                if (r.intersects(prev))
                    return true;
            }
            visibleRects.push_back(r);
        }
        return false;
    };
    if (checkList(*this))
        return true;
    if (cardsContent_ && checkList(*cardsContent_))
        return true;
    return false;
}

} // namespace plugit::editor
