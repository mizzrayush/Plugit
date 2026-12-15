#include "plugit/editor/WelcomeModalComponent.h"
#include "plugit/editor/LayoutMetrics.h"
#include "plugit/editor/PlugitLookAndFeel.h"
#include "plugit/editor/StudioAccessibility.h"

namespace plugit::editor {

namespace {

class TemplateThumbCard final : public juce::Component {
public:
    TemplateThumbCard(juce::String title, juce::String subtitle, uint32_t accent, bool missing,
                      std::function<void()> onClick, std::function<void()> onRightClick)
        : title_(std::move(title))
        , subtitle_(std::move(subtitle))
        , accent_(accent)
        , missing_(missing)
        , onClick_(std::move(onClick))
        , onRightClick_(std::move(onRightClick))
    {
        setMouseCursor(juce::MouseCursor::PointingHandCursor);
    }

    void mouseEnter(const juce::MouseEvent&) override { hovered_ = true; repaint(); }
    void mouseExit(const juce::MouseEvent&) override { hovered_ = false; repaint(); }
    void mouseUp(const juce::MouseEvent& e) override
    {
        if (e.mods.isRightButtonDown()) {
            if (onRightClick_) onRightClick_();
        } else if (getLocalBounds().contains(e.getPosition())) {
            if (onClick_) onClick_();
        }
    }

    void paint(juce::Graphics& g) override
    {
        const auto r = getLocalBounds().toFloat().reduced(1.0f);
        const juce::Colour acc(missing_ ? 0xfff43f5eu : accent_);
        g.setColour(hovered_ ? theme::live(ThemeToken::Hover) : theme::live(ThemeToken::NodeBody));
        g.fillRoundedRectangle(r, 7.0f);
        g.setColour(hovered_ ? acc : theme::live(ThemeToken::Borders));
        g.drawRoundedRectangle(r, 7.0f, hovered_ ? 1.4f : 1.0f);

        // Mini painted synthesizer/effect panel preview strip on the left
        const auto thumb = r.withWidth(46.0f).reduced(6.0f, 8.0f);
        g.setColour(theme::live(ThemeToken::Background));
        g.fillRoundedRectangle(thumb, 4.0f);
        g.setColour(acc.withAlpha(0.75f));
        g.drawEllipse(thumb.getCentreX() - 9.0f, thumb.getY() + 6.0f, 18.0f, 18.0f, 1.5f);
        g.drawLine(thumb.getCentreX(), thumb.getY() + 15.0f, thumb.getCentreX() + 5.0f, thumb.getY() + 10.0f, 1.5f);
        g.fillRect(thumb.getX() + 5.0f, thumb.getBottom() - 8.0f, thumb.getWidth() - 10.0f, 2.5f);

        const auto textArea = r.withTrimmedLeft(50.0f).reduced(4.0f, 8.0f);
        g.setColour(missing_ ? juce::Colour(0xfff43f5eu) : theme::live(ThemeToken::InterfaceText));
        g.setFont(juce::FontOptions(12.5f, juce::Font::bold));
        g.drawText(title_, textArea.withHeight(20.0f), juce::Justification::centredLeft, true);

        g.setColour(theme::live(ThemeToken::SecondaryText));
        g.setFont(10.5f);
        g.drawText(subtitle_, textArea.withTrimmedTop(22.0f), juce::Justification::topLeft, true);
    }

private:
    juce::String title_;
    juce::String subtitle_;
    uint32_t accent_;
    bool missing_ = false;
    bool hovered_ = false;
    std::function<void()> onClick_;
    std::function<void()> onRightClick_;
};

} // namespace

WelcomeModalComponent::WelcomeModalComponent(runtime::PlugitAudioProcessor& processor, StudioPreferences& prefs)
    : processor_(processor)
    , prefs_(prefs)
{
    auto setupTab = [this](juce::TextButton& b, HubTab t) {
        b.onClick = [this, t]() { activeTab_ = t; rebuildCards(); resized(); repaint(); };
        addAndMakeVisible(b);
    };
    setupTab(tabHomeBtn_, HubTab::Home);
    setupTab(tabTemplatesBtn_, HubTab::Templates);
    setupTab(tabRecentBtn_, HubTab::Recent);

    closeBtn_.onClick = [this]() { if (onDismiss) onDismiss(); };
    addAndMakeVisible(closeBtn_);

    performBtn_.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff0b5c73));
    performBtn_.setColour(juce::TextButton::textColourOffId, juce::Colours::white);
    performBtn_.onClick = [this]() { if (onOpenPerform) onOpenPerform(); };
    addAndMakeVisible(performBtn_);

    createBtn_.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff0e7490));
    createBtn_.setColour(juce::TextButton::textColourOffId, juce::Colours::white);
    createBtn_.onClick = [this]() { if (onOpenCreate) onOpenCreate(); };
    addAndMakeVisible(createBtn_);

    newBlankBtn_.setColour(juce::TextButton::buttonColourId, juce::Colour(theme::kBgElevated));
    newBlankBtn_.onClick = [this]() { showNewProjectWizard(); };
    addAndMakeVisible(newBlankBtn_);

    openFileBtn_.setColour(juce::TextButton::buttonColourId, juce::Colour(theme::kBgElevated));
    openFileBtn_.onClick = [this]() { if (onOpenFile) onOpenFile(); };
    addAndMakeVisible(openFileBtn_);

    learnBtn_.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff103d52));
    learnBtn_.setColour(juce::TextButton::textColourOffId, juce::Colour(theme::kAccentCyan));
    learnBtn_.onClick = [this]() { if (onOpenLearn) onOpenLearn(); };
    addAndMakeVisible(learnBtn_);

    skipToggle_.setToggleState(prefs_.skipWelcomeOnStartup, juce::dontSendNotification);
    skipToggle_.setColour(juce::ToggleButton::textColourId, juce::Colour(theme::kTextSecondary));
    skipToggle_.onClick = [this]() {
        prefs_.skipWelcomeOnStartup = skipToggle_.getToggleState();
        prefs_.save();
    };
    addAndMakeVisible(skipToggle_);

    clearRecentBtn_.setVisible(!prefs_.recentPatches.empty());
    clearRecentBtn_.onClick = [this]() {
        prefs_.clearRecentPatches();
        clearRecentBtn_.setVisible(false);
        rebuildCards();
        resized();
        repaint();
    };
    addAndMakeVisible(clearRecentBtn_);

    gridViewport_.setViewedComponent(&gridContent_, false);
    gridViewport_.setScrollBarsShown(true, false);
    addAndMakeVisible(gridViewport_);

    StudioAccessibility::configureButton(tabHomeBtn_, "Hub Home Tab", "Quick launch Perform and Create workspaces");
    StudioAccessibility::configureButton(tabTemplatesBtn_, "Hub Templates Tab", "Browse curated local factory templates");
    StudioAccessibility::configureButton(tabRecentBtn_, "Hub Recent Tab", "Reopen recent patches");
    StudioAccessibility::configureButton(closeBtn_, "Close Start Screen", "Dismiss the Plugit Hub modal");
    StudioAccessibility::configureButton(performBtn_, "Open Perform View", "Switch directly to interactive Front Panel Perform mode");
    StudioAccessibility::configureButton(createBtn_, "Open Create Canvas", "Open modular Patch Graph Canvas editor");
    StudioAccessibility::configureButton(newBlankBtn_, "New Blank Project", "Create a new empty project");
    StudioAccessibility::configureButton(openFileBtn_, "Open Patch File", "Open an existing .plugit file");
    StudioAccessibility::configureButton(learnBtn_, "Open 74 Interactive Lessons", "Launch guided curriculum dialog");
    StudioAccessibility::configureButton(clearRecentBtn_, "Clear Recent List", "Remove recent patch history entries");
    StudioAccessibility::configureControlMetadata(skipToggle_, "Skip Hub on Startup", "Start directly in workspace on future launches", true);
    StudioAccessibility::configureControlMetadata(gridViewport_, "Templates & Recent Projects Grid", "Select a template or recent project card to load", true);

    rebuildCards();
    setAlpha(0.0f);
    startTimerHz(60);
}

WelcomeModalComponent::~WelcomeModalComponent()
{
    stopTimer();
}

void WelcomeModalComponent::timerCallback()
{
    openAlpha_ = std::min(1.0f, openAlpha_ + 0.16f);
    setAlpha(openAlpha_);
    if (openAlpha_ >= 0.999f) {
        setAlpha(1.0f);
        stopTimer();
    }
}

std::string WelcomeModalComponent::resolveWizardPresetId(int menuId)
{
    const auto presets = model::PatchDocument::factoryPresets();
    auto hasPreset = [&](const char* id) -> bool {
        return std::any_of(presets.begin(), presets.end(),
                           [id](const auto& p) { return p.id == id; });
    };
    const char* desired = nullptr;
    switch (menuId) {
    case 1: desired = "init_poly_sub"; break;
    case 2: desired = "euclidean_acid"; break;
    case 3: desired = "stereo_shaper_fx"; break;
    case 4: desired = "hilbert_barberpole_fx"; break;
    case 5: desired = "turing_poly_markov"; break;
    default: break;
    }
    if (desired != nullptr && hasPreset(desired))
        return desired;
    if (menuId == 4 && hasPreset("chaos_drone"))
        return "chaos_drone";
    return presets.empty() ? std::string{} : presets.front().id;
}

void WelcomeModalComponent::showNewProjectWizard()
{
    juce::PopupMenu m;
    m.addSectionHeader("Create New Local Plugit Project");
    m.addItem(1, "Poly Subtractive Synth (Instrument)");
    m.addItem(2, "Sequenced Synth / Arp (Instrument)");
    m.addItem(3, "Stereo Effect Chain (Audio FX)");
    m.addItem(4, "Modulation / Spectral FX (Audio FX)");
    m.addItem(5, "Generative / MIDI Sequencer (MIDI FX)");
    m.addSeparator();
    m.addItem(6, "Empty Blank Project");

    juce::Component::SafePointer<WelcomeModalComponent> safeThis(this);
    m.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&newBlankBtn_), [safeThis](int r) {
        if (!safeThis || r == 0) return;
        if (r == 6) {
            if (safeThis->onNewBlankProject) safeThis->onNewBlankProject();
            return;
        }
        const std::string chosenId = resolveWizardPresetId(r);
        if (!chosenId.empty() && safeThis->onLoadPatch)
            safeThis->onLoadPatch(true, chosenId);
        else if (safeThis->onNewBlankProject)
            safeThis->onNewBlankProject();
    });
}

void WelcomeModalComponent::rebuildCards()
{
    auto styleTab = [this](juce::TextButton& b, HubTab t) {
        const bool on = (activeTab_ == t);
        b.setColour(juce::TextButton::buttonColourId, on ? juce::Colour(0xff103d52) : juce::Colour(theme::kBgCard));
        b.setColour(juce::TextButton::textColourOffId, on ? juce::Colour(theme::kAccentCyan) : juce::Colour(theme::kTextSecondary));
    };
    styleTab(tabHomeBtn_, HubTab::Home);
    styleTab(tabTemplatesBtn_, HubTab::Templates);
    styleTab(tabRecentBtn_, HubTab::Recent);

    cards_.clear();
    cardWidgets_.clear();
    gridContent_.removeAllChildren();

    static constexpr uint32_t kAccents[] = {0xff22d3ee, 0xff38bdf8, 0xff34d399, 0xfff59e0b, 0xffa78bfa, 0xfff472b6};
    size_t idx = 0;

    if (activeTab_ == HubTab::Home || activeTab_ == HubTab::Templates) {
        for (const auto& fp : model::PatchDocument::factoryPresets()) {
            cards_.push_back({true, false, fp.id, juce::String(fp.name),
                              juce::String(fp.category) + "  •  Plugit Template", kAccents[idx++ % 6]});
        }
    }
    if (activeTab_ == HubTab::Home || activeTab_ == HubTab::Recent) {
        for (const auto& r : prefs_.recentPatches) {
            if (activeTab_ == HubTab::Home && cards_.size() >= 12) break;
            if (cards_.size() >= 200) break;
            const bool missing = (!r.isFactory && !juce::File(r.idOrPath).existsAsFile());
            bool dup = false;
            for (const auto& existing : cards_) {
                if (existing.idOrPath == r.idOrPath) { dup = true; break; }
            }
            if (dup) continue;
            cards_.push_back({r.isFactory, missing, r.idOrPath, juce::String(r.name),
                              missing ? "MISSING  •  Right-click to Locate" : (juce::String(r.category) + "  •  Recent"),
                              kAccents[idx++ % 6]});
        }
    }

    for (const auto& card : cards_) {
        const bool isFac = card.isFactory;
        const bool isMiss = card.isMissing;
        const std::string target = card.idOrPath;
        auto w = std::make_unique<TemplateThumbCard>(
            card.title, card.subtitle, card.accent, isMiss,
            [this, isFac, isMiss, target]() {
                if (!isMiss && onLoadPatch) onLoadPatch(isFac, target);
            },
            [this, isFac, target]() {
                if (isFac) return;
                juce::PopupMenu m;
                m.addItem(1, "Show in Explorer");
                m.addItem(2, "Locate Moved File...");
                juce::Component::SafePointer<WelcomeModalComponent> safeThis(this);
                m.showMenuAsync(juce::PopupMenu::Options(), [safeThis, target](int res) {
                    if (!safeThis) return;
                    if (res == 1) juce::File(target).revealToUser();
                    else if (res == 2) {
                        safeThis->locateChooser_ = std::make_unique<juce::FileChooser>("Locate .plugit Project", StudioPreferences::userPresetsDir(), "*.plugit");
                        safeThis->locateChooser_->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                            [safeThis, target](const juce::FileChooser& fc) {
                                if (!safeThis) return;
                                const auto f = fc.getResult();
                                if (!f.existsAsFile()) return;
                                for (auto& rec : safeThis->prefs_.recentPatches) {
                                    if (rec.idOrPath == target) {
                                        rec.idOrPath = f.getFullPathName().toStdString();
                                        rec.name = f.getFileNameWithoutExtension().toStdString();
                                        break;
                                    }
                                }
                                safeThis->prefs_.save();
                                safeThis->rebuildCards();
                                safeThis->resized();
                            });
                    }
                });
            });
        gridContent_.addAndMakeVisible(*w);
        cardWidgets_.push_back(std::move(w));
    }
}

void WelcomeModalComponent::paint(juce::Graphics& g)
{
    g.fillAll(juce::Colour(0xc804070a));

    const auto d = dialogBounds_.toFloat();
    g.setColour(theme::live(ThemeToken::Surfaces));
    g.fillRoundedRectangle(d, 12.0f);
    g.setColour(theme::live(ThemeToken::Borders));
    g.drawRoundedRectangle(d, 12.0f, 1.2f);

    const float emblemX = d.getX() + 26.0f;
    const float emblemY = d.getY() + 16.0f;
    const float emblemSize = 28.0f;
    const float s = emblemSize / 512.0f;
    auto ep = [&](float px, float py) { return juce::Point<float>(emblemX + px * s, emblemY + py * s); };

    juce::Path squircle;
    squircle.startNewSubPath(ep(256.0f, 24.0f));
    squircle.lineTo(ep(320.0f, 24.0f));
    squircle.cubicTo(ep(438.0f, 24.0f), ep(488.0f, 74.0f), ep(488.0f, 192.0f));
    squircle.lineTo(ep(488.0f, 320.0f));
    squircle.cubicTo(ep(488.0f, 438.0f), ep(438.0f, 488.0f), ep(320.0f, 488.0f));
    squircle.lineTo(ep(192.0f, 488.0f));
    squircle.cubicTo(ep(74.0f, 488.0f), ep(24.0f, 438.0f), ep(24.0f, 320.0f));
    squircle.lineTo(ep(24.0f, 192.0f));
    squircle.cubicTo(ep(24.0f, 74.0f), ep(74.0f, 24.0f), ep(192.0f, 24.0f));
    squircle.closeSubPath();

    juce::ColourGradient squircleBg(juce::Colour(0xff121b25u), ep(256.0f, 24.0f),
                                    juce::Colour(0xff060909u), ep(256.0f, 488.0f), false);
    squircleBg.addColour(0.52, juce::Colour(0xff0c1219u));
    g.setGradientFill(squircleBg);
    g.fillPath(squircle);

    juce::ColourGradient squircleRim(juce::Colour(0x6622d3eeu), ep(256.0f, 24.0f),
                                     juce::Colour(0xb01c2937u), ep(256.0f, 488.0f), false);
    squircleRim.addColour(0.35, juce::Colour(0xe6293b4fu));
    g.setGradientFill(squircleRim);
    g.strokePath(squircle, juce::PathStrokeType(1.1f));

    juce::Path loopMark;
    loopMark.startNewSubPath(ep(168.0f, 368.0f));
    loopMark.lineTo(ep(168.0f, 156.0f));
    loopMark.cubicTo(ep(168.0f, 146.0f), ep(174.0f, 140.0f), ep(184.0f, 140.0f));
    loopMark.lineTo(ep(266.0f, 140.0f));
    loopMark.cubicTo(ep(316.0f, 140.0f), ep(348.0f, 172.0f), ep(348.0f, 214.0f));
    loopMark.cubicTo(ep(348.0f, 256.0f), ep(316.0f, 286.0f), ep(266.0f, 286.0f));
    loopMark.lineTo(ep(236.0f, 286.0f));
    g.setColour(juce::Colour(0xffe6edf3u));
    g.strokePath(loopMark, juce::PathStrokeType(38.0f * s, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    const float nr = 30.0f * s;
    const auto nc = ep(255.0f, 213.0f);
    juce::ColourGradient nodeGrad(juce::Colour(0xff67e8f9u), nc.x - nr, nc.y - nr,
                                  juce::Colour(0xff0ea5e9u), nc.x + nr, nc.y + nr, false);
    nodeGrad.addColour(0.48, juce::Colour(0xff22d3eeu));
    g.setGradientFill(nodeGrad);
    g.fillEllipse(nc.x - nr, nc.y - nr, nr * 2.0f, nr * 2.0f);

    g.setColour(theme::live(ThemeToken::InterfaceText));
    g.setFont(juce::FontOptions(19.0f, juce::Font::bold));
    g.drawText("Plugit", static_cast<int>(emblemX + 36.0f), static_cast<int>(emblemY + 1.0f), 84, 26, juce::Justification::centredLeft);

    if (activeTab_ == HubTab::Home) {
        auto drawHeroCard = [&g](juce::Rectangle<float> r, const char* title, const char* body, bool drawGraphIcon) {
            g.setColour(theme::live(ThemeToken::NodeBody));
            g.fillRoundedRectangle(r, 10.0f);
            g.setColour(theme::live(ThemeToken::Borders));
            g.drawRoundedRectangle(r, 10.0f, 1.0f);

            const auto iconRect = r.withHeight(48.0f).reduced(18.0f, 10.0f);
            g.setColour(theme::live(ThemeToken::MainAccent).withAlpha(0.85f));
            if (!drawGraphIcon) {
                const float cy = iconRect.getCentreY(), cx = r.getCentreX();
                g.drawLine(cx - 48.0f, cy, cx + 48.0f, cy, 1.8f);
                g.fillEllipse(cx - 24.0f, cy - 8.0f, 16.0f, 16.0f);
                g.drawEllipse(cx + 12.0f, cy - 11.0f, 22.0f, 22.0f, 1.8f);
            } else {
                const float cx = r.getCentreX(), cy = iconRect.getCentreY();
                g.drawRoundedRectangle(cx - 50.0f, cy - 12.0f, 26.0f, 20.0f, 3.0f, 1.5f);
                g.drawRoundedRectangle(cx - 12.0f, cy - 16.0f, 26.0f, 22.0f, 3.0f, 1.5f);
                g.drawRoundedRectangle(cx + 26.0f, cy - 8.0f, 26.0f, 20.0f, 3.0f, 1.5f);
                g.drawLine(cx - 24.0f, cy - 2.0f, cx - 12.0f, cy - 5.0f, 1.5f);
                g.drawLine(cx + 14.0f, cy - 5.0f, cx + 26.0f, cy + 2.0f, 1.5f);
            }

            g.setColour(theme::live(ThemeToken::InterfaceText));
            g.setFont(juce::FontOptions(16.0f, juce::Font::bold));
            g.drawText(title, r.withTop(r.getY() + 50.0f).withHeight(22.0f).reduced(16.0f, 0.0f), juce::Justification::centredLeft);

            g.setColour(theme::live(ThemeToken::SecondaryText));
            g.setFont(11.8f);
            g.drawFittedText(body, r.withTop(r.getY() + 74.0f).withHeight(36.0f).toNearestInt().reduced(16, 0),
                             juce::Justification::topLeft, 2);
        };

        drawHeroCard(performCardBounds_.toFloat(), "Perform",
                     "Play bundled Plugit instruments & FX from your local library.", false);
        drawHeroCard(createCardBounds_.toFloat(), "Create",
                     "Build node graphs, Scene Studio panels & export VST3/CLAP.", true);
    }

    g.setColour(theme::live(ThemeToken::SecondaryText));
    g.setFont(juce::FontOptions(11.5f, juce::Font::bold));
    const char* secHdr = (activeTab_ == HubTab::Templates) ? "LOCAL PLUGIT SHOWCASE TEMPLATES"
                       : (activeTab_ == HubTab::Recent ? "RECENT LOCAL PROJECTS (UP TO 200)" : "TEMPLATES & RECENT PROJECTS");
    const int hdrY = (sectionHeaderY_ > 0) ? sectionHeaderY_
                   : ((activeTab_ == HubTab::Home) ? (performCardBounds_.getBottom() + 48) : (dialogBounds_.getY() + 104));
    g.drawText(secHdr, dialogBounds_.getX() + 26, hdrY, std::max(200, dialogBounds_.getWidth() - 52), 20, juce::Justification::centredLeft);
}

void WelcomeModalComponent::resized()
{
    const int dw = std::clamp(getWidth() - 36, 480, 900);
    const int dh = std::clamp(getHeight() - 36, 400, 624);
    dialogBounds_ = getLocalBounds().withSizeKeepingCentre(dw, dh);

    closeBtn_.setBounds(dialogBounds_.getRight() - 36, dialogBounds_.getY() + 16, 22, 22);
    const int recW = std::min(78, std::max(56, dw / 8));
    const int tplW = std::min(126, std::max(84, dw / 5));
    const int homW = std::min(68, std::max(52, dw / 9));
    tabRecentBtn_.setBounds(closeBtn_.getX() - recW - 8, dialogBounds_.getY() + 16, recW, 24);
    tabTemplatesBtn_.setBounds(tabRecentBtn_.getX() - tplW - 6, dialogBounds_.getY() + 16, tplW, 24);
    tabHomeBtn_.setBounds(tabTemplatesBtn_.getX() - homW - 6, dialogBounds_.getY() + 16, homW, 24);

    auto inner = dialogBounds_.reduced(26, 18);
    inner.removeFromTop(40);

    const bool showHero = (activeTab_ == HubTab::Home);
    performBtn_.setVisible(showHero);
    createBtn_.setVisible(showHero);
    if (showHero) {
        auto cardsRow = inner.removeFromTop(144);
        const int cardW = (cardsRow.getWidth() - 16) / 2;
        performCardBounds_ = cardsRow.removeFromLeft(cardW);
        cardsRow.removeFromLeft(16);
        createCardBounds_ = cardsRow;
        performBtn_.setBounds(performCardBounds_.getX() + 16, performCardBounds_.getBottom() - 36, 136, 26);
        createBtn_.setBounds(createCardBounds_.getX() + 16, createCardBounds_.getBottom() - 36, 136, 26);
        inner.removeFromTop(8);
    } else {
        performCardBounds_ = {};
        createCardBounds_ = {};
    }

    auto actionRow = inner.removeFromTop(34);
    const int aw = actionRow.getWidth();
    const int wLearn = std::min(176, std::max(120, aw * 36 / 100));
    const int wOpen = std::min(130, std::max(90, aw * 27 / 100));
    const int wNew = std::min(144, std::max(100, aw * 30 / 100));
    learnBtn_.setBounds(actionRow.removeFromLeft(wLearn).reduced(0, 3));
    openFileBtn_.setBounds(actionRow.removeFromRight(wOpen).reduced(0, 3));
    actionRow.removeFromRight(std::min(8, actionRow.getWidth()));
    newBlankBtn_.setBounds(actionRow.removeFromRight(std::min(wNew, actionRow.getWidth())).reduced(0, 3));

    inner.removeFromTop(8);
    sectionHeaderY_ = inner.removeFromTop(22).getY();
    inner.removeFromTop(4);

    auto footer = inner.removeFromBottom(28);
    skipToggle_.setBounds(footer.removeFromRight(std::min(186, footer.getWidth() / 2)));
    clearRecentBtn_.setBounds(footer.removeFromLeft(std::min(118, footer.getWidth())));

    inner.removeFromBottom(6);
    gridViewport_.setBounds(inner);

    const int availW = std::max(200, gridViewport_.getWidth() - 14);
    const int cols = LayoutMetrics::computeGridColumns(availW, 200, 10);
    const int cellW = std::max(150, (availW - 10 * (cols - 1)) / cols);
    const int cellH = 62;
    int col = 0, row = 0;
    for (auto& cw : cardWidgets_) {
        cw->setBounds(col * (cellW + 10), row * (cellH + 10), cellW, cellH);
        if (++col >= cols) { col = 0; ++row; }
    }
    const int totalRows = (static_cast<int>(cardWidgets_.size()) + cols - 1) / cols;
    gridContent_.setSize(availW, std::max(gridViewport_.getHeight(), totalRows * (cellH + 10)));
}

} // namespace plugit::editor
