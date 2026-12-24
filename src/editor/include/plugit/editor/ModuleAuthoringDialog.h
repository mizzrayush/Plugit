#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "plugit/editor/StudioPreferences.h"
#include "plugit/model/ModulePackager.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include <functional>
#include <string>

namespace plugit::editor {

/**
 * @brief Guided modal wizard for authoring reusable `.plugmod` packages from the active
 *        canvas selection (or current subgraph) with custom metadata, accent color & default preset.
 */
class ModuleAuthoringDialog final : public juce::Component {
public:
    ModuleAuthoringDialog(runtime::PlugitAudioProcessor& processor,
                          StudioPreferences& prefs,
                          uint64_t targetNodeId = 0);

    void paint(juce::Graphics& g) override;
    void resized() override;

    std::function<void(const std::filesystem::path& savedPath)> onModuleSaved;
    std::function<void()> onDismiss;

private:
    void saveAuthoredModule();

    runtime::PlugitAudioProcessor& processor_;
    StudioPreferences& prefs_;
    uint64_t targetNodeId_ = 0;

    juce::Label titleLbl_{"", "Author Reusable Module (.plugmod)"};
    juce::Label nameLbl_{"", "Name"};
    juce::TextEditor nameEdit_;
    juce::Label authorLbl_{"", "Author"};
    juce::TextEditor authorEdit_;
    juce::Label categoryLbl_{"", "Category"};
    juce::ComboBox categoryCombo_;
    juce::Label descLbl_{"", "Description"};
    juce::TextEditor descEdit_;
    juce::Label widthLbl_{"", "Rack HP"};
    juce::Slider widthSlider_;
    juce::ToggleButton includePresetToggle_{"Include current params as default preset"};
    juce::Label statusLbl_;
    juce::TextButton saveBtn_{"Save .plugmod"};
    juce::TextButton cancelBtn_{"Cancel"};
};

} // namespace plugit::editor
