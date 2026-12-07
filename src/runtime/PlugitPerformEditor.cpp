#include "plugit/runtime/PlugitPerformEditor.h"
#include "plugit/runtime/PlugitAudioProcessor.h"

namespace plugit::runtime {

PlugitPerformEditor::PlugitPerformEditor(PlugitAudioProcessor& processor)
    : AudioProcessorEditor(&processor)
    , processor_(processor)
    , performView_(processor)
{
    addAndMakeVisible(performView_);
    setResizable(true, true);
    setResizeLimits(640, 380, 3840, 2160);
    setSize(940, 520);
}

void PlugitPerformEditor::paint(juce::Graphics& g)
{
    g.fillAll(juce::Colour(0xff12151c));
}

void PlugitPerformEditor::resized()
{
    performView_.setBounds(getLocalBounds());
}

} // namespace plugit::runtime
