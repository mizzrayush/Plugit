#include "plugit/editor/InlineOnnxNodeView.h"
#include "plugit/editor/PlugitLookAndFeel.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace plugit::editor {

InlineOnnxNodeView::InlineOnnxNodeView(runtime::PlugitAudioProcessor& processor, uint64_t nodeId)
    : processor_(processor)
    , nodeId_(nodeId)
{
    nameLbl_.setColour(juce::Label::textColourId, juce::Colours::white);
    nameLbl_.setFont(juce::FontOptions(11.5f, juce::Font::bold));
    addAndMakeVisible(nameLbl_);

    badgeLbl_.setColour(juce::Label::textColourId, juce::Colour(0xff38bdf8));
    badgeLbl_.setFont(juce::FontOptions(10.0f, juce::Font::bold));
    badgeLbl_.setJustificationType(juce::Justification::centredRight);
    addAndMakeVisible(badgeLbl_);

    infoLbl_.setColour(juce::Label::textColourId, juce::Colour(0xff94a3b8));
    infoLbl_.setFont(juce::FontOptions(9.5f));
    addAndMakeVisible(infoLbl_);

    statsLbl_.setColour(juce::Label::textColourId, juce::Colour(0xff34d399));
    statsLbl_.setFont(juce::FontOptions(9.5f));
    addAndMakeVisible(statsLbl_);

    loadBtn_.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff0c4a6e));
    loadBtn_.setColour(juce::TextButton::textColourOffId, juce::Colours::white);
    loadBtn_.onClick = [this]() {
        if (onRequestLoadModel)
            onRequestLoadModel(nodeId_);
    };
    addAndMakeVisible(loadBtn_);

    refreshFromModel();
    startTimerHz(15);
}

InlineOnnxNodeView::~InlineOnnxNodeView() { stopTimer(); }

void InlineOnnxNodeView::timerCallback() { refreshFromModel(); }

void InlineOnnxNodeView::refreshFromModel()
{
    std::lock_guard<std::mutex> lock(processor_.modelMutex());
    const auto* nm = processor_.patchDocument().findNodeRecursive(nodeId_);
    if (!nm || !nm->processor)
        return;

    const auto mName = nm->processor->readTextOutput(0);
    const auto mIo = nm->processor->readTextOutput(1);
    const auto statusStr = nm->processor->readTextOutput(2);
    const auto urStr = nm->processor->readTextOutput(4);
    const uint32_t latSamples = nm->processor->getLatencySamples();

    core::NodeVisualTelemetry tele{};
    int32_t stage = 0;
    if (nm->processor->readVisualTelemetry(tele)) {
        inPeak_ = tele.primaryValue;
        outPeak_ = tele.secondaryValue;
        stage = tele.stage;
        hasError_ = (tele.phase > 0.5f) || (stage == 3);
    }
    errorMsg_ = juce::String::fromUTF8(statusStr.c_str());

    if (hasError_) {
        nameLbl_.setText("ONNX Error", juce::dontSendNotification);
        infoLbl_.setText(errorMsg_.substring(0, 36), juce::dontSendNotification);
        infoLbl_.setColour(juce::Label::textColourId, juce::Colour(0xfff87171));
    } else if (mName.empty()) {
        nameLbl_.setText("Passthrough (No Model)", juce::dontSendNotification);
        infoLbl_.setText("Drop .onnx model", juce::dontSendNotification);
        infoLbl_.setColour(juce::Label::textColourId, juce::Colour(0xff94a3b8));
    } else {
        nameLbl_.setText(juce::String::fromUTF8(mName.c_str()), juce::dontSendNotification);
        const char* kindStr = (stage == 1) ? "Audio" : (stage == 2 ? "CV" : "Ready");
        infoLbl_.setText(mIo.empty() ? juce::String(kindStr) : juce::String::fromUTF8(mIo.c_str()),
                         juce::dontSendNotification);
        infoLbl_.setColour(juce::Label::textColourId, juce::Colour(stage == 2 ? 0xfffbbf24u : 0xff34d399u));
    }

    badgeLbl_.setText("ONNX", juce::dontSendNotification);
    char sbuf[64]{};
    std::snprintf(sbuf, sizeof(sbuf), "%u smp | %s ur",
                  latSamples, urStr.empty() ? "0" : urStr.c_str());
    statsLbl_.setText(sbuf, juce::dontSendNotification);
    repaint();
}

void InlineOnnxNodeView::resized()
{
    auto area = getLocalBounds().reduced(6, 5);
    auto topRow = area.removeFromTop(18);
    badgeLbl_.setBounds(topRow.removeFromRight(46));
    topRow.removeFromRight(4);
    nameLbl_.setBounds(topRow);
    area.removeFromTop(2);

    infoLbl_.setBounds(area.removeFromTop(16));
    area.removeFromTop(3);

    auto botRow = area.removeFromBottom(20);
    loadBtn_.setBounds(botRow.removeFromRight(60));
    botRow.removeFromRight(6);
    statsLbl_.setBounds(botRow);
    area.removeFromBottom(4);
    meterBounds_ = area.toFloat();
}

std::vector<juce::Rectangle<int>> InlineOnnxNodeView::childBoundsForTest() const
{
    return {
        nameLbl_.getBounds(),
        badgeLbl_.getBounds(),
        infoLbl_.getBounds(),
        statsLbl_.getBounds(),
        loadBtn_.getBounds()
    };
}

bool InlineOnnxNodeView::hasAnyChildOverlap() const noexcept
{
    const auto r = childBoundsForTest();
    for (size_t i = 0; i < r.size(); ++i)
        for (size_t j = i + 1; j < r.size(); ++j)
            if (r[i].intersects(r[j]))
                return true;
    return false;
}

void InlineOnnxNodeView::paint(juce::Graphics& g)
{
    g.setColour(juce::Colour(0xff090d12));
    g.fillRoundedRectangle(getLocalBounds().toFloat(), 5.0f);
    g.setColour(juce::Colour(theme::kBorderSubtle));
    g.drawRoundedRectangle(getLocalBounds().toFloat(), 5.0f, 1.0f);

    if (meterBounds_.getWidth() < 24.0f || meterBounds_.getHeight() < 12.0f)
        return;

    auto m = meterBounds_;
    auto topM = m.removeFromTop(m.getHeight() * 0.45f);
    m.removeFromTop(2.0f);
    auto botM = m;

    auto drawBar = [&](juce::Rectangle<float> bar, float pk, const char* tag, juce::Colour col) {
        g.setColour(juce::Colour(0xff141923));
        g.fillRoundedRectangle(bar, 3.0f);
        auto lblArea = bar.removeFromLeft(26.0f);
        g.setColour(juce::Colour(0xff94a3b8));
        g.setFont(9.0f);
        g.drawText(tag, lblArea, juce::Justification::centredLeft);
        const float norm = std::clamp(std::sqrt(std::max(0.0f, pk)), 0.0f, 1.0f);
        g.setColour(col);
        g.fillRoundedRectangle(bar.getX(), bar.getY() + 1.0f,
                               std::max(2.0f, bar.getWidth() * norm),
                               std::max(2.0f, bar.getHeight() - 2.0f), 2.5f);
    };
    drawBar(topM, inPeak_, "IN", juce::Colour(0xff38bdf8));
    drawBar(botM, outPeak_, "OUT", juce::Colour(0xff34d399));
}

} // namespace plugit::editor
