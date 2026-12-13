#pragma once
#include "plugit/runtime/PlugitAudioProcessor.h"
#include <juce_gui_basics/juce_gui_basics.h>
#include <array>
#include <filesystem>

namespace plugit::editor {

// Phase 7 (7.71, 7.82): compact inline strip for `util.recorder`. It only
// reads the node's lock-free atomics/meter ring on the message thread; the
// audio path is untouched.
class InlineRecorderNodeView final : public juce::Component,
                                     private juce::Timer {
public:
    InlineRecorderNodeView(runtime::PlugitAudioProcessor& processor, uint64_t nodeId);
    ~InlineRecorderNodeView() override;

    void paint(juce::Graphics& g) override;
    void resized() override;

    void refreshNow() { refreshFromModel(); }
    [[nodiscard]] std::filesystem::path revealFilePath() const { return fullFilePath_; }
    [[nodiscard]] const std::array<float, 32>& meterBins() const noexcept { return meterBins_; }

private:
    void timerCallback() override;
    void refreshFromModel();

    runtime::PlugitAudioProcessor& processor_;
    uint64_t nodeId_ = 0;
    bool recording_ = false;
    double elapsed_ = 0.0;
    float currentPeak_ = 0.0f;
    std::array<float, 32> meterBins_{};
    std::filesystem::path fullFilePath_;
    juce::String fileName_;
    juce::TextButton revealBtn_{"Reveal File"};
};

} // namespace plugit::editor
