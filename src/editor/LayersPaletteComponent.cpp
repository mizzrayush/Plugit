#include "plugit/editor/LayersPaletteComponent.h"
#include "plugit/editor/PlugitLookAndFeel.h"
#include <algorithm>

namespace plugit::editor {

class LayersPaletteComponent::ListModel final : public juce::ListBoxModel {
public:
    explicit ListModel(LayersPaletteComponent& owner) : owner_(owner) {}

    int getNumRows() override { return static_cast<int>(owner_.rows_.size()); }

    void paintListBoxItem(int row, juce::Graphics& g, int width, int height, bool rowIsSelected) override
    {
        if (row < 0 || row >= static_cast<int>(owner_.rows_.size())) return;
        const auto& r = owner_.rows_[static_cast<size_t>(row)];
        const bool active = rowIsSelected || (!r.isGroup && r.id == owner_.selectedWidgetId_);

        g.fillAll(active ? theme::live(ThemeToken::Hover) : theme::live(ThemeToken::Surfaces));
        if (row == owner_.dropHighlightRow_) {
            g.setColour(theme::live(ThemeToken::MainAccent));
            g.drawRect(1, 0, width - 2, height, 2);
        }

        const int indent = 8 + r.depth * 14;
        g.setColour(r.isGroup ? theme::live(ThemeToken::MainAccent) : theme::live(ThemeToken::InterfaceText));
        g.setFont(juce::FontOptions(11.5f, r.isGroup ? juce::Font::bold : juce::Font::plain));
        const juce::String prefix = r.isGroup ? (r.collapsed ? "> " : "v ") : "  ";
        g.drawText(prefix + r.title, indent, 0, std::max(30, width - indent - 54), height, juce::Justification::centredLeft, true);

        const juce::Rectangle<int> eyeRect(width - 48, 2, 22, height - 4);
        const juce::Rectangle<int> lockRect(width - 24, 2, 22, height - 4);
        g.setColour(r.visible ? theme::live(ThemeToken::MainAccent) : theme::live(ThemeToken::SecondaryText));
        g.drawText(r.visible ? "Eye" : "-", eyeRect, juce::Justification::centred);
        g.setColour(r.locked ? juce::Colour(0xfffbbf24u) : theme::live(ThemeToken::SecondaryText));
        g.drawText(r.locked ? "Lck" : ".", lockRect, juce::Justification::centred);
    }

    void listBoxItemClicked(int row, const juce::MouseEvent& e) override
    {
        if (row < 0 || row >= static_cast<int>(owner_.rows_.size())) return;
        const auto r = owner_.rows_[static_cast<size_t>(row)];

        if (e.mods.isRightButtonDown()) {
            owner_.listBox_.selectRow(row);
            owner_.showRowContextMenu(row);
            return;
        }

        const int w = owner_.listBox_.getWidth();
        const int indent = 8 + r.depth * 14;
        if (r.isGroup && e.x >= indent && e.x <= indent + 16) {
            if (owner_.collapsedGroups_.contains(r.id)) owner_.collapsedGroups_.erase(r.id);
            else owner_.collapsedGroups_.insert(r.id);
            owner_.refreshList();
            return;
        }

        if (e.x >= w - 50 && e.x < w - 25) {
            {
                std::lock_guard<std::mutex> lock(owner_.processor_.modelMutex());
                auto& doc = owner_.processor_.patchDocument();
                doc.commitHistoryCheckpoint("Toggle Layer Visibility");
                if (r.isGroup) { if (auto* grp = doc.scene().findLayerGroup(r.id)) grp->visible = !grp->visible; }
                else { if (auto* wg = doc.scene().findWidget(r.id)) wg->visible = !wg->visible; }
            }
            owner_.refreshList();
            if (owner_.onSceneMutated) owner_.onSceneMutated();
        } else if (e.x >= w - 25) {
            {
                std::lock_guard<std::mutex> lock(owner_.processor_.modelMutex());
                auto& doc = owner_.processor_.patchDocument();
                doc.commitHistoryCheckpoint("Toggle Layer Lock");
                if (r.isGroup) { if (auto* grp = doc.scene().findLayerGroup(r.id)) grp->locked = !grp->locked; }
                else { if (auto* wg = doc.scene().findWidget(r.id)) wg->locked = !wg->locked; }
            }
            owner_.refreshList();
            if (owner_.onSceneMutated) owner_.onSceneMutated();
        } else {
            if (!r.isGroup) {
                owner_.selectedWidgetId_ = r.id;
                if (owner_.onSelectWidget) owner_.onSelectWidget(r.id);
            }
            if (owner_.onMultiSelectWidgets) {
                std::vector<uint64_t> multi;
                const auto selSet = owner_.listBox_.getSelectedRows();
                for (int i = 0; i < selSet.size(); ++i) {
                    const int idx = selSet[i];
                    if (idx >= 0 && idx < static_cast<int>(owner_.rows_.size()) && !owner_.rows_[static_cast<size_t>(idx)].isGroup)
                        multi.push_back(owner_.rows_[static_cast<size_t>(idx)].id);
                }
                if (!multi.empty()) owner_.onMultiSelectWidgets(multi);
            }
        }
    }

    void listBoxItemDoubleClicked(int row, const juce::MouseEvent&) override
    {
        owner_.listBox_.selectRow(row);
        owner_.renameSelectedRow();
    }

    juce::var getDragSourceDescription(const juce::SparseSet<int>& rows) override
    {
        if (rows.size() <= 0) return {};
        const int r = rows[0];
        if (r < 0 || r >= static_cast<int>(owner_.rows_.size())) return {};
        const auto& item = owner_.rows_[static_cast<size_t>(r)];
        if (item.isGroup) return {};
        return juce::String("plugit-layer-widget:") + juce::String(static_cast<juce::int64>(item.id));
    }

private:
    LayersPaletteComponent& owner_;
};

LayersPaletteComponent::LayersPaletteComponent(runtime::PlugitAudioProcessor& processor, StudioPreferences* prefs)
    : processor_(processor)
    , prefs_(prefs)
{
    setWantsKeyboardFocus(true);
    titleLbl_.setFont(juce::FontOptions(12.5f, juce::Font::bold));
    titleLbl_.setColour(juce::Label::textColourId, theme::live(ThemeToken::InterfaceText));
    addAndMakeVisible(titleLbl_);

    groupBtn_.setTooltip("Group Selected Layers (Ctrl+G)");
    groupBtn_.onClick = [this]() { groupSelectedRows(); };
    addAndMakeVisible(groupBtn_);

    ungroupBtn_.setTooltip("Ungroup Selected Layer Folder (Ctrl+Shift+G)");
    ungroupBtn_.onClick = [this]() { ungroupSelectedRow(); };
    addAndMakeVisible(ungroupBtn_);

    renameBtn_.setTooltip("Rename Layer (F2)");
    renameBtn_.onClick = [this]() { renameSelectedRow(); };
    addAndMakeVisible(renameBtn_);

    minBtn_.setTooltip("Minimize / Restore Layers Palette");
    minBtn_.onClick = [this]() {
        minimized_ = !minimized_;
        minBtn_.setButtonText(minimized_ ? "+" : "_");
        searchBox_.setVisible(!minimized_);
        listBox_.setVisible(!minimized_);
        rowHeightSlider_.setVisible(!minimized_);
        if (onMinimizeToggled) onMinimizeToggled();
        resized();
    };
    addAndMakeVisible(minBtn_);

    searchBox_.setTextToShowWhenEmpty("Filter layers...", juce::Colour(theme::kTextMuted));
    searchBox_.onTextChange = [this]() { refreshList(); };
    addAndMakeVisible(searchBox_);

    const int initRowH = prefs_ ? prefs_->layersRowHeight : 24;
    rowHeightSlider_.setRange(18.0, 44.0, 1.0);
    rowHeightSlider_.setValue(initRowH, juce::dontSendNotification);
    rowHeightSlider_.setSliderStyle(juce::Slider::LinearHorizontal);
    rowHeightSlider_.setTextBoxStyle(juce::Slider::NoTextBox, true, 0, 0);
    rowHeightSlider_.setTooltip("Layer Row Height");
    rowHeightSlider_.onValueChange = [this]() {
        const int rh = static_cast<int>(rowHeightSlider_.getValue());
        listBox_.setRowHeight(rh);
        if (prefs_) { prefs_->layersRowHeight = rh; prefs_->save(); }
    };
    addAndMakeVisible(rowHeightSlider_);

    model_ = std::make_unique<ListModel>(*this);
    listBox_.setModel(model_.get());
    listBox_.setMultipleSelectionEnabled(true);
    listBox_.setRowHeight(initRowH);
    listBox_.setColour(juce::ListBox::backgroundColourId, theme::live(ThemeToken::Surfaces));
    addAndMakeVisible(listBox_);
    refreshList();
}

LayersPaletteComponent::~LayersPaletteComponent() = default;

void LayersPaletteComponent::setSelectedWidgetId(uint64_t wid)
{
    selectedWidgetId_ = wid;
    // Canvas -> Tree bidirectional group-catch: auto-expand ancestor groups & scroll row into view!
    if (wid != 0) {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        const auto& sc = processor_.patchDocument().scene();
        if (const auto* w = sc.findWidget(wid)) {
            uint64_t pid = w->parentGroupId;
            int guard = 0;
            while (pid != 0 && guard++ < 16) {
                collapsedGroups_.erase(pid);
                const auto* g = sc.findLayerGroup(pid);
                pid = g ? g->parentGroupId : 0;
            }
        }
    }
    refreshList();
    for (size_t i = 0; i < rows_.size(); ++i) {
        if (!rows_[i].isGroup && rows_[i].id == wid) {
            listBox_.selectRow(static_cast<int>(i));
            listBox_.scrollToEnsureRowIsOnscreen(static_cast<int>(i));
            break;
        }
    }
}

void LayersPaletteComponent::groupSelectedRows()
{
    std::vector<uint64_t> ids;
    const auto selSet = listBox_.getSelectedRows();
    for (int i = 0; i < selSet.size(); ++i) {
        const int idx = selSet[i];
        if (idx >= 0 && idx < static_cast<int>(rows_.size()) && !rows_[static_cast<size_t>(idx)].isGroup)
            ids.push_back(rows_[static_cast<size_t>(idx)].id);
    }
    if (ids.empty() && selectedWidgetId_ != 0)
        ids.push_back(selectedWidgetId_);
    if (ids.empty()) return;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        processor_.patchDocument().groupSelectedSceneWidgets(ids, "Layer Group", true);
    }
    refreshList();
    if (onSceneMutated) onSceneMutated();
}

void LayersPaletteComponent::ungroupSelectedRow()
{
    const int sel = listBox_.getSelectedRow();
    if (sel < 0 || sel >= static_cast<int>(rows_.size())) return;
    const auto r = rows_[static_cast<size_t>(sel)];
    uint64_t targetGrp = r.isGroup ? r.id : 0;
    if (targetGrp == 0) {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        if (const auto* w = processor_.patchDocument().scene().findWidget(r.id))
            targetGrp = w->parentGroupId;
    }
    if (targetGrp == 0) return;
    bool ok = false;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        ok = processor_.patchDocument().ungroupLayerGroup(targetGrp, true);
    }
    if (ok) {
        refreshList();
        if (onSceneMutated) onSceneMutated();
    }
}

void LayersPaletteComponent::moveSelectedSibling(int delta)
{
    const int sel = listBox_.getSelectedRow();
    if (sel < 0 || sel >= static_cast<int>(rows_.size())) return;
    const auto r = rows_[static_cast<size_t>(sel)];
    if (r.isGroup) return;
    bool ok = false;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        auto& doc = processor_.patchDocument();
        const auto& ws = doc.scene().widgets;
        for (size_t i = 0; i < ws.size(); ++i) {
            if (ws[i].id == r.id) {
                ok = doc.reorderSceneWidgetZ(r.id, static_cast<int>(i) + delta, true);
                break;
            }
        }
    }
    if (ok) {
        refreshList();
        if (onSceneMutated) onSceneMutated();
    }
}

void LayersPaletteComponent::renameSelectedRow()
{
    const int sel = listBox_.getSelectedRow();
    if (sel < 0 || sel >= static_cast<int>(rows_.size())) return;
    const auto row = rows_[static_cast<size_t>(sel)];
    auto* aw = new juce::AlertWindow("Rename Layer", "Enter new name:", juce::AlertWindow::NoIcon);
    aw->addTextEditor("name", row.title, "Name:");
    aw->addButton("OK", 1, juce::KeyPress(juce::KeyPress::returnKey));
    aw->addButton("Cancel", 0, juce::KeyPress(juce::KeyPress::escapeKey));
    juce::Component::SafePointer<LayersPaletteComponent> safeThis(this);
    aw->enterModalState(true, juce::ModalCallbackFunction::create([safeThis, aw, row](int res) {
        std::unique_ptr<juce::AlertWindow> cleanup(aw);
        if (res == 1 && safeThis) {
            const auto txt = aw->getTextEditorContents("name").trim().toStdString();
            if (!txt.empty()) {
                {
                    std::lock_guard<std::mutex> lock(safeThis->processor_.modelMutex());
                    auto& sc = safeThis->processor_.patchDocument().scene();
                    if (row.isGroup) { if (auto* grp = sc.findLayerGroup(row.id)) grp->name = txt; }
                    else { if (auto* wg = sc.findWidget(row.id)) wg->label = txt; }
                }
                safeThis->refreshList();
                if (safeThis->onSceneMutated) safeThis->onSceneMutated();
            }
        }
    }));
}

void LayersPaletteComponent::showRowContextMenu(int rowIndex)
{
    if (rowIndex < 0 || rowIndex >= static_cast<int>(rows_.size())) return;
    const auto r = rows_[static_cast<size_t>(rowIndex)];
    juce::PopupMenu m;
    m.addItem(1, "Bring to Front", !r.isGroup);
    m.addItem(2, "Send to Back", !r.isGroup);
    m.addItem(3, "Move Up (Ctrl+Up)", !r.isGroup);
    m.addItem(4, "Move Down (Ctrl+Down)", !r.isGroup);
    m.addSeparator();
    m.addItem(5, "Group Selected (Ctrl+G)");
    m.addItem(6, "Ungroup Folder (Ctrl+Shift+G)");
    m.addItem(7, "Move Out to Root Level", !r.isGroup && r.depth > 0);
    m.addSeparator();
    m.addItem(8, "Rename (F2)");
    juce::Component::SafePointer<LayersPaletteComponent> safeThis(this);
    m.showMenuAsync(juce::PopupMenu::Options(), [safeThis, r](int res) {
        if (!safeThis || res == 0) return;
        if (res == 5) { safeThis->groupSelectedRows(); return; }
        if (res == 6) { safeThis->ungroupSelectedRow(); return; }
        if (res == 8) { safeThis->renameSelectedRow(); return; }
        if (res == 3) { safeThis->moveSelectedSibling(-1); return; }
        if (res == 4) { safeThis->moveSelectedSibling(+1); return; }
        bool ok = false;
        {
            std::lock_guard<std::mutex> lock(safeThis->processor_.modelMutex());
            auto& doc = safeThis->processor_.patchDocument();
            if (res == 1) ok = doc.bringSceneWidgetToFront(r.id, true);
            else if (res == 2) ok = doc.sendSceneWidgetToBack(r.id, true);
            else if (res == 7) ok = doc.reparentSceneWidget(r.id, 0, true);
        }
        if (ok) { safeThis->refreshList(); if (safeThis->onSceneMutated) safeThis->onSceneMutated(); }
    });
}

bool LayersPaletteComponent::isInterestedInDragSource(const SourceDetails& details)
{
    return details.description.toString().startsWith("plugit-layer-widget:");
}

void LayersPaletteComponent::itemDragMove(const SourceDetails& details)
{
    const auto localInList = details.localPosition - listBox_.getPosition();
    const int row = listBox_.getRowContainingPosition(localInList.x, localInList.y);
    if (row != dropHighlightRow_) {
        dropHighlightRow_ = row;
        listBox_.repaint();
    }
}

void LayersPaletteComponent::itemDragExit(const SourceDetails&)
{
    dropHighlightRow_ = -1;
    listBox_.repaint();
}

void LayersPaletteComponent::itemDropped(const SourceDetails& details)
{
    const auto idStr = details.description.toString().fromFirstOccurrenceOf("plugit-layer-widget:", false, false);
    const uint64_t draggedWid = static_cast<uint64_t>(idStr.getLargeIntValue());
    const auto localInList = details.localPosition - listBox_.getPosition();
    const int targetRow = listBox_.getRowContainingPosition(localInList.x, localInList.y);
    dropHighlightRow_ = -1;

    if (draggedWid == 0 || targetRow < 0 || targetRow >= static_cast<int>(rows_.size())) {
        listBox_.repaint();
        return;
    }

    const auto dst = rows_[static_cast<size_t>(targetRow)];
    bool mutated = false;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        auto& doc = processor_.patchDocument();
        if (dst.isGroup) {
            mutated = doc.reparentSceneWidget(draggedWid, dst.id, true);
            collapsedGroups_.erase(dst.id);
        } else if (dst.id != draggedWid) {
            const auto* dstW = doc.scene().findWidget(dst.id);
            const uint64_t dstGrp = dstW ? dstW->parentGroupId : 0;
            doc.reparentSceneWidget(draggedWid, dstGrp, false);
            int targetIdx = 0;
            const auto& ws = doc.scene().widgets;
            for (size_t i = 0; i < ws.size(); ++i) {
                if (ws[i].id == dst.id) { targetIdx = static_cast<int>(i); break; }
            }
            mutated = doc.reorderSceneWidgetZ(draggedWid, targetIdx, true) || mutated;
        }
    }
    if (mutated) {
        refreshList();
        if (onSceneMutated) onSceneMutated();
    } else {
        listBox_.repaint();
    }
}

void LayersPaletteComponent::refreshList()
{
    rows_.clear();
    const auto q = searchBox_.getText().trim().toLowerCase();
    std::lock_guard<std::mutex> lock(processor_.modelMutex());
    const auto& sc = processor_.patchDocument().scene();

    std::function<void(uint64_t, int)> addChildren;
    addChildren = [&](uint64_t parentGrpId, int depth) {
        for (const auto& grp : sc.layerGroups) {
            if (grp.parentGroupId == parentGrpId) {
                const bool collapsed = collapsedGroups_.contains(grp.id);
                if (q.isEmpty() || juce::String(grp.name).toLowerCase().contains(q))
                    rows_.push_back(LayerRow{true, grp.id, depth, grp.visible, grp.locked, collapsed, juce::String(grp.name)});
                if (!collapsed || q.isNotEmpty())
                    addChildren(grp.id, depth + 1);
            }
        }
        for (const auto& w : sc.widgets) {
            if (w.parentGroupId == parentGrpId) {
                const juce::String title(w.label.empty() ? model::widgetKindToStr(w.kind) : w.label);
                if (q.isEmpty() || title.toLowerCase().contains(q))
                    rows_.push_back(LayerRow{false, w.id, depth, w.visible, w.locked, false, title});
            }
        }
    };
    addChildren(0, 0);
    listBox_.updateContent();
    repaint();
}

bool LayersPaletteComponent::keyPressed(const juce::KeyPress& key)
{
    const auto mods = key.getModifiers();
    if (key == juce::KeyPress::F2Key) { renameSelectedRow(); return true; }
    if (mods.isCommandDown() && mods.isShiftDown() && key.getKeyCode() == 'G') { ungroupSelectedRow(); return true; }
    if (mods.isCommandDown() && key.getKeyCode() == 'G') { groupSelectedRows(); return true; }
    if (mods.isCommandDown() && key == juce::KeyPress::upKey) { moveSelectedSibling(-1); return true; }
    if (mods.isCommandDown() && key == juce::KeyPress::downKey) { moveSelectedSibling(+1); return true; }
    if (mods.isCommandDown() && key.getKeyCode() == 'L') {
        const int sel = listBox_.getSelectedRow();
        if (sel >= 0 && sel < static_cast<int>(rows_.size())) {
            const auto r = rows_[static_cast<size_t>(sel)];
            {
                std::lock_guard<std::mutex> lock(processor_.modelMutex());
                auto& sc = processor_.patchDocument().scene();
                if (r.isGroup) { if (auto* grp = sc.findLayerGroup(r.id)) grp->locked = !grp->locked; }
                else { if (auto* wg = sc.findWidget(r.id)) wg->locked = !wg->locked; }
            }
            refreshList();
            if (onSceneMutated) onSceneMutated();
            return true;
        }
    }
    return false;
}

void LayersPaletteComponent::paint(juce::Graphics& g)
{
    g.fillAll(theme::live(ThemeToken::Surfaces));
    g.setColour(theme::live(ThemeToken::Borders));
    g.drawRect(getLocalBounds());
}

void LayersPaletteComponent::resized()
{
    auto b = getLocalBounds().reduced(6, 6);
    auto top = b.removeFromTop(24);
    minBtn_.setBounds(top.removeFromRight(22));
    top.removeFromRight(2);
    renameBtn_.setBounds(top.removeFromRight(32));
    top.removeFromRight(2);
    ungroupBtn_.setBounds(top.removeFromRight(36));
    top.removeFromRight(2);
    groupBtn_.setBounds(top.removeFromRight(36));
    titleLbl_.setBounds(top);
    if (minimized_) return;
    b.removeFromTop(4);
    searchBox_.setBounds(b.removeFromTop(24));
    b.removeFromTop(4);
    rowHeightSlider_.setBounds(b.removeFromBottom(18));
    b.removeFromBottom(4);
    listBox_.setBounds(b);
}

} // namespace plugit::editor
