#include "plugit/editor/InlineNodeEditors.h"
#include "plugit/editor/PlugitLookAndFeel.h"
#include <algorithm>
#include <array>
#include <cmath>

namespace plugit::editor {

namespace {

float getP(const model::NodeModel& n, const char* id, float fb) noexcept
{
    if (const auto it = n.params.find(id); it != n.params.end()) return it->second;
    if (n.processor) {
        for (const auto& pd : n.processor->getParameters()) {
            if (std::string_view(pd.id) == id) return pd.defaultValue;
        }
    }
    return fb;
}

} // namespace

void InlineNodePainter::paintWaveformOrAssetWidget(
    juce::Graphics& g,
    const model::NodeModel& node,
    juce::Rectangle<float> inner,
    juce::Colour accent,
    InlineNodeKind kind)
{
    core::NodeVisualTelemetry tele{};
    const bool hasTele = node.processor && node.processor->readVisualTelemetry(tele);

    if (kind == InlineNodeKind::OscillatorWave || kind == InlineNodeKind::SamplerZone) {
        const bool hasAssetBtn = nodeHasAssetPicker(node.typeId);
        const auto waveArea = hasAssetBtn ? inner.withTrimmedBottom(16.0f) : inner;

        std::array<float, 48> thumb{};
        const size_t got = node.processor ? node.processor->readWaveformThumb(thumb) : 0;

        if (got >= 8 && kind == InlineNodeKind::SamplerZone) {
            // Draw real sample peak envelope from loaded .wav / piano pluck
            const float bw = waveArea.getWidth() / static_cast<float>(got);
            for (size_t i = 0; i < got; ++i) {
                const float pk = std::clamp(thumb[i], 0.02f, 1.0f);
                const float barH = pk * (waveArea.getHeight() * 0.88f);
                const float bx = waveArea.getX() + static_cast<float>(i) * bw;
                g.setColour(accent.withAlpha(0.32f));
                g.fillRect(bx, waveArea.getCentreY() - barH * 0.5f, std::max(1.2f, bw - 0.8f), barH);
                g.setColour(accent);
                g.fillRect(bx, waveArea.getCentreY() - barH * 0.25f, std::max(1.2f, bw - 0.8f), barH * 0.5f);
            }
        } else {
            juce::Path p;
            const int steps = (got >= 8) ? static_cast<int>(got) - 1 : 52;
            const int wf = static_cast<int>(std::round(getP(node, "waveform", 2.0f)));
            const float pw = std::clamp(getP(node, "pulseWidth", 0.5f), 0.05f, 0.95f);

            for (int i = 0; i <= steps; ++i) {
                const float t = static_cast<float>(i) / static_cast<float>(steps);
                float v = 0.0f;
                if (got >= 8) {
                    v = thumb[static_cast<size_t>(i)];
                } else if (wf == 0) v = std::sin(t * 6.2831853f);
                else if (wf == 1) v = 1.0f - 4.0f * std::abs(t - 0.5f);
                else if (wf == 2) v = 2.0f * t - 1.0f;
                else v = (t < pw) ? 0.9f : -0.9f;

                const float px = waveArea.getX() + t * waveArea.getWidth();
                const float py = waveArea.getCentreY() - std::clamp(v, -1.0f, 1.0f) * (waveArea.getHeight() * 0.42f);
                if (i == 0) p.startNewSubPath(px, py);
                else p.lineTo(px, py);
            }
            g.setColour(accent);
            g.strokePath(p, juce::PathStrokeType(1.6f));
        }

        if (hasTele && ((kind == InlineNodeKind::SamplerZone && tele.stage != 0) || kind == InlineNodeKind::OscillatorWave)) {
            const float phX = waveArea.getX() + std::clamp(tele.phase, 0.0f, 1.0f) * waveArea.getWidth();
            g.setColour(juce::Colour(0xfff59e0b));
            g.drawVerticalLine(static_cast<int>(phX), waveArea.getY(), waveArea.getBottom());
        }

        if (hasAssetBtn) {
            const auto btnR = inner.withTop(inner.getBottom() - 14.0f);
            g.setColour(juce::Colour(theme::kBgElevated));
            g.fillRoundedRectangle(btnR, 3.0f);
            juce::String tag = "Drop or Click: Load .WAV";
            if (node.state.is_object() && node.state.contains("assetPath") && node.state["assetPath"].is_string())
                tag = "WAV: " + juce::File(node.state["assetPath"].get<std::string>()).getFileName();
            g.setColour(accent);
            g.setFont(9.6f);
            g.drawText(tag, btnR.reduced(4.0f, 0.0f), juce::Justification::centred, true);
        }
        return;
    }

    if (kind == InlineNodeKind::ScalaKeys) {
        const auto scaleBar = inner.withTrimmedBottom(node.typeId == "math.scala_quantize" ? 16.0f : 0.0f);
        std::array<float, 24> steps{};
        const size_t cnt = node.processor ? node.processor->readWaveformThumb(steps) : 0;

        if (cnt > 0) {
            for (size_t k = 0; k < cnt; ++k) {
                const float sx = scaleBar.getX() + steps[k] * (scaleBar.getWidth() - 6.0f);
                g.setColour(accent.withAlpha(0.85f));
                g.fillRoundedRectangle(sx, scaleBar.getY() + 3.0f, 4.0f, scaleBar.getHeight() - 6.0f, 1.5f);
            }
            g.setColour(juce::Colours::white);
            g.setFont(9.2f);
            g.drawText(juce::String(static_cast<int>(cnt)) + " deg", scaleBar.reduced(3.0f, 1.0f), juce::Justification::topRight);
        } else {
            const float kw = scaleBar.getWidth() / 12.0f;
            for (int k = 0; k < 12; ++k) {
                const bool active = (k == 0 || k == 2 || k == 4 || k == 5 || k == 7 || k == 9 || k == 11);
                g.setColour(active ? accent.withAlpha(0.8f) : juce::Colour(theme::kBgElevated));
                g.fillRoundedRectangle(scaleBar.getX() + static_cast<float>(k) * kw + 1.0f,
                                       scaleBar.getY() + 2.0f, kw - 2.0f, scaleBar.getHeight() - 4.0f, 2.0f);
            }
        }

        if (node.typeId == "math.scala_quantize") {
            const auto btnR = inner.withTop(inner.getBottom() - 14.0f);
            g.setColour(juce::Colour(theme::kBgElevated));
            g.fillRoundedRectangle(btnR, 3.0f);
            juce::String tag = "Drop or Click: Load .SCL";
            if (node.state.is_object() && node.state.contains("assetPath") && node.state["assetPath"].is_string())
                tag = "SCL: " + juce::File(node.state["assetPath"].get<std::string>()).getFileName();
            g.setColour(accent);
            g.setFont(9.6f);
            g.drawText(tag, btnR.reduced(4.0f, 0.0f), juce::Justification::centred, true);
        }
        return;
    }

    if (kind == InlineNodeKind::SequencerGrid) {
        const int steps = std::clamp(static_cast<int>(std::round(getP(node, "steps", 16.0f))), 4, 16);
        const int pulses = std::clamp(static_cast<int>(std::round(getP(node, "pulses", 5.0f))), 0, steps);
        const int rot = static_cast<int>(std::round(getP(node, "rotation", 0.0f)));
        const int liveStep = hasTele ? (tele.stage % steps) : -1;
        const float cellW = inner.getWidth() / static_cast<float>(steps);

        for (int s = 0; s < steps; ++s) {
            const int cur = (s + rot) % steps;
            const int prev = (cur + steps - 1) % steps;
            const bool fire = (node.typeId == "midi.arp")
                ? ((s % std::max(1, 1 + static_cast<int>(getP(node, "mode", 0.0f)))) == 0)
                : (((cur * pulses) / steps) != ((prev * pulses) / steps) || pulses == steps);
            const auto cell = juce::Rectangle<float>(inner.getX() + static_cast<float>(s) * cellW + 1.0f,
                                                     inner.getY() + 4.0f, cellW - 2.0f, inner.getHeight() - 8.0f);
            g.setColour(fire ? accent : juce::Colour(theme::kBgElevated));
            g.fillRoundedRectangle(cell, 2.5f);
            if (s == liveStep) {
                g.setColour(juce::Colours::white);
                g.drawRoundedRectangle(cell, 2.5f, 1.6f);
            }
        }
    }
}

bool InlineNodePainter::handleSequencerOrScalaClick(
    model::PatchDocument& doc,
    const model::NodeModel& node,
    juce::Rectangle<float> inner,
    juce::Point<float> worldPos,
    bool isInitialClick)
{
    if (!isInitialClick) return false;
    const float tx = std::clamp((worldPos.x - inner.getX()) / std::max(1.0f, inner.getWidth()), 0.0f, 1.0f);

    if (node.typeId == "data.euclidean") {
        const int steps = std::clamp(static_cast<int>(std::round(getP(node, "steps", 16.0f))), 4, 16);
        const int idx = std::clamp(static_cast<int>(tx * static_cast<float>(steps)), 0, steps - 1);
        if (worldPos.y < inner.getCentreY()) {
            doc.setNodeParam(node.id, "pulses", static_cast<float>(idx + 1), false);
        } else {
            doc.setNodeParam(node.id, "rotation", static_cast<float>(idx), false);
        }
        return true;
    }
    if (node.typeId == "midi.arp") {
        const int mode = static_cast<int>(std::round(getP(node, "mode", 0.0f)));
        doc.setNodeParam(node.id, "mode", static_cast<float>((mode + 1) % 3), false);
        return true;
    }
    if (node.typeId == "math.scala_quantize" || node.typeId == "midi.scala_tune") {
        const int deg = std::clamp(static_cast<int>(tx * 12.0f), 0, 11);
        const char* rootKey = (node.typeId == "math.scala_quantize") ? "root" : "rootMidi";
        doc.setNodeParam(node.id, rootKey, node.typeId == "math.scala_quantize" ? static_cast<float>(deg) : static_cast<float>(60 + deg), false);
        return true;
    }
    return false;
}

} // namespace plugit::editor
