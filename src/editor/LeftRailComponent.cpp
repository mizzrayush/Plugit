#include "plugit/editor/LeftRailComponent.h"
#include <algorithm>

namespace plugit::editor {

namespace {

class LeftRailAccessibilityHandler final : public juce::AccessibilityHandler {
public:
    explicit LeftRailAccessibilityHandler(LeftRailComponent& rail)
        : juce::AccessibilityHandler(
              rail,
              juce::AccessibilityRole::list,
              juce::AccessibilityActions().addAction(
                  juce::AccessibilityActionType::press,
                  [&rail]() { rail.activateItemById(rail.focusedItemId(), false); }))
        , rail_(rail)
    {}

    juce::String getTitle() const override
    {
        return "Plugit Workspace Left Rail";
    }

    juce::String getDescription() const override
    {
        const char* activeName = "None";
        switch (rail_.activeDrawer()) {
        case LeftRailComponent::ToolTab::Files: activeName = "Files"; break;
        case LeftRailComponent::ToolTab::Nodes: activeName = "Nodes"; break;
        case LeftRailComponent::ToolTab::Modules: activeName = "Modules"; break;
        case LeftRailComponent::ToolTab::Lab: activeName = "Lab"; break;
        case LeftRailComponent::ToolTab::Assist: activeName = "Assist"; break;
        case LeftRailComponent::ToolTab::None: break;
        }
        return juce::String("Active Drawer: ") + activeName + ", Focused Item ID: " + juce::String(rail_.focusedItemId());
    }

private:
    LeftRailComponent& rail_;
};

} // namespace

LeftRailComponent::LeftRailComponent()
{
    setWantsKeyboardFocus(true);
    setFocusContainerType(FocusContainerType::none);
    items_ = {
        {"Files",    PlugitLookAndFeel::RailIcon::Files,    {}, 0},
        {"Nodes",    PlugitLookAndFeel::RailIcon::Nodes,    {}, 1},
        {"Modules",  PlugitLookAndFeel::RailIcon::Modules,  {}, 2},
        {"Lab",      PlugitLookAndFeel::RailIcon::Lab,      {}, 3},
        {"Assist",   PlugitLookAndFeel::RailIcon::Assist,   {}, 4},
        {"Patch",    PlugitLookAndFeel::RailIcon::Patch,    {}, 10},
        {"Datit",    PlugitLookAndFeel::RailIcon::Datit,    {}, 5},
        {"Scene",    PlugitLookAndFeel::RailIcon::Scene,    {}, 6},
        {"Perform",  PlugitLookAndFeel::RailIcon::Perform,  {}, 7},
        {"Export",   PlugitLookAndFeel::RailIcon::Export,   {}, 8},
        {"Settings", PlugitLookAndFeel::RailIcon::Settings, {}, 9},
    };
}

LeftRailComponent::ToolTab LeftRailComponent::tabForItemId(int id) noexcept
{
    switch (id) {
    case 0: return ToolTab::Files;
    case 1: return ToolTab::Nodes;
    case 2: return ToolTab::Modules;
    case 3: return ToolTab::Lab;
    case 4: return ToolTab::Assist;
    default: return ToolTab::None;
    }
}

int LeftRailComponent::indexForItemId(int id) const noexcept
{
    for (int i = 0; i < static_cast<int>(items_.size()); ++i) {
        if (items_[static_cast<size_t>(i)].id == id)
            return i;
    }
    return 0;
}

void LeftRailComponent::setActiveDrawer(ToolTab tab)
{
    if (tab != ToolTab::None)
        rememberedDrawer_ = tab;
    activeDrawer_ = tab;
    repaint();
    if (auto* handler = getAccessibilityHandler())
        handler->notifyAccessibilityEvent(juce::AccessibilityEvent::valueChanged);
}

void LeftRailComponent::setRememberedDrawer(ToolTab tab)
{
    if (tab != ToolTab::None) {
        rememberedDrawer_ = tab;
        repaint();
    }
}

void LeftRailComponent::toggleOrRestoreDrawer()
{
    if (activeDrawer_ != ToolTab::None) {
        rememberedDrawer_ = activeDrawer_;
        activeDrawer_ = ToolTab::None;
    } else {
        activeDrawer_ = (rememberedDrawer_ != ToolTab::None) ? rememberedDrawer_ : ToolTab::Nodes;
    }
    if (onDrawerToggled)
        onDrawerToggled(activeDrawer_);
    repaint();
}

void LeftRailComponent::paint(juce::Graphics& g)
{
    g.fillAll(theme::live(ThemeToken::Chrome));
    g.setColour(theme::live(ThemeToken::Borders));
    g.drawLine(static_cast<float>(getWidth()) - 0.5f, 0.0f, static_cast<float>(getWidth()) - 0.5f, static_cast<float>(getHeight()), 1.0f);

    // Subtle hairline between Drawers (0..4) and Mode toggles (Patch, Datit, Scene, Perform)
    if (items_.size() >= 6) {
        const float midSepY = static_cast<float>(items_[4].bounds.getBottom() + items_[5].bounds.getY()) * 0.5f;
        g.setColour(theme::live(ThemeToken::Borders).withAlpha(0.55f));
        g.drawHorizontalLine(static_cast<int>(midSepY), 8.0f, static_cast<float>(getWidth()) - 8.0f);
    }

    // MNodes-style bottom separator line above Utility group (Export/Settings) and directly above Settings
    if (items_.size() >= 2) {
        const size_t n = items_.size();
        const float utilSepY = static_cast<float>(items_[n - 2].bounds.getY()) - 4.0f;
        g.setColour(theme::live(ThemeToken::Borders).withAlpha(0.70f));
        g.drawHorizontalLine(static_cast<int>(utilSepY), 7.0f, static_cast<float>(getWidth()) - 7.0f);
        const float settingsSepY = static_cast<float>(items_[n - 2].bounds.getBottom() + items_[n - 1].bounds.getY()) * 0.5f;
        g.setColour(theme::live(ThemeToken::Borders).withAlpha(0.50f));
        g.drawHorizontalLine(static_cast<int>(settingsSepY), 10.0f, static_cast<float>(getWidth()) - 10.0f);
    }

    const bool hasFocus = hasKeyboardFocus(true);

    for (const auto& item : items_) {
        const ToolTab itemTab = tabForItemId(item.id);
        const bool isHover = (item.id == hoveredId_);
        const bool isActiveDrawer = (itemTab != ToolTab::None && activeDrawer_ == itemTab);
        const bool isRememberedDrawer = (itemTab != ToolTab::None && activeDrawer_ == ToolTab::None && rememberedDrawer_ == itemTab);
        const bool isActiveWorkspace = (item.id == 10 && workspaceMode_ == 0)
                                    || (item.id == 5 && workspaceMode_ == 3)
                                    || (item.id == 6 && workspaceMode_ == 1)
                                    || (item.id == 7 && workspaceMode_ == 2);
        const bool isActive = isActiveDrawer || isActiveWorkspace;
        const bool isFocused = (hasFocus && focusedId_ == item.id);

        const auto r = item.bounds.toFloat().reduced(4.0f, 1.5f);
        if (isActive) {
            const auto accent = theme::live(ThemeToken::MainAccent);
            const auto base = theme::live(ThemeToken::Hover);
            g.setGradientFill(juce::ColourGradient::vertical(
                accent.withAlpha(0.22f).overlaidWith(base), r.getY(),
                accent.withAlpha(0.10f).overlaidWith(base), r.getBottom()));
            g.fillRoundedRectangle(r, 7.0f);
            g.setColour(juce::Colours::white.withAlpha(0.08f));
            g.drawHorizontalLine(static_cast<int>(r.getY() + 1.0f), r.getX() + 4.0f, r.getRight() - 4.0f);
            g.setColour(accent.withAlpha(0.58f));
            g.drawRoundedRectangle(r, 7.0f, 1.0f);
            g.setColour(accent);
            g.fillRoundedRectangle(1.0f, r.getY() + 4.0f, 2.8f, r.getHeight() - 8.0f, 1.4f);
        } else if (isRememberedDrawer) {
            g.setColour(theme::live(ThemeToken::MainAccent).withAlpha(0.08f));
            g.fillRoundedRectangle(r, 7.0f);
            g.setColour(theme::live(ThemeToken::MainAccent).withAlpha(0.70f));
            g.drawRoundedRectangle(r, 7.0f, 1.15f);
            g.drawRoundedRectangle(1.0f, r.getY() + 6.0f, 2.2f, r.getHeight() - 12.0f, 1.0f, 1.0f);
        } else if (isHover) {
            g.setColour(theme::live(ThemeToken::NodeBody).withAlpha(0.85f));
            g.fillRoundedRectangle(r, 7.0f);
        }

        if (isFocused) {
            g.setColour(theme::live(ThemeToken::MainAccent).brighter(0.35f));
            g.drawRoundedRectangle(r.expanded(1.0f), 7.0f, 1.5f);
        }

        const auto iconCol = (item.id == 8)
            ? theme::live(ThemeToken::WireCv)
            : (isActive ? theme::live(ThemeToken::MainAccent)
                        : (isRememberedDrawer ? theme::live(ThemeToken::MainAccent).withAlpha(0.85f)
                                              : theme::live(ThemeToken::SecondaryText)));

        PlugitLookAndFeel::drawVectorIcon(g, item.icon, r.withTrimmedBottom(12.0f).reduced(8.0f, 3.0f), iconCol);

        g.setColour((isActive || isRememberedDrawer) ? theme::live(ThemeToken::InterfaceText)
                                                     : theme::live(ThemeToken::SecondaryText));
        g.setFont(9.5f);
        g.drawText(item.label, item.bounds.withTop(item.bounds.getBottom() - 14), juce::Justification::centred);
    }
}

void LeftRailComponent::resized()
{
    const int w = getWidth();
    const int availH = std::max(320, getHeight());
    const int cellH = std::clamp((availH - 40) / 11, 28, 40);
    const int pitch = cellH + 2;

    int topY = 6;
    for (auto& item : items_) {
        if (item.id != 8 && item.id != 9) {
            item.bounds = {0, topY, w, cellH};
            topY += pitch + (item.id == 4 ? 7 : 0);
        }
    }
    int botY = availH - 6;
    for (int idx = static_cast<int>(items_.size()) - 1; idx >= 0; --idx) {
        const int id = items_[static_cast<size_t>(idx)].id;
        if (id == 8 || id == 9) {
            botY -= cellH;
            items_[static_cast<size_t>(idx)].bounds = {0, botY, w, cellH};
            botY -= (id == 9 ? 6 : 2);
        }
    }
}

void LeftRailComponent::mouseMove(const juce::MouseEvent& e)
{
    int nextHover = -1;
    for (const auto& item : items_) {
        if (item.bounds.contains(e.position.toInt())) {
            nextHover = item.id;
            break;
        }
    }
    if (nextHover != hoveredId_) {
        hoveredId_ = nextHover;
        repaint();
    }
}

void LeftRailComponent::mouseExit(const juce::MouseEvent&)
{
    if (hoveredId_ != -1) {
        hoveredId_ = -1;
        repaint();
    }
}

void LeftRailComponent::activateItemById(int itemId, bool secondaryAction)
{
    focusedId_ = itemId;
    const ToolTab tab = tabForItemId(itemId);
    if (tab != ToolTab::None) {
        if (itemId == 2 && secondaryAction && onOpenModules) {
            onOpenModules();
            return;
        }
        rememberedDrawer_ = tab;
        const ToolTab next = (activeDrawer_ == tab) ? ToolTab::None : tab;
        setActiveDrawer(next);
        if (onDrawerToggled) {
            onDrawerToggled(next);
        } else if (itemId == 2 && onOpenModules) {
            onOpenModules();
        }
        return;
    }

    if (itemId == 10 && onSwitchPatch) onSwitchPatch();
    else if (itemId == 5 && onSwitchDatit) onSwitchDatit();
    else if (itemId == 6 && onSwitchScene) onSwitchScene();
    else if (itemId == 7 && onSwitchPerform) onSwitchPerform();
    else if (itemId == 8 && onOpenExport) onOpenExport();
    else if (itemId == 9 && onOpenSettings) onOpenSettings();
}

void LeftRailComponent::mouseDown(const juce::MouseEvent& e)
{
    for (const auto& item : items_) {
        if (!item.bounds.contains(e.position.toInt()))
            continue;
        activateItemById(item.id, e.mods.isPopupMenu());
        return;
    }
}

bool LeftRailComponent::keyPressed(const juce::KeyPress& key)
{
    if (items_.empty())
        return false;

    const int curIdx = indexForItemId(focusedId_);
    if (key == juce::KeyPress::downKey || key == juce::KeyPress::rightKey) {
        const int nextIdx = (curIdx + 1) % static_cast<int>(items_.size());
        focusedId_ = items_[static_cast<size_t>(nextIdx)].id;
        repaint();
        return true;
    }
    if (key == juce::KeyPress::upKey || key == juce::KeyPress::leftKey) {
        const int prevIdx = (curIdx - 1 + static_cast<int>(items_.size())) % static_cast<int>(items_.size());
        focusedId_ = items_[static_cast<size_t>(prevIdx)].id;
        repaint();
        return true;
    }
    if (key == juce::KeyPress::homeKey) {
        focusedId_ = items_.front().id;
        repaint();
        return true;
    }
    if (key == juce::KeyPress::endKey) {
        focusedId_ = items_.back().id;
        repaint();
        return true;
    }
    if (key == juce::KeyPress::returnKey || key == juce::KeyPress::spaceKey) {
        activateItemById(focusedId_, false);
        return true;
    }
    return false;
}

void LeftRailComponent::focusGained(FocusChangeType)
{
    repaint();
}

void LeftRailComponent::focusLost(FocusChangeType)
{
    repaint();
}

std::unique_ptr<juce::AccessibilityHandler> LeftRailComponent::createAccessibilityHandler()
{
    return std::make_unique<LeftRailAccessibilityHandler>(*this);
}

} // namespace plugit::editor
