#include "plugit/editor/InlineNodeEditors6B.h"
#include "plugit/core/dsp/CurvePresets52.h"
#include <algorithm>
#include <array>
#include <cmath>

namespace plugit::editor {
namespace {

float gp2(const model::NodeModel& n, const char* k, float fb) noexcept
{
    if (const auto it = n.params.find(k); it != n.params.end()) return it->second;
    if (n.processor) {
        for (const auto& pd : n.processor->getParameters()) {
            if (std::string_view(pd.id) == k) return pd.defaultValue;
        }
    }
    return fb;
}

// Compute exact 2nd-order digital biquad |H(e^{jw})| peaking response in dB at normalized frequency w = [0..pi]
float biquadPeakDb(float freqHz, float sr, float q, float gainDb, float evalFreqHz) noexcept
{
    const float f0 = std::clamp(freqHz, 20.0f, sr * 0.45f);
    const float w0 = 6.28318530718f * f0 / sr;
    const float A = std::pow(10.0f, gainDb / 40.0f);
    const float alpha = std::sin(w0) / (2.0f * std::max(0.25f, q));
    const float cosW0 = std::cos(w0);

    const float b0 = 1.0f + alpha * A;
    const float b1 = -2.0f * cosW0;
    const float b2 = 1.0f - alpha * A;
    const float a0 = 1.0f + alpha / A;
    const float a1 = -2.0f * cosW0;
    const float a2 = 1.0f - alpha / A;

    const float w = 6.28318530718f * std::clamp(evalFreqHz, 20.0f, sr * 0.48f) / sr;
    const float c1 = std::cos(w), s1 = std::sin(w);
    const float c2 = std::cos(2.0f * w), s2 = std::sin(2.0f * w);

    const float nr = b0 + b1 * c1 + b2 * c2;
    const float ni = -(b1 * s1 + b2 * s2);
    const float dr = a0 + a1 * c1 + a2 * c2;
    const float di = -(a1 * s1 + a2 * s2);
    const float mag2 = (nr * nr + ni * ni) / std::max(1e-12f, dr * dr + di * di);
    return 10.0f * std::log10(std::max(1e-6f, mag2));
}

const char* curveNameBadge(int idx) noexcept
{
    static constexpr std::array<const char*, 12> kNames = {
        "Sine", "Triangle", "SawUp", "SawDn", "Square", "S-Curve",
        "Exp+", "Log", "Pulse25", "Stair4", "HalfRect", "Cheb3"
    };
    return kNames[static_cast<size_t>(std::clamp(idx, 0, 51)) % kNames.size()];
}

} // namespace

bool InlineNodeEditors6B::paintPart2(juce::Graphics& g,
                                     const model::NodeModel& node,
                                     juce::Rectangle<float> inner,
                                     juce::Colour accent,
                                     bool hasTele,
                                     const core::NodeVisualTelemetry& tele)
{
    const std::string_view tid = node.typeId;

    // 6. 16-Breakpoint MSEG Envelope Graph w/ Breakpoint Dots & Phase Cursor
    if (tid == "mod.mseg_env") {
        static constexpr std::array<float, 16> kPts = {
            0.0f, 1.0f, 0.62f, 0.88f, 0.45f, 0.72f, 0.55f, 0.65f,
            0.60f, 0.50f, 0.50f, 0.42f, 0.30f, 0.18f, 0.06f, 0.0f
        };
        const float tens = gp2(node, "shape", 0.0f);
        auto graph = inner.withTrimmedBottom(12.0f).reduced(2.0f, 2.0f);
        juce::Path p;
        for (int i = 0; i <= 60; ++i) {
            const float u = static_cast<float>(i) / 60.0f;
            const float fIdx = u * 15.0f;
            const size_t i0 = std::min<size_t>(14, static_cast<size_t>(fIdx));
            const float t = std::pow(fIdx - static_cast<float>(i0), std::pow(2.0f, -tens * 1.5f));
            const float yVal = kPts[i0] * (1.0f - t) + kPts[i0 + 1] * t;
            const float px = graph.getX() + u * graph.getWidth();
            const float py = graph.getBottom() - yVal * graph.getHeight();
            if (i == 0) p.startNewSubPath(px, py); else p.lineTo(px, py);
        }
        g.setColour(accent);
        g.strokePath(p, juce::PathStrokeType(1.7f));
        for (size_t k = 0; k < 16; ++k) {
            const float px = graph.getX() + (static_cast<float>(k) / 15.0f) * graph.getWidth();
            const float py = graph.getBottom() - kPts[k] * graph.getHeight();
            g.setColour(juce::Colours::white.withAlpha(0.8f));
            g.fillEllipse(px - 2.0f, py - 2.0f, 4.0f, 4.0f);
        }
        if (hasTele) {
            const float phX = graph.getX() + std::clamp(tele.phase, 0.0f, 1.0f) * graph.getWidth();
            g.setColour(juce::Colour(0xfff59e0b));
            g.drawVerticalLine(static_cast<int>(phX), graph.getY(), graph.getBottom());
        }
        g.setColour(juce::Colours::white.withAlpha(0.75f));
        g.setFont(9.0f);
        g.drawText("16-Pt MSEG | Tension " + juce::String(tens, 2), inner.withTop(inner.getBottom() - 11.0f), juce::Justification::centredLeft);
        return true;
    }

    // 7. Waveshaper Transfer Function & 52-Curve LFO Graph w/ Zero-Cross Axes & Badge
    if (tid == "fx.waveshaper_curve" || tid == "fx.wavefolder_pro" || tid == "mod.curve_shaper" || tid == "mod.lfo_wide") {
        auto graph = inner.withTrimmedBottom(12.0f).reduced(2.0f, 1.0f);
        g.setColour(juce::Colours::white.withAlpha(0.14f));
        g.drawHorizontalLine(static_cast<int>(graph.getCentreY()), graph.getX(), graph.getRight());
        g.drawVerticalLine(static_cast<int>(graph.getCentreX()), graph.getY(), graph.getBottom());

        const int crv = static_cast<int>(std::round(gp2(node, "curve", 0.0f)));
        const float drv = gp2(node, tid == "fx.wavefolder_pro" ? "folds" : "drive", 2.5f);
        juce::Path p;
        for (int i = 0; i <= 64; ++i) {
            const float u = static_cast<float>(i) / 64.0f;
            float y = 0.0f;
            if (tid == "fx.waveshaper_curve") y = std::tanh((u * 2.0f - 1.0f) * drv);
            else if (tid == "fx.wavefolder_pro") y = std::sin((u * 2.0f - 1.0f) * drv * 1.570796f);
            else y = core::dsp::evalCurvePreset52(u, crv);
            const float px = graph.getX() + u * graph.getWidth();
            const float py = graph.getCentreY() - std::clamp(y, -1.0f, 1.0f) * (graph.getHeight() * 0.44f);
            if (i == 0) p.startNewSubPath(px, py); else p.lineTo(px, py);
        }
        g.setColour(accent);
        g.strokePath(p, juce::PathStrokeType(1.7f));
        g.setColour(juce::Colours::white.withAlpha(0.75f));
        g.setFont(9.0f);
        const juce::String badge = (tid == "fx.waveshaper_curve" || tid == "fx.wavefolder_pro")
            ? ("Transfer | Drive " + juce::String(drv, 1))
            : ("Curve #" + juce::String(crv + 1) + "/52 (" + juce::String(curveNameBadge(crv)) + ")");
        g.drawText(badge, inner.withTop(inner.getBottom() - 11.0f), juce::Justification::centredLeft);
        return true;
    }

    // 8. 4-Band Parametric / 10-Band Graphic / Tilt EQ True Biquad |H(e^{jw})| Bode Magnitude Curve
    if (tid == "flt.parametric_eq4" || tid == "flt.graphic_eq10" || tid == "flt.tilt_eq") {
        auto graph = inner.withTrimmedBottom(11.0f).reduced(2.0f, 1.0f);
        g.setColour(juce::Colours::white.withAlpha(0.14f));
        g.drawHorizontalLine(static_cast<int>(graph.getCentreY()), graph.getX(), graph.getRight());
        juce::Path p;
        for (int i = 0; i <= 56; ++i) {
            const float u = static_cast<float>(i) / 56.0f;
            const float fEval = 25.0f * std::pow(720.0f, u); // 25 Hz .. 18 kHz log axis
            float db = 0.0f;
            if (tid == "flt.tilt_eq") {
                const float tilt = gp2(node, "tiltDb", 0.0f);
                db = tilt * (u * 2.0f - 1.0f) * 0.65f;
            } else if (tid == "flt.parametric_eq4") {
                db += biquadPeakDb(80.0f,   48000.0f, 1.2f, gp2(node, "g1", 0.0f), fEval);
                db += biquadPeakDb(420.0f,  48000.0f, 1.4f, gp2(node, "g2", 0.0f), fEval);
                db += biquadPeakDb(1800.0f, 48000.0f, 1.4f, gp2(node, "g3", 0.0f), fEval);
                db += biquadPeakDb(7500.0f, 48000.0f, 1.1f, gp2(node, "g4", 0.0f), fEval);
            } else {
                static constexpr std::array<float, 10> kCtr = {31.0f, 62.0f, 125.0f, 250.0f, 500.0f, 1000.0f, 2000.0f, 4000.0f, 8000.0f, 16000.0f};
                static constexpr std::array<const char*, 10> kKeys = {"b0","b1","b2","b3","b4","b5","b6","b7","b8","b9"};
                for (size_t b = 0; b < 10; ++b)
                    db += biquadPeakDb(kCtr[b], 48000.0f, 1.8f, gp2(node, kKeys[b], 0.0f), fEval);
            }
            const float px = graph.getX() + u * graph.getWidth();
            const float py = graph.getCentreY() - std::clamp(db / 18.0f, -1.0f, 1.0f) * (graph.getHeight() * 0.45f);
            if (i == 0) p.startNewSubPath(px, py); else p.lineTo(px, py);
        }
        g.setColour(accent);
        g.strokePath(p, juce::PathStrokeType(1.7f));
        g.setColour(juce::Colours::white.withAlpha(0.7f));
        g.setFont(8.5f);
        g.drawText("25Hz           1kHz           18kHz  |H(w)|", inner.withTop(inner.getBottom() - 10.0f), juce::Justification::centred);
        return true;
    }

    // 9. Microtonal EDO 5..72 Scala Keyboard
    if (tid == "ui.scala_keyboard" || tid == "mod.quantizer_edo" || tid == "mod.just_intonation" || tid == "mod.scala_mapper") {
        const int edo = std::clamp(static_cast<int>(std::round(gp2(node, "edo", 19.0f))), 5, 72);
        const int activeStep = static_cast<int>(std::round(gp2(node, "activeStep", 0.0f))) % edo;
        const float kw = inner.getWidth() / static_cast<float>(edo);
        for (int k = 0; k < edo; ++k) {
            const auto keyR = juce::Rectangle<float>(inner.getX() + static_cast<float>(k) * kw + 0.5f, inner.getY() + 2.0f,
                                                     std::max(1.2f, kw - 1.0f), inner.getHeight() - 16.0f);
            g.setColour(k == activeStep ? accent : ((k % 5 == 0) ? juce::Colour(0xff1c2d3d) : juce::Colour(0xff14202b)));
            g.fillRoundedRectangle(keyR, 1.5f);
        }
        g.setColour(juce::Colours::white);
        g.setFont(9.5f);
        g.drawText(juce::String(edo) + "-EDO Scala  |  Step " + juce::String(activeStep),
                   inner.withTop(inner.getBottom() - 13.0f), juce::Justification::centredLeft);
        return true;
    }

    return paintPart3(g, node, inner, accent, hasTele, tele);
}

bool InlineNodeEditors6B::handleMousePart2(model::PatchDocument& doc,
                                           const model::NodeModel& node,
                                           juce::Rectangle<float> inner,
                                           juce::Point<float> worldPos,
                                           bool isInitialClick,
                                           int& activeHandle)
{
    const std::string_view tid = node.typeId;
    const float tx = std::clamp((worldPos.x - inner.getX()) / std::max(1.0f, inner.getWidth()), 0.0f, 1.0f);
    const float ty = std::clamp((inner.getBottom() - worldPos.y) / std::max(1.0f, inner.getHeight()), 0.0f, 1.0f);
    activeHandle = 1;

    if (tid == "ui.scala_keyboard" || tid == "mod.quantizer_edo" || tid == "mod.just_intonation" || tid == "mod.scala_mapper") {
        const int edo = std::clamp(static_cast<int>(std::round(gp2(node, "edo", 19.0f))), 5, 72);
        const int step = std::clamp(static_cast<int>(tx * static_cast<float>(edo)), 0, edo - 1);
        if (tid == "ui.scala_keyboard") {
            doc.setNodeParam(node.id, "activeStep", static_cast<float>(step), false);
            doc.setNodeParam(node.id, "gate", 1.0f, false);
        } else {
            doc.setNodeParam(node.id, "rootSemi", static_cast<float>(step % 12), false);
        }
        return true;
    }
    if (tid == "mod.lfo_wide" || tid == "mod.curve_shaper") {
        doc.setNodeParam(node.id, "curve", std::floor(tx * 51.9f), false);
        if (tid == "mod.lfo_wide") doc.setNodeParam(node.id, "depth", ty * 2.0f, false);
        return true;
    }
    if (tid == "fx.waveshaper_curve" || tid == "fx.wavefolder_pro") {
        doc.setNodeParam(node.id, tid == "fx.waveshaper_curve" ? "drive" : "folds", 1.0f + tx * 9.0f, false);
        return true;
    }
    if (tid == "flt.tilt_eq") {
        doc.setNodeParam(node.id, "tiltDb", (ty * 2.0f - 1.0f) * 12.0f, false);
        return true;
    }
    if (tid == "flt.parametric_eq4") {
        const int band = std::clamp(static_cast<int>(tx * 4.0f), 0, 3);
        static constexpr const char* kKeys[4] = {"g1", "g2", "g3", "g4"};
        doc.setNodeParam(node.id, kKeys[band], (ty * 2.0f - 1.0f) * 15.0f, false);
        return true;
    }
    if (tid == "flt.graphic_eq10") {
        const int band = std::clamp(static_cast<int>(tx * 10.0f), 0, 9);
        static constexpr const char* kKeys[10] = {"b0","b1","b2","b3","b4","b5","b6","b7","b8","b9"};
        doc.setNodeParam(node.id, kKeys[band], (ty * 2.0f - 1.0f) * 15.0f, false);
        return true;
    }
    if (tid == "mod.mseg_env") {
        doc.setNodeParam(node.id, "shape", (ty * 2.0f - 1.0f), false);
        return true;
    }
    return handleMousePart3(doc, node, inner, worldPos, isInitialClick, activeHandle);
}

} // namespace plugit::editor
