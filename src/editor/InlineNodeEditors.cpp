#include "plugit/editor/InlineNodeEditors.h"
#include "plugit/editor/InlineNodeEditors6B.h"
#include "plugit/editor/PlugitLookAndFeel.h"
#include "plugit/nodes/Vst3HostNode.h"
#include "plugit/runtime/LiveSceneRuntime.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <tuple>
#include <unordered_map>

namespace plugit::editor {

namespace {

float getParam(const model::NodeModel& n, const char* id, float fallback) noexcept
{
    if (const auto it = n.params.find(id); it != n.params.end())
        return it->second;
    if (n.processor) {
        for (const auto& pd : n.processor->getParameters()) {
            if (std::string_view(pd.id) == id)
                return pd.defaultValue;
        }
    }
    return fallback;
}

bool hasParam(const model::NodeModel& n, const char* id) noexcept
{
    if (!n.processor) return false;
    for (const auto& pd : n.processor->getParameters()) {
        if (std::string_view(pd.id) == id) return true;
    }
    return false;
}

void setParamLive(model::PatchDocument& doc, uint64_t nodeId, const char* id, float val)
{
    doc.setNodeParam(nodeId, id, val, false);
}

struct MaterialPreviewCacheEntry {
    uint64_t hash = 0;
    juce::Image image;
};

uint64_t hashMaterialAndSurface(
    const core::scene::PbrMaterialDesc& mat,
    const std::optional<core::scene::SurfaceProgramDesc>& surf) noexcept
{
    auto mix = [](uint64_t h, uint64_t v) noexcept -> uint64_t {
        h ^= v + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2);
        return h;
    };
    auto fBits = [](float f) noexcept -> uint32_t {
        uint32_t bits = 0;
        std::memcpy(&bits, &f, sizeof(bits));
        return bits;
    };
    uint64_t h = 0x517cc1b727220a95ull;
    h = mix(h, static_cast<uint64_t>(mat.preset));
    h = mix(h, fBits(mat.metallic));
    h = mix(h, fBits(mat.roughness));
    h = mix(h, fBits(mat.emissionIntensity));
    h = mix(h, fBits(mat.albedo.r));
    h = mix(h, fBits(mat.albedo.g));
    h = mix(h, fBits(mat.albedo.b));
    if (surf.has_value()) {
        const size_t n = std::min<size_t>(surf->opCount, surf->ops.size());
        h = mix(h, n + 1);
        h = mix(h, (static_cast<uint64_t>(surf->coordSpace) << 8) ^ static_cast<uint64_t>(surf->noiseKind));
        for (size_t i = 0; i < n; ++i) {
            const auto& op = surf->ops[i];
            h = mix(h, (static_cast<uint64_t>(op.kind) << 24)
                     ^ (static_cast<uint64_t>(op.argA) << 16)
                     ^ (static_cast<uint64_t>(op.argB) << 8)
                     ^ static_cast<uint64_t>(op.argC));
            h = mix(h, fBits(op.p0));
            h = mix(h, fBits(op.p1));
            h = mix(h, fBits(op.p2));
            h = mix(h, fBits(op.p3));
        }
    }
    return h;
}

const char* pbrPresetName(int idx) noexcept
{
    static constexpr const char* kNames[17] = {
        "Gold", "Silver", "Chrome", "Copper", "Brass", "Iron",
        "Plastic", "Rubber", "Glass", "Ceramic", "Wood", "Marble",
        "Bricks", "Tiles", "Concrete", "Neon", "Lamp"
    };
    return kNames[std::clamp(idx, 0, 16)];
}

} // namespace

InlineNodeKind classifyInlineNode(std::string_view tid) noexcept
{
    if (InlineNodeEditors6B::handlesNode(tid))
        return InlineNodeKind::SequencerGrid;
    if (tid == "flt.svf" || tid == "flt.ladder" || tid == "flt.biquad" || tid == "flt.one_pole"
        || tid == "flt.tilt" || tid == "datit.diode_ladder" || tid == "datit.sallen_key_lpf"
        || tid == "datit.korg35_hpf")
        return InlineNodeKind::FilterBode;
    if (tid == "mod.adsr" || tid == "mod.ar" || tid == "ui.widget_mse")
        return InlineNodeKind::EnvelopeAdsr;
    if (tid == "mod.lfo" || tid == "mod.poly_lfo")
        return InlineNodeKind::LfoWaveform;
    if (tid == "fx.limiter" || tid == "fx.compressor" || tid == "fx.ott_multiband" || tid == "fx.gate")
        return InlineNodeKind::DynamicsCurve;
    if (tid == "osc.basic" || tid == "osc.wavetable" || tid == "osc.wavetable_user" || tid == "osc.sub")
        return InlineNodeKind::OscillatorWave;
    if (tid == "gen.sampler")
        return InlineNodeKind::SamplerZone;
    if (tid == "math.scala_quantize" || tid == "midi.scala_tune")
        return InlineNodeKind::ScalaKeys;
    if (tid == "data.euclidean" || tid == "midi.arp")
        return InlineNodeKind::SequencerGrid;
    if (tid == "ui.widget_knob" || tid == "ui.widget_slider" || tid == "ui.widget_toggle"
        || tid == "ui.widget_button" || tid == "ui.widget_text" || tid == "ui.colour"
        || tid == "ui.box_shadow" || tid == "ui.shape" || tid == "ui.appearance_changer")
        return InlineNodeKind::UiWidgetInline;
    if (tid == "scene.root" || tid == "scene3d.view" || tid == "scene2d.world" || tid == "scene3d.world")
        return InlineNodeKind::SceneLivePreview;
    if (tid == "scene3d.material")
        return InlineNodeKind::MaterialPreviewSphere;
    if (tid == "host.vst3")
        return InlineNodeKind::Vst3PluginCard;
    if (tid == "datit.vm")
        return InlineNodeKind::DatitLiveEditor;
    return InlineNodeKind::None;
}

float inlineHeightForNode(std::string_view tid) noexcept
{
    if (tid == "util.audio_player" || tid == "flt.linear_phase_eq")
        return 140.0f;
    if (tid == "fx.stretch_pitch")
        return 78.0f;
    if (tid == "fx.neural_amp" || tid == "gen.multisampler")
        return 96.0f;
    if (tid == "ml.onnx_runtime")
        return 112.0f;
    if (tid == "ara.clip_reader")
        return 88.0f;
    if (const float h6b = InlineNodeEditors6B::inlineHeight(tid); h6b > 0.0f)
        return h6b;
    switch (classifyInlineNode(tid)) {
    case InlineNodeKind::FilterBode:            return 78.0f;
    case InlineNodeKind::EnvelopeAdsr:          return 78.0f;
    case InlineNodeKind::LfoWaveform:           return 64.0f;
    case InlineNodeKind::DynamicsCurve:         return 70.0f;
    case InlineNodeKind::OscillatorWave:        return tid == "osc.wavetable_user" ? 68.0f : 54.0f;
    case InlineNodeKind::SamplerZone:           return 68.0f;
    case InlineNodeKind::ScalaKeys:             return 56.0f;
    case InlineNodeKind::SequencerGrid:         return 48.0f;
    case InlineNodeKind::UiWidgetInline:        return tid == "ui.colour" ? 70.0f : 56.0f;
    case InlineNodeKind::SceneLivePreview:      return 148.0f;
    case InlineNodeKind::MaterialPreviewSphere: return 92.0f;
    case InlineNodeKind::Vst3PluginCard:        return 128.0f;
    case InlineNodeKind::DatitLiveEditor:       return 62.0f;
    case InlineNodeKind::None:                  return 0.0f;
    }
    return 0.0f;
}

bool nodeHasAssetPicker(std::string_view tid) noexcept
{
    return tid == "osc.wavetable_user" || tid == "gen.sampler"
        || tid == "math.scala_quantize" || tid == "util.audio_player"
        || tid == "util.folder_list" || tid == "util.file_info"
        || tid == "fx.convolver" || tid == "fx.ir_loader" || tid == "fx.neural_amp"
        || tid == "ml.onnx_runtime" || tid == "gen.multisampler";
}

void InlineNodePainter::paintInlineWidget(
    juce::Graphics& g,
    const model::NodeModel& node,
    juce::Rectangle<float> rect,
    runtime::PlugitAudioProcessor* processor)
{
    const auto kind = classifyInlineNode(node.typeId);
    if (kind == InlineNodeKind::None || rect.getHeight() < 20.0f)
        return;

    const juce::Colour accent(node.customAccentColor != 0 ? node.customAccentColor : theme::kAccentCyan);
    g.setColour(juce::Colour(0xff070c11));
    g.fillRoundedRectangle(rect, 5.0f);
    g.setColour(juce::Colour(theme::kBorderSubtle));
    g.drawRoundedRectangle(rect, 5.0f, 1.0f);

    g.setColour(juce::Colour(0xff111c27));
    for (int i = 1; i < 4; ++i) {
        const float gx = rect.getX() + rect.getWidth() * (static_cast<float>(i) * 0.25f);
        g.drawVerticalLine(static_cast<int>(gx), rect.getY() + 2.0f, rect.getBottom() - 2.0f);
    }
    for (int j = 1; j < 3; ++j) {
        const float gy = rect.getY() + rect.getHeight() * (static_cast<float>(j) * 0.333f);
        g.drawHorizontalLine(static_cast<int>(gy), rect.getX() + 2.0f, rect.getRight() - 2.0f);
    }

    const auto inner = rect.reduced(5.0f, 5.0f);
    if (InlineNodeEditors6B::paint(g, node, inner, accent))
        return;
    core::NodeVisualTelemetry tele{};
    const bool hasTele = node.processor && node.processor->readVisualTelemetry(tele);

    switch (kind) {
    case InlineNodeKind::FilterBode: {
        const char* cutKey = hasParam(node, "cutoffHz") ? "cutoffHz" : "freq";
        const float cutHz = std::clamp(getParam(node, cutKey, 1800.0f), 20.0f, 20000.0f);
        const char* resKey = hasParam(node, "resonance") ? "resonance" : "res";
        const float res = std::clamp(getParam(node, resKey, 0.25f), 0.0f, 0.98f);
        const int mode = static_cast<int>(std::round(getParam(node, "mode", 0.0f)));
        const bool isHpf = (node.typeId == "datit.korg35_hpf") || (mode == 2);
        const bool isBp  = (mode == 1);
        const bool isNt  = (mode == 3);

        juce::Path curve;
        const int steps = 48;
        const float q = 0.707f + res * 7.5f;
        for (int i = 0; i <= steps; ++i) {
            const float t = static_cast<float>(i) / static_cast<float>(steps);
            const float hz = 20.0f * std::pow(1000.0f, t);
            const float r = hz / cutHz;
            const float r2 = r * r;
            const float denom = std::sqrt(std::max(1.0e-4f, (1.0f - r2) * (1.0f - r2) + (r / q) * (r / q)));
            float mag = 1.0f / denom;
            if (isHpf) mag = r2 / denom;
            else if (isBp) mag = (r / q) / denom;
            else if (isNt) mag = std::abs(1.0f - r2) / denom;
            const float db = 20.0f * std::log10(std::clamp(mag, 0.02f, 6.0f));
            const float normY = std::clamp((db + 24.0f) / 40.0f, 0.02f, 0.98f);
            const float px = inner.getX() + t * inner.getWidth();
            const float py = inner.getBottom() - normY * inner.getHeight();
            if (i == 0) curve.startNewSubPath(px, py);
            else curve.lineTo(px, py);
        }

        const float glowAlpha = hasTele ? std::clamp(0.14f + tele.primaryValue * 0.22f, 0.14f, 0.36f) : 0.15f;
        g.setColour(accent.withAlpha(glowAlpha));
        juce::Path fill(curve);
        fill.lineTo(inner.getRight(), inner.getBottom());
        fill.lineTo(inner.getX(), inner.getBottom());
        fill.closeSubPath();
        g.fillPath(fill);

        g.setColour(accent);
        g.strokePath(curve, juce::PathStrokeType(1.7f));

        // Cutoff / Resonance handle
        const float handleT = std::clamp(std::log10(cutHz / 20.0f) / 3.0f, 0.0f, 1.0f);
        const float hx = inner.getX() + handleT * inner.getWidth();
        const float hy = inner.getBottom() - (0.25f + res * 0.65f) * inner.getHeight();
        g.setColour(accent.withAlpha(0.35f));
        g.fillEllipse(hx - 6.0f, hy - 6.0f, 12.0f, 12.0f);
        g.setColour(juce::Colours::white);
        g.fillEllipse(hx - 3.2f, hy - 3.2f, 6.4f, 6.4f);

        if (hasParam(node, "mode")) {
            static constexpr const char* kModes[4] = {"LP", "BP", "HP", "NT"};
            const auto pill = juce::Rectangle<float>(inner.getRight() - 28.0f, inner.getY() + 1.0f, 26.0f, 14.0f);
            g.setColour(juce::Colour(0xe016222f));
            g.fillRoundedRectangle(pill, 3.0f);
            g.setColour(accent);
            g.setFont(9.2f);
            g.drawText(kModes[std::clamp(mode, 0, 3)], pill, juce::Justification::centred);
        }
        break;
    }
    case InlineNodeKind::EnvelopeAdsr: {
        const float a = std::clamp(getParam(node, "attack", 0.02f), 0.001f, 4.0f);
        const float d = std::clamp(getParam(node, "decay", 0.2f), 0.001f, 4.0f);
        const float s = std::clamp(getParam(node, "sustain", 0.7f), 0.0f, 1.0f);
        const float r = std::clamp(getParam(node, "release", 0.3f), 0.001f, 6.0f);
        const bool isAr = (node.typeId == "mod.ar");
        const float brk = hasParam(node, "breakLvl") ? std::clamp(getParam(node, "breakLvl", 0.85f), 0.0f, 1.0f) : -1.0f;

        const float aFrac = std::clamp(std::sqrt(a) * 0.16f, 0.06f, 0.30f);
        const float dFrac = isAr ? 0.0f : std::clamp(std::sqrt(d) * 0.18f, 0.08f, 0.30f);
        const float rFrac = std::clamp(std::sqrt(r) * 0.16f, 0.08f, 0.32f);

        const float x0 = inner.getX();
        const float y0 = inner.getBottom();
        const float xA = x0 + inner.getWidth() * aFrac;
        const float yPeak = inner.getY() + 3.0f;
        const float xB = xA + inner.getWidth() * dFrac * 0.5f;
        const float yB = inner.getBottom() - std::max(0.0f, brk) * (inner.getHeight() - 6.0f);
        const float xD = xA + inner.getWidth() * dFrac;
        const float yS = inner.getBottom() - s * (inner.getHeight() - 6.0f);
        const float xS = std::max(xD + 6.0f, inner.getRight() - inner.getWidth() * rFrac);
        const float xR = inner.getRight();

        juce::Path env;
        env.startNewSubPath(x0, y0);
        env.lineTo(xA, yPeak);
        if (!isAr) {
            if (brk >= 0.0f) env.lineTo(xB, yB);
            env.lineTo(xD, yS);
            env.lineTo(xS, yS);
        }
        env.lineTo(xR, y0);

        juce::Path fill(env);
        fill.closeSubPath();
        g.setColour(accent.withAlpha(0.16f));
        g.fillPath(fill);
        g.setColour(accent);
        g.strokePath(env, juce::PathStrokeType(1.8f));

        auto drawNodeDot = [&](float px, float py, const char* lbl) {
            g.setColour(accent.withAlpha(0.35f));
            g.fillEllipse(px - 5.0f, py - 5.0f, 10.0f, 10.0f);
            g.setColour(juce::Colours::white);
            g.fillEllipse(px - 2.8f, py - 2.8f, 5.6f, 5.6f);
            g.setColour(juce::Colour(0xff94a3b8));
            g.setFont(8.5f);
            g.drawText(lbl, static_cast<int>(px) - 7, static_cast<int>(py) - 13, 14, 10, juce::Justification::centred);
        };
        drawNodeDot(xA, yPeak, "A");
        if (!isAr) {
            if (brk >= 0.0f) drawNodeDot(xB, yB, "B");
            drawNodeDot(xD, yS, "S");
            drawNodeDot(xS, yS, "R");
        }

        if (hasTele && tele.stage > 0) {
            float liveX = x0;
            if (tele.stage == 1) liveX = x0 + (xA - x0) * tele.phase;
            else if (tele.stage == 2) liveX = xA + (xD - xA) * tele.phase;
            else if (tele.stage == 3) liveX = (xD + xS) * 0.5f;
            else liveX = xS + (xR - xS) * tele.phase;
            const float liveY = inner.getBottom() - std::clamp(tele.primaryValue, 0.0f, 1.0f) * (inner.getHeight() - 6.0f);
            g.setColour(juce::Colour(0xfff59e0b));
            g.fillEllipse(liveX - 4.0f, liveY - 4.0f, 8.0f, 8.0f);
        }
        break;
    }
    case InlineNodeKind::LfoWaveform: {
        const int shape = static_cast<int>(std::round(getParam(node, "shape", 0.0f)));
        const float depth = std::clamp(getParam(node, "depth", 1.0f), 0.0f, 1.0f);
        const float rate = std::clamp(getParam(node, "rateHz", 2.0f), 0.05f, 40.0f);
        const float cycles = std::clamp(1.0f + std::log2(std::max(1.0f, rate)) * 0.45f, 1.0f, 4.0f);

        juce::Path wave;
        const int steps = 56;
        for (int i = 0; i <= steps; ++i) {
            const float t = static_cast<float>(i) / static_cast<float>(steps);
            const float ph = std::fmod(t * cycles, 1.0f);
            float v = 0.0f;
            if (shape == 0) v = std::sin(ph * 6.2831853f);
            else if (shape == 1) v = 1.0f - 4.0f * std::abs(ph - 0.5f);
            else if (shape == 2) v = 2.0f * ph - 1.0f;
            else if (shape == 3) v = (ph < 0.5f) ? 1.0f : -1.0f;
            else v = (static_cast<int>(ph * 4.0f) % 2 == 0) ? 0.6f : -0.7f;
            const float px = inner.getX() + t * inner.getWidth();
            const float py = inner.getCentreY() - v * depth * (inner.getHeight() * 0.42f);
            if (i == 0) wave.startNewSubPath(px, py);
            else wave.lineTo(px, py);
        }
        g.setColour(accent);
        g.strokePath(wave, juce::PathStrokeType(1.6f));

        if (hasTele) {
            const float cx = inner.getX() + std::clamp(tele.phase, 0.0f, 1.0f) * inner.getWidth();
            const float cy = inner.getCentreY() - std::clamp(tele.primaryValue, -1.0f, 1.0f) * (inner.getHeight() * 0.42f);
            g.setColour(accent.withAlpha(0.35f));
            g.drawVerticalLine(static_cast<int>(cx), inner.getY(), inner.getBottom());
            g.setColour(juce::Colours::white);
            g.fillEllipse(cx - 3.2f, cy - 3.2f, 6.4f, 6.4f);
        }

        static constexpr const char* kShapes[5] = {"SIN", "TRI", "SAW", "SQR", "S&H"};
        const auto pill = juce::Rectangle<float>(inner.getRight() - 32.0f, inner.getY() + 1.0f, 30.0f, 13.0f);
        g.setColour(juce::Colour(0xe016222f));
        g.fillRoundedRectangle(pill, 3.0f);
        g.setColour(accent);
        g.setFont(8.8f);
        g.drawText(kShapes[std::clamp(shape, 0, 4)], pill, juce::Justification::centred);
        break;
    }
    case InlineNodeKind::DynamicsCurve: {
        const bool isLim = (node.typeId == "fx.limiter");
        const float threshDb = isLim
            ? 20.0f * std::log10(std::clamp(getParam(node, "ceiling", 0.95f), 0.05f, 1.0f))
            : getParam(node, "threshDb", -18.0f);
        const float ratio = isLim ? 100.0f : std::max(1.0f, getParam(node, "ratio", 4.0f));

        g.setColour(juce::Colour(theme::kTextMuted).withAlpha(0.4f));
        g.drawLine(inner.getX(), inner.getBottom(), inner.getRight(), inner.getY(), 1.0f);

        juce::Path transfer;
        const int steps = 36;
        for (int i = 0; i <= steps; ++i) {
            const float inDb = -48.0f + (static_cast<float>(i) / static_cast<float>(steps)) * 48.0f;
            float outDb = inDb;
            if (inDb > threshDb)
                outDb = threshDb + (inDb - threshDb) / ratio;
            const float tx = inner.getX() + ((inDb + 48.0f) / 48.0f) * inner.getWidth();
            const float ty = inner.getBottom() - (std::clamp(outDb + 48.0f, 0.0f, 48.0f) / 48.0f) * inner.getHeight();
            if (i == 0) transfer.startNewSubPath(tx, ty);
            else transfer.lineTo(tx, ty);
        }
        g.setColour(accent);
        g.strokePath(transfer, juce::PathStrokeType(1.8f));

        const float kx = inner.getX() + (std::clamp(threshDb + 48.0f, 0.0f, 48.0f) / 48.0f) * inner.getWidth();
        const float ky = inner.getBottom() - (std::clamp(threshDb + 48.0f, 0.0f, 48.0f) / 48.0f) * inner.getHeight();
        g.setColour(juce::Colours::white);
        g.fillEllipse(kx - 3.0f, ky - 3.0f, 6.0f, 6.0f);

        if (hasTele) {
            const float liveInDb = std::clamp(tele.primaryValue, -48.0f, 0.0f);
            const float grDb = std::clamp(tele.secondaryValue, -24.0f, 0.0f);
            const float lx = inner.getX() + ((liveInDb + 48.0f) / 48.0f) * inner.getWidth();
            const float ly = inner.getBottom() - (std::clamp(liveInDb + grDb + 48.0f, 0.0f, 48.0f) / 48.0f) * inner.getHeight();
            g.setColour(juce::Colour(0xfff59e0b));
            g.fillEllipse(lx - 3.5f, ly - 3.5f, 7.0f, 7.0f);

            const float grFrac = std::clamp(-grDb / 18.0f, 0.0f, 1.0f);
            g.setColour(juce::Colour(0xfff59e0b).withAlpha(0.75f));
            g.fillRect(inner.getRight() - 5.0f, inner.getY(), 4.0f, inner.getHeight() * grFrac);
        }
        break;
    }
    case InlineNodeKind::OscillatorWave:
    case InlineNodeKind::SamplerZone:
    case InlineNodeKind::ScalaKeys:
    case InlineNodeKind::SequencerGrid:
        paintWaveformOrAssetWidget(g, node, inner, accent, kind);
        break;
    case InlineNodeKind::UiWidgetInline: {
        if (node.typeId == "ui.colour") {
            const float rv = std::clamp(getParam(node, "r", 0.13f), 0.0f, 1.0f);
            const float gv = std::clamp(getParam(node, "g", 0.83f), 0.0f, 1.0f);
            const float bv = std::clamp(getParam(node, "b", 0.93f), 0.0f, 1.0f);
            const float av = std::clamp(getParam(node, "a", 1.0f), 0.0f, 1.0f);
            const juce::Colour sw(static_cast<uint8_t>(rv * 255.0f), static_cast<uint8_t>(gv * 255.0f),
                                  static_cast<uint8_t>(bv * 255.0f), av);

            auto swatchR = inner.withWidth(38.0f).reduced(2.0f, 2.0f);
            g.setColour(sw);
            g.fillRoundedRectangle(swatchR, 5.0f);
            g.setColour(juce::Colours::white.withAlpha(0.4f));
            g.drawRoundedRectangle(swatchR, 5.0f, 1.0f);

            auto bars = inner.withTrimmedLeft(44.0f);
            const float rh = bars.getHeight() / 4.0f;
            const std::array<float, 4> vals{rv, gv, bv, av};
            const std::array<juce::Colour, 4> cols{
                juce::Colour(0xffef4444), juce::Colour(0xff22c55e),
                juce::Colour(0xff3b82f6), juce::Colour(0xffcbd5e1)
            };
            static constexpr const char* kCh[4] = {"R", "G", "B", "A"};
            for (int c = 0; c < 4; ++c) {
                const auto row = juce::Rectangle<float>(bars.getX(), bars.getY() + static_cast<float>(c) * rh + 1.5f,
                                                        bars.getWidth(), rh - 3.0f);
                g.setColour(juce::Colour(0xff131e29));
                g.fillRoundedRectangle(row, 2.5f);
                g.setColour(cols[static_cast<size_t>(c)].withAlpha(0.85f));
                g.fillRoundedRectangle(row.withWidth(std::max(3.0f, row.getWidth() * vals[static_cast<size_t>(c)])), 2.5f);
                g.setColour(juce::Colours::white);
                g.setFont(8.8f);
                g.drawText(kCh[c], row.reduced(3.0f, 0.0f), juce::Justification::centredLeft);
            }
        } else if (node.typeId == "ui.widget_text") {
            const auto txtStr = (node.processor && !node.processor->getProgramSource().empty())
                ? juce::String(std::string(node.processor->getProgramSource()))
                : juce::String("PLUGIT TEXT");
            g.setColour(juce::Colour(0xff0d1824));
            g.fillRoundedRectangle(inner.reduced(4.0f, 6.0f), 4.0f);
            g.setColour(accent);
            g.setFont(juce::FontOptions(12.5f, juce::Font::bold));
            g.drawText(txtStr, inner.reduced(6.0f), juce::Justification::centred, true);
        } else if (node.typeId == "ui.box_shadow" || node.typeId == "ui.shape" || node.typeId == "ui.appearance_changer") {
            const juce::Colour c = (hasTele && tele.packedColor != 0u) ? juce::Colour(tele.packedColor) : accent;
            const auto box = inner.reduced(inner.getWidth() * 0.30f, 6.0f);
            if (node.typeId == "ui.box_shadow") {
                g.setColour(c.withAlpha(0.24f));
                g.fillRoundedRectangle(box.expanded(5.0f), 9.0f);
            }
            const int shp = static_cast<int>(std::round(getParam(node, "shape", 1.0f)));
            g.setColour(c.withAlpha(0.75f));
            if (node.typeId == "ui.shape" && shp == 2) g.fillEllipse(box);
            else if (node.typeId == "ui.shape" && shp == 3) g.drawEllipse(box, 3.0f);
            else g.fillRoundedRectangle(box, 6.0f);
        } else if (node.typeId == "ui.widget_toggle" || node.typeId == "ui.widget_button") {
            const bool on = getParam(node, node.typeId == "ui.widget_toggle" ? "state" : "pressed", 1.0f) >= 0.5f;
            const auto pill = inner.reduced(14.0f, 6.0f);
            g.setColour(on ? accent.withAlpha(0.28f) : juce::Colour(theme::kBgElevated));
            g.fillRoundedRectangle(pill, 6.0f);
            g.setColour(on ? accent : juce::Colour(theme::kBorderBright));
            g.drawRoundedRectangle(pill, 6.0f, 1.4f);
            g.setColour(on ? accent : juce::Colour(0xff2d3846));
            g.fillEllipse(pill.getX() + 8.0f, pill.getCentreY() - 3.5f, 7.0f, 7.0f);
            g.setColour(juce::Colours::white);
            g.setFont(juce::FontOptions(12.0f, juce::Font::bold));
            g.drawText(on ? "ON" : "OFF", pill.withTrimmedLeft(10.0f), juce::Justification::centred);
        } else {
            const float norm = std::clamp(getParam(node, "value", 0.5f), 0.0f, 1.0f);
            const float rad = std::min(inner.getWidth(), inner.getHeight()) * 0.42f;
            const auto c = inner.getCentre().translated(0.0f, -3.0f);
            constexpr float sa = 2.3561945f, ea = 7.0685835f;
            const float va = sa + norm * (ea - sa);
            juce::Path trk, arc;
            trk.addCentredArc(c.x, c.y, rad, rad, 0.0f, sa, ea, true);
            arc.addCentredArc(c.x, c.y, rad, rad, 0.0f, sa, va, true);
            g.setColour(juce::Colour(theme::kBgElevated));
            g.strokePath(trk, juce::PathStrokeType(3.5f));
            g.setColour(accent);
            g.strokePath(arc, juce::PathStrokeType(3.5f));
            g.setColour(juce::Colours::white);
            g.drawLine(c.x, c.y, c.x + std::sin(va) * rad * 0.7f, c.y - std::cos(va) * rad * 0.7f, 2.0f);
            g.setColour(accent);
            g.setFont(9.5f);
            g.drawText(juce::String(hasTele ? tele.secondaryValue : norm, 2),
                       inner.withTop(inner.getBottom() - 12.0f), juce::Justification::centred);
        }
        break;
    }
    case InlineNodeKind::SceneLivePreview: {
        g.saveState();
        juce::Path clip;
        clip.addRoundedRectangle(inner, 4.0f);
        g.reduceClipRegion(clip);
        g.setColour(juce::Colour(0xff05080d));
        g.fillRect(inner);

        bool drewImage = false;
        std::string diag;
        bool is3D = (node.typeId == "scene3d.view" || node.typeId == "scene3d.world");
        if (processor != nullptr) {
            const auto& live = processor->liveSceneRuntime();
            const juce::Image& img = (node.typeId == "scene.root")
                ? live.getSceneImage(node.id)
                : live.getPrimarySceneImage();
            is3D = is3D || live.has3DContent();
            diag = live.lastDiagnostic();
            if (img.isValid()) {
                g.drawImage(img, inner, juce::RectanglePlacement::centred, false);
                drewImage = true;
            }
        }
        if (!drewImage) {
            g.setColour(juce::Colour(theme::kTextSecondary));
            g.setFont(10.5f);
            g.drawText("Connect objects & right-click -> Pin Preview", inner.reduced(6.0f),
                       juce::Justification::centred, true);
        }

        const auto badge = juce::Rectangle<float>(inner.getRight() - 56.0f, inner.getY() + 3.0f, 52.0f, 14.0f);
        g.setColour(juce::Colour(0xc009121b));
        g.fillRoundedRectangle(badge, 3.0f);
        g.setColour(is3D ? juce::Colour(0xff38bdf8) : juce::Colour(0xff34d399));
        g.setFont(juce::FontOptions(9.0f, juce::Font::bold));
        g.drawText(is3D ? "3D LIVE" : "2D LIVE", badge, juce::Justification::centred);

        if (!diag.empty()) {
            const auto errBox = juce::Rectangle<float>(inner.getX() + 2.0f, inner.getBottom() - 16.0f,
                                                       inner.getWidth() - 4.0f, 14.0f);
            g.setColour(juce::Colour(0xdc450a0a));
            g.fillRoundedRectangle(errBox, 3.0f);
            g.setColour(juce::Colour(0xfffca5a5));
            g.setFont(9.0f);
            g.drawText(juce::String(diag), errBox.reduced(4.0f, 0.0f), juce::Justification::centredLeft, true);
        }
        g.restoreState();
        break;
    }
    case InlineNodeKind::MaterialPreviewSphere: {
        const int presetIdx = std::clamp(static_cast<int>(std::round(getParam(node, "preset", 2.0f))), 0, 16);
        auto mat = core::scene::calibratedPbrPreset(static_cast<core::scene::PbrMaterialPreset>(presetIdx));
        if (const auto it = node.params.find("metallic"); it != node.params.end())
            mat.metallic = std::clamp(it->second, 0.0f, 1.0f);
        if (const auto it = node.params.find("roughness"); it != node.params.end())
            mat.roughness = std::clamp(it->second, 0.02f, 1.0f);
        if (const auto it = node.params.find("emission"); it != node.params.end())
            mat.emissionIntensity = std::max(0.0f, it->second);

        std::optional<core::scene::SurfaceProgramDesc> surf;
        if (processor != nullptr)
            surf = runtime::LiveSceneRuntime::compileSurfaceForNode(processor->patchDocument(), node.id);

        const float sphereSize = std::min(76.0f, inner.getHeight());
        const auto sphereBox = juce::Rectangle<float>(inner.getX(), inner.getCentreY() - sphereSize * 0.5f, sphereSize, sphereSize);
        if (processor != nullptr) {
            static std::unordered_map<uint64_t, MaterialPreviewCacheEntry> sSphereCache;
            const uint64_t h = hashMaterialAndSurface(mat, surf);
            auto& entry = sSphereCache[node.id];
            if (entry.hash != h || !entry.image.isValid()) {
                if (sSphereCache.size() > 64)
                    sSphereCache.clear();
                entry.hash = h;
                entry.image = processor->liveSceneRuntime().renderMaterialSpherePreview(mat, surf, 84, 35.0f, 1.0f);
            }
            if (entry.image.isValid())
                g.drawImage(entry.image, sphereBox, juce::RectanglePlacement::centred, false);
        } else {
            g.setColour(juce::Colour::fromFloatRGBA(mat.albedo.r, mat.albedo.g, mat.albedo.b, 1.0f));
            g.fillEllipse(sphereBox.reduced(6.0f));
        }

        const auto info = inner.withTrimmedLeft(sphereSize + 6.0f);
        g.setColour(juce::Colours::white);
        g.setFont(juce::FontOptions(11.0f, juce::Font::bold));
        g.drawText(pbrPresetName(presetIdx), info.withHeight(16.0f), juce::Justification::centredLeft, true);

        g.setColour(juce::Colour(theme::kTextSecondary));
        g.setFont(9.5f);
        const auto mStr = "Met: " + juce::String(mat.metallic, 2)
                        + "  Rgh: " + juce::String(mat.roughness, 2);
        const auto eStr = surf.has_value()
            ? ("Surf: " + juce::String(static_cast<int>(surf->opCount)) + " ops")
            : ("Emit: " + juce::String(mat.emissionIntensity, 1));
        g.drawText(mStr, info.withTop(info.getY() + 18.0f).withHeight(14.0f), juce::Justification::centredLeft, true);
        g.drawText(eStr, info.withTop(info.getY() + 34.0f).withHeight(14.0f), juce::Justification::centredLeft, true);
        break;
    }
    case InlineNodeKind::Vst3PluginCard: {
        const auto* vh = dynamic_cast<const nodes::Vst3HostNode*>(node.processor.get());
        const juce::String pName = (vh && !vh->pluginDisplayName().empty())
            ? juce::String(vh->pluginDisplayName())
            : juce::String(node.label);
        const bool hasPlugin = (vh != nullptr && !vh->pluginPath().empty());

        const auto hdr = inner.withHeight(16.0f);
        g.setColour(juce::Colour(0xffe2e8f0));
        g.setFont(juce::FontOptions(10.5f, juce::Font::bold));
        g.drawText(pName, hdr, juce::Justification::centredLeft, true);

        const auto btnStrip = inner.withTop(inner.getBottom() - 22.0f);
        const auto thumbR = inner.withTrimmedTop(18.0f).withTrimmedBottom(26.0f);
        g.setColour(juce::Colour(0xff080d14));
        g.fillRoundedRectangle(thumbR, 4.0f);
        g.setColour(accent.withAlpha(0.28f));
        g.drawRoundedRectangle(thumbR, 4.0f, 1.0f);

        bool drewThumb = false;
        if (vh != nullptr && !vh->editorThumbnailBase64().empty()) {
            const auto& b64 = vh->editorThumbnailBase64();
            uint64_t h = 14695981039346656037ull;
            for (unsigned char ch : b64) { h ^= ch; h *= 1099511628211ull; }
            struct ThumbCacheEntry { uint64_t hash = 0; juce::Image img; };
            static std::unordered_map<uint64_t, ThumbCacheEntry> sThumbCache;
            auto& entry = sThumbCache[node.id];
            if (entry.hash != h) {
                if (sThumbCache.size() > 64) sThumbCache.clear();
                entry.hash = h;
                juce::MemoryOutputStream mos;
                if (juce::Base64::convertFromBase64(mos, juce::String(b64)) && mos.getDataSize() > 8)
                    entry.img = juce::ImageFileFormat::loadFrom(mos.getData(), mos.getDataSize());
            }
            if (entry.img.isValid()) {
                g.drawImage(entry.img, thumbR.reduced(2.0f), juce::RectanglePlacement::centred, false);
                drewThumb = true;
            }
        }
        if (!drewThumb) {
            g.setColour(juce::Colour(theme::kTextSecondary));
            g.setFont(9.8f);
            g.drawText(hasPlugin ? "Click Open Editor for GUI snapshot" : "No VST3 Plugin Loaded",
                       thumbR.reduced(4.0f), juce::Justification::centred, true);
        }

        const float halfW = (btnStrip.getWidth() - 6.0f) * 0.5f;
        const auto selBtn = btnStrip.withWidth(halfW);
        const auto edBtn = btnStrip.withX(selBtn.getRight() + 6.0f).withWidth(halfW);
        for (const auto& [bRect, lbl, enabled] : {
                 std::tuple<juce::Rectangle<float>, const char*, bool>{selBtn, "Select Plugin", true},
                 std::tuple<juce::Rectangle<float>, const char*, bool>{edBtn,  "Open Editor",   hasPlugin}})
        {
            g.setColour(juce::Colour(0xff141c24));
            g.fillRoundedRectangle(bRect, 4.0f);
            g.setColour(juce::Colour(enabled ? 0x45ffffff : 0x18ffffff));
            g.drawRoundedRectangle(bRect, 4.0f, 1.0f);
            g.setColour(enabled ? juce::Colour(0xffe2e8f0) : juce::Colour(0xff64748b));
            g.setFont(juce::FontOptions(9.5f, juce::Font::bold));
            g.drawText(lbl, bRect, juce::Justification::centred, true);
        }
        break;
    }
    case InlineNodeKind::DatitLiveEditor: {
        const auto scopeR = inner.withTrimmedBottom(22.0f);
        if (node.processor) {
            std::array<float, 96> wave{};
            const size_t got = node.processor->readScopePreview(wave);
            if (got > 1) {
                juce::Path p;
                for (size_t i = 0; i < got; ++i) {
                    const float x = scopeR.getX() + (static_cast<float>(i) / static_cast<float>(got - 1)) * scopeR.getWidth();
                    const float y = scopeR.getCentreY() - std::clamp(wave[i], -1.0f, 1.0f) * (scopeR.getHeight() * 0.42f);
                    if (i == 0) p.startNewSubPath(x, y);
                    else p.lineTo(x, y);
                }
                g.setColour(accent);
                g.strokePath(p, juce::PathStrokeType(1.4f));
            }
        }
        const bool isExp = node.state.is_object() && node.state.value("datitLiveExpanded", false);
        const auto btnR = inner.withTop(inner.getBottom() - 20.0f);
        g.setColour(juce::Colour(0xff112836));
        g.fillRoundedRectangle(btnR, 4.0f);
        g.setColour(accent.withAlpha(0.55f));
        g.drawRoundedRectangle(btnR, 4.0f, 1.0f);
        g.setColour(juce::Colour(0xffe2e8f0));
        g.setFont(juce::FontOptions(9.5f, juce::Font::bold));
        g.drawText(isExp ? "Zoom In to Edit Split View" : "Live Split (Code + Graph) [+]",
                   btnR, juce::Justification::centred, true);
        break;
    }
    case InlineNodeKind::None:
        break;
    }
}

bool InlineNodePainter::handleInlineDrag(
    runtime::PlugitAudioProcessor&,
    model::PatchDocument& doc,
    const model::NodeModel& node,
    juce::Rectangle<float> rect,
    juce::Point<float> worldPos,
    bool isInitialClick,
    int& activeHandle)
{
    const auto kind = classifyInlineNode(node.typeId);
    if (kind == InlineNodeKind::None || !rect.contains(worldPos))
        return false;

    const auto inner = rect.reduced(5.0f, 5.0f);
    const float tx = std::clamp((worldPos.x - inner.getX()) / std::max(1.0f, inner.getWidth()), 0.0f, 1.0f);
    const float ty = std::clamp((inner.getBottom() - worldPos.y) / std::max(1.0f, inner.getHeight()), 0.0f, 1.0f);

    if (isInitialClick) activeHandle = -1;

    if (InlineNodeEditors6B::handleMouse(doc, node, inner, worldPos, isInitialClick, activeHandle))
        return true;

    if (kind == InlineNodeKind::FilterBode) {
        if (isInitialClick && hasParam(node, "mode")
            && juce::Rectangle<float>(inner.getRight() - 32.0f, inner.getY(), 32.0f, 16.0f).contains(worldPos))
        {
            const int cur = static_cast<int>(std::round(getParam(node, "mode", 0.0f)));
            setParamLive(doc, node.id, "mode", static_cast<float>((cur + 1) % 4));
            activeHandle = 99;
            return true;
        }
        if (activeHandle == 99) return true;
        const char* cutKey = hasParam(node, "cutoffHz") ? "cutoffHz" : "freq";
        const char* resKey = hasParam(node, "resonance") ? "resonance" : "res";
        setParamLive(doc, node.id, cutKey, 20.0f * std::pow(1000.0f, tx));
        setParamLive(doc, node.id, resKey, std::clamp((ty - 0.1f) * 1.1f, 0.0f, 0.98f));
        return true;
    }
    if (kind == InlineNodeKind::EnvelopeAdsr) {
        if (isInitialClick) {
            if (tx < 0.25f) activeHandle = 0;      // Attack
            else if (tx < 0.48f && hasParam(node, "breakLvl")) activeHandle = 1; // Break
            else if (tx < 0.72f) activeHandle = 2; // Decay / Sustain
            else activeHandle = 3;                 // Release
        }
        if (activeHandle == 0) {
            setParamLive(doc, node.id, "attack", std::max(0.002f, tx * 4.5f));
        } else if (activeHandle == 1) {
            setParamLive(doc, node.id, "breakLvl", ty);
        } else if (activeHandle == 2) {
            setParamLive(doc, node.id, "decay", std::max(0.005f, std::abs(tx - 0.25f) * 6.0f));
            setParamLive(doc, node.id, "sustain", ty);
        } else {
            setParamLive(doc, node.id, "release", std::max(0.005f, (1.0f - tx) * 8.0f));
            setParamLive(doc, node.id, "sustain", ty);
        }
        return true;
    }
    if (kind == InlineNodeKind::LfoWaveform) {
        if (isInitialClick && juce::Rectangle<float>(inner.getRight() - 34.0f, inner.getY(), 34.0f, 16.0f).contains(worldPos)) {
            const int shp = static_cast<int>(std::round(getParam(node, "shape", 0.0f)));
            setParamLive(doc, node.id, "shape", static_cast<float>((shp + 1) % 5));
            activeHandle = 99;
            return true;
        }
        if (activeHandle == 99) return true;
        setParamLive(doc, node.id, "rateHz", 0.1f + tx * 20.0f);
        setParamLive(doc, node.id, "depth", ty);
        return true;
    }
    if (kind == InlineNodeKind::DynamicsCurve) {
        if (node.typeId == "fx.limiter") {
            const float db = -24.0f + tx * 24.0f;
            setParamLive(doc, node.id, "ceiling", std::clamp(std::pow(10.0f, db / 20.0f), 0.1f, 1.0f));
        } else if (hasParam(node, "threshDb")) {
            setParamLive(doc, node.id, "threshDb", -48.0f + tx * 48.0f);
        }
        return true;
    }
    if (kind == InlineNodeKind::SequencerGrid || kind == InlineNodeKind::ScalaKeys) {
        return handleSequencerOrScalaClick(doc, node, inner, worldPos, isInitialClick);
    }
    if (kind == InlineNodeKind::UiWidgetInline) {
        if (node.typeId == "ui.colour") {
            const auto bars = inner.withTrimmedLeft(44.0f);
            if (isInitialClick && bars.contains(worldPos)) {
                const float relY = (worldPos.y - bars.getY()) / std::max(1.0f, bars.getHeight());
                activeHandle = std::clamp(static_cast<int>(relY * 4.0f), 0, 3);
            }
            if (activeHandle >= 0 && activeHandle <= 3) {
                static constexpr const char* kKeys[4] = {"r", "g", "b", "a"};
                const float bx = std::clamp((worldPos.x - bars.getX()) / std::max(1.0f, bars.getWidth()), 0.0f, 1.0f);
                setParamLive(doc, node.id, kKeys[activeHandle], bx);
                return true;
            }
        }
        if (node.typeId == "ui.widget_toggle" && isInitialClick) {
            setParamLive(doc, node.id, "state", getParam(node, "state", 1.0f) >= 0.5f ? 0.0f : 1.0f);
            return true;
        }
        if ((node.typeId == "ui.widget_knob" || node.typeId == "ui.widget_slider")) {
            setParamLive(doc, node.id, "value", tx);
            return true;
        }
    }
    return false;
}

} // namespace plugit::editor
