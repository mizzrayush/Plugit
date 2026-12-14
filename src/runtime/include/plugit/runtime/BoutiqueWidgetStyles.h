#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "plugit/core/VisualTelemetry.h"
#include "plugit/model/SceneModel.h"

namespace plugit::runtime {

class BoutiqueWidgetStyles {
public:
    static void paintKnob3DCeramic(
        juce::Graphics& g,
        juce::Rectangle<float> bounds,
        juce::Colour accent,
        juce::Colour textCol,
        const juce::String& label,
        const juce::String& valueStr,
        float normVal,
        const model::SceneModel* sceneOpt);

    static void paintSegmentedBarSlider(
        juce::Graphics& g,
        juce::Rectangle<float> bounds,
        juce::Colour accent,
        juce::Colour textCol,
        const juce::String& label,
        const juce::String& valueStr,
        float normVal,
        bool vertical,
        const model::SceneModel* sceneOpt);

    static void paintHairlineSlider(
        juce::Graphics& g,
        juce::Rectangle<float> bounds,
        juce::Colour accent,
        juce::Colour textCol,
        const juce::String& label,
        const juce::String& valueStr,
        float normVal,
        bool vertical,
        const model::SceneModel* sceneOpt);

    static void paintPillToggle(
        juce::Graphics& g,
        juce::Rectangle<float> bounds,
        juce::Colour accent,
        juce::Colour bg,
        juce::Colour textCol,
        const juce::String& label,
        bool isOn,
        const model::SceneModel* sceneOpt);

    static void paintThemeMatchedKeyboard(
        juce::Graphics& g,
        juce::Rectangle<float> bounds,
        const std::string& keyboardStyle,
        juce::Colour accent,
        const model::SceneModel* sceneOpt,
        int activeMidiNote,
        const std::array<bool, 128>* heldNotes);

    static void paintChordStripWidget(
        juce::Graphics& g,
        const model::SceneWidgetModel& w,
        float normVal,
        juce::Colour accent,
        juce::Colour bg,
        juce::Colour textCol,
        const model::SceneModel* sceneOpt);

    static void paintStepLaneGridWidget(
        juce::Graphics& g,
        const model::SceneWidgetModel& w,
        juce::Colour accent,
        juce::Colour bg,
        juce::Colour textCol,
        const core::VisualTelemetryFrame* tele,
        const model::SceneModel* sceneOpt,
        int playStepOverride = -1);
};

} // namespace plugit::runtime
