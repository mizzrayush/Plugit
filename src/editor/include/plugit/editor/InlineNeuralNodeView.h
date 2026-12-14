#pragma once
#include "plugit/runtime/PlugitAudioProcessor.h"
#include <juce_gui_basics/juce_gui_basics.h>
#include <cstdint>
#include <functional>
#include <vector>

namespace plugit::editor {

// Phase 7 Section M (7.184): inline neural model card displaying model name,
// architecture badge (WaveNet / LSTM / AIDA-X / RTNeural), SR match status,
// and calibrated input/output meters with zero child overlap.
class InlineNeuralNodeView final : public juce::Component,
                                   private juce::Timer {
public:
    InlineNeuralNodeView(runtime::PlugitAudioProcessor& processor, uint64_t nodeId);
    ~InlineNeuralNodeView() override;

    std::function<void(uint64_t)> onRequestLoadModel;

    void paint(juce::Graphics& g) override;
    void resized() override;

    void refreshNow() { refreshFromModel(); }
    [[nodiscard]] bool hasAnyChildOverlap() const noexcept;
    [[nodiscard]] std::vector<juce::Rectangle<int>> childBoundsForTest() const;
    [[nodiscard]] juce::String modelTitleText() const noexcept { return nameLbl_.getText(); }
    [[nodiscard]] juce::String archBadgeText() const noexcept { return archLbl_.getText(); }

private:
    void timerCallback() override;
    void refreshFromModel();

    runtime::PlugitAudioProcessor& processor_;
    uint64_t nodeId_ = 0;

    float inPeak_ = 0.0f;
    float outPeak_ = 0.0f;
    double modelSr_ = 48000.0;
    double hostSr_ = 48000.0;
    bool hasError_ = false;
    juce::String errorMsg_;

    juce::Label nameLbl_{"", "No Model Loaded"};
    juce::Label archLbl_{"", "NEURAL"};
    juce::Label srLbl_{"", "48k OK"};
    juce::TextButton loadBtn_{"Load..."};
    juce::Rectangle<float> meterBounds_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(InlineNeuralNodeView)
};

} // namespace plugit::editor
