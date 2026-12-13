#pragma once
#include "plugit/runtime/PlugitAudioProcessor.h"
#include <juce_gui_basics/juce_gui_basics.h>
#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace plugit::editor {

// Phase 7 Section D (7.99): inline node view for `util.audio_player`.
// Designed cleanly for a 320x140 card with zero child overlap: waveform with
// loop markers and live playhead, Play/Stop/Loop/Load controls, and mm:ss readout.
class InlineAudioPlayerNodeView final : public juce::Component,
                                        private juce::Timer {
public:
    InlineAudioPlayerNodeView(runtime::PlugitAudioProcessor& processor, uint64_t nodeId);
    ~InlineAudioPlayerNodeView() override;

    std::function<void(uint64_t)> onRequestLoadFile;

    void paint(juce::Graphics& g) override;
    void resized() override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseDrag(const juce::MouseEvent& e) override;

    void refreshNow() { refreshFromModel(); }
    [[nodiscard]] bool hasAnyChildOverlap() const noexcept;
    [[nodiscard]] std::vector<juce::Rectangle<int>> childBoundsForTest() const;
    [[nodiscard]] bool isMissingOrError() const noexcept { return missingOrError_; }
    [[nodiscard]] juce::String statusText() const noexcept { return statusText_; }

private:
    void timerCallback() override;
    void refreshFromModel();
    void seekAtPoint(juce::Point<int> pt);

    runtime::PlugitAudioProcessor& processor_;
    uint64_t nodeId_ = 0;

    std::array<float, 128> waveform_{};
    size_t thumbCount_ = 0;
    float posNorm_ = 0.0f;
    float loopStartNorm_ = 0.0f;
    float loopEndNorm_ = 1.0f;
    double durationSec_ = 0.0;
    bool playing_ = false;
    bool loopOn_ = false;
    bool missingOrError_ = false;
    juce::String fileName_;
    juce::String statusText_;

    juce::Rectangle<float> waveBounds_;
    juce::TextButton playBtn_{"Play"};
    juce::TextButton stopBtn_{"Stop"};
    juce::ToggleButton loopBtn_{"Loop"};
    juce::TextButton loadBtn_{"Load..."};

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(InlineAudioPlayerNodeView)
};

} // namespace plugit::editor
