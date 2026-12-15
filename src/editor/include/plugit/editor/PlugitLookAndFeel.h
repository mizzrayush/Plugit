#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "plugit/editor/StudioTheme.h"

namespace plugit::editor {

namespace theme {
inline constexpr uint32_t kBgDeep         = 0xff070b0e;
inline constexpr uint32_t kBgCanvas       = 0xff090e13;
inline constexpr uint32_t kBgRail         = 0xff0c1219;
inline constexpr uint32_t kBgPanel        = 0xff0e151d;
inline constexpr uint32_t kBgCard         = 0xff121b25;
inline constexpr uint32_t kBgElevated     = 0xff16212d;
inline constexpr uint32_t kBorderSubtle   = 0xff1c2937;
inline constexpr uint32_t kBorderBright   = 0xff293b4f;
inline constexpr uint32_t kAccentCyan     = 0xff22d3ee;
inline constexpr uint32_t kAccentTeal     = 0xff0ea5e9;
inline constexpr uint32_t kAccentGreen    = 0xff10b981;
inline constexpr uint32_t kAccentAmber    = 0xfff59e0b;
inline constexpr uint32_t kAccentViolet   = 0xffa78bfa;
inline constexpr uint32_t kTextPrimary    = 0xffe6edf3;
inline constexpr uint32_t kTextSecondary  = 0xff8b9bb0;
inline constexpr uint32_t kTextMuted      = 0xff5a6b7e;

inline juce::Colour live(ThemeToken tok) noexcept { return StudioTheme::instance().colour(tok); }
} // namespace theme

class PlugitLookAndFeel final : public juce::LookAndFeel_V4 {
public:
    PlugitLookAndFeel();

    void syncFromTheme();

    void drawButtonBackground(
        juce::Graphics& g, juce::Button& button, const juce::Colour& backgroundColour,
        bool shouldDrawButtonAsHighlighted, bool shouldDrawButtonAsDown) override;

    void drawButtonText(
        juce::Graphics& g, juce::TextButton& button,
        bool shouldDrawButtonAsHighlighted, bool shouldDrawButtonAsDown) override;

    void drawComboBox(
        juce::Graphics& g, int width, int height, bool isButtonDown,
        int buttonX, int buttonY, int buttonW, int buttonH, juce::ComboBox& box) override;

    void drawPopupMenuBackground(juce::Graphics& g, int width, int height) override;

    void fillTextEditorBackground(juce::Graphics& g, int width, int height, juce::TextEditor& te) override;
    void drawTextEditorOutline(juce::Graphics& g, int width, int height, juce::TextEditor& te) override;

    void drawScrollbar(
        juce::Graphics& g, juce::ScrollBar& scrollbar, int x, int y, int width, int height,
        bool isScrollbarVertical, int thumbStartPosition, int thumbSize,
        bool isMouseOver, bool isMouseDown) override;

    void drawLinearSlider(
        juce::Graphics& g, int x, int y, int width, int height,
        float sliderPos, float minSliderPos, float maxSliderPos,
        juce::Slider::SliderStyle style, juce::Slider& slider) override;

    juce::Font getTextButtonFont(juce::TextButton&, int buttonHeight) override;
    juce::Font getComboBoxFont(juce::ComboBox&) override;
    juce::Font getLabelFont(juce::Label&) override;
    juce::Font getPopupMenuFont() override;

    enum class RailIcon {
        Files, Nodes, Modules, Lab, Assist, Patch, Datit, Scene, Perform, Export, Settings,
        Undo, Redo, Plus, Play, Stop, Audio, Check, Copy, Clear, Code, Split,
        Grid, Magnet, Fit, Layout, Frame, Map, Sparkle, Diff
    };
    static void drawVectorIcon(juce::Graphics& g, RailIcon icon, juce::Rectangle<float> bounds, juce::Colour col);
    static void paintSegmentedTrackFrame(juce::Graphics& g, juce::Rectangle<float> bounds, float radius = 7.0f);
};

} // namespace plugit::editor
