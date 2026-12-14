#include "plugit/editor/InlineNeuralNodeView.h"
#include "plugit/editor/PlugitLookAndFeel.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace plugit::editor {

InlineNeuralNodeView::InlineNeuralNodeView(runtime::PlugitAudioProcessor& processor, uint64_t nodeId)
    : processor_(processor)
    , nodeId_(nodeId)
{
    nameLbl_.setColour(juce::Label::textColourId, juce::Colours::white);
    nameLbl_.setFont(juce::FontOptions(11.5f, juce::Font::bold));
    addAndMakeVisible(nameLbl_);

    archLbl_.setColour(juce::Label::textColourId, juce::Colour(0xfffbbf24));
    archLbl_.setFont(juce::FontOptions(10.0f, juce::Font::bold));
    archLbl_.setJustificationType(juce::Justification::centredRight);
    addAndMakeVisible(archLbl_);

    srLbl_.setColour(juce::Label::textColourId, juce::Colour(0xff34d399));
    srLbl_.setFont(juce::FontOptions(10.0f));
    addAndMakeVisible(srLbl_);

    loadBtn_.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff78350f));
    loadBtn_.setColour(juce::TextButton::textColourOffId, juce::Colours::white);
    loadBtn_.onClick = [this]() {
        if (onRequestLoadModel)
            onRequestLoadModel(nodeId_);
    };
    addAndMakeVisible(loadBtn_);

    refreshFromModel();
    startTimerHz(15);
}

InlineNeuralNodeView::~InlineNeuralNodeView() { stopTimer(); }

void InlineNeuralNodeView::timerCallback() { refreshFromModel(); }

void InlineNeuralNodeView::refreshFromModel()
{
    std::lock_guard<std::mutex> lock(processor_.modelMutex());
    const auto* nm = processor_.patchDocument().findNodeRecursive(nodeId_);
    if (!nm || !nm->processor)
        return;

    const auto mName = nm->processor->readTextOutput(0);
    const auto mArch = nm->processor->readTextOutput(1);
    const auto errStr = nm->processor->readTextOutput(2);

    core::NodeVisualTelemetry tele{};
    if (nm->processor->readVisualTelemetry(tele)) {
        inPeak_ = tele.primaryValue;
        outPeak_ = tele.secondaryValue;
        modelSr_ = tele.packedColor > 1000u ? static_cast<double>(tele.packedColor) : 48000.0;
        hasError_ = (tele.phase > 0.5f) || !errStr.empty();
    }
    hostSr_ = std::max(8000.0, processor_.currentSampleRateHz());
    errorMsg_ = juce::String::fromUTF8(errStr.c_str());

    if (hasError_) {
        nameLbl_.setText("Model Error", juce::dontSendNotification);
        srLbl_.setText(errorMsg_.substring(0, 32), juce::dontSendNotification);
        srLbl_.setColour(juce::Label::textColourId, juce::Colour(0xfff87171));
    } else if (mName.empty()) {
        nameLbl_.setText("Tube Warmth (Bypass/Clean)", juce::dontSendNotification);
        srLbl_.setText("Drop .nam / .aidax", juce::dontSendNotification);
        srLbl_.setColour(juce::Label::textColourId, juce::Colour(0xff94a3b8));
    } else {
        nameLbl_.setText(juce::String::fromUTF8(mName.c_str()), juce::dontSendNotification);
        const bool srMatch = std::abs(modelSr_ - hostSr_) < 1.0;
        char sbuf[48]{};
        std::snprintf(sbuf, sizeof(sbuf), "%.1fkHz %s",
                      modelSr_ / 1000.0,
                      srMatch ? "Match" : "Auto-Resamp");
        srLbl_.setText(sbuf, juce::dontSendNotification);
        srLbl_.setColour(juce::Label::textColourId, juce::Colour(srMatch ? 0xff34d399u : 0xff38bdf8u));
    }
    archLbl_.setText(mArch.empty() ? "DRIVE" : juce::String::fromUTF8(mArch.c_str()),
                     juce::dontSendNotification);
    repaint();
}

void InlineNeuralNodeView::resized()
{
    auto area = getLocalBounds().reduced(6, 5);
    auto topRow = area.removeFromTop(18);
    archLbl_.setBounds(topRow.removeFromRight(68));
    topRow.removeFromRight(4);
    nameLbl_.setBounds(topRow);
    area.removeFromTop(4);

    auto botRow = area.removeFromBottom(20);
    loadBtn_.setBounds(botRow.removeFromRight(64));
    botRow.removeFromRight(6);
    srLbl_.setBounds(botRow);
    area.removeFromBottom(4);
    meterBounds_ = area.toFloat();
}

std::vector<juce::Rectangle<int>> InlineNeuralNodeView::childBoundsForTest() const
{
    return {nameLbl_.getBounds(), archLbl_.getBounds(), srLbl_.getBounds(), loadBtn_.getBounds()};
}

bool InlineNeuralNodeView::hasAnyChildOverlap() const noexcept
{
    const auto r = childBoundsForTest();
    for (size_t i = 0; i < r.size(); ++i)
        for (size_t j = i + 1; j < r.size(); ++j)
            if (r[i].intersects(r[j]))
                return true;
    return false;
}

void InlineNeuralNodeView::paint(juce::Graphics& g)
{
    g.setColour(juce::Colour(0xff0b0c10));
    g.fillRoundedRectangle(getLocalBounds().toFloat(), 5.0f);
    g.setColour(juce::Colour(theme::kBorderSubtle));
    g.drawRoundedRectangle(getLocalBounds().toFloat(), 5.0f, 1.0f);

    if (meterBounds_.getWidth() < 24.0f || meterBounds_.getHeight() < 10.0f)
        return;

    auto topM = meterBounds_.removeFromTop(meterBounds_.getHeight() * 0.45f);
    meterBounds_.removeFromTop(2.0f);
    auto botM = meterBounds_;

    auto drawBar = [&](juce::Rectangle<float> bar, float pk, const char* tag, juce::Colour col) {
        g.setColour(juce::Colour(0xff141923));
        g.fillRoundedRectangle(bar, 3.0f);
        auto lblArea = bar.removeFromLeft(26.0f);
        g.setColour(juce::Colour(0xff94a3b8));
        g.setFont(9.0f);
        g.drawText(tag, lblArea, juce::Justification::centredLeft);
        const float norm = std::clamp(std::sqrt(std::max(0.0f, pk)), 0.0f, 1.0f);
        g.setColour(col);
        g.fillRoundedRectangle(bar.getX(), bar.getY() + 1.0f, std::max(2.0f, bar.getWidth() * norm), bar.getHeight() - 2.0f, 2.5f);
    };
    drawBar(topM, inPeak_, "IN", juce::Colour(0xff38bdf8));
    drawBar(botM, outPeak_, "OUT", juce::Colour(0xfff59e0b));
}

} // namespace plugit::editor
