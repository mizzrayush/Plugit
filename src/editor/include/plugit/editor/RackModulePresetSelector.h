#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "plugit/model/FactoryModuleLibrary6B.h"
#include "plugit/model/ModulePackager.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace plugit::editor {

// Commercial Rack Module & .plugmprst Preset Selector Panel (Phase 6B)
class RackModulePresetSelector final : public juce::Component {
public:
    explicit RackModulePresetSelector(
        runtime::PlugitAudioProcessor& processor,
        std::filesystem::path libraryRoot = {});
    ~RackModulePresetSelector() override = default;

    void setLibraryRoot(std::filesystem::path root);
    void setCategoryFilter(std::string category);
    void setSearchText(std::string query);
    void refreshModulesAndPresets();

    bool saveActiveNodeAsModulePreset(uint64_t nodeId, const std::string& presetName, std::string* errOut = nullptr);
    bool loadPresetPathToNode(uint64_t nodeId, const std::filesystem::path& presetFile, std::string* errOut = nullptr);

    [[nodiscard]] const std::vector<model::FactoryModuleSpec>& filteredSpecs() const noexcept { return filteredSpecs_; }
    [[nodiscard]] const std::vector<std::filesystem::path>& visiblePresets() const noexcept { return visiblePresets_; }

    void paint(juce::Graphics& g) override;
    void resized() override;
    void mouseUp(const juce::MouseEvent& e) override;

    std::function<void(const std::string& specId)> onInsertFactoryModule;
    std::function<void(const std::filesystem::path& presetPath)> onLoadModulePreset;

private:
    struct CardRect {
        model::FactoryModuleSpec spec;
        juce::Rectangle<int> bounds;
    };

    void rebuildFilteredList();
    void scanPresetsForSelection();

    runtime::PlugitAudioProcessor& processor_;
    std::filesystem::path libraryRoot_;
    std::string categoryFilter_{"All"};
    std::string searchQuery_;
    std::string selectedSpecId_;
    std::vector<model::FactoryModuleSpec> filteredSpecs_;
    std::vector<CardRect> cards_;
    std::vector<std::filesystem::path> visiblePresets_;

    juce::Label titleLbl_{"", "FACTORY RACK MODULES (30) & .PLUGMPRST PRESETS"};
    juce::TextEditor searchBox_;
    juce::ComboBox categoryBox_;
    juce::TextButton insertBtn_{"Insert Module"};
    juce::TextButton refreshBtn_{"Refresh"};
    juce::Label statusLbl_{"", ""};
};

} // namespace plugit::editor
