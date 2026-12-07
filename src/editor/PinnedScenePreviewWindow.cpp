#include "plugit/editor/PinnedScenePreviewWindow.h"
#include "plugit/editor/PlugitLookAndFeel.h"
#include "plugit/editor/WindowScaleUtils.h"
#include "plugit/runtime/LiveScene2DRenderer.h"
#include "plugit/runtime/LiveSceneRuntime.h"
#include <algorithm>
#include <string>

namespace plugit::editor {

class PinnedScenePreviewWindow::Content final : public juce::Component,
                                                private juce::Timer {
public:
    Content(PinnedScenePreviewWindow& owner, runtime::PlugitAudioProcessor& processor, uint64_t sceneNodeId)
        : owner_(owner)
        , processor_(processor)
        , sceneNodeId_(sceneNodeId)
    {
        setWantsKeyboardFocus(true);

        auto configureBtn = [this](juce::TextButton& btn, bool isToggle) {
            btn.setClickingTogglesState(isToggle);
            btn.setColour(juce::TextButton::buttonColourId, juce::Colour(theme::kBgCard));
            btn.setColour(juce::TextButton::buttonOnColourId, juce::Colour(0xff0f4d63));
            btn.setColour(juce::TextButton::textColourOffId, juce::Colour(theme::kTextSecondary));
            btn.setColour(juce::TextButton::textColourOnId, juce::Colour(theme::kAccentCyan));
            addAndMakeVisible(btn);
        };

        configureBtn(pinTopBtn_, true);
        configureBtn(showZonesBtn_, true);
        configureBtn(editZonesBtn_, true);
        configureBtn(editObjectsBtn_, true);
        configureBtn(resetBtn_, false);
        configureBtn(copyScriptBtn_, false);

        pinTopBtn_.setToggleState(true, juce::dontSendNotification);
        showZonesBtn_.setToggleState(processor_.liveSceneRuntime().showZones(), juce::dontSendNotification);
        editZonesBtn_.setToggleState(processor_.liveSceneRuntime().editZonesMode(), juce::dontSendNotification);
        editObjectsBtn_.setToggleState(processor_.liveSceneRuntime().editObjectsMode(), juce::dontSendNotification);

        pinTopBtn_.onClick = [this]() {
            owner_.setAlwaysOnTop(pinTopBtn_.getToggleState());
        };
        showZonesBtn_.onClick = [this]() {
            processor_.liveSceneRuntime().setShowZones(showZonesBtn_.getToggleState());
            repaint();
        };
        editZonesBtn_.onClick = [this]() {
            const bool en = editZonesBtn_.getToggleState();
            processor_.liveSceneRuntime().setEditZonesMode(en);
            if (en) {
                showZonesBtn_.setToggleState(true, juce::dontSendNotification);
                processor_.liveSceneRuntime().setShowZones(true);
                editObjectsBtn_.setToggleState(false, juce::dontSendNotification);
                processor_.liveSceneRuntime().setEditObjectsMode(false);
            }
            repaint();
        };
        editObjectsBtn_.onClick = [this]() {
            const bool en = editObjectsBtn_.getToggleState();
            processor_.liveSceneRuntime().setEditObjectsMode(en);
            if (en) {
                editZonesBtn_.setToggleState(false, juce::dontSendNotification);
                processor_.liveSceneRuntime().setEditZonesMode(false);
            }
            repaint();
        };
        resetBtn_.onClick = [this]() {
            processor_.liveSceneRuntime().resetSimulation(processor_);
            statusFlashMsg_ = "Reset";
            statusFlashTicks_ = 45;
            repaint();
        };
        copyScriptBtn_.onClick = [this]() {
            std::string scriptText;
            {
                std::lock_guard<std::mutex> lock(processor_.modelMutex());
                uint64_t targetId = sceneNodeId_;
                if (targetId == 0)
                    targetId = processor_.liveSceneRuntime().primarySceneNodeId();
                scriptText = runtime::LiveScene2DRenderer::copySubtreeAsScript(
                    processor_.patchDocument(), targetId);
            }
            if (!scriptText.empty()) {
                juce::SystemClipboard::copyTextToClipboard(juce::String(scriptText));
                statusFlashMsg_ = "Copied JS!";
                statusFlashTicks_ = 60;
                repaint();
            }
        };

        startTimerHz(30);
    }

    ~Content() override
    {
        stopTimer();
    }

    void setSceneNodeId(uint64_t id) noexcept
    {
        sceneNodeId_ = id;
        repaint();
    }

    void resized() override
    {
        auto bar = getLocalBounds().removeFromTop(kToolbarHeight).reduced(6, 4);
        const int gap = 4;
        pinTopBtn_.setBounds(bar.removeFromLeft(74));
        bar.removeFromLeft(gap);
        showZonesBtn_.setBounds(bar.removeFromLeft(62));
        bar.removeFromLeft(gap);
        editZonesBtn_.setBounds(bar.removeFromLeft(78));
        bar.removeFromLeft(gap);
        editObjectsBtn_.setBounds(bar.removeFromLeft(64));
        bar.removeFromLeft(gap);
        resetBtn_.setBounds(bar.removeFromLeft(52));
        bar.removeFromLeft(gap);
        copyScriptBtn_.setBounds(bar.removeFromLeft(68));
    }

    void paint(juce::Graphics& g) override
    {
        g.fillAll(juce::Colour(0xff070b10));

        const auto hdr = getLocalBounds().removeFromTop(kToolbarHeight).toFloat();
        g.setColour(juce::Colour(0xff0e1620));
        g.fillRect(hdr);
        g.setColour(juce::Colour(0xff1e293b));
        g.drawHorizontalLine(kToolbarHeight - 1, 0.0f, static_cast<float>(getWidth()));

        const auto vp = viewportBounds();
        if (vp.getWidth() > 2.0f && vp.getHeight() > 2.0f) {
            const auto& live = processor_.liveSceneRuntime();
            const juce::Image* imgPtr = nullptr;
            if (sceneNodeId_ != 0) {
                const auto& byId = live.getSceneImage(sceneNodeId_);
                if (byId.isValid())
                    imgPtr = &byId;
            }
            if (imgPtr == nullptr && live.getPrimarySceneImage().isValid())
                imgPtr = &live.getPrimarySceneImage();

            if (imgPtr != nullptr) {
                g.drawImage(*imgPtr, vp, juce::RectanglePlacement::stretchToFit, false);
            } else {
                g.setColour(juce::Colour(theme::kTextSecondary));
                g.setFont(12.5f);
                g.drawText("Connect 2D/3D objects or a Scene shader to preview live output",
                           vp.reduced(16.0f), juce::Justification::centred);
            }

            const auto diag = live.lastDiagnostic();
            if (!diag.empty()) {
                const auto diagBar = juce::Rectangle<float>(
                    vp.getX() + 10.0f, vp.getBottom() - 26.0f, vp.getWidth() - 20.0f, 20.0f);
                g.setColour(juce::Colour(0xdc3b1114));
                g.fillRoundedRectangle(diagBar, 4.0f);
                g.setColour(juce::Colour(0xfff87171));
                g.drawRoundedRectangle(diagBar, 4.0f, 1.0f);
                g.setColour(juce::Colours::white);
                g.setFont(11.0f);
                g.drawText(juce::String(diag), diagBar.reduced(6.0f, 0.0f),
                           juce::Justification::centredLeft, true);
            }
        }

        // Right-aligned live FPS / Copy feedback badge inside toolbar without overlapping buttons
        const int rightEdge = getWidth() - 8;
        const int leftAvail = std::max(copyScriptBtn_.getRight() + 8, rightEdge - 92);
        if (rightEdge > leftAvail + 24) {
            const juce::Rectangle<float> badge(
                static_cast<float>(leftAvail), 6.0f,
                static_cast<float>(rightEdge - leftAvail), static_cast<float>(kToolbarHeight - 12));
            const juce::String txt = statusFlashTicks_ > 0
                ? juce::String(statusFlashMsg_)
                : (activeHz_ >= 60 ? "60 Hz LIVE" : "30 Hz LIVE");
            g.setColour(juce::Colour(statusFlashTicks_ > 0 ? 0xff114b3c : 0xff111c28));
            g.fillRoundedRectangle(badge, 4.0f);
            g.setColour(juce::Colour(statusFlashTicks_ > 0 ? 0xff34d399 : 0xff38bdf8));
            g.setFont(juce::FontOptions(10.5f, juce::Font::bold));
            g.drawText(txt, badge, juce::Justification::centred);
        }
    }

    void mouseMove(const juce::MouseEvent& e) override
    {
        const auto vp = viewportBounds();
        if (vp.contains(e.position)) {
            if (processor_.liveSceneRuntime().handleMouseMove(processor_, e.position, vp))
                repaint();
        }
    }

    void mouseDown(const juce::MouseEvent& e) override
    {
        const auto vp = viewportBounds();
        if (vp.contains(e.position)) {
            grabKeyboardFocus();
            if (processor_.liveSceneRuntime().handleMouseDown(
                    processor_, e.position, vp,
                    e.mods.isRightButtonDown(), e.mods.isShiftDown()))
            {
                repaint();
            }
        }
    }

    void mouseDrag(const juce::MouseEvent& e) override
    {
        const auto vp = viewportBounds();
        if (processor_.liveSceneRuntime().handleMouseDrag(processor_, e.position, vp, e.mods.isShiftDown()))
            repaint();
    }

    void mouseUp(const juce::MouseEvent&) override
    {
        processor_.liveSceneRuntime().handleMouseUp(processor_, false);
        repaint();
    }

    void mouseDoubleClick(const juce::MouseEvent& e) override
    {
        const auto vp = viewportBounds();
        if (vp.contains(e.position)
            && processor_.liveSceneRuntime().handleMouseDoubleClick(processor_, e.position, vp))
        {
            repaint();
        }
    }

    void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override
    {
        const auto vp = viewportBounds();
        if (vp.contains(e.position)
            && processor_.liveSceneRuntime().handleMouseWheel(
                processor_, e.position, vp, wheel.deltaY, e.mods.isShiftDown()))
        {
            repaint();
            return;
        }
        Component::mouseWheelMove(e, wheel);
    }

    bool keyPressed(const juce::KeyPress& key) override
    {
        if (key == juce::KeyPress::escapeKey) {
            processor_.liveSceneRuntime().handleMouseUp(processor_, true);
            processor_.liveSceneRuntime().handleKeyEvent(processor_, 27, true);
            return true;
        }
        int code = key.getKeyCode();
        if (key == juce::KeyPress::leftKey) code = 37;
        else if (key == juce::KeyPress::upKey) code = 38;
        else if (key == juce::KeyPress::rightKey) code = 39;
        else if (key == juce::KeyPress::downKey) code = 40;
        else if (code >= 'a' && code <= 'z') code = code - 'a' + 'A';
        if (code >= 0 && code < 256)
            return processor_.liveSceneRuntime().handleKeyEvent(processor_, code, true);
        return false;
    }

    bool keyStateChanged(bool) override
    {
        const int watchedKeys[] = { 'W', 'A', 'S', 'D', 'Q', 'E', 'R', ' ',
                                    juce::KeyPress::leftKey, juce::KeyPress::upKey,
                                    juce::KeyPress::rightKey, juce::KeyPress::downKey };
        const int mappedCodes[] = { 'W', 'A', 'S', 'D', 'Q', 'E', 'R', 32, 37, 38, 39, 40 };
        for (size_t i = 0; i < std::size(watchedKeys); ++i) {
            processor_.liveSceneRuntime().handleKeyEvent(
                processor_, mappedCodes[i], juce::KeyPress::isKeyCurrentlyDown(watchedKeys[i]));
        }
        return true;
    }

private:
    static constexpr int kToolbarHeight = 36;

    [[nodiscard]] juce::Rectangle<float> viewportBounds() const noexcept
    {
        return getLocalBounds().toFloat().withTrimmedTop(static_cast<float>(kToolbarHeight));
    }

    void timerCallback() override
    {
        if (statusFlashTicks_ > 0)
            --statusFlashTicks_;

        const auto vp = viewportBounds();
        if (isShowing() && vp.getWidth() > 2.0f && vp.getHeight() > 2.0f) {
            core::VisualTelemetryFrame tele{};
            processor_.readVisualTelemetry(tele);
            auto& live = processor_.liveSceneRuntime();
            live.setPausedWhenHidden(false);
            live.tickAndRender(
                processor_, tele,
                std::max(160, static_cast<int>(vp.getWidth())),
                std::max(120, static_cast<int>(vp.getHeight())),
                dtSec_);

            const int desiredHz = live.wants60Fps() ? 60 : 30;
            if (desiredHz != activeHz_) {
                activeHz_ = desiredHz;
                dtSec_ = 1.0f / static_cast<float>(desiredHz);
                startTimerHz(desiredHz);
            }
        }

        // Sync button toggles if changed via Canvas context menu
        showZonesBtn_.setToggleState(processor_.liveSceneRuntime().showZones(), juce::dontSendNotification);
        editZonesBtn_.setToggleState(processor_.liveSceneRuntime().editZonesMode(), juce::dontSendNotification);
        editObjectsBtn_.setToggleState(processor_.liveSceneRuntime().editObjectsMode(), juce::dontSendNotification);
        repaint();
    }

    PinnedScenePreviewWindow& owner_;
    runtime::PlugitAudioProcessor& processor_;
    uint64_t sceneNodeId_ = 0;
    int activeHz_ = 30;
    float dtSec_ = 1.0f / 30.0f;
    std::string statusFlashMsg_;
    int statusFlashTicks_ = 0;

    juce::TextButton pinTopBtn_{"Pin Top"};
    juce::TextButton showZonesBtn_{"Zones"};
    juce::TextButton editZonesBtn_{"Edit Zones"};
    juce::TextButton editObjectsBtn_{"Edit 3D"};
    juce::TextButton resetBtn_{"Reset"};
    juce::TextButton copyScriptBtn_{"Copy JS"};
};

PinnedScenePreviewWindow::PinnedScenePreviewWindow(
    runtime::PlugitAudioProcessor& processor,
    uint64_t sceneNodeId,
    std::function<void()> onClose)
    : juce::DocumentWindow(
          "Plugit Live Scene Preview",
          juce::Colour(0xff0b1118),
          juce::DocumentWindow::allButtons)
    , sceneNodeId_(sceneNodeId)
    , onClose_(std::move(onClose))
{
    setUsingNativeTitleBar(true);
    setResizable(true, true);
    setResizeLimits(360, 260, 2560, 1440);
    setContentOwned(new Content(*this, processor, sceneNodeId), false);
    setAlwaysOnTop(true);
    centreWithSize(680, 440);
    setVisible(true);
}

PinnedScenePreviewWindow::~PinnedScenePreviewWindow()
{
    clearContentComponent();
}

void PinnedScenePreviewWindow::closeButtonPressed()
{
    setVisible(false);
    if (onClose_)
        onClose_();
}

void PinnedScenePreviewWindow::resized()
{
    juce::DocumentWindow::resized();
    applyScaledDocumentWindowContent(*this, uiScale_);
}

void PinnedScenePreviewWindow::applyScale(float scale)
{
    uiScale_ = std::clamp(scale, 0.90f, 2.0f);
    applyScaledDocumentWindowContent(*this, uiScale_);
}

void PinnedScenePreviewWindow::setSceneNodeId(uint64_t sceneNodeId) noexcept
{
    sceneNodeId_ = sceneNodeId;
    if (auto* c = dynamic_cast<Content*>(getContentComponent()))
        c->setSceneNodeId(sceneNodeId);
}

} // namespace plugit::editor
