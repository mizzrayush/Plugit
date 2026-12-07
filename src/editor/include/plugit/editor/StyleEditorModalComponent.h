#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "plugit/editor/PlugitLookAndFeel.h"
#include "plugit/editor/ReferenceImageDecoder.h"
#include "plugit/editor/StudioPreferences.h"
#include "plugit/model/StyleProfile.h"
#include <functional>

namespace plugit::editor {

// Dedicated style.md + references/ Visual Inspector & Header/Prose Editor (6.75-6.77)
class StyleEditorModalComponent final : public juce::Component {
public:
    StyleEditorModalComponent(StudioPreferences& prefs, std::filesystem::path styleFolder);
    ~StyleEditorModalComponent() override = default;

    void loadFromProfile(const model::StyleProfile& prof);
    void applyBuiltinStarter(std::string_view exampleId);
    bool saveToDiskAndReload();

    [[nodiscard]] std::string buildStyleMarkdownText() const;
    [[nodiscard]] size_t currentRulesCharCount() const noexcept { return static_cast<size_t>(rulesEdit_.getText().length()); }
    [[nodiscard]] bool hasYamlFenceWarning() const noexcept;
    [[nodiscard]] const model::StyleProfile& loadedProfile() const noexcept { return profile_; }

    void paint(juce::Graphics& g) override;
    void resized() override;

    std::function<void(const model::StyleProfile&)> onSaved;
    std::function<void()> onDismiss;

private:
    void refreshLinterStatus();

    StudioPreferences& prefs_;
    std::filesystem::path styleFolder_;
    model::StyleProfile profile_{};

    juce::Label titleLbl_{"", "AI STYLE FOLDER — style.md & references/ EDITOR"};
    juce::Label folderLbl_;
    juce::TextButton darkStarterBtn_{"Dark studio"};
    juce::TextButton warmStarterBtn_{"Warm hardware"};
    juce::TextButton lightStarterBtn_{"Light and flat"};

    juce::Label bgLbl_{"", "background"}, platesLbl_{"", "plates"}, textLbl_{"", "text"},
                lightLbl_{"", "light"}, knobsLbl_{"", "knobs"}, fontLbl_{"", "font"},
                lookLbl_{"", "look"}, metersLbl_{"", "meters"};
    juce::TextEditor bgEdit_, platesEdit_, textEdit_, lightEdit_, knobsEdit_;
    juce::ComboBox fontCombo_, lookCombo_, metersCombo_;
    juce::ToggleButton woodToggle_{"Wood Cheeks"};

    juce::Label rulesHdrLbl_{"", "Prose Styling & Audio Guidance Rules (<= 6,000 chars; <!-- comments --> allowed)"};
    juce::Label charMeterLbl_;
    juce::TextEditor rulesEdit_;
    juce::Label refsTelemetryLbl_;

    juce::TextButton revealBtn_{"Reveal Folder"};
    juce::TextButton cancelBtn_{"Close"};
    juce::TextButton saveBtn_{"Save style.md & Reload"};
};

} // namespace plugit::editor
