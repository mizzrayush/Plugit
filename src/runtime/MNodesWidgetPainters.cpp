#include "plugit/runtime/MNodesWidgetPainters.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include "plugit/runtime/PlugitFontManager.h"
#include <algorithm>
#include <cmath>

namespace plugit::runtime {

namespace {
constexpr float kPi = 3.14159265358979323846f;
constexpr float kTwoPi = 2.0f * kPi;

[[nodiscard]] juce::String formatTitleText(const model::SceneModel* scene, const juce::String& s)
{
    return (scene != nullptr && scene->uppercaseLabels) ? s.toUpperCase() : s;
}
} // namespace

bool MNodesWidgetPainters::isMNodesKnobStyle(std::string_view style) noexcept
{
    return style == "led_ring_dotted"
        || style == "luminous_arc"
        || style == "chrome_conical";
}

void MNodesWidgetPainters::paintMNodesKnob(
    juce::Graphics& g,
    juce::Rectangle<float> bounds,
    std::string_view style,
    float normVal,
    const juce::String& label,
    const juce::String& valueStr,
    juce::Colour accent,
    juce::Colour bg,
    juce::Colour textCol,
    const model::SceneModel* sceneOpt)
{
    const float clamped = std::clamp(normVal, 0.0f, 1.0f);
    const float w = bounds.getWidth();
    const float h = bounds.getHeight();
    const float dia = std::max(28.0f, std::min(w - 10.0f, h - 30.0f));
    const float cx = bounds.getCentreX();
    const float cy = bounds.getY() + dia * 0.5f + 4.0f;
    const float rad = dia * 0.5f;

    constexpr float startAng = kPi * 1.25f;
    constexpr float endAng = kPi * 2.75f;
    const float curAng = startAng + clamped * (endAng - startAng);

    if (style == "led_ring_dotted") {
        // Dark matte recessed body + 28 glowing radial LEDs (SHOAL / ESTELS aesthetic)
        const int ledCount = 28;
        const float ledRingR = rad * 0.94f;
        const int litIdx = static_cast<int>(std::floor(clamped * static_cast<float>(ledCount - 1) + 0.001f));
        for (int i = 0; i < ledCount; ++i) {
            const float frac = static_cast<float>(i) / static_cast<float>(ledCount - 1);
            const float a = startAng + frac * (endAng - startAng) - kPi * 0.5f;
            const float lx = cx + std::cos(a) * ledRingR;
            const float ly = cy + std::sin(a) * ledRingR;
            const bool lit = (clamped > 0.001f && i <= litIdx);
            if (lit) {
                g.setColour(accent.withAlpha(0.32f));
                g.fillEllipse(lx - 3.6f, ly - 3.6f, 7.2f, 7.2f);
                g.setColour((i == litIdx) ? accent.brighter(0.5f) : accent);
                g.fillEllipse(lx - 1.85f, ly - 1.85f, 3.7f, 3.7f);
            } else {
                g.setColour(juce::Colour(0xff232d3b));
                g.fillEllipse(lx - 1.45f, ly - 1.45f, 2.9f, 2.9f);
            }
        }
        const float bodyR = rad * 0.72f;
        g.setColour(juce::Colour(0x88000000));
        g.fillEllipse(cx - bodyR, cy - bodyR + 2.5f, bodyR * 2.0f, bodyR * 2.0f);
        juce::ColourGradient capGrad(juce::Colour(0xff202834), cx, cy - bodyR,
                                     juce::Colour(0xff0b1017), cx, cy + bodyR, false);
        g.setGradientFill(capGrad);
        g.fillEllipse(cx - bodyR, cy - bodyR, bodyR * 2.0f, bodyR * 2.0f);
        g.setColour(juce::Colour(0x28ffffff));
        g.drawEllipse(cx - bodyR + 0.6f, cy - bodyR + 0.6f, bodyR * 2.0f - 1.2f, bodyR * 2.0f - 1.2f, 1.0f);

        const float pa = curAng - kPi * 0.5f;
        g.setColour(juce::Colours::white.withAlpha(0.95f));
        g.drawLine(cx + std::cos(pa) * (bodyR * 0.25f), cy + std::sin(pa) * (bodyR * 0.25f),
                   cx + std::cos(pa) * (bodyR * 0.86f), cy + std::sin(pa) * (bodyR * 0.86f), 2.1f);
    } else if (style == "luminous_arc") {
        // Multi-pass luminous halo arc + obsidian core + bright tip dot (SHATTER / ESTELS)
        const float arcR = rad * 0.88f;
        juce::Path bgArc;
        bgArc.addCentredArc(cx, cy, arcR, arcR, 0.0f, startAng, endAng, true);
        g.setColour(juce::Colour(0xff1e293b).withAlpha(0.75f));
        g.strokePath(bgArc, juce::PathStrokeType(3.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

        if (clamped > 0.005f) {
            juce::Path valArc;
            valArc.addCentredArc(cx, cy, arcR, arcR, 0.0f, startAng, curAng, true);
            g.setColour(accent.withAlpha(0.24f));
            g.strokePath(valArc, juce::PathStrokeType(7.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            g.setColour(accent);
            g.strokePath(valArc, juce::PathStrokeType(3.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

            const float tipA = curAng - kPi * 0.5f;
            const float tx = cx + std::cos(tipA) * arcR;
            const float ty = cy + std::sin(tipA) * arcR;
            g.setColour(accent.withAlpha(0.45f));
            g.fillEllipse(tx - 4.5f, ty - 4.5f, 9.0f, 9.0f);
            g.setColour(juce::Colours::white);
            g.fillEllipse(tx - 2.2f, ty - 2.2f, 4.4f, 4.4f);
        }
        const float coreR = rad * 0.66f;
        juce::ColourGradient coreGrad(bg.brighter(0.14f), cx, cy - coreR,
                                      juce::Colour(0xff080c12), cx, cy + coreR, false);
        g.setGradientFill(coreGrad);
        g.fillEllipse(cx - coreR, cy - coreR, coreR * 2.0f, coreR * 2.0f);
        g.setColour(accent.withAlpha(0.22f));
        g.drawEllipse(cx - coreR, cy - coreR, coreR * 2.0f, coreR * 2.0f, 1.0f);

        const float pa = curAng - kPi * 0.5f;
        g.setColour(accent.brighter(0.35f));
        g.drawLine(cx + std::cos(pa) * (coreR * 0.3f), cy + std::sin(pa) * (coreR * 0.3f),
                   cx + std::cos(pa) * (coreR * 0.85f), cy + std::sin(pa) * (coreR * 0.85f), 2.0f);
    } else {
        // chrome_conical: brushed machined silver aluminum dial + knurl shadow + perimeter scale
        const float outerR = rad * 0.94f;
        for (int t = 0; t <= 10; ++t) {
            const float tf = static_cast<float>(t) / 10.0f;
            const float ta = startAng + tf * (endAng - startAng) - kPi * 0.5f;
            const float r0 = outerR * 0.88f;
            const float r1 = outerR * 1.02f;
            g.setColour((t % 5 == 0) ? textCol.withAlpha(0.7f) : textCol.withAlpha(0.30f));
            g.drawLine(cx + std::cos(ta) * r0, cy + std::sin(ta) * r0,
                       cx + std::cos(ta) * r1, cy + std::sin(ta) * r1, (t % 5 == 0) ? 1.5f : 1.0f);
        }
        const float metalR = rad * 0.78f;
        g.setColour(juce::Colour(0x88000000));
        g.fillEllipse(cx - metalR - 1.0f, cy - metalR + 3.0f, metalR * 2.0f + 2.0f, metalR * 2.0f + 2.0f);

        juce::ColourGradient outerBevel(juce::Colour(0xffdde3ea), cx - metalR * 0.6f, cy - metalR * 0.7f,
                                        juce::Colour(0xff525b66), cx + metalR * 0.6f, cy + metalR * 0.7f, false);
        g.setGradientFill(outerBevel);
        g.fillEllipse(cx - metalR, cy - metalR, metalR * 2.0f, metalR * 2.0f);

        const float innerR = metalR * 0.80f;
        juce::ColourGradient conicalShade(juce::Colour(0xffadb6c2), cx - innerR * 0.5f, cy - innerR * 0.5f,
                                          juce::Colour(0xff7d8794), cx + innerR * 0.5f, cy + innerR * 0.5f, false);
        conicalShade.addColour(0.45, juce::Colour(0xffeff3f8));
        conicalShade.addColour(0.75, juce::Colour(0xff6b7480));
        g.setGradientFill(conicalShade);
        g.fillEllipse(cx - innerR, cy - innerR, innerR * 2.0f, innerR * 2.0f);
        g.setColour(juce::Colour(0x66ffffff));
        g.drawEllipse(cx - innerR, cy - innerR, innerR * 2.0f, innerR * 2.0f, 1.0f);

        const float pa = curAng - kPi * 0.5f;
        g.setColour(juce::Colour(0xff0f172a));
        g.drawLine(cx + std::cos(pa) * (innerR * 0.18f), cy + std::sin(pa) * (innerR * 0.18f),
                   cx + std::cos(pa) * (innerR * 0.90f), cy + std::sin(pa) * (innerR * 0.90f), 2.4f);
        g.setColour(accent);
        g.fillEllipse(cx + std::cos(pa) * (innerR * 0.78f) - 1.8f,
                      cy + std::sin(pa) * (innerR * 0.78f) - 1.8f, 3.6f, 3.6f);
    }

    const float labelY = cy + rad + 2.0f;
    const auto lf = PlugitFontManager::instance().makeFont(sceneOpt, 10.5f, false);
    const auto vf = PlugitFontManager::instance().makeFont(sceneOpt, 9.8f, true);
    g.setColour(textCol.withAlpha(0.92f));
    PlugitFontManager::drawTrackedText(g, formatTitleText(sceneOpt, label),
                                       juce::Rectangle<float>(bounds.getX(), labelY, w, 13.0f),
                                       lf, juce::Justification::centred, 0.04f);
    if (valueStr.isNotEmpty() && labelY + 13.0f <= bounds.getBottom() + 2.0f) {
        g.setColour(accent.withAlpha(0.92f));
        PlugitFontManager::drawTrackedText(g, valueStr,
                                           juce::Rectangle<float>(bounds.getX(), labelY + 12.0f, w, 12.0f),
                                           vf, juce::Justification::centred, 0.02f);
    }
}

void MNodesWidgetPainters::paintMetalToggle(
    juce::Graphics& g,
    juce::Rectangle<float> bounds,
    bool isOn,
    const juce::String& label,
    juce::Colour accent,
    juce::Colour /*bg*/,
    juce::Colour textCol,
    const model::SceneModel* sceneOpt)
{
    const float cx = bounds.getCentreX();
    const float cy = bounds.getY() + std::min(bounds.getHeight() * 0.50f, bounds.getHeight() - 16.0f);
    const float baseR = std::clamp(std::min(bounds.getWidth(), bounds.getHeight()) * 0.24f, 8.0f, 15.0f);

    // Status LED above switch
    const float ledY = std::max(bounds.getY() + 4.0f, cy - baseR - 9.0f);
    if (isOn) {
        g.setColour(accent.withAlpha(0.38f));
        g.fillEllipse(cx - 5.5f, ledY - 5.5f, 11.0f, 11.0f);
        g.setColour(accent.brighter(0.35f));
    } else {
        g.setColour(juce::Colour(0xff2b3441));
    }
    g.fillEllipse(cx - 3.0f, ledY - 3.0f, 6.0f, 6.0f);

    // Threaded hex mounting nut + bezel collar
    juce::Path hex;
    for (int i = 0; i < 6; ++i) {
        const float a = static_cast<float>(i) * kPi / 3.0f + kPi / 6.0f;
        const float hx = cx + std::cos(a) * baseR;
        const float hy = cy + std::sin(a) * baseR;
        if (i == 0) hex.startNewSubPath(hx, hy);
        else hex.lineTo(hx, hy);
    }
    hex.closeSubPath();
    g.setColour(juce::Colour(0x88000000));
    g.fillEllipse(cx - baseR * 0.9f, cy - baseR * 0.7f, baseR * 1.8f, baseR * 1.8f);
    juce::ColourGradient nutGrad(juce::Colour(0xffd6dde6), cx - baseR, cy - baseR,
                                 juce::Colour(0xff5a6573), cx + baseR, cy + baseR, false);
    g.setGradientFill(nutGrad);
    g.fillPath(hex);
    g.setColour(juce::Colour(0xff1e293b));
    g.strokePath(hex, juce::PathStrokeType(1.0f));

    g.setColour(juce::Colour(0xff0b0f16));
    g.fillEllipse(cx - baseR * 0.45f, cy - baseR * 0.45f, baseR * 0.90f, baseR * 0.90f);

    // Chrome bat lever angled up (ON) or down (OFF)
    const float tipY = isOn ? (cy - baseR * 1.25f) : (cy + baseR * 1.25f);
    const float tipR = baseR * 0.34f;
    g.setColour(juce::Colour(0x70000000));
    g.drawLine(cx + 1.5f, cy + 1.5f, cx + 1.5f, tipY + 2.0f, tipR * 1.25f);
    juce::ColourGradient batGrad(juce::Colour(0xfff8fafc), cx - tipR, cy,
                                 juce::Colour(0xff64748b), cx + tipR, tipY, false);
    g.setGradientFill(batGrad);
    g.drawLine(cx, cy, cx, tipY, tipR * 1.2f);
    g.fillEllipse(cx - tipR, tipY - tipR, tipR * 2.0f, tipR * 2.0f);
    g.setColour(juce::Colour(0x88ffffff));
    g.fillEllipse(cx - tipR * 0.45f, tipY - tipR * 0.55f, tipR * 0.7f, tipR * 0.7f);

    const auto lf = PlugitFontManager::instance().makeFont(sceneOpt, 10.2f, false);
    g.setColour(textCol.withAlpha(0.90f));
    PlugitFontManager::drawTrackedText(g, formatTitleText(sceneOpt, label),
                                       juce::Rectangle<float>(bounds.getX(), bounds.getBottom() - 15.0f, bounds.getWidth(), 14.0f),
                                       lf, juce::Justification::centred, 0.04f);
}

void MNodesWidgetPainters::paintBeveled3DKeyboard(
    juce::Graphics& g,
    juce::Rectangle<float> bounds,
    juce::Colour accent,
    const model::SceneModel* sceneOpt,
    int activeMidiNote,
    const std::array<bool, 128>* heldNotes)
{
    static constexpr int kWhiteSemis[21] = {
        0, 2, 4, 5, 7, 9, 11, 12, 14, 16, 17, 19, 21, 23, 24, 26, 28, 29, 31, 33, 35};
    static constexpr int kBlackWhiteSlot[15] = {
        0, 1, 3, 4, 5, 7, 8, 10, 11, 12, 14, 15, 17, 18, 19};
    static constexpr int kBlackSemis[15] = {
        1, 3, 6, 8, 10, 13, 15, 18, 20, 22, 25, 27, 30, 32, 34};

    auto isNoteDown = [&](int midi) {
        if (midi == activeMidiNote) return true;
        return heldNotes != nullptr && midi >= 0 && midi < 128 && (*heldNotes)[static_cast<size_t>(midi)];
    };

    const bool threeOct = bounds.getWidth() >= 560.0f;
    const int numWhite = threeOct ? 21 : 14;
    const int numBlack = threeOct ? 15 : 10;

    // Recessed mahogany / dark anodized keybed trough
    g.setColour(juce::Colour(0xff0b0e14));
    g.fillRoundedRectangle(bounds, 7.0f);
    g.setColour(juce::Colour(0x38ffffff));
    g.drawRoundedRectangle(bounds, 7.0f, 1.0f);
    const auto feltBar = bounds.reduced(3.0f).withHeight(5.0f);
    g.setColour(juce::Colour(0xff7f1d1d).withAlpha(0.75f));
    g.fillRect(feltBar);

    const auto keysArea = bounds.reduced(3.5f).withTrimmedTop(2.0f);
    const float ww = keysArea.getWidth() / static_cast<float>(numWhite);
    const float bw = ww * 0.60f;
    const float bh = keysArea.getHeight() * 0.60f;

    for (int i = 0; i < numWhite; ++i) {
        const int note = 48 + kWhiteSemis[i];
        const bool down = isNoteDown(note);
        const float depress = down ? 1.8f : 0.0f;
        const juce::Rectangle<float> kr(
            keysArea.getX() + static_cast<float>(i) * ww + 0.8f,
            keysArea.getY() + depress,
            ww - 1.6f,
            keysArea.getHeight() - 3.5f - depress);

        // Key front bevel lip
        g.setColour(down ? accent.darker(0.35f) : juce::Colour(0xffa1a8b3));
        g.fillRoundedRectangle(kr.translated(0.0f, 3.0f), 2.5f);

        juce::ColourGradient ivory(
            down ? accent.interpolatedWith(juce::Colours::white, 0.35f) : juce::Colour(0xfffbfbfc),
            kr.getX(), kr.getY(),
            down ? accent : juce::Colour(0xffe1e5ec),
            kr.getX(), kr.getBottom(), false);
        g.setGradientFill(ivory);
        g.fillRoundedRectangle(kr, 2.5f);
        g.setColour(juce::Colours::white.withAlpha(0.7f));
        g.drawHorizontalLine(static_cast<int>(kr.getY() + 1.0f), kr.getX() + 1.5f, kr.getRight() - 1.5f);
        g.setColour(juce::Colour(0x30000000));
        g.drawRoundedRectangle(kr, 2.5f, 0.7f);
    }

    for (int i = 0; i < numBlack; ++i) {
        const int note = 48 + kBlackSemis[i];
        const bool down = isNoteDown(note);
        const float bx = keysArea.getX() + (static_cast<float>(kBlackWhiteSlot[i]) + 1.0f) * ww - bw * 0.5f;
        const float depress = down ? 1.5f : 0.0f;
        const juce::Rectangle<float> br(bx, keysArea.getY() + depress, bw, bh - depress);

        g.setColour(juce::Colour(0x80000000));
        g.fillRoundedRectangle(br.translated(1.5f, 2.5f), 2.2f);

        juce::ColourGradient ebony(
            down ? accent.brighter(0.25f) : juce::Colour(0xff38404d),
            br.getCentreX(), br.getY(),
            down ? accent.darker(0.25f) : juce::Colour(0xff0b0e14),
            br.getCentreX(), br.getBottom(), false);
        g.setGradientFill(ebony);
        g.fillRoundedRectangle(br, 2.2f);
        g.setColour(down ? accent.brighter(0.5f) : juce::Colour(0x40ffffff));
        g.drawLine(br.getX() + 2.0f, br.getY() + 2.0f, br.getX() + 2.0f, br.getBottom() - 6.0f, 1.0f);
    }
    (void)sceneOpt;
}

void MNodesWidgetPainters::paintPanelChromeAccents(
    juce::Graphics& g,
    float w,
    float h,
    const model::SceneModel& scene)
{
    if (scene.bevelChrome) {
        g.setColour(juce::Colour(0x36ffffff));
        g.drawRoundedRectangle(1.0f, 1.0f, w - 2.0f, h - 2.0f, 6.0f, 1.4f);
        g.setColour(juce::Colour(0x45000000));
        g.drawRoundedRectangle(2.5f, 2.5f, w - 5.0f, h - 5.0f, 5.0f, 1.2f);
    }
    if (scene.cornerScrews && w >= 120.0f && h >= 100.0f) {
        auto drawHexScrew = [&](float sx, float sy) {
            g.setColour(juce::Colour(0x66000000));
            g.fillEllipse(sx - 5.0f, sy - 4.0f, 10.5f, 10.5f);
            juce::ColourGradient sc(juce::Colour(0xffdce3ec), sx - 4.0f, sy - 4.0f,
                                    juce::Colour(0xff4a5462), sx + 4.0f, sy + 4.0f, false);
            g.setGradientFill(sc);
            g.fillEllipse(sx - 4.6f, sy - 4.6f, 9.2f, 9.2f);
            g.setColour(juce::Colour(0xff1e293b));
            g.fillEllipse(sx - 2.1f, sy - 2.1f, 4.2f, 4.2f);
            g.setColour(juce::Colour(0x70ffffff));
            g.drawEllipse(sx - 4.4f, sy - 4.4f, 8.8f, 8.8f, 0.8f);
        };
        const float ox = scene.hasWoodCheeks ? 26.0f : 12.0f;
        drawHexScrew(ox, 12.0f);
        drawHexScrew(w - ox, 12.0f);
        drawHexScrew(ox, h - 12.0f);
        drawHexScrew(w - ox, h - 12.0f);
    }
}

void MNodesWidgetPainters::paintRadialStepSequencer(
    juce::Graphics& g,
    juce::Rectangle<float> bounds,
    const model::SceneWidgetModel& w,
    const PlugitAudioProcessor& processor,
    const model::SceneModel& scene,
    juce::Colour accent,
    juce::Colour textCol,
    float animPhaseSec)
{
    const float pad = 6.0f;
    const float dia = std::max(48.0f, std::min(bounds.getWidth(), bounds.getHeight()) - pad * 2.0f);
    const float cx = bounds.getCentreX();
    const float cy = bounds.getCentreY();
    const float outerR = dia * 0.5f;
    const float hubR = outerR * 0.24f;

    const int rings = std::clamp(w.ringCount, 1, 10);
    const int steps = std::clamp(w.stepCount, 4, 32);

    g.setColour(juce::Colour(0xff090d13));
    g.fillEllipse(cx - outerR - 2.0f, cy - outerR - 2.0f, (outerR + 2.0f) * 2.0f, (outerR + 2.0f) * 2.0f);
    g.setColour(accent.withAlpha(0.24f));
    g.drawEllipse(cx - outerR - 2.0f, cy - outerR - 2.0f, (outerR + 2.0f) * 2.0f, (outerR + 2.0f) * 2.0f, 1.1f);

    const double beat = processor.livePlaying() ? processor.liveBeat() : static_cast<double>(animPhaseSec * 0.5f);
    const int playStep = static_cast<int>(std::floor(beat * 4.0)) % steps;
    const float ringSpan = (outerR - hubR) / static_cast<float>(rings);
    const float stepAngle = kTwoPi / static_cast<float>(steps);

    for (int rIdx = 0; rIdx < rings; ++rIdx) {
        const float rIn = hubR + static_cast<float>(rIdx) * ringSpan + 1.5f;
        const float rOut = rIn + ringSpan - 2.8f;
        if (rOut <= rIn) continue;

        for (int sIdx = 0; sIdx < steps; ++sIdx) {
            const size_t bitIdx = static_cast<size_t>(rIdx * steps + sIdx);
            bool active = false;
            if (bitIdx < w.itemsList.size()) {
                const char ch = w.itemsList[bitIdx];
                active = (ch == '1' || ch == 'x' || ch == 'X' || ch == '*');
            } else {
                active = ((sIdx + rIdx * 3) % 4 == 0);
            }
            const bool isPlay = (sIdx == playStep);
            const float a0 = static_cast<float>(sIdx) * stepAngle + 0.018f;
            const float a1 = static_cast<float>(sIdx + 1) * stepAngle - 0.018f;

            juce::Path wedge;
            wedge.addPieSegment(cx - rOut, cy - rOut, rOut * 2.0f, rOut * 2.0f, a0, a1, rIn / rOut);
            if (active && isPlay)
                g.setColour(accent.brighter(0.5f));
            else if (active)
                g.setColour(accent.withAlpha(0.76f - static_cast<float>(rIdx) * 0.04f));
            else if (isPlay)
                g.setColour(accent.withAlpha(0.22f));
            else
                g.setColour(juce::Colour(0xff18212d));
            g.fillPath(wedge);

            g.setColour(juce::Colour(0x40000000));
            g.strokePath(wedge, juce::PathStrokeType(0.8f));
        }
    }

    // Playhead needle ray
    const float playMidA = (static_cast<float>(playStep) + 0.5f) * stepAngle - kPi * 0.5f;
    g.setColour(juce::Colours::white.withAlpha(0.85f));
    g.drawLine(cx + std::cos(playMidA) * hubR, cy + std::sin(playMidA) * hubR,
               cx + std::cos(playMidA) * outerR, cy + std::sin(playMidA) * outerR, 1.5f);

    // Central luminous orb hub
    juce::ColourGradient hubGrad(accent.withAlpha(0.85f), cx, cy - hubR * 0.4f,
                                 juce::Colour(0xff0b1220), cx, cy + hubR, true);
    g.setGradientFill(hubGrad);
    g.fillEllipse(cx - hubR, cy - hubR, hubR * 2.0f, hubR * 2.0f);
    g.setColour(accent.brighter(0.4f));
    g.drawEllipse(cx - hubR, cy - hubR, hubR * 2.0f, hubR * 2.0f, 1.4f);

    if (!w.label.empty()) {
        const auto f = PlugitFontManager::instance().makeFont(&scene, 10.5f, true);
        g.setColour(textCol);
        PlugitFontManager::drawTrackedText(g, formatTitleText(&scene, juce::String(w.label)),
                                           juce::Rectangle<float>(cx - hubR, cy - 8.0f, hubR * 2.0f, 16.0f),
                                           f, juce::Justification::centred, 0.04f);
    }
}

bool MNodesWidgetPainters::hitTestRadialStepSequencer(
    juce::Rectangle<float> bounds,
    juce::Point<float> pt,
    int ringCount,
    int stepCount,
    int& outRing,
    int& outStep) noexcept
{
    const float dia = std::max(48.0f, std::min(bounds.getWidth(), bounds.getHeight()) - 12.0f);
    const float cx = bounds.getCentreX();
    const float cy = bounds.getCentreY();
    const float outerR = dia * 0.5f;
    const float hubR = outerR * 0.24f;

    const float dx = pt.x - cx;
    const float dy = pt.y - cy;
    const float dist = std::hypot(dx, dy);
    if (dist < hubR || dist > outerR)
        return false;

    const int rings = std::clamp(ringCount, 1, 10);
    const int steps = std::clamp(stepCount, 4, 32);
    const float rFrac = std::clamp((dist - hubR) / std::max(1.0f, outerR - hubR), 0.0f, 0.9999f);
    outRing = std::clamp(static_cast<int>(rFrac * static_cast<float>(rings)), 0, rings - 1);

    // Angle 0 at 12 o'clock clockwise (matches juce::Path::addPieSegment)
    float ang = std::atan2(dx, -dy);
    if (ang < 0.0f)
        ang += kTwoPi;
    outStep = std::clamp(static_cast<int>((ang / kTwoPi) * static_cast<float>(steps)), 0, steps - 1);
    return true;
}

void MNodesWidgetPainters::paintStepperWidget(
    juce::Graphics& g,
    juce::Rectangle<float> bounds,
    const model::SceneWidgetModel& w,
    const model::SceneModel& scene,
    const juce::String& label,
    const juce::String& formattedVal,
    juce::Colour accent,
    juce::Colour bg,
    juce::Colour textCol)
{
    const float topLabH = label.isNotEmpty() ? 14.0f : 0.0f;
    if (label.isNotEmpty()) {
        const auto lf = PlugitFontManager::instance().makeFont(&scene, 10.0f, false);
        g.setColour(textCol.withAlpha(0.78f));
        PlugitFontManager::drawTrackedText(g, formatTitleText(&scene, label),
                                           bounds.withHeight(13.0f), lf, juce::Justification::centredLeft, 0.05f);
    }
    const auto pill = bounds.withTrimmedTop(topLabH).reduced(1.0f, 1.0f);
    g.setColour((w.bgColor != 0xff1c222eu) ? juce::Colour(w.bgColor) : bg.darker(0.32f));
    g.fillRoundedRectangle(pill, std::min(w.cornerRadius, pill.getHeight() * 0.45f));
    g.setColour(accent.withAlpha(0.45f));
    g.drawRoundedRectangle(pill, std::min(w.cornerRadius, pill.getHeight() * 0.45f), 1.0f);

    const float arrowW = std::min(26.0f, pill.getWidth() * 0.24f);
    const auto leftBtn = pill.withWidth(arrowW);
    const auto rightBtn = pill.withLeft(pill.getRight() - arrowW);

    g.setColour(accent.withAlpha(0.14f));
    g.fillRoundedRectangle(leftBtn.reduced(2.0f), 4.0f);
    g.fillRoundedRectangle(rightBtn.reduced(2.0f), 4.0f);

    g.setColour(accent);
    const float midY = pill.getCentreY();
    g.drawLine(leftBtn.getCentreX() + 3.0f, midY - 4.0f, leftBtn.getCentreX() - 2.5f, midY, 1.7f);
    g.drawLine(leftBtn.getCentreX() - 2.5f, midY, leftBtn.getCentreX() + 3.0f, midY + 4.0f, 1.7f);
    g.drawLine(rightBtn.getCentreX() - 3.0f, midY - 4.0f, rightBtn.getCentreX() + 2.5f, midY, 1.7f);
    g.drawLine(rightBtn.getCentreX() + 2.5f, midY, rightBtn.getCentreX() - 3.0f, midY + 4.0f, 1.7f);

    juce::String display = w.stepperFormat.empty() ? formattedVal : juce::String(w.stepperFormat);
    if (display.contains("{val}"))
        display = display.replace("{val}", formattedVal);
    else if (display.trim() == "<  >" || display.trim() == "< >")
        display = formattedVal;

    const auto vf = PlugitFontManager::instance().makeFont(&scene, std::clamp(pill.getHeight() * 0.48f, 11.0f, 16.0f), true);
    g.setColour(textCol);
    g.setFont(vf);
    g.drawText(display, pill.withTrimmedLeft(arrowW).withTrimmedRight(arrowW), juce::Justification::centred, true);
}

} // namespace plugit::runtime
