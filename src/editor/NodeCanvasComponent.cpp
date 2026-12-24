#include "plugit/editor/NodeCanvasComponent.h"
#include "plugit/editor/LayoutMetrics.h"
#include "plugit/editor/PlugitLookAndFeel.h"
#include "plugit/nodes/ContainerNodes6B.h"
#include "plugit/nodes/PolyContainerNode.h"
#include "plugit/nodes/Vst3HostNode.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>

namespace plugit::editor {

NodeCanvasComponent::NodeCanvasComponent(runtime::PlugitAudioProcessor& processor)
    : processor_(processor)
{
    setWantsKeyboardFocus(false);

    statsHud_ = std::make_unique<GraphStatsHudComponent>(processor_, *this);
    addAndMakeVisible(*statsHud_);

    minimap_ = std::make_unique<CanvasMinimapComponent>(processor_, *this);
    addAndMakeVisible(*minimap_);

    bottomDock_ = std::make_unique<CanvasBottomDockComponent>(*this);
    bottomDock_->onToggleFrontPanel = [this]() {
        if (onToggleFrontPanelRequested) onToggleFrontPanelRequested();
    };
    bottomDock_->onToggleInspector = [this]() {
        if (onToggleInspectorRequested) onToggleInspectorRequested();
    };
    bottomDock_->onToggleMinimap = [this]() { setShowMinimap(!showMinimap_); if (onCanvasPrefsChanged) onCanvasPrefsChanged(); };
    bottomDock_->onPrefsChanged = [this]() { if (onCanvasPrefsChanged) onCanvasPrefsChanged(); };
    addAndMakeVisible(*bottomDock_);
}

void NodeCanvasComponent::setShowMinimap(bool show)
{
    showMinimap_ = show;
    if (minimap_) minimap_->setVisible(show);
    syncDockState(dockFrontPanel_, dockInspector_);
    repaint();
}

void NodeCanvasComponent::setShowGraphStats(bool show)
{
    showGraphStats_ = show;
    if (statsHud_) statsHud_->setVisible(show);
    repaint();
}

void NodeCanvasComponent::syncDockState(bool frontPanelVisible, bool inspectorVisible)
{
    dockFrontPanel_ = frontPanelVisible;
    dockInspector_ = inspectorVisible;
    if (bottomDock_)
        bottomDock_->syncFromCanvas(frontPanelVisible, inspectorVisible);
}

uint64_t NodeCanvasComponent::primarySelectedNodeId() const noexcept
{
    return selectedNodeIds_.empty() ? 0 : *selectedNodeIds_.begin();
}

juce::Point<float> NodeCanvasComponent::viewportCenterWorld() const noexcept
{
    return screenToWorld({static_cast<float>(getWidth()) * 0.5f, static_cast<float>(getHeight()) * 0.5f});
}

void NodeCanvasComponent::notifySelectionChanged()
{
    if (onSelectionChanged) onSelectionChanged();
}

model::PatchDocument& NodeCanvasComponent::activeDocument() noexcept
{
    auto* cur = &processor_.patchDocument();
    for (size_t i = 0; i < subgraphStack_.size(); ++i) {
        if (auto* nm = cur->findNode(subgraphStack_[i]); nm && nm->subgraph) cur = nm->subgraph.get();
        else { subgraphStack_.resize(i); break; }
    }
    return *cur;
}

const model::PatchDocument& NodeCanvasComponent::activeDocument() const noexcept
{
    const auto* cur = &processor_.patchDocument();
    for (uint64_t id : subgraphStack_) {
        if (const auto* nm = cur->findNode(id); nm && nm->subgraph) cur = nm->subgraph.get();
        else break;
    }
    return *cur;
}

void NodeCanvasComponent::exitToRoot()
{
    if (subgraphStack_.empty()) return;
    subgraphStack_.clear();
    selectedNodeIds_.clear();
    resetView();
    if (onSubgraphChanged) onSubgraphChanged();
    notifySelectionChanged();
}

void NodeCanvasComponent::stepUpSubgraph()
{
    if (subgraphStack_.empty()) return;
    subgraphStack_.pop_back();
    selectedNodeIds_.clear();
    resetView();
    if (onSubgraphChanged) onSubgraphChanged();
    notifySelectionChanged();
}

void NodeCanvasComponent::popSubgraphToDepth(size_t depth)
{
    if (depth >= subgraphStack_.size()) return;
    subgraphStack_.resize(depth);
    selectedNodeIds_.clear();
    resetView();
    if (onSubgraphChanged) onSubgraphChanged();
    notifySelectionChanged();
}

void NodeCanvasComponent::encapsulateSelectedIntoSubgraph()
{
    std::vector<uint64_t> ids(selectedNodeIds_.begin(), selectedNodeIds_.end());
    if (ids.empty()) return;
    uint64_t newGroupId = 0;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        newGroupId = activeDocument().encapsulateSelectionIntoSubgraph(
            ids, processor_.registry(), "Subgraph", true);
    }
    if (newGroupId != 0) {
        selectedNodeIds_.clear();
        selectedNodeIds_.insert(newGroupId);
        processor_.recompileGraph();
        notifySelectionChanged();
        if (onGraphChanged) onGraphChanged();
        repaint();
    }
}

void NodeCanvasComponent::encapsulateSelectedIntoModule()
{
    std::vector<uint64_t> ids(selectedNodeIds_.begin(), selectedNodeIds_.end());
    if (ids.empty()) return;
    uint64_t newGroupId = 0;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        newGroupId = activeDocument().encapsulateSelectionIntoModule(
            ids, processor_.registry(), "Module", true);
    }
    if (newGroupId != 0) {
        selectedNodeIds_.clear();
        selectedNodeIds_.insert(newGroupId);
        processor_.recompileGraph();
        notifySelectionChanged();
        if (onGraphChanged) onGraphChanged();
        repaint();
    }
}

std::vector<juce::String> NodeCanvasComponent::breadcrumbSegments() const
{
    std::vector<juce::String> segs;
    segs.emplace_back("Root");
    const auto* cur = &processor_.patchDocument();
    for (uint64_t id : subgraphStack_) {
        if (const auto* nm = cur->findNode(id); nm && nm->subgraph) {
            segs.emplace_back(nm->label);
            cur = nm->subgraph.get();
        } else break;
    }
    return segs;
}

juce::String NodeCanvasComponent::breadcrumbString() const
{
    juce::String s = "Root";
    const auto* cur = &processor_.patchDocument();
    for (uint64_t id : subgraphStack_) {
        if (const auto* nm = cur->findNode(id); nm && nm->subgraph) {
            s += "  >  " + juce::String(nm->label);
            cur = nm->subgraph.get();
        } else break;
    }
    return s;
}

NodeLayoutInfo NodeCanvasComponent::computeVisualNodeLayout(
    const model::NodeModel& node, const model::PatchDocument* ownerDoc, bool forceShowHidden) const
{
    auto layout = computeNodeLayout(node, ownerDoc, forceShowHidden);
    const auto it = visualNodePositions_.find(node.id);
    if (it == visualNodePositions_.end())
        return layout;
    const float dx = it->second.x - node.x;
    const float dy = it->second.y - node.y;
    if (std::abs(dx) < 0.01f && std::abs(dy) < 0.01f)
        return layout;
    layout.bounds.translate(dx, dy);
    layout.closeButton.translate(dx, dy);
    layout.bypassBadge.translate(dx, dy);
    layout.hiddenDotsBadge.translate(dx, dy);
    layout.inlineEditorBounds.translate(dx, dy);
    for (auto& port : layout.ports)
        port.center += {dx, dy};
    for (auto& pm : layout.params)
        pm.barBounds.translate(dx, dy);
    return layout;
}

std::optional<juce::Point<float>> NodeCanvasComponent::visualNodePosition(uint64_t nodeId) const
{
    if (const auto it = visualNodePositions_.find(nodeId); it != visualNodePositions_.end())
        return it->second;
    return std::nullopt;
}

void NodeCanvasComponent::snapCameraImmediate()
{
    zoom_ = targetZoom_;
    panOffset_ = targetPanOffset_;
    cameraAnimating_ = false;
    syncInlineNodeComponents();
}

void NodeCanvasComponent::syncInlineNodeComponents()
{
    struct TargetSlot {
        uint64_t nodeId = 0;
        juce::Rectangle<int> screenBounds;
    };
    std::vector<TargetSlot> desired;
    const bool zoomAllows = (zoom_ >= 0.45f) && isVisible();
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        const auto& doc = activeDocument();
        for (const auto& node : doc.nodes()) {
            if (node.typeId != "datit.vm" || node.viewMode == model::NodeViewMode::Compact)
                continue;
            const bool expanded = node.state.is_object() && node.state.value("datitLiveExpanded", false);
            if (!expanded)
                continue;
            const auto layout = computeVisualNodeLayout(node, &doc, false);
            const auto wb = layout.inlineEditorBounds;
            if (wb.getWidth() < 80.0f || wb.getHeight() < 80.0f)
                continue;
            const int sx = static_cast<int>(std::lround(wb.getX() * zoom_ + panOffset_.x));
            const int sy = static_cast<int>(std::lround(wb.getY() * zoom_ + panOffset_.y));
            const int sw = std::max(1, static_cast<int>(std::lround(wb.getWidth() * zoom_)));
            const int sh = std::max(1, static_cast<int>(std::lround(wb.getHeight() * zoom_)));
            desired.push_back({node.id, juce::Rectangle<int>(sx, sy, sw, sh)});
        }
    }

    std::unordered_set<uint64_t> keep;
    keep.reserve(desired.size());
    for (const auto& t : desired) keep.insert(t.nodeId);

    // 7.71: the recorder shows a compact strip whenever the node is wide
    // enough, with the same zoom/LOD rules as the Datit live view.
    std::vector<TargetSlot> recorderSlots;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        const auto& doc = activeDocument();
        for (const auto& node : doc.nodes()) {
            if (node.typeId != "util.recorder" || node.viewMode == model::NodeViewMode::Compact)
                continue;
            const auto layout = computeVisualNodeLayout(node, &doc, false);
            const auto wb = layout.inlineEditorBounds;
            if (wb.getWidth() < 160.0f || wb.getHeight() < 80.0f)
                continue;
            const int sx = static_cast<int>(std::lround(wb.getX() * zoom_ + panOffset_.x));
            const int sy = static_cast<int>(std::lround(wb.getY() * zoom_ + panOffset_.y));
            const int sw = std::max(1, static_cast<int>(std::lround(wb.getWidth() * zoom_)));
            const int sh = std::max(1, static_cast<int>(std::lround(wb.getHeight() * zoom_)));
            recorderSlots.push_back({node.id, juce::Rectangle<int>(sx, sy, sw, sh)});
        }
    }

    std::unordered_set<uint64_t> keepRecorder;
    for (const auto& t : recorderSlots) keepRecorder.insert(t.nodeId);
    for (auto it = inlineRecorderViews_.begin(); it != inlineRecorderViews_.end();) {
        if (!keepRecorder.contains(it->first)) {
            removeChildComponent(it->second.get());
            it = inlineRecorderViews_.erase(it);
        } else {
            ++it;
        }
    }
    for (const auto& t : recorderSlots) {
        auto& ptr = inlineRecorderViews_[t.nodeId];
        if (!ptr) {
            ptr = std::make_unique<InlineRecorderNodeView>(processor_, t.nodeId);
            addChildComponent(*ptr);
        }
        if (ptr->getBounds() != t.screenBounds)
            ptr->setBounds(t.screenBounds);
        const bool vis = zoomAllows && !t.screenBounds.isEmpty();
        if (ptr->isVisible() != vis)
            ptr->setVisible(vis);
    }

    // 7.99: util.audio_player inline waveform + transport strip
    std::vector<TargetSlot> playerSlots;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        const auto& doc = activeDocument();
        for (const auto& node : doc.nodes()) {
            if (node.typeId != "util.audio_player" || node.viewMode == model::NodeViewMode::Compact)
                continue;
            const auto layout = computeVisualNodeLayout(node, &doc, false);
            const auto wb = layout.inlineEditorBounds;
            if (wb.getWidth() < 200.0f || wb.getHeight() < 90.0f)
                continue;
            const int sx = static_cast<int>(std::lround(wb.getX() * zoom_ + panOffset_.x));
            const int sy = static_cast<int>(std::lround(wb.getY() * zoom_ + panOffset_.y));
            const int sw = std::max(1, static_cast<int>(std::lround(wb.getWidth() * zoom_)));
            const int sh = std::max(1, static_cast<int>(std::lround(wb.getHeight() * zoom_)));
            playerSlots.push_back({node.id, juce::Rectangle<int>(sx, sy, sw, sh)});
        }
    }

    std::unordered_set<uint64_t> keepPlayer;
    for (const auto& t : playerSlots) keepPlayer.insert(t.nodeId);
    for (auto it = inlineAudioPlayerViews_.begin(); it != inlineAudioPlayerViews_.end();) {
        if (!keepPlayer.contains(it->first)) {
            removeChildComponent(it->second.get());
            it = inlineAudioPlayerViews_.erase(it);
        } else {
            ++it;
        }
    }
    for (const auto& t : playerSlots) {
        auto& ptr = inlineAudioPlayerViews_[t.nodeId];
        if (!ptr) {
            ptr = std::make_unique<InlineAudioPlayerNodeView>(processor_, t.nodeId);
            ptr->onRequestLoadFile = [this](uint64_t nid) { openAssetPickerForNode(nid); };
            addChildComponent(*ptr);
        }
        if (ptr->getBounds() != t.screenBounds)
            ptr->setBounds(t.screenBounds);
        const bool vis = zoomAllows && !t.screenBounds.isEmpty();
        if (ptr->isVisible() != vis)
            ptr->setVisible(vis);
    }

    auto syncTypedViews = [&](std::string_view typeId, float minW, float minH, auto& viewMap, auto&& factoryFn) {
        std::vector<TargetSlot> slots;
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            const auto& doc = activeDocument();
            for (const auto& node : doc.nodes()) {
                if (node.typeId != typeId || node.viewMode == model::NodeViewMode::Compact)
                    continue;
                const auto layout = computeVisualNodeLayout(node, &doc, false);
                const auto wb = layout.inlineEditorBounds;
                if (wb.getWidth() < minW || wb.getHeight() < minH)
                    continue;
                const int sx = static_cast<int>(std::lround(wb.getX() * zoom_ + panOffset_.x));
                const int sy = static_cast<int>(std::lround(wb.getY() * zoom_ + panOffset_.y));
                const int sw = std::max(1, static_cast<int>(std::lround(wb.getWidth() * zoom_)));
                const int sh = std::max(1, static_cast<int>(std::lround(wb.getHeight() * zoom_)));
                slots.push_back({node.id, juce::Rectangle<int>(sx, sy, sw, sh)});
            }
        }
        std::unordered_set<uint64_t> keepIds;
        for (const auto& t : slots) keepIds.insert(t.nodeId);
        for (auto it = viewMap.begin(); it != viewMap.end();) {
            if (!keepIds.contains(it->first)) {
                removeChildComponent(it->second.get());
                it = viewMap.erase(it);
            } else {
                ++it;
            }
        }
        for (const auto& t : slots) {
            auto& ptr = viewMap[t.nodeId];
            if (!ptr) {
                ptr = factoryFn(t.nodeId);
                addChildComponent(*ptr);
            }
            if (ptr->getBounds() != t.screenBounds)
                ptr->setBounds(t.screenBounds);
            const bool vis = zoomAllows && !t.screenBounds.isEmpty();
            if (ptr->isVisible() != vis)
                ptr->setVisible(vis);
        }
    };

    syncTypedViews("flt.linear_phase_eq", 160.0f, 80.0f, inlineEqViews_,
                   [this](uint64_t nid) { return std::make_unique<InlineLinearPhaseEqView>(processor_, nid); });
    syncTypedViews("fx.stretch_pitch", 140.0f, 50.0f, inlineStretchViews_,
                   [this](uint64_t nid) { return std::make_unique<InlineStretchNodeView>(processor_, nid); });
    syncTypedViews("fx.neural_amp", 140.0f, 60.0f, inlineNeuralViews_,
                   [this](uint64_t nid) {
                       auto v = std::make_unique<InlineNeuralNodeView>(processor_, nid);
                       v->onRequestLoadModel = [this](uint64_t id) { openAssetPickerForNode(id); };
                       return v;
                   });
    syncTypedViews("ml.onnx_runtime", 160.0f, 70.0f, inlineOnnxViews_,
                   [this](uint64_t nid) {
                       auto v = std::make_unique<InlineOnnxNodeView>(processor_, nid);
                       v->onRequestLoadModel = [this](uint64_t id) { openAssetPickerForNode(id); };
                       return v;
                   });
    syncTypedViews("gen.multisampler", 160.0f, 60.0f, inlineMultisamplerViews_,
                   [this](uint64_t nid) {
                       auto v = std::make_unique<InlineMultisamplerNodeView>(processor_, nid);
                       v->onRequestLoadLibrary = [this](uint64_t id) { openAssetPickerForNode(id); };
                       v->onRequestOpenZoneEditor = [this](uint64_t id) { openZoneEditorForNode(id); };
                       return v;
                   });
    syncTypedViews("ara.clip_reader", 168.0f, 68.0f, inlineAraViews_,
                   [this](uint64_t nid) { return std::make_unique<InlineAraNodeView>(processor_, nid); });

    for (auto it = inlineDatitViews_.begin(); it != inlineDatitViews_.end();) {
        if (!keep.contains(it->first)) {
            removeChildComponent(it->second.get());
            it = inlineDatitViews_.erase(it);
        } else {
            ++it;
        }
    }

    for (const auto& t : desired) {
        auto& ptr = inlineDatitViews_[t.nodeId];
        if (!ptr) {
            ptr = std::make_unique<InlineDatitNodeView>(processor_, t.nodeId);
            const uint64_t nid = t.nodeId;
            ptr->onPopOutToIde = [this](uint64_t id) {
                if (onOpenDatitIdeForNode) onOpenDatitIdeForNode(id);
            };
            ptr->onCollapseRequested = [this, nid](uint64_t) {
                {
                    std::lock_guard<std::mutex> lock(processor_.modelMutex());
                    if (auto* nm = activeDocument().findNodeRecursive(nid)) {
                        if (!nm->state.is_object()) nm->state = nlohmann::json::object();
                        nm->state["datitLiveExpanded"] = false;
                    }
                }
                syncInlineNodeComponents();
                repaint();
            };
            ptr->onGraphOrSourceChanged = [this]() {
                if (onGraphChanged) onGraphChanged();
                repaint();
            };
            addChildComponent(*ptr);
        } else {
            ptr->syncFromModelIfNeeded();
        }
        if (ptr->getBounds() != t.screenBounds)
            ptr->setBounds(t.screenBounds);
        const bool vis = zoomAllows && !t.screenBounds.isEmpty();
        if (ptr->isVisible() != vis)
            ptr->setVisible(vis);
    }

    if (statsHud_) statsHud_->toFront(false);
    if (minimap_) minimap_->toFront(false);
    if (bottomDock_) bottomDock_->toFront(false);
}

bool NodeCanvasComponent::tickAnimations(float dtSec)
{
    const float clampedDt = std::clamp(dtSec, 0.001f, 0.05f);
    const float posAlpha = 1.0f - std::exp(-28.0f * clampedDt);
    const float camAlpha = 1.0f - std::exp(-18.0f * clampedDt);
    const float hoverAlpha = 1.0f - std::exp(-14.0f * clampedDt);
    bool anyChanged = false;

    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        const auto& nodes = activeDocument().nodes();
        std::unordered_set<uint64_t> liveIds;
        liveIds.reserve(nodes.size());

        for (const auto& node : nodes) {
            liveIds.insert(node.id);
            const juce::Point<float> logicalPos(node.x, node.y);
            auto [it, inserted] = visualNodePositions_.emplace(node.id, logicalPos);
            if (!inserted) {
                const float dx = logicalPos.x - it->second.x;
                const float dy = logicalPos.y - it->second.y;
                if (std::abs(dx) > 0.15f || std::abs(dy) > 0.15f) {
                    it->second.x += dx * posAlpha;
                    it->second.y += dy * posAlpha;
                    anyChanged = true;
                } else if (it->second != logicalPos) {
                    it->second = logicalPos;
                    anyChanged = true;
                }
            }

            const float targetHover = (node.id == hoveredNodeId_) ? 1.0f : 0.0f;
            float& hv = nodeHoverAlpha_[node.id];
            if (std::abs(targetHover - hv) > 0.01f) {
                hv += (targetHover - hv) * hoverAlpha;
                anyChanged = true;
            } else if (hv != targetHover) {
                hv = targetHover;
                anyChanged = true;
            }
        }

        for (auto it = visualNodePositions_.begin(); it != visualNodePositions_.end();) {
            if (!liveIds.contains(it->first)) it = visualNodePositions_.erase(it);
            else ++it;
        }
        for (auto it = nodeHoverAlpha_.begin(); it != nodeHoverAlpha_.end();) {
            if (!liveIds.contains(it->first)) it = nodeHoverAlpha_.erase(it);
            else ++it;
        }
    }

    bool zoomUpdated = false;
    if (cameraAnimating_) {
        const float dz = targetZoom_ - zoom_;
        const float dpx = targetPanOffset_.x - panOffset_.x;
        const float dpy = targetPanOffset_.y - panOffset_.y;
        if (std::abs(dz) > 0.0008f || std::abs(dpx) > 0.2f || std::abs(dpy) > 0.2f) {
            zoom_ += dz * camAlpha;
            panOffset_.x += dpx * camAlpha;
            panOffset_.y += dpy * camAlpha;
            anyChanged = true;
            zoomUpdated = true;
        } else {
            zoom_ = targetZoom_;
            panOffset_ = targetPanOffset_;
            cameraAnimating_ = false;
            anyChanged = true;
            zoomUpdated = true;
        }
    }

    if (zoomUpdated && bottomDock_)
        bottomDock_->syncFromCanvas(dockFrontPanel_, dockInspector_);
    if (anyChanged || zoomUpdated)
        syncInlineNodeComponents();
    return anyChanged;
}

void NodeCanvasComponent::resetView()
{
    targetPanOffset_ = {24.0f, 24.0f};
    targetZoom_ = 0.85f;
    cameraAnimating_ = true;
    syncDockState(dockFrontPanel_, dockInspector_);
    repaint();
}

void NodeCanvasComponent::setZoomCentered(float newZoom)
{
    const auto center = juce::Point<float>(static_cast<float>(getWidth()) * 0.5f, static_cast<float>(getHeight()) * 0.5f);
    const auto worldBefore = screenToWorld(center);
    zoom_ = std::clamp(newZoom, 0.35f, 2.20f);
    panOffset_ = center - worldBefore * zoom_;
    targetZoom_ = zoom_;
    targetPanOffset_ = panOffset_;
    cameraAnimating_ = false;
    syncInlineNodeComponents();
    repaint();
}

void NodeCanvasComponent::centerViewOnWorld(float wx, float wy)
{
    targetPanOffset_ = {
        static_cast<float>(getWidth()) * 0.5f - wx * targetZoom_,
        static_cast<float>(getHeight()) * 0.5f - wy * targetZoom_
    };
    cameraAnimating_ = true;
    repaint();
}

void NodeCanvasComponent::fitAllNodes()
{
    std::lock_guard<std::mutex> lock(processor_.modelMutex());
    const auto& doc = activeDocument();
    if (doc.nodes().empty()) { resetView(); return; }
    float minX = 1.0e6f, minY = 1.0e6f, maxX = -1.0e6f, maxY = -1.0e6f;
    for (const auto& n : doc.nodes()) {
        const auto b = computeNodeLayout(n).bounds;
        minX = std::min(minX, b.getX()); minY = std::min(minY, b.getY());
        maxX = std::max(maxX, b.getRight()); maxY = std::max(maxY, b.getBottom());
    }
    const float gw = std::max(200.0f, maxX - minX + 80.0f);
    const float gh = std::max(160.0f, maxY - minY + 110.0f);
    const float vw = static_cast<float>(std::max(200, getWidth() - 40));
    const float vh = static_cast<float>(std::max(160, getHeight() - 60));
    targetZoom_ = std::clamp(std::min(vw / gw, vh / gh), 0.35f, 1.35f);
    targetPanOffset_ = {
        static_cast<float>(getWidth()) * 0.5f - ((minX + maxX) * 0.5f) * targetZoom_,
        static_cast<float>(getHeight()) * 0.5f - ((minY + maxY) * 0.5f) * targetZoom_
    };
    cameraAnimating_ = true;
    syncDockState(dockFrontPanel_, dockInspector_);
    repaint();
}

juce::Point<float> NodeCanvasComponent::screenToWorld(juce::Point<float> s) const noexcept
{
    return {(s.x - panOffset_.x) / zoom_, (s.y - panOffset_.y) / zoom_};
}

juce::Path NodeCanvasComponent::makeBezierCable(juce::Point<float> a, juce::Point<float> b, float tension)
{
    const float bend = 1.0f - std::clamp(tension, 0.0f, 1.0f);
    const float dx = std::max(14.0f, std::abs(b.x - a.x) * 0.48f) * bend;
    juce::Path path;
    path.startNewSubPath(a);
    if (bend <= 0.05f)
        path.lineTo(b);
    else
        path.cubicTo(a.x + dx, a.y, b.x - dx, b.y, b.x, b.y);
    return path;
}

juce::Path NodeCanvasComponent::makeRoutedCable(const std::vector<juce::Point<float>>& pts, float tension, int routingMode)
{
    juce::Path path;
    if (pts.size() < 2) return path;
    path.startNewSubPath(pts.front());
    const float bend = 1.0f - std::clamp(tension, 0.0f, 1.0f);
    for (size_t i = 0; i + 1 < pts.size(); ++i) {
        const auto a = pts[i];
        const auto b = pts[i + 1];
        if (routingMode == 2) {
            // Orthogonal Bus (Manhattan 90-degree rounded routing)
            const float midX = 0.5f * (a.x + b.x);
            const float r = std::min({10.0f, std::abs(midX - a.x), std::abs(b.y - a.y) * 0.5f});
            if (r > 1.5f) {
                const float dirX = (midX >= a.x) ? 1.0f : -1.0f;
                const float dirY = (b.y >= a.y) ? 1.0f : -1.0f;
                path.lineTo(midX - dirX * r, a.y);
                path.quadraticTo(midX, a.y, midX, a.y + dirY * r);
                path.lineTo(midX, b.y - dirY * r);
                path.quadraticTo(midX, b.y, midX + dirX * r, b.y);
                path.lineTo(b);
            } else {
                path.lineTo(midX, a.y);
                path.lineTo(midX, b.y);
                path.lineTo(b);
            }
        } else if (routingMode == 1 || bend <= 0.05f) {
            path.lineTo(b);
        } else {
            const float dx = std::max(18.0f, std::abs(b.x - a.x) * 0.46f) * bend;
            path.cubicTo(a.x + dx, a.y, b.x - dx, b.y, b.x, b.y);
        }
    }
    return path;
}

void NodeCanvasComponent::saveCanvasBookmark(int slot, const std::string& label)
{
    if (slot < 0 || slot >= 4) return;
    model::CanvasBookmark bm;
    bm.name = label.empty() ? ("View " + std::to_string(slot + 1)) : label;
    bm.panX = targetPanOffset_.x;
    bm.panY = targetPanOffset_.y;
    bm.zoom = targetZoom_;
    bm.valid = true;
    std::lock_guard<std::mutex> lock(processor_.modelMutex());
    activeDocument().setCanvasBookmark(slot, std::move(bm));
}

bool NodeCanvasComponent::jumpToCanvasBookmark(int slot)
{
    model::CanvasBookmark copy;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        const auto* bm = activeDocument().canvasBookmark(slot);
        if (!bm || !bm->valid) return false;
        copy = *bm;
    }
    targetPanOffset_ = {copy.panX, copy.panY};
    targetZoom_ = std::clamp(copy.zoom, 0.35f, 2.20f);
    cameraAnimating_ = true;
    repaint();
    return true;
}

std::vector<uint64_t> NodeCanvasComponent::selectedNodeIdsVector() const
{
    return std::vector<uint64_t>(selectedNodeIds_.begin(), selectedNodeIds_.end());
}

void NodeCanvasComponent::paintWirelessBusLinks(juce::Graphics& g, const model::PatchDocument& doc) const
{
    auto isBusType = [](const std::string& tid) {
        return tid == "util.bus_send" || tid == "util.bus_receive"
            || tid == "data.send" || tid == "data.receive"
            || tid == "route.send" || tid == "route.receive";
    };
    const uint64_t focusId = hoveredNodeId_ != 0 ? hoveredNodeId_ : primarySelectedNodeId();
    if (focusId == 0) return;
    const auto* focusNode = doc.findNode(focusId);
    if (!focusNode || !isBusType(focusNode->typeId)) return;

    const auto busChanOf = [](const model::NodeModel& n) -> int {
        for (const char* k : {"channel", "bus", "index", "id"}) {
            if (const auto it = n.params.find(k); it != n.params.end())
                return static_cast<int>(std::round(it->second));
        }
        return 0;
    };
    const int targetCh = busChanOf(*focusNode);
    const auto fCenter = computeVisualNodeLayout(*focusNode, &doc, false).bounds.getCentre();
    for (const auto& other : doc.nodes()) {
        if (other.id == focusNode->id || !isBusType(other.typeId)) continue;
        if (busChanOf(other) != targetCh) continue;
        const auto oCenter = computeVisualNodeLayout(other, &doc, false).bounds.getCentre();
        juce::Path arc;
        arc.startNewSubPath(fCenter);
        arc.quadraticTo(0.5f * (fCenter.x + oCenter.x), std::min(fCenter.y, oCenter.y) - 42.0f, oCenter.x, oCenter.y);
        const float dashes[] = {6.0f, 5.0f};
        juce::Path dashed;
        juce::PathStrokeType(1.8f).createDashedStroke(dashed, arc, dashes, 2);
        g.setColour(theme::live(ThemeToken::MainAccent).withAlpha(0.65f));
        g.fillPath(dashed);
    }
}

void NodeCanvasComponent::promptBatchSwapNodesOfType(const std::string& fromTypeId)
{
    auto* aw = new juce::AlertWindow(
        "Batch Swap All Nodes",
        "Replace every '" + juce::String(fromTypeId) + "' node with typeId:",
        juce::AlertWindow::NoIcon, this);
    aw->addTextEditor("toType", fromTypeId, "Target Type ID:");
    aw->addButton("Swap All", 1, juce::KeyPress(juce::KeyPress::returnKey));
    aw->addButton("Cancel", 0, juce::KeyPress(juce::KeyPress::escapeKey));
    juce::Component::SafePointer<NodeCanvasComponent> safeThis(this);
    aw->enterModalState(true, juce::ModalCallbackFunction::create([safeThis, aw, fromTypeId](int res) {
        std::unique_ptr<juce::AlertWindow> holder(aw);
        if (!safeThis || res != 1) return;
        const auto target = aw->getTextEditorContents("toType").trim().toStdString();
        if (target.empty() || target == fromTypeId) return;
        size_t count = 0;
        {
            std::lock_guard<std::mutex> lock(safeThis->processor_.modelMutex());
            count = safeThis->activeDocument().batchSwapNodesByType(fromTypeId, target, safeThis->processor_.registry(), true);
        }
        if (count > 0) {
            safeThis->selectedNodeIds_.clear();
            safeThis->processor_.recompileGraph();
            safeThis->notifySelectionChanged();
            if (safeThis->onGraphChanged) safeThis->onGraphChanged();
            safeThis->repaint();
        }
    }), false);
}

std::vector<juce::Point<float>> NodeCanvasComponent::cablePolylinePoints(
    const model::PatchDocument& doc, const model::CableModel& cable) const
{
    std::vector<juce::Point<float>> pts;
    const auto* src = doc.findNode(cable.srcNodeId);
    const auto* dst = doc.findNode(cable.dstNodeId);
    if (!src || !dst) return pts;

    const bool revealAll = (dragMode_ == DragMode::DrawCable);
    const auto srcLayout = computeVisualNodeLayout(*src, &doc, revealAll);
    const auto dstLayout = computeVisualNodeLayout(*dst, &doc, revealAll);

    juce::Point<float> pA, pB;
    bool okA = false, okB = false;
    for (const auto& p : srcLayout.ports)
        if (p.isOutput && p.localIndex == cable.srcPort) { pA = p.center; okA = true; break; }
    for (const auto& p : dstLayout.ports)
        if (!p.isOutput && p.localIndex == cable.dstPort) { pB = p.center; okB = true; break; }
    if (!okA || !okB) return pts;

    pts.push_back(pA);
    for (const auto& j : cable.joints)
        pts.emplace_back(j.x, j.y);
    // Route through any CableTie bundling this cable using parallel ribbon spacing
    for (const auto& tie : doc.cableTies()) {
        const auto tit = std::find(tie.cableIds.begin(), tie.cableIds.end(), cable.id);
        if (tit != tie.cableIds.end()) {
            const size_t slotIdx = static_cast<size_t>(std::distance(tie.cableIds.begin(), tit));
            const float off = (static_cast<float>(slotIdx) - 0.5f * static_cast<float>(tie.cableIds.size() - 1)) * 5.0f;
            const float tx = tie.x + (tie.vertical ? 0.0f : off);
            const float ty = tie.y + (tie.vertical ? off : 0.0f);
            pts.emplace_back(tx, ty);
        }
    }
    pts.push_back(pB);
    return pts;
}

std::optional<NodeCanvasComponent::PortHit> NodeCanvasComponent::hitTestPort(juce::Point<float> worldPos) const
{
    const float hitR = kPortRadius + 5.5f;
    const auto& doc = activeDocument();
    const bool reveal = (dragMode_ == DragMode::DrawCable);
    for (const auto& node : doc.nodes()) {
        const auto layout = computeVisualNodeLayout(node, &doc, reveal);
        for (const auto& port : layout.ports) {
            if (port.center.getDistanceFrom(worldPos) <= hitR)
                return PortHit{node.id, port.localIndex, port.isOutput, port.type, port.center};
        }
    }
    return std::nullopt;
}

std::optional<NodeCanvasComponent::JointHit> NodeCanvasComponent::hitTestCableJoint(juce::Point<float> worldPos) const
{
    const auto& doc = activeDocument();
    for (const auto& cable : doc.cables()) {
        for (const auto& j : cable.joints) {
            const juce::Point<float> jp(j.x, j.y);
            if (jp.getDistanceFrom(worldPos) <= 10.0f)
                return JointHit{cable.id, j.id, j.isBranchRing, jp};
        }
    }
    return std::nullopt;
}

std::optional<NodeCanvasComponent::TieHit> NodeCanvasComponent::hitTestCableTie(juce::Point<float> worldPos) const
{
    for (const auto& tie : activeDocument().cableTies()) {
        const juce::Point<float> tp(tie.x, tie.y);
        if (tp.getDistanceFrom(worldPos) <= 12.0f)
            return TieHit{tie.id, tp};
    }
    return std::nullopt;
}

uint64_t NodeCanvasComponent::hitTestCable(juce::Point<float> worldPos) const
{
    const auto& doc = activeDocument();
    for (const auto& cable : doc.cables()) {
        const auto pts = cablePolylinePoints(doc, cable);
        if (pts.size() < 2) continue;
        juce::Point<float> nearest;
        makeRoutedCable(pts, cableTension_, cableRoutingMode_).getNearestPoint(worldPos, nearest);
        if (nearest.getDistanceFrom(worldPos) <= 9.0f)
            return cable.id;
    }
    return 0;
}

void NodeCanvasComponent::deleteSelected(bool deleteFrameContents)
{
    bool mutated = false;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        auto& doc = activeDocument();
        if (!selectedNodeIds_.empty()) {
            doc.commitHistoryCheckpoint("Delete Selected Nodes");
            for (const uint64_t id : selectedNodeIds_)
                doc.removeNode(id, false);
            selectedNodeIds_.clear();
            mutated = true;
        } else if (activeFrameId_ != 0) {
            mutated = doc.removeGroupFrame(activeFrameId_, true, deleteFrameContents);
            activeFrameId_ = 0;
        }
    }
    if (!mutated) return;
    processor_.recompileGraph();
    notifySelectionChanged();
    if (onGraphChanged) onGraphChanged();
    repaint();
}

void NodeCanvasComponent::toggleBypassSelected()
{
    if (selectedNodeIds_.empty()) return;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        auto& doc = activeDocument();
        doc.commitHistoryCheckpoint();
        for (const uint64_t id : selectedNodeIds_) {
            if (const auto* n = doc.findNode(id))
                doc.setNodeBypassed(id, !n->bypassed, false);
        }
    }
    processor_.recompileGraph();
    if (onGraphChanged) onGraphChanged();
    repaint();
}

void NodeCanvasComponent::selectAll()
{
    selectedNodeIds_.clear();
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        for (const auto& n : activeDocument().nodes())
            selectedNodeIds_.insert(n.id);
    }
    notifySelectionChanged();
    repaint();
}

void NodeCanvasComponent::copySelected()
{
    if (selectedNodeIds_.empty()) return;
    std::lock_guard<std::mutex> lock(processor_.modelMutex());
    std::vector<uint64_t> ids(selectedNodeIds_.begin(), selectedNodeIds_.end());
    clipboard_ = activeDocument().exportSelectionJson(ids);
    setSharedClipboard(clipboard_);
    if (clipboard_.is_object())
        juce::SystemClipboard::copyTextToClipboard(clipboard_.dump());
}

void NodeCanvasComponent::pasteClipboard()
{
    const nlohmann::json* srcClip = nullptr;
    if (clipboard_.is_object() && clipboard_.contains("nodes"))
        srcClip = &clipboard_;
    else if (getSharedClipboard().is_object() && getSharedClipboard().contains("nodes"))
        srcClip = &getSharedClipboard();

    nlohmann::json parsedSys;
    if (srcClip == nullptr) {
        const auto txt = juce::SystemClipboard::getTextFromClipboard().toStdString();
        if (!txt.empty() && txt.front() == '{') {
            parsedSys = nlohmann::json::parse(txt, nullptr, false);
            if (parsedSys.is_object() && parsedSys.contains("nodes"))
                srcClip = &parsedSys;
        }
    }
    if (srcClip == nullptr) return;

    std::vector<uint64_t> spawned;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        spawned = activeDocument().importSelectionJson(*srcClip, processor_.registry(), 36.0f, 36.0f, true);
    }
    if (!spawned.empty()) {
        selectedNodeIds_.clear();
        for (uint64_t id : spawned) selectedNodeIds_.insert(id);
        processor_.recompileGraph();
        notifySelectionChanged();
        if (onGraphChanged) onGraphChanged();
        repaint();
    }
}

void NodeCanvasComponent::duplicateSelected()
{
    copySelected();
    pasteClipboard();
}

void NodeCanvasComponent::resized()
{
    if (statsHud_)
        statsHud_->setBounds(getWidth() - 216, 12, 204, statsHud_->getHeight() > 40 ? 172 : 28);
    if (minimap_)
        minimap_->setBounds(getWidth() - 188, getHeight() - 114, 174, 100);
    if (bottomDock_) {
        const int dw = bottomDock_->isCollapsed() ? 92 : 656;
        bottomDock_->setBounds(std::max(12, (getWidth() - dw) / 2), getHeight() - 42, std::min(dw, getWidth() - 24), 32);
    }
    syncInlineNodeComponents();
}

void NodeCanvasComponent::paintCablesAndTies(juce::Graphics& g, const model::PatchDocument& doc) const
{
    const bool anySel = !selectedNodeIds_.empty();
    for (const auto& cable : doc.cables()) {
        const auto pts = cablePolylinePoints(doc, cable);
        if (pts.size() < 2) continue;

        const bool spliceTarget = (dragDropActive_ && cable.id == dropSpliceCableId_);
        const bool hoveredCable = (cable.id == hoveredCableId_);
        const bool connectedToSel = !anySel || selectedNodeIds_.contains(cable.srcNodeId) || selectedNodeIds_.contains(cable.dstNodeId);
        float alpha = (spliceTarget || hoveredCable) ? 1.0f : 0.88f;
        if (highlightSelectedCables_ && anySel && !connectedToSel && !hoveredCable && !spliceTarget)
            alpha = fadedCableOpacity_;

        const auto col = spliceTarget ? theme::live(ThemeToken::WireCv) : colourForSignal(cable.signalType);
        const auto path = makeRoutedCable(pts, cableTension_, cableRoutingMode_);
        g.setColour(col.withAlpha((spliceTarget || hoveredCable) ? 0.34f : 0.14f * alpha));
        g.strokePath(path, juce::PathStrokeType(spliceTarget ? 8.0f : 5.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        g.setColour(col.withAlpha(alpha));
        g.strokePath(path, juce::PathStrokeType(spliceTarget ? 3.2f : 2.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

        for (const auto& j : cable.joints) {
            if (j.isBranchRing) {
                g.setColour(theme::live(ThemeToken::Background));
                g.fillEllipse(j.x - 6.0f, j.y - 6.0f, 12.0f, 12.0f);
                g.setColour(col.withAlpha(0.95f));
                g.drawEllipse(j.x - 6.0f, j.y - 6.0f, 12.0f, 12.0f, 2.0f);
            } else {
                g.setColour(col);
                g.fillEllipse(j.x - 4.0f, j.y - 4.0f, 8.0f, 8.0f);
                g.setColour(theme::live(ThemeToken::Background));
                g.drawEllipse(j.x - 4.0f, j.y - 4.0f, 8.0f, 8.0f, 1.1f);
            }
        }
    }

    for (const auto& tie : doc.cableTies()) {
        const juce::Rectangle<float> collar(tie.x - 7.0f, tie.y - 7.0f, 14.0f, 14.0f);
        g.setColour(theme::live(ThemeToken::Hover));
        g.fillRoundedRectangle(collar, 4.0f);
        g.setColour(theme::live(ThemeToken::MainAccent));
        g.drawRoundedRectangle(collar, 4.0f, 1.5f);
        g.fillEllipse(tie.x - 2.0f, tie.y - 2.0f, 4.0f, 4.0f);
    }

    if (dragMode_ == DragMode::DrawCable) {
        g.setColour(colourForSignal(cableStartPort_.type).withAlpha(0.9f));
        const auto a = cableStartPort_.isOutput ? cableStartPort_.worldCenter : cableCurrentWorld_;
        const auto b = cableStartPort_.isOutput ? cableCurrentWorld_ : cableStartPort_.worldCenter;
        g.strokePath(makeBezierCable(a, b, cableTension_), juce::PathStrokeType(2.3f));
        if (ctrlMultiWire_) {
            g.setColour(colourForSignal(cableStartPort_.type).withAlpha(0.45f));
            g.strokePath(makeBezierCable(a.translated(0.0f, kPortRowHeight), b.translated(0.0f, kPortRowHeight), cableTension_),
                         juce::PathStrokeType(1.6f));
        }
    }

    if (dragMode_ == DragMode::CutCableTie) {
        g.setColour(theme::live(ThemeToken::WireAudio));
        g.drawLine(tieDrawStartWorld_.x, tieDrawStartWorld_.y, tieDrawEndWorld_.x, tieDrawEndWorld_.y, 2.0f);
    }
}

void NodeCanvasComponent::paint(juce::Graphics& g)
{
    const auto paintStart = std::chrono::steady_clock::now();
    g.fillAll(theme::live(ThemeToken::GraphBackground));

    const float step = gridStep_ * zoom_;
    if (step >= 8.0f) {
        const float startX = std::fmod(panOffset_.x, step);
        const float startY = std::fmod(panOffset_.y, step);
        if (gridLinesMode_) {
            g.setColour(theme::live(ThemeToken::Grid).withAlpha(0.45f));
            for (float x = startX; x < static_cast<float>(getWidth()); x += step)
                g.drawVerticalLine(static_cast<int>(x), 0.0f, static_cast<float>(getHeight()));
            for (float y = startY; y < static_cast<float>(getHeight()); y += step)
                g.drawHorizontalLine(static_cast<int>(y), 0.0f, static_cast<float>(getWidth()));
        } else {
            g.setColour(theme::live(ThemeToken::Grid).withAlpha(0.75f));
            for (float x = startX; x < static_cast<float>(getWidth()); x += step) {
                for (float y = startY; y < static_cast<float>(getHeight()); y += step)
                    g.fillRect(x, y, 1.5f, 1.5f);
            }
        }
    }

    g.saveState();
    g.addTransform(juce::AffineTransform::scale(zoom_).translated(panOffset_.x, panOffset_.y));

    std::lock_guard<std::mutex> lock(processor_.modelMutex());
    const auto& doc = activeDocument();

    paintGroupFrames(g, doc);
    paintWirelessBusLinks(g, doc);
    if (!cablesOnTop_)
        paintCablesAndTies(g, doc);

    if (straightSnapActive_) {
        g.setColour(theme::live(ThemeToken::MainAccent).withAlpha(0.6f));
        g.drawHorizontalLine(static_cast<int>(straightSnapY_), -8000.0f, 8000.0f);
    }

    const bool revealAllPorts = (dragMode_ == DragMode::DrawCable);
    const float liveCpuPct = processor_.audioCpuPercent();
    const float perNodeCpuEst = doc.nodes().empty() ? 0.0f : (liveCpuPct / static_cast<float>(doc.nodes().size()));

    for (const auto& node : doc.nodes()) {
        const auto layout = computeVisualNodeLayout(node, &doc, revealAllPorts);
        const bool isSelected = selectedNodeIds_.contains(node.id);
        const bool isDragged = (dragMode_ == DragMode::MoveNodes && isSelected);
        const float hoverAmt = nodeHoverAlpha_.contains(node.id) ? nodeHoverAlpha_.at(node.id) : 0.0f;
        const uint32_t customCol = node.customAccentColor;
        const bool isSceneNode = (node.typeId.rfind("scene", 0) == 0);

        if (isDragged) {
            g.setColour(juce::Colour(0x78000000));
            g.fillRoundedRectangle(layout.bounds.translated(5.0f, 8.0f), 9.0f);
            g.setColour(theme::live(ThemeToken::MainAccent).withAlpha(0.28f));
            g.drawRoundedRectangle(layout.bounds.expanded(2.0f), 8.5f, 1.5f);
        } else {
            g.setColour(juce::Colour(0x55000000));
            g.fillRoundedRectangle(layout.bounds.translated(2.0f, 3.0f), 8.0f);
        }

        g.setColour(theme::live(ThemeToken::NodeBody).withAlpha(node.bypassed ? 0.55f : 0.96f));
        g.fillRoundedRectangle(layout.bounds, 7.0f);

        auto borderCol = isSelected
            ? theme::live(ThemeToken::MainAccent)
            : (node.bypassed ? theme::live(ThemeToken::WireAudio)
                             : (customCol != 0 ? juce::Colour(customCol).withAlpha(0.75f)
                                               : (isSceneNode ? theme::live(ThemeToken::SceneNodes).withAlpha(0.75f)
                                                              : juce::Colour(0x28ffffff))));
        if (!isSelected && hoverAmt > 0.01f)
            borderCol = borderCol.interpolatedWith(theme::live(ThemeToken::MainAccent), hoverAmt * 0.45f);
        g.setColour(borderCol);
        g.drawRoundedRectangle(layout.bounds, 8.0f, isSelected ? 1.8f : 1.0f);

        const auto headerRect = layout.bounds.withHeight(kNodeHeaderHeight);
        auto headerBg = isSelected
            ? theme::live(ThemeToken::Hover)
            : (customCol != 0 ? juce::Colour(customCol).withMultipliedBrightness(0.32f)
                              : (isSceneNode ? theme::live(ThemeToken::SceneNodes).withMultipliedBrightness(0.32f)
                                             : theme::live(ThemeToken::Chrome)));
        if (!isSelected && hoverAmt > 0.01f)
            headerBg = headerBg.brighter(hoverAmt * 0.14f);
        g.setColour(headerBg);
        g.fillRoundedRectangle(headerRect, 7.0f);
        if (customCol != 0) {
            g.setColour(juce::Colour(customCol));
            g.fillRect(headerRect.getX() + 6.0f, headerRect.getY(), headerRect.getWidth() - 12.0f, 2.0f);
        }

        // Right-aligned non-overlapping header badges via LayoutMetrics
        struct BadgeSpec { int w; juce::String text; uint32_t bg; juce::Colour fg; };
        std::vector<BadgeSpec> specs;
        specs.push_back({16, "x", 0x00000000u, theme::live(ThemeToken::SecondaryText)});
        if (node.hiddenUnconnected)
            specs.push_back({20, "...", 0xff162936u, theme::live(ThemeToken::MainAccent)});
        if (node.bypassed)
            specs.push_back({30, "BYP", 0x33f59e0bu, theme::live(ThemeToken::WireAudio)});
        if (const auto* poly = dynamic_cast<const nodes::PolyContainerNode*>(node.processor.get())) {
            const auto pit = node.params.find("voices");
            const int cfgV = (pit != node.params.end()) ? std::clamp(static_cast<int>(std::round(pit->second)), 1, 32) : 16;
            specs.push_back({36, juce::String(poly->activeVoices()) + "/" + juce::String(cfgV), 0xff112e3du, theme::live(ThemeToken::MainAccent)});
        } else if (const auto* polyM = dynamic_cast<const nodes::PolyModuleNode*>(node.processor.get())) {
            specs.push_back({38, juce::String(polyM->activeVoices()) + "/" + juce::String(polyM->configuredVoices()), 0xff112e3du, theme::live(ThemeToken::MainAccent)});
        } else if (const auto* parM = dynamic_cast<const nodes::ParallelModuleNode*>(node.processor.get())) {
            specs.push_back({38, juce::String(parM->configuredCopies()) + "x", 0xff112e3du, theme::live(ThemeToken::MainAccent)});
        } else if (const auto* vh = dynamic_cast<const nodes::Vst3HostNode*>(node.processor.get())) {
            const auto btelem = vh->audioBridge() ? vh->audioBridge()->readTelemetry() : nodes::BridgeTelemetrySnapshot{};
            const bool isFault = btelem.crashTripped || btelem.hangTripped;
            const juce::String vtxt = btelem.crashTripped ? "CRASH"
                                    : (btelem.hangTripped ? "HANG"
                                    : (btelem.connected ? "VST3" : "IDLE"));
            const uint32_t vbg = isFault ? 0x44ef4444u : (btelem.connected ? 0x3310b981u : 0xff11202cu);
            const juce::Colour vfg = isFault ? juce::Colour(0xfff87171u)
                                             : (btelem.connected ? juce::Colour(0xff34d399u) : theme::live(ThemeToken::SecondaryText));
            specs.push_back({38, vtxt, vbg, vfg});
        } else if (node.subgraph)
            specs.push_back({28, "SUB", 0xff112e3du, theme::live(ThemeToken::MainAccent)});
        if (showNodeCpu_ && node.viewMode != model::NodeViewMode::Compact)
            specs.push_back({34, juce::String(perNodeCpuEst, 1) + "%", 0xff11202cu, theme::live(ThemeToken::SecondaryText)});
        core::CompiledExecutionTape::NodeLatencyInfo latInfo{};
        const bool hasLatInfo = processor_.findNodeLatency(node.id, latInfo);
        if (showNodeLatency_ && node.viewMode != model::NodeViewMode::Compact) {
            const double sr = std::max(8000.0, processor_.currentSampleRateHz());
            const float addsMs = hasLatInfo ? static_cast<float>(latInfo.addsSamples) * 1000.0f / static_cast<float>(sr) : 0.0f;
            const bool nonZero = hasLatInfo && latInfo.addsSamples > 0;
            specs.push_back({42, juce::String(addsMs, 1) + " ms",
                             nonZero ? 0x33f59e0bu : 0xff11202cu,
                             nonZero ? theme::live(ThemeToken::WireAudio) : theme::live(ThemeToken::SecondaryText)});
        }

        std::vector<int> widths;
        widths.reserve(specs.size());
        for (const auto& s : specs) widths.push_back(s.w);
        std::vector<juce::Rectangle<int>> badgeRects;
        const int freeRightX = LayoutMetrics::layoutRightAlignedBadges(headerRect.toNearestInt(), widths, badgeRects);

        for (size_t bi = 0; bi < badgeRects.size() && bi < specs.size(); ++bi) {
            const auto br = badgeRects[bi].toFloat();
            if (specs[bi].bg != 0) {
                g.setColour(juce::Colour(specs[bi].bg));
                g.fillRoundedRectangle(br, 3.0f);
            }
            g.setColour(specs[bi].fg);
            g.setFont(9.5f);
            g.drawText(specs[bi].text, br, juce::Justification::centred, false);

            if (specs[bi].text.endsWith(" ms") && br.contains(probeAnchorWorld_)) {
                const double sr = std::max(8000.0, processor_.currentSampleRateHz());
                const uint32_t adds = hasLatInfo ? latInfo.addsSamples : 0u;
                const uint32_t tot = hasLatInfo ? latInfo.totalToHereSamples : 0u;
                const float addsMs = static_cast<float>(adds) * 1000.0f / static_cast<float>(sr);
                const float totMs = static_cast<float>(tot) * 1000.0f / static_cast<float>(sr);
                const juce::String tip = "Adds: " + juce::String(adds) + " spl (" + juce::String(addsMs, 1)
                    + " ms) | Total to here: " + juce::String(tot) + " spl (" + juce::String(totMs, 1) + " ms)";
                const float tipW = 240.0f;
                const juce::Rectangle<float> tipR(br.getRight() - tipW, headerRect.getY() - 22.0f, tipW, 18.0f);
                g.setColour(theme::live(ThemeToken::Chrome).withAlpha(0.95f));
                g.fillRoundedRectangle(tipR, 4.0f);
                g.setColour(theme::live(ThemeToken::MainAccent).withAlpha(0.75f));
                g.drawRoundedRectangle(tipR, 4.0f, 1.0f);
                g.setColour(theme::live(ThemeToken::InterfaceText));
                g.setFont(9.5f);
                g.drawText(tip, tipR.reduced(4.0f, 0.0f), juce::Justification::centred, true);
            }
        }

        const float titleW = std::max(28.0f, static_cast<float>(freeRightX) - (headerRect.getX() + 8.0f));
        g.setColour(node.bypassed ? theme::live(ThemeToken::WireAudio) : theme::live(ThemeToken::InterfaceText));
        g.setFont(juce::FontOptions(12.0f, juce::Font::bold));
        g.drawText(node.label, juce::Rectangle<float>(headerRect.getX() + 8.0f, headerRect.getY(), titleW, headerRect.getHeight()),
                   juce::Justification::centredLeft, true);

        const bool drawPortNames = (node.viewMode == model::NodeViewMode::ShowParams);
        for (const auto& port : layout.ports) {
            const bool isHiddenRevealed = node.hiddenUnconnected && revealAllPorts
                && !isPortConnectedInDoc(doc, node.id, port.localIndex, port.isOutput)
                && !isExplicitlyVisible(node, port.name);
            bool compat = true;
            bool convertible = false;
            if (dragMode_ == DragMode::DrawCable) {
                const bool diffNodeAndDir = (node.id != cableStartPort_.nodeId) && (port.isOutput != cableStartPort_.isOutput);
                compat = diffNodeAndDir && (port.type == cableStartPort_.type);
                if (diffNodeAndDir && !compat) {
                    const auto sT = cableStartPort_.isOutput ? cableStartPort_.type : port.type;
                    const auto dT = cableStartPort_.isOutput ? port.type : cableStartPort_.type;
                    convertible = !converterTypeForSignals(sT, dT).empty();
                }
            }
            const bool isHovered = hoveredPort_.has_value()
                && hoveredPort_->nodeId == node.id
                && hoveredPort_->isOutput == port.isOutput
                && hoveredPort_->localIndex == port.localIndex;

            const float r = (isHovered || (dragMode_ == DragMode::DrawCable && (compat || convertible))) ? (kPortRadius + 2.0f) : kPortRadius;
            const float pinAlpha = isHiddenRevealed ? (compat ? 0.65f : 0.18f) : (compat ? 1.0f : (convertible ? 0.72f : 0.25f));
            const auto c = colourForSignal(port.type).withAlpha(pinAlpha);

            if (isHovered || (isHiddenRevealed && compat)) {
                g.setColour(c.withAlpha(0.32f));
                g.fillEllipse(port.center.x - r - 3.0f, port.center.y - r - 3.0f, (r + 3.0f) * 2.0f, (r + 3.0f) * 2.0f);
            }

            // Hybrid CV/Data split-color pin visual on parameter modulation CV inputs (MNodes Connections & Wiring)
            const bool isHybridCvPin = !port.isOutput && port.type == core::SignalType::CV;
            if (isHybridCvPin) {
                g.setColour(colourForSignal(core::SignalType::CV).withAlpha(pinAlpha));
                g.fillEllipse(port.center.x - r, port.center.y - r, r * 2.0f, r * 2.0f);
                juce::Path rightHalf;
                rightHalf.addPieSegment(port.center.x - r, port.center.y - r, r * 2.0f, r * 2.0f,
                                        0.0f, juce::MathConstants<float>::pi, 0.0f);
                g.setColour(colourForSignal(core::SignalType::Data).withAlpha(pinAlpha));
                g.fillPath(rightHalf);
            } else {
                g.setColour(c);
                g.fillEllipse(port.center.x - r, port.center.y - r, r * 2.0f, r * 2.0f);
            }
            g.setColour(convertible && dragMode_ == DragMode::DrawCable ? theme::live(ThemeToken::WireAudio) : theme::live(ThemeToken::Background));
            g.drawEllipse(port.center.x - r, port.center.y - r, r * 2.0f, r * 2.0f, convertible ? 1.5f : 1.2f);

            if (drawPortNames && !port.wrappedColumn) {
                g.setColour(theme::live(ThemeToken::SecondaryText).withAlpha(compat ? 1.0f : 0.35f));
                g.setFont(10.5f);
                if (port.isOutput)
                    g.drawText(port.name, static_cast<int>(port.center.x - 90.0f), static_cast<int>(port.center.y - 8.0f), 80, 16, juce::Justification::centredRight);
                else
                    g.drawText(port.name, static_cast<int>(port.center.x + 10.0f), static_cast<int>(port.center.y - 8.0f), 80, 16, juce::Justification::centredLeft);
            }
        }

        if (node.typeId == "util.scope_tap" && node.processor && node.viewMode != model::NodeViewMode::Compact) {
            std::array<float, 128> samples{};
            const size_t got = node.processor->readScopePreview(samples);
            if (got > 1) {
                const auto scopeRect = juce::Rectangle<float>(layout.bounds.getX() + 8.0f, layout.bounds.getBottom() - 34.0f, layout.bounds.getWidth() - 16.0f, 26.0f);
                g.setColour(theme::live(ThemeToken::Background));
                g.fillRoundedRectangle(scopeRect, 3.0f);
                juce::Path wave;
                for (size_t s = 0; s < got; ++s) {
                    const float px = scopeRect.getX() + (static_cast<float>(s) / static_cast<float>(got - 1)) * scopeRect.getWidth();
                    const float py = scopeRect.getCentreY() - std::clamp(samples[s], -1.0f, 1.0f) * (scopeRect.getHeight() * 0.44f);
                    if (s == 0) wave.startNewSubPath(px, py);
                    else wave.lineTo(px, py);
                }
                g.setColour(theme::live(ThemeToken::MainAccent));
                g.strokePath(wave, juce::PathStrokeType(1.3f));
            }
        }

        for (const auto& ps : layout.params) {
            float val = ps.desc.defaultValue;
            if (const auto it = node.params.find(ps.desc.id); it != node.params.end())
                val = it->second;
            const bool outOfRange = (val < ps.desc.minValue - 1.0e-4f || val > ps.desc.maxValue + 1.0e-4f);
            const float range = std::max(1.0e-5f, ps.desc.maxValue - ps.desc.minValue);
            const float norm = std::clamp((val - ps.desc.minValue) / range, 0.0f, 1.0f);

            g.setColour(theme::live(ThemeToken::Background));
            g.fillRoundedRectangle(ps.barBounds, 3.0f);
            g.setColour(customCol != 0 ? juce::Colour(customCol).withAlpha(0.45f)
                                       : theme::live(ThemeToken::MainAccent).withAlpha(0.35f));
            g.fillRoundedRectangle(ps.barBounds.withWidth(ps.barBounds.getWidth() * norm), 3.0f);

            g.setColour(theme::live(ThemeToken::InterfaceText));
            g.setFont(10.0f);
            const int nodeDecimals = (ps.desc.step >= 0.99f)
                ? 0
                : (std::abs(ps.desc.maxValue - ps.desc.minValue) >= 100.0f ? 1 : 2);
            g.drawText(juce::String(ps.desc.displayName) + ": " + juce::String(val, nodeDecimals),
                       ps.barBounds.reduced(4.0f, 0.0f).withTrimmedRight(outOfRange ? 18.0f : 0.0f), juce::Justification::centredLeft);

            if (outOfRange) {
                const auto badge = juce::Rectangle<float>(ps.barBounds.getRight() - 16.0f, ps.barBounds.getY() + 2.0f, 14.0f, ps.barBounds.getHeight() - 4.0f);
                g.setColour(theme::live(ThemeToken::WireAudio));
                g.fillRoundedRectangle(badge, 3.0f);
                g.setColour(juce::Colours::black);
                g.setFont(juce::FontOptions(9.5f, juce::Font::bold));
                g.drawText("!", badge, juce::Justification::centred);
            }
        }

        if (layout.inlineEditorBounds.getHeight() > 0.0f)
            InlineNodePainter::paintInlineWidget(g, node, layout.inlineEditorBounds, &processor_);

        // Subtle bottom resize bar affordance when node is selected
        if (isSelected && node.viewMode != model::NodeViewMode::Compact) {
            g.setColour(theme::live(ThemeToken::MainAccent).withAlpha(0.45f));
            g.fillRoundedRectangle(layout.bounds.getCentreX() - 16.0f, layout.bounds.getBottom() - 4.0f, 32.0f, 2.5f, 1.0f);
        }
    }

    if (cablesOnTop_)
        paintCablesAndTies(g, doc);

    if (dragMode_ == DragMode::MarqueeSelect) {
        g.setColour(theme::live(ThemeToken::MainAccent).withAlpha(0.14f));
        g.fillRect(marqueeWorld_);
        g.setColour(theme::live(ThemeToken::MainAccent).withAlpha(0.85f));
        g.drawRect(marqueeWorld_, 1.2f);
    }

    paintDragDropPreview(g);
    if (showCableTooltips_) {
        paintLiveSignalProbe(g);
        paintPinHoverCallout(g);
    }

    g.restoreState();

    const float ms = static_cast<float>(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - paintStart).count());
    lastPaintMs_ = lastPaintMs_ * 0.85f + ms * 0.15f;
    if (statsHud_ && statsHud_->isVisible()) statsHud_->repaint();
    if (minimap_ && minimap_->isVisible()) minimap_->repaint();
}

} // namespace plugit::editor
