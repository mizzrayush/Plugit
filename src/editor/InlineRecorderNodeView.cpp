#include "plugit/editor/InlineRecorderNodeView.h"
#include "plugit/editor/PlugitLookAndFeel.h"
#include "plugit/nodes/RecorderNode.h"
#include <algorithm>
#include <cmath>
#include <mutex>

namespace plugit::editor {

InlineRecorderNodeView::InlineRecorderNodeView(runtime::PlugitAudioProcessor& processor, uint64_t nodeId)
    : processor_(processor)
    , nodeId_(nodeId)
{
    setOpaque(false);
    revealBtn_.setSize(96, 20);
    revealBtn_.setColour(juce::TextButton::buttonColourId, theme::live(ThemeToken::Chrome));
    revealBtn_.setColour(juce::TextButton::textColourOffId, theme::live(ThemeToken::InterfaceText));
    revealBtn_.onClick = [this]() {
        if (!fullFilePath_.empty())
            juce::File(fullFilePath_.string()).revealToUser();
    };
    addAndMakeVisible(revealBtn_);
    startTimerHz(15);
    refreshFromModel();
}

InlineRecorderNodeView::~InlineRecorderNodeView() { stopTimer(); }

void InlineRecorderNodeView::refreshFromModel()
{
    bool recording = false;
    double elapsed = 0.0;
    float peak = 0.0f;
    std::filesystem::path fullPath;
    std::array<float, 32> bins{};
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        const auto* nm = processor_.patchDocument().findNodeRecursive(nodeId_);
        if (nm == nullptr)
            return;
        if (auto* rec = dynamic_cast<nodes::RecorderNode*>(nm->processor.get())) {
            recording = rec->isRecording();
            elapsed = rec->elapsedSeconds();
            peak = rec->currentPeakLevel();
            fullPath = rec->lastFilePath();
            rec->copyMeterHistory(bins);
        }
    }
    const juce::String name = fullPath.empty() ? juce::String{} : juce::String(fullPath.filename().string());
    const bool binsChanged = (bins != meterBins_);
    const bool changed = recording != recording_ || name != fileName_ || fullPath != fullFilePath_
        || std::abs(elapsed - elapsed_) > 0.05 || std::abs(peak - currentPeak_) > 0.01f || binsChanged;
    recording_ = recording;
    elapsed_ = elapsed;
    currentPeak_ = peak;
    fullFilePath_ = std::move(fullPath);
    fileName_ = name;
    meterBins_ = bins;
    revealBtn_.setEnabled(!fullFilePath_.empty());
    if (changed)
        repaint();
}

void InlineRecorderNodeView::timerCallback() { refreshFromModel(); }

void InlineRecorderNodeView::resized()
{
    revealBtn_.setBounds(getLocalBounds().removeFromBottom(22).removeFromRight(96).reduced(2));
}

void InlineRecorderNodeView::paint(juce::Graphics& g)
{
    const auto r = getLocalBounds().toFloat();
    g.setColour(theme::live(ThemeToken::Chrome));
    g.fillRoundedRectangle(r, 6.0f);
    g.setColour(theme::live(ThemeToken::MainAccent).withAlpha(recording_ ? 0.85f : 0.35f));
    g.drawRoundedRectangle(r.reduced(0.5f), 6.0f, 1.2f);

    auto top = r.reduced(8.0f, 6.0f).removeFromTop(16.0f);
    g.setColour(recording_ ? theme::live(ThemeToken::MainAccent)
                           : theme::live(ThemeToken::SecondaryText));
    g.fillEllipse(top.removeFromLeft(10.0f).withSizeKeepingCentre(8.0f, 8.0f));
    top.removeFromLeft(6.0f);
    g.setFont(11.0f);
    g.setColour(theme::live(ThemeToken::InterfaceText));
    g.drawText(recording_ ? "REC" : "Recorder", top.removeFromLeft(60.0f),
               juce::Justification::centredLeft, true);
    g.setColour(theme::live(ThemeToken::SecondaryText));
    const int secs = static_cast<int>(elapsed_);
    g.drawText(juce::String::formatted("%02d:%02d", secs / 60, secs % 60), top,
               juce::Justification::centredRight, true);

    auto nameArea = r.reduced(8.0f, 6.0f).withTrimmedTop(18.0f).withTrimmedBottom(24.0f);
    g.setColour(theme::live(ThemeToken::SecondaryText));
    g.setFont(10.5f);
    g.drawText(fileName_.isEmpty() ? juce::String("No take yet") : fileName_, nameArea,
               juce::Justification::centredLeft, true);

    // Real lock-free audio peak telemetry from RecorderNode (7.82).
    const auto wave = r.reduced(8.0f, 6.0f).withTrimmedTop(38.0f).withTrimmedBottom(28.0f);
    const float mid = wave.getCentreY();
    const float maxHalf = std::max(2.0f, wave.getHeight() * 0.45f);
    const int steps = static_cast<int>(meterBins_.size());
    for (int i = 0; i < steps; ++i) {
        const float rawPeak = std::clamp(meterBins_[static_cast<size_t>(i)], 0.0f, 1.5f);
        const float norm = std::sqrt(std::min(1.0f, rawPeak));
        const float h = 1.0f + norm * maxHalf;
        const bool clipping = rawPeak >= 0.98f;
        g.setColour(clipping
                        ? juce::Colour(0xffef4444)
                        : theme::live(ThemeToken::MainAccent).withAlpha(rawPeak > 0.002f ? 0.85f : 0.22f));
        const float x = wave.getX() + wave.getWidth() * (static_cast<float>(i) + 0.5f) / static_cast<float>(steps);
        g.drawVerticalLine(static_cast<int>(x), mid - h, mid + h);
    }
}

} // namespace plugit::editor
