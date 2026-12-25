#include "plugit/runtime/ScenePerformComponent.h"
#include "plugit/core/dsp/PathSandbox.h"
#include "plugit/model/ModulePackager.h"
#include "plugit/runtime/WidgetImageCache.h"
#include <algorithm>
#include <cmath>

namespace plugit::runtime {

bool ScenePerformComponent::isInterestedInFileDrag(const juce::StringArray& files)
{
    for (const auto& f : files) {
        const juce::File jf(f);
        if (jf.isDirectory())
            return true;
        const auto ext = jf.getFileExtension().toLowerCase();
        if (ext == ".wav" || ext == ".aiff" || ext == ".aif" || ext == ".flac"
            || ext == ".ogg" || ext == ".mp3"
            || ext == ".sfz" || ext == ".plugsamplepack"
            || ext == ".nam" || ext == ".aidax" || ext == ".json"
            || ext == ".scl" || ext == ".png" || ext == ".jpg" || ext == ".jpeg"
            || ext == ".plugdevpreset")
            return true;
    }
    return false;
}

void ScenePerformComponent::filesDropped(const juce::StringArray& files, int x, int y)
{
    if (files.isEmpty()) return;
    const juce::File file(files[0]);
    if (!file.exists()) return;
    const bool isDir = file.isDirectory();
    const auto ext = file.getFileExtension().toLowerCase();
    if (!isDir && ext == ".plugdevpreset") {
        model::DevicePresetArchive arc;
        std::string err;
        if (model::ModulePackager::loadDevicePreset(std::filesystem::path(file.getFullPathName().toStdString()), arc, &err)) {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            if (!model::ModulePackager::applyDevicePresetToScene(processor_.patchDocument(), arc, true, &err))
                hoveredTooltip_ = err;
        }
        refreshUiNow();
        return;
    }
    const bool isImg = (ext == ".png" || ext == ".jpg" || ext == ".jpeg");
    const auto sp = toSceneCoords({static_cast<float>(x), static_cast<float>(y)});

    bool recompile = false;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        auto& doc = processor_.patchDocument();
        auto& widgets = doc.scene().widgets;
        for (auto it = widgets.rbegin(); it != widgets.rend(); ++it) {
            if (!doc.scene().isWidgetEffectivelyVisible(*it)) continue;
            if (!juce::Rectangle<float>(it->x, it->y, it->w, it->h).contains(sp)) continue;
            if ((isDir && it->kind == model::SceneWidgetKind::FileDrop)
                || (!isDir && (it->kind == model::SceneWidgetKind::Image || it->kind == model::SceneWidgetKind::FilmStrip
                               || it->kind == model::SceneWidgetKind::FileDrop || it->kind == model::SceneWidgetKind::SampleView
                               || it->kind == model::SceneWidgetKind::Sampler)))
            {
                const uint64_t nid = it->scopeNodeId != 0 ? it->scopeNodeId : it->binding.targetNodeId;
                if (isDir) {
                    const auto* nmCheck = doc.findNodeRecursive(nid);
                    if (!nmCheck || nmCheck->typeId != "util.folder_list")
                        continue;
                }
                std::string resolved, sbErr;
                const std::string rawPath = file.getFullPathName().toStdString();
                if (!core::dsp::PathSandbox::validatePath(rawPath, resolved, sbErr)) {
                    hoveredTooltip_ = sbErr;
                    break;
                }
                doc.commitHistoryCheckpoint("Drop Media File onto Front Panel Widget");
                it->imagePath = resolved;
                if (!isDir && isImg) {
                    (void)WidgetImageCache::instance().getImage(it->imagePath);
                } else {
                    if (auto* nm = doc.findNodeRecursive(nid)) {
                        nm->state["source"] = it->imagePath;
                        nm->state["assetPath"] = it->imagePath;
                        nm->state["filePath"] = it->imagePath;
                        if (nm->processor)
                            nm->processor->setProgramSource(it->imagePath);
                        if (nm->typeId != "util.audio_player" && nm->typeId != "util.folder_list"
                            && nm->typeId != "util.file_info" && nm->typeId != "fx.convolver"
                            && nm->typeId != "fx.ir_loader" && nm->typeId != "gen.sampler"
                            && nm->typeId != "fx.neural_amp" && nm->typeId != "ml.onnx_runtime"
                            && nm->typeId != "gen.multisampler")
                            recompile = true;
                    }
                }
                break;
            }
        }
    }
    processor_.syncRuntimeFileLinks();
    if (recompile)
        processor_.recompileGraph();
    repaint();
}

bool ScenePerformComponent::simulateRuntimeFileDrop(uint64_t widgetId, const std::string& filePath, std::string* errOut)
{
    std::string resolved, sbErr;
    if (!core::dsp::PathSandbox::validatePath(filePath, resolved, sbErr)) {
        if (errOut) *errOut = sbErr;
        return false;
    }
    bool found = false;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        auto& doc = processor_.patchDocument();
        for (auto& w : doc.scene().widgets) {
            if (w.id != widgetId)
                continue;
            w.imagePath = resolved;
            const uint64_t nid = w.scopeNodeId != 0 ? w.scopeNodeId : w.binding.targetNodeId;
            if (auto* nm = doc.findNodeRecursive(nid)) {
                nm->state["source"] = resolved;
                nm->state["assetPath"] = resolved;
                nm->state["filePath"] = resolved;
                if (nm->processor)
                    nm->processor->setProgramSource(resolved);
            }
            found = true;
            break;
        }
    }
    if (!found) {
        if (errOut) *errOut = "Widget not found";
        return false;
    }
    processor_.syncRuntimeFileLinks();
    return true;
}

void ScenePerformComponent::handlePresetManagerClick(const model::SceneWidgetModel& w, float sceneX)
{
    // Match exact sub-button rects drawn by WidgetRendererExtra.h:
    // [prev '<' (min(24,h))] [title 'v'] [next '>' (min(22,h))] ['Save' (38px+2px)] ['...' (min(24,h))]
    const float hw = w.h;
    const float prevEnd = std::min(24.0f, hw);
    const float overStart = std::max(prevEnd, w.w - std::min(24.0f, hw));
    const float saveStart = std::max(prevEnd, overStart - 40.0f);
    const float nextStart = std::max(prevEnd, saveStart - std::min(22.0f, hw));
    const float localX = sceneX - w.x;

    // 7.40: an exported plugin cycles its baked factory bank; the standalone
    // editor keeps the built-in showcase patches.
    struct BankEntry { std::string id, name, category; bool runtime = false; };
    std::vector<BankEntry> presets;
    for (const auto& p : processor_.runtimeFactoryPresets())
        presets.push_back({p.id, p.name, p.category, true});
    if (presets.empty()) {
        for (const auto& p : model::PatchDocument::factoryPresets())
            presets.push_back({p.id, p.name, p.category, false});
    }

    std::string curName, curId, liveName;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        curName = processor_.patchDocument().name();
        curId = processor_.patchDocument().meta().patchId;
        liveName = processor_.activeFactoryPresetName();
    }

    int curIdx = 0;
    for (size_t i = 0; i < presets.size(); ++i) {
        if ((!liveName.empty() && presets[i].name == liveName)
            || (!curId.empty() && presets[i].id == curId)
            || presets[i].name == curName) {
            curIdx = static_cast<int>(i);
            break;
        }
    }

    auto loadByIndex = [this, &presets](int idx) {
        if (presets.empty()) return;
        const auto& fp = presets[static_cast<size_t>(idx)];
        if (fp.runtime) {
            if (processor_.applyRuntimeFactoryPreset(fp.id))
                refreshUiNow();
            return;
        }
        std::function<void()> onReload;
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            processor_.patchDocument().loadFactoryPreset(fp.id, processor_.registry());
            onReload = processor_.onPatchReloaded;
        }
        processor_.recompileGraph();
        if (onReload)
            onReload();
        notifyPatchReloaded();
    };

    if (localX >= overStart) {
        juce::PopupMenu facMenu;
        for (size_t i = 0; i < presets.size(); ++i) {
            facMenu.addItem(100 + static_cast<int>(i),
                            presets[i].name + " (" + presets[i].category + ")",
                            true, static_cast<int>(i) == curIdx);
        }
        juce::PopupMenu ov;
        ov.addItem(1, "Browse Device & Patch Presets...");
        ov.addSubMenu((!presets.empty() && presets[0].runtime) ? "Factory Presets" : "Switch Showcase Patch", facMenu);
        ov.addSeparator();
        ov.addItem(2, "Save Device Preset...");
        ov.addItem(3, "Rescan Device Presets");
        juce::Component::SafePointer<ScenePerformComponent> safeThis(this);
        ov.showMenuAsync(juce::PopupMenu::Options(), [safeThis, w, presets](int r) {
            if (!safeThis) return;
            if (r == 1) safeThis->openDevicePresetBrowserModal(w);
            else if (r == 2) safeThis->openSaveDevicePresetDialog(w);
            else if (r == 3) safeThis->refreshUiNow();
            else if (r >= 100 && static_cast<size_t>(r - 100) < presets.size()) {
                const auto& fp = presets[static_cast<size_t>(r - 100)];
                if (fp.runtime) {
                    if (safeThis->processor_.applyRuntimeFactoryPreset(fp.id))
                        safeThis->refreshUiNow();
                    return;
                }
                std::function<void()> onReload;
                {
                    std::lock_guard<std::mutex> lock(safeThis->processor_.modelMutex());
                    safeThis->processor_.patchDocument().loadFactoryPreset(fp.id, safeThis->processor_.registry());
                    onReload = safeThis->processor_.onPatchReloaded;
                }
                safeThis->processor_.recompileGraph();
                if (onReload)
                    onReload();
                safeThis->notifyPatchReloaded();
            }
        });
        return;
    }
    if (localX >= saveStart) {
        openSaveDevicePresetDialog(w);
        return;
    }
    if (localX >= nextStart) {
        if (processor_.stepUnifiedPreset(+1)) {
            refreshUiNow();
        } else if (!presets.empty()) {
            loadByIndex((curIdx + 1) % static_cast<int>(presets.size()));
        }
        return;
    }
    if (localX <= prevEnd) {
        if (processor_.stepUnifiedPreset(-1)) {
            refreshUiNow();
        } else if (!presets.empty()) {
            loadByIndex((curIdx + static_cast<int>(presets.size()) - 1) % static_cast<int>(presets.size()));
        }
        return;
    }

    openDevicePresetBrowserModal(w);
}

bool ScenePerformComponent::handleRackMouseDown(
    const model::SceneWidgetModel& w, const juce::MouseEvent& e, juce::Point<float> sp)
{
    const juce::Rectangle<float> rb(w.x, w.y, w.w, w.h);
    const auto hit = RackCanvasRuntime::hitTest(rb, w.rackState, sp, true);

    if (hit.kind == RackHitResult::Kind::ToolbarAddMod && w.rackState.allowPerformAdd) {
        activeWidgetId_ = 0;
        openRackBrowserModal(w.id);
        return true;
    }

    if (hit.kind == RackHitResult::Kind::ToolbarFit) {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        if (auto* rw = processor_.patchDocument().scene().findWidget(w.id))
            RackCanvasRuntime::fitRackView(rb, rw->rackState);
        refreshUiNow();
        return true;
    }

    if (hit.kind == RackHitResult::Kind::ToolbarUndo || hit.kind == RackHitResult::Kind::ToolbarRedo) {
        bool did = false;
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            auto& doc = processor_.patchDocument();
            if (auto* rw = doc.scene().findWidget(w.id)) {
                did = (hit.kind == RackHitResult::Kind::ToolbarUndo)
                    ? rackUndo_.undo(rw->rackState) : rackUndo_.redo(rw->rackState);
                if (did) RackCanvasRuntime::syncRackToPatchGraph(rw->rackState, doc, processor_.registry());
            }
        }
        if (did) processor_.recompileGraph();
        refreshUiNow();
        return true;
    }

    if (hit.kind == RackHitResult::Kind::ModuleBody && e.mods.isRightButtonDown()) {
        juce::PopupMenu m;
        m.addItem(1, "Duplicate Module", w.rackState.allowPerformAdd);
        m.addItem(2, "Delete Module", w.rackState.allowPerformRemove);
        juce::Component::SafePointer<ScenePerformComponent> safeThis(this);
        const uint64_t wid = w.id;
        const uint64_t modId = hit.moduleId;
        m.showMenuAsync(juce::PopupMenu::Options(), [safeThis, wid, modId](int res) {
            if (!safeThis || res <= 0) return;
            bool changed = false;
            {
                std::lock_guard<std::mutex> lock(safeThis->processor_.modelMutex());
                auto& doc = safeThis->processor_.patchDocument();
                if (auto* rw = doc.scene().findWidget(wid)) {
                    safeThis->rackUndo_.push(rw->rackState);
                    if (res == 1) {
                        if (const auto* src = rw->rackState.findModule(modId))
                            RackCanvasRuntime::instantiateModule(src->moduleTypeId, src->row, src->colHp + src->widthHp, rw->rackState);
                        changed = true;
                    } else if (res == 2) {
                        changed = rw->rackState.removeModule(modId);
                    }
                    if (changed) RackCanvasRuntime::syncRackToPatchGraph(rw->rackState, doc, safeThis->processor_.registry());
                }
            }
            if (changed) safeThis->processor_.recompileGraph();
            safeThis->refreshUiNow();
        });
        return true;
    }

    if (hit.kind == RackHitResult::Kind::ModuleJack) {
        if (e.mods.isRightButtonDown()) {
            std::vector<uint64_t> cableIds;
            for (const auto& c : w.rackState.cables) {
                if ((c.srcModuleId == hit.moduleId && c.srcJackId == hit.jackId)
                    || (c.dstModuleId == hit.moduleId && c.dstJackId == hit.jackId))
                    cableIds.push_back(c.id);
            }
            if (!cableIds.empty()) {
                juce::PopupMenu jm;
                for (size_t ci = 0; ci < cableIds.size(); ++ci)
                    jm.addItem(100 + static_cast<int>(ci), "Disconnect Cable #" + juce::String(cableIds[ci]));
                jm.addSeparator();
                jm.addItem(1, "Disconnect All on Jack");
                juce::Component::SafePointer<ScenePerformComponent> safeThis(this);
                const uint64_t wid = w.id;
                jm.showMenuAsync(juce::PopupMenu::Options(), [safeThis, wid, cableIds](int res) {
                    if (!safeThis || res <= 0) return;
                    bool changed = false;
                    {
                        std::lock_guard<std::mutex> lock(safeThis->processor_.modelMutex());
                        auto& doc = safeThis->processor_.patchDocument();
                        if (auto* rw = doc.scene().findWidget(wid)) {
                            safeThis->rackUndo_.push(rw->rackState);
                            if (res == 1) {
                                for (uint64_t cid : cableIds)
                                    changed |= rw->rackState.removeCable(cid);
                            } else if (res >= 100 && static_cast<size_t>(res - 100) < cableIds.size()) {
                                changed = rw->rackState.removeCable(cableIds[static_cast<size_t>(res - 100)]);
                            }
                            if (changed) RackCanvasRuntime::syncRackToPatchGraph(rw->rackState, doc, safeThis->processor_.registry());
                        }
                    }
                    if (changed) safeThis->processor_.recompileGraph();
                    safeThis->refreshUiNow();
                });
            }
            return true;
        }
        rackOverlay_.dragMovingCableId = 0;
        rackOverlay_.dragCableSrcModId = hit.moduleId;
        rackOverlay_.dragCableSrcJackId = hit.jackId;
        rackOverlay_.dragCableSignal = hit.signalType;
        if (!hit.jackIsOutput) {
            for (auto it = w.rackState.cables.rbegin(); it != w.rackState.cables.rend(); ++it) {
                if (it->dstModuleId == hit.moduleId && it->dstJackId == hit.jackId) {
                    rackOverlay_.dragMovingCableId = it->id;
                    rackOverlay_.dragCableSrcModId = it->srcModuleId;
                    rackOverlay_.dragCableSrcJackId = it->srcJackId;
                    rackOverlay_.dragCableSignal = it->signalType;
                    break;
                }
            }
        }
        rackOverlay_.cableDragging = true;
        rackOverlay_.dragCableCursor = sp;
        refreshUiNow();
        return true;
    }

    if (hit.kind == RackHitResult::Kind::ModuleKnob && hit.moduleId != 0) {
        rackKnobModId_ = hit.moduleId;
        rackKnobParamKey_ = hit.paramKey;
        if (const auto* m = w.rackState.findModule(hit.moduleId)) {
            const auto it = m->params.find(hit.paramKey);
            rackKnobStartVal_ = (it != m->params.end()) ? it->second : 0.5f;
        }
        return true;
    }

    if (hit.kind == RackHitResult::Kind::ModuleBody && w.rackState.allowPerformMove) {
        if (!e.mods.isShiftDown()) rackOverlay_.selectedModuleIds.clear();
        rackOverlay_.selectedModuleIds.insert(hit.moduleId);
        rackDraggingModId_ = hit.moduleId;
        if (const auto* m = w.rackState.findModule(hit.moduleId)) {
            rackDragStartColHp_ = m->colHp;
            rackDragStartRow_ = m->row;
            rackUndo_.push(w.rackState);
        }
        refreshUiNow();
        return true;
    }

    rackDraggingPan_ = true;
    rackPanStartX_ = w.rackState.panX;
    rackPanStartY_ = w.rackState.panY;
    return true;
}

bool ScenePerformComponent::handleRackMouseDrag(
    const model::SceneWidgetModel& w, const juce::MouseEvent&, juce::Point<float> sp)
{
    if (rackOverlay_.cableDragging) {
        rackOverlay_.dragCableCursor = sp;
        refreshUiNow();
        return true;
    }
    if (rackKnobModId_ != 0) {
        const float dy = dragStartScene_.y - sp.y;
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        auto& doc = processor_.patchDocument();
        if (auto* rw = doc.scene().findWidget(w.id)) {
            if (auto* rm = rw->rackState.findModule(rackKnobModId_)) {
                float minV = 0.0f, maxV = 1.0f;
                bool hasRange = false;
                if (rm->backingNodeId != 0) {
                    if (const auto* bn = doc.findNode(rm->backingNodeId); bn && bn->processor) {
                        for (const auto& pd : bn->processor->getParameters()) {
                            if (pd.id && rackKnobParamKey_ == pd.id) {
                                minV = pd.minValue;
                                maxV = pd.maxValue;
                                hasRange = true;
                                break;
                            }
                        }
                    }
                }
                const float span = hasRange ? std::max(1.0e-4f, maxV - minV) : std::max(1.0f, std::abs(rackKnobStartVal_) * 2.0f);
                const float next = hasRange
                    ? std::clamp(rackKnobStartVal_ + (dy / 140.0f) * span, minV, maxV)
                    : std::max(0.0f, rackKnobStartVal_ + (dy / 140.0f) * span);
                rm->params[rackKnobParamKey_] = next;
                if (rm->backingNodeId != 0)
                    doc.setNodeParam(rm->backingNodeId, rackKnobParamKey_, next, false);
            }
        }
        refreshUiNow();
        return true;
    }
    if (rackDraggingModId_ != 0) {
        const float z = std::clamp(w.rackState.zoom, w.rackState.minZoom, w.rackState.maxZoom);
        const int dHp = static_cast<int>(std::round((sp.x - dragStartScene_.x) / (w.rackState.pxPerHp * z)));
        const int dRow = static_cast<int>(std::round((sp.y - dragStartScene_.y) / ((w.rackState.rowHeightPx + w.rackState.railGapPx) * z)));
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        if (auto* rw = processor_.patchDocument().scene().findWidget(w.id)) {
            if (auto* rm = rw->rackState.findModule(rackDraggingModId_)) {
                rm->row = std::clamp(rackDragStartRow_ + dRow, 0, std::max(0, rw->rackState.rows - 1));
                rm->colHp = std::clamp(rackDragStartColHp_ + dHp, 0, std::max(0, rw->rackState.hpPerRow - rm->widthHp));
                if (rw->rackState.autoPushOverlap)
                    rw->rackState.resolveHorizontalOverlap(rm->id);
            }
        }
        refreshUiNow();
        return true;
    }
    if (rackDraggingPan_) {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        if (auto* rw = processor_.patchDocument().scene().findWidget(w.id)) {
            rw->rackState.panX = rackPanStartX_ + (sp.x - dragStartScene_.x);
            rw->rackState.panY = rackPanStartY_ + (sp.y - dragStartScene_.y);
        }
        refreshUiNow();
        return true;
    }
    return false;
}

bool ScenePerformComponent::handleRackMouseUp(const model::SceneWidgetModel& w, juce::Point<float> sp)
{
    bool handled = false;
    bool graphDirty = false;
    if (rackOverlay_.cableDragging) {
        const juce::Rectangle<float> rb(w.x, w.y, w.w, w.h);
        const auto dst = RackCanvasRuntime::hitTest(rb, w.rackState, sp, true);
        const bool canConnect = (dst.kind == RackHitResult::Kind::ModuleJack && dst.moduleId != rackOverlay_.dragCableSrcModId);
        if (canConnect || rackOverlay_.dragMovingCableId != 0) {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            auto& doc = processor_.patchDocument();
            if (auto* rw = doc.scene().findWidget(w.id)) {
                rackUndo_.push(rw->rackState);
                if (rackOverlay_.dragMovingCableId != 0)
                    graphDirty |= rw->rackState.removeCable(rackOverlay_.dragMovingCableId);
                if (canConnect && rw->rackState.addCable(rackOverlay_.dragCableSrcModId, rackOverlay_.dragCableSrcJackId,
                                                         dst.moduleId, dst.jackId, rackOverlay_.dragCableSignal) != 0)
                    graphDirty = true;
                if (graphDirty)
                    RackCanvasRuntime::syncRackToPatchGraph(rw->rackState, doc, processor_.registry());
            }
        }
        rackOverlay_.cableDragging = false;
        rackOverlay_.dragMovingCableId = 0;
        handled = true;
    }
    if (rackDraggingModId_ != 0 || rackDraggingPan_ || rackKnobModId_ != 0)
        handled = true;

    rackDraggingModId_ = 0;
    rackDraggingPan_ = false;
    rackKnobModId_ = 0;
    if (graphDirty)
        processor_.recompileGraph();
    if (handled)
        refreshUiNow();
    return handled;
}

} // namespace plugit::runtime
