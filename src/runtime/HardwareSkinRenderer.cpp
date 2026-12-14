#include "plugit/runtime/HardwareSkinRenderer.h"
#include "plugit/runtime/BoutiqueWidgetStyles.h"
#include "plugit/runtime/MNodesWidgetPainters.h"
#include "plugit/runtime/PlugitFontManager.h"
#include <algorithm>
#include <array>
#include <cmath>

namespace plugit::runtime {

void HardwareSkinRenderer::paintPanelHeaderAndChrome(
    juce::Graphics& g, const model::SceneModel& scene, const juce::String& title)
{
    const float w = scene.width;
    const float h = scene.height;
    const juce::String fontChoice = scene.fontName.empty() ? "Inter" : juce::String(scene.fontName);
    const juce::String dispTitle = (scene.uppercaseLabels || scene.lookMode == "hardware" || scene.lookMode == "software")
        ? title.toUpperCase() : title;

    if (scene.lookMode == "hardware") {
        // Fine horizontal brushed-metal chassis grain
        g.setColour(juce::Colour(0x0cffffff));
        for (float y = 2.0f; y < h; y += 5.0f)
            g.drawHorizontalLine(static_cast<int>(y), 0.0f, w);
        g.setColour(juce::Colour(0x20000000));
        g.drawRect(0.0f, 0.0f, w, h, 3.0f);
    }

    if (scene.hasWoodCheeks) {
        auto paintWoodCheek = [&](float x, float cw) {
            const juce::Rectangle<float> cheek(x, 0.0f, cw, h);
            juce::ColourGradient wood(juce::Colour(0xff5a3721), x, 0.0f,
                                      juce::Colour(0xff201109), x + cw, 0.0f, false);
            g.setGradientFill(wood);
            g.fillRect(cheek);
            g.setColour(juce::Colour(0x28000000));
            for (int gx = 3; gx < static_cast<int>(cw); gx += 4)
                g.drawVerticalLine(static_cast<int>(x) + gx, 0.0f, h);
            g.setColour(juce::Colour(0xff8c6244).withAlpha(0.65f));
            g.drawRect(cheek, 1.0f);
            // Corner hex screws with specular glint
            for (float sy : {16.0f, h - 16.0f}) {
                const float sx = x + cw * 0.5f;
                g.setColour(juce::Colour(0x55000000));
                g.fillEllipse(sx - 3.5f, sy - 2.5f, 8.0f, 8.0f);
                g.setColour(juce::Colour(0xffadb5bd));
                g.fillEllipse(sx - 3.8f, sy - 3.8f, 7.6f, 7.6f);
                g.setColour(juce::Colour(0xff1f2937));
                g.drawLine(sx - 2.2f, sy - 2.2f, sx + 2.2f, sy + 2.2f, 1.1f);
            }
        };
        paintWoodCheek(0.0f, 18.0f);
        paintWoodCheek(w - 18.0f, 18.0f);
    }

    bool hasTopWidgets = false;
    for (const auto& sw : scene.widgets) {
        if (sw.y < 46.0f
            && sw.kind != model::SceneWidgetKind::Label
            && sw.kind != model::SceneWidgetKind::Shape)
        {
            hasTopWidgets = true;
            break;
        }
    }

    if (scene.dockPosition == "left" && scene.dockSizePx > 16.0f) {
        const float dw = std::min(w * 0.45f, scene.dockSizePx);
        g.setColour(juce::Colour(scene.dockColor));
        g.fillRect(0.0f, 0.0f, dw, h);
        g.setColour(juce::Colour(0x20000000));
        g.drawLine(dw, 0.0f, dw, h, 1.0f);
    } else if (scene.dockPosition == "bottom" && scene.dockSizePx > 16.0f) {
        const float dh = std::min(h * 0.45f, scene.dockSizePx);
        g.setColour(juce::Colour(scene.dockColor));
        g.fillRect(0.0f, h - dh, w, dh);
        g.setColour(juce::Colour(scene.textColor).withAlpha(0.10f));
        g.drawLine(0.0f, h - dh, w, h - dh, 1.0f);
    } else if (scene.dockPosition == "right" && scene.dockSizePx > 16.0f) {
        const float dw = std::min(w * 0.45f, scene.dockSizePx);
        g.setColour(juce::Colour(scene.dockColor));
        g.fillRect(w - dw, 0.0f, dw, h);
        g.setColour(juce::Colour(scene.textColor).withAlpha(0.12f));
        g.drawLine(w - dw, 0.0f, w - dw, h, 1.0f);
    }

    if (scene.layoutStyle == "pixel_flat") {
        g.setColour(juce::Colour(scene.accentColor).withAlpha(0.72f));
        g.drawRect(0.0f, 0.0f, w, h, 2.0f);
    }

    MNodesWidgetPainters::paintPanelChromeAccents(g, w, h, scene);

    if (scene.headerStyle == "none" || scene.headerStyle == "minimal_pill") {
        if (!hasTopWidgets && scene.headerStyle == "minimal_pill") {
            const float mx = (scene.dockPosition == "left") ? (scene.dockSizePx + 18.0f) : 22.0f;
            const auto titleFont = PlugitFontManager::instance().makeFont(&scene, 17.5f, false);
            g.setColour(juce::Colour(scene.textColor).withAlpha(0.92f));
            PlugitFontManager::drawTrackedText(g, dispTitle, juce::Rectangle<float>(mx, 10.0f, w * 0.42f, 34.0f),
                                               titleFont, juce::Justification::centredLeft, std::max(0.08f, scene.letterTracking));
        }
        return;
    }

    switch (scene.skin) {
    case model::SceneSkinPreset::Rhythm808Analog: {
        g.setColour(juce::Colour(0xff272925));
        g.fillRoundedRectangle(12.0f, 6.0f, w - 24.0f, 40.0f, 7.0f);
        g.setColour(juce::Colour(0xffc96d3bu));
        g.fillRect(18.0f, 48.0f, w - 36.0f, 1.5f);
        g.fillRect(18.0f, h - 14.0f, w - 36.0f, 1.5f);
        auto drawRivet = [&](float x, float y) {
            g.setColour(juce::Colour(0x66000000));
            g.fillEllipse(x - 4.5f, y - 3.5f, 10.0f, 10.0f);
            g.setColour(juce::Colour(0xff383a35));
            g.fillEllipse(x - 5.0f, y - 5.0f, 10.0f, 10.0f);
            g.setColour(juce::Colour(0xff6b7066));
            g.drawEllipse(x - 5.0f, y - 5.0f, 10.0f, 10.0f, 1.0f);
        };
        drawRivet(14.0f, 14.0f); drawRivet(w - 14.0f, 14.0f);
        drawRivet(14.0f, h - 14.0f); drawRivet(w - 14.0f, h - 14.0f);
        if (!hasTopWidgets) {
            g.setColour(juce::Colour(0x40ef4444));
            g.fillEllipse(24.0f, 22.0f, 14.0f, 14.0f);
            g.setColour(juce::Colour(0xffef4444));
            g.fillEllipse(27.0f, 25.0f, 8.0f, 8.0f);
            g.setColour(juce::Colour(0xffe07b42u));
            g.setFont(juce::FontOptions(fontChoice, 17.5f, juce::Font::bold));
            g.drawText(dispTitle, 44.0f, 12.0f, w * 0.45f, 36.0f, juce::Justification::centredLeft);
        }
        break;
    }
    case model::SceneSkinPreset::NacrePearl: {
        const auto hdr = juce::Rectangle<float>(12.0f, 6.0f, w - 24.0f, 40.0f);
        g.setColour(juce::Colour(0x32121b1b));
        g.fillRoundedRectangle(hdr, 10.0f);
        g.setColour(juce::Colour(0x48ffffff));
        g.drawRoundedRectangle(hdr, 10.0f, 1.0f);
        if (!hasTopWidgets) {
            g.setColour(juce::Colour(0x44121b1b));
            g.fillRoundedRectangle(24.0f, h * 0.66f, w - 48.0f, h * 0.30f, 14.0f);
            g.setColour(juce::Colour(0x55ffffff));
            g.drawRoundedRectangle(24.0f, h * 0.66f, w - 48.0f, h * 0.30f, 14.0f, 1.0f);
            g.setColour(juce::Colour(0xffeaf6f4u));
            g.setFont(juce::FontOptions(fontChoice, 16.0f, juce::Font::bold));
            g.drawText(dispTitle, 38.0f, 12.0f, w * 0.45f, 38.0f, juce::Justification::centredLeft);
        }
        break;
    }
    case model::SceneSkinPreset::GlassLight: {
        const float mx = scene.hasWoodCheeks ? 20.0f : 12.0f;
        const auto hdr = juce::Rectangle<float>(mx, 6.0f, w - mx * 2.0f, 40.0f);
        g.setColour(juce::Colour(0x180f172a));
        g.fillRoundedRectangle(hdr.translated(0.0f, 2.0f), 8.0f);
        g.setColour(juce::Colour(0xd8ffffff));
        g.fillRoundedRectangle(hdr, 8.0f);
        g.setColour(juce::Colour(0x280f172a));
        g.drawRoundedRectangle(hdr, 8.0f, 1.0f);
        if (!hasTopWidgets) {
            g.setColour(juce::Colour(scene.accentColor));
            g.fillRoundedRectangle(mx, 6.0f, 5.0f, 40.0f, 2.5f);
            g.setColour(juce::Colour(0xff0f172au));
            g.setFont(juce::FontOptions(fontChoice, 15.5f, juce::Font::bold));
            g.drawText(dispTitle, mx + 14.0f, 6.0f, w - mx * 2.0f - 28.0f, 40.0f, juce::Justification::centredLeft);
        }
        break;
    }
    case model::SceneSkinPreset::RadioDeepNavy: {
        const float mx = scene.hasWoodCheeks ? 20.0f : 12.0f;
        const auto hdr = juce::Rectangle<float>(mx, 6.0f, w - mx * 2.0f, 40.0f);
        g.setColour(juce::Colour(0xd4081320));
        g.fillRoundedRectangle(hdr, 9.0f);
        g.setColour(juce::Colour(0xff38bdf8).withAlpha(0.32f));
        g.drawRoundedRectangle(hdr, 9.0f, 1.1f);
        if (!hasTopWidgets) {
            const float dialX = mx + 230.0f;
            const float dialW = std::max(80.0f, w * 0.24f);
            if (dialX + dialW < w - 260.0f) {
                const juce::Rectangle<float> scaleR(dialX, 14.0f, dialW, 24.0f);
                g.setColour(juce::Colour(0xff040a12));
                g.fillRoundedRectangle(scaleR, 4.0f);
                g.setColour(juce::Colour(0x2838bdf8));
                g.drawRoundedRectangle(scaleR, 4.0f, 1.0f);
                for (int t = 0; t <= 16; ++t) {
                    const float tx = scaleR.getX() + 8.0f + (scaleR.getWidth() - 16.0f) * (static_cast<float>(t) / 16.0f);
                    const float th = (t % 4 == 0) ? 10.0f : 5.0f;
                    g.setColour(juce::Colour(0xff7dd3fc).withAlpha(t % 4 == 0 ? 0.65f : 0.30f));
                    g.drawLine(tx, scaleR.getBottom() - 4.0f, tx, scaleR.getBottom() - 4.0f - th, 1.0f);
                }
                const float needleX = scaleR.getX() + scaleR.getWidth() * 0.42f;
                g.setColour(juce::Colour(0xfff59e0b));
                g.fillRect(needleX - 1.0f, scaleR.getY() + 3.0f, 2.0f, scaleR.getHeight() - 6.0f);
            }
            g.setColour(juce::Colour(scene.accentColor));
            g.fillRoundedRectangle(mx, 6.0f, 5.0f, 40.0f, 2.5f);
            g.setColour(juce::Colours::white);
            g.setFont(juce::FontOptions(fontChoice, 15.5f, juce::Font::bold));
            g.drawText(dispTitle, mx + 14.0f, 6.0f, 210.0f, 40.0f, juce::Justification::centredLeft);
        }
        break;
    }
    case model::SceneSkinPreset::ObsidianCyan:
    default: {
        const float mx = scene.hasWoodCheeks ? 20.0f : 12.0f;
        const auto hdr = juce::Rectangle<float>(mx, 6.0f, w - mx * 2.0f, 40.0f);
        g.setColour(scene.lookMode == "software" ? juce::Colour(0xff0b1119) : juce::Colour(0xc80c131d));
        g.fillRoundedRectangle(hdr, 9.0f);
        g.setColour(juce::Colour(scene.accentColor).withAlpha(0.28f));
        g.drawRoundedRectangle(hdr, 9.0f, 1.0f);
        if (!hasTopWidgets) {
            g.setColour(juce::Colour(scene.accentColor).withAlpha(0.28f));
            g.fillRoundedRectangle(mx - 1.5f, 4.5f, 8.0f, 43.0f, 3.0f);
            g.setColour(juce::Colour(scene.accentColor));
            g.fillRoundedRectangle(mx, 6.0f, 5.0f, 40.0f, 2.5f);
            g.setColour(juce::Colours::white);
            g.setFont(juce::FontOptions(fontChoice, 15.5f, juce::Font::bold));
            g.drawText(dispTitle, mx + 14.0f, 6.0f, w - mx * 2.0f - 28.0f, 40.0f, juce::Justification::centredLeft);
        }
        break;
    }
    }
}

void HardwareSkinRenderer::paintSkinnedKnob(
    juce::Graphics& g,
    juce::Rectangle<float> r,
    model::SceneSkinPreset skin,
    juce::Colour accent,
    juce::Colour bg,
    juce::Colour textCol,
    const juce::String& label,
    const juce::String& valueStr,
    float norm,
    const model::SceneModel* sceneOpt,
    std::string_view styleOverride)
{
    const juce::String fontChoice = (sceneOpt && !sceneOpt->fontName.empty()) ? juce::String(sceneOpt->fontName) : "Inter";
    const juce::String styleMode = !styleOverride.empty()
        ? juce::String(std::string(styleOverride))
        : (sceneOpt ? juce::String(sceneOpt->knobStyle) : "standard");
    if (styleMode == "ceramic_3d") {
        const juce::Colour dialAccent = (sceneOpt && sceneOpt->knobsColor != 0u && !sceneOpt->singleAccentOnly)
            ? juce::Colour(sceneOpt->knobsColor) : accent;
        BoutiqueWidgetStyles::paintKnob3DCeramic(g, r, dialAccent, textCol, label, valueStr, norm, sceneOpt);
        return;
    }
    const std::string styleStr = styleMode.toStdString();
    if (MNodesWidgetPainters::isMNodesKnobStyle(styleStr)) {
        const juce::Colour dialAccent = (sceneOpt && sceneOpt->knobsColor != 0u && !sceneOpt->singleAccentOnly)
            ? juce::Colour(sceneOpt->knobsColor) : accent;
        MNodesWidgetPainters::paintMNodesKnob(g, r, styleStr, norm, label, valueStr, dialAccent, bg, textCol, sceneOpt);
        return;
    }
    const bool isHardware = (styleMode == "brushed_cap" || styleMode == "hardware_dial"
        || (sceneOpt && sceneOpt->lookMode == "hardware"));
    const bool isMinimal = (styleMode == "minimal") || (sceneOpt && sceneOpt->lookMode == "vector");
    const bool upper = sceneOpt && (sceneOpt->uppercaseLabels || sceneOpt->lookMode == "hardware");
    const juce::String drawLbl = upper ? label.toUpperCase() : label;
    const juce::Colour dialAccent = (sceneOpt && sceneOpt->knobsColor != 0u && !sceneOpt->singleAccentOnly
        && styleMode != "minimal") ? juce::Colour(sceneOpt->knobsColor) : accent;

    const auto dialArea = r.withTrimmedTop(4.0f).withTrimmedBottom(30.0f).reduced(8.0f);
    const float radius = std::max(8.0f, std::min(dialArea.getWidth(), dialArea.getHeight()) * 0.48f);
    const auto c = dialArea.getCentre();
    constexpr float startAng = 2.3561945f; // 135 deg
    constexpr float endAng   = 7.0685835f; // 405 deg
    const float valAng = startAng + std::clamp(norm, 0.0f, 1.0f) * (endAng - startAng);

    if (isHardware) {
        // Printed hardware panel radial ticks (11 scale marks) + brushed metallic cap
        for (int t = 0; t <= 10; ++t) {
            const float ft = static_cast<float>(t) / 10.0f;
            const float ta = startAng + ft * (endAng - startAng);
            const float rIn = radius + 1.5f;
            const float rOut = radius + ((t % 5 == 0) ? 6.5f : 4.2f);
            g.setColour(ft <= norm + 0.02f ? dialAccent : textCol.withAlpha(0.35f));
            g.drawLine(c.x + std::sin(ta) * rIn, c.y - std::cos(ta) * rIn,
                       c.x + std::sin(ta) * rOut, c.y - std::cos(ta) * rOut, (t % 5 == 0) ? 1.5f : 1.0f);
        }
        const float capR = radius * 0.78f;
        g.setColour(juce::Colour(0x78000000));
        g.fillEllipse(c.x - capR + 1.5f, c.y - capR + 2.5f, capR * 2.0f, capR * 2.0f);
        const bool brushed = (styleMode == "brushed_cap");
        juce::ColourGradient cap(
            brushed ? juce::Colour(0xffd4dae3) : juce::Colour(0xff384152), c.x - capR * 0.45f, c.y - capR * 0.55f,
            brushed ? juce::Colour(0xff6b7280) : juce::Colour(0xff141820), c.x + capR * 0.45f, c.y + capR * 0.55f, false);
        g.setGradientFill(cap);
        g.fillEllipse(c.x - capR, c.y - capR, capR * 2.0f, capR * 2.0f);
        g.setColour(brushed ? juce::Colour(0x55ffffff) : juce::Colour(0x35ffffff));
        g.drawEllipse(c.x - capR, c.y - capR, capR * 2.0f, capR * 2.0f, 1.1f);
        g.drawEllipse(c.x - capR * 0.72f, c.y - capR * 0.72f, capR * 1.44f, capR * 1.44f, 0.7f);

        // High-contrast milled pointer needle
        g.setColour(brushed ? juce::Colour(0xff0f172a) : dialAccent);
        g.drawLine(c.x + std::sin(valAng) * (capR * 0.16f), c.y - std::cos(valAng) * (capR * 0.16f),
                   c.x + std::sin(valAng) * (capR * 0.88f), c.y - std::cos(valAng) * (capR * 0.88f), 2.5f);

        g.setColour(textCol);
        g.setFont(juce::FontOptions(fontChoice, 11.0f, juce::Font::bold));
        g.drawText(drawLbl, r.withTop(r.getBottom() - 28.0f).withHeight(14.0f), juce::Justification::centred);
        g.setColour(dialAccent);
        g.setFont(juce::FontOptions(fontChoice, 10.0f, juce::Font::plain));
        g.drawText(valueStr, r.withTop(r.getBottom() - 15.0f).withHeight(14.0f), juce::Justification::centred);
        return;
    }

    if (skin == model::SceneSkinPreset::Rhythm808Analog) {
        // 11 perimeter dot ticks + drop-shadowed analog cream cap
        for (int t = 0; t <= 10; ++t) {
            const float ta = startAng + (static_cast<float>(t) / 10.0f) * (endAng - startAng);
            const float tx = c.x + std::sin(ta) * (radius + 4.0f);
            const float ty = c.y - std::cos(ta) * (radius + 4.0f);
            g.setColour(static_cast<float>(t) / 10.0f <= norm + 0.02f ? accent : juce::Colour(0xff52554e));
            g.fillEllipse(tx - 1.5f, ty - 1.5f, 3.0f, 3.0f);
        }
        g.setColour(juce::Colour(0x70000000));
        g.fillEllipse(c.x - radius * 0.80f + 2.0f, c.y - radius * 0.80f + 3.0f, radius * 1.60f, radius * 1.60f);

        juce::ColourGradient cap(juce::Colour(0xfff1e8d3), c.x - radius * 0.3f, c.y - radius * 0.3f,
                                 juce::Colour(0xffbdb29b), c.x + radius * 0.5f, c.y + radius * 0.5f, true);
        g.setGradientFill(cap);
        g.fillEllipse(c.x - radius * 0.80f, c.y - radius * 0.80f, radius * 1.60f, radius * 1.60f);
        g.setColour(juce::Colour(0xff20221f));
        g.drawLine(c.x + std::sin(valAng) * (radius * 0.18f), c.y - std::cos(valAng) * (radius * 0.18f),
                   c.x + std::sin(valAng) * (radius * 0.72f), c.y - std::cos(valAng) * (radius * 0.72f), 2.6f);

        g.setColour(juce::Colour(0xffd2cbb9));
        g.setFont(11.0f);
        g.drawText(label.toUpperCase(), r.withTop(r.getBottom() - 28.0f).withHeight(14.0f), juce::Justification::centred);
        g.setColour(accent);
        g.setFont(10.0f);
        g.drawText(valueStr, r.withTop(r.getBottom() - 15.0f).withHeight(14.0f), juce::Justification::centred);
        return;
    }

    if (skin == model::SceneSkinPreset::NacrePearl) {
        juce::Path track, arc;
        track.addCentredArc(c.x, c.y, radius, radius, 0.0f, startAng, endAng, true);
        arc.addCentredArc(c.x, c.y, radius, radius, 0.0f, startAng, valAng, true);
        g.setColour(juce::Colour(0x45ffffff));
        g.strokePath(track, juce::PathStrokeType(3.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        g.setColour(juce::Colours::white.withAlpha(0.88f));
        g.strokePath(arc, juce::PathStrokeType(3.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

        g.setColour(juce::Colour(0x28ffffff));
        g.fillEllipse(c.x - radius * 0.72f, c.y - radius * 0.72f, radius * 1.44f, radius * 1.44f);
        const float dx = c.x + std::sin(valAng) * (radius * 0.56f);
        const float dy = c.y - std::cos(valAng) * (radius * 0.56f);
        g.setColour(juce::Colours::white);
        g.fillEllipse(dx - 2.8f, dy - 2.8f, 5.6f, 5.6f);

        g.setColour(juce::Colours::white);
        g.setFont(10.5f);
        g.drawText(valueStr, juce::Rectangle<float>(c.x - radius, c.y - 8.0f, radius * 2.0f, 16.0f), juce::Justification::centred);
        g.setColour(juce::Colour(0xffcbd5d1));
        g.setFont(10.8f);
        g.drawText(label.toUpperCase(), r.withTop(r.getBottom() - 22.0f).withHeight(18.0f), juce::Justification::centred);
        return;
    }

    const bool light = (skin == model::SceneSkinPreset::GlassLight);
    if (!isMinimal) {
        g.setColour(light ? juce::Colour(0xb0ffffff) : juce::Colour(0xa80d1420));
        g.fillRoundedRectangle(r, 10.0f);
        g.setColour(light ? juce::Colour(0x400f172a) : juce::Colour(0x20ffffff));
        g.drawRoundedRectangle(r, 10.0f, 1.0f);
    }

    juce::Path track, arc;
    track.addCentredArc(c.x, c.y, radius, radius, 0.0f, startAng, endAng, true);
    arc.addCentredArc(c.x, c.y, radius, radius, 0.0f, startAng, valAng, true);
    g.setColour(light ? juce::Colour(0xffcbd5e1) : juce::Colour(0x90232c3d));
    g.strokePath(track, juce::PathStrokeType(4.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    if (!light && !isMinimal) {
        g.setColour(accent.withAlpha(0.16f));
        g.strokePath(arc, juce::PathStrokeType(9.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        g.setColour(accent.withAlpha(0.32f));
        g.strokePath(arc, juce::PathStrokeType(6.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }
    g.setColour(accent);
    g.strokePath(arc, juce::PathStrokeType(3.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    const float capR = radius * 0.68f;
    g.setColour(juce::Colour(0x68000000));
    g.fillEllipse(c.x - capR, c.y - capR + 2.5f, capR * 2.0f, capR * 2.0f);
    juce::ColourGradient cap(light ? juce::Colour(0xfffafcff) : juce::Colour(0xff2e3a4f), c.x - capR * 0.35f, c.y - capR,
                             light ? juce::Colour(0xffcbd5e1) : juce::Colour(0xff0e141f), c.x + capR * 0.35f, c.y + capR, false);
    g.setGradientFill(cap);
    g.fillEllipse(c.x - capR, c.y - capR, capR * 2.0f, capR * 2.0f);
    g.setColour(light ? juce::Colour(0x38000000) : juce::Colour(0x45ffffff));
    g.drawEllipse(c.x - capR, c.y - capR, capR * 2.0f, capR * 2.0f, 1.0f);
    g.setColour(light ? juce::Colour(0x18000000) : juce::Colour(0x20ffffff));
    g.drawEllipse(c.x - capR * 0.72f, c.y - capR * 0.72f, capR * 1.44f, capR * 1.44f, 0.7f);

    const float ix = c.x + std::sin(valAng) * (radius * 0.56f);
    const float iy = c.y - std::cos(valAng) * (radius * 0.56f);
    if (!light && !isMinimal) {
        g.setColour(accent.withAlpha(0.32f));
        g.fillEllipse(ix - 4.0f, iy - 4.0f, 8.0f, 8.0f);
    }
    g.setColour(light ? juce::Colour(0xff0f172a) : accent.withAlpha(0.95f));
    g.drawLine(c.x + std::sin(valAng) * (radius * 0.14f), c.y - std::cos(valAng) * (radius * 0.14f),
               ix, iy, 2.4f);
    g.setColour(light ? juce::Colour(0xff0f172a) : juce::Colours::white);
    g.fillEllipse(ix - 1.8f, iy - 1.8f, 3.6f, 3.6f);

    g.setColour(light ? juce::Colour(0xff0f172a) : textCol);
    g.setFont(juce::FontOptions(fontChoice, 11.6f, juce::Font::bold));
    g.drawText(drawLbl, r.withTop(r.getBottom() - 29.0f).withHeight(14.0f), juce::Justification::centred);
    g.setColour(accent);
    g.setFont(juce::FontOptions(fontChoice, 10.5f, juce::Font::plain));
    g.drawText(valueStr, r.withTop(r.getBottom() - 15.0f).withHeight(14.0f), juce::Justification::centred);
}

void HardwareSkinRenderer::paintSkinnedSlider(
    juce::Graphics& g,
    juce::Rectangle<float> r,
    model::SceneSkinPreset skin,
    juce::Colour accent,
    juce::Colour bg,
    juce::Colour textCol,
    const juce::String& label,
    float norm,
    bool vertical,
    const model::SceneModel* sceneOpt,
    const juce::String& valueStr,
    std::string_view styleOverride)
{
    const juce::String sMode = !styleOverride.empty()
        ? juce::String(std::string(styleOverride))
        : (sceneOpt ? juce::String(sceneOpt->sliderStyle) : "standard");
    if (sMode == "segmented_bar") {
        BoutiqueWidgetStyles::paintSegmentedBarSlider(g, r, accent, textCol, label, valueStr, norm, vertical, sceneOpt);
        return;
    }
    if (sMode == "hairline") {
        BoutiqueWidgetStyles::paintHairlineSlider(g, r, accent, textCol, label, valueStr, norm, vertical, sceneOpt);
        return;
    }
    const juce::String fontChoice = (sceneOpt && !sceneOpt->fontName.empty()) ? juce::String(sceneOpt->fontName) : "Inter";
    const juce::String drawLbl = (sceneOpt && sceneOpt->uppercaseLabels) ? label.toUpperCase() : label;
    const bool light = (skin == model::SceneSkinPreset::GlassLight);
    const bool hasVal = valueStr.isNotEmpty();
    const bool isFaderCap = (sMode == "fader_cap");
    g.setColour(light ? juce::Colour(0x90ffffff) : bg.withAlpha(0.78f));
    g.fillRoundedRectangle(r, 6.0f);
    if (isFaderCap) {
        g.setColour(accent.withAlpha(0.28f));
        g.drawRoundedRectangle(r, 6.0f, 1.0f);
    }

    auto track = r.reduced(10.0f, 10.0f);
    track.removeFromBottom(vertical ? (hasVal ? 28.0f : 20.0f) : 16.0f);
    if (isFaderCap) {
        // Console channel slot + calibration ticks + sculpted metallic fader cap with center scribe
        g.setColour(juce::Colour(0xff070a0f));
        if (vertical) {
            const float slotX = track.getCentreX() - 2.5f;
            const juce::Rectangle<float> slot(slotX, track.getY(), 5.0f, track.getHeight());
            g.fillRoundedRectangle(slot, 2.5f);
            g.setColour(textCol.withAlpha(0.25f));
            for (int t = 0; t <= 8; ++t) {
                const float ty = track.getY() + (static_cast<float>(t) / 8.0f) * track.getHeight();
                const float tw = (t % 2 == 0) ? 7.0f : 4.0f;
                g.drawLine(slotX - tw - 2.0f, ty, slotX - 2.0f, ty, 0.9f);
                g.drawLine(slot.getRight() + 2.0f, ty, slot.getRight() + tw + 2.0f, ty, 0.9f);
            }
            const float fy = track.getBottom() - track.getHeight() * std::clamp(norm, 0.0f, 1.0f);
            g.setColour(accent.withAlpha(0.78f));
            g.fillRoundedRectangle(slot.withTop(fy), 2.5f);
            const auto cap = juce::Rectangle<float>(track.getCentreX() - 12.0f, fy - 9.0f, 24.0f, 18.0f);
            g.setColour(juce::Colour(0x70000000));
            g.fillRoundedRectangle(cap.translated(0.0f, 2.0f), 3.0f);
            juce::ColourGradient metal(juce::Colour(0xffcbd5e1), cap.getX(), cap.getY(),
                                       juce::Colour(0xff334155), cap.getX(), cap.getBottom(), false);
            metal.addColour(0.45, juce::Colour(0xff64748b));
            metal.addColour(0.55, juce::Colour(0xff94a3b8));
            g.setGradientFill(metal);
            g.fillRoundedRectangle(cap, 3.0f);
            g.setColour(juce::Colour(0x55ffffff));
            g.drawRoundedRectangle(cap, 3.0f, 0.9f);
            g.setColour(accent);
            g.drawLine(cap.getX() + 3.0f, fy, cap.getRight() - 3.0f, fy, 1.8f);
        } else {
            const float slotY = track.getCentreY() - 2.5f;
            const juce::Rectangle<float> slot(track.getX(), slotY, track.getWidth(), 5.0f);
            g.fillRoundedRectangle(slot, 2.5f);
            g.setColour(textCol.withAlpha(0.25f));
            for (int t = 0; t <= 8; ++t) {
                const float tx = track.getX() + (static_cast<float>(t) / 8.0f) * track.getWidth();
                const float th = (t % 2 == 0) ? 7.0f : 4.0f;
                g.drawLine(tx, slotY - th - 2.0f, tx, slotY - 2.0f, 0.9f);
                g.drawLine(tx, slot.getBottom() + 2.0f, tx, slot.getBottom() + th + 2.0f, 0.9f);
            }
            const float fx = track.getX() + track.getWidth() * std::clamp(norm, 0.0f, 1.0f);
            g.setColour(accent.withAlpha(0.78f));
            g.fillRoundedRectangle(slot.withWidth(std::max(2.0f, fx - track.getX())), 2.5f);
            const auto cap = juce::Rectangle<float>(fx - 9.0f, track.getCentreY() - 12.0f, 18.0f, 24.0f);
            g.setColour(juce::Colour(0x70000000));
            g.fillRoundedRectangle(cap.translated(0.0f, 2.0f), 3.0f);
            juce::ColourGradient metal(juce::Colour(0xffcbd5e1), cap.getX(), cap.getY(),
                                       juce::Colour(0xff334155), cap.getRight(), cap.getY(), false);
            g.setGradientFill(metal);
            g.fillRoundedRectangle(cap, 3.0f);
            g.setColour(juce::Colour(0x55ffffff));
            g.drawRoundedRectangle(cap, 3.0f, 0.9f);
            g.setColour(accent);
            g.drawLine(fx, cap.getY() + 3.0f, fx, cap.getBottom() - 3.0f, 1.8f);
        }
    } else {
        g.setColour(light ? juce::Colour(0xffcbd5e1) : juce::Colour(0xff090e14));
        g.fillRoundedRectangle(track, 4.0f);

        g.setColour(accent.withAlpha(0.75f));
        if (vertical) {
            const float fy = track.getBottom() - track.getHeight() * norm;
            g.fillRoundedRectangle(track.withTop(fy), 4.0f);
            // Hardware T-cap fader thumb (Radio / console look)
            const auto cap = juce::Rectangle<float>(track.getX() - 3.0f, fy - 4.0f, track.getWidth() + 6.0f, 8.0f);
            g.setColour(juce::Colours::white);
            g.fillRoundedRectangle(cap, 2.5f);
        } else {
            const float fw = track.getWidth() * norm;
            g.fillRoundedRectangle(track.withWidth(fw), 4.0f);
            const auto cap = juce::Rectangle<float>(track.getX() + fw - 4.0f, track.getY() - 2.0f, 8.0f, track.getHeight() + 4.0f);
            g.setColour(juce::Colours::white);
            g.fillRoundedRectangle(cap, 2.5f);
        }
    }

    g.setColour(light ? juce::Colour(0xff0f172a) : textCol);
    g.setFont(juce::FontOptions(fontChoice, 11.0f, juce::Font::plain));
    if (vertical && hasVal) {
        g.drawText(drawLbl, r.withTop(r.getBottom() - 28.0f).withHeight(14.0f), juce::Justification::centred, true);
        g.setColour(accent);
        g.setFont(juce::FontOptions(fontChoice, 9.8f, juce::Font::plain));
        g.drawText(valueStr, r.withTop(r.getBottom() - 14.0f).withHeight(13.0f), juce::Justification::centred, true);
    } else {
        const juce::String combined = hasVal ? (drawLbl + ": " + valueStr) : drawLbl;
        g.drawText(combined, r.withTop(r.getBottom() - 19.0f), juce::Justification::centred, true);
    }
}

void HardwareSkinRenderer::paintNeedleVuMeter(
    juce::Graphics& g,
    juce::Rectangle<float> r,
    juce::Colour accent,
    juce::Colour /*bg*/,
    juce::Colour /*textCol*/,
    float peakLeft,
    float peakRight,
    const juce::String& label,
    const juce::String& fontName)
{
    g.saveState();
    g.reduceClipRegion(r.toNearestInt());

    const juce::String fnt = fontName.isEmpty() ? "Inter" : fontName;
    // Bezel frame
    g.setColour(juce::Colour(0xff14181e));
    g.fillRoundedRectangle(r, 7.0f);
    g.setColour(accent.withAlpha(0.45f));
    g.drawRoundedRectangle(r, 7.0f, 1.2f);

    // Warm backlit vintage ivory faceplate
    const auto window = r.reduced(5.0f, 5.0f);
    juce::ColourGradient glow(juce::Colour(0xfffff2cf), window.getCentreX(), window.getCentreY(),
                              juce::Colour(0xffd7b676), window.getX(), window.getBottom(), true);
    g.setGradientFill(glow);
    g.fillRoundedRectangle(window, 4.5f);

    const bool verticalStrip = (window.getWidth() < 72.0f) || (window.getHeight() > window.getWidth() * 1.35f);
    const float pkL = std::clamp(peakLeft, 0.0f, 1.0f);
    const float pkR = std::clamp(peakRight, 0.0f, 1.0f);

    if (verticalStrip) {
        const auto barZone = window.reduced(4.0f, 6.0f).withBottom(window.getBottom() - 18.0f);
        const float colW = std::max(3.0f, (barZone.getWidth() - 6.0f) * 0.5f);
        const float barH = std::max(12.0f, barZone.getHeight());
        const float redSplit = barZone.getY() + barH * 0.22f;

        // Engraved dB scale ticks + overload zone
        g.setColour(juce::Colour(0x33dc2626));
        g.fillRoundedRectangle(barZone.withBottom(redSplit), 2.0f);
        for (int s = 0; s <= 10; ++s) {
            const float ty = barZone.getY() + (static_cast<float>(s) / 10.0f) * barH;
            g.setColour(ty <= redSplit ? juce::Colour(0xffb91c1c) : juce::Colour(0x99334155));
            g.drawHorizontalLine(static_cast<int>(ty), barZone.getX(), barZone.getRight());
        }

        auto drawChan = [&](float xPos, float level) {
            const float hFill = std::sqrt(level) * barH;
            const auto track = juce::Rectangle<float>(xPos, barZone.getY(), colW, barH);
            g.setColour(juce::Colour(0x381e293b));
            g.fillRoundedRectangle(track, 2.0f);
            if (hFill > 1.0f) {
                const float topY = barZone.getBottom() - hFill;
                const auto fillR = juce::Rectangle<float>(xPos, topY, colW, hFill);
                g.setColour(level > 0.85f ? juce::Colour(0xffdc2626) : juce::Colour(0xff1e293b));
                g.fillRoundedRectangle(fillR, 2.0f);
                g.setColour(accent);
                g.fillRoundedRectangle(xPos, topY, colW, std::min(3.0f, hFill), 1.5f);
            }
        };
        drawChan(barZone.getX() + 1.0f, pkL);
        drawChan(barZone.getRight() - colW - 1.0f, pkR);
    } else {
        constexpr float aMin = -0.72f;
        constexpr float aZero = 0.28f;
        constexpr float aMax = 0.72f;
        const float cx = window.getCentreX();
        const float maxArcRx = (window.getWidth() * 0.44f) / std::sin(aMax);
        const float arcR = std::max(10.0f, std::min(window.getHeight() * 0.86f, maxArcRx));
        const float pivotY = std::max(window.getY() + arcR + 10.0f, window.getBottom() - 4.0f);

        juce::Path safeArc, redArc;
        safeArc.addCentredArc(cx, pivotY, arcR, arcR, 0.0f, aMin, aZero, true);
        redArc.addCentredArc(cx, pivotY, arcR, arcR, 0.0f, aZero, aMax, true);
        g.setColour(juce::Colour(0xff1e293b));
        g.strokePath(safeArc, juce::PathStrokeType(1.6f));
        g.setColour(juce::Colour(0xffdc2626));
        g.strokePath(redArc, juce::PathStrokeType(2.4f));

        for (int t = 0; t <= 6; ++t) {
            const float ft = static_cast<float>(t) / 6.0f;
            const float ang = aMin + ft * (aMax - aMin);
            g.setColour(ang > aZero ? juce::Colour(0xffb91c1c) : juce::Colour(0xff1e293b));
            g.drawLine(cx + std::sin(ang) * (arcR - 4.0f), pivotY - std::cos(ang) * (arcR - 4.0f),
                       cx + std::sin(ang) * (arcR + 3.0f), pivotY - std::cos(ang) * (arcR + 3.0f), 1.3f);
        }

        // Dual-channel peak -> smooth analog VU needle deflection + brass jewel
        const float peak = std::max(pkL, pkR);
        const float nAng = aMin + std::sqrt(peak) * (aMax - aMin);
        const float tipX = cx + std::sin(nAng) * (arcR + 2.0f);
        const float tipY = pivotY - std::cos(nAng) * (arcR + 2.0f);
        g.setColour(juce::Colour(0x45000000));
        g.drawLine(cx + 1.5f, pivotY, tipX + 1.5f, tipY + 1.5f, 2.0f);
        g.setColour(juce::Colour(0xff0f172a));
        g.drawLine(cx, pivotY, tipX, tipY, 1.8f);
        g.setColour(juce::Colour(0xffd4af37));
        g.fillEllipse(cx - 5.0f, window.getBottom() - 5.0f, 10.0f, 8.0f);
    }

    juce::Path glare;
    glare.addTriangle(window.getX(), window.getY(), window.getRight() * 0.65f, window.getY(),
                      window.getX(), window.getY() + window.getHeight() * 0.42f);
    g.setColour(juce::Colour(0x26ffffff));
    g.fillPath(glare);

    g.setColour(juce::Colour(0xff334155));
    g.setFont(juce::FontOptions(fnt, 9.5f, juce::Font::bold));
    g.drawText(label.isEmpty() ? "VU" : label, window.reduced(4.0f).withTop(window.getBottom() - 16.0f), juce::Justification::centred);

    g.restoreState();
}

} // namespace plugit::runtime
