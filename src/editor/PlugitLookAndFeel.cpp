#include "plugit/editor/PlugitLookAndFeel.h"
#include "plugit/editor/StudioAccessibility.h"
#include <algorithm>
#include <cmath>

namespace plugit::editor {

PlugitLookAndFeel::PlugitLookAndFeel()
{
    syncFromTheme();
}

void PlugitLookAndFeel::syncFromTheme()
{
    const auto& th = StudioTheme::instance();
    const auto bgDeep = th.colour(ThemeToken::Background);
    const auto bgPanel = th.colour(ThemeToken::Surfaces);
    const auto bgCard = th.colour(ThemeToken::NodeBody);
    const auto hover = th.colour(ThemeToken::Hover);
    const auto border = th.colour(ThemeToken::Borders);
    const auto accent = th.colour(ThemeToken::MainAccent);
    const auto txtPri = th.colour(ThemeToken::InterfaceText);

    setColour(juce::ResizableWindow::backgroundColourId, bgDeep);
    setColour(juce::TextButton::buttonColourId, bgCard);
    setColour(juce::TextButton::buttonOnColourId, accent.withAlpha(0.24f).overlaidWith(bgCard));
    setColour(juce::TextButton::textColourOffId, txtPri);
    setColour(juce::TextButton::textColourOnId, accent);
    setColour(juce::ComboBox::backgroundColourId, bgCard);
    setColour(juce::ComboBox::outlineColourId, border);
    setColour(juce::ComboBox::textColourId, txtPri);
    setColour(juce::PopupMenu::backgroundColourId, bgPanel);
    setColour(juce::PopupMenu::textColourId, txtPri);
    setColour(juce::PopupMenu::highlightedBackgroundColourId, hover);
    setColour(juce::PopupMenu::highlightedTextColourId, accent);
    setColour(juce::TextEditor::backgroundColourId, bgDeep);
    setColour(juce::TextEditor::textColourId, txtPri);
    setColour(juce::TextEditor::outlineColourId, border);
    setColour(juce::TextEditor::focusedOutlineColourId, accent);
    setColour(juce::ListBox::backgroundColourId, bgPanel);
    setColour(juce::ScrollBar::thumbColourId, border);
    setColour(juce::Label::textColourId, txtPri);
    setColour(juce::ToggleButton::textColourId, txtPri);
    setColour(juce::ToggleButton::tickColourId, accent);
    setColour(juce::Slider::backgroundColourId, bgDeep);
    setColour(juce::Slider::trackColourId, accent.withAlpha(0.85f));
    setColour(juce::Slider::thumbColourId, txtPri);
    setColour(juce::Slider::textBoxTextColourId, txtPri);
    setColour(juce::Slider::textBoxBackgroundColourId, bgDeep);
    setColour(juce::Slider::textBoxOutlineColourId, border);
}

void PlugitLookAndFeel::drawButtonBackground(
    juce::Graphics& g, juce::Button& button, const juce::Colour& backgroundColour,
    bool highlighted, bool down)
{
    auto bounds = button.getLocalBounds().toFloat().reduced(0.5f);
    auto fill = backgroundColour;
    if (down) fill = fill.brighter(0.18f);
    else if (highlighted) fill = fill.brighter(0.10f);

    g.setColour(fill);
    g.fillRoundedRectangle(bounds, 5.0f);

    const bool active = button.getToggleState();
    const auto& th = StudioTheme::instance();
    g.setColour(active ? th.colour(ThemeToken::MainAccent).withAlpha(0.78f)
                       : (highlighted ? th.colour(ThemeToken::Borders).brighter(0.25f) : th.colour(ThemeToken::Borders)));
    g.drawRoundedRectangle(bounds, 5.0f, 1.0f);
    StudioAccessibility::paintFocusRing(g, bounds, 5.0f, button);
}

void PlugitLookAndFeel::drawComboBox(
    juce::Graphics& g, int width, int height, bool,
    int, int, int, int, juce::ComboBox& box)
{
    const auto r = juce::Rectangle<float>(0.5f, 0.5f, static_cast<float>(width) - 1.0f, static_cast<float>(height) - 1.0f);
    g.setColour(box.findColour(juce::ComboBox::backgroundColourId));
    g.fillRoundedRectangle(r, 5.0f);
    g.setColour(box.findColour(juce::ComboBox::outlineColourId));
    g.drawRoundedRectangle(r, 5.0f, 1.0f);
    StudioAccessibility::paintFocusRing(g, r, 5.0f, box);

    juce::Path arrow;
    const float ax = static_cast<float>(width) - 14.0f;
    const float ay = static_cast<float>(height) * 0.5f - 2.0f;
    arrow.startNewSubPath(ax, ay);
    arrow.lineTo(ax + 4.0f, ay + 4.5f);
    arrow.lineTo(ax + 8.0f, ay);
    g.setColour(StudioTheme::instance().colour(ThemeToken::SecondaryText));
    g.strokePath(arrow, juce::PathStrokeType(1.4f));
}

void PlugitLookAndFeel::drawPopupMenuBackground(juce::Graphics& g, int width, int height)
{
    g.fillAll(StudioTheme::instance().colour(ThemeToken::Surfaces));
    g.setColour(StudioTheme::instance().colour(ThemeToken::Borders));
    g.drawRect(0, 0, width, height, 1);
}

void PlugitLookAndFeel::fillTextEditorBackground(juce::Graphics& g, int width, int height, juce::TextEditor& te)
{
    g.setColour(te.findColour(juce::TextEditor::backgroundColourId));
    g.fillRoundedRectangle(0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height), 4.0f);
}

void PlugitLookAndFeel::drawTextEditorOutline(juce::Graphics& g, int width, int height, juce::TextEditor& te)
{
    const bool focused = te.hasKeyboardFocus(true);
    g.setColour(te.findColour(focused ? juce::TextEditor::focusedOutlineColourId : juce::TextEditor::outlineColourId));
    g.drawRoundedRectangle(0.5f, 0.5f, static_cast<float>(width) - 1.0f, static_cast<float>(height) - 1.0f, 4.0f, 1.0f);
}

void PlugitLookAndFeel::drawScrollbar(
    juce::Graphics& g, juce::ScrollBar&, int x, int y, int width, int height,
    bool isVert, int thumbStart, int thumbSize, bool isOver, bool isDown)
{
    g.setColour(StudioTheme::instance().colour(ThemeToken::Borders).withAlpha(isDown ? 0.92f : (isOver ? 0.75f : 0.50f)));
    if (isVert)
        g.fillRoundedRectangle(static_cast<float>(x) + 2.0f, static_cast<float>(thumbStart),
                               static_cast<float>(width) - 4.0f, static_cast<float>(thumbSize), 3.0f);
    else
        g.fillRoundedRectangle(static_cast<float>(thumbStart), static_cast<float>(y) + 2.0f,
                               static_cast<float>(thumbSize), static_cast<float>(height) - 4.0f, 3.0f);
}

void PlugitLookAndFeel::drawLinearSlider(
    juce::Graphics& g, int x, int y, int width, int height,
    float sliderPos, float, float, juce::Slider::SliderStyle, juce::Slider& slider)
{
    const auto& th = StudioTheme::instance();
    const float cy = static_cast<float>(y) + static_cast<float>(height) * 0.5f;
    const auto track = juce::Rectangle<float>(static_cast<float>(x) + 1.0f, cy - 3.0f,
                                              std::max(4.0f, static_cast<float>(width) - 2.0f), 6.0f);
    g.setColour(th.colour(ThemeToken::Background));
    g.fillRoundedRectangle(track, 3.0f);
    g.setColour(th.colour(ThemeToken::Borders).withAlpha(0.65f));
    g.drawRoundedRectangle(track, 3.0f, 0.8f);

    const auto accentCol = slider.isColourSpecified(juce::Slider::trackColourId)
        ? slider.findColour(juce::Slider::trackColourId)
        : th.colour(ThemeToken::MainAccent).withAlpha(0.85f);
    const float clampedPos = std::clamp(sliderPos, track.getX(), track.getRight());
    const float fillW = std::max(0.0f, clampedPos - track.getX());
    if (fillW > 0.5f) {
        g.setColour(accentCol);
        g.fillRoundedRectangle(track.withWidth(fillW), 3.0f);
    }

    // Crisp thumb with soft accent halo
    g.setColour(accentCol.withAlpha(0.24f));
    g.fillEllipse(clampedPos - 8.0f, cy - 8.0f, 16.0f, 16.0f);
    g.setColour(th.colour(ThemeToken::InterfaceText));
    g.fillEllipse(clampedPos - 5.0f, cy - 5.0f, 10.0f, 10.0f);
    g.setColour(accentCol);
    g.drawEllipse(clampedPos - 5.0f, cy - 5.0f, 10.0f, 10.0f, 1.2f);
    StudioAccessibility::paintFocusRing(
        g,
        juce::Rectangle<float>(static_cast<float>(x), static_cast<float>(y),
                               static_cast<float>(width), static_cast<float>(height)),
        4.0f, slider);
}

juce::Font PlugitLookAndFeel::getTextButtonFont(juce::TextButton&, int buttonHeight)
{
    const float fs = StudioTheme::instance().fontScale();
    return juce::Font(juce::FontOptions(std::clamp(static_cast<float>(buttonHeight) * 0.54f * fs, 10.0f, 20.0f)));
}

juce::Font PlugitLookAndFeel::getComboBoxFont(juce::ComboBox& box)
{
    const float fs = StudioTheme::instance().fontScale();
    return juce::Font(juce::FontOptions(std::clamp(static_cast<float>(box.getHeight()) * 0.54f * fs, 10.0f, 19.0f)));
}

juce::Font PlugitLookAndFeel::getLabelFont(juce::Label& label)
{
    const float fs = StudioTheme::instance().fontScale();
    const float baseH = label.getFont().getHeight();
    return juce::Font(juce::FontOptions(std::clamp(baseH * fs, 9.0f, 26.0f), label.getFont().getStyleFlags()));
}

juce::Font PlugitLookAndFeel::getPopupMenuFont()
{
    const float fs = StudioTheme::instance().fontScale();
    return juce::Font(juce::FontOptions(std::clamp(13.5f * fs, 11.0f, 21.0f)));
}

void PlugitLookAndFeel::drawVectorIcon(juce::Graphics& g, RailIcon icon, juce::Rectangle<float> b, juce::Colour col)
{
    g.setColour(col);
    const auto c = b.getCentre();
    const float r = std::min(b.getWidth(), b.getHeight()) * 0.40f;

    switch (icon) {
    case RailIcon::Files: {
        juce::Path p;
        p.addRoundedRectangle(c.x - r, c.y - r * 0.65f, r * 2.0f, r * 1.45f, 2.0f);
        p.startNewSubPath(c.x - r, c.y - r * 0.35f);
        p.lineTo(c.x - r * 0.1f, c.y - r * 0.35f);
        p.lineTo(c.x + r * 0.15f, c.y - r * 0.65f);
        g.strokePath(p, juce::PathStrokeType(1.5f));
        break;
    }
    case RailIcon::Nodes: {
        g.drawRoundedRectangle(c.x - r, c.y - r * 0.7f, r * 0.85f, r * 0.7f, 1.5f, 1.4f);
        g.drawRoundedRectangle(c.x + r * 0.15f, c.y + r * 0.05f, r * 0.85f, r * 0.7f, 1.5f, 1.4f);
        g.drawLine(c.x - r * 0.15f, c.y - r * 0.35f, c.x + r * 0.15f, c.y + r * 0.4f, 1.4f);
        break;
    }
    case RailIcon::Patch: {
        // Modular patch graph icon: two source/process nodes wired into an output node
        g.drawRoundedRectangle(c.x - r * 0.92f, c.y - r * 0.78f, r * 0.76f, r * 0.56f, 1.4f, 1.35f);
        g.drawRoundedRectangle(c.x + r * 0.16f, c.y - r * 0.78f, r * 0.76f, r * 0.56f, 1.4f, 1.35f);
        g.drawRoundedRectangle(c.x - r * 0.38f, c.y + r * 0.22f, r * 0.76f, r * 0.56f, 1.4f, 1.35f);
        juce::Path cable;
        cable.startNewSubPath(c.x - r * 0.54f, c.y - r * 0.22f);
        cable.cubicTo(c.x - r * 0.54f, c.y + r * 0.08f, c.x - r * 0.12f, c.y - r * 0.02f, c.x - r * 0.12f, c.y + r * 0.22f);
        cable.startNewSubPath(c.x + r * 0.54f, c.y - r * 0.22f);
        cable.cubicTo(c.x + r * 0.54f, c.y + r * 0.08f, c.x + r * 0.12f, c.y - r * 0.02f, c.x + r * 0.12f, c.y + r * 0.22f);
        g.strokePath(cable, juce::PathStrokeType(1.3f));
        break;
    }
    case RailIcon::Datit: {
        juce::Path p;
        p.startNewSubPath(c.x - r * 0.35f, c.y - r * 0.55f);
        p.lineTo(c.x - r * 0.9f, c.y);
        p.lineTo(c.x - r * 0.35f, c.y + r * 0.55f);
        p.startNewSubPath(c.x + r * 0.35f, c.y - r * 0.55f);
        p.lineTo(c.x + r * 0.9f, c.y);
        p.lineTo(c.x + r * 0.35f, c.y + r * 0.55f);
        p.startNewSubPath(c.x + r * 0.15f, c.y - r * 0.7f);
        p.lineTo(c.x - r * 0.15f, c.y + r * 0.7f);
        g.strokePath(p, juce::PathStrokeType(1.5f));
        break;
    }
    case RailIcon::Scene: {
        g.drawRoundedRectangle(c.x - r, c.y - r * 0.85f, r * 2.0f, r * 1.7f, 2.0f, 1.4f);
        g.drawEllipse(c.x - r * 0.45f, c.y - r * 0.45f, r * 0.9f, r * 0.9f, 1.4f);
        break;
    }
    case RailIcon::Perform: {
        juce::Path p;
        p.addTriangle(c.x - r * 0.45f, c.y - r * 0.65f, c.x - r * 0.45f, c.y + r * 0.65f, c.x + r * 0.7f, c.y);
        g.fillPath(p);
        break;
    }
    case RailIcon::Export: {
        g.drawRoundedRectangle(c.x - r * 0.85f, c.y - r * 0.3f, r * 1.7f, r * 1.15f, 2.0f, 1.4f);
        g.drawLine(c.x, c.y + r * 0.25f, c.x, c.y - r * 0.85f, 1.6f);
        g.drawLine(c.x - r * 0.4f, c.y - r * 0.45f, c.x, c.y - r * 0.85f, 1.6f);
        g.drawLine(c.x + r * 0.4f, c.y - r * 0.45f, c.x, c.y - r * 0.85f, 1.6f);
        break;
    }
    case RailIcon::Settings: {
        g.drawEllipse(c.x - r * 0.45f, c.y - r * 0.45f, r * 0.9f, r * 0.9f, 1.5f);
        for (int i = 0; i < 6; ++i) {
            const float ang = static_cast<float>(i) * 1.0471975f;
            g.drawLine(c.x + std::cos(ang) * r * 0.55f, c.y + std::sin(ang) * r * 0.55f,
                       c.x + std::cos(ang) * r * 0.95f, c.y + std::sin(ang) * r * 0.95f, 1.6f);
        }
        break;
    }
    case RailIcon::Lab: {
        juce::Path p;
        p.startNewSubPath(c.x - r * 0.3f, c.y - r * 0.85f);
        p.lineTo(c.x + r * 0.3f, c.y - r * 0.85f);
        p.startNewSubPath(c.x - r * 0.2f, c.y - r * 0.85f);
        p.lineTo(c.x - r * 0.2f, c.y - r * 0.25f);
        p.lineTo(c.x - r * 0.8f, c.y + r * 0.8f);
        p.lineTo(c.x + r * 0.8f, c.y + r * 0.8f);
        p.lineTo(c.x + r * 0.2f, c.y - r * 0.25f);
        p.lineTo(c.x + r * 0.2f, c.y - r * 0.85f);
        g.strokePath(p, juce::PathStrokeType(1.4f));
        break;
    }
    case RailIcon::Modules: {
        const float hs = r * 0.44f;
        g.drawRoundedRectangle(c.x - r * 0.9f, c.y - r * 0.9f, hs * 1.75f, hs * 1.75f, 1.5f, 1.3f);
        g.drawRoundedRectangle(c.x + r * 0.1f, c.y - r * 0.9f, hs * 1.75f, hs * 1.75f, 1.5f, 1.3f);
        g.drawRoundedRectangle(c.x - r * 0.9f, c.y + r * 0.1f, hs * 1.75f, hs * 1.75f, 1.5f, 1.3f);
        g.drawRoundedRectangle(c.x + r * 0.1f, c.y + r * 0.1f, hs * 1.75f, hs * 1.75f, 1.5f, 1.3f);
        break;
    }
    case RailIcon::Assist: {
        juce::Path p;
        p.startNewSubPath(c.x, c.y - r * 0.9f);
        p.lineTo(c.x + r * 0.24f, c.y - r * 0.24f);
        p.lineTo(c.x + r * 0.9f, c.y);
        p.lineTo(c.x + r * 0.24f, c.y + r * 0.24f);
        p.lineTo(c.x, c.y + r * 0.9f);
        p.lineTo(c.x - r * 0.24f, c.y + r * 0.24f);
        p.lineTo(c.x - r * 0.9f, c.y);
        p.lineTo(c.x - r * 0.24f, c.y - r * 0.24f);
        p.closeSubPath();
        g.strokePath(p, juce::PathStrokeType(1.4f));
        break;
    }
    }
}

} // namespace plugit::editor
