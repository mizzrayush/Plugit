#pragma once
#include "plugit/runtime/PlugitAudioProcessor.h"

namespace plugit::editor {

class StudioProcessor : public runtime::PlugitAudioProcessor {
public:
    StudioProcessor();
    ~StudioProcessor() override = default;

    juce::AudioProcessorEditor* createEditor() override;
};

} // namespace plugit::editor
