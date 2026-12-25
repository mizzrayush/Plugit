#include "plugit/runtime/DynamicEqWidget.h"
#include "plugit/core/dsp/DynamicEqKernel.h"
#include "plugit/nodes/DynamicEqNode.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <mutex>

namespace plugit::runtime::DynamicEqWidget {

using namespace plugit::core::dsp;
using plugit::nodes::DynamicEqNode;
using plugit::nodes::DynEqBandSnapshot;
using plugit::nodes::DynEqSpectrumSource;

namespace {

constexpr float kMinFreq = 20.0f;
constexpr float kMaxFreq = 20000.0f;
constexpr float kMinGain = -24.0f;
constexpr float kMaxGain = 24.0f;
constexpr float kPadL = 34.0f;
constexpr float kPadR = 12.0f;
constexpr float kPadT = 24.0f;
constexpr float kPadB = 22.0f;

juce::Rectangle<float> plotRect(const juce::Rectangle<float>& b) noexcept
{
    return juce::Rectangle<float>(b.getX() + kPadL, b.getY() + kPadT,
                                  std::max(40.0f, b.getWidth() - kPadL - kPadR),
                                  std::max(40.0f, b.getHeight() - kPadT - kPadB));
}

struct TopBarRects {
    juce::Rectangle<float> srcBtn, frzBtn, tiltBtn, autoBtn;
};

TopBarRects topBarRects(const juce::Rectangle<float>& b) noexcept
{
    const float y = b.getY() + 3.0f;
    const float h = 17.0f;
    float x = b.getRight() - 10.0f;
    auto take = [&](float w) {
        x -= w;
        const juce::Rectangle<float> r(x, y, w, h);
        x -= 4.0f;
        return r;
    };
    TopBarRects t;
    t.autoBtn = take(44.0f);
    t.tiltBtn = take(54.0f);
    t.frzBtn  = take(36.0f);
    t.srcBtn  = take(44.0f);
    return t;
}

struct InspectorRects {
    juce::Rectangle<float> bar;
    juce::Rectangle<float> shapeBtn, slopeBtn, modeBtn;
    std::array<juce::Rectangle<float>, 5> dials; // Freq, Gain, Q, Dyn, Thresh
    juce::Rectangle<float> soloBtn, delBtn;
};

InspectorRects inspectorRects(const juce::Rectangle<float>& b) noexcept
{
    const auto pr = plotRect(b);
    const float bw = std::min(pr.getWidth() - 16.0f, 560.0f);
    const float bh = 38.0f;
    const float bx = pr.getCentreX() - bw * 0.5f;
    const float by = pr.getBottom() - bh - 6.0f;
    InspectorRects ir{};
    ir.bar = juce::Rectangle<float>(bx, by, bw, bh);
    auto r = ir.bar.reduced(6.0f, 5.0f);
    r.removeFromLeft(26.0f); // band # badge
    ir.shapeBtn = r.removeFromLeft(66.0f); r.removeFromLeft(3.0f);
    ir.slopeBtn = r.removeFromLeft(44.0f); r.removeFromLeft(3.0f);
    ir.modeBtn  = r.removeFromLeft(30.0f); r.removeFromLeft(5.0f);

    ir.delBtn  = r.removeFromRight(24.0f); r.removeFromRight(3.0f);
    ir.soloBtn = r.removeFromRight(32.0f); r.removeFromRight(5.0f);

    const float dialW = std::max(34.0f, (r.getWidth() - 12.0f) / 5.0f);
    for (int i = 0; i < 5; ++i) {
        ir.dials[static_cast<size_t>(i)] = r.removeFromLeft(dialW);
        r.removeFromLeft(3.0f);
    }
    return ir;
}

float tiltDbForMode(int mode) noexcept
{
    return (mode == 2) ? 4.5f : (mode == 1 ? 3.0f : 0.0f);
}

const char* spectrumSourceLabel(int src) noexcept
{
    return (src == 1) ? "PRE" : (src == 2 ? "SC" : "POST");
}

juce::Colour bandColour(size_t bandIdx) noexcept
{
    const float hue = std::fmod(0.54f + static_cast<float>(bandIdx) * 0.137f, 1.0f);
    return juce::Colour::fromHSV(hue, 0.78f, 0.96f, 1.0f);
}

const char* bandTypeName(DynEqBandType t) noexcept
{
    switch (t) {
    case DynEqBandType::Bell:      return "Bell";
    case DynEqBandType::LowShelf:  return "Low Shelf";
    case DynEqBandType::HighShelf: return "High Shelf";
    case DynEqBandType::LowCut:    return "Low Cut";
    case DynEqBandType::HighCut:   return "High Cut";
    case DynEqBandType::Notch:     return "Notch";
    case DynEqBandType::BandPass:  return "Band Pass";
    case DynEqBandType::TiltShelf: return "Tilt Shelf";
    }
    return "Bell";
}

const char* bandTypeShort(DynEqBandType t) noexcept
{
    switch (t) {
    case DynEqBandType::Bell:      return "Bell";
    case DynEqBandType::LowShelf:  return "L.Shelf";
    case DynEqBandType::HighShelf: return "H.Shelf";
    case DynEqBandType::LowCut:    return "L.Cut";
    case DynEqBandType::HighCut:   return "H.Cut";
    case DynEqBandType::Notch:     return "Notch";
    case DynEqBandType::BandPass:  return "BP";
    case DynEqBandType::TiltShelf: return "Tilt";
    }
    return "Bell";
}

const char* slopeShort(DynEqSlope s) noexcept
{
    switch (s) {
    case DynEqSlope::Db6:  return "6 dB";
    case DynEqSlope::Db12: return "12 dB";
    case DynEqSlope::Db18: return "18 dB";
    case DynEqSlope::Db24: return "24 dB";
    case DynEqSlope::Db36: return "36 dB";
    case DynEqSlope::Db48: return "48 dB";
    }
    return "12 dB";
}

const char* stereoModeName(DynEqStereoMode m) noexcept
{
    switch (m) {
    case DynEqStereoMode::Stereo: return "Stereo";
    case DynEqStereoMode::Left:   return "Left";
    case DynEqStereoMode::Right:  return "Right";
    case DynEqStereoMode::Mid:    return "Mid";
    case DynEqStereoMode::Side:   return "Side";
    }
    return "Stereo";
}

const char* stereoModeShort(DynEqStereoMode m) noexcept
{
    switch (m) {
    case DynEqStereoMode::Stereo: return "ST";
    case DynEqStereoMode::Left:   return "L";
    case DynEqStereoMode::Right:  return "R";
    case DynEqStereoMode::Mid:    return "M";
    case DynEqStereoMode::Side:   return "S";
    }
    return "ST";
}

DynamicEqNode* findEqNode(const model::PatchDocument& doc, uint64_t eqNodeId) noexcept
{
    const auto* nm = doc.findNodeRecursive(eqNodeId);
    if (!nm || !nm->processor)
        return nullptr;
    return dynamic_cast<DynamicEqNode*>(nm->processor.get());
}

void writeBandParam(
    PlugitAudioProcessor& proc,
    uint64_t eqNodeId,
    size_t band,
    int field,
    float value,
    bool pushUndo)
{
    static constexpr const char* kFieldIds[10] = {
        "en", "type", "freq", "gain", "q", "dyn", "thresh", "mode", "solo", "slope"
    };
    if (band >= kDynamicEqMaxBands || field < 0 || field >= 10)
        return;

    const std::string paramId = "b" + std::to_string(band) + "_" + kFieldIds[field];
    const uint32_t paramIdx = DynamicEqNode::bandParamIndex(band, field);
    std::lock_guard<std::mutex> lock(proc.modelMutex());
    auto& doc = proc.patchDocument();
    if (pushUndo)
        doc.commitHistoryCheckpoint("Edit Dynamic EQ");
    if (auto* nm = doc.findNodeRecursive(eqNodeId)) {
        nm->params[paramId] = value;
        if (nm->processor)
            nm->processor->setParameter(paramIdx, value);
    }
}

void writeGlobalParam(PlugitAudioProcessor& proc, uint64_t eqNodeId, uint32_t paramIdx, const char* id, float value)
{
    std::lock_guard<std::mutex> lock(proc.modelMutex());
    auto& doc = proc.patchDocument();
    doc.commitHistoryCheckpoint("Toggle Dynamic EQ Global");
    if (auto* nm = doc.findNodeRecursive(eqNodeId)) {
        nm->params[id] = value;
        if (nm->processor)
            nm->processor->setParameter(paramIdx, value);
    }
}

DynEqBandType inferInitialType(float freqHz) noexcept
{
    if (freqHz < 55.0f) return DynEqBandType::LowCut;
    if (freqHz < 130.0f) return DynEqBandType::LowShelf;
    if (freqHz > 14000.0f) return DynEqBandType::HighCut;
    if (freqHz > 7500.0f) return DynEqBandType::HighShelf;
    return DynEqBandType::Bell;
}

float dialCurrentValue(const DynEqBandParams& p, int dialIdx) noexcept
{
    switch (dialIdx) {
    case 0: return p.freqHz;
    case 1: return p.gainDb;
    case 2: return p.q;
    case 3: return p.dynRangeDb;
    case 4: return p.dynThreshDb;
    default: return 0.0f;
    }
}

juce::String formatFreq(float hz)
{
    if (hz >= 1000.0f)
        return juce::String(hz / 1000.0f, hz >= 10000.0f ? 1 : 2) + "k";
    return juce::String(static_cast<int>(std::round(hz))) + "Hz";
}

void drawPill(juce::Graphics& g, const juce::Rectangle<float>& r, const juce::String& text,
              bool active, juce::Colour accent)
{
    g.setColour(active ? accent.withAlpha(0.28f) : juce::Colour(0x881e293bu));
    g.fillRoundedRectangle(r, 4.0f);
    g.setColour(active ? accent.withAlpha(0.85f) : juce::Colour(0x44ffffffu));
    g.drawRoundedRectangle(r.reduced(0.5f), 4.0f, 0.9f);
    g.setColour(active ? juce::Colours::white : juce::Colour(0xffcbd5e1u));
    g.setFont(juce::Font(juce::FontOptions(9.0f).withStyle("Bold")));
    g.drawText(text, r.toNearestInt(), juce::Justification::centred);
}

void paintSpectrumPath(juce::Graphics& g, const juce::Rectangle<float>& pr,
                       const std::array<float, 128>& specDb, juce::Colour stroke, float fillAlpha)
{
    juce::Path specPath;
    specPath.startNewSubPath(pr.getX(), pr.getBottom());
    for (size_t i = 0; i < specDb.size(); ++i) {
        const float nx = static_cast<float>(i) / static_cast<float>(specDb.size() - 1);
        const float ny = std::clamp((-specDb[i]) / 90.0f, 0.0f, 1.0f);
        specPath.lineTo(pr.getX() + nx * pr.getWidth(), pr.getY() + ny * pr.getHeight());
    }
    specPath.lineTo(pr.getRight(), pr.getBottom());
    specPath.closeSubPath();
    if (fillAlpha > 0.001f) {
        g.setColour(stroke.withAlpha(fillAlpha));
        g.fillPath(specPath);
    }
    g.setColour(stroke.withAlpha(0.45f));
    g.strokePath(specPath, juce::PathStrokeType(1.0f));
}

} // namespace

float freqToNormX(float freqHz) noexcept
{
    const float f = std::clamp(freqHz, kMinFreq, kMaxFreq);
    return std::log(f / kMinFreq) / std::log(kMaxFreq / kMinFreq);
}

float normXToFreq(float normX) noexcept
{
    const float t = std::clamp(normX, 0.0f, 1.0f);
    return kMinFreq * std::pow(kMaxFreq / kMinFreq, t);
}

float gainDbToNormY(float gainDb) noexcept
{
    const float g = std::clamp(gainDb, kMinGain, kMaxGain);
    return (kMaxGain - g) / (kMaxGain - kMinGain);
}

float normYToGainDb(float normY) noexcept
{
    const float t = std::clamp(normY, 0.0f, 1.0f);
    return kMaxGain - t * (kMaxGain - kMinGain);
}

void paint(
    juce::Graphics& g,
    const juce::Rectangle<float>& bounds,
    const model::SceneWidgetModel& widget,
    const model::PatchDocument& doc,
    const DynamicEqInteractionState& state)
{
    const auto bg = juce::Colour(widget.bgColor == 0 ? 0xff0b1019u : widget.bgColor);
    const auto accent = juce::Colour(widget.accentColor == 0 ? 0xff38bdf8u : widget.accentColor);
    g.setColour(bg);
    g.fillRoundedRectangle(bounds, widget.cornerRadius);
    g.setColour(accent.withAlpha(0.28f));
    g.drawRoundedRectangle(bounds.reduced(0.5f), widget.cornerRadius, 1.0f);

    const auto pr = plotRect(bounds);

    // Header title
    g.setColour(juce::Colour(widget.textColor).withAlpha(0.88f));
    g.setFont(juce::Font(juce::FontOptions(11.0f).withStyle("Bold")));
    g.drawText(widget.label.empty() ? "DYNAMIC EQ 24" : widget.label,
               static_cast<int>(bounds.getX() + 10.0f), static_cast<int>(bounds.getY() + 3.0f),
               180, 17, juce::Justification::centredLeft);

    // Frequency grid
    static constexpr float kFreqTicks[] = {30.0f, 50.0f, 100.0f, 200.0f, 500.0f, 1000.0f, 2000.0f, 5000.0f, 10000.0f, 20000.0f};
    g.setFont(juce::Font(juce::FontOptions(9.0f)));
    for (float f : kFreqTicks) {
        const float x = pr.getX() + freqToNormX(f) * pr.getWidth();
        g.setColour(juce::Colour(0xffffffffu).withAlpha(f == 1000.0f ? 0.14f : 0.07f));
        g.drawVerticalLine(static_cast<int>(x), pr.getY(), pr.getBottom());
        const juce::String lbl = (f >= 1000.0f) ? (juce::String(static_cast<int>(f / 1000.0f)) + "k") : juce::String(static_cast<int>(f));
        g.setColour(juce::Colour(0xffffffffu).withAlpha(0.45f));
        g.drawText(lbl, static_cast<int>(x - 16.0f), static_cast<int>(pr.getBottom() + 2.0f), 32, 14, juce::Justification::centred);
    }

    // Gain dB grid
    static constexpr float kGainTicks[] = {-18.0f, -12.0f, -6.0f, 0.0f, 6.0f, 12.0f, 18.0f};
    for (float db : kGainTicks) {
        const float y = pr.getY() + gainDbToNormY(db) * pr.getHeight();
        g.setColour(juce::Colour(0xffffffffu).withAlpha(db == 0.0f ? 0.22f : 0.07f));
        g.drawHorizontalLine(static_cast<int>(y), pr.getX(), pr.getRight());
        g.setColour(juce::Colour(0xffffffffu).withAlpha(0.45f));
        g.drawText((db > 0 ? "+" : "") + juce::String(static_cast<int>(db)),
                   static_cast<int>(bounds.getX() + 2.0f), static_cast<int>(y - 6.0f), 28, 12,
                   juce::Justification::centredRight);
    }

    auto* eqNode = findEqNode(doc, widget.scopeNodeId);
    if (!eqNode) {
        g.setColour(juce::Colour(0xffffffffu).withAlpha(0.45f));
        g.setFont(juce::Font(juce::FontOptions(11.0f)));
        g.drawText("Link scopeNodeId to flt.dynamic_eq_24 (double-click to add bands)",
                   pr.toNearestInt(), juce::Justification::centred);
        return;
    }

    float outGainDb = 0.0f, mix = 1.0f;
    bool autoGain = false;
    eqNode->readGlobalParams(outGainDb, mix, autoGain);

    // Top-right spectrum toolbar pills
    const auto tb = topBarRects(bounds);
    const int srcMode = (state.widgetId == widget.id) ? state.spectrumSource : 0;
    const bool frozen = (state.widgetId == widget.id) && state.spectrumFreeze;
    const int tiltMode = (state.widgetId == widget.id) ? state.tiltMode : 1;
    drawPill(g, tb.srcBtn, spectrumSourceLabel(srcMode), srcMode != 0, accent);
    drawPill(g, tb.frzBtn, "FRZ", frozen, juce::Colour(0xff22d3eeu));
    drawPill(g, tb.tiltBtn, juce::String(tiltDbForMode(tiltMode), tiltMode == 2 ? 1 : 0) + "dB", tiltMode != 0, accent);
    drawPill(g, tb.autoBtn, "AUTO", autoGain, juce::Colour(0xff4ade80u));

    // Live FFT spectrum backdrop (+ frozen reference trace if enabled)
    std::array<float, 128> specDb{};
    const auto specSrc = static_cast<DynEqSpectrumSource>(std::clamp(srcMode, 0, 2));
    if (eqNode->readSpectrumDb(specSrc, specDb, tiltDbForMode(tiltMode)) > 1) {
        const auto specCol = (srcMode == 2) ? juce::Colour(0xfff59e0bu)
                           : (srcMode == 1 ? juce::Colour(0xff94a3b8u) : accent);
        paintSpectrumPath(g, pr, specDb, specCol, 0.11f);
    }
    if (frozen && state.hasFrozenSpectrum)
        paintSpectrumPath(g, pr, state.frozenSpectrum, juce::Colour(0xff22d3eeu), 0.0f);

    std::array<DynEqBandSnapshot, kDynamicEqMaxBands> snaps{};
    eqNode->readBandSnapshot(snaps);
    std::array<DynEqBandParams, kDynamicEqMaxBands> bandParams{};
    std::array<float, kDynamicEqMaxBands> dynOffsets{};
    int activeCount = 0;
    for (size_t b = 0; b < kDynamicEqMaxBands; ++b) {
        bandParams[b] = snaps[b].params;
        dynOffsets[b] = snaps[b].activeDynGainDb;
        if (snaps[b].params.enabled)
            ++activeCount;
    }

    const double sr = eqNode->currentSampleRate();
    const float zeroY = pr.getY() + gainDbToNormY(0.0f) * pr.getHeight();
    constexpr size_t kCurvePts = 140;

    juce::Path staticCurve, dynamicCurve, fillCurve;
    for (size_t i = 0; i < kCurvePts; ++i) {
        const float nx = static_cast<float>(i) / static_cast<float>(kCurvePts - 1);
        const float freq = normXToFreq(nx);
        const float x = pr.getX() + nx * pr.getWidth();
        const float dbStatic = static_cast<float>(dynEqCompositeMagnitudeDb(bandParams, freq, sr, nullptr));
        const float dbDyn = static_cast<float>(dynEqCompositeMagnitudeDb(bandParams, freq, sr, &dynOffsets));
        const float yStatic = pr.getY() + gainDbToNormY(dbStatic) * pr.getHeight();
        const float yDyn = pr.getY() + gainDbToNormY(dbDyn) * pr.getHeight();
        if (i == 0) {
            staticCurve.startNewSubPath(x, yStatic);
            dynamicCurve.startNewSubPath(x, yDyn);
            fillCurve.startNewSubPath(x, zeroY);
        } else {
            staticCurve.lineTo(x, yStatic);
            dynamicCurve.lineTo(x, yDyn);
        }
        fillCurve.lineTo(x, yDyn);
    }
    fillCurve.lineTo(pr.getRight(), zeroY);
    fillCurve.closeSubPath();

    g.setColour(accent.withAlpha(0.16f));
    g.fillPath(fillCurve);
    g.setColour(juce::Colour(0xfffbbf24u).withAlpha(0.88f));
    g.strokePath(staticCurve, juce::PathStrokeType(1.3f));
    g.setColour(accent);
    g.strokePath(dynamicCurve, juce::PathStrokeType(2.0f));

    // Active band handles & dynamic range whiskers
    g.setFont(juce::Font(juce::FontOptions(9.5f).withStyle("Bold")));
    for (size_t b = 0; b < kDynamicEqMaxBands; ++b) {
        const auto& p = snaps[b].params;
        if (!p.enabled)
            continue;
        const float hx = pr.getX() + freqToNormX(p.freqHz) * pr.getWidth();
        const float hy = pr.getY() + gainDbToNormY(p.gainDb) * pr.getHeight();
        const auto col = bandColour(b);

        if (std::abs(p.dynRangeDb) > 0.1f) {
            const float rangeY = pr.getY() + gainDbToNormY(p.gainDb + p.dynRangeDb) * pr.getHeight();
            const float liveY = pr.getY() + gainDbToNormY(p.gainDb + snaps[b].activeDynGainDb) * pr.getHeight();
            g.setColour(col.withAlpha(0.35f));
            g.drawLine(hx, hy, hx, rangeY, 2.0f);
            g.setColour(col);
            g.drawLine(hx - 4.0f, liveY, hx + 4.0f, liveY, 2.5f);
        }

        const bool isActive = (state.widgetId == widget.id)
                           && (state.selectedBand == static_cast<int>(b) || state.hoveredBand == static_cast<int>(b));
        const float r = isActive ? 9.5f : 7.5f;
        g.setColour(col.withAlpha(p.solo ? 1.0f : 0.9f));
        g.fillEllipse(hx - r, hy - r, r * 2.0f, r * 2.0f);
        g.setColour(isActive ? juce::Colours::white : juce::Colour(0xff0b1019u));
        g.drawEllipse(hx - r, hy - r, r * 2.0f, r * 2.0f, isActive ? 1.8f : 1.1f);
        g.setColour(juce::Colour(0xff0b1019u));
        g.drawText(juce::String(static_cast<int>(b + 1)),
                   static_cast<int>(hx - r), static_cast<int>(hy - r),
                   static_cast<int>(r * 2.0f), static_cast<int>(r * 2.0f),
                   juce::Justification::centred);
    }

    // Active band count label next to title
    g.setColour(juce::Colour(0xffffffffu).withAlpha(0.48f));
    g.setFont(juce::Font(juce::FontOptions(9.0f)));
    g.drawText(juce::String(activeCount) + "/24 bands",
               static_cast<int>(bounds.getX() + 130.0f), static_cast<int>(bounds.getY() + 3.0f),
               80, 17, juce::Justification::centredLeft);

    // Floating bottom band-inspector bar when a band is selected
    if (state.widgetId == widget.id && state.selectedBand >= 0
        && state.selectedBand < static_cast<int>(kDynamicEqMaxBands)
        && snaps[static_cast<size_t>(state.selectedBand)].params.enabled
        && pr.getWidth() >= 300.0f && pr.getHeight() >= 110.0f)
    {
        const size_t sb = static_cast<size_t>(state.selectedBand);
        const auto& p = snaps[sb].params;
        const auto col = bandColour(sb);
        const auto ir = inspectorRects(bounds);

        g.setColour(juce::Colour(0xee0f172au));
        g.fillRoundedRectangle(ir.bar, 8.0f);
        g.setColour(col.withAlpha(0.65f));
        g.drawRoundedRectangle(ir.bar.reduced(0.5f), 8.0f, 1.1f);

        // Band badge
        const juce::Rectangle<float> badge(ir.bar.getX() + 6.0f, ir.bar.getCentreY() - 9.0f, 18.0f, 18.0f);
        g.setColour(col);
        g.fillEllipse(badge);
        g.setColour(juce::Colour(0xff0b1019u));
        g.setFont(juce::Font(juce::FontOptions(9.5f).withStyle("Bold")));
        g.drawText(juce::String(static_cast<int>(sb + 1)), badge.toNearestInt(), juce::Justification::centred);

        drawPill(g, ir.shapeBtn, bandTypeShort(p.type), false, col);
        drawPill(g, ir.slopeBtn, slopeShort(p.slope), false, col);
        drawPill(g, ir.modeBtn,  stereoModeShort(p.stereoMode), p.stereoMode != DynEqStereoMode::Stereo, col);

        const std::array<const char*, 5> labels = {"FREQ", "GAIN", "Q", "DYN", "THR"};
        const std::array<juce::String, 5> vals = {
            formatFreq(p.freqHz),
            (p.gainDb > 0 ? "+" : "") + juce::String(p.gainDb, 1),
            juce::String(p.q, 2),
            (p.dynRangeDb > 0 ? "+" : "") + juce::String(p.dynRangeDb, 1),
            juce::String(p.dynThreshDb, 0) + "dB"
        };
        for (int i = 0; i < 5; ++i) {
            const auto dr = ir.dials[static_cast<size_t>(i)];
            const bool isDrag = (state.activeBarControl == i);
            g.setColour(isDrag ? col.withAlpha(0.24f) : juce::Colour(0x661e293bu));
            g.fillRoundedRectangle(dr, 4.0f);
            g.setColour(isDrag ? col : juce::Colour(0x33ffffffu));
            g.drawRoundedRectangle(dr.reduced(0.5f), 4.0f, 0.8f);
            g.setColour(juce::Colour(0xff94a3b8u));
            g.setFont(juce::Font(juce::FontOptions(7.5f).withStyle("Bold")));
            g.drawText(labels[static_cast<size_t>(i)], dr.withHeight(11.0f).toNearestInt(), juce::Justification::centred);
            g.setColour(juce::Colours::white);
            g.setFont(juce::Font(juce::FontOptions(9.0f).withStyle("Bold")));
            g.drawText(vals[static_cast<size_t>(i)], dr.withTrimmedTop(10.0f).toNearestInt(), juce::Justification::centred);
        }

        drawPill(g, ir.soloBtn, "S", p.solo, juce::Colour(0xfffbbf24u));
        drawPill(g, ir.delBtn,  "x", false, juce::Colour(0xfff87171u));
    }
}

int hitTestBand(
    const juce::Rectangle<float>& bounds,
    juce::Point<float> scenePt,
    const model::PatchDocument& doc,
    uint64_t eqNodeId)
{
    auto* eqNode = findEqNode(doc, eqNodeId);
    if (!eqNode)
        return -1;
    const auto pr = plotRect(bounds);
    std::array<DynEqBandSnapshot, kDynamicEqMaxBands> snaps{};
    eqNode->readBandSnapshot(snaps);

    int best = -1;
    float bestDist = 14.0f;
    for (size_t b = 0; b < kDynamicEqMaxBands; ++b) {
        if (!snaps[b].params.enabled)
            continue;
        const float hx = pr.getX() + freqToNormX(snaps[b].params.freqHz) * pr.getWidth();
        const float hy = pr.getY() + gainDbToNormY(snaps[b].params.gainDb) * pr.getHeight();
        const float d = std::hypot(scenePt.x - hx, scenePt.y - hy);
        if (d <= bestDist) {
            bestDist = d;
            best = static_cast<int>(b);
        }
    }
    return best;
}

bool handleDoubleClick(
    PlugitAudioProcessor& proc,
    const juce::Rectangle<float>& bounds,
    juce::Point<float> scenePt,
    const model::SceneWidgetModel& widget,
    DynamicEqInteractionState& state)
{
    const auto pr = plotRect(bounds);
    if (!pr.contains(scenePt))
        return false;

    int existing = -1;
    int freeBand = -1;
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        existing = hitTestBand(bounds, scenePt, proc.patchDocument(), widget.scopeNodeId);
        if (auto* eqNode = findEqNode(proc.patchDocument(), widget.scopeNodeId))
            freeBand = eqNode->findNextFreeBand();
    }

    if (existing >= 0) {
        writeBandParam(proc, widget.scopeNodeId, static_cast<size_t>(existing), 0, 0.0f, true);
        if (state.selectedBand == existing)
            state.selectedBand = -1;
        state.draggingBand = -1;
        return true;
    }

    if (freeBand < 0)
        return false;

    const float nx = (scenePt.x - pr.getX()) / pr.getWidth();
    const float ny = (scenePt.y - pr.getY()) / pr.getHeight();
    const float freq = normXToFreq(nx);
    const float gain = normYToGainDb(ny);
    const int initType = static_cast<int>(inferInitialType(freq));
    const size_t b = static_cast<size_t>(freeBand);

    writeBandParam(proc, widget.scopeNodeId, b, 0, 1.0f, true);
    writeBandParam(proc, widget.scopeNodeId, b, 1, static_cast<float>(initType), false);
    writeBandParam(proc, widget.scopeNodeId, b, 2, freq, false);
    writeBandParam(proc, widget.scopeNodeId, b, 3, gain, false);
    writeBandParam(proc, widget.scopeNodeId, b, 4, 1.0f, false);
    writeBandParam(proc, widget.scopeNodeId, b, 9, 1.0f, false); // 12 dB/oct default
    state.widgetId = widget.id;
    state.selectedBand = freeBand;
    state.draggingBand = -1;
    return true;
}

bool handleMouseDown(
    PlugitAudioProcessor& proc,
    juce::Component& owner,
    const juce::Rectangle<float>& bounds,
    juce::Point<float> scenePt,
    bool isRightClick,
    const model::SceneWidgetModel& widget,
    DynamicEqInteractionState& state)
{
    state.activeBarControl = -1;

    // 1. Check top-right spectrum toolbar pills
    if (!isRightClick) {
        const auto tb = topBarRects(bounds);
        if (tb.srcBtn.contains(scenePt)) {
            state.widgetId = widget.id;
            state.spectrumSource = (state.spectrumSource + 1) % 3;
            return true;
        }
        if (tb.frzBtn.contains(scenePt)) {
            state.widgetId = widget.id;
            state.spectrumFreeze = !state.spectrumFreeze;
            if (state.spectrumFreeze) {
                std::lock_guard<std::mutex> lock(proc.modelMutex());
                if (auto* eqNode = findEqNode(proc.patchDocument(), widget.scopeNodeId)) {
                    const auto src = static_cast<DynEqSpectrumSource>(std::clamp(state.spectrumSource, 0, 2));
                    state.hasFrozenSpectrum = (eqNode->readSpectrumDb(src, state.frozenSpectrum, tiltDbForMode(state.tiltMode)) > 1);
                }
            }
            return true;
        }
        if (tb.tiltBtn.contains(scenePt)) {
            state.widgetId = widget.id;
            state.tiltMode = (state.tiltMode + 1) % 3;
            return true;
        }
        if (tb.autoBtn.contains(scenePt)) {
            bool curAuto = false;
            {
                std::lock_guard<std::mutex> lock(proc.modelMutex());
                if (auto* eqNode = findEqNode(proc.patchDocument(), widget.scopeNodeId)) {
                    float og = 0.0f, mx = 1.0f;
                    eqNode->readGlobalParams(og, mx, curAuto);
                }
            }
            writeGlobalParam(proc, widget.scopeNodeId, DynamicEqNode::kAutoGainParamIdx, "autoGain", curAuto ? 0.0f : 1.0f);
            state.widgetId = widget.id;
            return true;
        }
    }

    // 2. Check floating bottom band-inspector bar
    if (!isRightClick && state.widgetId == widget.id && state.selectedBand >= 0
        && state.selectedBand < static_cast<int>(kDynamicEqMaxBands)) {
        const auto ir = inspectorRects(bounds);
        if (ir.bar.contains(scenePt)) {
            DynEqBandParams cur{};
            bool ok = false;
            {
                std::lock_guard<std::mutex> lock(proc.modelMutex());
                if (auto* eqNode = findEqNode(proc.patchDocument(), widget.scopeNodeId)) {
                    std::array<DynEqBandSnapshot, kDynamicEqMaxBands> snaps{};
                    eqNode->readBandSnapshot(snaps);
                    cur = snaps[static_cast<size_t>(state.selectedBand)].params;
                    ok = cur.enabled;
                }
            }
            if (ok) {
                const size_t sb = static_cast<size_t>(state.selectedBand);
                if (ir.shapeBtn.contains(scenePt)) {
                    writeBandParam(proc, widget.scopeNodeId, sb, 1, static_cast<float>((static_cast<int>(cur.type) + 1) % 8), true);
                    return true;
                }
                if (ir.slopeBtn.contains(scenePt)) {
                    writeBandParam(proc, widget.scopeNodeId, sb, 9, static_cast<float>((static_cast<int>(cur.slope) + 1) % 6), true);
                    return true;
                }
                if (ir.modeBtn.contains(scenePt)) {
                    writeBandParam(proc, widget.scopeNodeId, sb, 7, static_cast<float>((static_cast<int>(cur.stereoMode) + 1) % 5), true);
                    return true;
                }
                if (ir.soloBtn.contains(scenePt)) {
                    writeBandParam(proc, widget.scopeNodeId, sb, 8, cur.solo ? 0.0f : 1.0f, true);
                    return true;
                }
                if (ir.delBtn.contains(scenePt)) {
                    writeBandParam(proc, widget.scopeNodeId, sb, 0, 0.0f, true);
                    state.selectedBand = -1;
                    state.draggingBand = -1;
                    return true;
                }
                for (int i = 0; i < 5; ++i) {
                    if (ir.dials[static_cast<size_t>(i)].contains(scenePt)) {
                        state.activeBarControl = i;
                        state.barDragStartY = scenePt.y;
                        state.barDragStartVal = dialCurrentValue(cur, i);
                        state.draggingBand = -1;
                        std::lock_guard<std::mutex> lock(proc.modelMutex());
                        proc.patchDocument().commitHistoryCheckpoint("Edit Dynamic EQ Band");
                        return true;
                    }
                }
                return true;
            }
        }
    }

    // 3. Hit-test band handles on canvas
    int hit = -1;
    DynEqBandParams cur{};
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        hit = hitTestBand(bounds, scenePt, proc.patchDocument(), widget.scopeNodeId);
        if (hit >= 0) {
            if (auto* eqNode = findEqNode(proc.patchDocument(), widget.scopeNodeId)) {
                std::array<DynEqBandSnapshot, kDynamicEqMaxBands> snaps{};
                eqNode->readBandSnapshot(snaps);
                cur = snaps[static_cast<size_t>(hit)].params;
            }
        }
    }

    state.widgetId = widget.id;
    state.selectedBand = hit;

    if (hit < 0) {
        state.draggingBand = -1;
        return false;
    }

    if (!isRightClick) {
        state.draggingBand = hit;
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        proc.patchDocument().commitHistoryCheckpoint("Drag Dynamic EQ Band");
        return true;
    }

    state.draggingBand = -1;
    juce::PopupMenu menu;
    juce::PopupMenu shapeMenu;
    for (int i = 0; i < 8; ++i)
        shapeMenu.addItem(100 + i, bandTypeName(static_cast<DynEqBandType>(i)), true, static_cast<int>(cur.type) == i);
    menu.addSubMenu("Filter Shape", shapeMenu);

    juce::PopupMenu slopeMenu;
    for (int i = 0; i < 6; ++i)
        slopeMenu.addItem(150 + i, juce::String(slopeShort(static_cast<DynEqSlope>(i))) + "/oct", true, static_cast<int>(cur.slope) == i);
    menu.addSubMenu("Filter Slope", slopeMenu);

    juce::PopupMenu modeMenu;
    for (int i = 0; i < 5; ++i)
        modeMenu.addItem(200 + i, stereoModeName(static_cast<DynEqStereoMode>(i)), true, static_cast<int>(cur.stereoMode) == i);
    menu.addSubMenu("Stereo Placement", modeMenu);

    menu.addItem(301, "Solo Band", true, cur.solo);
    menu.addItem(302, "Dynamic -6 dB", true, std::abs(cur.dynRangeDb - (-6.0f)) < 0.1f);
    menu.addItem(303, "Dynamic +6 dB", true, std::abs(cur.dynRangeDb - 6.0f) < 0.1f);
    menu.addItem(304, "Reset Dynamic Range");
    menu.addSeparator();
    menu.addItem(399, "Delete Band");

    const uint64_t nodeId = widget.scopeNodeId;
    const size_t bandIdx = static_cast<size_t>(hit);
    const bool wasSolo = cur.solo;
    juce::Component::SafePointer<juce::Component> safeOwner(&owner);
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&owner),
                       [safeOwner, &proc, nodeId, bandIdx, wasSolo](int choice) {
        if (!safeOwner) return;
        if (choice >= 100 && choice < 108)
            writeBandParam(proc, nodeId, bandIdx, 1, static_cast<float>(choice - 100), true);
        else if (choice >= 150 && choice < 156)
            writeBandParam(proc, nodeId, bandIdx, 9, static_cast<float>(choice - 150), true);
        else if (choice >= 200 && choice < 205)
            writeBandParam(proc, nodeId, bandIdx, 7, static_cast<float>(choice - 200), true);
        else if (choice == 301)
            writeBandParam(proc, nodeId, bandIdx, 8, wasSolo ? 0.0f : 1.0f, true);
        else if (choice == 302)
            writeBandParam(proc, nodeId, bandIdx, 5, -6.0f, true);
        else if (choice == 303)
            writeBandParam(proc, nodeId, bandIdx, 5, 6.0f, true);
        else if (choice == 304)
            writeBandParam(proc, nodeId, bandIdx, 5, 0.0f, true);
        else if (choice == 399)
            writeBandParam(proc, nodeId, bandIdx, 0, 0.0f, true);
    });
    return true;
}

bool handleMouseDrag(
    PlugitAudioProcessor& proc,
    const juce::Rectangle<float>& bounds,
    juce::Point<float> scenePt,
    const model::SceneWidgetModel& widget,
    DynamicEqInteractionState& state)
{
    if (state.widgetId != widget.id)
        return false;

    if (state.activeBarControl >= 0 && state.selectedBand >= 0) {
        const float dy = state.barDragStartY - scenePt.y; // drag up increases value
        const size_t sb = static_cast<size_t>(state.selectedBand);
        switch (state.activeBarControl) {
        case 0: {
            const float f = std::clamp(state.barDragStartVal * std::pow(2.0f, dy / 40.0f), kMinFreq, kMaxFreq);
            writeBandParam(proc, widget.scopeNodeId, sb, 2, f, false);
            return true;
        }
        case 1:
            writeBandParam(proc, widget.scopeNodeId, sb, 3, std::clamp(state.barDragStartVal + dy * 0.25f, kMinGain, kMaxGain), false);
            return true;
        case 2:
            writeBandParam(proc, widget.scopeNodeId, sb, 4, std::clamp(state.barDragStartVal * std::pow(2.0f, dy / 50.0f), 0.1f, 18.0f), false);
            return true;
        case 3:
            writeBandParam(proc, widget.scopeNodeId, sb, 5, std::clamp(state.barDragStartVal + dy * 0.25f, -24.0f, 24.0f), false);
            return true;
        case 4:
            writeBandParam(proc, widget.scopeNodeId, sb, 6, std::clamp(state.barDragStartVal + dy * 0.35f, -60.0f, 0.0f), false);
            return true;
        default:
            break;
        }
    }

    if (state.draggingBand < 0)
        return false;
    const auto pr = plotRect(bounds);
    const float nx = (scenePt.x - pr.getX()) / pr.getWidth();
    const float ny = (scenePt.y - pr.getY()) / pr.getHeight();
    writeBandParam(proc, widget.scopeNodeId, static_cast<size_t>(state.draggingBand), 2, normXToFreq(nx), false);
    writeBandParam(proc, widget.scopeNodeId, static_cast<size_t>(state.draggingBand), 3, normYToGainDb(ny), false);
    return true;
}

bool handleMouseWheel(
    PlugitAudioProcessor& proc,
    const juce::Rectangle<float>& bounds,
    juce::Point<float> scenePt,
    float deltaY,
    bool shiftHeld,
    const model::SceneWidgetModel& widget,
    DynamicEqInteractionState& state)
{
    int target = -1;
    DynEqBandParams cur{};
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        target = hitTestBand(bounds, scenePt, proc.patchDocument(), widget.scopeNodeId);
        if (target < 0 && state.widgetId == widget.id)
            target = state.selectedBand;
        if (target >= 0 && target < static_cast<int>(kDynamicEqMaxBands)) {
            if (auto* eqNode = findEqNode(proc.patchDocument(), widget.scopeNodeId)) {
                std::array<DynEqBandSnapshot, kDynamicEqMaxBands> snaps{};
                eqNode->readBandSnapshot(snaps);
                cur = snaps[static_cast<size_t>(target)].params;
            }
        }
    }
    if (target < 0)
        return false;
    if (shiftHeld) {
        const float nextDyn = std::clamp(cur.dynRangeDb + (deltaY > 0.0f ? 1.5f : -1.5f), -24.0f, 24.0f);
        writeBandParam(proc, widget.scopeNodeId, static_cast<size_t>(target), 5, nextDyn, false);
    } else {
        const float nextQ = std::clamp(cur.q * (deltaY > 0.0f ? 1.18f : (1.0f / 1.18f)), 0.1f, 18.0f);
        writeBandParam(proc, widget.scopeNodeId, static_cast<size_t>(target), 4, nextQ, false);
    }
    return true;
}

} // namespace plugit::runtime::DynamicEqWidget
