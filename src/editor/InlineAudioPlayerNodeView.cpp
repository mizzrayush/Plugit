#include "plugit/editor/InlineAudioPlayerNodeView.h"
#include "plugit/editor/PlugitLookAndFeel.h"
#include "plugit/nodes/AudioPlayerNode.h"
#include <algorithm>
#include <cmath>
#include <mutex>

namespace plugit::editor {

InlineAudioPlayerNodeView::InlineAudioPlayerNodeView(runtime::PlugitAudioProcessor& processor, uint64_t nodeId)
    : processor_(processor)
    , nodeId_(nodeId)
{
    setOpaque(false);

    auto styleBtn = [](juce::TextButton& btn, juce::Colour bg) {
        btn.setColour(juce::TextButton::buttonColourId, bg);
        btn.setColour(juce::TextButton::textColourOffId, theme::live(ThemeToken::InterfaceText));
    };
    styleBtn(playBtn_, theme::live(ThemeToken::MainAccent).withAlpha(0.28f));
    styleBtn(stopBtn_, theme::live(ThemeToken::Chrome));
    styleBtn(loadBtn_, theme::live(ThemeToken::Chrome));
    loopBtn_.setColour(juce::ToggleButton::textColourId, theme::live(ThemeToken::InterfaceText));

    playBtn_.onClick = [this]() {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        if (auto* nm = processor_.patchDocument().findNodeRecursive(nodeId_)) {
            if (auto* player = dynamic_cast<nodes::AudioPlayerNode*>(nm->processor.get()))
                player->triggerPlayFromUi();
        }
    };
    stopBtn_.onClick = [this]() {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        if (auto* nm = processor_.patchDocument().findNodeRecursive(nodeId_)) {
            if (auto* player = dynamic_cast<nodes::AudioPlayerNode*>(nm->processor.get()))
                player->triggerStopFromUi();
        }
    };
    loopBtn_.onClick = [this]() {
        const float val = loopBtn_.getToggleState() ? 1.0f : 0.0f;
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        (void)processor_.patchDocument().setNodeParam(nodeId_, "loop", val, true);
    };
    loadBtn_.onClick = [this]() {
        if (onRequestLoadFile)
            onRequestLoadFile(nodeId_);
    };

    addAndMakeVisible(playBtn_);
    addAndMakeVisible(stopBtn_);
    addAndMakeVisible(loopBtn_);
    addAndMakeVisible(loadBtn_);

    startTimerHz(20);
    refreshFromModel();
}

InlineAudioPlayerNodeView::~InlineAudioPlayerNodeView() { stopTimer(); }

void InlineAudioPlayerNodeView::refreshFromModel()
{
    bool playing = false;
    bool loopOn = false;
    bool missingOrErr = false;
    float pos = 0.0f;
    float lStartN = 0.0f;
    float lEndN = 1.0f;
    double dur = 0.0;
    size_t got = 0;
    std::array<float, 128> thumb{};
    juce::String fName;
    juce::String stText;

    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        const auto* nm = processor_.patchDocument().findNodeRecursive(nodeId_);
        if (nm == nullptr)
            return;
        if (auto* player = dynamic_cast<nodes::AudioPlayerNode*>(nm->processor.get())) {
            playing = player->isPlaying();
            pos = player->currentPositionNormalized();
            dur = player->clipDurationSeconds();
            got = player->readWaveformThumb(thumb);
            fName = juce::String::fromUTF8(player->sourceFileName().c_str());

            const auto ls = player->loadState();
            missingOrErr = (ls == nodes::AudioPlayerNode::LoadState::MissingFile
                         || ls == nodes::AudioPlayerNode::LoadState::UnsupportedFormat);
            stText = juce::String::fromUTF8(player->statusMessage().c_str());

            auto getP = [&](const char* key, float fb) {
                const auto it = nm->params.find(key);
                return (it != nm->params.end()) ? it->second : fb;
            };
            loopOn = getP("loop", 0.0f) >= 0.5f;
            if (dur > 1.0e-4) {
                const float lsSec = std::clamp(getP("loopStart", 0.0f), 0.0f, static_cast<float>(dur));
                const float leSec = getP("loopEnd", 0.0f);
                lStartN = lsSec / static_cast<float>(dur);
                lEndN = (leSec > lsSec + 1.0e-3f) ? std::min(1.0f, leSec / static_cast<float>(dur)) : 1.0f;
            }
        }
    }

    const bool changed = playing != playing_ || loopOn != loopOn_ || missingOrErr != missingOrError_
        || std::abs(pos - posNorm_) > 0.002f || std::abs(dur - durationSec_) > 0.01
        || std::abs(lStartN - loopStartNorm_) > 0.002f || std::abs(lEndN - loopEndNorm_) > 0.002f
        || got != thumbCount_ || fName != fileName_ || stText != statusText_
        || (got > 0 && thumb != waveform_);

    playing_ = playing;
    loopOn_ = loopOn;
    missingOrError_ = missingOrErr;
    posNorm_ = pos;
    loopStartNorm_ = lStartN;
    loopEndNorm_ = lEndN;
    durationSec_ = dur;
    thumbCount_ = got;
    waveform_ = thumb;
    fileName_ = fName;
    statusText_ = stText;

    loopBtn_.setToggleState(loopOn_, juce::dontSendNotification);
    loadBtn_.setButtonText(missingOrError_ ? "Locate..." : "Load...");
    if (changed)
        repaint();
}

void InlineAudioPlayerNodeView::timerCallback() { refreshFromModel(); }

void InlineAudioPlayerNodeView::resized()
{
    auto area = getLocalBounds().reduced(6, 5);
    area.removeFromTop(20); // File + time header painted here
    auto bottom = area.removeFromBottom(24);
    waveBounds_ = area.reduced(0, 4).toFloat();

    const int gap = 4;
    const int avail = std::max(120, bottom.getWidth());
    const int playW = std::min(54, avail / 4);
    const int stopW = std::min(54, avail / 4);
    const int loopW = std::min(62, avail / 4);

    playBtn_.setBounds(bottom.removeFromLeft(playW));
    bottom.removeFromLeft(gap);
    stopBtn_.setBounds(bottom.removeFromLeft(stopW));
    bottom.removeFromLeft(gap);
    loopBtn_.setBounds(bottom.removeFromLeft(loopW));
    bottom.removeFromLeft(gap);
    loadBtn_.setBounds(bottom);
}

void InlineAudioPlayerNodeView::seekAtPoint(juce::Point<int> pt)
{
    if (waveBounds_.getWidth() < 8.0f || !waveBounds_.expanded(0.0f, 4.0f).contains(pt.toFloat()))
        return;
    const float norm = std::clamp((static_cast<float>(pt.x) - waveBounds_.getX()) / waveBounds_.getWidth(),
                                  0.0f, 1.0f);
    std::lock_guard<std::mutex> lock(processor_.modelMutex());
    if (auto* nm = processor_.patchDocument().findNodeRecursive(nodeId_)) {
        if (auto* player = dynamic_cast<nodes::AudioPlayerNode*>(nm->processor.get()))
            player->triggerSeekFromUi(norm);
    }
    posNorm_ = norm;
    repaint();
}

void InlineAudioPlayerNodeView::mouseDown(const juce::MouseEvent& e) { seekAtPoint(e.getPosition()); }
void InlineAudioPlayerNodeView::mouseDrag(const juce::MouseEvent& e) { seekAtPoint(e.getPosition()); }

std::vector<juce::Rectangle<int>> InlineAudioPlayerNodeView::childBoundsForTest() const
{
    return {
        playBtn_.getBounds(),
        stopBtn_.getBounds(),
        loopBtn_.getBounds(),
        loadBtn_.getBounds(),
    };
}

bool InlineAudioPlayerNodeView::hasAnyChildOverlap() const noexcept
{
    const auto rects = childBoundsForTest();
    for (size_t i = 0; i < rects.size(); ++i) {
        if (rects[i].isEmpty() || !getLocalBounds().contains(rects[i]))
            return true;
        for (size_t j = i + 1; j < rects.size(); ++j) {
            if (rects[i].intersects(rects[j]))
                return true;
        }
    }
    return false;
}

void InlineAudioPlayerNodeView::paint(juce::Graphics& g)
{
    const auto r = getLocalBounds().toFloat();
    g.setColour(theme::live(ThemeToken::Chrome));
    g.fillRoundedRectangle(r, 6.0f);
    g.setColour((missingOrError_ ? juce::Colour(0xfff59e0bu) : theme::live(ThemeToken::MainAccent))
                    .withAlpha(playing_ ? 0.9f : 0.4f));
    g.drawRoundedRectangle(r.reduced(0.5f), 6.0f, 1.2f);

    auto top = getLocalBounds().reduced(8, 5).removeFromTop(18);
    const double curSec = static_cast<double>(posNorm_) * durationSec_;
    auto fmtTime = [](double sec) {
        const int total = std::max(0, static_cast<int>(std::floor(sec)));
        return juce::String::formatted("%02d:%02d", total / 60, total % 60);
    };
    const juce::String timeStr = fmtTime(curSec) + " / " + fmtTime(durationSec_);

    g.setFont(11.0f);
    g.setColour(theme::live(ThemeToken::SecondaryText));
    g.drawText(timeStr, top.removeFromRight(92), juce::Justification::centredRight, true);

    juce::String title = fileName_.isNotEmpty() ? fileName_ : juce::String("Drop WAV / AIFF / FLAC");
    if (missingOrError_)
        title = statusText_.isNotEmpty() ? statusText_ : juce::String("Missing File");
    g.setColour(missingOrError_ ? juce::Colour(0xfff59e0bu) : theme::live(ThemeToken::InterfaceText));
    g.drawText(title, top, juce::Justification::centredLeft, true);

    const auto wb = waveBounds_;
    g.setColour(theme::live(ThemeToken::Background).withAlpha(0.85f));
    g.fillRoundedRectangle(wb, 4.0f);

    if (loopOn_ && wb.getWidth() > 4.0f) {
        const float lx0 = wb.getX() + loopStartNorm_ * wb.getWidth();
        const float lx1 = wb.getX() + loopEndNorm_ * wb.getWidth();
        if (lx1 > lx0 + 1.0f) {
            g.setColour(theme::live(ThemeToken::MainAccent).withAlpha(0.14f));
            g.fillRect(lx0, wb.getY(), lx1 - lx0, wb.getHeight());
            g.setColour(theme::live(ThemeToken::MainAccent).withAlpha(0.65f));
            g.drawVerticalLine(static_cast<int>(lx0), wb.getY(), wb.getBottom());
            g.drawVerticalLine(static_cast<int>(lx1), wb.getY(), wb.getBottom());
        }
    }

    const float midY = wb.getCentreY();
    if (thumbCount_ >= 2 && wb.getWidth() > 4.0f) {
        g.setColour(theme::live(ThemeToken::MainAccent).withAlpha(0.88f));
        const float halfH = std::max(2.0f, wb.getHeight() * 0.44f);
        for (size_t i = 0; i < thumbCount_; ++i) {
            const float x = wb.getX() + (static_cast<float>(i) + 0.5f) / static_cast<float>(thumbCount_) * wb.getWidth();
            const float h = std::max(1.0f, std::abs(waveform_[i]) * halfH);
            g.drawVerticalLine(static_cast<int>(x), midY - h, midY + h);
        }
    } else {
        g.setColour(theme::live(ThemeToken::SecondaryText).withAlpha(0.3f));
        g.drawHorizontalLine(static_cast<int>(midY), wb.getX() + 4.0f, wb.getRight() - 4.0f);
    }

    const float headX = wb.getX() + posNorm_ * wb.getWidth();
    g.setColour(juce::Colours::white.withAlpha(playing_ ? 0.95f : 0.65f));
    g.drawVerticalLine(static_cast<int>(headX), wb.getY() + 1.0f, wb.getBottom() - 1.0f);
}

} // namespace plugit::editor
