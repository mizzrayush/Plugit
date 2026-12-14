#pragma once
#include "plugit/core/dsp/LinearPhaseEqKernel.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include <juce_gui_basics/juce_gui_basics.h>
#include <array>
#include <cstdint>
#include <vector>

namespace plugit::editor {

// Phase 7 Section K (7.169): interactive 8-band frequency response & draggable handle view
// for `flt.linear_phase_eq` embedded on the infinite Patch Canvas.
class InlineLinearPhaseEqView final : public juce::Component,
                                      private juce::Timer {
public:
    InlineLinearPhaseEqView(runtime::PlugitAudioProcessor& processor, uint64_t nodeId);
    ~InlineLinearPhaseEqView() override;

    void paint(juce::Graphics& g) override;
    void resized() override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseDrag(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;

    void refreshNow() { refreshFromModel(); }
    void dragBandForTest(size_t bandIdx, float freqHz, float gainDb);
    [[nodiscard]] bool hasAnyChildOverlap() const noexcept;
    [[nodiscard]] std::vector<juce::Rectangle<int>> childBoundsForTest() const;
    [[nodiscard]] int selectedBand() const noexcept { return selectedBand_; }
    [[nodiscard]] int activeMode() const noexcept { return mode_; }

private:
    void timerCallback() override;
    void refreshFromModel();
    [[nodiscard]] float freqToX(float hz) const noexcept;
    [[nodiscard]] float gainToY(float db) const noexcept;
    [[nodiscard]] float xToFreq(float x) const noexcept;
    [[nodiscard]] float yToGain(float y) const noexcept;
    void applyBandFreqGain(size_t band, float freqHz, float gainDb, bool undoCheckpoint);

    runtime::PlugitAudioProcessor& processor_;
    uint64_t nodeId_ = 0;

    std::array<core::dsp::EqBandSpec, core::dsp::LinearPhaseEqKernel::kNumBands> bands_{};
    int mode_ = 2;
    uint32_t latencySamples_ = 256;
    double sampleRate_ = 48000.0;
    int selectedBand_ = 2;
    int draggingBand_ = -1;

    juce::Rectangle<float> plotBounds_;
    juce::TextButton modeBtn_{"Linear-Phase"};
    juce::Label latencyLbl_{"", "PDC: 256 spl"};

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(InlineLinearPhaseEqView)
};

} // namespace plugit::editor
