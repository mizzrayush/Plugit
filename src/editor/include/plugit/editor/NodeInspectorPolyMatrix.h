#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "plugit/core/VoiceAllocator.h"
#include "plugit/runtime/PlugitAudioProcessor.h"

namespace plugit::editor {

// Live 32-voice / 32-parallel-copy Telemetry Matrix widget docked inside NodeInspectorComponent
// when inspecting core.poly_container, mod.poly_module, or mod.parallel_module.
class NodeInspectorPolyMatrix final : public juce::Component, private juce::Timer {
public:
    explicit NodeInspectorPolyMatrix(runtime::PlugitAudioProcessor& processor);
    ~NodeInspectorPolyMatrix() override;

    void setTargetNodeId(uint64_t nodeId);
    void paint(juce::Graphics& g) override;
    void resized() override;

private:
    void timerCallback() override;

    runtime::PlugitAudioProcessor& processor_;
    uint64_t nodeId_ = 0;
    core::PolyVoiceSummary summary_{};
    bool isParallel_ = false;
    bool hasSummary_ = false;
    juce::Label titleLbl_{"", "LIVE VOICE / COPY MATRIX (32v)"};
    juce::TextButton panicBtn_{"MIDI Panic"};
};

} // namespace plugit::editor
