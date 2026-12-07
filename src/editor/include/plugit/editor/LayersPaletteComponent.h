#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "plugit/editor/StudioPreferences.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include <functional>
#include <unordered_set>
#include <vector>

namespace plugit::editor {

/**
 * @brief Figma/MNodes-grade Hierarchical Front Panel Layers Palette (5.29):
 * Drag-and-drop Z-reordering & reparenting, Group (Ctrl+G) & Ungroup (Ctrl+Shift+G),
 * Multi-select, Bring to Front / Send to Back, Search Filter, Minimize (_), Eye & Lock cascade.
 */
class LayersPaletteComponent final : public juce::Component,
                                     public juce::DragAndDropTarget {
public:
    explicit LayersPaletteComponent(runtime::PlugitAudioProcessor& processor, StudioPreferences* prefs = nullptr);
    ~LayersPaletteComponent() override;

    void refreshList();
    void setSelectedWidgetId(uint64_t wid);
    [[nodiscard]] bool isMinimized() const noexcept { return minimized_; }

    void paint(juce::Graphics& g) override;
    void resized() override;
    bool keyPressed(const juce::KeyPress& key) override;

    // Drag-and-drop Z-reordering & group reparenting
    bool isInterestedInDragSource(const SourceDetails& details) override;
    void itemDragMove(const SourceDetails& details) override;
    void itemDragExit(const SourceDetails& details) override;
    void itemDropped(const SourceDetails& details) override;

    std::function<void(uint64_t widgetId)> onSelectWidget;
    std::function<void(const std::vector<uint64_t>& widgetIds)> onMultiSelectWidgets;
    std::function<void()> onSceneMutated;
    std::function<void()> onMinimizeToggled;

private:
    struct LayerRow {
        bool isGroup = false;
        uint64_t id = 0;
        int depth = 0;
        bool visible = true;
        bool locked = false;
        bool collapsed = false;
        juce::String title;
    };

    class ListModel;
    void showRowContextMenu(int rowIndex);
    void groupSelectedRows();
    void ungroupSelectedRow();
    void moveSelectedSibling(int delta);
    void renameSelectedRow();

    runtime::PlugitAudioProcessor& processor_;
    StudioPreferences* prefs_ = nullptr;
    uint64_t selectedWidgetId_ = 0;
    bool minimized_ = false;
    int dropHighlightRow_ = -1;
    std::unordered_set<uint64_t> collapsedGroups_;
    std::vector<LayerRow> rows_;

    juce::Label titleLbl_{"", "Layers"};
    juce::TextButton groupBtn_{"+Grp"};
    juce::TextButton ungroupBtn_{"-Grp"};
    juce::TextButton renameBtn_{"Ren"};
    juce::TextButton minBtn_{"_"};
    juce::TextEditor searchBox_;
    juce::Slider rowHeightSlider_;
    juce::ListBox listBox_;
    std::unique_ptr<ListModel> model_;
};

} // namespace plugit::editor
