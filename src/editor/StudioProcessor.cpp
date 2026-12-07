#include "plugit/editor/StudioProcessor.h"
#include "plugit/editor/StudioEditor.h"
#include "plugit/nodes/CoreNodes.h"

namespace plugit::editor {

StudioProcessor::StudioProcessor()
    : runtime::PlugitAudioProcessor(runtime::RuntimeConfig{
          .pluginName = "Plugit",
          .isSynth = true,
          .acceptsMidi = true,
          .producesMidi = true,
          .isMidiEffect = false,
          .useStudio128Slots = false, // ADR-005: Studio runs Standalone-only; Direct Export maps exact parameters
      })
{
    nodes::registerAllBuiltinNodes(registry_);
    patchDoc_.loadDefaultSubtractiveSynth(registry_);
}

juce::AudioProcessorEditor* StudioProcessor::createEditor()
{
    return new StudioEditor(*this);
}

} // namespace plugit::editor
