#include "plugit_sdk/PlugitNodeUiSdk.h"
#include <algorithm>
#include <cmath>

// Reference native JUCE UI example for sdk/examples/CustomSaturatorNode.cpp.
// Links into any Plugit patch or Direct Export containing "com.plugit.examples.saturator"
// and mounts automatically inside a SceneWidgetKind::CustomNativeView slot.
namespace plugit::examples {

class CustomSaturatorUiComponent final : public juce::Component,
                                         private juce::Timer {
public:
    explicit CustomSaturatorUiComponent(const plugit::sdk::CustomUiContext& ctx)
        : ctx_(ctx)
    {
        setName("CustomSaturatorUi");
        title_.setText("CUSTOM SATURATOR", juce::dontSendNotification);
        title_.setFont(juce::Font(juce::FontOptions(13.0f).withStyle("Bold")));
        title_.setColour(juce::Label::textColourId, juce::Colour(0xfffde68au));
        addAndMakeVisible(title_);

        setupKnob(driveSlider_, driveLabel_, "DRIVE", 0, 1.0, 12.0, 2.5, "x");
        setupKnob(biasSlider_,  biasLabel_,  "BIAS",  1, -0.4, 0.4, 0.0, "");
        setupKnob(mixSlider_,   mixLabel_,   "MIX",   2, 0.0, 1.0, 1.0, "");

        syncFromNode();
        startTimerHz(20);
    }

    ~CustomSaturatorUiComponent() override { stopTimer(); }

    void paint(juce::Graphics& g) override
    {
        const auto bounds = getLocalBounds().toFloat();
        juce::ColourGradient bg(juce::Colour(0xff1e2430u), 0.0f, 0.0f,
                                juce::Colour(0xff0f131au), 0.0f, bounds.getBottom(), false);
        g.setGradientFill(bg);
        g.fillRoundedRectangle(bounds, 10.0f);
        g.setColour(juce::Colour(0xfff59e0bu).withAlpha(0.45f));
        g.drawRoundedRectangle(bounds.reduced(0.75f), 10.0f, 1.2f);

        // Live waveshaper transfer curve preview: tanh(drive * (x + bias))
        const auto scope = curveBounds_.toFloat();
        if (scope.getWidth() > 24.0f && scope.getHeight() > 24.0f) {
            g.setColour(juce::Colour(0xff080c12u));
            g.fillRoundedRectangle(scope, 6.0f);
            g.setColour(juce::Colour(0xffffffffu).withAlpha(0.08f));
            g.drawHorizontalLine(static_cast<int>(scope.getCentreY()), scope.getX(), scope.getRight());
            g.drawVerticalLine(static_cast<int>(scope.getCentreX()), scope.getY(), scope.getBottom());

            const float drive = static_cast<float>(driveSlider_.getValue());
            const float bias = static_cast<float>(biasSlider_.getValue());
            const float mix = static_cast<float>(mixSlider_.getValue());
            const float invNorm = 1.0f / std::max(0.25f, std::tanh(drive));
            const float biasCenter = std::tanh(drive * bias) * invNorm;

            juce::Path p;
            constexpr int kSteps = 64;
            for (int i = 0; i <= kSteps; ++i) {
                const float t = static_cast<float>(i) / static_cast<float>(kSteps);
                const float x = -1.0f + 2.0f * t;
                const float sat = std::tanh(drive * (x + bias)) * invNorm - biasCenter;
                const float y = std::clamp(x + mix * (sat - x), -1.0f, 1.0f);
                const float px = scope.getX() + 6.0f + t * (scope.getWidth() - 12.0f);
                const float py = scope.getCentreY() - y * (scope.getHeight() * 0.42f);
                if (i == 0) p.startNewSubPath(px, py);
                else p.lineTo(px, py);
            }
            g.setColour(juce::Colour(0xfff59e0bu).withAlpha(0.22f));
            g.strokePath(p, juce::PathStrokeType(4.5f));
            g.setColour(juce::Colour(0xfffbbf24u));
            g.strokePath(p, juce::PathStrokeType(1.8f));
        }
    }

    void resized() override
    {
        auto area = getLocalBounds().reduced(12, 10);
        title_.setBounds(area.removeFromTop(20));
        area.removeFromTop(6);

        const int knobAreaH = std::min(104, std::max(72, area.getHeight() / 2));
        auto knobRow = area.removeFromBottom(knobAreaH);
        area.removeFromBottom(6);
        curveBounds_ = area;

        const int colW = knobRow.getWidth() / 3;
        auto layoutCol = [&](juce::Slider& s, juce::Label& l) {
            auto col = knobRow.removeFromLeft(colW).reduced(2, 0);
            l.setBounds(col.removeFromBottom(16));
            s.setBounds(col);
        };
        layoutCol(driveSlider_, driveLabel_);
        layoutCol(biasSlider_,  biasLabel_);
        layoutCol(mixSlider_,   mixLabel_);
    }

    [[nodiscard]] juce::Slider& driveSliderForTest() noexcept { return driveSlider_; }
    [[nodiscard]] juce::Slider& biasSliderForTest() noexcept { return biasSlider_; }
    [[nodiscard]] juce::Slider& mixSliderForTest() noexcept { return mixSlider_; }

private:
    void setupKnob(juce::Slider& s, juce::Label& l, const char* name, uint32_t idx,
                   double lo, double hi, double def, const char* suffix)
    {
        s.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
        s.setTextBoxStyle(juce::Slider::TextBoxBelow, false, 52, 16);
        s.setRange(lo, hi, 0.01);
        s.setValue(def, juce::dontSendNotification);
        s.setTextValueSuffix(suffix);
        s.setColour(juce::Slider::rotarySliderFillColourId, juce::Colour(0xfff59e0bu));
        s.setColour(juce::Slider::thumbColourId, juce::Colour(0xfffde68au));
        s.setColour(juce::Slider::textBoxTextColourId, juce::Colour(0xffe2e8f0u));
        s.setColour(juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
        s.onDragStart = [this, idx]() {
            if (ctx_.beginGesture) ctx_.beginGesture(idx);
        };
        s.onDragEnd = [this, idx]() {
            if (ctx_.endGesture) ctx_.endGesture(idx);
        };
        s.onValueChange = [this, &s, idx]() {
            if (syncing_) return;
            if (ctx_.setParam) ctx_.setParam(idx, static_cast<float>(s.getValue()));
            repaint();
        };
        addAndMakeVisible(s);

        l.setText(name, juce::dontSendNotification);
        l.setJustificationType(juce::Justification::centred);
        l.setFont(juce::Font(juce::FontOptions(10.0f).withStyle("Bold")));
        l.setColour(juce::Label::textColourId, juce::Colour(0xff94a3b8u));
        addAndMakeVisible(l);
    }

    void syncFromNode()
    {
        if (!ctx_.getParam)
            return;
        syncing_ = true;
        driveSlider_.setValue(ctx_.getParam(0), juce::dontSendNotification);
        biasSlider_.setValue(ctx_.getParam(1), juce::dontSendNotification);
        mixSlider_.setValue(ctx_.getParam(2), juce::dontSendNotification);
        syncing_ = false;
    }

    void timerCallback() override
    {
        syncFromNode();
        repaint();
    }

    plugit::sdk::CustomUiContext ctx_;
    juce::Label title_;
    juce::Slider driveSlider_, biasSlider_, mixSlider_;
    juce::Label driveLabel_, biasLabel_, mixLabel_;
    juce::Rectangle<int> curveBounds_;
    bool syncing_ = false;
};

} // namespace plugit::examples

PLUGIT_REGISTER_CUSTOM_NODE_UI(
    plugit::examples::CustomSaturatorUiComponent,
    "com.plugit.examples.saturator")
