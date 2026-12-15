#include "plugit/editor/InlineAraNodeView.h"
#include "plugit/editor/AraTimelineDialog.h"
#include <algorithm>
#include <cmath>

namespace plugit::editor {

InlineAraNodeView::InlineAraNodeView(runtime::PlugitAudioProcessor& processor, uint64_t nodeId)
    : processor_(processor)
    , nodeId_(nodeId)
{
    statusLbl_.setFont(juce::FontOptions(10.0f, juce::Font::bold));
    statusLbl_.setColour(juce::Label::textColourId, juce::Colour(0xff38bdf8u));
    addAndMakeVisible(statusLbl_);

    auto styleBtn = [this](juce::TextButton& b, uint32_t bg, uint32_t fg) {
        b.setColour(juce::TextButton::buttonColourId, juce::Colour(bg));
        b.setColour(juce::TextButton::textColourOffId, juce::Colour(fg));
        addAndMakeVisible(b);
    };
    styleBtn(demoBtn_, 0xff162032u, 0xffa78bfau);
    styleBtn(playBtn_, 0xff112e24u, 0xff34d399u);
    styleBtn(snapBtn_, 0xff102c3eu, 0xff38bdf8u);

    demoBtn_.onClick = [this]() {
        processor_.araSession().loadDemoVocalClip(48000.0);
        repaint();
    };
    playBtn_.onClick = [this]() {
        auto& ara = processor_.araSession();
        ara.ensureDemoLoadedIfEmpty(48000.0);
        const bool next = !ara.clipStore().isAuditionPlaying();
        ara.clipStore().setAuditionPlaying(next);
        playBtn_.setButtonText(next ? "Stop" : "Play");
        repaint();
    };
    snapBtn_.onClick = [this]() {
        processor_.araSession().snapAllNotesToScale();
        repaint();
    };

    startTimerHz(15);
}

InlineAraNodeView::~InlineAraNodeView() { stopTimer(); }

void InlineAraNodeView::timerCallback()
{
    const auto tel = processor_.araSession().getTelemetrySnapshot();
    const bool playing = processor_.araSession().clipStore().isAuditionPlaying();
    playBtn_.setButtonText(playing ? "Stop" : "Play");
    if (tel.clipLengthSamples > 0) {
        statusLbl_.setText(playing ? "ARA2 PLAY" : "ARA2 READY", juce::dontSendNotification);
        statusLbl_.setColour(juce::Label::textColourId,
                             juce::Colour(playing ? 0xff34d399u : 0xff38bdf8u));
    } else {
        statusLbl_.setText("NO CLIP", juce::dontSendNotification);
        statusLbl_.setColour(juce::Label::textColourId, juce::Colour(0xff94a3b8u));
    }
    repaint();
}

void InlineAraNodeView::resized()
{
    auto area = getLocalBounds().reduced(5, 4);
    auto top = area.removeFromTop(18);
    const int bw = 34;
    snapBtn_.setBounds(top.removeFromRight(bw));
    top.removeFromRight(3);
    playBtn_.setBounds(top.removeFromRight(bw));
    top.removeFromRight(3);
    demoBtn_.setBounds(top.removeFromRight(38));
    top.removeFromRight(4);
    statusLbl_.setBounds(top);
}

void InlineAraNodeView::mouseDoubleClick(const juce::MouseEvent&)
{
    AraTimelineEditorWindow::launch(processor_, this);
}

std::vector<juce::Rectangle<int>> InlineAraNodeView::childBoundsForTest() const
{
    return {statusLbl_.getBounds(), demoBtn_.getBounds(), playBtn_.getBounds(), snapBtn_.getBounds()};
}

bool InlineAraNodeView::hasAnyChildOverlap() const noexcept
{
    const auto rects = childBoundsForTest();
    for (size_t i = 0; i < rects.size(); ++i) {
        for (size_t j = i + 1; j < rects.size(); ++j) {
            if (rects[i].intersects(rects[j]))
                return true;
        }
    }
    return false;
}

void InlineAraNodeView::paint(juce::Graphics& g)
{
    const auto r = getLocalBounds().toFloat();
    g.setColour(juce::Colour(0xff070d18u));
    g.fillRoundedRectangle(r, 5.0f);
    g.setColour(juce::Colour(0x4438bdf8u));
    g.drawRoundedRectangle(r, 5.0f, 1.0f);

    auto plot = r.reduced(6.0f, 4.0f).withTrimmedTop(22.0f);
    core::ara::AraRenderedClip clip;
    if (!processor_.araSession().clipStore().copySnapshotClip(clip) || clip.numSamples() <= 0) {
        g.setColour(juce::Colour(0xff64748bu));
        g.setFont(9.5f);
        g.drawText("Click Demo or connect Host Audio", plot, juce::Justification::centred);
        return;
    }

    const int64_t totalSmp = std::max<int64_t>(1, clip.numSamples());
    for (const auto& n : clip.notes) {
        const float x0 = plot.getX() + static_cast<float>(static_cast<double>(n.startSample) / totalSmp) * plot.getWidth();
        const float x1 = plot.getX() + static_cast<float>(static_cast<double>(n.endSample) / totalSmp) * plot.getWidth();
        const float pitchNorm = std::clamp((n.detectedMidiPitch + n.pitchOffsetSemitones - 48.0f) / 36.0f, 0.05f, 0.95f);
        const float y = plot.getBottom() - pitchNorm * plot.getHeight();
        g.setColour(std::abs(n.pitchOffsetSemitones) > 0.05f ? juce::Colour(0xfff59e0bu) : juce::Colour(0xff38bdf8u));
        g.fillRoundedRectangle(x0, y - 2.5f, std::max(4.0f, x1 - x0), 5.0f, 2.0f);
    }

    const int64_t ph = processor_.araSession().clipStore().playheadSample();
    const float phX = plot.getX() + std::clamp(static_cast<float>(static_cast<double>(ph) / totalSmp), 0.0f, 1.0f) * plot.getWidth();
    g.setColour(juce::Colour(0xff34d399u));
    g.drawVerticalLine(static_cast<int>(phX), plot.getY(), plot.getBottom());
}

} // namespace plugit::editor
