#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include "plugit/runtime/ScenePerformComponent.h"

namespace plugit::runtime {

class PlugitAudioProcessor;

class PlugitPerformEditor : public juce::AudioProcessorEditor {
public:
    explicit PlugitPerformEditor(PlugitAudioProcessor& processor);
    ~PlugitPerformEditor() override = default;

    void paint(juce::Graphics& g) override;
    void resized() override;

private:
    PlugitAudioProcessor& processor_;
    ScenePerformComponent performView_;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(PlugitPerformEditor)
};

} // namespace plugit::runtime
