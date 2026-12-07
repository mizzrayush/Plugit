#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "plugit/nodes/NodeRegistry.h"
#include <functional>
#include <string>
#include <vector>

namespace plugit::editor {

/**
 * @brief Searchable sibling node index panel inside NodeHelpWindow (F1 / '?' help browser).
 * Supports live keyword filtering, keyboard navigation, and direct drag-to-canvas ("plugit-node:").
 */
class NodeHelpIndexSidebar final : public juce::Component,
                                    private juce::ListBoxModel {
public:
    explicit NodeHelpIndexSidebar(const nodes::NodeRegistry& registry, const std::string& initialTypeId);

    void setSelectedTypeId(const std::string& typeId);
    void setSearchQuery(const juce::String& query);
    [[nodiscard]] int filteredCount() const noexcept { return static_cast<int>(filtered_.size()); }
    [[nodiscard]] std::string selectedTypeId() const;

    void paint(juce::Graphics& g) override;
    void resized() override;
    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override;

    std::function<void(const std::string& typeId)> onTypeSelected;

private:
    int getNumRows() override;
    void paintListBoxItem(int rowNumber, juce::Graphics& g, int width, int height, bool rowIsSelected) override;
    void listBoxItemClicked(int row, const juce::MouseEvent&) override;
    void selectedRowsChanged(int lastRowSelected) override;
    void listBoxItemDoubleClicked(int row, const juce::MouseEvent&) override;
    juce::var getDragSourceDescription(const juce::SparseSet<int>& rowsToDescribe) override;

    void refilter(const std::string& preferTypeId);

    const nodes::NodeRegistry& registry_;
    std::string activeTypeId_;
    std::vector<const nodes::NodeMetadata*> filtered_;
    juce::Label headerLbl_{"", "ALL NODES INDEX"};
    juce::TextEditor searchEdit_;
    juce::ListBox listBox_{"HelpNodesIndex", this};
};

} // namespace plugit::editor
