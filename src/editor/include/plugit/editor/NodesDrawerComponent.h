#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "plugit/core/host/Vst3CatalogTypes.h"
#include "plugit/nodes/NodeRegistry.h"
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace plugit::editor {

// Left-rail Nodes Explorer with Signal-Flow pills (Audio|CV|MIDI|Data|Panel),
// clickable Category Pills, Fold-All Accordion sections, hover [MONO | STEREO]
// dual-topology spawn badges, drag-to-canvas insertion, and Row Size zoom (24..64px).
class NodesDrawerComponent final : public juce::Component,
                                   private juce::ListBoxModel {
public:
    enum class SignalFilter { All = 0, Audio = 1, CV = 2, Midi = 3, Data = 4, Panel = 5 };
    enum class QuickScope { All = 0, Favorites = 1, Recents = 2, Templates = 3 };

    explicit NodesDrawerComponent(const nodes::NodeRegistry& registry);
    void setPreferences(class StudioPreferences* prefs) { prefs_ = prefs; refilter(); }
    void setQuickScope(QuickScope qs);
    [[nodiscard]] QuickScope quickScope() const noexcept { return quickScope_; }

    void paint(juce::Graphics& g) override;
    void resized() override;
    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override;
    void focusSearch();
    void setCategoryFilter(const std::string& cat);
    void setSignalFilter(SignalFilter sf);
    void setAccordionMode(bool enabled);
    void setAllAccordionsFolded(bool folded);
    void setVst3Catalog(std::vector<core::host::ScannedVst3Plugin> plugins);

    [[nodiscard]] SignalFilter signalFilter() const noexcept { return signalFilter_; }
    [[nodiscard]] bool accordionMode() const noexcept { return accordionMode_; }
    [[nodiscard]] size_t filteredCount() const noexcept { return filtered_.size() + filteredVst3_.size(); }
    [[nodiscard]] size_t filteredVst3Count() const noexcept { return filteredVst3_.size(); }
    [[nodiscard]] juce::var dragDescriptionForRow(int row) const;
    [[nodiscard]] static bool supportsDualMonoStereo(const nodes::NodeMetadata& meta) noexcept;

    std::function<void(const std::string& typeId)> onSpawnNode;
    std::function<void(const std::string& typeId, bool stereo)> onSpawnNodeWithTopology;
    std::function<void(const std::string& typeId, const std::unordered_map<std::string, float>& params, uint32_t accentColor)> onSpawnNodeTemplate;
    std::function<void(const core::host::ScannedVst3Plugin& plugin)> onSpawnVst3Plugin;
    std::function<void(const std::string& typeId)> onOpenNodeHelp;

private:
    struct DisplayRow {
        bool isHeader = false;
        bool isVst3 = false;
        bool isTemplate = false;
        std::string headerTitle;
        int headerCount = 0;
        const nodes::NodeMetadata* meta = nullptr;
        size_t vst3Idx = 0;
        size_t tmplIdx = 0;
    };

    struct NodeSignalSummary {
        uint8_t mask = 0; // bit0=Audio, bit1=CV, bit2=Midi, bit3=Data, bit4=Panel
        int inPorts = 0;
        int outPorts = 0;
    };

    int getNumRows() override;
    void paintListBoxItem(int row, juce::Graphics& g, int w, int h, bool selected) override;
    void listBoxItemClicked(int row, const juce::MouseEvent& e) override;
    void listBoxItemDoubleClicked(int row, const juce::MouseEvent& e) override;
    void returnKeyPressed(int row) override;
    juce::var getDragSourceDescription(const juce::SparseSet<int>& rowsToDescribe) override;

    void refilter();
    void rebuildDisplayRows();
    void cacheSignalSummaries();
    [[nodiscard]] bool matchesSignalFilter(const nodes::NodeMetadata& meta) const noexcept;

    const nodes::NodeRegistry& registry_;
    class StudioPreferences* prefs_ = nullptr;
    std::string activeCategory_{"All"};
    SignalFilter signalFilter_ = SignalFilter::All;
    QuickScope quickScope_ = QuickScope::All;
    bool accordionMode_ = false;
    std::unordered_set<std::string> unfoldedCategories_;
    std::unordered_map<std::string, NodeSignalSummary> signalCache_;
    std::vector<const nodes::NodeMetadata*> filtered_;
    std::vector<core::host::ScannedVst3Plugin> vst3Catalog_;
    std::vector<core::host::ScannedVst3Plugin> filteredVst3_;
    std::vector<DisplayRow> displayRows_;

    juce::Label titleLabel_;
    juce::TextButton foldAllBtn_{"Group"};
    juce::TextEditor searchBox_;
    std::array<std::unique_ptr<juce::TextButton>, 4> quickScopePills_;
    std::array<std::unique_ptr<juce::TextButton>, 6> signalPills_;
    std::vector<std::unique_ptr<juce::TextButton>> categoryPills_;
    juce::ListBox listBox_;
    juce::Label sizeLbl_{"", "Size"};
    juce::Slider sizeSlider_;
};

} // namespace plugit::editor
