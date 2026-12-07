#include "plugit/editor/StudioAccessibility.h"
#include "plugit/editor/PlugitLookAndFeel.h"

namespace plugit::editor {

void StudioAccessibility::paintFocusRing(
    juce::Graphics& g,
    juce::Rectangle<float> bounds,
    float cornerRadius,
    const juce::Component& comp)
{
    if (!comp.hasKeyboardFocus(false) && !comp.hasKeyboardFocus(true))
        return;

    const auto accent = theme::live(ThemeToken::MainAccent);
    g.setColour(accent.withAlpha(0.28f));
    g.drawRoundedRectangle(bounds.expanded(1.5f), cornerRadius + 1.5f, 2.2f);
    g.setColour(accent.brighter(0.35f));
    g.drawRoundedRectangle(bounds.expanded(0.4f), cornerRadius + 0.4f, 1.35f);
}

void StudioAccessibility::announce(
    juce::Component& source,
    const juce::String& message,
    bool announcementsEnabled)
{
    if (!announcementsEnabled || message.isEmpty())
        return;
    if (source.isShowing()) {
        juce::AccessibilityHandler::postAnnouncement(
            message, juce::AccessibilityHandler::AnnouncementPriority::medium);
    }
    if (auto* handler = source.getAccessibilityHandler())
        handler->notifyAccessibilityEvent(juce::AccessibilityEvent::valueChanged);
}

void StudioAccessibility::configureControlMetadata(
    juce::Component& comp,
    const juce::String& title,
    const juce::String& description,
    bool wantsKbdFocus)
{
    if (title.isNotEmpty())
        comp.setTitle(title);
    if (description.isNotEmpty())
        comp.setDescription(description);
    if (wantsKbdFocus)
        comp.setWantsKeyboardFocus(true);
}

void StudioAccessibility::configureSlider(
    juce::Slider& slider,
    const juce::String& title,
    const juce::String& unit)
{
    configureControlMetadata(
        slider, title,
        unit.isNotEmpty() ? (title + " (" + unit + ")") : title,
        true);
}

void StudioAccessibility::configureButton(
    juce::Button& button,
    const juce::String& title,
    const juce::String& description)
{
    configureControlMetadata(
        button,
        title.isNotEmpty() ? title : button.getButtonText(),
        description,
        true);
}

void StudioAccessibility::configureCombo(
    juce::ComboBox& combo,
    const juce::String& title)
{
    configureControlMetadata(combo, title, title + " selector", true);
}

size_t StudioAccessibility::auditFocusableControls(
    const juce::Component& root,
    std::vector<std::string>* outFindings)
{
    size_t count = 0;
    for (int i = 0; i < root.getNumChildComponents(); ++i) {
        if (const auto* child = root.getChildComponent(i)) {
            if (!child->isVisible())
                continue;
            if (child->getWantsKeyboardFocus()) {
                ++count;
                if (outFindings != nullptr && child->getTitle().isEmpty() && child->getName().isEmpty()) {
                    const auto* btn = dynamic_cast<const juce::Button*>(child);
                    if (!btn || btn->getButtonText().isEmpty())
                        outFindings->push_back("Unnamed focusable control");
                }
            }
            count += auditFocusableControls(*child, outFindings);
        }
    }
    return count;
}

} // namespace plugit::editor
