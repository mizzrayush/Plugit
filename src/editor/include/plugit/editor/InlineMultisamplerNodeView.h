#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "plugit/runtime/PlugitAudioProcessor.h"
#include <cstdint>
#include <functional>

namespace plugit::editor {

class InlineMultisamplerNodeView final : public juce::Component,
                                         private juce::Timer {
public:
    InlineMultisamplerNodeView(runtime::PlugitAudioProcessor& processor, uint64_t nodeId);
    ~InlineMultisamplerNodeView() override { stopTimer(); }

    void paint(juce::Graphics& g) override;
    void resized() override;
    void visibilityChanged() override;

    [[nodiscard]] bool hasAnyChildOverlap() const noexcept;

    std::function<void(uint64_t)> onRequestLoadLibrary;
    std::function<void(uint64_t)> onRequestOpenZoneEditor;

private:
    void timerCallback() override { refreshFromNode(); }
    void refreshFromNode();

    runtime::PlugitAudioProcessor& processor_;
    uint64_t nodeId_ = 0;

    juce::Label titleLbl_;
    juce::Label statsLbl_;
    juce::TextButton loadBtn_{"Load..."};
    juce::TextButton zonesBtn_{"Zones..."};

    float peak_ = 0.0f;
    int loadState_ = 0;
    int regions_ = 0;
    int activeVoices_ = 0;
    float ramMb_ = 0.0f;
};

} // namespace plugit::editor
