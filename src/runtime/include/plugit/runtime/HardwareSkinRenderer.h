#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "plugit/core/VisualTelemetry.h"
#include "plugit/model/SceneModel.h"

namespace plugit::runtime {

class HardwareSkinRenderer {
public:
    static void paintPanelHeaderAndChrome(
        juce::Graphics& g,
        const model::SceneModel& scene,
        const juce::String& title);

    static void paintSkinnedKnob(
        juce::Graphics& g,
        juce::Rectangle<float> bounds,
        model::SceneSkinPreset skin,
        juce::Colour accent,
        juce::Colour bg,
        juce::Colour textCol,
        const juce::String& label,
        const juce::String& valueStr,
        float normVal,
        const model::SceneModel* sceneOpt = nullptr,
        std::string_view styleOverride = {});

    static void paintSkinnedSlider(
        juce::Graphics& g,
        juce::Rectangle<float> bounds,
        model::SceneSkinPreset skin,
        juce::Colour accent,
        juce::Colour bg,
        juce::Colour textCol,
        const juce::String& label,
        float normVal,
        bool vertical,
        const model::SceneModel* sceneOpt = nullptr,
        const juce::String& valueStr = {},
        std::string_view styleOverride = {});

    static void paintNeedleVuMeter(
        juce::Graphics& g,
        juce::Rectangle<float> bounds,
        juce::Colour accent,
        juce::Colour bg,
        juce::Colour textCol,
        float peakLeft,
        float peakRight,
        const juce::String& label,
        const juce::String& fontName);

    static void paintShaderOrbWidget(
        juce::Graphics& g,
        juce::Rectangle<float> bounds,
        juce::Colour accent,
        float normX,
        float normY,
        const core::VisualTelemetryFrame& tele,
        float phaseSec,
        const juce::String& label);

    static void paintSpectrumAnalyzerWidget(
        juce::Graphics& g,
        juce::Rectangle<float> bounds,
        juce::Colour accent,
        const core::VisualTelemetryFrame& tele,
        const juce::String& label,
        uint32_t bgOverrideArgb = 0,
        bool drawCrtBezel = false);

    static void paintTabRackWidget(
        juce::Graphics& g,
        const model::SceneWidgetModel& w,
        int activePage,
        juce::Colour accent,
        juce::Colour bg);

    static void paintDiceButtonWidget(
        juce::Graphics& g,
        juce::Rectangle<float> bounds,
        juce::Colour accent,
        bool isPressed);
};

} // namespace plugit::runtime
