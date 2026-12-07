#include "plugit/editor/InlineNodeEditors6B.h"
#include "plugit/editor/PlugitLookAndFeel.h"
#include "plugit/core/dsp/CurvePresets52.h"
#include <algorithm>
#include <array>
#include <cmath>

namespace plugit::editor {
namespace {

float gp1(const model::NodeModel& n, const char* k, float fb) noexcept
{
    if (const auto it = n.params.find(k); it != n.params.end()) return it->second;
    if (n.processor) {
        for (const auto& pd : n.processor->getParameters()) {
            if (std::string_view(pd.id) == k) return pd.defaultValue;
        }
    }
    return fb;
}

} // namespace

bool InlineNodeEditors6B::handlesNode(std::string_view tid) noexcept
{
    return tid == "fx.waveshaper_curve" || tid == "fx.wavefolder_pro" || tid == "mod.curve_shaper"
        || tid == "mod.lfo_wide" || tid == "mod.mseg_env"
        || tid == "inst.additive" || tid == "sampler.partials" || tid == "ana.spectrum_fft"
        || tid == "seq.step_seq16" || tid == "seq.step_seq32" || tid == "seq.piano_roll_mini"
        || tid == "seq.drum_grid8" || tid == "seq.trigger_matrix" || tid == "midi.euclidean_midi" || tid == "midi.arp_pro"
        || tid == "flt.parametric_eq4" || tid == "flt.graphic_eq10" || tid == "flt.tilt_eq"
        || tid == "ui.scala_keyboard" || tid == "mod.quantizer_edo" || tid == "mod.just_intonation" || tid == "mod.scala_mapper"
        || tid == "sampler.clip_track" || tid == "sampler.drum_pad16"
        || tid == "fx.convolver" || tid == "fx.ir_loader" || tid == "fx.cabinet_sim"
        || tid == "comp.chord_lattice" || tid == "comp.groove_circle"
        || tid == "route.matrix_4x4" || tid == "route.matrix_8x8" || tid == "route.matrix_16x16" || tid == "route.vector_mix4"
        || tid == "sampler.multi_zone" || tid == "ana.cv_scope" || tid == "ana.phase_scope"
        || tid == "ana.print_console" || tid == "ana.lufs_meter" || tid == "ana.true_peak"
        || tid == "ana.correlation" || tid == "sys.cpu_meter_node";
}

float InlineNodeEditors6B::inlineHeight(std::string_view tid) noexcept
{
    if (tid == "sampler.clip_track" || tid == "seq.drum_grid8" || tid == "comp.groove_circle") return 92.0f;
    if (tid == "flt.parametric_eq4" || tid == "flt.graphic_eq10" || tid == "mod.mseg_env"
        || tid == "route.matrix_16x16" || tid == "route.vector_mix4") return 86.0f;
    if (tid == "inst.additive" || tid == "sampler.partials" || tid == "ana.spectrum_fft"
        || tid == "fx.convolver" || tid == "fx.ir_loader" || tid == "comp.chord_lattice"
        || tid == "ana.print_console") return 76.0f;
    if (tid == "ui.scala_keyboard" || tid == "mod.quantizer_edo" || tid == "mod.just_intonation" || tid == "mod.scala_mapper") return 68.0f;
    if (tid == "ana.lufs_meter" || tid == "ana.true_peak" || tid == "ana.correlation" || tid == "sys.cpu_meter_node") return 58.0f;
    if (handlesNode(tid)) return 72.0f;
    return 0.0f;
}

bool InlineNodeEditors6B::paint(juce::Graphics& g, const model::NodeModel& node, juce::Rectangle<float> inner, juce::Colour accent)
{
    const std::string_view tid = node.typeId;
    if (!handlesNode(tid))
        return false;

    core::NodeVisualTelemetry tele{};
    const bool hasTele = node.processor && node.processor->readVisualTelemetry(tele);

    // 1. 64-Slot Clip Track Launcher Grid (8x8 mini pads w/ scene row badge)
    if (tid == "sampler.clip_track") {
        const int active = static_cast<int>(std::round(gp1(node, "activeSlot", 0.0f)));
        const bool rec = gp1(node, "record", 0.0f) >= 0.5f;
        auto gridR = inner.withTrimmedBottom(12.0f);
        const float cw = gridR.getWidth() / 8.0f;
        const float ch = gridR.getHeight() / 8.0f;
        for (int r = 0; r < 8; ++r) {
            for (int c = 0; c < 8; ++c) {
                const int slot = r * 8 + c;
                const auto pad = juce::Rectangle<float>(gridR.getX() + c * cw + 0.8f, gridR.getY() + r * ch + 0.8f, cw - 1.6f, ch - 1.6f);
                const bool isAct = (slot == active);
                g.setColour(isAct ? (rec ? juce::Colour(0xffef4444) : accent) : juce::Colour(0xff14202b));
                g.fillRoundedRectangle(pad, 1.5f);
                if (isAct && hasTele) {
                    g.setColour(juce::Colours::white.withAlpha(0.85f));
                    g.fillEllipse(pad.getCentreX() - 1.8f, pad.getCentreY() - 1.8f, 3.6f, 3.6f);
                }
            }
        }
        g.setColour(juce::Colours::white.withAlpha(0.8f));
        g.setFont(9.0f);
        g.drawText("CLIP " + juce::String(active + 1) + "/64" + (rec ? "  [REC]" : "  [PLAY]"),
                   inner.withTop(inner.getBottom() - 11.0f), juce::Justification::centredLeft);
        return true;
    }

    // 2. 16-Pad Drum Sampler Bank (4x4 w/ GM drum labels)
    if (tid == "sampler.drum_pad16") {
        static constexpr const char* kPadNames[16] = {
            "KCK", "SNR", "CLP", "RIM", "CH", "OH", "LT", "HT",
            "CYM", "SHK", "PER", "COW", "SUB", "FX1", "FX2", "VOX"
        };
        const int sel = static_cast<int>(std::clamp(gp1(node, "position", 0.25f) * 15.99f, 0.0f, 15.0f));
        const float cw = inner.getWidth() / 4.0f;
        const float ch = inner.getHeight() / 4.0f;
        g.setFont(8.5f);
        for (int i = 0; i < 16; ++i) {
            const int r = i / 4, c = i % 4;
            const auto pad = juce::Rectangle<float>(inner.getX() + c * cw + 1.5f, inner.getY() + r * ch + 1.5f, cw - 3.0f, ch - 3.0f);
            g.setColour(i == sel ? accent : juce::Colour(0xff15222e));
            g.fillRoundedRectangle(pad, 2.5f);
            g.setColour(i == sel ? juce::Colours::black : juce::Colours::white.withAlpha(0.75f));
            g.drawText(kPadNames[i], pad, juce::Justification::centred);
        }
        return true;
    }

    // 3. 8-Track x 16-Step Drum Grid w/ Left Track Badges & Playhead Column
    if (tid == "seq.drum_grid8") {
        static constexpr const char* kTracks[8] = {"BD", "SD", "CH", "OH", "CP", "LT", "RM", "CY"};
        static constexpr std::array<uint16_t, 8> kMasks = {0x8888u, 0x0808u, 0xAAAAu, 0x0202u, 0x0410u, 0x2004u, 0x0108u, 0x4444u};
        const int steps = std::clamp(static_cast<int>(std::round(gp1(node, "steps", 16.0f))), 4, 16);
        const int liveStep = hasTele ? (tele.stage % steps) : -1;
        auto lblCol = inner.removeFromLeft(20.0f);
        const float cw = inner.getWidth() / static_cast<float>(steps);
        const float rh = inner.getHeight() / 8.0f;
        g.setFont(8.0f);
        for (int trk = 0; trk < 8; ++trk) {
            g.setColour(juce::Colours::white.withAlpha(0.62f));
            g.drawText(kTracks[trk], lblCol.getX(), inner.getY() + trk * rh, 18.0f, rh, juce::Justification::centredLeft);
            for (int st = 0; st < steps; ++st) {
                const bool on = (((kMasks[static_cast<size_t>(trk)] >> st) & 1u) != 0);
                const auto cell = juce::Rectangle<float>(inner.getX() + st * cw + 0.8f, inner.getY() + trk * rh + 0.8f, cw - 1.6f, rh - 1.6f);
                g.setColour(on ? accent.withAlpha(st == liveStep ? 1.0f : 0.72f)
                               : juce::Colour(st == liveStep ? 0xff223344u : 0xff111c26u));
                g.fillRect(cell);
            }
        }
        return true;
    }

    // 4. 16/32-Step Sequencer & Arp Grid w/ Velocity Bars & Live Cursor
    if (tid == "seq.step_seq16" || tid == "seq.step_seq32" || tid == "seq.piano_roll_mini"
        || tid == "seq.trigger_matrix" || tid == "midi.euclidean_midi" || tid == "midi.arp_pro") {
        const int steps = std::clamp(static_cast<int>(std::round(gp1(node, "steps",
                                       gp1(node, "rateOrSteps", tid == "seq.step_seq32" ? 32.0f : 16.0f)))), 4, 32);
        const int liveStep = hasTele ? (tele.stage % steps) : -1;
        const float cw = inner.getWidth() / static_cast<float>(steps);
        for (int s = 0; s < steps; ++s) {
            const float lvl = 0.25f + 0.7f * std::abs(std::sin(static_cast<float>(s + 1) * 1.15f));
            const float bh = lvl * inner.getHeight();
            const auto bar = juce::Rectangle<float>(inner.getX() + s * cw + 0.8f, inner.getBottom() - bh, std::max(2.0f, cw - 1.6f), bh);
            g.setColour(s == liveStep ? juce::Colours::white : accent.withAlpha(0.76f));
            g.fillRoundedRectangle(bar, 1.5f);
        }
        return true;
    }

    // 5. 100-Partial Additive / Spectral FFT Harmonic Bar Editor
    if (tid == "inst.additive" || tid == "sampler.partials" || tid == "ana.spectrum_fft") {
        std::array<float, 48> thumb{};
        const size_t cnt = node.processor ? node.processor->readWaveformThumb(thumb) : 0;
        const size_t bars = (cnt > 0) ? cnt : 36;
        const float bw = inner.getWidth() / static_cast<float>(bars);
        const float rolloff = gp1(node, "rolloff", 1.1f);
        for (size_t i = 0; i < bars; ++i) {
            const float fallback = 1.0f / std::pow(static_cast<float>(i + 1), std::clamp(rolloff * 0.6f, 0.2f, 2.0f));
            const float val = (cnt > 0) ? thumb[i] : fallback;
            const float bh = std::clamp(val, 0.04f, 1.0f) * inner.getHeight();
            g.setColour(accent.withAlpha(0.84f));
            g.fillRect(inner.getX() + static_cast<float>(i) * bw + 0.5f, inner.getBottom() - bh, std::max(1.2f, bw - 1.0f), bh);
        }
        return true;
    }

    return paintPart2(g, node, inner, accent, hasTele, tele);
}

bool InlineNodeEditors6B::handleMouse(model::PatchDocument& doc, const model::NodeModel& node,
                                      juce::Rectangle<float> inner, juce::Point<float> worldPos,
                                      bool isInitialClick, int& activeHandle)
{
    const std::string_view tid = node.typeId;
    if (!handlesNode(tid)) return false;

    const float tx = std::clamp((worldPos.x - inner.getX()) / std::max(1.0f, inner.getWidth()), 0.0f, 1.0f);
    const float ty = std::clamp((inner.getBottom() - worldPos.y) / std::max(1.0f, inner.getHeight()), 0.0f, 1.0f);

    if (tid == "sampler.clip_track" && isInitialClick) {
        const int col = std::clamp(static_cast<int>(tx * 8.0f), 0, 7);
        const int row = std::clamp(static_cast<int>((1.0f - ty) * 8.0f), 0, 7);
        doc.setNodeParam(node.id, "activeSlot", static_cast<float>(row * 8 + col), false);
        activeHandle = 1;
        return true;
    }
    if (tid == "sampler.drum_pad16" && isInitialClick) {
        const int col = std::clamp(static_cast<int>(tx * 4.0f), 0, 3);
        const int row = std::clamp(static_cast<int>((1.0f - ty) * 4.0f), 0, 3);
        doc.setNodeParam(node.id, "position", static_cast<float>(row * 4 + col) / 15.0f, false);
        activeHandle = 1;
        return true;
    }
    if (tid == "inst.additive" || tid == "sampler.partials") {
        if (tid == "inst.additive") {
            doc.setNodeParam(node.id, "partials", std::round(1.0f + tx * 99.0f), false);
            doc.setNodeParam(node.id, "rolloff", 0.4f + ty * 2.4f, false);
        } else {
            doc.setNodeParam(node.id, "stretch", 0.25f + tx * 3.0f, false);
            doc.setNodeParam(node.id, "harmonics", 0.2f + ty * 0.8f, false);
        }
        return true;
    }
    if (tid == "seq.step_seq16" || tid == "seq.step_seq32" || tid == "seq.drum_grid8" || tid == "seq.piano_roll_mini") {
        doc.setNodeParam(node.id, "gateLen", std::clamp(ty, 0.1f, 0.95f), false);
        return true;
    }

    return handleMousePart2(doc, node, inner, worldPos, isInitialClick, activeHandle);
}

} // namespace plugit::editor
