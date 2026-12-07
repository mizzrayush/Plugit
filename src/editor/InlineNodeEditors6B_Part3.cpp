#include "plugit/editor/InlineNodeEditors6B.h"
#include "plugit/core/dsp/CompositionalTheory6B.h"
#include <algorithm>
#include <array>
#include <cmath>

namespace plugit::editor {
namespace {

float gp3(const model::NodeModel& n, const char* k, float fb) noexcept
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

bool InlineNodeEditors6B::paintPart3(juce::Graphics& g,
                                     const model::NodeModel& node,
                                     juce::Rectangle<float> inner,
                                     juce::Colour accent,
                                     bool hasTele,
                                     const core::NodeVisualTelemetry& tele)
{
    const std::string_view tid = node.typeId;

    // 10. Partitioned Convolver / IR Loader / Cabinet IR Decay Envelope Preview + Pre-Delay Marker
    if (tid == "fx.convolver" || tid == "fx.ir_loader" || tid == "fx.cabinet_sim") {
        const int preset = static_cast<int>(std::round(gp3(node, "irPreset", 0.0f)));
        const float pdMs = gp3(node, "preDelayMs", 8.0f);
        const float damp = gp3(node, "damp", 0.25f);
        auto graph = inner.withTrimmedBottom(12.0f).reduced(2.0f, 1.0f);

        juce::Path envTop, envBot;
        for (int i = 0; i <= 48; ++i) {
            const float u = static_cast<float>(i) / 48.0f;
            float amp = std::exp(-u * (2.6f + damp * 2.5f));
            if (preset == 1) amp = std::exp(-u * 9.0f) * (0.4f + 0.6f * std::abs(std::cos(u * 22.0f)));
            else if (preset == 4) amp = std::pow(u, 1.8f) * (1.0f - u * 0.25f);
            else if (preset == 3) amp *= (0.65f + 0.35f * std::sin(u * 40.0f));
            const float px = graph.getX() + u * graph.getWidth();
            const float dy = amp * (graph.getHeight() * 0.44f);
            if (i == 0) {
                envTop.startNewSubPath(px, graph.getCentreY() - dy);
                envBot.startNewSubPath(px, graph.getCentreY() + dy);
            } else {
                envTop.lineTo(px, graph.getCentreY() - dy);
                envBot.lineTo(px, graph.getCentreY() + dy);
            }
        }
        g.setColour(accent.withAlpha(0.85f));
        g.strokePath(envTop, juce::PathStrokeType(1.4f));
        g.strokePath(envBot, juce::PathStrokeType(1.4f));

        const float pdX = graph.getX() + (std::clamp(pdMs, 0.0f, 80.0f) / 80.0f) * graph.getWidth() * 0.45f;
        g.setColour(juce::Colour(0xfff59e0b));
        g.drawVerticalLine(static_cast<int>(pdX), graph.getY(), graph.getBottom());

        static constexpr const char* kPresets[5] = {"Hall IR", "Cab 4x12 IR", "Early Ref", "Spring Tank", "Reverse Bloom"};
        g.setColour(juce::Colours::white.withAlpha(0.78f));
        g.setFont(8.5f);
        g.drawText(juce::String(kPresets[std::clamp(preset, 0, 4)]) + "  |  Pre " + juce::String(pdMs, 0) + "ms",
                   inner.withTop(inner.getBottom() - 11.0f), juce::Justification::centredLeft);
        return true;
    }

    // 11. Neo-Riemannian Tonnetz Chord Lattice Grid
    if (tid == "comp.chord_lattice") {
        static constexpr const char* kNotes[12] = {"C","C#","D","D#","E","F","F#","G","G#","A","A#","B"};
        const int activeRoot = hasTele ? (tele.stage % 12) : (static_cast<int>(std::round(gp3(node, "padOrOp", 0.0f))) % 12);
        auto grid = inner.withTrimmedBottom(12.0f).reduced(1.0f, 1.0f);
        const float cw = grid.getWidth() / 4.0f;
        const float ch = grid.getHeight() / 3.0f;
        g.setFont(9.0f);
        for (int r = 0; r < 3; ++r) {
            for (int c = 0; c < 4; ++c) {
                const int pc = (c * 7 + r * 4) % 12; // Fifths horizontal, Major thirds vertical
                const auto cell = juce::Rectangle<float>(grid.getX() + c * cw + 1.0f, grid.getY() + r * ch + 1.0f, cw - 2.0f, ch - 2.0f);
                const bool act = (pc == activeRoot);
                g.setColour(act ? accent : juce::Colour(0xff14202b));
                g.fillRoundedRectangle(cell, 2.5f);
                g.setColour(act ? juce::Colours::black : juce::Colours::white.withAlpha(0.75f));
                g.drawText(kNotes[pc], cell, juce::Justification::centred);
            }
        }
        g.setColour(juce::Colours::white.withAlpha(0.75f));
        g.setFont(8.5f);
        g.drawText("Tonnetz P/L/R Lattice  |  Root " + juce::String(kNotes[std::clamp(activeRoot, 0, 11)]),
                   inner.withTop(inner.getBottom() - 11.0f), juce::Justification::centredLeft);
        return true;
    }

    // 12. Concentric Polymetric Euclidean Groove Circle + Live Beat Hand
    if (tid == "comp.groove_circle") {
        const float rad = std::min(inner.getWidth(), inner.getHeight()) * 0.43f;
        const auto c = inner.getCentre();
        const int steps = std::clamp(static_cast<int>(std::round(gp3(node, "stepsOrOct", 16.0f))), 4, 16);
        const int pulses = std::clamp(static_cast<int>(std::round(gp3(node, "pulses", 5.0f))), 1, steps);
        const float liveAngle = hasTele ? (tele.phase * 6.2831853f) : 0.0f;

        for (int ring = 0; ring < 2; ++ring) {
            const float rr = rad * (ring == 0 ? 1.0f : 0.62f);
            g.setColour(juce::Colours::white.withAlpha(0.14f));
            g.drawEllipse(c.x - rr, c.y - rr, rr * 2.0f, rr * 2.0f, 1.0f);
            const int rSteps = (ring == 0) ? steps : std::max(3, steps / 2);
            const int rPulses = (ring == 0) ? pulses : std::max(1, pulses - 1);
            for (int s = 0; s < rSteps; ++s) {
                const float ang = -1.5707963f + (static_cast<float>(s) / static_cast<float>(rSteps)) * 6.2831853f;
                const float px = c.x + std::cos(ang) * rr;
                const float py = c.y + std::sin(ang) * rr;
                const bool hit = core::dsp::evalEuclideanStep(s, rSteps, rPulses, 0);
                g.setColour(hit ? accent : juce::Colour(0xff1e2d3b));
                g.fillEllipse(px - 2.6f, py - 2.6f, 5.2f, 5.2f);
            }
        }
        g.setColour(juce::Colours::white.withAlpha(0.9f));
        g.drawLine(c.x, c.y, c.x + std::cos(liveAngle - 1.5707963f) * rad,
                   c.y + std::sin(liveAngle - 1.5707963f) * rad, 1.5f);
        return true;
    }

    // 13. Crosspoint Matrix & 2D Vector Mix Diamond Pad
    if (tid == "route.vector_mix4") {
        auto pad = inner.withTrimmedBottom(12.0f).reduced(4.0f, 2.0f);
        g.setColour(juce::Colour(0xff121c26));
        g.fillRoundedRectangle(pad, 3.0f);
        g.setColour(juce::Colours::white.withAlpha(0.15f));
        g.drawHorizontalLine(static_cast<int>(pad.getCentreY()), pad.getX(), pad.getRight());
        g.drawVerticalLine(static_cast<int>(pad.getCentreX()), pad.getY(), pad.getBottom());
        const float px = std::clamp(gp3(node, "posX", 0.5f), 0.0f, 1.0f);
        const float py = std::clamp(gp3(node, "posY", 0.5f), 0.0f, 1.0f);
        const float dx = pad.getX() + px * pad.getWidth();
        const float dy = pad.getBottom() - py * pad.getHeight();
        g.setColour(accent);
        g.fillEllipse(dx - 4.5f, dy - 4.5f, 9.0f, 9.0f);
        g.setColour(juce::Colours::white.withAlpha(0.75f));
        g.setFont(8.5f);
        g.drawText("XY Vector Mix (" + juce::String(px, 2) + ", " + juce::String(py, 2) + ")",
                   inner.withTop(inner.getBottom() - 11.0f), juce::Justification::centredLeft);
        return true;
    }

    if (tid == "route.matrix_4x4" || tid == "route.matrix_8x8" || tid == "route.matrix_16x16") {
        const int dim = (tid == "route.matrix_4x4") ? 4 : ((tid == "route.matrix_8x8") ? 8 : 12);
        const int rot = static_cast<int>(std::round(gp3(node, "rotate", gp3(node, "posX", 0.0f)))) % dim;
        const float cw = inner.getWidth() / static_cast<float>(dim);
        const float ch = inner.getHeight() / static_cast<float>(dim);
        for (int r = 0; r < dim; ++r) {
            for (int c = 0; c < dim; ++c) {
                const bool on = (((r + rot) % dim) == c);
                const auto dot = juce::Rectangle<float>(inner.getX() + c * cw + 1.0f, inner.getY() + r * ch + 1.0f,
                                                        std::max(1.5f, cw - 2.0f), std::max(1.5f, ch - 2.0f));
                g.setColour(on ? accent : juce::Colour(0xff13202c));
                g.fillEllipse(dot);
            }
        }
        return true;
    }

    // 14. Multi-Zone Velocity/Key Sampler Map
    if (tid == "sampler.multi_zone") {
        const float cw = inner.getWidth() / 4.0f;
        const float ch = inner.getHeight() * 0.78f;
        g.setFont(8.5f);
        for (int z = 0; z < 4; ++z) {
            const auto zr = juce::Rectangle<float>(inner.getX() + z * cw + 1.5f, inner.getY() + 2.0f, cw - 3.0f, ch);
            g.setColour(accent.withAlpha(0.25f + 0.16f * static_cast<float>(z)));
            g.fillRoundedRectangle(zr, 2.5f);
            g.setColour(juce::Colours::white.withAlpha(0.85f));
            g.drawText("Z" + juce::String(z + 1), zr, juce::Justification::centred);
        }
        return true;
    }

    // 15. CV Waveform Scope & Phase Lissajous Vectorscope
    if (tid == "ana.cv_scope" || tid == "ana.phase_scope") {
        std::array<float, 48> thumb{};
        const size_t cnt = node.processor ? node.processor->readWaveformThumb(thumb) : 0;
        juce::Path p;
        const size_t pts = (cnt > 2) ? cnt : 32;
        for (size_t i = 0; i < pts; ++i) {
            const float u = static_cast<float>(i) / static_cast<float>(pts - 1);
            const float v = (cnt > 2) ? thumb[i] : std::sin(u * 6.2831853f) * 0.65f;
            const float px = inner.getX() + u * inner.getWidth();
            const float py = inner.getCentreY() - std::clamp(v, -1.0f, 1.0f) * (inner.getHeight() * 0.42f);
            if (i == 0) p.startNewSubPath(px, py); else p.lineTo(px, py);
        }
        g.setColour(accent);
        g.strokePath(p, juce::PathStrokeType(1.5f));
        return true;
    }

    // 16. Print Telemetry Console (256-msg ring buffer + live atom count/value badge)
    if (tid == "ana.print_console") {
        core::NodeVisualTelemetry tele{};
        const bool hasT = node.processor && node.processor->readVisualTelemetry(tele);
        std::array<float, 24> hist{};
        const size_t cnt = node.processor ? node.processor->readWaveformThumb(hist) : 0;
        auto barArea = inner.withTrimmedBottom(14.0f);
        const float bw = barArea.getWidth() / 24.0f;
        const float invScale = 1.0f / std::max(0.25f, hasT ? tele.secondaryValue : 1.0f);
        for (size_t i = 0; i < 24; ++i) {
            const float mag = (i < cnt) ? std::clamp(std::abs(hist[i]) * invScale, 0.08f, 1.0f) : 0.1f;
            const float h = barArea.getHeight() * mag;
            const auto br = juce::Rectangle<float>(barArea.getX() + static_cast<float>(i) * bw + 0.8f,
                                                   barArea.getBottom() - h, std::max(1.5f, bw - 1.6f), h);
            g.setColour(accent.withAlpha(0.35f + 0.65f * mag));
            g.fillRoundedRectangle(br, 1.0f);
        }
        g.setColour(juce::Colours::white.withAlpha(0.85f));
        g.setFont(9.0f);
        g.drawText("Msgs: " + juce::String(hasT ? tele.stage : 0) + "  Last: " + juce::String(hasT ? tele.primaryValue : 0.0f, 3),
                   inner.withTop(inner.getBottom() - 12.0f), juce::Justification::centredLeft);
        return true;
    }

    // 17. Broadcast Metering & DSP CPU Gauge
    if (tid == "ana.lufs_meter" || tid == "ana.true_peak" || tid == "ana.correlation" || tid == "sys.cpu_meter_node") {
        core::NodeVisualTelemetry tele{};
        const bool hasT = node.processor && node.processor->readVisualTelemetry(tele);
        const float fill = std::clamp(hasT ? tele.primaryValue : 0.0f, 0.0f, 1.0f);
        auto track = inner.withHeight(14.0f).withY(inner.getY() + 8.0f);
        g.setColour(juce::Colour(0xff13202c));
        g.fillRoundedRectangle(track, 3.0f);
        const juce::Colour meterCol = (fill > 0.82f) ? juce::Colour(0xffef4444) : accent;
        g.setColour(meterCol);
        g.fillRoundedRectangle(track.withWidth(std::max(2.0f, track.getWidth() * fill)), 3.0f);
        g.setColour(juce::Colours::white.withAlpha(0.85f));
        g.setFont(9.0f);
        juce::String label;
        if (tid == "sys.cpu_meter_node")
            label = "DSP CPU: " + juce::String(hasT ? tele.secondaryValue : 0.0f, 1) + "%";
        else if (tid == "ana.lufs_meter")
            label = "LUFS: " + juce::String(-70.0f + fill * 70.0f, 1) + "  Target: " + juce::String(hasT ? tele.secondaryValue : -14.0f, 1);
        else
            label = juce::String(node.typeId) + ": " + juce::String(fill, 2);
        g.drawText(label, inner.withTop(track.getBottom() + 4.0f), juce::Justification::centredLeft);
        return true;
    }

    return false;
}

bool InlineNodeEditors6B::handleMousePart3(model::PatchDocument& doc,
                                           const model::NodeModel& node,
                                           juce::Rectangle<float> inner,
                                           juce::Point<float> worldPos,
                                           bool /*isInitialClick*/,
                                           int& activeHandle)
{
    const std::string_view tid = node.typeId;
    const float tx = std::clamp((worldPos.x - inner.getX()) / std::max(1.0f, inner.getWidth()), 0.0f, 1.0f);
    const float ty = std::clamp((inner.getBottom() - worldPos.y) / std::max(1.0f, inner.getHeight()), 0.0f, 1.0f);
    activeHandle = 1;

    if (tid == "fx.convolver" || tid == "fx.ir_loader" || tid == "fx.cabinet_sim") {
        doc.setNodeParam(node.id, "preDelayMs", tx * 80.0f, false);
        doc.setNodeParam(node.id, "damp", ty * 0.9f, false);
        return true;
    }
    if (tid == "comp.chord_lattice") {
        const int c = std::clamp(static_cast<int>(tx * 4.0f), 0, 3);
        const int r = std::clamp(static_cast<int>((1.0f - ty) * 3.0f), 0, 2);
        doc.setNodeParam(node.id, "padOrOp", static_cast<float>(r * 4 + c), false);
        return true;
    }
    if (tid == "comp.groove_circle") {
        doc.setNodeParam(node.id, "pulses", std::round(1.0f + tx * 15.0f), false);
        return true;
    }
    if (tid == "route.vector_mix4") {
        doc.setNodeParam(node.id, "posX", tx, false);
        doc.setNodeParam(node.id, "posY", ty, false);
        return true;
    }
    if (tid == "route.matrix_4x4" || tid == "route.matrix_8x8" || tid == "route.matrix_16x16") {
        doc.setNodeParam(node.id, tid == "route.matrix_16x16" ? "posX" : "rotate", std::round(tx * 7.0f), false);
        return true;
    }
    return false;
}

} // namespace plugit::editor
