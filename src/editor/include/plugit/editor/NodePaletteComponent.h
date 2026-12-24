#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "plugit/core/host/Vst3CatalogTypes.h"
#include "plugit/nodes/NodeRegistry.h"
#include <functional>
#include <string>
#include <vector>

namespace plugit::editor {

// Cursor-anchored quick node palette with [Nodes | Modules | VST3] switches,
// clickable category pills, and synthesizer jargon synonym lookup (5.15).
class NodePaletteComponent : public juce::Component,
                             private juce::ListBoxModel {
public:
    enum class SourceMode { Nodes = 0, Modules = 1, Vst3 = 2 };

    struct PaletteModuleEntry {
        std::string id;
        std::string name;
        std::string category;
        std::string filePath;
        bool isFactory = false;
        std::string tags;
    };

    explicit NodePaletteComponent(const nodes::NodeRegistry& registry);

    void paint(juce::Graphics& g) override;
    void resized() override;
    void focusSearch();
    void setSourceMode(SourceMode mode);
    void setSearchText(const juce::String& q);
    void setCategoryFilter(const std::string& cat);
    void setCompatiblePortFilter(core::SignalType sigType, bool requireInputPort);
    void clearCompatiblePortFilter();
    void setVst3Catalog(std::vector<core::host::ScannedVst3Plugin> plugins);
    void setModuleCatalog(std::vector<PaletteModuleEntry> modules);

    [[nodiscard]] size_t filteredCount() const noexcept
    {
        if (mode_ == SourceMode::Vst3 && !filteredVst3_.empty()) return filteredVst3_.size();
        if (mode_ == SourceMode::Modules) return filteredModules_.size() + filtered_.size();
        return filtered_.size();
    }
    [[nodiscard]] std::string firstFilteredTypeId() const;
    [[nodiscard]] static bool matchesQueryOrSynonym(const nodes::NodeMetadata& meta, const std::string& lowerQuery);

    std::function<void(const std::string& typeId)> onNodeChosen;
    std::function<void(const PaletteModuleEntry& mod)> onModuleChosen;
    std::function<void(const core::host::ScannedVst3Plugin& plugin)> onVst3PluginChosen;
    std::function<void()> onDismiss;

private:
    int getNumRows() override;
    void paintListBoxItem(int rowNumber, juce::Graphics& g, int width, int height, bool rowIsSelected) override;
    void listBoxItemClicked(int row, const juce::MouseEvent&) override;
    void returnKeyPressed(int lastRowSelected) override;

    void refilter();
    void commitSelected();

    const nodes::NodeRegistry& registry_;
    SourceMode mode_ = SourceMode::Nodes;
    std::string activeCategory_{"All"};
    bool hasCompatFilter_ = false;
    core::SignalType compatSignalType_ = core::SignalType::Audio;
    bool compatRequireInput_ = true;
    std::vector<const nodes::NodeMetadata*> filtered_;
    std::vector<PaletteModuleEntry> moduleCatalog_;
    std::vector<PaletteModuleEntry> filteredModules_;
    std::vector<core::host::ScannedVst3Plugin> vst3Catalog_;
    std::vector<core::host::ScannedVst3Plugin> filteredVst3_;

    juce::TextButton tabNodesBtn_{"Nodes"};
    juce::TextButton tabModulesBtn_{"Modules"};
    juce::TextButton tabVst3Btn_{"VST3"};
    juce::TextEditor searchBox_;
    std::vector<std::unique_ptr<juce::TextButton>> categoryPills_;
    juce::ListBox listBox_;
};

} // namespace plugit::editor
