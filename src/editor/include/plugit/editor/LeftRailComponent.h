#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "plugit/editor/PlugitLookAndFeel.h"
#include <functional>

namespace plugit::editor {

class LeftRailComponent final : public juce::Component {
public:
    enum class ToolTab { None, Files, Nodes, Modules, Lab, Assist };

    LeftRailComponent();
    ~LeftRailComponent() override = default;

    void paint(juce::Graphics& g) override;
    void resized() override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseMove(const juce::MouseEvent& e) override;
    void mouseExit(const juce::MouseEvent& e) override;
    bool keyPressed(const juce::KeyPress& key) override;
    void focusGained(FocusChangeType cause) override;
    void focusLost(FocusChangeType cause) override;
    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override;

    void setActiveDrawer(ToolTab tab);
    void setRememberedDrawer(ToolTab tab);
    void toggleOrRestoreDrawer();
    void setActiveWorkspace(int modeIndex) { workspaceMode_ = modeIndex; repaint(); }
    [[nodiscard]] ToolTab activeDrawer() const noexcept { return activeDrawer_; }
    [[nodiscard]] ToolTab rememberedDrawer() const noexcept { return rememberedDrawer_; }
    [[nodiscard]] int focusedItemId() const noexcept { return focusedId_; }
    void activateItemById(int itemId, bool secondaryAction = false);

    std::function<void(ToolTab tab)> onDrawerToggled;
    std::function<void()> onOpenModules;
    std::function<void()> onSwitchPatch;
    std::function<void()> onSwitchDatit;
    std::function<void()> onSwitchScene;
    std::function<void()> onSwitchPerform;
    std::function<void()> onOpenExport;
    std::function<void()> onOpenSettings;

private:
    struct Item {
        juce::String label;
        PlugitLookAndFeel::RailIcon icon;
        juce::Rectangle<int> bounds;
        int id = 0; // 0=Files, 1=Nodes, 2=Modules, 3=Lab, 4=Assist, 10=Patch, 5=Datit, 6=Scene, 7=Perform, 8=Export, 9=Settings
    };

    [[nodiscard]] static ToolTab tabForItemId(int id) noexcept;
    [[nodiscard]] int indexForItemId(int id) const noexcept;

    std::vector<Item> items_;
    ToolTab activeDrawer_ = ToolTab::None;
    ToolTab rememberedDrawer_ = ToolTab::Nodes;
    int workspaceMode_ = 0;
    int hoveredId_ = -1;
    int focusedId_ = 0;
};

} // namespace plugit::editor
