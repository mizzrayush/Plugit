#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "plugit/core/SignalTypes.h"
#include "plugit/core/VisualTelemetry.h"
#include "plugit/model/SceneModel.h"
#include "plugit/runtime/HardwareSkinRenderer.h"
#include "plugit/runtime/BoutiqueWidgetStyles.h"
#include "plugit/runtime/PlugitFontManager.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include "plugit/runtime/RackCanvasRuntime.h"
#include "plugit/runtime/WidgetImageCache.h"
#include <algorithm>
#include <cmath>

namespace plugit::runtime {

struct ScenePaintContext;
[[nodiscard]] float resolveBindingNormalized(
    const PlugitAudioProcessor& proc, const model::PatchDocument& doc, const model::ParameterBindingModel& b);
[[nodiscard]] juce::String formatWidgetBindingValue(
    float norm, const model::ParameterBindingModel& b, model::SceneSkinPreset skin);

[[nodiscard]] inline juce::Colour panelSignalColour(uint8_t sig) noexcept
{
    switch (sig) {
    case 0:  return juce::Colour(0xffd8b65au); // Audio Gold
    case 1:  return juce::Colour(0xff82dca0u); // CV Mint
    case 2:  return juce::Colour(0xffff4d6du); // MIDI Coral
    default: return juce::Colour(0xff5cb8ffu); // Data Sky
    }
}

inline void paintExtraSceneWidget(
    juce::Graphics& g,
    const model::SceneWidgetModel& w,
    const ScenePaintContext& ctx,
    const juce::Colour& accent,
    const juce::Colour& bg,
    const juce::Colour& txt,
    const juce::String& customText,
    float cornerRadius,
    float resolvedNorm,
    float resolvedNormY,
    bool jackFedByGraph = false)
{
    const juce::Rectangle<float> r(w.x, w.y, w.w, w.h);

    switch (w.kind) {
    case model::SceneWidgetKind::SliderThumbV:
    case model::SceneWidgetKind::SliderThumbH: {
        const bool vertical = (w.kind == model::SceneWidgetKind::SliderThumbV);
        g.setColour(bg);
        g.fillRoundedRectangle(r, cornerRadius);
        g.setColour(accent.withAlpha(0.35f));
        g.drawRoundedRectangle(r, cornerRadius, 1.2f);
        auto track = vertical ? r.reduced(r.getWidth() * 0.36f, 12.0f) : r.reduced(12.0f, r.getHeight() * 0.36f);
        g.setColour(juce::Colour(0xff0b1118));
        g.fillRoundedRectangle(track, 3.0f);
        const float fill = std::clamp(resolvedNorm, 0.0f, 1.0f);
        if (vertical) {
            const float ty = track.getBottom() - fill * track.getHeight();
            g.setColour(accent.withAlpha(0.65f));
            g.fillRoundedRectangle(track.getX(), ty, track.getWidth(), track.getBottom() - ty, 3.0f);
            const juce::Rectangle<float> thumb(r.getCentreX() - 12.0f, ty - 7.0f, 24.0f, 14.0f);
            g.setColour(juce::Colour(0xffdfe8f0));
            g.fillRoundedRectangle(thumb, 4.0f);
            g.setColour(accent);
            g.drawHorizontalLine(static_cast<int>(ty), thumb.getX() + 3.0f, thumb.getRight() - 3.0f);
        } else {
            const float tx = track.getX() + fill * track.getWidth();
            g.setColour(accent.withAlpha(0.65f));
            g.fillRoundedRectangle(track.getX(), track.getY(), tx - track.getX(), track.getHeight(), 3.0f);
            const juce::Rectangle<float> thumb(tx - 7.0f, r.getCentreY() - 12.0f, 14.0f, 24.0f);
            g.setColour(juce::Colour(0xffdfe8f0));
            g.fillRoundedRectangle(thumb, 4.0f);
            g.setColour(accent);
            g.drawVerticalLine(static_cast<int>(tx), thumb.getY() + 3.0f, thumb.getBottom() - 3.0f);
        }
        g.setColour(txt);
        g.setFont(10.5f);
        const auto valStr = (!w.binding.prefix.empty() || !w.binding.suffix.empty() || !w.binding.unit.empty())
            ? formatWidgetBindingValue(fill, w.binding, ctx.doc.scene().skin) : juce::String();
        g.drawText(valStr.isNotEmpty() ? (juce::String(w.label) + ": " + valStr) : juce::String(w.label),
                   r.withTop(r.getBottom() - 16.0f), juce::Justification::centred, true);
        break;
    }
    case model::SceneWidgetKind::RangeSlider: {
        g.setColour(bg);
        g.fillRoundedRectangle(r, cornerRadius);
        g.setColour(accent.withAlpha(0.4f));
        g.drawRoundedRectangle(r, cornerRadius, 1.2f);
        const float a = std::min(resolvedNorm, resolvedNormY);
        const float b = std::max(resolvedNorm, resolvedNormY);
        auto track = r.reduced(12.0f, 10.0f).withHeight(10.0f).withCentre({r.getCentreX(), r.getCentreY() - 4.0f});
        g.setColour(juce::Colour(0xff0b1118));
        g.fillRoundedRectangle(track, 5.0f);
        const float x1 = track.getX() + a * track.getWidth();
        const float x2 = track.getX() + b * track.getWidth();
        g.setColour(accent);
        g.fillRoundedRectangle(x1, track.getY(), std::max(6.0f, x2 - x1), track.getHeight(), 5.0f);
        g.setColour(juce::Colours::white);
        g.fillEllipse(x1 - 6.0f, track.getCentreY() - 6.0f, 12.0f, 12.0f);
        g.fillEllipse(x2 - 6.0f, track.getCentreY() - 6.0f, 12.0f, 12.0f);
        g.setColour(txt);
        g.setFont(10.5f);
        const bool hasAffix = !w.binding.prefix.empty() || !w.binding.suffix.empty() || !w.binding.unit.empty();
        const juce::String lbl = hasAffix
            ? (juce::String(w.label) + " (" + formatWidgetBindingValue(a, w.binding, ctx.doc.scene().skin)
               + " - " + formatWidgetBindingValue(b, w.bindingY.targetNodeId != 0 ? w.bindingY : w.binding, ctx.doc.scene().skin) + ")")
            : juce::String(w.label);
        g.drawText(lbl, r.withTop(r.getBottom() - 18.0f), juce::Justification::centred, true);
        break;
    }
    case model::SceneWidgetKind::RadioGroup: {
        g.setColour(bg);
        g.fillRoundedRectangle(r, cornerRadius);
        g.setColour(accent.withAlpha(0.35f));
        g.drawRoundedRectangle(r, cornerRadius, 1.1f);
        juce::StringArray opts;
        opts.addTokens(w.tabLabels.empty() ? "Sine|Tri|Saw|Square" : juce::String(w.tabLabels), "|", "");
        const int n = std::max(1, opts.size());
        const int sel = std::clamp(static_cast<int>(std::round(resolvedNorm * static_cast<float>(n - 1))), 0, n - 1);
        const float cw = (r.getWidth() - 8.0f) / static_cast<float>(n);
        for (int i = 0; i < n; ++i) {
            const juce::Rectangle<float> pill(r.getX() + 4.0f + static_cast<float>(i) * cw + 2.0f, r.getY() + 4.0f, cw - 4.0f, r.getHeight() - 8.0f);
            g.setColour(i == sel ? accent.withAlpha(0.28f) : juce::Colour(0xff0d131b));
            g.fillRoundedRectangle(pill, 4.0f);
            g.setColour(i == sel ? accent : accent.withAlpha(0.2f));
            g.drawRoundedRectangle(pill, 4.0f, 1.0f);
            g.setColour(i == sel ? juce::Colours::white : txt.withAlpha(0.75f));
            g.setFont(11.0f);
            g.drawText(opts[i], pill, juce::Justification::centred, true);
        }
        break;
    }
    case model::SceneWidgetKind::ComboBox: {
        g.setColour(bg);
        g.fillRoundedRectangle(r, cornerRadius);
        g.setColour(accent.withAlpha(0.45f));
        g.drawRoundedRectangle(r, cornerRadius, 1.2f);
        juce::StringArray opts;
        opts.addTokens(w.tabLabels.empty() ? "Option A|Option B|Option C" : juce::String(w.tabLabels), "|", "");
        const int n = std::max(1, opts.size());
        const float span = std::max(1.0e-6f, w.binding.maxValue - w.binding.minValue);
        const bool isDiscreteStep = (w.binding.step >= 0.99f && span > 0.5f);
        const int sel = isDiscreteStep
            ? std::clamp(static_cast<int>(std::lround(std::pow(std::clamp(resolvedNorm, 0.0f, 1.0f), 1.0f / std::max(0.05f, w.binding.skew)) * span)), 0, n - 1)
            : std::clamp(static_cast<int>(std::round(resolvedNorm * static_cast<float>(n - 1))), 0, n - 1);
        g.setColour(txt);
        g.setFont(w.fontSize);
        g.drawText(opts[sel], r.reduced(10.0f, 0.0f).withTrimmedRight(18.0f), juce::Justification::centredLeft, true);
        g.setColour(accent);
        g.drawText("v", r.withLeft(r.getRight() - 22.0f), juce::Justification::centred);
        break;
    }
    case model::SceneWidgetKind::TextInput: {
        g.setColour(juce::Colour(0xff0b1017));
        g.fillRoundedRectangle(r, cornerRadius);
        g.setColour(accent.withAlpha(0.55f));
        g.drawRoundedRectangle(r, cornerRadius, 1.2f);
        g.setColour(txt);
        g.setFont(w.fontSize);
        g.drawText(customText.isEmpty() ? juce::String(w.label) : customText, r.reduced(10.0f, 0.0f), juce::Justification::centredLeft, true);
        break;
    }
    case model::SceneWidgetKind::Image: {
        const auto img = WidgetImageCache::instance().getImage(w.imagePath);
        if (img.isValid()) {
            g.saveState();
            juce::Path clip;
            clip.addRoundedRectangle(r, cornerRadius);
            g.reduceClipRegion(clip);
            const float sx = r.getWidth() / static_cast<float>(std::max(1, img.getWidth()));
            const float sy = r.getHeight() / static_cast<float>(std::max(1, img.getHeight()));
            const float sc = std::min(sx, sy);
            const float dw = static_cast<float>(img.getWidth()) * sc;
            const float dh = static_cast<float>(img.getHeight()) * sc;
            g.drawImage(img,
                        juce::Rectangle<float>(r.getCentreX() - dw * 0.5f, r.getCentreY() - dh * 0.5f, dw, dh),
                        juce::RectanglePlacement::stretchToFit);
            g.restoreState();
        } else {
            g.setColour(bg.withAlpha(0.9f));
            g.fillRoundedRectangle(r, cornerRadius);
            g.setColour(accent.withAlpha(0.45f));
            g.drawRoundedRectangle(r, cornerRadius, 1.3f);
            g.setColour(txt.withAlpha(0.8f));
            g.setFont(11.0f);
            g.drawText(w.label.empty() ? "Drop Image (.png/.jpg)" : juce::String(w.label),
                       r.reduced(6.0f), juce::Justification::centred, true);
        }
        break;
    }
    case model::SceneWidgetKind::FilmStrip: {
        const auto img = WidgetImageCache::instance().getImage(w.imagePath);
        const int frames = std::max(1, w.filmstripFrames);
        const int fIdx = std::clamp(static_cast<int>(std::round(resolvedNorm * static_cast<float>(frames - 1))), 0, frames - 1);
        if (img.isValid()) {
            const int fw = w.filmstripHorizontal ? std::max(1, img.getWidth() / frames) : img.getWidth();
            const int fh = w.filmstripHorizontal ? img.getHeight() : std::max(1, img.getHeight() / frames);
            const int sx = w.filmstripHorizontal ? (fIdx * fw) : 0;
            const int sy = w.filmstripHorizontal ? 0 : (fIdx * fh);
            g.drawImage(img, static_cast<int>(r.getX()), static_cast<int>(r.getY()),
                        static_cast<int>(r.getWidth()), static_cast<int>(r.getHeight()),
                        sx, sy, fw, fh);
        } else {
            g.setColour(bg.withAlpha(0.92f));
            g.fillRoundedRectangle(r, cornerRadius);
            g.setColour(accent.withAlpha(0.55f));
            g.drawRoundedRectangle(r, cornerRadius, 1.3f);
            const float ang = -2.35f + (static_cast<float>(fIdx) / static_cast<float>(std::max(1, frames - 1))) * 4.7f;
            const float rad = std::min(r.getWidth(), r.getHeight()) * 0.34f;
            g.drawEllipse(r.getCentreX() - rad, r.getCentreY() - rad - 6.0f, rad * 2.0f, rad * 2.0f, 1.8f);
            g.drawLine(r.getCentreX(), r.getCentreY() - 6.0f,
                       r.getCentreX() + std::sin(ang) * rad * 0.8f, r.getCentreY() - 6.0f - std::cos(ang) * rad * 0.8f, 2.0f);
            g.setColour(txt);
            g.setFont(10.0f);
            g.drawText((w.label.empty() ? juce::String("FilmStrip ") : (juce::String(w.label) + " "))
                           + juce::String(fIdx + 1) + "/" + juce::String(frames),
                       r.withTop(r.getBottom() - 16.0f), juce::Justification::centred, true);
        }
        break;
    }
    case model::SceneWidgetKind::FileDrop: {
        g.setColour(bg.withAlpha(0.92f));
        g.fillRoundedRectangle(r, cornerRadius);
        const float dashes[2] = {5.0f, 4.0f};
        juce::Path borderP;
        borderP.addRoundedRectangle(r.reduced(1.5f), cornerRadius);
        juce::PathStrokeType(1.4f).createDashedStroke(borderP, borderP, dashes, 2);
        g.setColour(accent.withAlpha(0.65f));
        g.fillPath(borderP);
        std::string shownPath;
        if (const auto* nm = ctx.doc.findNodeRecursive(w.scopeNodeId ? w.scopeNodeId : w.binding.targetNodeId)) {
            if (nm->state.is_object()) {
                auto readStr = [&](const char* k) -> std::string {
                    const auto it = nm->state.find(k);
                    return (it != nm->state.end() && it->is_string()) ? it->get<std::string>() : std::string{};
                };
                shownPath = readStr("source");
                if (shownPath.empty())
                    shownPath = readStr("assetPath");
                if (shownPath.empty())
                    shownPath = readStr("filePath");
            }
        }
        if (shownPath.empty())
            shownPath = w.imagePath;
        const juce::String shown = shownPath.empty()
            ? (w.label.empty() ? juce::String("Click or Drop File / Folder") : juce::String(w.label))
            : juce::File(juce::String::fromUTF8(shownPath.c_str())).getFileName();
        g.setColour(shownPath.empty() ? txt.withAlpha(0.82f) : accent);
        g.setFont(11.5f);
        g.drawText(shown, r.reduced(8.0f), juce::Justification::centred, true);
        break;
    }
    case model::SceneWidgetKind::SampleView:
    case model::SceneWidgetKind::Sampler:
    case model::SceneWidgetKind::EnvelopeView: {
        const juce::Colour sampBg = (w.bgColor != 0xff1c222eu) ? juce::Colour(w.bgColor) : juce::Colour(0xff0b1118);
        g.setColour(sampBg);
        g.fillRoundedRectangle(r, cornerRadius);
        g.setColour(accent.withAlpha(0.45f));
        g.drawRoundedRectangle(r, cornerRadius, 1.2f);
        if (ctx.doc.scene().bevelChrome || w.widgetStyle == "crt_bezel") {
            g.setColour(juce::Colour(0x16ffffff));
            for (float sy = r.getY() + 3.0f; sy < r.getBottom() - 2.0f; sy += 4.0f)
                g.drawHorizontalLine(static_cast<int>(sy), r.getX() + 2.0f, r.getRight() - 2.0f);
        }
        const auto inner = r.reduced(8.0f, 12.0f);
        const uint64_t nid = (w.scopeNodeId != 0) ? w.scopeNodeId : w.binding.targetNodeId;
        const auto* nm = ctx.doc.findNodeRecursive(nid);

        if (w.kind == model::SceneWidgetKind::EnvelopeView) {
            float a = 0.02f, d = 0.22f, s = 0.65f, rel = 0.3f;
            float liveVal = 0.0f;
            if (nm) {
                auto getP = [&](const char* k, float fb) {
                    const auto it = nm->params.find(k);
                    return it != nm->params.end() ? it->second : fb;
                };
                a = std::clamp(getP("attack", a), 0.002f, 4.0f);
                d = std::clamp(getP("decay", d), 0.005f, 4.0f);
                s = std::clamp(getP("sustain", s), 0.0f, 1.0f);
                rel = std::clamp(getP("release", rel), 0.005f, 6.0f);
                if (nm->processor) {
                    core::NodeVisualTelemetry tele{};
                    if (nm->processor->readVisualTelemetry(tele)) liveVal = std::clamp(tele.primaryValue, 0.0f, 1.0f);
                }
            }
            const float tot = std::max(0.05f, std::sqrt(a) + std::sqrt(d) + 0.45f + std::sqrt(rel));
            const float x0 = inner.getX();
            const float xA = x0 + (std::sqrt(a) / tot) * inner.getWidth();
            const float xD = xA + (std::sqrt(d) / tot) * inner.getWidth();
            const float xS = xD + (0.45f / tot) * inner.getWidth();
            const float xR = inner.getRight();
            const float y0 = inner.getBottom();
            const float yPeak = inner.getY() + 2.0f;
            const float ySus = y0 - s * inner.getHeight();

            juce::Path fillP, strokeP;
            strokeP.startNewSubPath(x0, y0);
            strokeP.lineTo(xA, yPeak);
            strokeP.lineTo(xD, ySus);
            strokeP.lineTo(xS, ySus);
            strokeP.lineTo(xR, y0);
            fillP = strokeP;
            fillP.lineTo(x0, y0);
            fillP.closeSubPath();
            g.setColour(accent.withAlpha(0.18f));
            g.fillPath(fillP);
            g.setColour(accent);
            g.strokePath(strokeP, juce::PathStrokeType(1.8f));
            if (liveVal > 0.01f) {
                g.setColour(juce::Colours::white);
                g.fillEllipse(xS - 3.5f, y0 - liveVal * inner.getHeight() - 3.5f, 7.0f, 7.0f);
            }
        } else {
            std::array<float, 128> samples{};
            size_t got = 0;
            if (nm && nm->processor) {
                got = nm->processor->readWaveformThumb(samples);
                if (got < 2) got = nm->processor->readScopePreview(samples);
            }
            if (got < 2 && ctx.telemetry) {
                const size_t nCopy = std::min(samples.size(), ctx.telemetry->waveformSamples.size());
                for (size_t i = 0; i < nCopy; ++i) samples[i] = ctx.telemetry->waveformSamples[i];
                got = nCopy;
            }
            juce::Path wave;
            const size_t drawN = std::max<size_t>(got, 2);
            for (size_t i = 0; i < drawN; ++i) {
                const float t = static_cast<float>(i) / static_cast<float>(drawN - 1);
                const float v = (got >= 2) ? samples[i] : 0.0f;
                const float x = inner.getX() + t * inner.getWidth();
                const float y = inner.getCentreY() - std::clamp(v, -1.0f, 1.0f) * (inner.getHeight() * 0.44f);
                if (i == 0) wave.startNewSubPath(x, y); else wave.lineTo(x, y);
            }
            g.setColour(accent);
            g.strokePath(wave, juce::PathStrokeType(1.6f));
            const float startPx = inner.getX() + resolvedNorm * inner.getWidth();
            g.setColour(juce::Colours::white.withAlpha(0.85f));
            g.drawVerticalLine(static_cast<int>(startPx), inner.getY(), inner.getBottom());
            if (w.bindingY.targetNodeId != 0) {
                const float endPx = inner.getX() + resolvedNormY * inner.getWidth();
                g.setColour(accent.withAlpha(0.75f));
                g.drawVerticalLine(static_cast<int>(endPx), inner.getY(), inner.getBottom());
            }
            if (nm && nm->processor) {
                core::NodeVisualTelemetry tele{};
                if (nm->processor->readVisualTelemetry(tele) && tele.phase > 0.0f) {
                    const float playPx = inner.getX() + std::clamp(tele.phase, 0.0f, 1.0f) * inner.getWidth();
                    g.setColour(tele.stage != 0 ? accent.brighter(0.55f) : juce::Colours::white.withAlpha(0.45f));
                    g.drawVerticalLine(static_cast<int>(playPx), inner.getY(), inner.getBottom());
                }
            }
        }
        if (!w.label.empty() && w.label != "Knob") {
            g.setColour(txt.withAlpha(0.82f));
            g.setFont(10.5f);
            g.drawText(w.label, r.reduced(8.0f, 3.0f), juce::Justification::topLeft);
        }
        break;
    }
    case model::SceneWidgetKind::MidiDragExporter:
    case model::SceneWidgetKind::PresetManager: {
        g.setColour(bg);
        g.fillRoundedRectangle(r, cornerRadius);
        g.setColour(accent.withAlpha(0.55f));
        g.drawRoundedRectangle(r, cornerRadius, 1.3f);
        g.setColour(txt);
        g.setFont(11.5f);
        if (w.kind == model::SceneWidgetKind::PresetManager) {
            // 7.42: the exported plugin owns the live preset name and clears it
            // as soon as a control is moved off the stored values.
            const std::string liveName = ctx.processor.activeFactoryPresetName();
            const juce::String pTitle = liveName.empty()
                ? ((w.label.empty() || w.label == "PresetManager" || w.label == "Init Preset") ? juce::String(ctx.doc.name()) : juce::String(w.label))
                : juce::String(liveName);
            const float hw = r.getHeight();
            const auto prevR = r.withWidth(std::min(24.0f, hw));
            const auto overR = r.withLeft(r.getRight() - std::min(24.0f, hw));
            const auto saveR = r.withLeft(overR.getX() - 40.0f).withWidth(38.0f);
            const auto nextR = r.withLeft(saveR.getX() - std::min(22.0f, hw)).withWidth(std::min(22.0f, hw));
            g.setColour(accent.withAlpha(0.16f));
            g.fillRoundedRectangle(saveR.reduced(1.0f, 3.0f), 4.0f);
            g.setColour(txt);
            g.setFont(11.0f);
            g.drawText("<", prevR, juce::Justification::centred);
            g.drawText(">", nextR, juce::Justification::centred);
            g.drawText("Save", saveR, juce::Justification::centred);
            g.drawText("...", overR, juce::Justification::centred);
            const auto midR = juce::Rectangle<float>(prevR.getRight() + 4.0f, r.getY(),
                                                     std::max(24.0f, nextR.getX() - prevR.getRight() - 8.0f), r.getHeight());
            g.setFont(juce::FontOptions(11.5f, juce::Font::bold));
            g.drawText(pTitle + "  v", midR, juce::Justification::centred, true);
        } else {
            const size_t capN = ctx.processor.capturedMidiCount();
            const juce::String tail = capN > 0 ? (" (" + juce::String(capN) + " ev)") : " (Capture/C-Maj)";
            g.drawText("[Drag MIDI] " + juce::String(w.label) + tail, r, juce::Justification::centred, true);
        }
        break;
    }
    case model::SceneWidgetKind::LoopRing: {
        const float dia = std::max(28.0f, std::min(r.getWidth(), r.getHeight() - 16.0f));
        const juce::Rectangle<float> ring(r.getCentreX() - dia * 0.5f, r.getY() + 2.0f, dia, dia);
        g.setColour(bg);
        g.fillEllipse(ring);
        g.setColour(accent.withAlpha(0.25f));
        g.drawEllipse(ring.reduced(5.0f), 4.0f);
        juce::Path arc;
        const float sweep = resolvedNorm * juce::MathConstants<float>::twoPi;
        arc.addCentredArc(ring.getCentreX(), ring.getCentreY(), dia * 0.5f - 5.0f, dia * 0.5f - 5.0f, 0.0f, -juce::MathConstants<float>::halfPi, -juce::MathConstants<float>::halfPi + sweep, true);
        g.setColour(accent);
        g.strokePath(arc, juce::PathStrokeType(4.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        g.setColour(txt);
        g.setFont(10.5f);
        g.drawText(w.label, r.withTop(r.getBottom() - 16.0f), juce::Justification::centred);
        break;
    }
    case model::SceneWidgetKind::Shape:
    case model::SceneWidgetKind::PolygonShadow: {
        if (!ctx.doc.scene().showSectionPlates && w.shapeType == 0 && w.kind == model::SceneWidgetKind::Shape)
            break;
        const float effRadius = (ctx.doc.scene().layoutStyle == "pixel_flat") ? 0.0f : cornerRadius;
        const float effBorderAlpha = std::clamp(ctx.doc.scene().borderOpacity, 0.04f, 0.9f);
        auto drawGeo = [&](juce::Rectangle<float> box, bool strokeToo) {
            const float sw = std::clamp(w.strokeWidth, 0.5f, 12.0f);
            if (w.shapeType == 1) {
                g.fillEllipse(box);
                if (strokeToo) { g.setColour(accent.withAlpha(effBorderAlpha)); g.drawEllipse(box, sw); }
            } else if (w.shapeType == 2) {
                juce::Path tri;
                tri.addTriangle(box.getCentreX(), box.getY(), box.getRight(), box.getBottom(), box.getX(), box.getBottom());
                g.fillPath(tri);
                if (strokeToo) { g.setColour(accent.withAlpha(effBorderAlpha)); g.strokePath(tri, juce::PathStrokeType(sw)); }
            } else if (w.shapeType == 3) {
                juce::Path arc;
                const float rad = std::max(4.0f, std::min(box.getWidth(), box.getHeight()) * 0.45f);
                arc.addCentredArc(box.getCentreX(), box.getCentreY(), rad, rad, 0.0f,
                                  juce::degreesToRadians(w.arcStartDeg), juce::degreesToRadians(w.arcEndDeg), true);
                g.setColour(accent);
                g.strokePath(arc, juce::PathStrokeType(sw, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            } else if (w.shapeType == 4) {
                g.setColour(accent);
                g.drawLine(box.getX(), box.getBottom(), box.getRight(), box.getY(), sw);
            } else if (w.shapeType == 5) {
                juce::Path poly;
                const int sides = std::clamp(w.polygonSides, 3, 16);
                poly.addPolygon(box.getCentre(), sides, std::min(box.getWidth(), box.getHeight()) * 0.46f);
                g.fillPath(poly);
                if (strokeToo) { g.setColour(accent.withAlpha(effBorderAlpha)); g.strokePath(poly, juce::PathStrokeType(sw)); }
            } else {
                g.fillRoundedRectangle(box, effRadius);
                if (strokeToo) { g.setColour(accent.withAlpha(effBorderAlpha)); g.drawRoundedRectangle(box, effRadius, sw); }
            }
        };
        if (w.kind == model::SceneWidgetKind::PolygonShadow) {
            g.setColour(juce::Colour(0x70000000));
            drawGeo(r.translated(w.shadowOffsetX, w.shadowOffsetY), false);
        }
        g.setColour(bg.withAlpha(0.88f));
        drawGeo(r, true);

        // Render section plate header label cleanly inside upper trim (MNodes Fig. 10 & style.md parity)
        if (w.shapeType == 0 && !w.label.empty() && w.label != "Knob" && r.getHeight() >= 48.0f && r.getWidth() >= 72.0f) {
            float tx = r.getX() + 12.0f;
            const auto& scene = ctx.doc.scene();
            if (!scene.noSectionBadges && scene.layoutStyle != "pixel_flat") {
                g.setColour(accent);
                g.fillEllipse(tx, r.getY() + 11.5f, 5.5f, 5.5f);
                tx += 11.0f;
            }
            if (scene.layoutStyle == "pixel_flat") {
                g.setColour(accent);
                g.fillRect(r.getX(), r.getY(), r.getWidth(), 22.0f);
                g.setColour(juce::Colour(0xff090c18));
            } else {
                g.setColour(txt.withAlpha(0.92f));
            }
            const auto hdrFont = PlugitFontManager::instance().makeFont(&scene, 11.0f, true);
            const juce::String hdrText = (scene.uppercaseLabels || scene.lookMode == "hardware" || scene.lookMode == "software" || scene.layoutStyle == "pixel_flat")
                ? juce::String(w.label).toUpperCase()
                : juce::String(w.label);
            PlugitFontManager::drawTrackedText(g, hdrText,
                juce::Rectangle<float>(tx, r.getY() + 3.0f, std::max(24.0f, r.getRight() - tx - 10.0f), 18.0f),
                hdrFont, juce::Justification::centredLeft, scene.letterTracking * 0.5f);
            if (scene.layoutStyle != "pixel_flat") {
                g.setColour(accent.withAlpha(effBorderAlpha));
                g.drawLine(r.getX() + 10.0f, r.getY() + 25.0f, r.getRight() - 10.0f, r.getY() + 25.0f, 0.8f);
            }
        }
        break;
    }
    case model::SceneWidgetKind::ChordStrip:
        BoutiqueWidgetStyles::paintChordStripWidget(g, w, resolvedNorm, accent, bg, txt, &ctx.doc.scene());
        break;
    case model::SceneWidgetKind::StepLaneGrid: {
        const int liveStep = ctx.processor.livePlaying()
            ? std::max(0, static_cast<int>(std::floor(std::max(0.0, ctx.processor.liveBeat()) * 4.0)))
            : -1;
        BoutiqueWidgetStyles::paintStepLaneGridWidget(g, w, accent, bg, txt, ctx.telemetry, &ctx.doc.scene(), liveStep);
        break;
    }
    case model::SceneWidgetKind::RackCanvas: {
        RackInteractionOverlay ov = ctx.rackOverlay ? *ctx.rackOverlay : RackInteractionOverlay{};
        ov.showToolbar = !ctx.editMode;
        RackCanvasRuntime::paintRackCanvas(g, r, w.rackState, ov);
        break;
    }
    case model::SceneWidgetKind::States: {
        g.setColour(bg);
        g.fillRoundedRectangle(r, cornerRadius);
        g.setColour(accent.withAlpha(0.42f));
        g.drawRoundedRectangle(r, cornerRadius, 1.2f);
        const auto& states = ctx.doc.scene().states;
        const int count = std::max(4, static_cast<int>(states.size()));
        const float saveW = 42.0f;
        const float recW = 38.0f;
        const float pillsW = std::max(40.0f, r.getWidth() - saveW - recW - 10.0f);
        const float bw = pillsW / static_cast<float>(count);
        const int activeSt = std::clamp(ctx.doc.scene().activeStateIndex, 0, count - 1);
        for (int i = 0; i < count; ++i) {
            const juce::Rectangle<float> sr(r.getX() + 4.0f + static_cast<float>(i) * bw + 1.5f, r.getY() + 4.0f, bw - 3.0f, r.getHeight() - 8.0f);
            const bool active = (i == activeSt);
            g.setColour(active ? accent.withAlpha(0.34f) : juce::Colour(0xff0d131a));
            g.fillRoundedRectangle(sr, 4.0f);
            g.setColour(active ? accent : accent.withAlpha(0.25f));
            g.drawRoundedRectangle(sr, 4.0f, 1.0f);
            g.setColour(juce::Colours::white);
            g.setFont(bw < 44.0f ? 10.0f : 9.5f);
            const juce::String rawName = (static_cast<size_t>(i) < states.size() && !states[static_cast<size_t>(i)].name.empty())
                ? juce::String(states[static_cast<size_t>(i)].name)
                : ("S" + juce::String(i + 1));
            const juce::String lbl = (bw < 44.0f) ? ("S" + juce::String(i + 1)) : rawName;
            g.drawText(lbl, sr.reduced(1.5f, 0.0f), juce::Justification::centred, true);
        }
        const auto recR = juce::Rectangle<float>(r.getRight() - saveW - recW - 5.0f, r.getY() + 4.0f, recW - 2.0f, r.getHeight() - 8.0f);
        const auto savR = juce::Rectangle<float>(r.getRight() - saveW - 3.0f, r.getY() + 4.0f, saveW, r.getHeight() - 8.0f);
        g.setColour(accent.withAlpha(0.18f));
        g.fillRoundedRectangle(recR, 4.0f);
        g.fillRoundedRectangle(savR, 4.0f);
        g.setColour(txt);
        g.setFont(9.5f);
        g.drawText("Recall", recR, juce::Justification::centred);
        g.drawText("+Save", savR, juce::Justification::centred);
        break;
    }
    case model::SceneWidgetKind::StateMorpher: {
        g.setColour(bg);
        g.fillRoundedRectangle(r, cornerRadius);
        g.setColour(accent.withAlpha(0.48f));
        g.drawRoundedRectangle(r, cornerRadius, 1.2f);
        const auto& sc = ctx.doc.scene();
        const bool compactStrip = (r.getHeight() <= 56.0f);
        const float lockW = compactStrip ? std::min(50.0f, r.getWidth() * 0.42f) : 56.0f;
        const auto lockR = compactStrip
            ? juce::Rectangle<float>(r.getX() + 4.0f, r.getBottom() - 16.0f, lockW, 13.5f)
            : juce::Rectangle<float>(r.getRight() - 62.0f, r.getY() + 2.0f, 56.0f, 14.0f);
        const auto pad = compactStrip
            ? juce::Rectangle<float>(lockR.getRight() + 5.0f, r.getY() + 4.0f,
                                      std::max(16.0f, r.getRight() - lockR.getRight() - 9.0f),
                                      std::max(10.0f, r.getHeight() - 8.0f))
            : r.reduced(8.0f, 8.0f).withTrimmedTop(14.0f);

        g.setColour(juce::Colour(0xff090f16));
        g.fillRoundedRectangle(pad, 6.0f);

        if (compactStrip) {
            const float mx = std::clamp(sc.morphPadX, 0.0f, 1.0f);
            const float px = pad.getX() + 5.0f + mx * std::max(4.0f, pad.getWidth() - 10.0f);
            const float cy = pad.getCentreY();
            // Sleek horizontal groove + active gradient fill
            const auto groove = juce::Rectangle<float>(pad.getX() + 5.0f, cy - 2.5f, std::max(4.0f, pad.getWidth() - 10.0f), 5.0f);
            g.setColour(juce::Colour(0xff18222e));
            g.fillRoundedRectangle(groove, 2.5f);
            g.setColour(accent.withAlpha(0.75f));
            g.fillRoundedRectangle(groove.withWidth(std::max(2.0f, px - groove.getX())), 2.5f);
            for (size_t i = 0; i < sc.states.size(); ++i) {
                const float sx = groove.getX() + std::clamp(sc.states[i].statePosX, 0.0f, 1.0f) * groove.getWidth();
                g.setColour(accent.withAlpha(0.45f));
                g.drawLine(sx, pad.getY() + 3.0f, sx, pad.getBottom() - 3.0f, 1.0f);
            }
            g.setColour(accent.withAlpha(0.32f));
            g.fillEllipse(px - 7.5f, cy - 7.5f, 15.0f, 15.0f);
            g.setColour(juce::Colours::white);
            g.fillEllipse(px - 4.0f, cy - 4.0f, 8.0f, 8.0f);
            g.setColour(accent);
            g.drawEllipse(px - 4.0f, cy - 4.0f, 8.0f, 8.0f, 1.3f);
        } else {
            g.setColour(accent.withAlpha(0.14f));
            g.drawHorizontalLine(static_cast<int>(pad.getCentreY()), pad.getX(), pad.getRight());
            g.drawVerticalLine(static_cast<int>(pad.getCentreX()), pad.getY(), pad.getBottom());

            const float dotRad = 9.0f;
            const float dotDia = dotRad * 2.0f;
            const float px = pad.getX() + std::clamp(sc.morphPadX, 0.0f, 1.0f) * pad.getWidth();
            const float py = pad.getBottom() - std::clamp(sc.morphPadY, 0.0f, 1.0f) * pad.getHeight();
            const auto weights = ctx.doc.computeStateMorphWeightsXY(sc.morphPadX, sc.morphPadY);
            for (size_t i = 0; i < sc.states.size(); ++i) {
                const float sx = pad.getX() + dotRad + std::clamp(sc.states[i].statePosX, 0.0f, 1.0f) * std::max(2.0f, pad.getWidth() - dotDia);
                const float sy = pad.getBottom() - dotRad - std::clamp(sc.states[i].statePosY, 0.0f, 1.0f) * std::max(2.0f, pad.getHeight() - dotDia);
                const float wt = (i < weights.size()) ? weights[i] : 0.0f;
                g.setColour(accent.withAlpha(0.18f + wt * 0.65f));
                g.drawLine(px, py, sx, sy, 1.0f + wt * 1.4f);
                g.setColour(juce::Colour(0xff131c26));
                g.fillEllipse(sx - dotRad, sy - dotRad, dotDia, dotDia);
                g.setColour(accent.withAlpha(0.45f + wt * 0.55f));
                g.drawEllipse(sx - dotRad, sy - dotRad, dotDia, dotDia, 1.2f);
                g.setColour(juce::Colours::white);
                g.setFont(9.0f);
                g.drawText("S" + juce::String(i + 1),
                           juce::Rectangle<float>(sx - dotRad, sy - dotRad, dotDia, dotDia), juce::Justification::centred);
            }

            g.setColour(accent.withAlpha(0.28f));
            g.fillEllipse(px - 11.0f, py - 11.0f, 22.0f, 22.0f);
            g.setColour(juce::Colours::white);
            g.fillEllipse(px - 4.5f, py - 4.5f, 9.0f, 9.0f);
            g.setColour(accent);
            g.drawEllipse(px - 4.5f, py - 4.5f, 9.0f, 9.0f, 1.4f);
        }

        const auto hdrR = compactStrip
            ? juce::Rectangle<float>(r.getX() + 4.0f, r.getY() + 2.0f, lockW, 11.0f)
            : r.withHeight(18.0f).reduced(8.0f, 2.0f);
        g.setColour(txt.withAlpha(0.88f));
        g.setFont(compactStrip ? 8.5f : 10.0f);
        g.drawText(w.label.empty() ? "MORPH" : juce::String(w.label), hdrR,
                   compactStrip ? juce::Justification::centred : juce::Justification::centredLeft);
        g.setColour(sc.morphLockPositions ? accent.withAlpha(0.32f) : juce::Colour(0x40000000));
        g.fillRoundedRectangle(lockR, 3.0f);
        g.setColour(sc.morphLockPositions ? accent : txt.withAlpha(0.75f));
        g.setFont(8.2f);
        g.drawText(sc.morphLockPositions ? "Locked" : (compactStrip ? "Lock" : "Lock Pos"), lockR, juce::Justification::centred);
        break;
    }
    case model::SceneWidgetKind::JackIn:
    case model::SceneWidgetKind::JackOut: {
        const auto jCol = panelSignalColour(w.jackSignalType);
        const float cx = r.getCentreX();
        const float cy = r.getCentreY() - 6.0f;
        const float jr = std::max(10.0f, std::min(r.getWidth(), r.getHeight() - 16.0f) * 0.42f);
        g.setColour(juce::Colour(0xff0f161f));
        g.fillEllipse(cx - jr, cy - jr, jr * 2.0f, jr * 2.0f);
        g.setColour(jCol.withAlpha(0.85f));
        g.drawEllipse(cx - jr, cy - jr, jr * 2.0f, jr * 2.0f, 2.2f);
        g.setColour(juce::Colour(0xff06090d));
        g.fillEllipse(cx - jr * 0.48f, cy - jr * 0.48f, jr * 0.96f, jr * 0.96f);

        // Visual Plug cap icon when driven by direct Graph wire (MNodes Patch Cables parity)
        if (jackFedByGraph) {
            g.setColour(juce::Colour(0xffcbd5e1));
            g.fillEllipse(cx - jr * 0.34f, cy - jr * 0.34f, jr * 0.68f, jr * 0.68f);
            g.setColour(jCol);
            g.drawEllipse(cx - jr * 0.34f, cy - jr * 0.34f, jr * 0.68f, jr * 0.68f, 1.4f);
        }

        if (!w.stereoPairGroup.empty()) {
            g.setColour(jCol);
            g.setFont(8.5f);
            g.drawText(w.stereoChannel, juce::Rectangle<float>(cx - jr, cy - 6.0f, jr * 2.0f, 12.0f), juce::Justification::centred);
        }
        g.setColour(txt);
        g.setFont(9.5f);
        g.drawText(w.label, r.withTop(r.getBottom() - 14.0f), juce::Justification::centred, true);
        break;
    }
    default:
        break;
    }
}

inline void paintPanelJackWires(
    juce::Graphics& g,
    const model::SceneModel& scene,
    uint64_t dragSrcWidgetId = 0,
    juce::Point<float> dragCursorScene = {},
    uint64_t hoveredWidgetId = 0,
    uint64_t dragHoverDstId = 0)
{
    const float baseAlpha = std::clamp(scene.cableAlpha, 0.08f, 1.0f);
    const bool traceHover = (hoveredWidgetId != 0 && dragSrcWidgetId == 0);

    for (const auto& wire : scene.panelWires) {
        const auto* src = scene.findWidget(wire.srcWidgetId);
        const auto* dst = scene.findWidget(wire.dstWidgetId);
        if (!src || !dst) continue;
        if (!scene.isWidgetEffectivelyVisible(*src) || !scene.isWidgetEffectivelyVisible(*dst)) continue;

        const bool isTraced = traceHover && (wire.srcWidgetId == hoveredWidgetId || wire.dstWidgetId == hoveredWidgetId);
        const float wireAlpha = traceHover ? (isTraced ? 1.0f : std::max(0.14f, baseAlpha * 0.35f)) : baseAlpha;

        const juce::Point<float> a(src->x + src->w * 0.5f, src->y + src->h * 0.5f - (src->kind == model::SceneWidgetKind::JackOut ? 6.0f : 0.0f));
        const juce::Point<float> b(dst->x + dst->w * 0.5f, dst->y + dst->h * 0.5f - (dst->kind == model::SceneWidgetKind::JackIn ? 6.0f : 0.0f));
        const auto col = panelSignalColour(wire.signalType);

        const float sag = 24.0f + a.getDistanceFrom(b) * 0.14f;
        juce::Path p;
        p.startNewSubPath(a);
        p.cubicTo(a.x, a.y + sag, b.x, b.y + sag, b.x, b.y);
        g.setColour(col.withAlpha(wireAlpha * (isTraced ? 0.42f : 0.25f)));
        g.strokePath(p, juce::PathStrokeType(isTraced ? 7.5f : 6.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        g.setColour(col.withAlpha(wireAlpha));
        g.strokePath(p, juce::PathStrokeType(isTraced ? 3.0f : 2.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        g.fillEllipse(a.x - 4.0f, a.y - 4.0f, 8.0f, 8.0f);
        g.fillEllipse(b.x - 4.0f, b.y - 4.0f, 8.0f, 8.0f);
    }

    if (dragSrcWidgetId != 0) {
        if (const auto* src = scene.findWidget(dragSrcWidgetId)) {
            const juce::Point<float> a(src->x + src->w * 0.5f, src->y + src->h * 0.5f - 6.0f);
            const auto col = panelSignalColour(src->jackSignalType);
            juce::Path p;
            p.startNewSubPath(a);
            p.cubicTo(a.x, a.y + 32.0f, dragCursorScene.x, dragCursorScene.y + 32.0f, dragCursorScene.x, dragCursorScene.y);
            g.setColour(col.withAlpha(0.92f));
            g.strokePath(p, juce::PathStrokeType(2.6f));
        }
        // Busy-jack replacement amber ring vs free-jack cyan drop ring
        if (const auto* dst = scene.findWidget(dragHoverDstId)) {
            bool occupied = false;
            for (const auto& pw : scene.panelWires) {
                if (pw.dstWidgetId == dst->id) { occupied = true; break; }
            }
            const bool willReplace = occupied && !dst->jackMultipleCables;
            const juce::Colour ringCol = willReplace ? juce::Colour(0xfff59e0bu) : juce::Colour(0xff22d3eeu);
            g.setColour(ringCol.withAlpha(0.95f));
            g.drawRoundedRectangle(juce::Rectangle<float>(dst->x, dst->y, dst->w, dst->h).expanded(3.0f), 8.0f, 2.2f);
        }
    }
}

} // namespace plugit::runtime
