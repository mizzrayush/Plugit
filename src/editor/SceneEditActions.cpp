#include "plugit/editor/SceneEditComponent.h"
#include <algorithm>
#include <cmath>

namespace plugit::editor {

void SceneEditComponent::highlightWidgetPulse(uint64_t widgetId)
{
    selectedWidgetId_ = widgetId;
    selectedWidgetIds_.clear();
    if (widgetId != 0)
        selectedWidgetIds_.insert(widgetId);
    pulseWidgetId_ = widgetId;
    pulseFramesRemaining_ = 45; // 1.5s cyan pulse @ 30 Hz
    if (layersPalette_)
        layersPalette_->setSelectedWidgetId(widgetId);
    refreshInspector();
    canvasArea_.repaint();
}

void SceneEditComponent::setPanelZoom(float z)
{
    panelZoom_ = std::clamp(z, 0.15f, 5.0f);
    canvasArea_.repaint();
}

void SceneEditComponent::resetPanelViewToFit()
{
    panelZoom_ = 0.0f;
    panelPanOffset_ = {0.0f, 0.0f};
    canvasArea_.repaint();
}

void SceneEditComponent::mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel)
{
    if (!canvasBounds().contains(e.position.toInt()))
        return;

    float curScale = panelZoom_;
    if (curScale <= 0.01f) {
        float sw = 920.0f, sh = 520.0f;
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            sw = std::max(100.0f, processor_.patchDocument().scene().width);
            sh = std::max(100.0f, processor_.patchDocument().scene().height);
        }
        const auto cb = canvasBounds().toFloat();
        curScale = std::min(std::max(1.0f, cb.getWidth()) / sw, std::max(1.0f, cb.getHeight()) / sh);
    }
    const float factor = (wheel.deltaY >= 0.0f) ? 1.12f : (1.0f / 1.12f);
    panelZoom_ = std::clamp(curScale * factor, 0.15f, 5.0f);
    canvasArea_.repaint();
}

void SceneEditComponent::loadCachedBgImage(const std::string& path, const std::string& base64Data)
{
    const std::string cacheKey = !base64Data.empty()
        ? ("b64:" + std::to_string(base64Data.size()) + ":" + base64Data.substr(0, std::min<size_t>(24, base64Data.size())))
        : path;
    if (cacheKey == cachedBgPath_)
        return;
    cachedBgPath_ = cacheKey;
    cachedBgImage_ = {};
    if (!base64Data.empty()) {
        juce::MemoryOutputStream mos;
        if (juce::Base64::convertFromBase64(mos, base64Data) && mos.getDataSize() > 0)
            cachedBgImage_ = juce::ImageFileFormat::loadFrom(mos.getData(), mos.getDataSize());
        return;
    }
    if (path.empty())
        return;
    const juce::File f(path);
    if (f.existsAsFile())
        cachedBgImage_ = juce::ImageFileFormat::loadFrom(f);
}

void SceneEditComponent::pickBackgroundImage()
{
    lookChooser_ = std::make_unique<juce::FileChooser>(
        "Select Front Panel Background Image", juce::File(), "*.png;*.jpg;*.jpeg;*.webp;*.bmp");
    juce::Component::SafePointer<SceneEditComponent> safeThis(this);
    lookChooser_->launchAsync(
        juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
        [safeThis](const juce::FileChooser& fc) {
            if (!safeThis) return;
            const auto f = fc.getResult();
            if (!f.existsAsFile()) return;
            const auto p = f.getFullPathName().toStdString();
            {
                std::lock_guard<std::mutex> lock(safeThis->processor_.modelMutex());
                auto& doc = safeThis->processor_.patchDocument();
                doc.commitHistoryCheckpoint("Set Panel Background Image");
                doc.scene().backgroundImagePath = p;
                doc.scene().backgroundImageDataBase64.clear();
            }
            safeThis->loadCachedBgImage(p);
            safeThis->canvasArea_.repaint();
            if (safeThis->onSceneChanged) safeThis->onSceneChanged();
        });
}

void SceneEditComponent::showWidgetContextMenu(uint64_t widgetId)
{
    model::SceneWidgetModel wSnap{};
    bool found = false;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        if (const auto* w = processor_.patchDocument().scene().findWidget(widgetId)) {
            wSnap = *w;
            found = true;
        }
    }
    if (!found) return;

    const uint64_t linkedNodeId = (wSnap.binding.targetNodeId != 0)
        ? wSnap.binding.targetNodeId
        : (wSnap.scopeNodeId != 0 ? wSnap.scopeNodeId : wSnap.appearanceNodeId);

    juce::PopupMenu m;
    m.addItem(1, "Copy Size");
    m.addItem(2, "Paste Size", hasCopiedSize_);
    m.addSeparator();
    m.addItem(3, "Copy Appearance (Without Text)");
    m.addItem(4, "Copy Appearance (With Text)");
    m.addItem(5, "Paste Appearance", hasCopiedAppear_);
    m.addItem(6, "Use Tooltip Style for All Widgets");
    m.addSeparator();
    m.addItem(7, "Bring to Front");
    m.addItem(8, "Send to Back");
    m.addItem(9, "Group Selected (Ctrl+G)");
    m.addSeparator();
    m.addItem(10, "Show in Graph", linkedNodeId != 0);
    m.addSeparator();
    m.addItem(11, "Delete Widget");

    juce::Component::SafePointer<SceneEditComponent> safeThis(this);
    m.showMenuAsync(juce::PopupMenu::Options(), [safeThis, widgetId, wSnap, linkedNodeId](int r) {
        if (!safeThis || r == 0) return;
        if (r == 1) {
            safeThis->hasCopiedSize_ = true;
            safeThis->copiedW_ = wSnap.w;
            safeThis->copiedH_ = wSnap.h;
            return;
        }
        if (r == 3 || r == 4) {
            safeThis->hasCopiedAppear_ = true;
            safeThis->copiedAppearWithText_ = (r == 4);
            safeThis->copiedAccent_ = wSnap.accentColor;
            safeThis->copiedBg_ = wSnap.bgColor;
            safeThis->copiedTxt_ = wSnap.textColor;
            safeThis->copiedFontSize_ = wSnap.fontSize;
            safeThis->copiedRadius_ = wSnap.cornerRadius;
            safeThis->copiedShadow_ = wSnap.shadowBlur;
            safeThis->copiedLabel_ = wSnap.label;
            return;
        }
        if (r == 10) {
            if (safeThis->onShowNodeInGraph && linkedNodeId != 0)
                safeThis->onShowNodeInGraph(linkedNodeId);
            return;
        }

        std::vector<uint64_t> targets(safeThis->selectedWidgetIds_.begin(), safeThis->selectedWidgetIds_.end());
        if (targets.empty()) targets.push_back(widgetId);

        bool recompile = false;
        {
            std::lock_guard<std::mutex> lock(safeThis->processor_.modelMutex());
            auto& doc = safeThis->processor_.patchDocument();
            if (r == 2 && safeThis->hasCopiedSize_) {
                doc.commitHistoryCheckpoint("Paste Widget Size");
                for (uint64_t id : targets) {
                    if (auto* tw = doc.scene().findWidget(id)) {
                        tw->w = safeThis->copiedW_;
                        tw->h = safeThis->copiedH_;
                    }
                }
            } else if (r == 5 && safeThis->hasCopiedAppear_) {
                doc.commitHistoryCheckpoint("Paste Widget Appearance");
                for (uint64_t id : targets) {
                    if (auto* tw = doc.scene().findWidget(id)) {
                        tw->accentColor = safeThis->copiedAccent_;
                        tw->bgColor = safeThis->copiedBg_;
                        tw->textColor = safeThis->copiedTxt_;
                        tw->fontSize = safeThis->copiedFontSize_;
                        tw->cornerRadius = safeThis->copiedRadius_;
                        tw->shadowBlur = safeThis->copiedShadow_;
                        if (safeThis->copiedAppearWithText_)
                            tw->label = safeThis->copiedLabel_;
                    }
                }
            } else if (r == 6) {
                doc.commitHistoryCheckpoint("Apply Tooltip Style to All Widgets");
                doc.scene().tooltipBgColor = wSnap.bgColor;
                doc.scene().tooltipTextColor = wSnap.textColor;
            } else if (r == 7) {
                doc.bringSceneWidgetToFront(widgetId, true);
            } else if (r == 8) {
                doc.sendSceneWidgetToBack(widgetId, true);
            } else if (r == 9) {
                doc.groupSelectedSceneWidgets(targets, "Panel Group", true);
            } else if (r == 11) {
                for (uint64_t id : targets)
                    doc.removeSceneWidget(id, true);
                safeThis->selectedWidgetId_ = 0;
                safeThis->selectedWidgetIds_.clear();
                recompile = true;
            }
        }
        if (recompile)
            safeThis->processor_.recompileGraph();
        if (safeThis->layersPalette_)
            safeThis->layersPalette_->refreshList();
        safeThis->refreshInspector();
        safeThis->canvasArea_.repaint();
        if (safeThis->onSceneChanged) safeThis->onSceneChanged();
    });
}

void SceneEditComponent::copySelectedWidgets()
{
    widgetClipboard_.clear();
    std::lock_guard<std::mutex> lock(processor_.modelMutex());
    const auto& sc = processor_.patchDocument().scene();
    if (!selectedWidgetIds_.empty()) {
        for (const auto& w : sc.widgets) {
            if (selectedWidgetIds_.contains(w.id))
                widgetClipboard_.push_back(w);
        }
    } else if (selectedWidgetId_ != 0) {
        if (const auto* w = sc.findWidget(selectedWidgetId_))
            widgetClipboard_.push_back(*w);
    }
}

void SceneEditComponent::pasteWidgets()
{
    if (widgetClipboard_.empty())
        return;
    selectedWidgetIds_.clear();
    selectedWidgetId_ = 0;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        auto& doc = processor_.patchDocument();
        doc.commitHistoryCheckpoint("Paste Front Panel Widgets");
        for (auto w : widgetClipboard_) {
            w.id = 0;
            w.x += 16.0f;
            w.y += 16.0f;
            w.binding.dawSlotIndex = -1;
            w.bindingY.dawSlotIndex = -1;
            const uint64_t newId = doc.addSceneWidget(std::move(w), false);
            if (newId != 0) {
                selectedWidgetIds_.insert(newId);
                selectedWidgetId_ = newId;
            }
        }
    }
    processor_.recompileGraph();
    if (layersPalette_) layersPalette_->refreshList();
    refreshInspector();
    canvasArea_.repaint();
    if (onSceneChanged) onSceneChanged();
}

void SceneEditComponent::duplicateSelectedWidgets()
{
    copySelectedWidgets();
    pasteWidgets();
}

void SceneEditComponent::pickWidgetImage()
{
    if (selectedWidgetId_ == 0)
        return;
    lookChooser_ = std::make_unique<juce::FileChooser>(
        "Select Widget Image / Filmstrip", juce::File(), "*.png;*.jpg;*.jpeg;*.webp;*.bmp");
    juce::Component::SafePointer<SceneEditComponent> safeThis(this);
    lookChooser_->launchAsync(
        juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
        [safeThis](const juce::FileChooser& fc) {
            if (!safeThis || safeThis->selectedWidgetId_ == 0) return;
            const auto f = fc.getResult();
            if (!f.existsAsFile()) return;
            {
                std::lock_guard<std::mutex> lock(safeThis->processor_.modelMutex());
                auto& doc = safeThis->processor_.patchDocument();
                if (auto* w = doc.scene().findWidget(safeThis->selectedWidgetId_)) {
                    doc.commitHistoryCheckpoint("Set Widget Image");
                    w->imagePath = f.getFullPathName().toStdString();
                }
            }
            safeThis->refreshInspector();
            safeThis->canvasArea_.repaint();
            if (safeThis->onSceneChanged) safeThis->onSceneChanged();
        });
}

void SceneEditComponent::promptCustomResolution()
{
    float curW = 920.0f, curH = 520.0f;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        curW = processor_.patchDocument().scene().width;
        curH = processor_.patchDocument().scene().height;
    }
    juce::Component::SafePointer<SceneEditComponent> safeThis(this);
    auto* aw = new juce::AlertWindow("Custom Front Panel Size", "Enter panel width and height (px):", juce::MessageBoxIconType::NoIcon, this);
    aw->addTextEditor("w", juce::String(static_cast<int>(curW)), "Width (240..2560):");
    aw->addTextEditor("h", juce::String(static_cast<int>(curH)), "Height (160..1600):");
    aw->addButton("Apply", 1, juce::KeyPress(juce::KeyPress::returnKey));
    aw->addButton("Cancel", 0, juce::KeyPress(juce::KeyPress::escapeKey));
    aw->enterModalState(true, juce::ModalCallbackFunction::create([safeThis, aw](int btn) {
        std::unique_ptr<juce::AlertWindow> holder(aw);
        if (!safeThis || btn != 1) return;
        const float nw = std::clamp(aw->getTextEditorContents("w").getFloatValue(), 240.0f, 2560.0f);
        const float nh = std::clamp(aw->getTextEditorContents("h").getFloatValue(), 160.0f, 1600.0f);
        {
            std::lock_guard<std::mutex> lock(safeThis->processor_.modelMutex());
            auto& doc = safeThis->processor_.patchDocument();
            doc.commitHistoryCheckpoint("Custom Front Panel Size");
            doc.scene().width = nw;
            doc.scene().height = nh;
        }
        safeThis->canvasArea_.repaint();
        if (safeThis->onSceneChanged) safeThis->onSceneChanged();
    }), false);
}

void SceneEditComponent::applySpriteFromPixelEditor(const core::scene::Sprite2DDesc& desc)
{
    nlohmann::json pixArr = nlohmann::json::array();
    for (uint32_t px : desc.pixelsArgb)
        pixArr.push_back(px);
    const nlohmann::json spriteJson = {
        {"gridSize", desc.gridSize},
        {"templateKind", desc.templateKind},
        {"pixelsArgb", std::move(pixArr)}
    };
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        auto& doc = processor_.patchDocument();
        doc.commitHistoryCheckpoint("Apply Pixel Sprite");
        model::NodeModel* target = nullptr;
        for (const auto& n : doc.nodes()) {
            if (n.typeId == "scene2d.sprite") {
                target = doc.findNode(n.id);
                break;
            }
        }
        if (!target) {
            const uint64_t nid = doc.addNode(processor_.registry(), "scene2d.sprite", 240.0f, 180.0f, false);
            target = doc.findNode(nid);
        }
        if (target)
            target->state["pixelSprite"] = spriteJson;
    }
    processor_.recompileGraph();
    canvasArea_.repaint();
    if (onSceneChanged) onSceneChanged();
}

} // namespace plugit::editor
