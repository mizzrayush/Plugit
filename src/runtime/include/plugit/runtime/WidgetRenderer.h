#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "plugit/core/VisualTelemetry.h"
#include "plugit/core/dsp/LinearPhaseEqKernel.h"
#include "plugit/model/SceneModel.h"
#include "plugit/runtime/AraTimelinePainter.h"
#include "plugit/runtime/DynamicEqWidget.h"
#include "plugit/runtime/HardwareSkinRenderer.h"
#include "plugit/runtime/BoutiqueWidgetStyles.h"
#include "plugit/runtime/MNodesWidgetPainters.h"
#include "plugit/runtime/PlugitFontManager.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include <algorithm>
#include <array>
#include <cmath>

namespace plugit::runtime {

struct RackInteractionOverlay;

struct ScenePaintContext {
    const PlugitAudioProcessor& processor;
    const model::PatchDocument& doc;
    bool editMode = false;
    uint64_t selectedWidgetId = 0;
    int activeMidiNote = -1;
    const core::VisualTelemetryFrame* telemetry = nullptr;
    float animPhaseSec = 0.0f;
    bool dicePressed = false;
    const RackInteractionOverlay* rackOverlay = nullptr;
    uint64_t focusedWidgetId = 0;
    int focusedAxis = 0;
    const std::array<bool, 128>* heldNotes = nullptr;
    juce::Image* overlayImage = nullptr;
    juce::AffineTransform sceneToOverlayPx{};
    bool gpuBackdropActive = false;
    const DynamicEqInteractionState* eqState = nullptr;
};

[[nodiscard]] inline float resolveBindingNormalized(
    const PlugitAudioProcessor& proc, const model::PatchDocument& doc, const model::ParameterBindingModel& b)
{
    float plain = b.defaultValue;
    if (b.targetNodeId != 0 && !b.targetParamName.empty()) {
        if (const auto* nm = doc.findNodeRecursive(b.targetNodeId)) {
            if (const auto it = nm->params.find(b.targetParamName); it != nm->params.end())
                plain = it->second;
        }
    }
    const int32_t resolvedSlot = proc.resolveSlotForBinding(b);
    const float slotNorm = proc.getSlotNormalizedValue(resolvedSlot);
    if (slotNorm >= 0.0f && resolvedSlot >= 0) {
        const float safeSkew = std::max(0.05f, b.skew);
        const float slotPlain = b.minValue + (b.maxValue - b.minValue) * std::pow(slotNorm, 1.0f / safeSkew);
        plain = slotPlain;
    }
    if (!std::isfinite(plain))
        plain = std::isfinite(b.defaultValue) ? b.defaultValue : b.minValue;
    const float range = std::max(1.0e-6f, b.maxValue - b.minValue);
    const float prop = std::clamp((plain - b.minValue) / range, 0.0f, 1.0f);
    return std::pow(prop, std::max(0.05f, b.skew));
}

[[nodiscard]] inline float normalizedToPlainWithSkew(float norm, const model::ParameterBindingModel& b) noexcept
{
    const float clamped = std::clamp(norm, 0.0f, 1.0f);
    const float safeSkew = std::max(0.05f, b.skew);
    return b.minValue + (b.maxValue - b.minValue) * std::pow(clamped, 1.0f / safeSkew);
}

[[nodiscard]] inline float quantizeBindingNormalized(float norm, const model::ParameterBindingModel& b) noexcept
{
    const float clamped = std::clamp(norm, 0.0f, 1.0f);
    if (b.step <= 0.0f)
        return clamped;
    const float range = std::max(1.0e-6f, b.maxValue - b.minValue);
    const float plain = normalizedToPlainWithSkew(clamped, b);
    const float snapped = std::clamp(b.minValue + std::round((plain - b.minValue) / b.step) * b.step, b.minValue, b.maxValue);
    const float prop = std::clamp((snapped - b.minValue) / range, 0.0f, 1.0f);
    return std::pow(prop, std::max(0.05f, b.skew));
}

[[nodiscard]] inline juce::String formatWidgetBindingValue(
    float norm, const model::ParameterBindingModel& b, model::SceneSkinPreset skin)
{
    if (skin == model::SceneSkinPreset::NacrePearl && b.unit.empty() && b.prefix.empty() && b.suffix.empty())
        return juce::String(static_cast<int>(std::round(norm * 100.0f))) + "%";
    const float plain = normalizedToPlainWithSkew(norm, b);
    const int decimals = (b.step >= 1.0f || std::abs(plain) >= 100.0f) ? 0 : 2;
    const juce::String core = juce::String(plain, decimals);
    const juce::String tail = !b.suffix.empty()
        ? juce::String(b.suffix)
        : (b.unit.empty() ? juce::String() : (" " + juce::String(b.unit)));
    return juce::String(b.prefix) + core + tail;
}

[[nodiscard]] inline int pianoHitTestNote(juce::Rectangle<float> r,
                                         juce::Point<float> pt,
                                         std::string_view kbStyle = {}) noexcept
{
    static constexpr int kWhiteSemis[21] = {
        0, 2, 4, 5, 7, 9, 11, 12, 14, 16, 17, 19, 21, 23, 24, 26, 28, 29, 31, 33, 35};
    static constexpr int kBlackWhiteSlot[15] = {
        0, 1, 3, 4, 5, 7, 8, 10, 11, 12, 14, 15, 17, 18, 19};
    static constexpr int kBlackSemis[15] = {
        1, 3, 6, 8, 10, 13, 15, 18, 20, 22, 25, 27, 30, 32, 34};

    const bool isPixel = (kbStyle == "pixel_flat");
    const bool isMini = (kbStyle == "mini_scale");
    const bool threeOct = (!isMini) && (r.getWidth() >= 560.0f);
    const int numWhite = isMini ? 7 : (threeOct ? 21 : 14);
    const int numBlack = isMini ? 5 : (threeOct ? 15 : 10);
    const auto keysArea = r.reduced(isPixel ? 2.0f : 3.0f);
    const float ww = keysArea.getWidth() / static_cast<float>(numWhite);
    const float bw = ww * 0.62f;
    const float bh = keysArea.getHeight() * 0.60f;
    for (int i = 0; i < numBlack; ++i) {
        const float bx = keysArea.getX() + (static_cast<float>(kBlackWhiteSlot[i]) + 1.0f) * ww - bw * 0.5f;
        const juce::Rectangle<float> br(bx, keysArea.getY(), bw, bh);
        if (br.contains(pt))
            return 48 + kBlackSemis[i];
    }
    const int wIdx = std::clamp(static_cast<int>((pt.x - keysArea.getX()) / std::max(1.0f, ww)), 0, numWhite - 1);
    return 48 + kWhiteSemis[wIdx];
}

inline void drawCrtDisplayOverlay(juce::Graphics& g, juce::Rectangle<float> r, float radius, bool enabled)
{
    if (!enabled)
        return;
    g.setColour(juce::Colour(0x16ffffff));
    for (float sy = r.getY() + 3.0f; sy < r.getBottom() - 2.0f; sy += 4.0f)
        g.drawHorizontalLine(static_cast<int>(sy), r.getX() + 2.0f, r.getRight() - 2.0f);
    g.setColour(juce::Colour(0x36000000));
    g.drawRoundedRectangle(r.reduced(1.5f), std::max(1.0f, radius - 1.0f), 1.5f);
}

} // namespace plugit::runtime

#include "plugit/runtime/WidgetRendererExtra.h"

namespace plugit::runtime {

struct ResolvedWidgetStyle {
    juce::Colour accent;
    juce::Colour bg;
    juce::Colour text;
    float cornerRadius = 8.0f;
    float shadowBlur = 0.0f;
    juce::String customText;
};

[[nodiscard]] inline ResolvedWidgetStyle resolveWidgetStyle(
    const model::SceneWidgetModel& w, const ScenePaintContext& ctx)
{
    ResolvedWidgetStyle st{
        juce::Colour(w.accentColor),
        juce::Colour(w.bgColor),
        juce::Colour(w.textColor),
        w.cornerRadius,
        w.shadowBlur,
        juce::String(w.label),
    };

    const uint64_t appId = (w.appearanceNodeId != 0) ? w.appearanceNodeId : w.binding.targetNodeId;
    if (appId != 0) {
        if (const auto* nm = ctx.doc.findNodeRecursive(appId); nm && nm->processor) {
            core::NodeVisualTelemetry tele{};
            if (nm->processor->readVisualTelemetry(tele)) {
                if (tele.packedColor != 0u && (nm->typeId == "ui.colour" || nm->typeId == "ui.appearance_changer"
                    || nm->typeId == "ui.box_shadow" || nm->typeId == "ui.shape"))
                    st.accent = juce::Colour(tele.packedColor);
                if (nm->typeId == "ui.box_shadow")
                    st.shadowBlur = std::clamp(tele.primaryValue, 0.0f, 32.0f);
                else if (nm->typeId == "ui.shape")
                    st.cornerRadius = std::clamp(tele.secondaryValue, 0.0f, 32.0f);
            }
            if (nm->typeId == "ui.widget_text") {
                const auto txtSrc = nm->processor->getProgramSource();
                if (!txtSrc.empty())
                    st.customText = juce::String(std::string(txtSrc));
            }
        }
    }
    return st;
}

inline void paintSceneWidget(juce::Graphics& g, const model::SceneWidgetModel& w, const ScenePaintContext& ctx)
{
    const juce::Rectangle<float> r(w.x, w.y, w.w, w.h);
    auto st = resolveWidgetStyle(w, ctx);
    const float audioEnergy = ctx.telemetry
        ? std::clamp(std::max(ctx.telemetry->peakL, ctx.telemetry->peakR), 0.0f, 1.0f)
        : 0.0f;
    if (w.audioReactiveTarget == "glow")
        st.shadowBlur += audioEnergy * 18.0f;
    else if (w.audioReactiveTarget == "accent")
        st.accent = st.accent.interpolatedWith(juce::Colours::white, audioEnergy * 0.45f);

    const bool reactiveScale = (w.audioReactiveTarget == "scale" && audioEnergy > 0.005f);
    juce::Graphics::ScopedSaveState reactiveState(g);
    if (reactiveScale) {
        const float sc = 1.0f + audioEnergy * 0.045f;
        g.addTransform(juce::AffineTransform::scale(sc, sc, r.getCentreX(), r.getCentreY()));
    }

    const juce::Colour& accent = st.accent;
    const juce::Colour& bg = st.bg;
    const juce::Colour& txt = st.text;

    if (st.shadowBlur > 0.5f) {
        for (int pass = 3; pass >= 1; --pass) {
            const float spread = st.shadowBlur * (static_cast<float>(pass) * 0.25f);
            g.setColour(accent.withAlpha(0.08f));
            g.fillRoundedRectangle(r.expanded(spread), st.cornerRadius + spread * 0.5f);
        }
    }

    if (w.bgGradientEndColor != 0u) {
        juce::ColourGradient grad(bg, r.getTopLeft(), juce::Colour(w.bgGradientEndColor), r.getBottomLeft(), false);
        g.setGradientFill(grad);
        g.fillRoundedRectangle(r, st.cornerRadius);
    }

    switch (w.kind) {
    case model::SceneWidgetKind::RotaryKnob: {
        const float norm = resolveBindingNormalized(ctx.processor, ctx.doc, w.binding);
        const auto valStr = formatWidgetBindingValue(norm, w.binding, ctx.doc.scene().skin);
        const std::string effKnob = !w.widgetStyle.empty() ? w.widgetStyle : ctx.doc.scene().knobStyle;
        if (effKnob == "ceramic_3d") {
            BoutiqueWidgetStyles::paintKnob3DCeramic(g, r, accent, txt, w.label, valStr, norm, &ctx.doc.scene());
        } else {
            HardwareSkinRenderer::paintSkinnedKnob(
                g, r, ctx.doc.scene().skin, accent, bg, txt, w.label, valStr, norm, &ctx.doc.scene(), effKnob);
        }

        // Modulation Ring + Relative Depth (Shift-drag mod amount)
        if (w.modulationDisplay || (w.knobRangeWhileMoving && ctx.selectedWidgetId == w.id)) {
            constexpr float kStartAng = -2.35619f;
            constexpr float kEndAng   =  2.35619f;
            const float cx = r.getCentreX();
            const float cy = r.getY() + std::min(r.getWidth(), r.getHeight() - 18.0f) * 0.5f + 2.0f;
            const float rad = std::max(14.0f, std::min(r.getWidth(), r.getHeight() - 18.0f) * 0.5f - 2.0f);
            const float baseAng = kStartAng + norm * (kEndAng - kStartAng);
            const float span = w.knobModAmount * (kEndAng - kStartAng) * 0.45f;
            const float a1 = w.knobRelativeDepth ? std::clamp(baseAng - span * 0.5f, kStartAng, kEndAng) : kStartAng;
            const float a2 = w.knobRelativeDepth ? std::clamp(baseAng + span * 0.5f, kStartAng, kEndAng)
                                                 : std::clamp(baseAng + span, kStartAng, kEndAng);
            juce::Path modArc;
            modArc.addCentredArc(cx, cy, rad, rad, 0.0f, a1, a2, true);
            g.setColour(juce::Colour(0xff82dca0u).withAlpha(0.85f));
            g.strokePath(modArc, juce::PathStrokeType(2.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }
        break;
    }
    case model::SceneWidgetKind::VerticalSlider:
    case model::SceneWidgetKind::HorizontalSlider: {
        const float norm = resolveBindingNormalized(ctx.processor, ctx.doc, w.binding);
        const std::string effSlider = !w.widgetStyle.empty() ? w.widgetStyle : ctx.doc.scene().sliderStyle;
        const auto valStr = (!w.binding.prefix.empty() || !w.binding.suffix.empty() || !w.binding.unit.empty()
                             || effSlider == "hairline" || effSlider == "segmented_bar" || effSlider == "fader_cap")
            ? formatWidgetBindingValue(norm, w.binding, ctx.doc.scene().skin)
            : juce::String();
        const bool isVert = (w.kind == model::SceneWidgetKind::VerticalSlider);
        if (effSlider == "segmented_bar") {
            BoutiqueWidgetStyles::paintSegmentedBarSlider(g, r, accent, txt, w.label, valStr, norm, isVert, &ctx.doc.scene());
        } else if (effSlider == "hairline") {
            BoutiqueWidgetStyles::paintHairlineSlider(g, r, accent, txt, w.label, valStr, norm, isVert, &ctx.doc.scene());
        } else {
            HardwareSkinRenderer::paintSkinnedSlider(
                g, r, ctx.doc.scene().skin, accent, bg, txt, w.label, norm, isVert, &ctx.doc.scene(), valStr, effSlider);
        }
        break;
    }
    case model::SceneWidgetKind::XYPad: {
        g.setColour(bg);
        g.fillRoundedRectangle(r, 8.0f);
        g.setColour(accent.withAlpha(0.45f));
        g.drawRoundedRectangle(r, 8.0f, 1.5f);

        const float nx = resolveBindingNormalized(ctx.processor, ctx.doc, w.binding);
        const float ny = resolveBindingNormalized(ctx.processor, ctx.doc, w.bindingY);
        const auto pad = r.reduced(8.0f, 8.0f).withTrimmedBottom(18.0f);
        g.setColour(accent.withAlpha(0.09f));
        for (int gi = 1; gi < 4; ++gi) {
            const float f = static_cast<float>(gi) * 0.25f;
            g.drawHorizontalLine(static_cast<int>(pad.getY() + pad.getHeight() * f), pad.getX(), pad.getRight());
            g.drawVerticalLine(static_cast<int>(pad.getX() + pad.getWidth() * f), pad.getY(), pad.getBottom());
        }
        const float cx = pad.getX() + nx * pad.getWidth();
        const float cy = pad.getBottom() - ny * pad.getHeight();

        g.setColour(accent.withAlpha(0.32f));
        g.drawHorizontalLine(static_cast<int>(cy), pad.getX(), pad.getRight());
        g.drawVerticalLine(static_cast<int>(cx), pad.getY(), pad.getBottom());
        g.setColour(accent.withAlpha(0.24f));
        g.fillEllipse(cx - 12.0f, cy - 12.0f, 24.0f, 24.0f);
        g.setColour(accent);
        g.fillEllipse(cx - 6.5f, cy - 6.5f, 13.0f, 13.0f);
        g.setColour(juce::Colours::white);
        g.fillEllipse(cx - 2.2f, cy - 2.2f, 4.4f, 4.4f);

        g.setColour(txt);
        g.setFont(11.5f);
        g.drawText(w.label, r.withTop(r.getBottom() - 18.0f), juce::Justification::centred);
        break;
    }
    case model::SceneWidgetKind::ToggleButton:
    case model::SceneWidgetKind::MomentaryButton: {
        const float norm = resolveBindingNormalized(ctx.processor, ctx.doc, w.binding);
        const bool on = norm >= 0.5f;
        const std::string effTog = !w.widgetStyle.empty() ? w.widgetStyle : ctx.doc.scene().toggleStyle;
        if (effTog == "metal_toggle") {
            MNodesWidgetPainters::paintMetalToggle(g, r, on, w.label, accent, bg, txt, &ctx.doc.scene());
            break;
        }
        if (effTog == "pill_switch" || effTog == "pixel_btn" || ctx.doc.scene().layoutStyle == "pixel_flat") {
            BoutiqueWidgetStyles::paintPillToggle(g, r, accent, bg, txt, w.label, on, &ctx.doc.scene());
            break;
        }
        g.setColour(on ? accent.withAlpha(0.24f) : bg);
        g.fillRoundedRectangle(r, st.cornerRadius);
        g.setColour(on ? accent : accent.withAlpha(0.35f));
        g.drawRoundedRectangle(r, st.cornerRadius, 1.3f);
        // Hardware LED indicator dot
        g.setColour(on ? accent : juce::Colour(0xff2c3543));
        g.fillEllipse(r.getX() + 10.0f, r.getCentreY() - 3.5f, 7.0f, 7.0f);
        g.setColour(txt);
        g.setFont(PlugitFontManager::instance().makeFont(&ctx.doc.scene(), w.fontSize, false));
        g.drawText(w.label, r.withTrimmedLeft(12.0f), juce::Justification::centred);
        break;
    }
    case model::SceneWidgetKind::Label: {
        g.setColour(txt);
        const auto lblFont = PlugitFontManager::instance().makeFont(&ctx.doc.scene(), w.fontSize, true);
        PlugitFontManager::drawTrackedText(g, st.customText, r, lblFont, juce::Justification::centredLeft, ctx.doc.scene().letterTracking);
        break;
    }
    case model::SceneWidgetKind::Keyboard: {
        const std::string effKb = !w.widgetStyle.empty() ? w.widgetStyle : ctx.doc.scene().keyboardStyle;
        if (effKb == "beveled_3d") {
            MNodesWidgetPainters::paintBeveled3DKeyboard(
                g, r, accent, &ctx.doc.scene(), ctx.activeMidiNote, ctx.heldNotes);
            break;
        }
        if (effKb == "frosted_scale" || effKb == "pixel_flat" || effKb == "mini_scale") {
            BoutiqueWidgetStyles::paintThemeMatchedKeyboard(
                g, r, effKb, accent, &ctx.doc.scene(), ctx.activeMidiNote, ctx.heldNotes);
            break;
        }
        static constexpr int kWhiteSemis[21] = {
            0, 2, 4, 5, 7, 9, 11, 12, 14, 16, 17, 19, 21, 23, 24, 26, 28, 29, 31, 33, 35};
        static constexpr int kBlackWhiteSlot[15] = {
            0, 1, 3, 4, 5, 7, 8, 10, 11, 12, 14, 15, 17, 18, 19};
        static constexpr int kBlackSemis[15] = {
            1, 3, 6, 8, 10, 13, 15, 18, 20, 22, 25, 27, 30, 32, 34};

        g.setColour(juce::Colour(0xff0b1016));
        g.fillRoundedRectangle(r, 6.0f);
        g.setColour(accent.withAlpha(0.25f));
        g.drawRoundedRectangle(r, 6.0f, 1.0f);

        const bool threeOct = (r.getWidth() >= 560.0f);
        const int numWhite = threeOct ? 21 : 14;
        const int numBlack = threeOct ? 15 : 10;
        const auto keysArea = r.reduced(3.0f, 3.0f);
        const float ww = keysArea.getWidth() / static_cast<float>(numWhite);
        auto isHeld = [&ctx](int midiNote) noexcept {
            return (midiNote == ctx.activeMidiNote)
                || (ctx.heldNotes != nullptr && midiNote >= 0 && midiNote < 128
                    && (*ctx.heldNotes)[static_cast<size_t>(midiNote)]);
        };

        for (int i = 0; i < numWhite; ++i) {
            const int note = 48 + kWhiteSemis[i];
            const bool active = isHeld(note);
            const juce::Rectangle<float> wr(
                keysArea.getX() + static_cast<float>(i) * ww + 0.8f,
                keysArea.getY(),
                std::max(2.0f, ww - 1.6f),
                keysArea.getHeight());
            if (active) {
                g.setColour(accent.withAlpha(0.32f));
                g.fillRoundedRectangle(wr.expanded(1.0f), 3.0f);
                g.setColour(accent);
            } else {
                g.setColour(juce::Colour(0xffe6edf5));
            }
            g.fillRoundedRectangle(wr, 2.5f);
            if (!active) {
                g.setColour(juce::Colour(0x40ffffff));
                g.fillRect(wr.getX() + 1.0f, wr.getY() + 1.0f, wr.getWidth() - 2.0f, 3.0f);
            }
        }

        const float bw = ww * 0.62f;
        const float bh = keysArea.getHeight() * 0.60f;
        for (int i = 0; i < numBlack; ++i) {
            const int note = 48 + kBlackSemis[i];
            const bool active = isHeld(note);
            const float bx = keysArea.getX() + (static_cast<float>(kBlackWhiteSlot[i]) + 1.0f) * ww - bw * 0.5f;
            const juce::Rectangle<float> br(bx, keysArea.getY(), bw, bh);
            g.setColour(juce::Colour(0x70000000));
            g.fillRoundedRectangle(br.translated(0.0f, 1.5f), 2.5f);
            if (active) {
                g.setColour(accent.brighter(0.15f));
                g.fillRoundedRectangle(br, 2.5f);
            } else {
                g.setColour(juce::Colour(0xff141921));
                g.fillRoundedRectangle(br, 2.5f);
                g.setColour(juce::Colour(0x30ffffff));
                g.drawRoundedRectangle(br, 2.5f, 0.8f);
            }
        }
        break;
    }
    case model::SceneWidgetKind::LevelMeter: {
        const float l = std::clamp(ctx.processor.masterPeakLeft(), 0.0f, 1.0f);
        const float rLvl = std::clamp(ctx.processor.masterPeakRight(), 0.0f, 1.0f);
        const std::string effMeter = !w.widgetStyle.empty() ? w.widgetStyle : ctx.doc.scene().meterStyle;
        if (effMeter == "needle_vu") {
            HardwareSkinRenderer::paintNeedleVuMeter(
                g, r, accent, bg, txt, l, rLvl, w.label, juce::String(ctx.doc.scene().fontName));
            break;
        }
        const bool isSegLed = (effMeter == "seg_led");
        const float effRadius = (ctx.doc.scene().layoutStyle == "pixel_flat") ? 0.0f : ctx.doc.scene().borderRadiusPx;
        g.setColour(ctx.doc.scene().layoutStyle == "pixel_flat" ? juce::Colour(0xff080c1c)
                    : (isSegLed ? juce::Colour(0xff060a0e) : juce::Colour(0xff0a0f15)));
        g.fillRoundedRectangle(r, effRadius);
        g.setColour(accent.withAlpha(ctx.doc.scene().layoutStyle == "pixel_flat" ? 0.85f
                                     : (isSegLed ? 0.55f : ctx.doc.scene().borderOpacity)));
        g.drawRoundedRectangle(r, effRadius, 1.0f);
        auto inner = r.reduced(5.0f);
        auto ledColourForIdx = [&](int s, int total) noexcept -> juce::Colour {
            if (!isSegLed)
                return (s >= total - 2) ? juce::Colour(0xffef4444)
                                        : ((s >= total - 5) ? juce::Colour(0xfff59e0b) : accent);
            const float f = static_cast<float>(s + 1) / static_cast<float>(std::max(1, total));
            if (f > 0.88f) return juce::Colour(0xffef4444); // Red (+0 dB clip LED)
            if (f > 0.68f) return juce::Colour(0xfff59e0b); // Amber (-6 dB)
            return juce::Colour(0xff22c55e);                // Broadcast green LED
        };
        if (r.getWidth() > r.getHeight() * 1.15f) {
            const auto hdr = inner.removeFromTop(14.0f);
            g.setColour(txt.withAlpha(0.75f));
            g.setFont(9.5f);
            g.drawText(w.label.empty() ? (isSegLed ? "LED PEAK" : "STEREO OUT") : juce::String(w.label),
                       hdr, juce::Justification::centredLeft, true);
            const auto scaleRow = inner.removeFromBottom(11.0f).withTrimmedLeft(16.0f);
            g.setColour(txt.withAlpha(0.55f));
            g.setFont(7.8f);
            const float swScale = scaleRow.getWidth();
            g.drawText("-24", scaleRow.getX(), scaleRow.getY(), 24.0f, scaleRow.getHeight(), juce::Justification::centredLeft);
            g.drawText("-12", scaleRow.getX() + swScale * 0.38f, scaleRow.getY(), 24.0f, scaleRow.getHeight(), juce::Justification::centred);
            g.drawText("-6", scaleRow.getX() + swScale * 0.66f, scaleRow.getY(), 20.0f, scaleRow.getHeight(), juce::Justification::centred);
            g.drawText("0dB", scaleRow.getRight() - 22.0f, scaleRow.getY(), 22.0f, scaleRow.getHeight(), juce::Justification::centredRight);

            const float chH = std::max(6.0f, (inner.getHeight() - 6.0f) * 0.5f);
            auto topRow = inner.removeFromTop(chH);
            inner.removeFromTop(4.0f);
            auto botRow = inner.removeFromTop(chH);

            auto drawHBar = [&](juce::Rectangle<float> row, const char* tag, float lvl) {
                auto tagR = row.removeFromLeft(14.0f);
                g.setColour(txt.withAlpha(0.7f));
                g.setFont(9.0f);
                g.drawText(tag, tagR, juce::Justification::centredLeft);
                constexpr int kSegs = 24;
                const float gap = isSegLed ? 2.5f : 2.0f;
                const float sw = std::max(2.0f, (row.getWidth() - gap * (kSegs - 1)) / static_cast<float>(kSegs));
                const int litCount = static_cast<int>(std::round(lvl * kSegs));
                for (int s = 0; s < kSegs; ++s) {
                    const float sx = row.getX() + static_cast<float>(s) * (sw + gap);
                    const bool lit = (s < litCount);
                    const bool isPeakLed = isSegLed && litCount > 0 && (s == litCount - 1);
                    const auto segCol = ledColourForIdx(s, kSegs);
                    g.setColour(lit ? (isPeakLed ? segCol.brighter(0.35f) : segCol)
                                    : (isSegLed ? segCol.withAlpha(0.14f) : juce::Colour(0xff151e28)));
                    g.fillRoundedRectangle(sx, row.getY() + 1.0f, sw, std::max(3.0f, row.getHeight() - 2.0f), isSegLed ? 1.0f : 1.5f);
                }
            };
            drawHBar(topRow, "L", l);
            drawHBar(botRow, "R", rLvl);
            break;
        }
        auto leftBar = inner.removeFromLeft(inner.getWidth() * 0.46f);
        inner.removeFromLeft(3.0f);

        auto drawSegmented = [&](juce::Rectangle<float> col, float lvl) {
            constexpr int kSegs = 14;
            const float gap = isSegLed ? 2.4f : 2.0f;
            const float sh = std::max(1.0f, (col.getHeight() - gap * (kSegs - 1)) / static_cast<float>(kSegs));
            const int litCount = static_cast<int>(std::round(lvl * kSegs));
            for (int s = 0; s < kSegs; ++s) {
                const float y = col.getBottom() - static_cast<float>(s + 1) * sh - static_cast<float>(s) * gap;
                const bool lit = (s < litCount);
                const bool isPeakLed = isSegLed && litCount > 0 && (s == litCount - 1);
                const auto segCol = ledColourForIdx(s, kSegs);
                g.setColour(lit ? (isPeakLed ? segCol.brighter(0.35f) : segCol)
                                : (isSegLed ? segCol.withAlpha(0.14f) : juce::Colour(0xff151e28)));
                g.fillRoundedRectangle(col.getX(), y, col.getWidth(), sh, isSegLed ? 1.0f : 1.5f);
            }
        };
        drawSegmented(leftBar, l);
        drawSegmented(inner, rLvl);
        break;
    }
    case model::SceneWidgetKind::ScopeDisplay: {
        const juce::Colour scopeBg = (w.bgColor != 0xff1c222eu) ? juce::Colour(w.bgColor) : juce::Colour(0xff0b1016);
        g.setColour(scopeBg);
        g.fillRoundedRectangle(r, st.cornerRadius);
        g.setColour(accent.withAlpha(0.35f));
        g.drawRoundedRectangle(r, st.cornerRadius, 1.2f);
        drawCrtDisplayOverlay(g, r, st.cornerRadius, ctx.doc.scene().bevelChrome || w.widgetStyle == "crt_bezel");
        const bool showScopeLabel = !w.label.empty() && w.label != "Knob";
        if (showScopeLabel) {
            g.setColour(juce::Colour(0xff94a3b8));
            g.setFont(10.0f);
            g.drawText(w.label, r.withHeight(18.0f).reduced(8.0f, 2.0f), juce::Justification::centredLeft, true);
        }
        const auto waveRect = r.reduced(8.0f, 8.0f).withTrimmedTop(showScopeLabel ? 14.0f : 2.0f);
        g.setColour(juce::Colour(0xff16212e));
        g.drawHorizontalLine(static_cast<int>(waveRect.getCentreY()), waveRect.getX(), waveRect.getRight());
        g.drawVerticalLine(static_cast<int>(waveRect.getCentreX()), waveRect.getY(), waveRect.getBottom());
        if (const auto* nm = ctx.doc.findNodeRecursive(w.scopeNodeId); nm && nm->processor) {
            std::array<float, 192> samples{};
            const size_t got = nm->processor->readScopePreview(samples);
            if (got > 1) {
                juce::Path path;
                for (size_t s = 0; s < got; ++s) {
                    const float px = waveRect.getX() + (static_cast<float>(s) / static_cast<float>(got - 1)) * waveRect.getWidth();
                    const float py = waveRect.getCentreY() - std::clamp(samples[s], -1.0f, 1.0f) * (waveRect.getHeight() * 0.45f);
                    if (s == 0) path.startNewSubPath(px, py);
                    else path.lineTo(px, py);
                }
                g.setColour(accent.withAlpha(0.28f));
                g.strokePath(path, juce::PathStrokeType(4.2f));
                g.setColour(accent);
                g.strokePath(path, juce::PathStrokeType(1.7f));
            }
        }
        break;
    }
    case model::SceneWidgetKind::MseEditor: {
        const juce::Colour mseBg = (w.bgColor != 0xff1c222eu) ? juce::Colour(w.bgColor) : juce::Colour(0xff0a1118);
        g.setColour(mseBg);
        g.fillRoundedRectangle(r, st.cornerRadius);
        g.setColour(accent.withAlpha(0.4f));
        g.drawRoundedRectangle(r, st.cornerRadius, 1.2f);
        drawCrtDisplayOverlay(g, r, st.cornerRadius, ctx.doc.scene().bevelChrome || w.widgetStyle == "crt_bezel");

        auto header = r.withHeight(22.0f).reduced(8.0f, 2.0f);
        g.setColour(txt);
        g.setFont(juce::FontOptions(11.5f, juce::Font::bold));
        g.drawText(st.customText.isEmpty() ? "MULTI ENVELOPE" : st.customText, header, juce::Justification::centredLeft);

        auto presetRow = r.withTop(r.getBottom() - 22.0f).reduced(8.0f, 3.0f);
        auto grid = r.withTrimmedTop(24.0f).withTrimmedBottom(24.0f).reduced(8.0f, 4.0f);

        const int div = std::clamp(w.gridDiv, 2, 12);
        g.setColour(juce::Colour(0xff14222f));
        for (int i = 1; i < div; ++i) {
            const float gx = grid.getX() + grid.getWidth() * (static_cast<float>(i) / static_cast<float>(div));
            g.drawVerticalLine(static_cast<int>(gx), grid.getY(), grid.getBottom());
            const float gy = grid.getY() + grid.getHeight() * (static_cast<float>(i) / static_cast<float>(div));
            g.drawHorizontalLine(static_cast<int>(gy), grid.getX(), grid.getRight());
        }

        const uint64_t nid = (w.binding.targetNodeId != 0) ? w.binding.targetNodeId : w.scopeNodeId;
        bool isMseCycle = false;
        float a = 0.02f, d = 0.18f, brk = 0.8f, s = 0.55f, rel = 0.35f, crv = 0.0f;
        float mseRate = 1.5f, mseP1 = 1.0f, mseP2 = 0.4f, mseP3 = 0.8f;
        core::NodeVisualTelemetry tele{};
        bool hasTele = false;
        if (const auto* nm = ctx.doc.findNodeRecursive(nid)) {
            isMseCycle = (nm->typeId == "mod.mse");
            auto getP = [&](const char* k, float fb) {
                const auto it = nm->params.find(k);
                return (it != nm->params.end()) ? it->second : fb;
            };
            if (isMseCycle) {
                mseRate = std::clamp(getP("rateHz", 1.5f), 0.1f, 20.0f);
                mseP1 = std::clamp(getP("p1", 1.0f), 0.0f, 1.0f);
                mseP2 = std::clamp(getP("p2", 0.4f), 0.0f, 1.0f);
                mseP3 = std::clamp(getP("p3", 0.8f), 0.0f, 1.0f);
            } else {
                a = std::clamp(getP("attack", a), 0.002f, 4.0f);
                d = std::clamp(getP("decay", d), 0.005f, 4.0f);
                s = std::clamp(getP("sustain", s), 0.0f, 1.0f);
                brk = nm->params.contains("breakLvl") ? std::clamp(getP("breakLvl", brk), 0.0f, 1.0f) : (0.5f + 0.5f * s);
                rel = std::clamp(getP("release", rel), 0.005f, 6.0f);
                crv = std::clamp(getP("curve", crv), -1.0f, 1.0f);
            }
            if (nm->processor) hasTele = nm->processor->readVisualTelemetry(tele);
        }

        const float x0 = grid.getX();
        const float y0 = grid.getBottom();
        const float xR = grid.getRight();
        const float gw = std::max(16.0f, grid.getWidth());
        const float gh = std::max(12.0f, grid.getHeight() - 4.0f);
        float xA = x0, yA = grid.getY() + 3.0f;
        float xB = x0, yB = y0;
        float xD = x0, yS = y0;
        float xS = xR, yRdot = y0;
        const char* dotLbl[4] = {"A", "B", "S", "R"};

        juce::Path env;
        if (isMseCycle) {
            const float rNorm = std::clamp(std::log2(mseRate / 0.1f) / std::log2(200.0f), 0.0f, 1.0f);
            xA = x0 + 0.22f * gw; yA = y0 - mseP1 * gh;
            xB = x0 + 0.48f * gw; yB = y0 - mseP2 * gh;
            xD = x0 + 0.74f * gw; yS = y0 - mseP3 * gh;
            xS = x0 + (0.96f - rNorm * 0.14f) * gw; yRdot = y0 - 0.5f * mseP3 * gh;
            env.startNewSubPath(x0, y0);
            env.lineTo(xA, yA);
            env.lineTo(xB, yB);
            env.lineTo(xD, yS);
            env.lineTo(xR, y0);
            dotLbl[0] = "P1"; dotLbl[1] = "P2"; dotLbl[2] = "P3"; dotLbl[3] = "Hz";
            g.setColour(accent.withAlpha(0.85f));
            g.setFont(9.5f);
            g.drawText(juce::String(mseRate, 1) + " Hz", header, juce::Justification::centredRight);
        } else {
            const float aW = std::clamp(std::sqrt(a) * 0.14f, 0.06f, 0.28f) * gw;
            const float dW = std::clamp(std::sqrt(d) * 0.18f, 0.08f, 0.32f) * gw;
            const float rW = std::clamp(std::sqrt(rel) * 0.16f, 0.08f, 0.30f) * gw;
            xA = x0 + aW;
            yA = grid.getY() + 3.0f;
            xB = xA + dW * 0.45f;
            yB = y0 - brk * gh;
            xD = xA + dW;
            yS = y0 - s * gh;
            xS = std::max(xD + 8.0f, xR - rW);
            yRdot = yS;

            env.startNewSubPath(x0, y0);
            const float bend = crv * 18.0f;
            env.quadraticTo((x0 + xA) * 0.5f, (y0 + yA) * 0.5f - bend, xA, yA);
            env.lineTo(xB, yB);
            env.quadraticTo((xB + xD) * 0.5f, (yB + yS) * 0.5f + bend * 0.5f, xD, yS);
            env.lineTo(xS, yS);
            env.quadraticTo((xS + xR) * 0.5f, (yS + y0) * 0.5f + bend, xR, y0);
        }

        juce::Path fill(env);
        fill.closeSubPath();
        g.setColour(accent.withAlpha(0.16f));
        g.fillPath(fill);
        g.setColour(accent);
        g.strokePath(env, juce::PathStrokeType(2.0f));

        auto dot = [&](float px, float py, const char* lbl) {
            g.setColour(accent.withAlpha(0.35f));
            g.fillEllipse(px - 6.0f, py - 6.0f, 12.0f, 12.0f);
            g.setColour(juce::Colours::white);
            g.fillEllipse(px - 3.2f, py - 3.2f, 6.4f, 6.4f);
            g.setColour(juce::Colour(0xff94a3b8));
            g.setFont(9.0f);
            g.drawText(lbl, static_cast<int>(px) - 10, static_cast<int>(py) - 15, 20, 11, juce::Justification::centred);
        };
        dot(xA, yA, dotLbl[0]);
        dot(xB, yB, dotLbl[1]);
        dot(xD, yS, dotLbl[2]);
        dot(xS, yRdot, dotLbl[3]);

        if (hasTele && tele.stage > 0) {
            float liveX = x0;
            if (tele.stage == 1) liveX = x0 + (xA - x0) * tele.phase;
            else if (tele.stage == 2) liveX = xA + (xD - xA) * tele.phase;
            else if (tele.stage == 3) liveX = (xD + xS) * 0.5f;
            else if (tele.stage == 4) liveX = xS + (xR - xS) * tele.phase;
            const float liveY = grid.getBottom() - std::clamp(tele.primaryValue, 0.0f, 1.0f) * (grid.getHeight() - 4.0f);
            g.setColour(juce::Colour(0xfff59e0b));
            g.fillEllipse(liveX - 4.5f, liveY - 4.5f, 9.0f, 9.0f);
        }

        static constexpr const char* kPresets[4] = {"Init", "Pluck", "Pad", "Gate"};
        const float pw = presetRow.getWidth() / 4.0f;
        for (int p = 0; p < 4; ++p) {
            const auto pr = juce::Rectangle<float>(presetRow.getX() + static_cast<float>(p) * pw + 2.0f,
                                                   presetRow.getY(), pw - 4.0f, presetRow.getHeight());
            g.setColour(juce::Colour(0xff16212d));
            g.fillRoundedRectangle(pr, 3.0f);
            g.setColour(accent.withAlpha(0.75f));
            g.setFont(9.5f);
            g.drawText(kPresets[p], pr, juce::Justification::centred);
        }
        break;
    }
    case model::SceneWidgetKind::ShaderOrb: {
        const float nx = resolveBindingNormalized(ctx.processor, ctx.doc, w.binding);
        const float ny = resolveBindingNormalized(ctx.processor, ctx.doc, w.bindingY);
        const core::VisualTelemetryFrame emptyTele{};
        const auto& tele = ctx.telemetry ? *ctx.telemetry : emptyTele;
        HardwareSkinRenderer::paintShaderOrbWidget(g, r, accent, nx, ny, tele, ctx.animPhaseSec, w.label);
        break;
    }
    case model::SceneWidgetKind::SpectrumAnalyzer: {
        const core::VisualTelemetryFrame emptyTele{};
        const auto& tele = ctx.telemetry ? *ctx.telemetry : emptyTele;
        const bool drawCrt = ctx.doc.scene().bevelChrome || w.widgetStyle == "crt_bezel";
        HardwareSkinRenderer::paintSpectrumAnalyzerWidget(
            g, r, accent, tele, w.label, w.bgColor, drawCrt);
        const uint64_t eqNid = (w.scopeNodeId != 0) ? w.scopeNodeId : w.binding.targetNodeId;
        if (const auto* eqNode = ctx.doc.findNodeRecursive(eqNid)) {
            if (eqNode->typeId == "flt.linear_phase_eq") {
                const auto defs = core::dsp::LinearPhaseEqKernel::defaultBands();
                std::array<core::dsp::EqBandSpec, core::dsp::LinearPhaseEqKernel::kNumBands> specs{};
                auto rp = [&](const char* k, float fb) noexcept {
                    const auto it = eqNode->params.find(k);
                    return it != eqNode->params.end() ? it->second : fb;
                };
                for (size_t b = 0; b < core::dsp::LinearPhaseEqKernel::kNumBands; ++b) {
                    char idEn[16]{}, idTp[16]{}, idFr[16]{}, idGn[16]{}, idQ[16]{};
                    std::snprintf(idEn, sizeof(idEn), "b%zu_en", b);
                    std::snprintf(idTp, sizeof(idTp), "b%zu_type", b);
                    std::snprintf(idFr, sizeof(idFr), "b%zu_freq", b);
                    std::snprintf(idGn, sizeof(idGn), "b%zu_gain", b);
                    std::snprintf(idQ, sizeof(idQ), "b%zu_q", b);
                    specs[b].enabled = rp(idEn, defs[b].enabled ? 1.0f : 0.0f) >= 0.5f;
                    specs[b].type = static_cast<core::dsp::EqFilterType>(
                        std::clamp(static_cast<int>(std::round(rp(idTp, static_cast<float>(defs[b].type)))), 0, 4));
                    specs[b].freqHz = std::clamp(rp(idFr, defs[b].freqHz), 20.0f, 20000.0f);
                    specs[b].gainDb = std::clamp(rp(idGn, defs[b].gainDb), -24.0f, 24.0f);
                    specs[b].q = std::clamp(rp(idQ, defs[b].q), 0.2f, 12.0f);
                }
                const auto plot = r.reduced(8.0f, 8.0f).withTrimmedTop(14.0f);
                const double sr = std::max(8000.0, ctx.processor.currentSampleRateHz());
                juce::Path eqCurve;
                for (int i = 0; i <= 72; ++i) {
                    const float t = static_cast<float>(i) / 72.0f;
                    const float hz = 20.0f * std::pow(10.0f, t * 3.0f);
                    const float db = core::dsp::LinearPhaseEqKernel::evaluateMagnitudeDb(specs, sr, hz);
                    const float x = plot.getX() + t * plot.getWidth();
                    const float y = plot.getY() + ((24.0f - std::clamp(db, -24.0f, 24.0f)) / 48.0f) * plot.getHeight();
                    if (i == 0) eqCurve.startNewSubPath(x, y);
                    else eqCurve.lineTo(x, y);
                }
                g.setColour(juce::Colour(0xfffbbf24));
                g.strokePath(eqCurve, juce::PathStrokeType(2.0f));
            }
        }
        break;
    }
    case model::SceneWidgetKind::TabRack: {
        const int grp = std::clamp(w.tabGroupIndex, 0, 3);
        const int activePg = ctx.doc.scene().activeTabByGroup[grp];
        HardwareSkinRenderer::paintTabRackWidget(g, w, activePg, accent, bg);
        break;
    }
    case model::SceneWidgetKind::DiceButton: {
        HardwareSkinRenderer::paintDiceButtonWidget(g, r, accent, ctx.dicePressed && ctx.selectedWidgetId == w.id);
        break;
    }
    case model::SceneWidgetKind::RadialStepSequencer: {
        MNodesWidgetPainters::paintRadialStepSequencer(
            g, r, w, ctx.processor, ctx.doc.scene(), accent, txt, ctx.animPhaseSec);
        break;
    }
    case model::SceneWidgetKind::Stepper: {
        const float norm = resolveBindingNormalized(ctx.processor, ctx.doc, w.binding);
        const juce::String valStr = formatWidgetBindingValue(norm, w.binding, ctx.doc.scene().skin);
        MNodesWidgetPainters::paintStepperWidget(
            g, r, w, ctx.doc.scene(), st.customText, valStr, accent, bg, txt);
        break;
    }
    case model::SceneWidgetKind::LedReadout: {
        const float norm = resolveBindingNormalized(ctx.processor, ctx.doc, w.binding);
        const juce::String valStr = formatWidgetBindingValue(norm, w.binding, ctx.doc.scene().skin);
        MNodesWidgetPainters::paintLedReadout(
            g, r, w, ctx.doc.scene(), st.customText, valStr, accent, bg, txt);
        break;
    }
    case model::SceneWidgetKind::AnalogVuDual: {
        const float l = ctx.telemetry ? std::clamp(ctx.telemetry->rmsL * 1.4f, 0.0f, 1.0f) : 0.0f;
        const float rr = ctx.telemetry ? std::clamp(ctx.telemetry->rmsR * 1.4f, 0.0f, 1.0f) : 0.0f;
        MNodesWidgetPainters::paintAnalogVuDual(
            g, r, w, ctx.doc.scene(), st.customText, l, rr, accent, bg, txt);
        break;
    }
    case model::SceneWidgetKind::TapeReelMeter: {
        const float l = ctx.telemetry ? std::clamp(ctx.telemetry->rmsL * 1.4f, 0.0f, 1.0f) : 0.0f;
        const float rr = ctx.telemetry ? std::clamp(ctx.telemetry->rmsR * 1.4f, 0.0f, 1.0f) : 0.0f;
        MNodesWidgetPainters::paintTapeReelMeter(
            g, r, w, ctx.doc.scene(), st.customText, l, rr, ctx.animPhaseSec, accent, bg, txt);
        break;
    }
    case model::SceneWidgetKind::ShaderViewport: {
        MNodesWidgetPainters::paintInsetShaderViewport(
            g, r, w, ctx.doc.scene(), ctx.telemetry, ctx.animPhaseSec, accent, txt,
            ctx.gpuBackdropActive && !ctx.editMode, ctx.overlayImage, ctx.sceneToOverlayPx);
        break;
    }
    case model::SceneWidgetKind::Viewport3D: {
        MNodesWidgetPainters::paintInsetViewport3D(
            g, r, w, ctx.doc.scene(), ctx.processor, ctx.animPhaseSec, accent, txt,
            ctx.gpuBackdropActive && !ctx.editMode, ctx.overlayImage, ctx.sceneToOverlayPx);
        break;
    }
    case model::SceneWidgetKind::ScriptCanvas: {
        MNodesWidgetPainters::paintInsetScriptCanvas(
            g, r, w, ctx.doc, ctx.doc.scene(), ctx.telemetry, accent, txt,
            ctx.gpuBackdropActive && !ctx.editMode, ctx.overlayImage, ctx.sceneToOverlayPx);
        break;
    }
    case model::SceneWidgetKind::AraTimelineEditor: {
        AraTimelinePainter::paintTimeline(g, r, w, ctx.doc.scene(), ctx.processor, ctx.animPhaseSec);
        break;
    }
    case model::SceneWidgetKind::DynamicEq: {
        DynamicEqInteractionState stEq{};
        DynamicEqWidget::paint(g, r, w, ctx.doc, ctx.eqState ? *ctx.eqState : stEq);
        break;
    }
    case model::SceneWidgetKind::CustomNativeView: {
        if (ctx.editMode) {
            g.setColour(bg.withAlpha(0.75f));
            g.fillRoundedRectangle(r, st.cornerRadius);
            g.setColour(accent.withAlpha(0.5f));
            g.drawRoundedRectangle(r.reduced(0.5f), st.cornerRadius, 1.2f);
            g.setColour(txt.withAlpha(0.8f));
            g.setFont(11.0f);
            g.drawText(w.label.empty() ? "Custom C++ UI Slot" : w.label,
                       r.toNearestInt(), juce::Justification::centred);
        }
        break;
    }
    default: {
        const float normX = resolveBindingNormalized(ctx.processor, ctx.doc, w.binding);
        const float normY = resolveBindingNormalized(ctx.processor, ctx.doc, w.bindingY);
        paintExtraSceneWidget(g, w, ctx, accent, bg, txt, st.customText, st.cornerRadius, normX, normY,
                              ctx.doc.isPanelJackFedByGraph(w.id));
        break;
    }
    }

    if (ctx.editMode && ctx.selectedWidgetId == w.id) {
        g.setColour(juce::Colours::white);
        g.drawRoundedRectangle(r.expanded(2.0f), 6.0f, 1.6f);
        // Bottom-right resize handle
        g.fillRect(r.getRight() - 7.0f, r.getBottom() - 7.0f, 8.0f, 8.0f);
    }
}

} // namespace plugit::runtime
