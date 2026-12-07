#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include <string>
#include <vector>

namespace plugit::editor {

/**
 * @brief Commercial Accessibility & Focus Infrastructure (Phase 6D).
 * Provides unified keyboard focus rings, JUCE screen-reader metadata wiring,
 * polite live announcements, and automated focus/title verification.
 */
class StudioAccessibility {
public:
    static void paintFocusRing(
        juce::Graphics& g,
        juce::Rectangle<float> bounds,
        float cornerRadius,
        const juce::Component& comp);

    static void announce(
        juce::Component& source,
        const juce::String& message,
        bool announcementsEnabled = true);

    static void configureControlMetadata(
        juce::Component& comp,
        const juce::String& title,
        const juce::String& description = {},
        bool wantsKbdFocus = true);

    static void configureSlider(
        juce::Slider& slider,
        const juce::String& title,
        const juce::String& unit = {});

    static void configureButton(
        juce::Button& button,
        const juce::String& title,
        const juce::String& description = {});

    static void configureCombo(
        juce::ComboBox& combo,
        const juce::String& title);

    [[nodiscard]] static size_t auditFocusableControls(
        const juce::Component& root,
        std::vector<std::string>* outFindings = nullptr);
};

} // namespace plugit::editor
