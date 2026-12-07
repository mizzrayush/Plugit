#pragma once
#include "plugit/model/PatchDocument.h"
#include <juce_gui_basics/juce_gui_basics.h>

namespace plugit::editor {

// Phase 6B Interactive Graphical Inline Editors for NodeCanvasComponent:
// - 8-track Drum Grid w/ GM labels & playhead (seq.drum_grid8)
// - 16/32-step Sequencer & Arp grid w/ velocity bars & live cursor (seq.step_seq16..midi.arp_pro)
// - 64-slot (8x8) Clip Track Launcher Grid (sampler.clip_track) & 16-pad Drum Bank (sampler.drum_pad16)
// - 100-Partial Additive & Partials Bar Editor (inst.additive, sampler.partials, ana.spectrum_fft)
// - 16-Breakpoint MSEG Envelope Editor w/ draggable handle (mod.mseg_env)
// - 52-Curve Shaper & Wide LFO Graph w/ preset name badge (mod.lfo_wide, mod.curve_shaper, fx.waveshaper_curve, fx.wavefolder_pro)
// - 4-Band Parametric / 10-Band Graphic / Tilt EQ True Biquad |H(e^{jw})| Bode Curve (flt.parametric_eq4, flt.graphic_eq10, flt.tilt_eq)
// - EDO 5..72 Microtonal Scala Keyboard (ui.scala_keyboard, mod.quantizer_edo, mod.just_intonation, mod.scala_mapper)
class InlineNodeEditors6B {
public:
    [[nodiscard]] static bool handlesNode(std::string_view typeId) noexcept;
    [[nodiscard]] static float inlineHeight(std::string_view typeId) noexcept;

    static bool paint(juce::Graphics& g,
                      const model::NodeModel& node,
                      juce::Rectangle<float> inner,
                      juce::Colour accent);

    static bool handleMouse(model::PatchDocument& doc,
                            const model::NodeModel& node,
                            juce::Rectangle<float> inner,
                            juce::Point<float> worldPos,
                            bool isInitialClick,
                            int& activeHandle);

private:
    static bool paintPart2(juce::Graphics& g,
                           const model::NodeModel& node,
                           juce::Rectangle<float> inner,
                           juce::Colour accent,
                           bool hasTele,
                           const core::NodeVisualTelemetry& tele);

    static bool handleMousePart2(model::PatchDocument& doc,
                                 const model::NodeModel& node,
                                 juce::Rectangle<float> inner,
                                 juce::Point<float> worldPos,
                                 bool isInitialClick,
                                 int& activeHandle);

    static bool paintPart3(juce::Graphics& g,
                           const model::NodeModel& node,
                           juce::Rectangle<float> inner,
                           juce::Colour accent,
                           bool hasTele,
                           const core::NodeVisualTelemetry& tele);

    static bool handleMousePart3(model::PatchDocument& doc,
                                 const model::NodeModel& node,
                                 juce::Rectangle<float> inner,
                                 juce::Point<float> worldPos,
                                 bool isInitialClick,
                                 int& activeHandle);
};

} // namespace plugit::editor
