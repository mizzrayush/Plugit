#include "plugit/editor/DetachedPanelWindow.h"
#include "plugit/editor/PlugitLookAndFeel.h"
#include "plugit/editor/WindowScaleUtils.h"

namespace plugit::editor {

class DetachedPanelWindow::Content final : public juce::Component {
public:
    Content(runtime::PlugitAudioProcessor& processor, StudioPreferences& prefs, juce::DocumentWindow& win)
        : perform_(processor)
        , inspector_(processor, &prefs)
        , prefs_(prefs)
        , win_(win)
        , showInspector_(prefs.detachedPanelInspectorOpen)
    {
        addAndMakeVisible(perform_);
        addChildComponent(inspector_);
        perform_.onWidgetClicked = [this](uint64_t, uint64_t nid) {
            if (nid != 0)
                inspector_.inspectNode(nid);
        };

        stayOnTopBtn_.setClickingTogglesState(true);
        stayOnTopBtn_.onClick = [this]() { win_.setAlwaysOnTop(stayOnTopBtn_.getToggleState()); };
        addAndMakeVisible(stayOnTopBtn_);

        inspBtn_.setClickingTogglesState(true);
        inspBtn_.setToggleState(showInspector_, juce::dontSendNotification);
        inspBtn_.onClick = [this]() {
            showInspector_ = inspBtn_.getToggleState();
            prefs_.detachedPanelInspectorOpen = showInspector_;
            prefs_.save();
            resized();
        };
        addAndMakeVisible(inspBtn_);
    }

    void paint(juce::Graphics& g) override
    {
        g.fillAll(theme::live(ThemeToken::Background));
    }

    void resized() override
    {
        auto b = getLocalBounds();
        auto bar = b.removeFromTop(30).reduced(6, 3);
        inspBtn_.setBounds(bar.removeFromRight(84));
        bar.removeFromRight(6);
        stayOnTopBtn_.setBounds(bar.removeFromRight(96));
        inspector_.setVisible(showInspector_);
        if (showInspector_)
            inspector_.setBounds(b.removeFromRight(std::min(290, b.getWidth() / 2)));
        perform_.setBounds(b);
    }

    void inspectNode(uint64_t nid) { inspector_.inspectNode(nid); }
    void setReducedMotion(bool rm) { perform_.setReducedMotion(rm); }

private:
    runtime::ScenePerformComponent perform_;
    NodeInspectorComponent inspector_;
    StudioPreferences& prefs_;
    juce::DocumentWindow& win_;
    juce::ToggleButton stayOnTopBtn_{"Stay on Top"};
    juce::TextButton inspBtn_{"Inspector"};
    bool showInspector_ = false;
};

DetachedPanelWindow::DetachedPanelWindow(
    runtime::PlugitAudioProcessor& processor, StudioPreferences& prefs, std::function<void()> onClose)
    : juce::DocumentWindow("Plugit — Detached Front Panel", theme::live(ThemeToken::Background), juce::DocumentWindow::allButtons)
    , prefs_(prefs)
    , onClose_(std::move(onClose))
{
    setUsingNativeTitleBar(true);
    setResizable(true, true);
    setContentOwned(new Content(processor, prefs, *this), false);
    applyScaleAndMotion(prefs_.uiScale, prefs_.reducedMotion);
    if (prefs_.detachedPanelX >= 0 && prefs_.detachedPanelY >= 0) {
        setBounds(prefs_.detachedPanelX, prefs_.detachedPanelY,
                  std::max(420, prefs_.detachedPanelW), std::max(280, prefs_.detachedPanelH));
    } else {
        centreWithSize(std::max(420, prefs_.detachedPanelW), std::max(280, prefs_.detachedPanelH));
    }
    setVisible(true);
}

DetachedPanelWindow::~DetachedPanelWindow()
{
    prefs_.detachedPanelX = getX();
    prefs_.detachedPanelY = getY();
    prefs_.detachedPanelW = getWidth();
    prefs_.detachedPanelH = getHeight();
    prefs_.save();
}

void DetachedPanelWindow::closeButtonPressed()
{
    if (onClose_) onClose_();
}

void DetachedPanelWindow::inspectNode(uint64_t nodeId)
{
    if (auto* c = dynamic_cast<Content*>(getContentComponent()))
        c->inspectNode(nodeId);
}

void DetachedPanelWindow::resized()
{
    juce::DocumentWindow::resized();
    applyScaledDocumentWindowContent(*this, uiScale_);
}

void DetachedPanelWindow::applyScaleAndMotion(float scale, bool reducedMotion)
{
    uiScale_ = std::clamp(scale, 0.90f, 2.0f);
    applyScaledDocumentWindowContent(*this, uiScale_);
    if (auto* content = dynamic_cast<Content*>(getContentComponent()))
        content->setReducedMotion(reducedMotion);
}

} // namespace plugit::editor
