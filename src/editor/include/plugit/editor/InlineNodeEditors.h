#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "plugit/model/PatchDocument.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include <string_view>

namespace plugit::editor {

enum class InlineNodeKind : uint8_t {
    None = 0,
    FilterBode,
    EnvelopeAdsr,
    LfoWaveform,
    DynamicsCurve,
    OscillatorWave,
    SamplerZone,
    ScalaKeys,
    SequencerGrid,
    UiWidgetInline,
    SceneLivePreview,
    MaterialPreviewSphere,
    Vst3PluginCard,
    DatitLiveEditor
};

[[nodiscard]] InlineNodeKind classifyInlineNode(std::string_view typeId) noexcept;
[[nodiscard]] float inlineHeightForNode(std::string_view typeId) noexcept;
[[nodiscard]] bool nodeHasAssetPicker(std::string_view typeId) noexcept;

class InlineNodePainter {
public:
    static void paintInlineWidget(
        juce::Graphics& g,
        const model::NodeModel& node,
        juce::Rectangle<float> rect,
        runtime::PlugitAudioProcessor* processor = nullptr);

    // Handles mouse down/drag inside node.inlineRect; activeHandle tracks per-control locks across drag
    static bool handleInlineDrag(
        runtime::PlugitAudioProcessor& processor,
        model::PatchDocument& activeDoc,
        const model::NodeModel& node,
        juce::Rectangle<float> rect,
        juce::Point<float> worldPos,
        bool isInitialClick,
        int& activeHandle);

    // Sub-painter split cleanly for waveforms, .wav/.scl assets & step sequencers
    static void paintWaveformOrAssetWidget(
        juce::Graphics& g,
        const model::NodeModel& node,
        juce::Rectangle<float> inner,
        juce::Colour accent,
        InlineNodeKind kind);

    static bool handleSequencerOrScalaClick(
        model::PatchDocument& doc,
        const model::NodeModel& node,
        juce::Rectangle<float> inner,
        juce::Point<float> worldPos,
        bool isInitialClick);
};

} // namespace plugit::editor
