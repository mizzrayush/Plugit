#include "plugit/runtime/MNodesWidgetPainters.h"
#include "plugit/nodes/SceneNodes.h"
#include "plugit/runtime/LiveSceneRuntime.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include "plugit/runtime/PlugitFontManager.h"
#include "plugit/runtime/SceneGpuRenderer.h"
#include "plugit/runtime/ScriptCanvasRenderer.h"
#include <algorithm>
#include <array>
#include <cmath>

namespace plugit::runtime {

namespace {
constexpr float kPi = 3.14159265358979323846f;

void drawSevenSegmentChar(
    juce::Graphics& g,
    juce::Rectangle<float> cell,
    char ch,
    juce::Colour litCol,
    juce::Colour dimCol)
{
    // Bitmask: A(0) top, B(1) top-right, C(2) bot-right, D(3) bot, E(4) bot-left, F(5) top-left, G(6) mid
    uint8_t mask = 0;
    switch (ch) {
    case '0': mask = 0x3Fu; break;
    case '1': mask = 0x06u; break;
    case '2': mask = 0x5Bu; break;
    case '3': mask = 0x4Fu; break;
    case '4': mask = 0x66u; break;
    case '5': mask = 0x6Du; break;
    case '6': mask = 0x7Du; break;
    case '7': mask = 0x07u; break;
    case '8': mask = 0x7Fu; break;
    case '9': mask = 0x6Fu; break;
    case '-': mask = 0x40u; break;
    case '_': mask = 0x08u; break;
    case '.': {
        g.setColour(litCol);
        const float r = std::max(1.5f, cell.getWidth() * 0.14f);
        g.fillEllipse(cell.getCentreX() - r, cell.getBottom() - r * 2.0f, r * 2.0f, r * 2.0f);
        return;
    }
    case ':': {
        g.setColour(litCol);
        const float r = std::max(1.4f, cell.getWidth() * 0.13f);
        g.fillEllipse(cell.getCentreX() - r, cell.getY() + cell.getHeight() * 0.30f - r, r * 2.0f, r * 2.0f);
        g.fillEllipse(cell.getCentreX() - r, cell.getY() + cell.getHeight() * 0.70f - r, r * 2.0f, r * 2.0f);
        return;
    }
    default: return;
    }

    const float x0 = cell.getX() + 1.5f;
    const float x1 = cell.getRight() - 1.5f;
    const float y0 = cell.getY() + 1.5f;
    const float ym = cell.getCentreY();
    const float y1 = cell.getBottom() - 1.5f;
    const float t = std::clamp(cell.getWidth() * 0.17f, 1.4f, 3.4f);

    const std::array<std::array<float, 4>, 7> segs{{
        {x0 + 1.2f, y0, x1 - 1.2f, y0},
        {x1, y0 + 1.2f, x1, ym - 1.2f},
        {x1, ym + 1.2f, x1, y1 - 1.2f},
        {x0 + 1.2f, y1, x1 - 1.2f, y1},
        {x0, ym + 1.2f, x0, y1 - 1.2f},
        {x0, y0 + 1.2f, x0, ym - 1.2f},
        {x0 + 1.4f, ym, x1 - 1.4f, ym},
    }};

    for (size_t i = 0; i < 7; ++i) {
        const bool on = ((mask >> i) & 1u) != 0;
        const auto& s = segs[i];
        if (on) {
            g.setColour(litCol.withAlpha(0.28f));
            g.drawLine(s[0], s[1], s[2], s[3], t + 2.4f);
            g.setColour(litCol);
            g.drawLine(s[0], s[1], s[2], s[3], t);
        } else {
            g.setColour(dimCol);
            g.drawLine(s[0], s[1], s[2], s[3], t * 0.8f);
        }
    }
}

void drawSingleVintageVuMeter(
    juce::Graphics& g,
    juce::Rectangle<float> meter,
    float rms,
    const juce::String& chanLabel,
    juce::Colour accent,
    const model::SceneModel& scene)
{
    g.setColour(juce::Colour(0xff0b0e13));
    g.fillRoundedRectangle(meter, 5.0f);
    const auto dial = meter.reduced(3.5f);

    // Warm cream backlit vintage face
    juce::ColourGradient face(juce::Colour(0xfffff8e6), dial.getCentreX(), dial.getY(),
                              juce::Colour(0xffe9d8b4), dial.getCentreX(), dial.getBottom(), false);
    g.setGradientFill(face);
    g.fillRoundedRectangle(dial, 3.5f);
    g.setColour(juce::Colour(0x45000000));
    g.drawRoundedRectangle(dial, 3.5f, 1.1f);

    const float px = dial.getCentreX();
    const float py = dial.getBottom() + dial.getHeight() * 0.16f;
    const float arcR = dial.getHeight() * 0.86f;
    constexpr float aMin = -0.68f;
    constexpr float aZero = 0.24f;
    constexpr float aMax = 0.68f;

    juce::Path blackArc;
    blackArc.addCentredArc(px, py, arcR, arcR, 0.0f, aMin, aZero, true);
    g.setColour(juce::Colour(0xff1e293b));
    g.strokePath(blackArc, juce::PathStrokeType(1.4f));

    juce::Path redArc;
    redArc.addCentredArc(px, py, arcR, arcR, 0.0f, aZero, aMax, true);
    g.setColour(juce::Colour(0xffdc2626));
    g.strokePath(redArc, juce::PathStrokeType(2.8f));

    for (int t = 0; t <= 8; ++t) {
        const float f = static_cast<float>(t) / 8.0f;
        const float ang = aMin + f * (aMax - aMin) - kPi * 0.5f;
        g.setColour((aMin + f * (aMax - aMin) >= aZero) ? juce::Colour(0xffdc2626) : juce::Colour(0xff334155));
        g.drawLine(px + std::cos(ang) * (arcR - 4.0f), py + std::sin(ang) * (arcR - 4.0f),
                   px + std::cos(ang) * (arcR + 3.0f), py + std::sin(ang) * (arcR + 3.0f), 1.1f);
    }

    const float db = 20.0f * std::log10(std::max(1.0e-5f, rms));
    const float norm = std::clamp((db + 28.0f) / 31.0f, 0.0f, 1.0f);
    const float nAng = aMin + norm * (aMax - aMin) - kPi * 0.5f;

    g.setColour(juce::Colour(0x38000000));
    g.drawLine(px + 1.5f, py, px + 1.5f + std::cos(nAng) * (arcR + 1.0f), py + std::sin(nAng) * (arcR + 1.0f), 2.0f);
    g.setColour(juce::Colour(0xff111827));
    g.drawLine(px, py, px + std::cos(nAng) * (arcR + 1.0f), py + std::sin(nAng) * (arcR + 1.0f), 1.6f);

    // Brass pivot cap
    g.setColour(juce::Colour(0xffd97706).interpolatedWith(accent, 0.25f));
    g.fillEllipse(px - 5.5f, dial.getBottom() - 6.0f, 11.0f, 11.0f);

    const auto lf = PlugitFontManager::instance().makeFont(&scene, 9.5f, true);
    g.setColour(juce::Colour(0xff1e293b));
    g.setFont(lf);
    g.drawText(chanLabel, dial.withHeight(14.0f).reduced(5.0f, 1.0f), juce::Justification::topLeft);
}

[[nodiscard]] const model::NodeModel* findFirstScriptNode(const model::PatchDocument& doc)
{
    for (const auto& n : doc.nodes()) {
        if (n.typeId == "scene.script" && !n.bypassed)
            return &n;
        if (n.subgraph) {
            if (const auto* sub = findFirstScriptNode(*n.subgraph))
                return sub;
        }
    }
    return nullptr;
}
} // namespace

void MNodesWidgetPainters::paintLedReadout(
    juce::Graphics& g,
    juce::Rectangle<float> bounds,
    const model::SceneWidgetModel& w,
    const model::SceneModel& scene,
    const juce::String& label,
    const juce::String& formattedVal,
    juce::Colour accent,
    juce::Colour /*bg*/,
    juce::Colour textCol)
{
    const float labH = label.isNotEmpty() ? 14.0f : 0.0f;
    if (label.isNotEmpty()) {
        const auto lf = PlugitFontManager::instance().makeFont(&scene, 10.0f, false);
        g.setColour(textCol.withAlpha(0.82f));
        PlugitFontManager::drawTrackedText(g, scene.uppercaseLabels ? label.toUpperCase() : label,
                                           bounds.withHeight(13.0f), lf, juce::Justification::centredLeft, 0.05f);
    }
    const auto win = bounds.withTrimmedTop(labH).reduced(1.0f);
    g.setColour((w.bgColor != 0xff1c222eu) ? juce::Colour(w.bgColor) : juce::Colour(0xff05080d));
    g.fillRoundedRectangle(win, 5.0f);
    g.setColour(accent.withAlpha(0.35f));
    g.drawRoundedRectangle(win, 5.0f, 1.0f);

    const juce::String raw = formattedVal.trim();
    juce::String numPart, unitPart;
    for (int i = 0; i < raw.length(); ++i) {
        const auto ch = raw[i];
        if ((ch >= '0' && ch <= '9') || ch == '.' || ch == '-' || ch == ':' || ch == '+')
            numPart += juce::String::charToString(ch);
        else {
            unitPart = raw.substring(i).trim();
            break;
        }
    }
    if (numPart.isEmpty())
        numPart = "0.00";

    const auto inner = win.reduced(7.0f, 4.0f);
    const float unitW = unitPart.isNotEmpty() ? std::min(34.0f, inner.getWidth() * 0.28f) : 0.0f;
    const auto digitsRect = inner.withTrimmedRight(unitW);
    const int nChars = std::clamp(numPart.length(), 1, 8);
    const float cellW = std::min(digitsRect.getWidth() / static_cast<float>(nChars), digitsRect.getHeight() * 0.62f);
    const float startX = digitsRect.getRight() - cellW * static_cast<float>(nChars);
    const juce::Colour dimSeg = accent.withAlpha(0.11f);
    for (int i = 0; i < nChars; ++i) {
        const char ch = static_cast<char>(numPart[i]);
        drawSevenSegmentChar(
            g,
            juce::Rectangle<float>(startX + static_cast<float>(i) * cellW, digitsRect.getY(), cellW - 2.0f, digitsRect.getHeight()),
            ch, accent, dimSeg);
    }
    if (unitPart.isNotEmpty()) {
        const auto uf = PlugitFontManager::instance().makeFont(&scene, 10.5f, true);
        g.setColour(accent.withAlpha(0.85f));
        g.setFont(uf);
        g.drawText(unitPart, inner.withLeft(inner.getRight() - unitW + 2.0f), juce::Justification::centredRight);
    }
}

void MNodesWidgetPainters::paintAnalogVuDual(
    juce::Graphics& g,
    juce::Rectangle<float> bounds,
    const model::SceneWidgetModel& w,
    const model::SceneModel& scene,
    const juce::String& label,
    float rmsL,
    float rmsR,
    juce::Colour accent,
    juce::Colour bg,
    juce::Colour textCol)
{
    g.setColour((w.bgColor != 0xff1c222eu) ? juce::Colour(w.bgColor) : bg.darker(0.35f));
    g.fillRoundedRectangle(bounds, w.cornerRadius);
    g.setColour(accent.withAlpha(0.26f));
    g.drawRoundedRectangle(bounds, w.cornerRadius, 1.0f);

    const float hdrH = label.isNotEmpty() ? 16.0f : 4.0f;
    if (label.isNotEmpty()) {
        const auto lf = PlugitFontManager::instance().makeFont(&scene, 10.2f, true);
        g.setColour(textCol.withAlpha(0.88f));
        PlugitFontManager::drawTrackedText(g, scene.uppercaseLabels ? label.toUpperCase() : label,
                                           bounds.withHeight(15.0f).reduced(6.0f, 0.0f),
                                           lf, juce::Justification::centred, 0.06f);
    }
    const auto metersArea = bounds.withTrimmedTop(hdrH).reduced(6.0f, 5.0f);
    const float halfW = (metersArea.getWidth() - 6.0f) * 0.5f;
    drawSingleVintageVuMeter(g, metersArea.withWidth(halfW), rmsL, "VU L", accent, scene);
    drawSingleVintageVuMeter(g, metersArea.withLeft(metersArea.getX() + halfW + 6.0f), rmsR, "VU R", accent, scene);
}

void MNodesWidgetPainters::paintTapeReelMeter(
    juce::Graphics& g,
    juce::Rectangle<float> bounds,
    const model::SceneWidgetModel& w,
    const model::SceneModel& scene,
    const juce::String& label,
    float rmsL,
    float rmsR,
    float animPhaseSec,
    juce::Colour accent,
    juce::Colour /*bg*/,
    juce::Colour textCol)
{
    g.setColour((w.bgColor != 0xff1c222eu) ? juce::Colour(w.bgColor) : juce::Colour(0xff0b0e14));
    g.fillRoundedRectangle(bounds, w.cornerRadius);
    g.setColour(accent.withAlpha(0.30f));
    g.drawRoundedRectangle(bounds, w.cornerRadius, 1.0f);

    const float level = std::clamp(0.5f * (rmsL + rmsR), 0.0f, 1.2f);
    const float reelR = std::max(14.0f, std::min(bounds.getWidth() * 0.23f, (bounds.getHeight() - 24.0f) * 0.44f));
    const float cy = bounds.getCentreY() - 2.0f;
    const float lx = bounds.getX() + bounds.getWidth() * 0.27f;
    const float rx = bounds.getX() + bounds.getWidth() * 0.73f;
    const float spin = animPhaseSec * (1.8f + level * 4.5f);

    // Magnetic tape ribbon across pinch rollers
    const float rollerY = cy + reelR * 0.72f;
    g.setColour(juce::Colour(0xff78350f));
    g.drawLine(lx - reelR * 0.55f, cy + reelR * 0.4f, lx - reelR * 0.2f, rollerY, 1.8f);
    g.drawLine(lx - reelR * 0.2f, rollerY, rx + reelR * 0.2f, rollerY, 1.8f);
    g.drawLine(rx + reelR * 0.2f, rollerY, rx + reelR * 0.55f, cy + reelR * 0.4f, 1.8f);

    auto drawSpool = [&](float cx, float angle) {
        g.setColour(juce::Colour(0xff1e242d));
        g.fillEllipse(cx - reelR * 1.05f, cy - reelR * 1.05f, reelR * 2.1f, reelR * 2.1f);
        juce::ColourGradient flange(juce::Colour(0xffd4dbe4), cx - reelR, cy - reelR,
                                    juce::Colour(0xff6b7584), cx + reelR, cy + reelR, false);
        g.setGradientFill(flange);
        g.fillEllipse(cx - reelR, cy - reelR, reelR * 2.0f, reelR * 2.0f);

        // 3 spinning slotted hub windows
        for (int k = 0; k < 3; ++k) {
            const float a = angle + static_cast<float>(k) * (2.0f * kPi / 3.0f);
            juce::Path cutout;
            cutout.addPieSegment(cx - reelR * 0.80f, cy - reelR * 0.80f,
                                 reelR * 1.60f, reelR * 1.60f,
                                 a - 0.34f, a + 0.34f, 0.38f);
            g.setColour(juce::Colour(0xff0b0e14));
            g.fillPath(cutout);
        }
        g.setColour(accent.withAlpha(0.75f));
        g.fillEllipse(cx - reelR * 0.22f, cy - reelR * 0.22f, reelR * 0.44f, reelR * 0.44f);
    };
    drawSpool(lx, spin);
    drawSpool(rx, -spin * 1.04f);

    // Center glowing vacuum triode filament reacting to live audio
    const float tubeX = bounds.getCentreX();
    const float glow = 0.28f + std::clamp(level * 0.72f, 0.0f, 0.72f);
    g.setColour(juce::Colour(0xfff97316).withAlpha(glow * 0.35f));
    g.fillEllipse(tubeX - 16.0f, cy - 16.0f, 32.0f, 32.0f);
    g.setColour(juce::Colour(0xff1e293b).withAlpha(0.7f));
    g.fillRoundedRectangle(tubeX - 9.0f, cy - 14.0f, 18.0f, 26.0f, 8.0f);
    g.setColour(juce::Colour(0xfffb923c).withAlpha(glow));
    g.fillEllipse(tubeX - 4.0f, cy - 6.0f, 8.0f, 12.0f);

    if (label.isNotEmpty()) {
        const auto lf = PlugitFontManager::instance().makeFont(&scene, 10.0f, true);
        g.setColour(textCol.withAlpha(0.86f));
        PlugitFontManager::drawTrackedText(g, scene.uppercaseLabels ? label.toUpperCase() : label,
                                           bounds.withTop(bounds.getBottom() - 16.0f),
                                           lf, juce::Justification::centred, 0.05f);
    }
}

void MNodesWidgetPainters::punchRoundedRectCutout(
    juce::Image& overlayImg,
    juce::Rectangle<float> pxRect,
    float radiusPx) noexcept
{
    if (!overlayImg.isValid())
        return;
    const int iw = overlayImg.getWidth();
    const int ih = overlayImg.getHeight();
    const int x0 = std::max(0, static_cast<int>(std::floor(pxRect.getX())) - 1);
    const int y0 = std::max(0, static_cast<int>(std::floor(pxRect.getY())) - 1);
    const int x1 = std::min(iw - 1, static_cast<int>(std::ceil(pxRect.getRight())) + 1);
    const int y1 = std::min(ih - 1, static_cast<int>(std::ceil(pxRect.getBottom())) + 1);
    if (x0 > x1 || y0 > y1)
        return;

    const float halfW = std::max(1.0f, pxRect.getWidth() * 0.5f);
    const float halfH = std::max(1.0f, pxRect.getHeight() * 0.5f);
    const float r = std::clamp(radiusPx, 0.0f, std::min(halfW, halfH));
    const float cx = pxRect.getCentreX();
    const float cy = pxRect.getCentreY();
    const float bx = halfW - r;
    const float by = halfH - r;

    juce::Image::BitmapData bd(overlayImg, juce::Image::BitmapData::readWrite);
    for (int y = y0; y <= y1; ++y) {
        const float py = (static_cast<float>(y) + 0.5f) - cy;
        auto* line = bd.getLinePointer(y);
        for (int x = x0; x <= x1; ++x) {
            const float px = (static_cast<float>(x) + 0.5f) - cx;
            const float qx = std::abs(px) - bx;
            const float qy = std::abs(py) - by;
            const float outside = std::hypot(std::max(qx, 0.0f), std::max(qy, 0.0f));
            const float inside = std::min(std::max(qx, qy), 0.0f);
            const float sdf = outside + inside - r;
            const float keep = std::clamp(sdf + 0.5f, 0.0f, 1.0f);
            if (keep >= 0.999f)
                continue;
            auto* pix = reinterpret_cast<juce::PixelARGB*>(line + x * bd.pixelStride);
            if (keep <= 0.001f) {
                pix->setARGB(0, 0, 0, 0);
            } else {
                const uint8_t a = static_cast<uint8_t>(std::lround(static_cast<float>(pix->getAlpha()) * keep));
                const uint8_t rr = static_cast<uint8_t>(std::lround(static_cast<float>(pix->getRed()) * keep));
                const uint8_t gg = static_cast<uint8_t>(std::lround(static_cast<float>(pix->getGreen()) * keep));
                const uint8_t bb = static_cast<uint8_t>(std::lround(static_cast<float>(pix->getBlue()) * keep));
                pix->setARGB(a, rr, gg, bb);
            }
        }
    }
}

void MNodesWidgetPainters::paintInsetShaderViewport(
    juce::Graphics& g,
    juce::Rectangle<float> bounds,
    const model::SceneWidgetModel& w,
    const model::SceneModel& scene,
    const core::VisualTelemetryFrame* tele,
    float animPhaseSec,
    juce::Colour accent,
    juce::Colour textCol,
    bool gpuInsetActive,
    juce::Image* overlayImg,
    juce::AffineTransform sceneToPx)
{
    if (gpuInsetActive && overlayImg != nullptr && overlayImg->isValid()) {
        const float pxScale = std::max(0.5f, std::hypot(sceneToPx.mat00, sceneToPx.mat10));
        punchRoundedRectCutout(*overlayImg, bounds.transformedBy(sceneToPx), w.cornerRadius * pxScale);
    } else {
        model::SceneModel localScene = scene;
        if (!w.shaderPresetId.empty())
            localScene.shaderPresetId = w.shaderPresetId;
        if (!w.customFragmentShader.empty()) {
            localScene.shaderPresetId = "custom";
            localScene.customFragmentShader = w.customFragmentShader;
        }
        if (w.bgColor != 0xff1c222eu)
            localScene.backgroundColor = w.bgColor;
        localScene.gpuShaderEnabled = true;

        const core::VisualTelemetryFrame zeroTele{};
        const auto& useTele = (tele != nullptr) ? *tele : zeroTele;

        g.saveState();
        juce::Path clip;
        clip.addRoundedRectangle(bounds, w.cornerRadius);
        g.reduceClipRegion(clip);
        SceneGpuRenderer::paintSoftwareShaderBackdrop(g, bounds, localScene, useTele, animPhaseSec);
        g.restoreState();
    }

    g.setColour(accent.withAlpha(0.45f));
    g.drawRoundedRectangle(bounds, w.cornerRadius, 1.2f);
    if (!w.label.empty()) {
        const auto f = PlugitFontManager::instance().makeFont(&scene, 10.0f, true);
        g.setColour(textCol.withAlpha(0.82f));
        g.setFont(f);
        g.drawText(w.label, bounds.reduced(8.0f, 5.0f), juce::Justification::topLeft);
    }
}

void MNodesWidgetPainters::paintInsetViewport3D(
    juce::Graphics& g,
    juce::Rectangle<float> bounds,
    const model::SceneWidgetModel& w,
    const model::SceneModel& scene,
    const PlugitAudioProcessor& processor,
    float animPhaseSec,
    juce::Colour accent,
    juce::Colour textCol,
    bool gpuInsetActive,
    juce::Image* overlayImg,
    juce::AffineTransform sceneToPx)
{
    const auto& rt = processor.liveSceneRuntime();
    if (gpuInsetActive && rt.has3DContent() && overlayImg != nullptr && overlayImg->isValid()) {
        const float pxScale = std::max(0.5f, std::hypot(sceneToPx.mat00, sceneToPx.mat10));
        punchRoundedRectCutout(*overlayImg, bounds.transformedBy(sceneToPx), w.cornerRadius * pxScale);
    } else {
        g.saveState();
        juce::Path clip;
        clip.addRoundedRectangle(bounds, w.cornerRadius);
        g.reduceClipRegion(clip);

        g.setColour((w.bgColor != 0xff1c222eu) ? juce::Colour(w.bgColor) : juce::Colour(0xff090d14));
        g.fillRect(bounds);

        const juce::Image& img = (w.scopeNodeId != 0) ? rt.getSceneImage(w.scopeNodeId) : rt.getPrimarySceneImage();
        if (rt.has3DContent() && img.isValid()) {
            g.drawImage(img, bounds, juce::RectanglePlacement::stretchToFit, false);
        } else {
            // Crisp 3D perspective wireframe preview when no live 3D graph is running yet
            const float cx = bounds.getCentreX();
            const float cy = bounds.getCentreY();
            const float r = std::min(bounds.getWidth(), bounds.getHeight()) * 0.28f;
            const float yaw = animPhaseSec * 0.65f;
            std::array<juce::Point<float>, 8> pts{};
            for (int i = 0; i < 8; ++i) {
                const float x = (i & 1) ? 1.0f : -1.0f;
                const float y = (i & 2) ? 1.0f : -1.0f;
                const float z = (i & 4) ? 1.0f : -1.0f;
                const float rx = x * std::cos(yaw) - z * std::sin(yaw);
                const float rz = x * std::sin(yaw) + z * std::cos(yaw);
                const float persp = 2.6f / (3.4f + rz);
                pts[static_cast<size_t>(i)] = {cx + rx * r * persp, cy + (y * 0.85f - rz * 0.25f) * r * persp};
            }
            static constexpr int kEdges[12][2] = {
                {0,1},{2,3},{4,5},{6,7},{0,2},{1,3},{4,6},{5,7},{0,4},{1,5},{2,6},{3,7}};
            g.setColour(accent.withAlpha(0.75f));
            for (const auto& e : kEdges)
                g.drawLine(pts[static_cast<size_t>(e[0])].x, pts[static_cast<size_t>(e[0])].y,
                           pts[static_cast<size_t>(e[1])].x, pts[static_cast<size_t>(e[1])].y, 1.4f);
        }
        g.restoreState();
    }

    g.setColour(accent.withAlpha(0.45f));
    g.drawRoundedRectangle(bounds, w.cornerRadius, 1.2f);
    const auto f = PlugitFontManager::instance().makeFont(&scene, 10.0f, true);
    g.setColour(textCol.withAlpha(0.85f));
    g.setFont(f);
    const juce::String caption = !w.label.empty() ? juce::String(w.label) : "3D Viewport";
    g.drawText(caption, bounds.reduced(8.0f, 5.0f), juce::Justification::topLeft);
}

void MNodesWidgetPainters::paintInsetScriptCanvas(
    juce::Graphics& g,
    juce::Rectangle<float> bounds,
    const model::SceneWidgetModel& w,
    const model::PatchDocument& doc,
    const model::SceneModel& scene,
    const core::VisualTelemetryFrame* tele,
    juce::Colour accent,
    juce::Colour textCol,
    bool gpuView3DActive,
    juce::Image* overlayImg,
    juce::AffineTransform sceneToPx)
{
    g.saveState();
    juce::Path clip;
    clip.addRoundedRectangle(bounds, w.cornerRadius);
    g.reduceClipRegion(clip);

    g.setColour((w.bgColor != 0xff1c222eu) ? juce::Colour(w.bgColor) : juce::Colour(0xff080c12));
    g.fillRect(bounds);

    bool painted = false;
    const auto* nm = (w.scopeNodeId != 0) ? doc.findNodeRecursive(w.scopeNodeId) : findFirstScriptNode(doc);
    if (nm && nm->processor) {
        if (auto* sn = dynamic_cast<nodes::SceneGraphNodeBase*>(nm->processor.get())) {
            if (auto* sw = sn->asScriptWorker(); sw != nullptr && !sw->isBusy()) {
                const auto& eng = sw->engine();
                for (uint32_t ci = 1; ci <= 8u; ++ci) {
                    const auto& c = eng.canvas(ci);
                    if (c.elements.empty())
                        continue;
                    ScriptCanvasRenderer::paintCanvas(
                        g, bounds, c, tele, !painted, nullptr, gpuView3DActive, overlayImg, sceneToPx);
                    painted = true;
                }
            }
        }
    }
    if (!painted) {
        g.setColour(accent.withAlpha(0.14f));
        for (float gx = bounds.getX() + 18.0f; gx < bounds.getRight(); gx += 18.0f)
            g.drawVerticalLine(static_cast<int>(gx), bounds.getY(), bounds.getBottom());
        for (float gy = bounds.getY() + 18.0f; gy < bounds.getBottom(); gy += 18.0f)
            g.drawHorizontalLine(static_cast<int>(gy), bounds.getX(), bounds.getRight());
        const auto f = PlugitFontManager::instance().makeFont(&scene, 11.0f, true);
        g.setColour(textCol.withAlpha(0.75f));
        g.setFont(f);
        g.drawText(w.label.empty() ? "Script Canvas" : w.label, bounds, juce::Justification::centred);
    }
    g.restoreState();

    g.setColour(accent.withAlpha(0.45f));
    g.drawRoundedRectangle(bounds, w.cornerRadius, 1.2f);
}

} // namespace plugit::runtime
