#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "plugit/runtime/PlugitAudioProcessor.h"
#include <cstdint>
#include <vector>

namespace plugit::editor {

class InlineAraNodeView final : public juce::Component,
                                private juce::Timer {
public:
    InlineAraNodeView(runtime::PlugitAudioProcessor& processor, uint64_t nodeId);
    ~InlineAraNodeView() override;

    void paint(juce::Graphics& g) override;
    void resized() override;
    void mouseDoubleClick(const juce::MouseEvent&) override;
    [[nodiscard]] std::vector<juce::Rectangle<int>> childBoundsForTest() const;
    [[nodiscard]] bool hasAnyChildOverlap() const noexcept;

private:
    void timerCallback() override;

    runtime::PlugitAudioProcessor& processor_;
    uint64_t nodeId_ = 0;
    juce::Label statusLbl_{"", "ARA2 Idle"};
    juce::TextButton demoBtn_{"Demo"};
    juce::TextButton playBtn_{"Play"};
    juce::TextButton snapBtn_{"Snap"};

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(InlineAraNodeView)
};

} // namespace plugit::editor
