#pragma once
#include "plugit/runtime/PlugitAudioProcessor.h"
#include <juce_gui_basics/juce_gui_basics.h>
#include <cstdint>
#include <vector>

namespace plugit::editor {

// Phase 7 Section L (7.176): inline pitch/formant & YIN auto-tune telemetry card for `fx.stretch_pitch`.
class InlineStretchNodeView final : public juce::Component,
                                    private juce::Timer {
public:
    InlineStretchNodeView(runtime::PlugitAudioProcessor& processor, uint64_t nodeId);
    ~InlineStretchNodeView() override;

    void paint(juce::Graphics& g) override;
    void resized() override;

    void refreshNow() { refreshFromModel(); }
    [[nodiscard]] bool hasAnyChildOverlap() const noexcept;
    [[nodiscard]] std::vector<juce::Rectangle<int>> childBoundsForTest() const;
    [[nodiscard]] juce::String noteSummaryText() const noexcept { return noteLbl_.getText(); }

private:
    void timerCallback() override;
    void refreshFromModel();

    runtime::PlugitAudioProcessor& processor_;
    uint64_t nodeId_ = 0;

    float detectedMidi_ = 60.0f;
    float targetMidi_ = 60.0f;
    float corrCents_ = 0.0f;
    float formantShift_ = 0.0f;
    bool autoTune_ = false;
    bool formantLock_ = true;

    juce::Label noteLbl_{"", "C4 -> C4 (+0 ct)"};
    juce::Label badgeLbl_{"", "Formant Lock"};
    juce::TextButton autoTuneBtn_{"Auto-Tune"};
    juce::Rectangle<float> meterBounds_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(InlineStretchNodeView)
};

} // namespace plugit::editor
