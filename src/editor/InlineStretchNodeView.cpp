#include "plugit/editor/InlineStretchNodeView.h"
#include "plugit/editor/PlugitLookAndFeel.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace plugit::editor {
namespace {

juce::String midiNoteLabel(float midiVal)
{
    static constexpr const char* kNames[12] = {"C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B"};
    const int m = std::clamp(static_cast<int>(std::lround(midiVal)), 0, 127);
    const int pc = m % 12;
    const int oct = (m / 12) - 1;
    return juce::String(kNames[pc]) + juce::String(oct);
}

} // namespace

InlineStretchNodeView::InlineStretchNodeView(runtime::PlugitAudioProcessor& processor, uint64_t nodeId)
    : processor_(processor)
    , nodeId_(nodeId)
{
    noteLbl_.setColour(juce::Label::textColourId, juce::Colours::white);
    noteLbl_.setFont(juce::FontOptions(11.5f, juce::Font::bold));
    addAndMakeVisible(noteLbl_);

    badgeLbl_.setColour(juce::Label::textColourId, juce::Colour(0xff94a3b8));
    badgeLbl_.setFont(juce::FontOptions(10.5f));
    badgeLbl_.setJustificationType(juce::Justification::centredRight);
    addAndMakeVisible(badgeLbl_);

    autoTuneBtn_.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff1e293bu));
    autoTuneBtn_.setColour(juce::TextButton::textColourOffId, juce::Colour(0xfff472b6));
    autoTuneBtn_.onClick = [this]() {
        const bool next = !autoTune_;
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            processor_.patchDocument().setNodeParam(nodeId_, "autoTune", next ? 1.0f : 0.0f, true);
        }
        refreshFromModel();
    };
    addAndMakeVisible(autoTuneBtn_);

    refreshFromModel();
    startTimerHz(15);
}

InlineStretchNodeView::~InlineStretchNodeView() { stopTimer(); }

void InlineStretchNodeView::timerCallback() { refreshFromModel(); }

void InlineStretchNodeView::refreshFromModel()
{
    std::lock_guard<std::mutex> lock(processor_.modelMutex());
    const auto* nm = processor_.patchDocument().findNodeRecursive(nodeId_);
    if (!nm)
        return;

    auto rp = [&](const char* k, float fb) noexcept {
        const auto it = nm->params.find(k);
        return it != nm->params.end() ? it->second : fb;
    };

    const float semis = rp("semitones", 0.0f);
    formantShift_ = rp("formantShift", 0.0f);
    formantLock_ = rp("formantLock", 1.0f) >= 0.5f;
    autoTune_ = rp("autoTune", 0.0f) >= 0.5f;

    core::NodeVisualTelemetry tele{};
    if (nm->processor && nm->processor->readVisualTelemetry(tele)) {
        detectedMidi_ = tele.primaryValue;
        corrCents_ = tele.secondaryValue;
        targetMidi_ = static_cast<float>(tele.packedColor) * 0.01f;
    } else {
        detectedMidi_ = 60.0f;
        targetMidi_ = 60.0f + semis;
        corrCents_ = 0.0f;
    }

    char cbuf[32]{};
    std::snprintf(cbuf, sizeof(cbuf), "%+.0f ct", corrCents_);
    noteLbl_.setText(midiNoteLabel(detectedMidi_) + " -> " + midiNoteLabel(targetMidi_) + " (" + juce::String(cbuf) + ")",
                     juce::dontSendNotification);

    char fbuf[32]{};
    std::snprintf(fbuf, sizeof(fbuf), "Fmt %+.1fst %s", formantShift_, formantLock_ ? "[Lock]" : "[Free]");
    badgeLbl_.setText(fbuf, juce::dontSendNotification);
    autoTuneBtn_.setButtonText(autoTune_ ? "Scale Lock: ON" : "Manual Shift");
    repaint();
}

void InlineStretchNodeView::resized()
{
    auto area = getLocalBounds().reduced(6, 5);
    auto topRow = area.removeFromTop(18);
    noteLbl_.setBounds(topRow.removeFromLeft(std::max(110, topRow.getWidth() - 108)));
    badgeLbl_.setBounds(topRow);
    area.removeFromTop(4);
    auto botRow = area.removeFromBottom(20);
    autoTuneBtn_.setBounds(botRow.removeFromLeft(110));
    area.removeFromBottom(4);
    meterBounds_ = area.toFloat();
}

std::vector<juce::Rectangle<int>> InlineStretchNodeView::childBoundsForTest() const
{
    return {noteLbl_.getBounds(), badgeLbl_.getBounds(), autoTuneBtn_.getBounds()};
}

bool InlineStretchNodeView::hasAnyChildOverlap() const noexcept
{
    const auto r = childBoundsForTest();
    for (size_t i = 0; i < r.size(); ++i)
        for (size_t j = i + 1; j < r.size(); ++j)
            if (r[i].intersects(r[j]))
                return true;
    return false;
}

void InlineStretchNodeView::paint(juce::Graphics& g)
{
    g.setColour(juce::Colour(0xff070c12));
    g.fillRoundedRectangle(getLocalBounds().toFloat(), 5.0f);
    g.setColour(juce::Colour(theme::kBorderSubtle));
    g.drawRoundedRectangle(getLocalBounds().toFloat(), 5.0f, 1.0f);

    if (meterBounds_.getWidth() < 20.0f || meterBounds_.getHeight() < 8.0f)
        return;

    g.setColour(juce::Colour(0xff0f172a));
    g.fillRoundedRectangle(meterBounds_, 4.0f);

    const float cx = meterBounds_.getCentreX();
    g.setColour(juce::Colour(0x6694a3b8));
    g.drawVerticalLine(static_cast<int>(std::lround(cx)), meterBounds_.getY() + 2.0f, meterBounds_.getBottom() - 2.0f);

    const float norm = std::clamp(corrCents_ / 50.0f, -1.0f, 1.0f);
    const float fillW = std::abs(norm) * (meterBounds_.getWidth() * 0.45f);
    const float fillX = (norm >= 0.0f) ? cx : (cx - fillW);
    g.setColour(juce::Colour(0xffec4899));
    g.fillRoundedRectangle(fillX, meterBounds_.getY() + 3.0f, std::max(3.0f, fillW), meterBounds_.getHeight() - 6.0f, 3.0f);
}

} // namespace plugit::editor
