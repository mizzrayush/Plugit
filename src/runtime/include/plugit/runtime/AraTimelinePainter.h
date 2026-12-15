#pragma once
#include "plugit/model/SceneModel.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include <juce_gui_basics/juce_gui_basics.h>

namespace plugit::runtime {

struct AraTimelineHitResult {
    enum class Zone {
        None = 0,
        ToolbarModePitch,
        ToolbarModeWarp,
        ToolbarSnapScale,
        ToolbarQuantizeWarp,
        ToolbarPlayStop,
        ToolbarDemoClip,
        ToolbarLoadFile,
        ToolSelectPitch,
        ToolSelectVibrato,
        ToolSelectFormant,
        ToolSelectGain,
        ToolSelectSplit,
        ToolSelectWarp,
        ToolUndo,
        ToolRedo,
        ToolHarmonyPreset,
        ToolExportMidi,
        ToolExportWav,
        PianoGutter,
        VScrollbar,
        HScrollbar,
        RulerScrub,
        NoteBlob,
        WarpMarker
    };
    Zone zone = Zone::None;
    uint64_t itemId = 0;
};

class AraTimelinePainter {
public:
    static void paintTimeline(
        juce::Graphics& g,
        juce::Rectangle<float> bounds,
        const model::SceneWidgetModel& w,
        const model::SceneModel& scene,
        const PlugitAudioProcessor& processor,
        float animPhaseSec);

    [[nodiscard]] static AraTimelineHitResult hitTest(
        juce::Rectangle<float> bounds,
        juce::Point<float> scenePt,
        const PlugitAudioProcessor& processor);

    static bool handleMouseDown(
        juce::Component& owner,
        PlugitAudioProcessor& processor,
        const model::SceneWidgetModel& w,
        juce::Rectangle<float> bounds,
        const juce::MouseEvent& e,
        juce::Point<float> sp);

    static bool handleMouseDrag(
        PlugitAudioProcessor& processor,
        const model::SceneWidgetModel& w,
        juce::Rectangle<float> bounds,
        const juce::MouseEvent& e,
        juce::Point<float> sp,
        juce::Point<float> dragStartScene,
        float dragStartBaseVal);

    static bool handleMouseUp(
        PlugitAudioProcessor& processor,
        const model::SceneWidgetModel& w);

    static bool handleDoubleClick(
        PlugitAudioProcessor& processor,
        juce::Rectangle<float> bounds,
        juce::Point<float> sp);

    static bool handleWheel(
        PlugitAudioProcessor& processor,
        const juce::MouseEvent& e,
        const juce::MouseWheelDetails& wheel);
};

class AraInspectorOverlay {
public:
    static constexpr float kHeaderH = 26.0f;
    static constexpr float kToolStripH = 22.0f;
    static constexpr float kRulerH = 18.0f;
    static constexpr float kFooterH = 22.0f;
    static constexpr float kPianoW = 40.0f;

    [[nodiscard]] static juce::Rectangle<float> computeGridArea(juce::Rectangle<float> bounds) noexcept
    {
        return bounds
            .withTrimmedTop(kHeaderH + kToolStripH + kRulerH)
            .withTrimmedBottom(kFooterH)
            .withTrimmedLeft(kPianoW)
            .reduced(2.0f);
    }

    static void paintToolStrip(
        juce::Graphics& g,
        juce::Rectangle<float> bounds,
        const model::SceneModel& scene,
        const PlugitAudioProcessor& processor,
        juce::Colour accent);

    static void paintChordTrackStrip(
        juce::Graphics& g,
        juce::Rectangle<float> rulerRect,
        juce::Rectangle<float> grid,
        const core::ara::AraRenderedClip& clip,
        const PlugitAudioProcessor& processor,
        const model::SceneModel& scene);

    static void paintFooterInspector(
        juce::Graphics& g,
        juce::Rectangle<float> bounds,
        const model::SceneModel& scene,
        const PlugitAudioProcessor& processor,
        juce::Colour accent);

    [[nodiscard]] static AraTimelineHitResult hitTestToolStrip(
        juce::Rectangle<float> bounds,
        juce::Point<float> scenePt);
};

} // namespace plugit::runtime
