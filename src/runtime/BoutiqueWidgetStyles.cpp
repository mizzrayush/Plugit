#include "plugit/runtime/BoutiqueWidgetStyles.h"
#include "plugit/runtime/PlugitFontManager.h"
#include <algorithm>
#include <array>
#include <cmath>

namespace plugit::runtime {

void BoutiqueWidgetStyles::paintKnob3DCeramic(
    juce::Graphics& g,
    juce::Rectangle<float> r,
    juce::Colour accent,
    juce::Colour textCol,
    const juce::String& label,
    const juce::String& valueStr,
    float norm,
    const model::SceneModel* sceneOpt)
{
    const auto dialArea = r.withTrimmedTop(4.0f).withTrimmedBottom(30.0f).reduced(8.0f);
    const float radius = std::max(10.0f, std::min(dialArea.getWidth(), dialArea.getHeight()) * 0.48f);
    const auto c = dialArea.getCentre();
    constexpr float startAng = 2.3561945f; // 135 deg
    constexpr float endAng   = 7.0685835f; // 405 deg
    const float valAng = startAng + std::clamp(norm, 0.0f, 1.0f) * (endAng - startAng);

    // Subtle track & active arc
    juce::Path trk, arc;
    trk.addCentredArc(c.x, c.y, radius, radius, 0.0f, startAng, endAng, true);
    arc.addCentredArc(c.x, c.y, radius, radius, 0.0f, startAng, valAng, true);
    g.setColour(textCol.withAlpha(0.14f));
    g.strokePath(trk, juce::PathStrokeType(1.8f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    g.setColour(accent.withAlpha(0.92f));
    g.strokePath(arc, juce::PathStrokeType(2.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    const float capR = radius * 0.80f;
    // Soft multi-pass radial ambient drop shadow (aurora look)
    for (int s = 3; s >= 1; --s) {
        const float fs = static_cast<float>(s);
        g.setColour(juce::Colour::fromFloatRGBA(0.0f, 0.0f, 0.0f, 0.06f * (4.0f - fs)));
        g.fillEllipse(c.x - capR - fs * 0.5f, c.y - capR + 2.5f + fs * 1.4f,
                      capR * 2.0f + fs, capR * 2.0f + fs);
    }

    const bool darkPanel = (sceneOpt != nullptr && juce::Colour(sceneOpt->backgroundColor).getBrightness() < 0.45f);
    const juce::Colour capHi = darkPanel ? juce::Colour(0xff3c4856) : juce::Colours::white;
    const juce::Colour capLo = darkPanel ? juce::Colour(0xff182028) : juce::Colour(0xffd7d1de);
    juce::ColourGradient capGrad(
        capHi, c.x - capR * 0.38f, c.y - capR * 0.55f,
        capLo, c.x + capR * 0.45f, c.y + capR * 0.60f, true);
    g.setGradientFill(capGrad);
    g.fillEllipse(c.x - capR, c.y - capR, capR * 2.0f, capR * 2.0f);

    g.setColour(darkPanel ? juce::Colour(0x30ffffff) : juce::Colour(0x90ffffff));
    g.drawEllipse(c.x - capR, c.y - capR, capR * 2.0f, capR * 2.0f, 0.9f);

    // Crisp recessed hairline indicator needle
    g.setColour(darkPanel ? accent : juce::Colour(0xff3c3547));
    g.drawLine(c.x + std::sin(valAng) * (capR * 0.36f), c.y - std::cos(valAng) * (capR * 0.36f),
               c.x + std::sin(valAng) * (capR * 0.82f), c.y - std::cos(valAng) * (capR * 0.82f), 2.1f);

    const bool upper = (sceneOpt == nullptr) || sceneOpt->uppercaseLabels;
    const juce::String drawLbl = upper ? label.toUpperCase() : label;
    auto& fm = PlugitFontManager::instance();
    const auto lblFont = fm.makeFont(sceneOpt, 10.5f, false);
    const auto valFont = fm.makeFont(sceneOpt, 10.0f, false);
    g.setColour(textCol.withAlpha(0.85f));
    PlugitFontManager::drawTrackedText(g, drawLbl, r.withTop(r.getBottom() - 28.0f).withHeight(14.0f),
                                       lblFont, juce::Justification::centred, sceneOpt ? std::max(0.05f, sceneOpt->letterTracking * 0.5f) : 0.06f);
    g.setColour(textCol.withAlpha(0.65f));
    g.setFont(valFont);
    g.drawText(valueStr, r.withTop(r.getBottom() - 15.0f).withHeight(13.0f), juce::Justification::centred, true);
}

void BoutiqueWidgetStyles::paintSegmentedBarSlider(
    juce::Graphics& g,
    juce::Rectangle<float> r,
    juce::Colour accent,
    juce::Colour textCol,
    const juce::String& label,
    const juce::String& valueStr,
    float norm,
    bool vertical,
    const model::SceneModel* sceneOpt)
{
    auto& fm = PlugitFontManager::instance();
    const auto lblFont = fm.makeFont(sceneOpt, 10.0f, true);
    const auto valFont = fm.makeFont(sceneOpt, 9.5f, false);
    const juce::String drawLbl = (sceneOpt && sceneOpt->uppercaseLabels) ? label.toUpperCase() : label;

    if (vertical) {
        auto topR = r.withHeight(15.0f);
        auto botR = r.withTop(r.getBottom() - 15.0f);
        auto box = r.withTrimmedTop(17.0f).withTrimmedBottom(17.0f).reduced(std::max(4.0f, r.getWidth() * 0.14f), 2.0f);
        g.setColour(accent.withAlpha(0.85f));
        g.setFont(lblFont);
        g.drawText(drawLbl, topR, juce::Justification::centred, true);

        g.setColour(juce::Colour(0xff080c1c));
        g.fillRect(box);
        g.setColour(accent.withAlpha(0.85f));
        g.drawRect(box, 1.2f);

        const auto inner = box.reduced(3.0f);
        constexpr int kBars = 12;
        const float pitch = inner.getHeight() / static_cast<float>(kBars);
        const float barH = std::max(1.5f, pitch - 1.5f);
        const int lit = static_cast<int>(std::round(std::clamp(norm, 0.0f, 1.0f) * kBars));
        for (int i = 0; i < kBars; ++i) {
            const float by = inner.getBottom() - static_cast<float>(i + 1) * pitch;
            if (i < lit) {
                g.setColour((i == lit - 1) ? juce::Colours::white : accent);
                g.fillRect(inner.getX(), by, inner.getWidth(), barH);
            } else {
                g.setColour(accent.withAlpha(0.10f));
                g.fillRect(inner.getX(), by, inner.getWidth(), barH);
            }
        }
        g.setColour(textCol.withAlpha(0.92f));
        g.setFont(valFont);
        g.drawText(valueStr.isEmpty() ? juce::String(static_cast<int>(std::round(norm * 100.0f))) + "%" : valueStr,
                   botR, juce::Justification::centred, true);
    } else {
        auto hdr = r.withHeight(15.0f);
        auto box = r.withTrimmedTop(16.0f).withTrimmedBottom(4.0f).reduced(4.0f, 1.0f);
        g.setColour(accent.withAlpha(0.9f));
        g.setFont(lblFont);
        g.drawText(drawLbl, hdr, juce::Justification::centredLeft, true);
        g.setColour(textCol);
        g.setFont(valFont);
        g.drawText(valueStr, hdr, juce::Justification::centredRight, true);

        g.setColour(juce::Colour(0xff080c1c));
        g.fillRect(box);
        g.setColour(accent.withAlpha(0.85f));
        g.drawRect(box, 1.2f);
        const auto inner = box.reduced(3.0f);
        constexpr int kCols = 16;
        const float pitch = inner.getWidth() / static_cast<float>(kCols);
        const float colW = std::max(2.0f, pitch - 1.5f);
        const int lit = static_cast<int>(std::round(std::clamp(norm, 0.0f, 1.0f) * kCols));
        for (int i = 0; i < kCols; ++i) {
            const float bx = inner.getX() + static_cast<float>(i) * pitch;
            g.setColour(i < lit ? ((i == lit - 1) ? juce::Colours::white : accent) : accent.withAlpha(0.10f));
            g.fillRect(bx, inner.getY(), colW, inner.getHeight());
        }
    }
}

void BoutiqueWidgetStyles::paintHairlineSlider(
    juce::Graphics& g,
    juce::Rectangle<float> r,
    juce::Colour accent,
    juce::Colour textCol,
    const juce::String& label,
    const juce::String& valueStr,
    float norm,
    bool vertical,
    const model::SceneModel* sceneOpt)
{
    auto& fm = PlugitFontManager::instance();
    const auto font = fm.makeFont(sceneOpt, 10.5f, false);
    const juce::String drawLbl = (sceneOpt && sceneOpt->uppercaseLabels) ? label.toUpperCase() : label;
    const float clamped = std::clamp(norm, 0.0f, 1.0f);

    if (!vertical) {
        const auto row = r.reduced(6.0f, 4.0f);
        g.setColour(textCol.withAlpha(0.68f));
        g.setFont(font);
        g.drawText(drawLbl, row.withHeight(15.0f), juce::Justification::centredLeft, true);
        if (valueStr.isNotEmpty()) {
            g.setColour(textCol.withAlpha(0.92f));
            g.drawText(valueStr, row.withHeight(15.0f), juce::Justification::centredRight, true);
        }
        const float cy = row.getY() + std::min(26.0f, row.getHeight() * 0.65f);
        const auto trk = juce::Rectangle<float>(row.getX(), cy - 1.2f, row.getWidth(), 2.4f);
        g.setColour(textCol.withAlpha(0.20f));
        g.fillRoundedRectangle(trk, 1.2f);
        g.setColour(accent);
        g.fillRoundedRectangle(trk.withWidth(trk.getWidth() * clamped), 1.2f);
        const float tx = trk.getX() + trk.getWidth() * clamped;
        g.setColour(accent.withAlpha(0.28f));
        g.fillEllipse(tx - 8.0f, cy - 8.0f, 16.0f, 16.0f);
        g.setColour(juce::Colours::white);
        g.fillEllipse(tx - 5.0f, cy - 5.0f, 10.0f, 10.0f);
    } else {
        const auto pad = r.reduced(6.0f, 4.0f);
        const float cx = pad.getCentreX();
        const float topY = pad.getY() + 6.0f;
        const float botY = pad.getBottom() - 32.0f;
        const float th = std::max(14.0f, botY - topY);
        const auto trk = juce::Rectangle<float>(cx - 1.2f, topY, 2.4f, th);
        g.setColour(textCol.withAlpha(0.20f));
        g.fillRoundedRectangle(trk, 1.2f);
        const float ty = botY - th * clamped;
        g.setColour(accent);
        g.fillRoundedRectangle(cx - 1.2f, ty, 2.4f, botY - ty, 1.2f);
        g.setColour(juce::Colours::white);
        g.fillRoundedRectangle(cx - 8.0f, ty - 2.0f, 16.0f, 4.0f, 1.5f);
        g.setColour(textCol.withAlpha(0.75f));
        g.setFont(font);
        g.drawText(drawLbl, r.withTop(r.getBottom() - 28.0f).withHeight(13.0f), juce::Justification::centred, true);
        if (valueStr.isNotEmpty()) {
            g.setColour(accent);
            g.drawText(valueStr, r.withTop(r.getBottom() - 14.0f).withHeight(13.0f), juce::Justification::centred, true);
        }
    }
}

void BoutiqueWidgetStyles::paintPillToggle(
    juce::Graphics& g,
    juce::Rectangle<float> r,
    juce::Colour accent,
    juce::Colour bg,
    juce::Colour textCol,
    const juce::String& label,
    bool isOn,
    const model::SceneModel* sceneOpt)
{
    auto& fm = PlugitFontManager::instance();
    const bool isPixel = (sceneOpt && sceneOpt->layoutStyle == "pixel_flat") || (sceneOpt && sceneOpt->toggleStyle == "pixel_btn");
    if (isPixel) {
        g.setColour(isOn ? accent : bg);
        g.fillRect(r);
        g.setColour(accent);
        g.drawRect(r, 1.4f);
        g.setColour(isOn ? juce::Colour(0xff090c18) : textCol);
        g.setFont(fm.makeFont(sceneOpt, 10.5f, true));
        g.drawText(label.toUpperCase(), r, juce::Justification::centred, true);
        return;
    }

    const float pillW = std::min(44.0f, std::max(28.0f, r.getHeight() * 1.45f));
    const float pillH = std::min(22.0f, std::max(16.0f, r.getHeight() - 8.0f));
    const auto pillR = juce::Rectangle<float>(r.getX() + 4.0f, r.getCentreY() - pillH * 0.5f, pillW, pillH);
    g.setColour(isOn ? accent.withAlpha(0.32f) : juce::Colour(0x30ffffff));
    g.fillRoundedRectangle(pillR, pillH * 0.5f);
    g.setColour(isOn ? accent : textCol.withAlpha(0.45f));
    g.drawRoundedRectangle(pillR, pillH * 0.5f, 1.2f);
    const float knobD = pillH - 6.0f;
    const float kx = isOn ? (pillR.getRight() - knobD - 3.0f) : (pillR.getX() + 3.0f);
    g.setColour(isOn ? accent.brighter(0.25f) : textCol.withAlpha(0.7f));
    g.fillEllipse(kx, pillR.getY() + 3.0f, knobD, knobD);

    g.setColour(textCol.withAlpha(0.88f));
    g.setFont(fm.makeFont(sceneOpt, 11.0f, false));
    g.drawText(label, pillR.getRight() + 8.0f, r.getY(), std::max(10.0f, r.getRight() - pillR.getRight() - 8.0f),
               r.getHeight(), juce::Justification::centredLeft, true);
}

void BoutiqueWidgetStyles::paintThemeMatchedKeyboard(
    juce::Graphics& g,
    juce::Rectangle<float> r,
    const std::string& kbStyle,
    juce::Colour accent,
    const model::SceneModel* /*sceneOpt*/,
    int activeMidiNote,
    const std::array<bool, 128>* heldNotes)
{
    static constexpr int kWhiteSemis[21] = {
        0, 2, 4, 5, 7, 9, 11, 12, 14, 16, 17, 19, 21, 23, 24, 26, 28, 29, 31, 33, 35};
    static constexpr int kBlackWhiteSlot[15] = {
        0, 1, 3, 4, 5, 7, 8, 10, 11, 12, 14, 15, 17, 18, 19};
    static constexpr int kBlackSemis[15] = {
        1, 3, 6, 8, 10, 13, 15, 18, 20, 22, 25, 27, 30, 32, 34};

    const bool isPixel = (kbStyle == "pixel_flat");
    const bool isFrosted = (kbStyle == "frosted_scale");
    const bool isMini = (kbStyle == "mini_scale");

    const float rad = isPixel ? 0.0f : (isMini ? 3.0f : 5.0f);
    if (!isFrosted) {
        g.setColour(isPixel ? juce::Colour(0xff0b0a1c) : juce::Colour(0xff0b1218));
        g.fillRoundedRectangle(r, rad);
    }

    const bool threeOct = (!isMini) && (r.getWidth() >= 560.0f);
    const int numWhite = isMini ? 7 : (threeOct ? 21 : 14);
    const int numBlack = isMini ? 5 : (threeOct ? 15 : 10);
    const auto keysArea = r.reduced(isPixel ? 2.0f : 3.0f);
    const float ww = keysArea.getWidth() / static_cast<float>(numWhite);
    auto isHeld = [&](int midiNote) noexcept {
        return (midiNote == activeMidiNote)
            || (heldNotes != nullptr && midiNote >= 0 && midiNote < 128 && (*heldNotes)[static_cast<size_t>(midiNote)]);
    };

    for (int i = 0; i < numWhite; ++i) {
        const int note = 48 + kWhiteSemis[i];
        const bool active = isHeld(note);
        const bool inPent = ((kWhiteSemis[i] % 12) == 0 || (kWhiteSemis[i] % 12) == 2
                          || (kWhiteSemis[i] % 12) == 4 || (kWhiteSemis[i] % 12) == 7 || (kWhiteSemis[i] % 12) == 9);
        const juce::Rectangle<float> wr(
            keysArea.getX() + static_cast<float>(i) * ww + 0.8f,
            keysArea.getY(), std::max(2.0f, ww - 1.6f), keysArea.getHeight());
        if (isPixel) {
            g.setColour(active ? juce::Colour(0xffff5ea8u) : juce::Colour(0xffb4a7f5u));
            g.fillRect(wr);
            g.setColour(juce::Colour(0xff231e4d));
            g.drawRect(wr, 1.0f);
        } else if (isFrosted) {
            const auto keyFill = active ? accent : juce::Colour(0xc8eef5fa);
            g.setColour(keyFill);
            g.fillRoundedRectangle(wr, 2.5f);
            g.setColour(juce::Colour(0x38ffffff));
            g.drawRoundedRectangle(wr, 2.5f, 0.8f);
            if (inPent && !active) {
                g.setColour(accent.withAlpha(0.75f));
                g.fillRoundedRectangle(wr.getX() + 4.0f, wr.getBottom() - 6.0f,
                                       std::max(3.0f, wr.getWidth() - 8.0f), 2.5f, 1.2f);
            }
        } else {
            g.setColour(active ? accent : (inPent ? accent.interpolatedWith(juce::Colours::white, 0.55f) : juce::Colour(0xff52676f)));
            g.fillRoundedRectangle(wr, 2.0f);
        }
    }

    const float bw = ww * 0.62f;
    const float bh = keysArea.getHeight() * 0.60f;
    for (int i = 0; i < numBlack; ++i) {
        const int note = 48 + kBlackSemis[i];
        const bool active = isHeld(note);
        const float bx = keysArea.getX() + (static_cast<float>(kBlackWhiteSlot[i]) + 1.0f) * ww - bw * 0.5f;
        const juce::Rectangle<float> br(bx, keysArea.getY(), bw, bh);
        if (isPixel) {
            g.setColour(active ? accent : juce::Colour(0xff0b0c18));
            g.fillRect(br);
            g.setColour(juce::Colour(0xff2e2b59));
            g.drawRect(br, 1.0f);
        } else {
            g.setColour(active ? accent.brighter(0.2f) : (isFrosted ? juce::Colour(0xff42384c) : juce::Colour(0xff0e1a20)));
            g.fillRoundedRectangle(br, isFrosted ? 2.5f : 1.8f);
        }
    }
}

void BoutiqueWidgetStyles::paintChordStripWidget(
    juce::Graphics& g,
    const model::SceneWidgetModel& w,
    float normVal,
    juce::Colour accent,
    juce::Colour bg,
    juce::Colour textCol,
    const model::SceneModel* sceneOpt)
{
    const juce::Rectangle<float> r(w.x, w.y, w.w, w.h);
    const float rad = sceneOpt ? sceneOpt->borderRadiusPx : w.cornerRadius;
    g.setColour(bg.withAlpha(0.72f));
    g.fillRoundedRectangle(r, rad);
    g.setColour(textCol.withAlpha(sceneOpt ? sceneOpt->borderOpacity : 0.16f));
    g.drawRoundedRectangle(r, rad, 1.0f);

    juce::StringArray chords;
    chords.addTokens(juce::String(w.itemsList.empty() ? "Cmaj9|Am9|Fmaj9|Dm7|G6/9|Em7|C6|Fmaj9" : w.itemsList), "|", "");
    const int n = std::max(1, chords.size());
    const int active = std::clamp(static_cast<int>(std::round(normVal * static_cast<float>(n - 1))), 0, n - 1);
    const auto inner = r.reduced(6.0f, 5.0f);
    const float cw = inner.getWidth() / static_cast<float>(n);
    auto font = PlugitFontManager::instance().makeFont(sceneOpt, 12.0f, true);

    for (int i = 0; i < n; ++i) {
        const auto cell = juce::Rectangle<float>(inner.getX() + static_cast<float>(i) * cw + 3.0f,
                                                 inner.getY(), std::max(12.0f, cw - 6.0f), inner.getHeight());
        const bool sel = (i == active);
        g.setColour(sel ? accent.withAlpha(0.24f) : juce::Colour(0x18ffffff));
        g.fillRoundedRectangle(cell, std::min(6.0f, rad));
        g.setColour(sel ? accent : textCol.withAlpha(0.18f));
        g.drawRoundedRectangle(cell, std::min(6.0f, rad), sel ? 1.4f : 1.0f);
        g.setColour(sel ? juce::Colours::white : textCol.withAlpha(0.85f));
        g.setFont(font);
        g.drawText(chords[i].trim(), cell, juce::Justification::centred, true);
    }
}

void BoutiqueWidgetStyles::paintStepLaneGridWidget(
    juce::Graphics& g,
    const model::SceneWidgetModel& w,
    juce::Colour accent,
    juce::Colour bg,
    juce::Colour textCol,
    const core::VisualTelemetryFrame* tele,
    const model::SceneModel* sceneOpt,
    int playStepOverride)
{
    const juce::Rectangle<float> r(w.x, w.y, w.w, w.h);
    const float rad = sceneOpt ? sceneOpt->borderRadiusPx : w.cornerRadius;
    g.setColour(bg.withAlpha(0.72f));
    g.fillRoundedRectangle(r, rad);
    g.setColour(textCol.withAlpha(sceneOpt ? sceneOpt->borderOpacity : 0.16f));
    g.drawRoundedRectangle(r, rad, 1.0f);

    const int steps = std::clamp(w.gridDiv * 4, 8, 16);
    const int lanes = 2;
    const auto inner = r.reduced(8.0f, 5.0f).withTrimmedTop(13.0f);
    g.setColour(textCol.withAlpha(0.75f));
    g.setFont(PlugitFontManager::instance().makeFont(sceneOpt, 9.5f, true));
    g.drawText(juce::String(w.label.empty() ? "PATTERN" : w.label).toUpperCase(),
               r.withHeight(15.0f).reduced(8.0f, 1.0f), juce::Justification::centredLeft, true);

    const float cw = inner.getWidth() / static_cast<float>(steps);
    const float lh = inner.getHeight() / static_cast<float>(lanes);
    const std::string pattern = (w.itemsList.size() >= static_cast<size_t>(steps * lanes)
                                 && w.itemsList.find('|') == std::string::npos)
        ? w.itemsList
        : std::string(static_cast<size_t>(steps * lanes), '1');
    const int playStep = (playStepOverride >= 0)
        ? (playStepOverride % steps)
        : ((tele != nullptr) ? (static_cast<int>(std::floor(tele->elapsedSeconds * 4.0)) % steps) : -1);

    for (int lane = 0; lane < lanes; ++lane) {
        for (int st = 0; st < steps; ++st) {
            const size_t idx = static_cast<size_t>(lane * steps + st);
            const bool active = (idx < pattern.size()) && (pattern[idx] == '1' || pattern[idx] == 'x' || pattern[idx] == 'X');
            const bool head = (st == playStep);
            const auto cell = juce::Rectangle<float>(inner.getX() + static_cast<float>(st) * cw + 2.0f,
                                                     inner.getY() + static_cast<float>(lane) * lh + 2.0f,
                                                     std::max(6.0f, cw - 4.0f), std::max(6.0f, lh - 4.0f));
            g.setColour(active ? accent.withAlpha(head ? 0.90f : 0.42f) : juce::Colour(0x18ffffff));
            g.fillRoundedRectangle(cell, std::min(4.0f, rad));
            g.setColour(head ? juce::Colours::white : (active ? accent : textCol.withAlpha(0.14f)));
            g.drawRoundedRectangle(cell, std::min(4.0f, rad), head ? 1.5f : 1.0f);
        }
    }
}

} // namespace plugit::runtime
