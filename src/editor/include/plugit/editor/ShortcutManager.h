#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include <string>
#include <unordered_map>
#include <vector>

namespace plugit::editor {

struct ShortcutCommandSpec {
    std::string id;
    std::string category;
    std::string label;
    std::string defaultBinding; // e.g. "ctrl + S", "ctrl + shift + G", "F"
    bool editModeOnly = true;
};

struct ShortcutLearnResult {
    bool changed = false;
    std::string movedFromCommandId;
    std::string movedFromLabel;
    std::string bindingText;
};

class ShortcutManager {
public:
    ShortcutManager();

    [[nodiscard]] const std::vector<ShortcutCommandSpec>& commands() const noexcept { return specs_; }
    [[nodiscard]] const ShortcutCommandSpec* findSpec(const std::string& commandId) const noexcept;

    void loadOverrides(const std::unordered_map<std::string, std::string>& customMap);
    [[nodiscard]] std::unordered_map<std::string, std::string> exportOverrides() const;

    // Empty string means cleared (still listed in UI, triggers nothing)
    [[nodiscard]] std::string bindingFor(const std::string& commandId) const;
    [[nodiscard]] juce::KeyPress keyPressFor(const std::string& commandId) const;

    // Assigns a captured KeyPress; transfers cleanly if another command owns it.
    ShortcutLearnResult assignBinding(const std::string& commandId, const juce::KeyPress& kp);
    ShortcutLearnResult assignBindingString(const std::string& commandId, const std::string& bindingStr);
    void clearBinding(const std::string& commandId);
    void resetAllToDefaults();

    // Resolves incoming KeyPress into a command ID (returns empty string if unmatched)
    [[nodiscard]] std::string resolveCommand(const juce::KeyPress& kp, bool isPerformMode) const;

    [[nodiscard]] static std::string formatKeyPress(const juce::KeyPress& kp);
    [[nodiscard]] static juce::KeyPress parseBinding(const std::string& text);
    [[nodiscard]] static bool keyPressMatches(const juce::KeyPress& a, const juce::KeyPress& b);

private:
    std::vector<ShortcutCommandSpec> specs_;
    std::unordered_map<std::string, std::string> activeBindings_;
};

} // namespace plugit::editor
