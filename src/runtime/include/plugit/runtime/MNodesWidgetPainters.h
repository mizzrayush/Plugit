#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "plugit/core/VisualTelemetry.h"
#include "plugit/model/PatchDocument.h"
#include "plugit/model/SceneModel.h"
#include <array>
#include <string_view>

namespace plugit::runtime {

class PlugitAudioProcessor;

class MNodesWidgetPainters {
public:
    static bool isMNodesKnobStyle(std::string_view style) noexcept;

    static void paintMNodesKnob(
        juce::Graphics& g,
        juce::Rectangle<float> bounds,
        std::string_view style,
        float normVal,
        const juce::String& label,
        const juce::String& valueStr,
        juce::Colour accent,
        juce::Colour bg,
        juce::Colour textCol,
        const model::SceneModel* sceneOpt);

    static void paintMetalToggle(
        juce::Graphics& g,
        juce::Rectangle<float> bounds,
        bool isOn,
        const juce::String& label,
        juce::Colour accent,
        juce::Colour bg,
        juce::Colour textCol,
        const model::SceneModel* sceneOpt);

    static void paintBeveled3DKeyboard(
        juce::Graphics& g,
        juce::Rectangle<float> bounds,
        juce::Colour accent,
        const model::SceneModel* sceneOpt,
        int activeMidiNote,
        const std::array<bool, 128>* heldNotes);

    static void paintPanelChromeAccents(
        juce::Graphics& g,
        float w,
        float h,
        const model::SceneModel& scene);

    static void paintRadialStepSequencer(
        juce::Graphics& g,
        juce::Rectangle<float> bounds,
        const model::SceneWidgetModel& w,
        const PlugitAudioProcessor& processor,
        const model::SceneModel& scene,
        juce::Colour accent,
        juce::Colour textCol,
        float animPhaseSec);

    [[nodiscard]] static bool hitTestRadialStepSequencer(
        juce::Rectangle<float> bounds,
        juce::Point<float> pt,
        int ringCount,
        int stepCount,
        int& outRing,
        int& outStep) noexcept;

    static void paintStepperWidget(
        juce::Graphics& g,
        juce::Rectangle<float> bounds,
        const model::SceneWidgetModel& w,
        const model::SceneModel& scene,
        const juce::String& label,
        const juce::String& formattedVal,
        juce::Colour accent,
        juce::Colour bg,
        juce::Colour textCol);

    static void paintLedReadout(
        juce::Graphics& g,
        juce::Rectangle<float> bounds,
        const model::SceneWidgetModel& w,
        const model::SceneModel& scene,
        const juce::String& label,
        const juce::String& formattedVal,
        juce::Colour accent,
        juce::Colour bg,
        juce::Colour textCol);

    static void paintAnalogVuDual(
        juce::Graphics& g,
        juce::Rectangle<float> bounds,
        const model::SceneWidgetModel& w,
        const model::SceneModel& scene,
        const juce::String& label,
        float rmsL,
        float rmsR,
        juce::Colour accent,
        juce::Colour bg,
        juce::Colour textCol);

    static void paintTapeReelMeter(
        juce::Graphics& g,
        juce::Rectangle<float> bounds,
        const model::SceneWidgetModel& w,
        const model::SceneModel& scene,
        const juce::String& label,
        float rmsL,
        float rmsR,
        float animPhaseSec,
        juce::Colour accent,
        juce::Colour bg,
        juce::Colour textCol);

    static void punchRoundedRectCutout(
        juce::Image& overlayImg,
        juce::Rectangle<float> pxRect,
        float radiusPx) noexcept;

    static void paintInsetShaderViewport(
        juce::Graphics& g,
        juce::Rectangle<float> bounds,
        const model::SceneWidgetModel& w,
        const model::SceneModel& scene,
        const core::VisualTelemetryFrame* tele,
        float animPhaseSec,
        juce::Colour accent,
        juce::Colour textCol,
        bool gpuInsetActive = false,
        juce::Image* overlayImg = nullptr,
        juce::AffineTransform sceneToPx = {});

    static void paintInsetViewport3D(
        juce::Graphics& g,
        juce::Rectangle<float> bounds,
        const model::SceneWidgetModel& w,
        const model::SceneModel& scene,
        const PlugitAudioProcessor& processor,
        float animPhaseSec,
        juce::Colour accent,
        juce::Colour textCol,
        bool gpuInsetActive = false,
        juce::Image* overlayImg = nullptr,
        juce::AffineTransform sceneToPx = {});

    static void paintInsetScriptCanvas(
        juce::Graphics& g,
        juce::Rectangle<float> bounds,
        const model::SceneWidgetModel& w,
        const model::PatchDocument& doc,
        const model::SceneModel& scene,
        const core::VisualTelemetryFrame* tele,
        juce::Colour accent,
        juce::Colour textCol,
        bool gpuView3DActive = false,
        juce::Image* overlayImg = nullptr,
        juce::AffineTransform sceneToPx = {});
};

} // namespace plugit::runtime
