#include "plugit/runtime/HardwareSkinRenderer.h"
#include <algorithm>
#include <cmath>

namespace plugit::runtime {

void HardwareSkinRenderer::paintShaderOrbWidget(
    juce::Graphics& g,
    juce::Rectangle<float> r,
    juce::Colour accent,
    float nx,
    float ny,
    const core::VisualTelemetryFrame& tele,
    float phaseSec,
    const juce::String& label)
{
    const float rms = std::clamp(0.5f * (tele.rmsL + tele.rmsR), 0.0f, 1.0f);
    const float dia = std::max(36.0f, std::min(r.getWidth() - 4.0f, r.getHeight() - 24.0f));
    const auto orbRect = juce::Rectangle<float>(r.getCentreX() - dia * 0.5f, r.getY() + 2.0f, dia, dia);
    const auto c = orbRect.getCentre();
    const float rad = dia * 0.5f;

    juce::ColourGradient outerGlow(accent.withAlpha(0.24f + rms * 0.30f), c.x, c.y,
                                   accent.withAlpha(0.0f), c.x + rad * 1.25f, c.y + rad * 1.25f, true);
    g.setGradientFill(outerGlow);
    g.fillEllipse(orbRect.expanded(rad * 0.24f));

    // Soft cast shadow below crystal orb
    g.setColour(juce::Colour(0x55000000));
    g.fillEllipse(c.x - rad * 0.65f, orbRect.getBottom() - 3.0f, rad * 1.30f, 8.0f);

    juce::ColourGradient sphere(juce::Colour(0xff425856).interpolatedWith(accent, 0.16f), c.x - rad * 0.32f, c.y - rad * 0.38f,
                                juce::Colour(0xff0c1517), c.x + rad * 0.48f, c.y + rad * 0.52f, true);
    g.setGradientFill(sphere);
    g.fillEllipse(orbRect);
    g.setColour(accent.withAlpha(0.45f));
    g.drawEllipse(orbRect.reduced(1.0f), 1.6f);
    g.setColour(juce::Colour(0x65ffffff));
    g.drawEllipse(orbRect, 1.1f);

    g.saveState();
    juce::Path clipOrb;
    clipOrb.addEllipse(orbRect.reduced(3.0f));
    g.reduceClipRegion(clipOrb);
    for (int i = 0; i < 42; ++i) {
        const float t = static_cast<float>(i) / 42.0f;
        const float px = orbRect.getX() + (0.10f + 0.80f * t) * dia;
        const float wave = std::sin(t * 9.0f + phaseSec * 1.6f) * 0.14f
                         + std::cos(t * 5.0f - phaseSec * 1.1f) * 0.09f;
        const float specBoost = tele.spectrumBins[static_cast<size_t>(t * 63.0f)] * 0.18f;
        const float py = c.y + (wave + specBoost * ((i % 2 == 0) ? -1.0f : 1.0f)) * rad;
        const float dotSz = 1.4f + (static_cast<float>(i % 4) * 0.65f) + rms * 2.2f;
        g.setColour(juce::Colours::white.withAlpha(0.35f + 0.45f * (1.0f - std::abs(t - 0.5f))));
        g.fillEllipse(px - dotSz * 0.5f, py - dotSz * 0.5f, dotSz, dotSz);
    }
    g.restoreState();

    juce::ColourGradient spec(juce::Colour(0x55ffffff), c.x - rad * 0.34f, c.y - rad * 0.36f,
                              juce::Colour(0x00ffffff), c.x - rad * 0.05f, c.y - rad * 0.05f, true);
    g.setGradientFill(spec);
    g.fillEllipse(c.x - rad * 0.52f, c.y - rad * 0.54f, rad * 0.65f, rad * 0.45f);

    const float hx = orbRect.getX() + (0.15f + nx * 0.70f) * dia;
    const float hy = orbRect.getBottom() - (0.15f + ny * 0.70f) * dia;
    g.setColour(juce::Colours::white.withAlpha(0.85f));
    g.drawEllipse(hx - 7.0f, hy - 7.0f, 14.0f, 14.0f, 1.5f);
    g.fillEllipse(hx - 2.6f, hy - 2.6f, 5.2f, 5.2f);

    if (label.isNotEmpty()) {
        g.setColour(juce::Colours::white.withAlpha(0.82f));
        g.setFont(10.5f);
        g.drawText(label, r.withTop(r.getBottom() - 18.0f), juce::Justification::centred);
    }
}

void HardwareSkinRenderer::paintSpectrumAnalyzerWidget(
    juce::Graphics& g,
    juce::Rectangle<float> r,
    juce::Colour accent,
    const core::VisualTelemetryFrame& tele,
    const juce::String& label,
    uint32_t bgOverrideArgb,
    bool drawCrtBezel)
{
    const juce::Colour baseBg = (bgOverrideArgb != 0u && bgOverrideArgb != 0xff1c222eu)
        ? juce::Colour(bgOverrideArgb)
        : juce::Colour(0xff090f16);
    g.setColour(baseBg);
    g.fillRoundedRectangle(r, 8.0f);
    g.setColour(accent.withAlpha(0.35f));
    g.drawRoundedRectangle(r, 8.0f, 1.2f);
    if (drawCrtBezel) {
        g.setColour(juce::Colour(0x16ffffff));
        for (float sy = r.getY() + 3.0f; sy < r.getBottom() - 2.0f; sy += 4.0f)
            g.drawHorizontalLine(static_cast<int>(sy), r.getX() + 2.0f, r.getRight() - 2.0f);
        g.setColour(juce::Colour(0x36000000));
        g.drawRoundedRectangle(r.reduced(1.5f), 7.0f, 1.5f);
    }

    const auto plot = r.reduced(8.0f, 8.0f).withTrimmedTop(14.0f);
    g.setColour(juce::Colour(0xff14202e));
    for (int i = 1; i < 4; ++i)
        g.drawHorizontalLine(static_cast<int>(plot.getY() + plot.getHeight() * (static_cast<float>(i) * 0.25f)), plot.getX(), plot.getRight());

    constexpr int kBars = 48;
    const float bw = plot.getWidth() / static_cast<float>(kBars);
    juce::Path curve, fillPath;
    for (int b = 0; b < kBars; ++b) {
        const size_t srcIdx = std::min<size_t>(63, static_cast<size_t>((b * 64) / kBars));
        const float mag = std::clamp(tele.spectrumBins[srcIdx], 0.0f, 1.0f);
        const float bh = mag * plot.getHeight();
        const float x = plot.getX() + static_cast<float>(b) * bw;
        const float y = plot.getBottom() - bh;
        g.setColour(accent.withAlpha(0.28f + mag * 0.48f));
        g.fillRoundedRectangle(x + 0.8f, y, std::max(1.2f, bw - 1.6f), bh, 1.2f);
        if (b == 0) {
            curve.startNewSubPath(x + bw * 0.5f, y);
            fillPath.startNewSubPath(x + bw * 0.5f, plot.getBottom());
            fillPath.lineTo(x + bw * 0.5f, y);
        } else {
            curve.lineTo(x + bw * 0.5f, y);
            fillPath.lineTo(x + bw * 0.5f, y);
        }
    }
    fillPath.lineTo(plot.getRight(), plot.getBottom());
    fillPath.closeSubPath();
    juce::ColourGradient specGrad(accent.withAlpha(0.24f), plot.getCentreX(), plot.getY(),
                                  accent.withAlpha(0.02f), plot.getCentreX(), plot.getBottom(), false);
    g.setGradientFill(specGrad);
    g.fillPath(fillPath);
    g.setColour(accent.withAlpha(0.32f));
    g.strokePath(curve, juce::PathStrokeType(3.2f));
    g.setColour(accent);
    g.strokePath(curve, juce::PathStrokeType(1.5f));

    g.setColour(juce::Colour(0xff94a3b8));
    g.setFont(10.0f);
    g.drawText(label.isEmpty() ? "SPECTRUM 64-BIN" : label, r.withHeight(18.0f).reduced(8.0f, 2.0f), juce::Justification::centredLeft);
    if (plot.getWidth() >= 180.0f && plot.getHeight() >= 70.0f) {
        g.setColour(juce::Colour(0x4094a3b8));
        g.setFont(8.0f);
        g.drawText("100Hz", plot.getX() + 4.0f, plot.getBottom() - 11.0f, 34.0f, 10.0f, juce::Justification::centredLeft);
        g.drawText("1kHz", plot.getCentreX() - 18.0f, plot.getBottom() - 11.0f, 36.0f, 10.0f, juce::Justification::centred);
        g.drawText("10kHz", plot.getRight() - 38.0f, plot.getBottom() - 11.0f, 34.0f, 10.0f, juce::Justification::centredRight);
    }
}

void HardwareSkinRenderer::paintTabRackWidget(
    juce::Graphics& g,
    const model::SceneWidgetModel& w,
    int activePage,
    juce::Colour accent,
    juce::Colour bg)
{
    const juce::Rectangle<float> r(w.x, w.y, w.w, w.h);
    g.setColour(bg.darker(0.35f));
    g.fillRoundedRectangle(r, 7.0f);
    g.setColour(accent.withAlpha(0.38f));
    g.drawRoundedRectangle(r, 7.0f, 1.1f);

    juce::StringArray tabs;
    tabs.addTokens(juce::String(w.tabLabels.empty() ? "REVERB|DELAY|TONE" : w.tabLabels), "|", "");
    if (tabs.isEmpty()) tabs.add("MAIN");

    const float tw = (r.getWidth() - 6.0f) / static_cast<float>(tabs.size());
    for (int i = 0; i < tabs.size(); ++i) {
        const auto tabR = juce::Rectangle<float>(r.getX() + 3.0f + static_cast<float>(i) * tw + 1.0f,
                                                 r.getY() + 3.0f, tw - 2.0f, r.getHeight() - 6.0f);
        const bool active = (i == activePage);
        if (active) {
            g.setColour(accent.withAlpha(0.85f));
            g.fillRoundedRectangle(tabR, 5.0f);
        }
        g.setColour(active ? juce::Colour(0xff0b1218) : juce::Colour(0xffcbd5e1));
        g.setFont(juce::FontOptions(11.2f, active ? juce::Font::bold : juce::Font::plain));
        g.drawText(tabs[i].trim(), tabR, juce::Justification::centred, true);
    }
}

void HardwareSkinRenderer::paintDiceButtonWidget(
    juce::Graphics& g,
    juce::Rectangle<float> r,
    juce::Colour accent,
    bool isPressed)
{
    const float sz = std::min(r.getWidth(), r.getHeight());
    const auto die = juce::Rectangle<float>(r.getCentreX() - sz * 0.5f, r.getCentreY() - sz * 0.5f, sz, sz).reduced(3.0f);
    g.setColour(isPressed ? accent : accent.withAlpha(0.85f));
    g.fillRoundedRectangle(die, sz * 0.22f);
    g.setColour(juce::Colours::white.withAlpha(0.35f));
    g.drawRoundedRectangle(die, sz * 0.22f, 1.2f);

    const float pipR = std::max(2.2f, sz * 0.085f);
    const auto c = die.getCentre();
    const float off = die.getWidth() * 0.24f;
    g.setColour(juce::Colour(0xff0b1218));
    auto pip = [&](float px, float py) { g.fillEllipse(px - pipR, py - pipR, pipR * 2.0f, pipR * 2.0f); };
    pip(c.x, c.y);
    pip(c.x - off, c.y - off);
    pip(c.x + off, c.y - off);
    pip(c.x - off, c.y + off);
    pip(c.x + off, c.y + off);
}

} // namespace plugit::runtime
