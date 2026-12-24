#include "plugit/editor/LabDrawerComponent.h"
#include <algorithm>
#include <array>

namespace plugit::editor {

class LabDrawerComponent::MNodesLabLookAndFeel final : public juce::LookAndFeel_V4 {
public:
    void drawToggleButton(juce::Graphics& g, juce::ToggleButton& b, bool isHovered, bool) override
    {
        const auto r = b.getLocalBounds().toFloat();
        const float ringD = 13.0f;
        const float rx = r.getX() + 2.0f;
        const float ry = r.getCentreY() - ringD * 0.5f;
        const auto acc = theme::live(ThemeToken::MainAccent);
        const bool on = b.getToggleState();

        if (on) {
            g.setColour(acc.withAlpha(0.22f));
            g.fillEllipse(rx - 2.0f, ry - 2.0f, ringD + 4.0f, ringD + 4.0f);
            g.setColour(acc);
            g.drawEllipse(rx, ry, ringD, ringD, 1.7f);
            g.fillEllipse(rx + 3.5f, ry + 3.5f, ringD - 7.0f, ringD - 7.0f);
        } else {
            g.setColour(theme::live(ThemeToken::Borders).brighter(isHovered ? 0.35f : 0.08f));
            g.drawEllipse(rx, ry, ringD, ringD, 1.3f);
        }

        g.setFont(juce::FontOptions(11.0f));
        g.setColour(on ? theme::live(ThemeToken::InterfaceText) : theme::live(ThemeToken::SecondaryText));
        g.drawFittedText(b.getButtonText(),
                           juce::Rectangle<int>(static_cast<int>(rx + ringD + 6.0f), 0,
                                                std::max(10, b.getWidth() - static_cast<int>(ringD + 8.0f)), b.getHeight()),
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
        if (expanded) chev.addTriangle(cx - 4.0f, cy - 2.0f, cx + 4.0f, cy - 2.0f, cx, cy + 3.0f);
        else chev.addTriangle(cx - 2.0f, cy - 4.0f, cx - 2.0f, cy + 4.0f, cx + 3.0f, cy);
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
    void paint(juce::Graphics& g) override { g.fillAll(theme::live(ThemeToken::Chrome)); }

    int layoutAll(int availW)
    {
        const int w = std::max(196, availW);
        int y = 4;

        auto show = [](juce::Component& c, bool v) { c.setVisible(v); };
        auto hdr = [&](juce::TextButton& b, bool expanded) {
            b.setBounds(6, y, w - 12, 24);
            y += 28;
            return expanded;
        };
        auto comboRow = [&](juce::Label& l, juce::ComboBox& c) {
            show(l, true); show(c, true);
            l.setBounds(8, y, 52, 22);
            c.setBounds(62, y, std::max(72, w - 70), 22);
            y += 26;
        };
        auto pairToggles = [&](juce::ToggleButton& a, juce::ToggleButton& b) {
            const int half = (w - 20) / 2;
            show(a, true); show(b, true);
            a.setBounds(8, y, half, 20);
            b.setBounds(8 + half + 4, y, std::max(60, w - 16 - half - 4), 20);
            y += 22;
        };

        const bool isFxOnly = (owner_.mode_ == model::LabMode::FxChain || owner_.mode_ == model::LabMode::Mastering);
        const bool isVoiceSynth = (owner_.mode_ == model::LabMode::Instrument
                                   || owner_.mode_ == model::LabMode::Granular
                                   || owner_.mode_ == model::LabMode::ZdfPhysical);

        // Hide everything first in Card 1 so mode switching leaves zero stale overlapping widgets
        for (juce::Component* c : std::initializer_list<juce::Component*>{
                 &owner_.presetLbl_, &owner_.presetCombo_, &owner_.presetNameEdit_, &owner_.savePresetBtn_, &owner_.deletePresetBtn_,
                 &owner_.archLbl_, &owner_.archCombo_, &owner_.voicingLbl_, &owner_.voicingCombo_,
                 &owner_.voicesLbl_, &owner_.voicesCombo_, &owner_.glideLbl_, &owner_.glideCombo_,
                 &owner_.sourceLbl_, &owner_.sourceCombo_, &owner_.layerLbl_, &owner_.layerCombo_,
                 &owner_.filterLbl_, &owner_.filterCombo_, &owner_.modLbl_, &owner_.modCombo_,
                 &owner_.velModToggle_, &owner_.keyTrackToggle_, &owner_.driftToggle_, &owner_.autoClockToggle_, &owner_.blendTagsToggle_,
                 &owner_.tagsLbl_, &owner_.fxStageLbl_, &owner_.fxStageCombo_, &owner_.fxStageAddBtn_, &owner_.fxStageClearBtn_, &owner_.fxStageSummaryLbl_,
                 &owner_.complexityLbl_, &owner_.complexityValLbl_, &owner_.complexitySlider_})
            show(*c, false);
        for (auto& b : owner_.instrTagButtons_) show(*b, false);
        for (auto& b : owner_.fxTagButtons_) show(*b, false);

        // 1. Recipe Card
        if (hdr(owner_.cardRecipeHdr_, owner_.recipeExpanded_)) {
            comboRow(owner_.presetLbl_, owner_.presetCombo_);
            const int actW = 36;
            show(owner_.presetNameEdit_, true); show(owner_.savePresetBtn_, true); show(owner_.deletePresetBtn_, true);
            owner_.presetNameEdit_.setBounds(8, y, std::max(72, w - 16 - actW * 2 - 8), 22);
            owner_.savePresetBtn_.setBounds(owner_.presetNameEdit_.getRight() + 4, y, actW, 22);
            owner_.deletePresetBtn_.setBounds(owner_.savePresetBtn_.getRight() + 4, y, actW, 22);
            y += 27;

            if (owner_.mode_ == model::LabMode::Instrument) {
                comboRow(owner_.archLbl_, owner_.archCombo_);
                comboRow(owner_.voicingLbl_, owner_.voicingCombo_);
                comboRow(owner_.glideLbl_, owner_.glideCombo_);
                comboRow(owner_.sourceLbl_, owner_.sourceCombo_);
                comboRow(owner_.layerLbl_, owner_.layerCombo_);
            }
            if (isVoiceSynth) {
                comboRow(owner_.voicesLbl_, owner_.voicesCombo_);
                comboRow(owner_.filterLbl_, owner_.filterCombo_);
                comboRow(owner_.modLbl_, owner_.modCombo_);
                pairToggles(owner_.velModToggle_, owner_.keyTrackToggle_);
                pairToggles(owner_.driftToggle_, owner_.blendTagsToggle_);
            }
            if (!isFxOnly) {
                show(owner_.autoClockToggle_, true);
                owner_.autoClockToggle_.setBounds(8, y, w - 16, 20);
                y += 23;
            }

            show(owner_.tagsLbl_, true);
            owner_.tagsLbl_.setBounds(8, y, w - 16, 18);
            y += 19;

            auto& activeChips = isFxOnly ? owner_.fxTagButtons_ : owner_.instrTagButtons_;
            const int cols = (w < 245) ? 2 : 3;
            const int chipW = std::max(52, (w - 16 - (cols - 1) * 4) / cols);
            int col = 0;
            for (size_t i = 0; i < activeChips.size(); ++i) {
                activeChips[i]->setVisible(true);
                activeChips[i]->setBounds(8 + col * (chipW + 4), y, chipW, 21);
                if (++col >= cols) { col = 0; y += 24; }
            }
            if (col > 0) y += 24;

            // Ordered FX Slot builder
            show(owner_.fxStageLbl_, true); show(owner_.fxStageCombo_, true);
            show(owner_.fxStageAddBtn_, true); show(owner_.fxStageClearBtn_, true); show(owner_.fxStageSummaryLbl_, true);
            owner_.fxStageLbl_.setBounds(8, y, 44, 22);
            const int smallBtnW = 28;
            const int comboW = std::max(60, w - 16 - 46 - smallBtnW * 2 - 8);
            owner_.fxStageCombo_.setBounds(54, y, comboW, 22);
            owner_.fxStageAddBtn_.setBounds(owner_.fxStageCombo_.getRight() + 4, y, smallBtnW, 22);
            owner_.fxStageClearBtn_.setBounds(owner_.fxStageAddBtn_.getRight() + 4, y, smallBtnW, 22);
            y += 24;
            owner_.fxStageSummaryLbl_.setBounds(8, y, w - 16, 16);
            y += 18;

            show(owner_.complexityLbl_, true); show(owner_.complexityValLbl_, true); show(owner_.complexitySlider_, true);
            owner_.complexityLbl_.setBounds(8, y, (w - 16) / 2, 17);
            owner_.complexityValLbl_.setBounds(8 + (w - 16) / 2, y, (w - 16) / 2, 17);
            y += 18;
            owner_.complexitySlider_.setBounds(8, y, w - 16, 22);
            y += 26;
        }

        // 2. Section Locks & Re-roll Card
        const std::array<std::pair<juce::ToggleButton*, juce::TextButton*>, 6> kLockRows = {{
            {&owner_.lockOscBtn_,   &owner_.rerollOscBtn_},
            {&owner_.lockFltBtn_,   &owner_.rerollFltBtn_},
            {&owner_.lockEnvBtn_,   &owner_.rerollEnvBtn_},
            {&owner_.lockModBtn_,   &owner_.rerollModBtn_},
            {&owner_.lockFxBtn_,    &owner_.rerollFxBtn_},
            {&owner_.lockPanelBtn_, &owner_.rerollPanelBtn_},
        }};
        if (hdr(owner_.cardLocksHdr_, owner_.locksExpanded_)) {
            const int lockW = (w - 20) / 2;
            for (const auto& [lk, rr] : kLockRows) {
                show(*lk, true); show(*rr, true);
                lk->setBounds(8, y, lockW, 22);
                rr->setBounds(8 + lockW + 4, y, std::max(60, w - 16 - lockW - 4), 22);
                y += 25;
            }
            y += 3;
        } else {
            for (const auto& [lk, rr] : kLockRows) { show(*lk, false); show(*rr, false); }
        }

        // 3. Build, History & Breeding Card
        if (hdr(owner_.cardBuildHdr_, owner_.buildExpanded_)) {
            for (juce::Component* c : std::initializer_list<juce::Component*>{
                     &owner_.createNewToggle_, &owner_.wrapFxToggle_, &owner_.replaceSubToggle_,
                     &owner_.seedLbl_, &owner_.seedEdit_, &owner_.diceBtn_, &owner_.varyBtn_, &owner_.abSeedBtn_,
                     &owner_.historyLbl_, &owner_.historyCombo_, &owner_.favSeedBtn_, &owner_.breedBtn_,
                     &owner_.sanityBadgeLbl_})
                show(*c, true);

            owner_.createNewToggle_.setBounds(8, y, w - 16, 20); y += 22;
            owner_.wrapFxToggle_.setBounds(8, y, w - 16, 20); y += 22;
            owner_.replaceSubToggle_.setBounds(8, y, w - 16, 20); y += 24;

            owner_.seedLbl_.setBounds(8, y, 42, 22);
            owner_.seedEdit_.setBounds(52, y, std::max(60, w - 60), 22);
            y += 26;

            const int btnGap = 4;
            const int bw = std::max(46, (w - 16 - btnGap * 2) / 3);
            owner_.diceBtn_.setBounds(8, y, bw, 22);
            owner_.varyBtn_.setBounds(8 + bw + btnGap, y, bw, 22);
            owner_.abSeedBtn_.setBounds(8 + (bw + btnGap) * 2, y, std::max(40, w - 16 - (bw + btnGap) * 2), 22);
            y += 26;

            comboRow(owner_.historyLbl_, owner_.historyCombo_);
            const int hw = (w - 20) / 2;
            owner_.favSeedBtn_.setBounds(8, y, hw, 22);
            owner_.breedBtn_.setBounds(8 + hw + 4, y, std::max(60, w - 16 - hw - 4), 22);
            y += 26;

            owner_.sanityBadgeLbl_.setBounds(8, y, w - 16, 18);
            y += 22;
        } else {
            for (juce::Component* c : std::initializer_list<juce::Component*>{
                     &owner_.createNewToggle_, &owner_.wrapFxToggle_, &owner_.replaceSubToggle_,
                     &owner_.seedLbl_, &owner_.seedEdit_, &owner_.diceBtn_, &owner_.varyBtn_, &owner_.abSeedBtn_,
                     &owner_.historyLbl_, &owner_.historyCombo_, &owner_.favSeedBtn_, &owner_.breedBtn_,
                     &owner_.sanityBadgeLbl_})
                show(*c, false);
        }

        // 4. Front Panel Card
        if (hdr(owner_.cardPanelHdr_, owner_.panelExpanded_)) {
            for (juce::Component* c : std::initializer_list<juce::Component*>{
                     &owner_.generatePanelToggle_, &owner_.useWebViewToggle_,
                     &owner_.creativityLbl_, &owner_.creativityValLbl_, &owner_.creativitySlider_,
                     &owner_.panelThemeLbl_, &owner_.themeCombo_,
                     &owner_.panelSkinLbl_, &owner_.panelSkinCombo_,
                     &owner_.panelLayoutLbl_, &owner_.panelLayoutCombo_,
                     &owner_.regenPanelBtn_})
                show(*c, true);

            owner_.generatePanelToggle_.setBounds(8, y, w - 16, 20); y += 22;
            owner_.useWebViewToggle_.setBounds(8, y, w - 16, 20); y += 24;
            owner_.creativityLbl_.setBounds(8, y, (w - 16) / 2, 17);
            owner_.creativityValLbl_.setBounds(8 + (w - 16) / 2, y, (w - 16) / 2, 17);
            y += 18;
            owner_.creativitySlider_.setBounds(8, y, w - 16, 22);
            y += 26;
            comboRow(owner_.panelThemeLbl_, owner_.themeCombo_);
            comboRow(owner_.panelSkinLbl_, owner_.panelSkinCombo_);
            comboRow(owner_.panelLayoutLbl_, owner_.panelLayoutCombo_);
            owner_.regenPanelBtn_.setBounds(8, y, w - 16, 26);
            y += 32;
        } else {
            for (juce::Component* c : std::initializer_list<juce::Component*>{
                     &owner_.generatePanelToggle_, &owner_.useWebViewToggle_,
                     &owner_.creativityLbl_, &owner_.creativityValLbl_, &owner_.creativitySlider_,
                     &owner_.panelThemeLbl_, &owner_.themeCombo_,
                     &owner_.panelSkinLbl_, &owner_.panelSkinCombo_,
                     &owner_.panelLayoutLbl_, &owner_.panelLayoutCombo_,
                     &owner_.regenPanelBtn_})
                show(*c, false);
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
    viewport_.setDescription("Scrollable synthesis, locks, history and panel options");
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
    for (const auto& pt : kNodes) {
        g.setColour(acc.withAlpha(0.24f));
        g.fillRoundedRectangle(pt.x - 5.0f, pt.y - 3.5f, 10.0f, 7.0f, 2.5f);
        g.setColour(acc.withAlpha(0.75f));
        g.drawRoundedRectangle(pt.x - 5.0f, pt.y - 3.5f, 10.0f, 7.0f, 2.5f, 1.0f);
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
    patchTypeLbl_.setBounds(typeRow.removeFromLeft(44));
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
