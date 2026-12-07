#include "plugit/editor/StudioProcessor.h"

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new plugit::editor::StudioProcessor();
}
