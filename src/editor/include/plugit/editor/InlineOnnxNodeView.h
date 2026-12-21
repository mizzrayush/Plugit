#pragma once
#include "plugit/runtime/PlugitAudioProcessor.h"
#include <juce_gui_basics/juce_gui_basics.h>
#include <cstdint>
#include <functional>
#include <vector>

namespace plugit::editor {

// Inline card for ml.onnx_runtime displaying model name, ONNX badge, IO kind,
// latency, underrun count, input/output meters, and Load... button with zero overlap.
class InlineOnnxNodeView final : public juce::Component,
                                 private juce::Timer {
public:
    InlineOnnxNodeView(runtime::PlugitAudioProcessor& processor, uint64_t nodeId);
    ~InlineOnnxNodeView() override;

    std::function<void(uint64_t)> onRequestLoadModel;

    void paint(juce::Graphics& g) override;
    void resized() override;

    void refreshNow() { refreshFromModel(); }
    [[nodiscard]] bool hasAnyChildOverlap() const noexcept;
    [[nodiscard]] std::vector<juce::Rectangle<int>> childBoundsForTest() const;
    [[nodiscard]] juce::String modelTitleText() const noexcept { return nameLbl_.getText(); }
    [[nodiscard]] juce::String badgeText() const noexcept { return badgeLbl_.getText(); }

private:
    void timerCallback() override;
    void refreshFromModel();

    runtime::PlugitAudioProcessor& processor_;
    uint64_t nodeId_ = 0;

    float inPeak_ = 0.0f;
    float outPeak_ = 0.0f;
    bool hasError_ = false;
    juce::String errorMsg_;

    juce::Label nameLbl_{"", "No Model Loaded"};
    juce::Label badgeLbl_{"", "ONNX"};
    juce::Label infoLbl_{"", "Drop .onnx"};
    juce::Label statsLbl_{"", "1024 smp | 0 ur"};
    juce::TextButton loadBtn_{"Load..."};
    juce::Rectangle<float> meterBounds_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(InlineOnnxNodeView)
};

} // namespace plugit::editor
