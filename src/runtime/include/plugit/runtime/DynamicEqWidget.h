#pragma once
#include "plugit/model/PatchDocument.h"
#include "plugit/model/SceneModel.h"
#include <juce_gui_basics/juce_gui_basics.h>
#include <array>
#include <cstdint>

namespace plugit::runtime {

class PlugitAudioProcessor;

struct DynamicEqInteractionState {
    uint64_t widgetId = 0;
    int selectedBand = -1;
    int hoveredBand = -1;
    int draggingBand = -1;
    int activeBarControl = -1; // 0=Freq, 1=Gain, 2=Q, 3=DynRange, 4=Thresh
    float barDragStartY = 0.0f;
    float barDragStartVal = 0.0f;
    int spectrumSource = 0; // 0=POST, 1=PRE, 2=SC
    bool spectrumFreeze = false;
    std::array<float, 128> frozenSpectrum{};
    bool hasFrozenSpectrum = false;
    int tiltMode = 1; // 0=0 dB/oct, 1=3 dB/oct, 2=4.5 dB/oct
};

// Pure rendering + interaction helpers for SceneWidgetKind::DynamicEq ("Pro-Q 4" style 24-band EQ).
namespace DynamicEqWidget {

[[nodiscard]] float freqToNormX(float freqHz) noexcept;
[[nodiscard]] float normXToFreq(float normX) noexcept;
[[nodiscard]] float gainDbToNormY(float gainDb) noexcept;
[[nodiscard]] float normYToGainDb(float normY) noexcept;

void paint(
    juce::Graphics& g,
    const juce::Rectangle<float>& bounds,
    const model::SceneWidgetModel& widget,
    const model::PatchDocument& doc,
    const DynamicEqInteractionState& state);

[[nodiscard]] int hitTestBand(
    const juce::Rectangle<float>& bounds,
    juce::Point<float> scenePt,
    const model::PatchDocument& doc,
    uint64_t eqNodeId);

bool handleDoubleClick(
    PlugitAudioProcessor& proc,
    const juce::Rectangle<float>& bounds,
    juce::Point<float> scenePt,
    const model::SceneWidgetModel& widget,
    DynamicEqInteractionState& state);

bool handleMouseDown(
    PlugitAudioProcessor& proc,
    juce::Component& owner,
    const juce::Rectangle<float>& bounds,
    juce::Point<float> scenePt,
    bool isRightClick,
    const model::SceneWidgetModel& widget,
    DynamicEqInteractionState& state);

bool handleMouseDrag(
    PlugitAudioProcessor& proc,
    const juce::Rectangle<float>& bounds,
    juce::Point<float> scenePt,
    const model::SceneWidgetModel& widget,
    DynamicEqInteractionState& state);

bool handleMouseWheel(
    PlugitAudioProcessor& proc,
    const juce::Rectangle<float>& bounds,
    juce::Point<float> scenePt,
    float deltaY,
    bool shiftHeld,
    const model::SceneWidgetModel& widget,
    DynamicEqInteractionState& state);

} // namespace DynamicEqWidget

} // namespace plugit::runtime
