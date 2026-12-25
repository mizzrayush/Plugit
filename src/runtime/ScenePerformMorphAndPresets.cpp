#include "plugit/runtime/ScenePerformComponent.h"
#include "plugit/model/FactoryModuleLibrary6B.h"
#include "plugit/model/ModulePackager.h"
#include "plugit/nodes/Vst3HostNode.h"
#include "plugit/runtime/Vst3WorkerSupervisor.h"
#include <algorithm>
#include <cmath>
#include <filesystem>

namespace plugit::runtime {

namespace {

bool isTwoAxisKind(model::SceneWidgetKind k) noexcept
{
    return k == model::SceneWidgetKind::XYPad
        || k == model::SceneWidgetKind::StateMorpher
        || k == model::SceneWidgetKind::ShaderOrb
        || k == model::SceneWidgetKind::RangeSlider;
}

std::filesystem::path defaultDeviceLibraryRoot(const std::filesystem::path& configured)
{
    if (!configured.empty()) return configured;
    return std::filesystem::path(
        juce::File::getSpecialLocation(juce::File::userMusicDirectory)
            .getChildFile("Plugit")
            .getFullPathName().toStdString());
}

void collectMorphedWidgetUpdates(
    const model::PatchDocument& doc,
    std::vector<std::pair<model::ParameterBindingModel, float>>& outUpdates)
{
    for (const auto& w : doc.scene().widgets) {
        if (w.binding.targetNodeId == 0 || w.binding.targetParamName.empty()) continue;
        if (const auto* nm = doc.findNodeRecursive(w.binding.targetNodeId)) {
            if (const auto it = nm->params.find(w.binding.targetParamName); it != nm->params.end())
                outUpdates.emplace_back(w.binding, it->second);
        }
    }
}

class ScenePerformA11yHandler final : public juce::AccessibilityHandler {
public:
    explicit ScenePerformA11yHandler(ScenePerformComponent& owner)
        : AccessibilityHandler(owner, juce::AccessibilityRole::group)
        , owner_(owner)
    {}

    juce::String getTitle() const override { return "Plugit Perform Front Panel"; }
    juce::String getHelp() const override
    {
        return "Use Tab and Shift+Tab to step across controls (with separate X and Y stops on 2D pads). "
               "Use Arrow keys to adjust, Shift+Arrow for fine adjustment, Home/End for min/max, Space/Enter to toggle.";
    }

private:
    ScenePerformComponent& owner_;
};

} // namespace

float ScenePerformComponent::resolveEffectiveScaleFactor() const noexcept
{
    const float approx = static_cast<float>(juce::Component::getApproximateScaleFactorForComponent(this));
    if (approx > 0.1f)
        return std::clamp(approx, 0.75f, 4.0f);
    if (auto* peer = getPeer())
        return std::clamp(static_cast<float>(peer->getPlatformScaleFactor()), 0.75f, 4.0f);
    return 1.0f;
}

std::unique_ptr<juce::AccessibilityHandler> ScenePerformComponent::createAccessibilityHandler()
{
    return std::make_unique<ScenePerformA11yHandler>(*this);
}

void ScenePerformComponent::handleStatesWidgetClick(const model::SceneWidgetModel& w, juce::Point<float> sp, bool rightClick)
{
    const float saveW = 42.0f;
    const float recW = 38.0f;
    const float recLeft = w.x + w.w - saveW - recW - 5.0f;
    const float savLeft = w.x + w.w - saveW - 3.0f;

    if (!rightClick && sp.x >= savLeft) {
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            auto& doc = processor_.patchDocument();
            doc.captureStatesSnapshot("State " + std::to_string(doc.scene().states.size() + 1), true);
        }
        refreshUiNow();
        return;
    }
    if (!rightClick && sp.x >= recLeft) {
        bool recalled = false;
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            auto& doc = processor_.patchDocument();
            if (!doc.scene().states.empty()) {
                const size_t idx = static_cast<size_t>(std::clamp(doc.scene().activeStateIndex, 0,
                    static_cast<int>(doc.scene().states.size()) - 1));
                recalled = doc.recallStatesSnapshot(idx, true);
            }
        }
        if (recalled) processor_.recompileGraph();
        refreshUiNow();
        return;
    }

    int count = 4;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        count = std::max(4, static_cast<int>(processor_.patchDocument().scene().states.size()));
    }
    const float pillsW = std::max(40.0f, w.w - saveW - recW - 10.0f);
    const int idx = std::clamp(static_cast<int>(((sp.x - (w.x + 4.0f)) / pillsW) * static_cast<float>(count)), 0, count - 1);

    if (rightClick) {
        juce::PopupMenu m;
        std::string stName = "State " + std::to_string(idx + 1);
        size_t curSize = 0;
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            const auto& sts = processor_.patchDocument().scene().states;
            curSize = sts.size();
            if (static_cast<size_t>(idx) < sts.size()) stName = sts[static_cast<size_t>(idx)].name;
        }
        m.addItem(1, "Recall \"" + juce::String(stName) + "\"", static_cast<size_t>(idx) < curSize);
        m.addItem(2, "Replace \"" + juce::String(stName) + "\"", static_cast<size_t>(idx) < curSize);
        m.addItem(3, "Delete \"" + juce::String(stName) + "\"", static_cast<size_t>(idx) < curSize);
        m.addItem(4, "Add New State Snapshot");
        juce::Component::SafePointer<ScenePerformComponent> safeThis(this);
        m.showMenuAsync(juce::PopupMenu::Options(), [safeThis, idx](int res) {
            if (!safeThis || res <= 0) return;
            bool recalled = false;
            {
                std::lock_guard<std::mutex> lock(safeThis->processor_.modelMutex());
                auto& doc = safeThis->processor_.patchDocument();
                if (res == 1) recalled = doc.recallStatesSnapshot(static_cast<size_t>(idx), true);
                else if (res == 2) doc.replaceStatesSnapshot(static_cast<size_t>(idx), true);
                else if (res == 3) doc.deleteStatesSnapshot(static_cast<size_t>(idx), true);
                else if (res == 4) doc.captureStatesSnapshot("State " + std::to_string(doc.scene().states.size() + 1), true);
            }
            if (recalled) safeThis->processor_.recompileGraph();
            safeThis->refreshUiNow();
        });
        return;
    }

    bool recalled = false;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        auto& doc = processor_.patchDocument();
        while (doc.scene().states.size() <= static_cast<size_t>(idx))
            doc.captureStatesSnapshot("State " + std::to_string(doc.scene().states.size() + 1), false);
        recalled = doc.recallStatesSnapshot(static_cast<size_t>(idx), true);
    }
    if (recalled) processor_.recompileGraph();
    processor_.applyWidgetParamChange(w.binding, count > 1 ? static_cast<float>(idx) / static_cast<float>(count - 1) : 0.0f);
    refreshUiNow();
}

void ScenePerformComponent::handleStateMorpherInteraction(const model::SceneWidgetModel& w, juce::Point<float> sp, bool isDrag, bool altHeld)
{
    const juce::Rectangle<float> r(w.x, w.y, w.w, w.h);
    const bool compactStrip = (r.getHeight() <= 56.0f);
    const juce::Rectangle<float> lockR = compactStrip
        ? juce::Rectangle<float>(r.getX() + 4.0f, r.getBottom() - 16.0f, std::min(50.0f, r.getWidth() * 0.42f), 13.5f)
        : juce::Rectangle<float>(r.getRight() - 62.0f, r.getY() + 2.0f, 56.0f, 14.0f);
    if (!isDrag && lockR.contains(sp)) {
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            processor_.patchDocument().scene().morphLockPositions = !processor_.patchDocument().scene().morphLockPositions;
        }
        refreshUiNow();
        return;
    }

    const auto pad = compactStrip
        ? juce::Rectangle<float>(lockR.getRight() + 5.0f, r.getY() + 4.0f,
                                  std::max(16.0f, r.getRight() - lockR.getRight() - 9.0f),
                                  std::max(10.0f, r.getHeight() - 8.0f))
        : r.reduced(8.0f, 8.0f).withTrimmedTop(14.0f);
    const float nx = compactStrip
        ? std::clamp((sp.x - (pad.getX() + 5.0f)) / std::max(4.0f, pad.getWidth() - 10.0f), 0.0f, 1.0f)
        : std::clamp((sp.x - pad.getX()) / std::max(10.0f, pad.getWidth()), 0.0f, 1.0f);
    const float ny = compactStrip
        ? 0.5f
        : std::clamp((pad.getBottom() - sp.y) / std::max(10.0f, pad.getHeight()), 0.0f, 1.0f);

    if (!isDrag && !compactStrip) {
        draggingStateDotIdx_ = -1;
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        auto& sc = processor_.patchDocument().scene();
        if (!sc.morphLockPositions) {
            for (size_t i = 0; i < sc.states.size(); ++i) {
                const float sx = pad.getX() + sc.states[i].statePosX * pad.getWidth();
                const float sy = pad.getBottom() - sc.states[i].statePosY * pad.getHeight();
                if (sp.getDistanceFrom({sx, sy}) <= 12.0f || (altHeld && i == static_cast<size_t>(sc.activeStateIndex))) {
                    draggingStateDotIdx_ = static_cast<int>(i);
                    break;
                }
            }
        }
    }

    if (draggingStateDotIdx_ >= 0) {
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            auto& sts = processor_.patchDocument().scene().states;
            if (static_cast<size_t>(draggingStateDotIdx_) < sts.size() && !processor_.patchDocument().scene().morphLockPositions) {
                sts[static_cast<size_t>(draggingStateDotIdx_)].statePosX = nx;
                sts[static_cast<size_t>(draggingStateDotIdx_)].statePosY = ny;
            }
        }
        refreshUiNow();
        return;
    }

    std::vector<std::pair<model::ParameterBindingModel, float>> updates;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        auto& doc = processor_.patchDocument();
        doc.morphStatesXY(nx, ny, true);
        collectMorphedWidgetUpdates(doc, updates);
    }
    for (const auto& [b, val] : updates)
        processor_.setWidgetParamValueDuringGesture(b, val);
    if (w.binding.targetNodeId != 0 && !w.binding.targetParamName.empty())
        processor_.setWidgetParamValueDuringGesture(w.binding, normalizedToPlainWithSkew(nx, w.binding));
    if (w.bindingY.targetNodeId != 0 && !w.bindingY.targetParamName.empty())
        processor_.setWidgetParamValueDuringGesture(w.bindingY, normalizedToPlainWithSkew(ny, w.bindingY));
}

void ScenePerformComponent::handleStateMorpherRightClick(const model::SceneWidgetModel&, juce::Point<float>)
{
    juce::PopupMenu menu;
    menu.addSectionHeader("State Morpher Quad & Corners");
    menu.addItem(1, "Capture / Set Corner S1 (Top-Left)");
    menu.addItem(2, "Capture / Set Corner S2 (Top-Right)");
    menu.addItem(3, "Capture / Set Corner S3 (Bottom-Left)");
    menu.addItem(4, "Capture / Set Corner S4 (Bottom-Right)");
    menu.addSeparator();
    menu.addItem(5, "Center Morph (0.5, 0.5)");
    menu.addItem(6, "Reset Default Corner Positions");
    menu.addItem(7, "Toggle Morph Dot Position Lock");
    juce::Component::SafePointer<ScenePerformComponent> safeThis(this);
    menu.showMenuAsync(juce::PopupMenu::Options(), [safeThis](int r) {
        if (!safeThis || r <= 0) return;
        std::vector<std::pair<model::ParameterBindingModel, float>> updates;
        {
            std::lock_guard<std::mutex> lock(safeThis->processor_.modelMutex());
            auto& doc = safeThis->processor_.patchDocument();
            auto& sc = doc.scene();
            auto ensureCorner = [&](size_t idx, float cx, float cy) {
                while (sc.states.size() <= idx)
                    doc.captureStatesSnapshot("State " + std::to_string(sc.states.size() + 1), false);
                doc.replaceStatesSnapshot(idx, true);
                sc.states[idx].statePosX = cx;
                sc.states[idx].statePosY = cy;
            };
            if (r == 1) ensureCorner(0, 0.12f, 0.88f);
            else if (r == 2) ensureCorner(1, 0.88f, 0.88f);
            else if (r == 3) ensureCorner(2, 0.12f, 0.12f);
            else if (r == 4) ensureCorner(3, 0.88f, 0.12f);
            else if (r == 5) {
                doc.morphStatesXY(0.5f, 0.5f, true);
                collectMorphedWidgetUpdates(doc, updates);
            } else if (r == 6) {
                const float coords[4][2] = {{0.12f, 0.88f}, {0.88f, 0.88f}, {0.12f, 0.12f}, {0.88f, 0.12f}};
                for (size_t i = 0; i < std::min<size_t>(4, sc.states.size()); ++i) {
                    sc.states[i].statePosX = coords[i][0];
                    sc.states[i].statePosY = coords[i][1];
                }
            } else if (r == 7) {
                sc.morphLockPositions = !sc.morphLockPositions;
            }
        }
        for (const auto& [b, val] : updates)
            safeThis->processor_.applyWidgetParamChange(b, val);
        safeThis->refreshUiNow();
    });
}

bool ScenePerformComponent::isInterestedInDragSource(const SourceDetails& d)
{
    const auto desc = d.description.toString();
    return desc.startsWith("plugit-factory-mod:") || desc.startsWith("plugit-mod:")
        || desc.startsWith("plugit-rack-mod:") || desc.startsWith("plugit-node:");
}

void ScenePerformComponent::itemDragEnter(const SourceDetails& d) { itemDragMove(d); }

void ScenePerformComponent::itemDragMove(const SourceDetails& d)
{
    rackDragHoverActive_ = true;
    rackDragHoverPt_ = toSceneCoords(d.localPosition.toFloat());
    repaint();
}

void ScenePerformComponent::itemDragExit(const SourceDetails&)
{
    rackDragHoverActive_ = false;
    repaint();
}

void ScenePerformComponent::itemDropped(const SourceDetails& d)
{
    rackDragHoverActive_ = false;
    const auto sp = toSceneCoords(d.localPosition.toFloat());
    const auto desc = d.description.toString();
    std::string typeIdOrSpec;
    if (desc.startsWith("plugit-factory-mod:")) typeIdOrSpec = desc.fromFirstOccurrenceOf("plugit-factory-mod:", false, false).toStdString();
    else if (desc.startsWith("plugit-rack-mod:")) typeIdOrSpec = desc.fromFirstOccurrenceOf("plugit-rack-mod:", false, false).toStdString();
    else if (desc.startsWith("plugit-mod:")) typeIdOrSpec = desc.fromFirstOccurrenceOf("plugit-mod:", false, false).toStdString();
    else if (desc.startsWith("plugit-node:")) typeIdOrSpec = desc.fromFirstOccurrenceOf("plugit-node:", false, false).toStdString();

    if (typeIdOrSpec.empty()) return;

    std::string resolvedNodeType = typeIdOrSpec;
    if (const auto* spec = model::FactoryModuleLibrary6B::findSpec(typeIdOrSpec))
        resolvedNodeType = spec->primaryNodeTypeId;

    bool updated = false;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        auto& doc = processor_.patchDocument();
        for (auto it = doc.scene().widgets.rbegin(); it != doc.scene().widgets.rend(); ++it) {
            if (it->kind != model::SceneWidgetKind::RackCanvas || !doc.scene().isWidgetEffectivelyVisible(*it))
                continue;
            const juce::Rectangle<float> rb(it->x, it->y, it->w, it->h);
            if (!rb.contains(sp))
                continue;
            const auto hit = RackCanvasRuntime::hitTest(rb, it->rackState, sp, true);
            rackUndo_.push(it->rackState);
            const int row = std::clamp(hit.hitRow, 0, std::max(0, it->rackState.rows - 1));
            const int col = std::clamp(hit.hitColHp, 0, std::max(0, it->rackState.hpPerRow - 8));
            const uint64_t mid = RackCanvasRuntime::instantiateModule(resolvedNodeType, row, col, it->rackState);
            rackOverlay_.selectedModuleIds.clear();
            rackOverlay_.selectedModuleIds.insert(mid);
            RackCanvasRuntime::syncRackToPatchGraph(it->rackState, doc, processor_.registry());
            updated = true;
            break;
        }
    }
    if (updated) {
        std::function<void()> onReload;
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            onReload = processor_.onPatchReloaded;
        }
        processor_.recompileGraph();
        if (onReload)
            onReload();
    }
    refreshUiNow();
}

void ScenePerformComponent::openSaveDevicePresetDialog(const model::SceneWidgetModel&)
{
    auto* aw = new juce::AlertWindow("Save Device Preset (.plugdevpreset)", "Saves ONLY Front Panel controls & patch cables (not graph wiring):", juce::AlertWindow::NoIcon);
    aw->addTextEditor("name", "My Panel Preset", "Preset Name:");
    aw->addTextEditor("cat", "Custom", "Category:");
    aw->addButton("Save", 1, juce::KeyPress(juce::KeyPress::returnKey));
    aw->addButton("Cancel", 0, juce::KeyPress(juce::KeyPress::escapeKey));
    juce::Component::SafePointer<ScenePerformComponent> safeThis(this);
    const auto root = defaultDeviceLibraryRoot(libraryRoot_);
    aw->enterModalState(true, juce::ModalCallbackFunction::create([safeThis, aw, root](int r) {
        std::unique_ptr<juce::AlertWindow> cleanup(aw);
        if (r != 1 || !safeThis) return;
        const std::string pName = aw->getTextEditorContents("name").toStdString();
        const std::string cat = aw->getTextEditorContents("cat").toStdString();
        model::DevicePresetArchive arc;
        {
            std::lock_guard<std::mutex> lock(safeThis->processor_.modelMutex());
            auto& doc = safeThis->processor_.patchDocument();
            const std::string devId = doc.scene().deviceId.empty() ? doc.name() : doc.scene().deviceId;
            arc = model::ModulePackager::captureDevicePresetFromScene(doc, devId, pName, cat);
            doc.scene().activeDevicePresetName = arc.presetName;
            doc.scene().activeDevicePresetCategory = arc.category;
        }
        const auto pPath = model::ModulePackager::resolveDevicePresetPath(root, arc.deviceId, arc.category, arc.presetName);
        (void)model::ModulePackager::saveDevicePreset(arc, pPath);
        safeThis->refreshUiNow();
    }));
}

void ScenePerformComponent::closeDevicePresetOverlay()
{
    if (devicePresetOverlay_)
        devicePresetOverlay_->setVisible(false);

    bool wantGpu = false;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        wantGpu = processor_.patchDocument().scene().gpuShaderEnabled;
    }
    if (!processor_.liveSceneRuntime().getActiveShaderCode().empty())
        wantGpu = true;
    if (wantGpu && isShowing() && getPeer() != nullptr) {
        const float scale = resolveEffectiveScaleFactor();
        gpuRenderer_.updateViewportSize(getWidth(), getHeight(), scale);
        gpuRenderer_.attachIfReady(*this);
    }
    refreshUiNow();
}

void ScenePerformComponent::openDevicePresetBrowserModal(const model::SceneWidgetModel&)
{
    // Detach OpenGL native surface before showing JUCE child overlay so it paints visibly
    // and never becomes an invisible background click-catcher under OpenGL.
    gpuRenderer_.detach();

    const auto root = defaultDeviceLibraryRoot(libraryRoot_);
    if (!devicePresetOverlay_) {
        devicePresetOverlay_ = std::make_unique<DevicePresetBrowserOverlay>(processor_, root);
        addChildComponent(*devicePresetOverlay_);
        juce::Component::SafePointer<ScenePerformComponent> safeThis(this);
        devicePresetOverlay_->onPresetApplied = [safeThis]() {
            if (!safeThis) return;
            safeThis->closeDevicePresetOverlay();
            safeThis->grabKeyboardFocus();
        };
        devicePresetOverlay_->onRequestClose = [safeThis]() {
            if (!safeThis) return;
            safeThis->closeDevicePresetOverlay();
            safeThis->grabKeyboardFocus();
        };
    } else {
        devicePresetOverlay_->setLibraryRoot(root);
    }

    if (getWidth() > 0 && getHeight() > 0)
        devicePresetOverlay_->setBounds(getLocalBounds());
    else
        devicePresetOverlay_->setBounds(0, 0, 620, 420);

    devicePresetOverlay_->setVisible(true);
    devicePresetOverlay_->toFront(true);
    devicePresetOverlay_->grabKeyboardFocus();
    repaint();
}

bool ScenePerformComponent::handlePerformAccessibilityKeyPress(const juce::KeyPress& key)
{
    if (key == juce::KeyPress::tabKey) {
        std::vector<const model::SceneWidgetModel*> focusables;
        juce::String announce;
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            const auto& sc = processor_.patchDocument().scene();
            for (const auto& w : sc.widgets) {
                if (!sc.isWidgetEffectivelyVisible(w)) continue;
                if (w.kind == model::SceneWidgetKind::Label || w.kind == model::SceneWidgetKind::Shape
                    || w.kind == model::SceneWidgetKind::PolygonShadow || w.kind == model::SceneWidgetKind::RackCanvas)
                    continue;
                focusables.push_back(&w);
            }
            std::stable_sort(focusables.begin(), focusables.end(),
                             [](const auto* a, const auto* b) { return a->tabOrder < b->tabOrder; });
            if (focusables.empty()) return false;

            size_t curIdx = focusables.size();
            for (size_t i = 0; i < focusables.size(); ++i) {
                if (focusables[i]->id == focusedTabWidgetId_) { curIdx = i; break; }
            }

            if (curIdx < focusables.size() && isTwoAxisKind(focusables[curIdx]->kind)) {
                if (!key.getModifiers().isShiftDown() && focusedTabAxis_ == 0) {
                    focusedTabAxis_ = 1;
                    announce = juce::String(focusables[curIdx]->label) + " Y axis";
                } else if (key.getModifiers().isShiftDown() && focusedTabAxis_ == 1) {
                    focusedTabAxis_ = 0;
                    announce = juce::String(focusables[curIdx]->label) + " X axis";
                } else {
                    if (key.getModifiers().isShiftDown()) {
                        curIdx = (curIdx == 0) ? (focusables.size() - 1) : (curIdx - 1);
                        focusedTabAxis_ = isTwoAxisKind(focusables[curIdx]->kind) ? 1 : 0;
                    } else {
                        curIdx = (curIdx + 1) % focusables.size();
                        focusedTabAxis_ = 0;
                    }
                    focusedTabWidgetId_ = focusables[curIdx]->id;
                    announce = juce::String(focusables[curIdx]->label) + (isTwoAxisKind(focusables[curIdx]->kind) ? (focusedTabAxis_ == 1 ? " Y" : " X") : "");
                }
            } else {
                if (key.getModifiers().isShiftDown()) {
                    curIdx = (curIdx == 0 || curIdx >= focusables.size()) ? (focusables.size() - 1) : (curIdx - 1);
                    focusedTabAxis_ = isTwoAxisKind(focusables[curIdx]->kind) ? 1 : 0;
                } else {
                    curIdx = (curIdx >= focusables.size()) ? 0 : ((curIdx + 1) % focusables.size());
                    focusedTabAxis_ = 0;
                }
                focusedTabWidgetId_ = focusables[curIdx]->id;
                announce = juce::String(focusables[curIdx]->label);
            }
        }
        if (announce.isNotEmpty())
            juce::AccessibilityHandler::postAnnouncement(announce, juce::AccessibilityHandler::AnnouncementPriority::low);
        refreshUiNow();
        return true;
    }

    if (focusedTabWidgetId_ == 0)
        return false;

    const bool isInc = (key == juce::KeyPress::rightKey || key == juce::KeyPress::upKey);
    const bool isDec = (key == juce::KeyPress::leftKey || key == juce::KeyPress::downKey);
    const bool isHome = (key == juce::KeyPress::homeKey);
    const bool isEnd = (key == juce::KeyPress::endKey);
    const bool isAct = (key == juce::KeyPress::returnKey || key == juce::KeyPress::spaceKey);

    if (!isInc && !isDec && !isHome && !isEnd && !isAct)
        return false;

    model::SceneWidgetModel fw{};
    bool found = false;
    float curX = 0.0f, curY = 0.0f;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        const auto& doc = processor_.patchDocument();
        if (const auto* w = doc.scene().findWidget(focusedTabWidgetId_)) {
            fw = *w;
            if (w->kind == model::SceneWidgetKind::StateMorpher) {
                curX = doc.scene().morphPadX;
                curY = doc.scene().morphPadY;
            } else {
                curX = resolveBindingNormalized(processor_, doc, w->binding);
                curY = resolveBindingNormalized(processor_, doc, w->bindingY);
            }
            found = true;
        }
    }
    if (!found)
        return false;

    if (isAct) {
        if (fw.kind == model::SceneWidgetKind::TextInput) { openPerformTextInput(fw.id); return true; }
        if (fw.kind == model::SceneWidgetKind::ToggleButton) {
            processor_.applyWidgetParamChange(fw.binding, normalizedToPlainWithSkew(curX >= 0.5f ? 0.0f : 1.0f, fw.binding));
            refreshUiNow();
            return true;
        }
        if (fw.kind == model::SceneWidgetKind::DiceButton) { randomizeSceneParameters(); return true; }
        if (fw.kind == model::SceneWidgetKind::PresetManager) { openDevicePresetBrowserModal(fw); return true; }
        return false;
    }

    const float step = key.getModifiers().isShiftDown() ? 0.008f : 0.05f;
    const float delta = isHome ? -2.0f : (isEnd ? 2.0f : (isInc ? step : -step));
    if (fw.kind == model::SceneWidgetKind::StateMorpher) {
        const float nx = std::clamp(curX + (focusedTabAxis_ == 0 ? delta : 0.0f), 0.0f, 1.0f);
        const float ny = std::clamp(curY + (focusedTabAxis_ == 1 ? delta : 0.0f), 0.0f, 1.0f);
        std::vector<std::pair<model::ParameterBindingModel, float>> updates;
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            auto& doc = processor_.patchDocument();
            doc.morphStatesXY(nx, ny, true);
            collectMorphedWidgetUpdates(doc, updates);
        }
        for (const auto& [b, val] : updates)
            processor_.applyWidgetParamChange(b, val);
        if (fw.binding.targetNodeId != 0) processor_.applyWidgetParamChange(fw.binding, normalizedToPlainWithSkew(nx, fw.binding));
        if (fw.bindingY.targetNodeId != 0) processor_.applyWidgetParamChange(fw.bindingY, normalizedToPlainWithSkew(ny, fw.bindingY));
        refreshUiNow();
        return true;
    }

    if (focusedTabAxis_ == 1 && isTwoAxisKind(fw.kind)) {
        const float ny = std::clamp(curY + delta, 0.0f, 1.0f);
        processor_.applyWidgetParamChange(fw.bindingY, normalizedToPlainWithSkew(ny, fw.bindingY));
    } else {
        const float nx = std::clamp(curX + delta, 0.0f, 1.0f);
        processor_.applyWidgetParamChange(fw.binding, normalizedToPlainWithSkew(nx, fw.binding));
    }
    refreshUiNow();
    return true;
}

} // namespace plugit::runtime
