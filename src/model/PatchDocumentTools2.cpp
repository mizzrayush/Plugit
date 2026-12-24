#include "plugit/model/PatchDocument.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <random>

namespace plugit::model {

namespace {

bool icontains(const std::string& hay, const std::string& needle)
{
    if (needle.empty())
        return true;
    auto it = std::search(hay.begin(), hay.end(), needle.begin(), needle.end(),
        [](char a, char b) { return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b)); });
    return it != hay.end();
}

void collectDeepHits(const PatchDocument& doc, const std::string& q,
                     std::vector<uint64_t>& path, std::vector<PatchSearchHit>& out)
{
    for (const auto& n : doc.nodes()) {
        if (icontains(n.label, q) || icontains(n.typeId, q))
            out.push_back(PatchSearchHit{n.id, path, n.label, n.typeId});
        if (n.subgraph) {
            path.push_back(n.id);
            collectDeepHits(*n.subgraph, q, path, out);
            path.pop_back();
        }
    }
}

} // namespace

std::vector<PatchSearchHit> PatchDocument::findNodesDeep(const std::string& query) const
{
    std::vector<PatchSearchHit> out;
    std::vector<uint64_t> path;
    collectDeepHits(*this, query, path, out);
    return out;
}

bool PatchDocument::setNodeViewMode(uint64_t nodeId, NodeViewMode mode, bool recordUndo)
{
    auto* n = findNode(nodeId);
    if (!n)
        return false;
    if (n->viewMode == mode)
        return true;
    if (recordUndo)
        pushUndoSnapshot("Change Node View Mode");
    n->viewMode = mode;
    if (mode == NodeViewMode::ShowParams)
        n->customHeight = 0.0f;
    return true;
}

bool PatchDocument::setNodeCustomHeight(uint64_t nodeId, float customH, bool recordUndo)
{
    auto* n = findNode(nodeId);
    if (!n)
        return false;
    if (recordUndo)
        pushUndoSnapshot("Resize Node Height");
    n->customHeight = std::max(0.0f, customH);
    return true;
}

bool PatchDocument::setNodeHiddenUnconnected(uint64_t nodeId, bool hidden, bool recordUndo)
{
    auto* n = findNode(nodeId);
    if (!n)
        return false;
    if (recordUndo)
        pushUndoSnapshot(hidden ? "Hide Unconnected Pins" : "Show All Pins");
    n->hiddenUnconnected = hidden;
    return true;
}

bool PatchDocument::revealNodePin(uint64_t nodeId, const std::string& portName)
{
    auto* n = findNode(nodeId);
    if (!n || portName.empty())
        return false;
    for (const auto& existing : n->explicitVisiblePins) {
        if (existing == portName)
            return true;
    }
    n->explicitVisiblePins.push_back(portName);
    return true;
}

bool PatchDocument::toggleParamLock(uint64_t nodeId, const std::string& paramId, bool recordUndo)
{
    auto* n = findNodeRecursive(nodeId);
    if (!n)
        return false;
    if (recordUndo)
        pushUndoSnapshot("Toggle Parameter Lock");
    const auto it = std::find(n->lockedParams.begin(), n->lockedParams.end(), paramId);
    if (it != n->lockedParams.end())
        n->lockedParams.erase(it);
    else
        n->lockedParams.push_back(paramId);
    return true;
}

bool PatchDocument::resetNodeParams(uint64_t nodeId, bool respectLocks, bool recordUndo)
{
    auto* n = findNodeRecursive(nodeId);
    if (!n || !n->processor)
        return false;
    if (recordUndo)
        pushUndoSnapshot("Reset Node Parameters");
    for (const auto& p : n->processor->getParameters()) {
        if (respectLocks && n->isParamLocked(p.id))
            continue;
        setNodeParam(nodeId, p.id, p.defaultValue, false);
    }
    return true;
}

bool PatchDocument::randomizeNodeParams(uint64_t nodeId, uint32_t seed, bool recordUndo)
{
    auto* n = findNodeRecursive(nodeId);
    if (!n || !n->processor)
        return false;
    if (recordUndo)
        pushUndoSnapshot("Randomize Node Parameters");
    std::mt19937 rng(seed != 0u ? seed : std::random_device{}());
    std::uniform_real_distribution<float> dist(0.0f, 1.0f);
    for (const auto& p : n->processor->getParameters()) {
        if (n->isParamLocked(p.id))
            continue;
        const float u = dist(rng);
        float val = p.minValue + (p.maxValue - p.minValue) * std::pow(u, 1.0f / std::max(0.05f, p.skew));
        if (p.step > 0.0f) {
            val = p.minValue + std::round((val - p.minValue) / p.step) * p.step;
            val = std::clamp(val, p.minValue, p.maxValue);
        }
        setNodeParam(nodeId, p.id, val, false);
    }
    return true;
}

bool PatchDocument::swapNodePreserveCables(
    uint64_t oldNodeId, const nodes::NodeRegistry& registry, const std::string& newTypeId, bool recordUndo)
{
    auto* oldNode = findNode(oldNodeId);
    if (!oldNode)
        return false;
    auto newProc = registry.create(newTypeId);
    if (!newProc)
        return false;

    if (recordUndo)
        pushUndoSnapshot("Swap Node -> " + newTypeId);

    const float x = oldNode->x;
    const float y = oldNode->y;
    const std::vector<CableModel> oldCables = cables_;

    std::vector<core::PortDescriptor> newIns, newOuts;
    for (const auto& p : newProc->getPorts()) {
        if (p.isOutput) newOuts.push_back(p);
        else newIns.push_back(p);
    }

    const uint64_t newId = addNode(registry, newTypeId, x, y, false);
    if (newId == 0)
        return false;

    for (const auto& c : oldCables) {
        if (c.dstNodeId == oldNodeId) {
            for (uint32_t idx = 0; idx < newIns.size(); ++idx) {
                if (newIns[idx].type == c.signalType && (idx == c.dstPort || c.dstPort >= newIns.size())) {
                    addCable(c.signalType, c.srcNodeId, c.srcPort, newId, idx, false);
                    break;
                }
            }
        } else if (c.srcNodeId == oldNodeId) {
            for (uint32_t idx = 0; idx < newOuts.size(); ++idx) {
                if (newOuts[idx].type == c.signalType && (idx == c.srcPort || c.srcPort >= newOuts.size())) {
                    addCable(c.signalType, newId, idx, c.dstNodeId, c.dstPort, false);
                    break;
                }
            }
        }
    }
    removeNode(oldNodeId, false);
    return true;
}

uint64_t PatchDocument::addCableJoint(uint64_t cableId, float x, float y, bool isBranchRing, bool recordUndo)
{
    for (auto& c : cables_) {
        if (c.id == cableId) {
            if (recordUndo)
                pushUndoSnapshot("Add Cable Joint");
            const uint64_t jid = nextId_++;
            c.joints.push_back(CableJoint{jid, x, y, isBranchRing});
            return jid;
        }
    }
    return 0;
}

bool PatchDocument::moveCableJoint(uint64_t cableId, uint64_t jointId, float x, float y)
{
    for (auto& c : cables_) {
        if (c.id == cableId) {
            for (auto& j : c.joints) {
                if (j.id == jointId) {
                    j.x = x;
                    j.y = y;
                    return true;
                }
            }
        }
    }
    return false;
}

bool PatchDocument::removeCableJoint(uint64_t cableId, uint64_t jointId, bool recordUndo)
{
    for (auto& c : cables_) {
        if (c.id == cableId) {
            const auto it = std::find_if(c.joints.begin(), c.joints.end(), [jointId](const auto& j) { return j.id == jointId; });
            if (it != c.joints.end()) {
                if (recordUndo)
                    pushUndoSnapshot("Remove Cable Joint");
                c.joints.erase(it);
                return true;
            }
        }
    }
    return false;
}

uint64_t PatchDocument::addCableTie(std::span<const uint64_t> cableIds, bool vertical, float x, float y, bool recordUndo)
{
    if (cableIds.size() < 2)
        return 0;
    if (recordUndo)
        pushUndoSnapshot("Tie Cables");
    CableTieModel tie;
    tie.id = nextId_++;
    tie.vertical = vertical;
    tie.x = x;
    tie.y = y;
    tie.cableIds.assign(cableIds.begin(), cableIds.end());
    cableTies_.push_back(std::move(tie));
    return cableTies_.back().id;
}

bool PatchDocument::removeCableTie(uint64_t tieId, bool recordUndo)
{
    const auto it = std::find_if(cableTies_.begin(), cableTies_.end(), [tieId](const auto& t) { return t.id == tieId; });
    if (it == cableTies_.end())
        return false;
    if (recordUndo)
        pushUndoSnapshot("Remove Cable Tie");
    cableTies_.erase(it);
    return true;
}

void PatchDocument::straightenSelectedCables(std::span<const uint64_t> selectedNodeIds, bool recordUndo)
{
    if (recordUndo)
        pushUndoSnapshot("Straighten Cables");
    if (selectedNodeIds.empty()) {
        for (auto& c : cables_) {
            if (c.joints.size() >= 2) {
                const float avgY = 0.5f * (c.joints.front().y + c.joints.back().y);
                for (auto& j : c.joints)
                    j.y = avgY;
            }
        }
        return;
    }

    for (uint64_t nid : selectedNodeIds) {
        auto* dstNode = findNode(nid);
        if (!dstNode)
            continue;
        for (const auto& c : cables_) {
            if (c.dstNodeId == nid) {
                if (const auto* srcNode = findNode(c.srcNodeId)) {
                    const float dy = static_cast<float>(static_cast<int>(c.srcPort) - static_cast<int>(c.dstPort)) * 20.0f;
                    dstNode->y = srcNode->y + dy;
                    break;
                }
            }
        }
    }
}

uint64_t PatchDocument::groupSelectedSceneWidgets(
    std::span<const uint64_t> widgetIds, const std::string& groupName, bool recordUndo)
{
    if (widgetIds.empty())
        return 0;
    if (recordUndo)
        pushUndoSnapshot("Group Front Panel Layers");

    float minX = 1e6f, minY = 1e6f, maxX = -1e6f, maxY = -1e6f;
    for (uint64_t wid : widgetIds) {
        if (const auto* w = scene_.findWidget(wid)) {
            minX = std::min(minX, w->x);
            minY = std::min(minY, w->y);
            maxX = std::max(maxX, w->x + w->w);
            maxY = std::max(maxY, w->y + w->h);
        }
    }

    SceneLayerGroup grp;
    grp.id = nextId_++;
    grp.name = groupName.empty() ? "Layer Group" : groupName;
    grp.x = minX;
    grp.y = minY;
    grp.w = std::max(24.0f, maxX - minX);
    grp.h = std::max(24.0f, maxY - minY);
    scene_.layerGroups.push_back(grp);

    for (uint64_t wid : widgetIds) {
        if (auto* w = scene_.findWidget(wid))
            w->parentGroupId = grp.id;
    }
    return grp.id;
}

bool PatchDocument::ungroupLayerGroup(uint64_t groupId, bool recordUndo)
{
    const auto it = std::find_if(scene_.layerGroups.begin(), scene_.layerGroups.end(),
                                 [groupId](const SceneLayerGroup& g) { return g.id == groupId; });
    if (it == scene_.layerGroups.end())
        return false;
    if (recordUndo)
        pushUndoSnapshot("Ungroup Layer Folder");
    const uint64_t parentOfGroup = it->parentGroupId;
    for (auto& w : scene_.widgets) {
        if (w.parentGroupId == groupId)
            w.parentGroupId = parentOfGroup;
    }
    for (auto& g : scene_.layerGroups) {
        if (g.parentGroupId == groupId)
            g.parentGroupId = parentOfGroup;
    }
    scene_.layerGroups.erase(it);
    return true;
}

bool PatchDocument::reparentSceneWidget(uint64_t widgetId, uint64_t targetGroupId, bool recordUndo)
{
    auto* w = scene_.findWidget(widgetId);
    if (!w) return false;
    if (targetGroupId != 0 && !scene_.findLayerGroup(targetGroupId)) return false;
    if (w->parentGroupId == targetGroupId) return false;
    if (recordUndo)
        pushUndoSnapshot("Reparent Layer");
    w->parentGroupId = targetGroupId;
    return true;
}

bool PatchDocument::reorderSceneWidgetZ(uint64_t widgetId, int targetIndex, bool recordUndo)
{
    auto it = std::find_if(scene_.widgets.begin(), scene_.widgets.end(),
                           [widgetId](const SceneWidgetModel& w) { return w.id == widgetId; });
    if (it == scene_.widgets.end()) return false;
    const int curIdx = static_cast<int>(std::distance(scene_.widgets.begin(), it));
    const int clamped = std::clamp(targetIndex, 0, static_cast<int>(scene_.widgets.size()) - 1);
    if (curIdx == clamped) return false;
    if (recordUndo)
        pushUndoSnapshot("Reorder Layer Z-Depth");
    auto item = std::move(*it);
    scene_.widgets.erase(it);
    scene_.widgets.insert(scene_.widgets.begin() + clamped, std::move(item));
    return true;
}

bool PatchDocument::bringSceneWidgetToFront(uint64_t widgetId, bool recordUndo)
{
    return reorderSceneWidgetZ(widgetId, static_cast<int>(scene_.widgets.size()) - 1, recordUndo);
}

bool PatchDocument::sendSceneWidgetToBack(uint64_t widgetId, bool recordUndo)
{
    return reorderSceneWidgetZ(widgetId, 0, recordUndo);
}

bool PatchDocument::resizeLayerGroupProportional(
    uint64_t groupId, float newX, float newY, float newW, float newH, bool recordUndo)
{
    auto* grp = scene_.findLayerGroup(groupId);
    if (!grp)
        return false;
    if (recordUndo)
        pushUndoSnapshot("Resize Layer Group");

    const float oldW = std::max(10.0f, grp->w);
    const float oldH = std::max(10.0f, grp->h);
    const float clampedW = std::max(10.0f, newW);
    const float clampedH = std::max(10.0f, newH);
    const float sx = clampedW / oldW;
    const float sy = clampedH / oldH;

    for (auto& w : scene_.widgets) {
        if (w.parentGroupId == groupId) {
            w.x = newX + (w.x - grp->x) * sx;
            w.y = newY + (w.y - grp->y) * sy;
            w.w = std::max(10.0f, w.w * sx);
            w.h = std::max(10.0f, w.h * sy);
        }
    }
    grp->x = newX;
    grp->y = newY;
    grp->w = clampedW;
    grp->h = clampedH;
    return true;
}

void PatchDocument::alignSelectedSceneWidgets(std::span<const uint64_t> widgetIds, AlignMode mode, bool recordUndo)
{
    std::vector<SceneWidgetModel*> list;
    for (uint64_t wid : widgetIds) {
        if (auto* w = scene_.findWidget(wid))
            list.push_back(w);
    }
    if (list.size() < 2)
        return;
    if (recordUndo)
        pushUndoSnapshot("Align Front Panel Widgets");

    switch (mode) {
    case AlignMode::Left: {
        float m = list[0]->x;
        for (const auto* w : list) m = std::min(m, w->x);
        for (auto* w : list) w->x = m;
        break;
    }
    case AlignMode::Right: {
        float m = list[0]->x + list[0]->w;
        for (const auto* w : list) m = std::max(m, w->x + w->w);
        for (auto* w : list) w->x = m - w->w;
        break;
    }
    case AlignMode::Top: {
        float m = list[0]->y;
        for (const auto* w : list) m = std::min(m, w->y);
        for (auto* w : list) w->y = m;
        break;
    }
    case AlignMode::Bottom: {
        float m = list[0]->y + list[0]->h;
        for (const auto* w : list) m = std::max(m, w->y + w->h);
        for (auto* w : list) w->y = m - w->h;
        break;
    }
    case AlignMode::HorizontalCenter: {
        float cx = 0.0f;
        for (const auto* w : list) cx += w->x + w->w * 0.5f;
        cx /= static_cast<float>(list.size());
        for (auto* w : list) w->x = cx - w->w * 0.5f;
        break;
    }
    case AlignMode::VerticalCenter: {
        float cy = 0.0f;
        for (const auto* w : list) cy += w->y + w->h * 0.5f;
        cy /= static_cast<float>(list.size());
        for (auto* w : list) w->y = cy - w->h * 0.5f;
        break;
    }
    case AlignMode::DistributeH: {
        std::sort(list.begin(), list.end(), [](const auto* a, const auto* b) { return a->x < b->x; });
        const float minX = list.front()->x;
        const float maxX = list.back()->x;
        const float step = (maxX - minX) / static_cast<float>(list.size() - 1);
        for (size_t i = 0; i < list.size(); ++i) list[i]->x = minX + step * static_cast<float>(i);
        break;
    }
    case AlignMode::DistributeV: {
        std::sort(list.begin(), list.end(), [](const auto* a, const auto* b) { return a->y < b->y; });
        const float minY = list.front()->y;
        const float maxY = list.back()->y;
        const float step = (maxY - minY) / static_cast<float>(list.size() - 1);
        for (size_t i = 0; i < list.size(); ++i) list[i]->y = minY + step * static_cast<float>(i);
        break;
    }
    case AlignMode::DistributeHTop: {
        std::sort(list.begin(), list.end(), [](const auto* a, const auto* b) { return a->x < b->x; });
        const float minX = list.front()->x;
        const float maxX = list.back()->x;
        float topY = list.front()->y;
        for (const auto* w : list) topY = std::min(topY, w->y);
        const float step = (maxX - minX) / static_cast<float>(list.size() - 1);
        for (size_t i = 0; i < list.size(); ++i) {
            list[i]->x = minX + step * static_cast<float>(i);
            list[i]->y = topY;
        }
        break;
    }
    case AlignMode::DistributeVLeft: {
        std::sort(list.begin(), list.end(), [](const auto* a, const auto* b) { return a->y < b->y; });
        const float minY = list.front()->y;
        const float maxY = list.back()->y;
        float leftX = list.front()->x;
        for (const auto* w : list) leftX = std::min(leftX, w->x);
        const float step = (maxY - minY) / static_cast<float>(list.size() - 1);
        for (size_t i = 0; i < list.size(); ++i) {
            list[i]->y = minY + step * static_cast<float>(i);
            list[i]->x = leftX;
        }
        break;
    }
    }
}

namespace {

uint64_t resolveJackBackingNodeId(const SceneWidgetModel* w) noexcept
{
    if (!w) return 0;
    if (w->scopeNodeId != 0) return w->scopeNodeId;
    return w->binding.targetNodeId;
}

uint32_t resolveControlModInputPort(const NodeModel* targetNode, const std::string& paramName) noexcept
{
    if (!targetNode || !targetNode->processor) return 0;
    const auto ports = targetNode->processor->getPorts();
    uint32_t inIdx = 0;
    uint32_t firstCvIn = UINT32_MAX;
    for (const auto& p : ports) {
        if (p.isOutput) continue;
        if (firstCvIn == UINT32_MAX && (p.type == core::SignalType::CV || p.type == core::SignalType::Data))
            firstCvIn = inIdx;
        if (!paramName.empty() && p.name != nullptr) {
            std::string pn(p.name);
            std::string tgt(paramName);
            std::transform(pn.begin(), pn.end(), pn.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            std::transform(tgt.begin(), tgt.end(), tgt.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            if (pn == tgt || pn.find(tgt) != std::string::npos || tgt.find(pn) != std::string::npos)
                return inIdx;
        }
        ++inIdx;
    }
    return (firstCvIn != UINT32_MAX) ? firstCvIn : 0u;
}

core::SignalType toCoreSignalType(uint8_t s) noexcept
{
    if (s == 0) return core::SignalType::Audio;
    if (s == 2) return core::SignalType::Midi;
    if (s == 3) return core::SignalType::Data;
    if (s == 4) return core::SignalType::SceneObject;
    if (s == 5) return core::SignalType::SceneMaterial;
    if (s == 6) return core::SignalType::SceneSurface;
    return core::SignalType::CV;
}

} // namespace

void PatchDocument::syncPanelJackConnectedStates() noexcept
{
    for (const auto& w : scene_.widgets) {
        if (w.kind != SceneWidgetKind::JackIn && w.kind != SceneWidgetKind::JackOut)
            continue;
        const uint64_t nid = resolveJackBackingNodeId(&w);
        if (nid == 0) continue;
        bool hasPanelWire = false;
        for (const auto& pw : scene_.panelWires) {
            if (pw.srcWidgetId == w.id || pw.dstWidgetId == w.id) {
                hasPanelWire = true;
                break;
            }
        }
        // Also count direct Graph wires into JackIn cable port (0)
        if (!hasPanelWire && w.kind == SceneWidgetKind::JackIn) {
            for (const auto& c : cables_) {
                if (c.dstNodeId == nid && c.dstPort == 0) {
                    hasPanelWire = true;
                    break;
                }
            }
        }
        setNodeParam(nid, "connectedState", hasPanelWire ? 1.0f : 0.0f, false);
    }
}

bool PatchDocument::isPanelJackFedByGraph(uint64_t widgetId) const noexcept
{
    const auto* w = scene_.findWidget(widgetId);
    if (!w) return false;
    const uint64_t nid = resolveJackBackingNodeId(w);
    if (nid == 0) return false;

    for (const auto& c : cables_) {
        const bool touchesThis = (w->kind == SceneWidgetKind::JackIn)
            ? (c.dstNodeId == nid && c.dstPort == 0)
            : (c.srcNodeId == nid && c.srcPort == 0);
        if (!touchesThis) continue;
        // Check if this cable is accounted for by an active panelWire; if not, it's a direct Graph cable!
        bool matchedByPanel = false;
        for (const auto& pw : scene_.panelWires) {
            const auto* sw = scene_.findWidget(pw.srcWidgetId);
            const auto* dw = scene_.findWidget(pw.dstWidgetId);
            if (sw && dw && resolveJackBackingNodeId(sw) == c.srcNodeId && resolveJackBackingNodeId(dw) == c.dstNodeId) {
                matchedByPanel = true;
                break;
            }
        }
        if (!matchedByPanel) return true;
    }
    return false;
}

uint64_t PatchDocument::connectPanelJacks(uint64_t srcWidgetId, uint64_t dstWidgetId, bool recordUndo)
{
    const auto* src = scene_.findWidget(srcWidgetId);
    const auto* dst = scene_.findWidget(dstWidgetId);
    if (!src || !dst || srcWidgetId == dstWidgetId)
        return 0;

    const bool dstIsControl = (dst->kind == SceneWidgetKind::RotaryKnob
        || dst->kind == SceneWidgetKind::VerticalSlider
        || dst->kind == SceneWidgetKind::HorizontalSlider
        || dst->kind == SceneWidgetKind::SliderThumbV
        || dst->kind == SceneWidgetKind::SliderThumbH
        || dst->kind == SceneWidgetKind::XYPad
        || dst->kind == SceneWidgetKind::RangeSlider
        || dst->kind == SceneWidgetKind::ShaderOrb);

    if (!dstIsControl) {
        // Audio(0) and CV(1) jacks can patch interchangeably in modular rigs; MIDI(2) and Data(3) must match
        const bool bothAudioCv = (src->jackSignalType <= 1 && dst->jackSignalType <= 1);
        if (!bothAudioCv && src->jackSignalType != dst->jackSignalType)
            return 0;
    }

    if (recordUndo)
        pushUndoSnapshot("Patch Front Panel Jack");

    auto removeBackingGraphCable = [this](uint64_t sWid, uint64_t dWid) {
        const auto* sw = scene_.findWidget(sWid);
        const auto* dw = scene_.findWidget(dWid);
        const uint64_t sNid = resolveJackBackingNodeId(sw);
        const uint64_t dNid = resolveJackBackingNodeId(dw);
        if (sNid == 0 || dNid == 0) return;
        cables_.erase(std::remove_if(cables_.begin(), cables_.end(), [sNid, dNid](const CableModel& c) {
            return c.srcNodeId == sNid && c.dstNodeId == dNid;
        }), cables_.end());
    };

    auto connectOne = [this, &removeBackingGraphCable](uint64_t sId, uint64_t dId, uint8_t sig) -> uint64_t {
        const auto* srcW = scene_.findWidget(sId);
        const auto* dstW = scene_.findWidget(dId);
        const bool dstCtrl = dstW && (dstW->kind != SceneWidgetKind::JackIn && dstW->kind != SceneWidgetKind::JackOut);
        const bool allowMulti = dstW && dstW->jackMultipleCables && (sig == 0 || sig == 1);

        if (!allowMulti) {
            for (const auto& existing : scene_.panelWires) {
                if (existing.dstWidgetId == dId)
                    removeBackingGraphCable(existing.srcWidgetId, existing.dstWidgetId);
            }
            scene_.panelWires.erase(std::remove_if(scene_.panelWires.begin(), scene_.panelWires.end(),
                [dId](const auto& w) { return w.dstWidgetId == dId; }), scene_.panelWires.end());
        }

        // Prevent exact duplicate wire
        for (const auto& existing : scene_.panelWires) {
            if (existing.srcWidgetId == sId && existing.dstWidgetId == dId)
                return existing.id;
        }

        const uint64_t id = nextId_++;
        scene_.panelWires.push_back(PanelJackWire{id, sId, dId, sig});

        // Bidirectional Graph Sync: materialize real DSP cable in PatchDocument::cables_
        const uint64_t sNid = resolveJackBackingNodeId(srcW);
        const uint64_t dNid = resolveJackBackingNodeId(dstW);
        if (sNid != 0 && dNid != 0 && sNid != dNid) {
            const auto* sNode = findNode(sNid);
            const auto* dNode = findNode(dNid);
            if (sNode && dNode) {
                const core::SignalType targetSig = toCoreSignalType(sig);
                uint32_t srcOutPort = 0u;
                core::SignalType cableSig = targetSig;
                if (sNode->processor) {
                    const auto sp = sNode->processor->getPorts();
                    uint32_t outIdx = 0;
                    for (const auto& pd : sp) {
                        if (!pd.isOutput) continue;
                        if (pd.type == targetSig) {
                            srcOutPort = outIdx;
                            cableSig = pd.type;
                            break;
                        }
                        if (outIdx == 0) cableSig = pd.type;
                        ++outIdx;
                    }
                }
                uint32_t dstInPort = 0u;
                if (dstCtrl) {
                    dstInPort = resolveControlModInputPort(dNode, dstW ? dstW->binding.targetParamName : std::string{});
                } else if (dNode->processor) {
                    const auto dp = dNode->processor->getPorts();
                    uint32_t inIdx = 0;
                    for (const auto& pd : dp) {
                        if (pd.isOutput) continue;
                        if (pd.type == cableSig) {
                            dstInPort = inIdx;
                            break;
                        }
                        ++inIdx;
                    }
                }
                addCable(cableSig, sNid, srcOutPort, dNid, dstInPort, false);
            }
        }
        return id;
    };

    const uint64_t wireId = connectOne(srcWidgetId, dstWidgetId, src->jackSignalType);

    // Priority 1/v1.1.9 Stereo Pair: connecting Out L -> In L automatically connects Out R -> In R (both UI & DSP Graph)
    if (!src->stereoPairGroup.empty() && src->stereoChannel == "L"
        && !dst->stereoPairGroup.empty() && dst->stereoChannel == "L") {
        uint64_t srcR = 0, dstR = 0;
        for (const auto& w : scene_.widgets) {
            if (w.stereoPairGroup == src->stereoPairGroup && w.stereoChannel == "R") srcR = w.id;
            if (w.stereoPairGroup == dst->stereoPairGroup && w.stereoChannel == "R") dstR = w.id;
        }
        if (srcR != 0 && dstR != 0)
            connectOne(srcR, dstR, src->jackSignalType);
    }

    syncPanelJackConnectedStates();
    return wireId;
}

bool PatchDocument::disconnectPanelWire(uint64_t wireId, bool recordUndo)
{
    const auto it = std::find_if(scene_.panelWires.begin(), scene_.panelWires.end(),
                                 [wireId](const PanelJackWire& pw) { return pw.id == wireId; });
    if (it == scene_.panelWires.end())
        return false;

    const uint64_t sWid = it->srcWidgetId;
    const uint64_t dWid = it->dstWidgetId;
    if (recordUndo)
        pushUndoSnapshot("Disconnect Front Panel Wire");

    const auto* sw = scene_.findWidget(sWid);
    const auto* dw = scene_.findWidget(dWid);
    const uint64_t sNid = resolveJackBackingNodeId(sw);
    const uint64_t dNid = resolveJackBackingNodeId(dw);

    scene_.panelWires.erase(it);
    if (sNid != 0 && dNid != 0) {
        cables_.erase(std::remove_if(cables_.begin(), cables_.end(), [sNid, dNid](const CableModel& c) {
            return c.srcNodeId == sNid && c.dstNodeId == dNid;
        }), cables_.end());
    }
    syncPanelJackConnectedStates();
    return true;
}

bool PatchDocument::disconnectPanelJacksByDst(uint64_t dstWidgetId, bool recordUndo)
{
    const size_t before = scene_.panelWires.size();
    std::string pairGrp, pairCh;
    if (const auto* w = scene_.findWidget(dstWidgetId)) {
        pairGrp = w->stereoPairGroup;
        pairCh = w->stereoChannel;
    }

    auto eraseDst = [this](uint64_t targetDstId) {
        for (const auto& pw : scene_.panelWires) {
            if (pw.dstWidgetId == targetDstId) {
                const uint64_t sNid = resolveJackBackingNodeId(scene_.findWidget(pw.srcWidgetId));
                const uint64_t dNid = resolveJackBackingNodeId(scene_.findWidget(pw.dstWidgetId));
                if (sNid != 0 && dNid != 0) {
                    cables_.erase(std::remove_if(cables_.begin(), cables_.end(), [sNid, dNid](const CableModel& c) {
                        return c.srcNodeId == sNid && c.dstNodeId == dNid;
                    }), cables_.end());
                }
            }
        }
        scene_.panelWires.erase(std::remove_if(scene_.panelWires.begin(), scene_.panelWires.end(),
            [targetDstId](const auto& pw) { return pw.dstWidgetId == targetDstId; }), scene_.panelWires.end());
    };

    if (recordUndo)
        pushUndoSnapshot("Unplug Front Panel Jack");

    eraseDst(dstWidgetId);

    if (!pairGrp.empty()) {
        const std::string mateCh = (pairCh == "L") ? "R" : "L";
        for (const auto& w : scene_.widgets) {
            if (w.stereoPairGroup == pairGrp && w.stereoChannel == mateCh)
                eraseDst(w.id);
        }
    }
    syncPanelJackConnectedStates();
    return scene_.panelWires.size() != before;
}

bool PatchDocument::disconnectPanelJacksBySrc(uint64_t srcWidgetId, bool recordUndo)
{
    const size_t before = scene_.panelWires.size();
    if (recordUndo)
        pushUndoSnapshot("Disconnect Jack Output Cables");

    for (const auto& pw : scene_.panelWires) {
        if (pw.srcWidgetId == srcWidgetId) {
            const uint64_t sNid = resolveJackBackingNodeId(scene_.findWidget(pw.srcWidgetId));
            const uint64_t dNid = resolveJackBackingNodeId(scene_.findWidget(pw.dstWidgetId));
            if (sNid != 0 && dNid != 0) {
                cables_.erase(std::remove_if(cables_.begin(), cables_.end(), [sNid, dNid](const CableModel& c) {
                    return c.srcNodeId == sNid && c.dstNodeId == dNid;
                }), cables_.end());
            }
        }
    }
    scene_.panelWires.erase(std::remove_if(scene_.panelWires.begin(), scene_.panelWires.end(),
        [srcWidgetId](const auto& pw) { return pw.srcWidgetId == srcWidgetId; }), scene_.panelWires.end());
    syncPanelJackConnectedStates();
    return scene_.panelWires.size() != before;
}

size_t PatchDocument::captureStatesSnapshot(const std::string& stateName, bool recordUndo)
{
    if (recordUndo)
        pushUndoSnapshot("Capture States Snapshot");
    StatesSnapshot snap;
    snap.name = stateName.empty() ? ("State " + std::to_string(scene_.states.size() + 1)) : stateName;
    for (const auto& w : scene_.widgets) {
        if (w.binding.targetNodeId != 0 && !w.binding.targetParamName.empty()) {
            if (const auto* nm = findNodeRecursive(w.binding.targetNodeId)) {
                if (nm->isParamLocked(w.binding.targetParamName))
                    continue; // Respect Row Lock padlock!
                if (const auto it = nm->params.find(w.binding.targetParamName); it != nm->params.end())
                    snap.widgetValues[w.id] = it->second;
            }
        }
        snap.layerVisibility[w.id] = w.visible;
    }
    for (const auto& g : scene_.layerGroups)
        snap.layerVisibility[g.id] = g.visible;
    snap.panelWires = scene_.panelWires;
    // Arrange initial 2D XY pad coordinates evenly in normalized [0.16..0.84]
    static constexpr float kCornersX[4] = {0.20f, 0.80f, 0.80f, 0.20f};
    static constexpr float kCornersY[4] = {0.20f, 0.20f, 0.80f, 0.80f};
    const size_t idx = scene_.states.size();
    if (idx < 4) {
        snap.statePosX = kCornersX[idx];
        snap.statePosY = kCornersY[idx];
    } else {
        const float ang = static_cast<float>(idx) * 2.39996f;
        snap.statePosX = std::clamp(0.5f + 0.34f * std::cos(ang), 0.10f, 0.90f);
        snap.statePosY = std::clamp(0.5f + 0.34f * std::sin(ang), 0.10f, 0.90f);
    }
    scene_.states.push_back(std::move(snap));
    scene_.activeStateIndex = static_cast<int>(scene_.states.size()) - 1;
    return scene_.states.size() - 1;
}

bool PatchDocument::recallStatesSnapshot(size_t index, bool recordUndo)
{
    if (index >= scene_.states.size())
        return false;
    if (recordUndo)
        pushUndoSnapshot("Recall State: " + scene_.states[index].name);

    const auto& snap = scene_.states[index];
    for (const auto& [wid, val] : snap.widgetValues) {
        if (const auto* w = scene_.findWidget(wid)) {
            if (const auto* nm = findNodeRecursive(w->binding.targetNodeId); nm && nm->isParamLocked(w->binding.targetParamName))
                continue;
            setNodeParam(w->binding.targetNodeId, w->binding.targetParamName, val, false);
        }
    }
    for (auto& w : scene_.widgets) {
        if (const auto it = snap.layerVisibility.find(w.id); it != snap.layerVisibility.end())
            w.visible = it->second;
    }
    for (auto& g : scene_.layerGroups) {
        if (const auto it = snap.layerVisibility.find(g.id); it != snap.layerVisibility.end())
            g.visible = it->second;
    }
    const auto prevWires = scene_.panelWires;
    scene_.panelWires = snap.panelWires;
    scene_.activeStateIndex = static_cast<int>(index);
    scene_.morphPadX = snap.statePosX;
    scene_.morphPadY = snap.statePosY;

    // Synchronize DSP cables matching removed/restored panel wires
    for (const auto& oldPw : prevWires) {
        const bool stillPresent = std::any_of(scene_.panelWires.begin(), scene_.panelWires.end(), [&](const PanelJackWire& npw) {
            return npw.srcWidgetId == oldPw.srcWidgetId && npw.dstWidgetId == oldPw.dstWidgetId;
        });
        if (stillPresent) continue;
        const uint64_t sNid = resolveJackBackingNodeId(scene_.findWidget(oldPw.srcWidgetId));
        const uint64_t dNid = resolveJackBackingNodeId(scene_.findWidget(oldPw.dstWidgetId));
        if (sNid != 0 && dNid != 0) {
            cables_.erase(std::remove_if(cables_.begin(), cables_.end(), [sNid, dNid](const CableModel& c) {
                return c.srcNodeId == sNid && c.dstNodeId == dNid;
            }), cables_.end());
        }
    }
    for (const auto& newPw : scene_.panelWires) {
        const auto* srcW = scene_.findWidget(newPw.srcWidgetId);
        const auto* dstW = scene_.findWidget(newPw.dstWidgetId);
        const uint64_t sNid = resolveJackBackingNodeId(srcW);
        const uint64_t dNid = resolveJackBackingNodeId(dstW);
        if (sNid == 0 || dNid == 0 || sNid == dNid) continue;
        const bool alreadyCabled = std::any_of(cables_.begin(), cables_.end(), [sNid, dNid](const CableModel& c) {
            return c.srcNodeId == sNid && c.dstNodeId == dNid;
        });
        if (alreadyCabled) continue;
        const auto* sNode = findNode(sNid);
        const auto* dNode = findNode(dNid);
        if (!sNode || !dNode) continue;
        const core::SignalType targetSig = (newPw.signalType == 0) ? core::SignalType::Audio
            : (newPw.signalType == 2 ? core::SignalType::Midi
            : (newPw.signalType == 3 ? core::SignalType::Data : core::SignalType::CV));
        uint32_t srcOutPort = 0u;
        core::SignalType cableSig = targetSig;
        if (sNode->processor) {
            uint32_t oi = 0;
            for (const auto& pd : sNode->processor->getPorts()) {
                if (!pd.isOutput) continue;
                if (pd.type == targetSig) { srcOutPort = oi; cableSig = pd.type; break; }
                if (oi == 0) cableSig = pd.type;
                ++oi;
            }
        }
        uint32_t dstInPort = 0u;
        if (dNode->processor) {
            uint32_t ii = 0;
            for (const auto& pd : dNode->processor->getPorts()) {
                if (!pd.isOutput && pd.type == cableSig) { dstInPort = ii; break; }
                if (!pd.isOutput) ++ii;
            }
        }
        addCable(cableSig, sNid, srcOutPort, dNid, dstInPort, false);
    }
    syncPanelJackConnectedStates();
    return true;
}

bool PatchDocument::replaceStatesSnapshot(size_t index, bool recordUndo)
{
    if (index >= scene_.states.size())
        return false;
    if (recordUndo)
        pushUndoSnapshot("Replace State: " + scene_.states[index].name);
    auto& st = scene_.states[index];
    const float prevX = st.statePosX;
    const float prevY = st.statePosY;
    const std::string prevName = st.name;
    st.widgetValues.clear();
    st.layerVisibility.clear();
    for (const auto& w : scene_.widgets) {
        if (w.binding.targetNodeId != 0 && !w.binding.targetParamName.empty()) {
            if (const auto* nm = findNodeRecursive(w.binding.targetNodeId)) {
                if (!nm->isParamLocked(w.binding.targetParamName)) {
                    if (const auto it = nm->params.find(w.binding.targetParamName); it != nm->params.end())
                        st.widgetValues[w.id] = it->second;
                }
            }
        }
        st.layerVisibility[w.id] = w.visible;
    }
    for (const auto& g : scene_.layerGroups)
        st.layerVisibility[g.id] = g.visible;
    st.panelWires = scene_.panelWires;
    st.name = prevName;
    st.statePosX = prevX;
    st.statePosY = prevY;
    scene_.activeStateIndex = static_cast<int>(index);
    return true;
}

bool PatchDocument::deleteStatesSnapshot(size_t index, bool recordUndo)
{
    if (index >= scene_.states.size())
        return false;
    if (recordUndo)
        pushUndoSnapshot("Delete State");
    scene_.states.erase(scene_.states.begin() + static_cast<ptrdiff_t>(index));
    if (scene_.states.empty())
        scene_.activeStateIndex = 0;
    else
        scene_.activeStateIndex = std::clamp(scene_.activeStateIndex, 0, static_cast<int>(scene_.states.size()) - 1);
    return true;
}

bool PatchDocument::renameStatesSnapshot(size_t index, std::string newName)
{
    if (index >= scene_.states.size() || newName.empty())
        return false;
    pushUndoSnapshot("Rename State");
    scene_.states[index].name = std::move(newName);
    return true;
}

std::vector<float> PatchDocument::computeStateMorphWeightsXY(float normX, float normY) const
{
    std::vector<float> weights(scene_.states.size(), 0.0f);
    if (scene_.states.empty())
        return weights;
    const float x = std::clamp(normX, 0.0f, 1.0f);
    const float y = std::clamp(normY, 0.0f, 1.0f);

    double sumW = 0.0;
    for (size_t i = 0; i < scene_.states.size(); ++i) {
        const float dx = x - scene_.states[i].statePosX;
        const float dy = y - scene_.states[i].statePosY;
        const float d2 = dx * dx + dy * dy;
        if (d2 < 1.0e-5f) {
            std::fill(weights.begin(), weights.end(), 0.0f);
            weights[i] = 1.0f;
            return weights;
        }
        const double wi = 1.0 / (static_cast<double>(d2) + 0.0025);
        weights[i] = static_cast<float>(wi);
        sumW += wi;
    }
    if (sumW > 0.0) {
        const float inv = static_cast<float>(1.0 / sumW);
        for (auto& w : weights) w *= inv;
    }
    return weights;
}

bool PatchDocument::morphStatesXY(float normX, float normY, bool snapDiscrete)
{
    if (scene_.states.empty())
        return false;
    scene_.morphPadX = std::clamp(normX, 0.0f, 1.0f);
    scene_.morphPadY = std::clamp(normY, 0.0f, 1.0f);

    const auto weights = computeStateMorphWeightsXY(scene_.morphPadX, scene_.morphPadY);
    size_t nearestIdx = 0;
    float maxW = -1.0f;
    for (size_t i = 0; i < weights.size(); ++i) {
        if (weights[i] > maxW) {
            maxW = weights[i];
            nearestIdx = i;
        }
    }

    for (const auto& w : scene_.widgets) {
        if (w.binding.targetNodeId == 0 || w.binding.targetParamName.empty())
            continue;
        if (const auto* nm = findNodeRecursive(w.binding.targetNodeId); nm && nm->isParamLocked(w.binding.targetParamName))
            continue;

        const bool isDiscrete = (w.kind == SceneWidgetKind::ToggleButton || w.kind == SceneWidgetKind::MomentaryButton
            || w.kind == SceneWidgetKind::ComboBox || w.kind == SceneWidgetKind::RadioGroup
            || w.binding.step >= 0.99f);

        if (isDiscrete && snapDiscrete) {
            const auto& nearestVals = scene_.states[nearestIdx].widgetValues;
            if (const auto it = nearestVals.find(w.id); it != nearestVals.end())
                setNodeParam(w.binding.targetNodeId, w.binding.targetParamName, it->second, false);
            continue;
        }

        double accum = 0.0;
        double usedW = 0.0;
        for (size_t si = 0; si < scene_.states.size(); ++si) {
            const auto& vals = scene_.states[si].widgetValues;
            if (const auto it = vals.find(w.id); it != vals.end()) {
                accum += static_cast<double>(it->second) * static_cast<double>(weights[si]);
                usedW += static_cast<double>(weights[si]);
            }
        }
        if (usedW > 1.0e-5)
            setNodeParam(w.binding.targetNodeId, w.binding.targetParamName, static_cast<float>(accum / usedW), false);
    }
    scene_.activeStateIndex = static_cast<int>(nearestIdx);
    return true;
}

nlohmann::json PatchDocument::exportLookBundleJson() const
{
    return {
        {"format", "plugit.pluglook.v2"},
        {"pluglookVersion", 2},
        {"backgroundColor", scene_.backgroundColor},
        {"accentColor", scene_.accentColor},
        {"skin", skinPresetToStr(scene_.skin)},
        {"shaderPresetId", scene_.shaderPresetId},
        {"customFragmentShader", scene_.customFragmentShader},
        {"gpuShaderEnabled", scene_.gpuShaderEnabled},
        {"cableAlpha", scene_.cableAlpha},
        {"fontName", scene_.fontName},
        {"customFontName", scene_.customFontName},
        {"customFontDataBase64", scene_.customFontDataBase64},
        {"lookMode", scene_.lookMode},
        {"layoutStyle", scene_.layoutStyle},
        {"showSectionPlates", scene_.showSectionPlates},
        {"borderRadiusPx", scene_.borderRadiusPx},
        {"headerStyle", scene_.headerStyle},
        {"borderOpacity", scene_.borderOpacity},
        {"letterTracking", scene_.letterTracking},
        {"knobStyle", scene_.knobStyle},
        {"sliderStyle", scene_.sliderStyle},
        {"toggleStyle", scene_.toggleStyle},
        {"keyboardStyle", scene_.keyboardStyle},
        {"meterStyle", scene_.meterStyle},
        {"dockPosition", scene_.dockPosition},
        {"dockSizePx", scene_.dockSizePx},
        {"dockColor", scene_.dockColor},
        {"plateColor", scene_.plateColor},
        {"textColor", scene_.textColor},
        {"knobsColor", scene_.knobsColor},
        {"hasWoodCheeks", scene_.hasWoodCheeks},
        {"noSectionBadges", scene_.noSectionBadges},
        {"singleAccentOnly", scene_.singleAccentOnly},
        {"uppercaseLabels", scene_.uppercaseLabels},
        {"cornerScrews", scene_.cornerScrews},
        {"bevelChrome", scene_.bevelChrome},
        {"backgroundImagePath", scene_.backgroundImagePath},
        {"backgroundImageMode", scene_.backgroundImageMode},
        {"backgroundImageDataBase64", scene_.backgroundImageDataBase64},
    };
}

bool PatchDocument::applyLookBundleJson(const nlohmann::json& look, bool recordUndo)
{
    if (!look.is_object() || (!look.contains("skin") && !look.contains("layoutStyle")))
        return false;
    if (recordUndo)
        pushUndoSnapshot("Apply .pluglook Theme");
    scene_.backgroundColor = look.value("backgroundColor", scene_.backgroundColor);
    scene_.accentColor = look.value("accentColor", scene_.accentColor);
    scene_.skin = strToSkinPreset(look.value("skin", skinPresetToStr(scene_.skin)));
    scene_.shaderPresetId = look.value("shaderPresetId", scene_.shaderPresetId);
    if (look.contains("customFragmentShader"))
        scene_.customFragmentShader = look.value("customFragmentShader", scene_.customFragmentShader);
    scene_.gpuShaderEnabled = look.value("gpuShaderEnabled", scene_.gpuShaderEnabled);
    scene_.cableAlpha = look.value("cableAlpha", scene_.cableAlpha);
    scene_.fontName = look.value("fontName", scene_.fontName);
    if (look.contains("customFontName"))
        scene_.customFontName = look.value("customFontName", "");
    if (look.contains("customFontDataBase64"))
        scene_.customFontDataBase64 = look.value("customFontDataBase64", "");
    scene_.lookMode = look.value("lookMode", scene_.lookMode);
    scene_.layoutStyle = look.value("layoutStyle", scene_.layoutStyle);
    scene_.showSectionPlates = look.value("showSectionPlates", scene_.showSectionPlates);
    scene_.borderRadiusPx = look.value("borderRadiusPx", scene_.borderRadiusPx);
    scene_.headerStyle = look.value("headerStyle", scene_.headerStyle);
    scene_.borderOpacity = look.value("borderOpacity", scene_.borderOpacity);
    scene_.letterTracking = look.value("letterTracking", scene_.letterTracking);
    scene_.knobStyle = look.value("knobStyle", scene_.knobStyle);
    scene_.sliderStyle = look.value("sliderStyle", scene_.sliderStyle);
    scene_.toggleStyle = look.value("toggleStyle", scene_.toggleStyle);
    scene_.keyboardStyle = look.value("keyboardStyle", scene_.keyboardStyle);
    scene_.meterStyle = look.value("meterStyle", scene_.meterStyle);
    scene_.dockPosition = look.value("dockPosition", scene_.dockPosition);
    scene_.dockSizePx = look.value("dockSizePx", scene_.dockSizePx);
    scene_.dockColor = look.value("dockColor", scene_.dockColor);
    scene_.plateColor = look.value("plateColor", scene_.plateColor);
    scene_.textColor = look.value("textColor", scene_.textColor);
    scene_.knobsColor = look.value("knobsColor", scene_.knobsColor);
    scene_.hasWoodCheeks = look.value("hasWoodCheeks", scene_.hasWoodCheeks);
    scene_.noSectionBadges = look.value("noSectionBadges", scene_.noSectionBadges);
    scene_.singleAccentOnly = look.value("singleAccentOnly", scene_.singleAccentOnly);
    scene_.uppercaseLabels = look.value("uppercaseLabels", scene_.uppercaseLabels);
    scene_.cornerScrews = look.value("cornerScrews", scene_.cornerScrews);
    scene_.bevelChrome = look.value("bevelChrome", scene_.bevelChrome);
    if (look.contains("backgroundImagePath"))
        scene_.backgroundImagePath = look.value("backgroundImagePath", "");
    if (look.contains("backgroundImageMode"))
        scene_.backgroundImageMode = look.value("backgroundImageMode", 0);
    if (look.contains("backgroundImageDataBase64"))
        scene_.backgroundImageDataBase64 = look.value("backgroundImageDataBase64", "");

    const int ver = look.value("pluglookVersion", 1);
    for (auto& w : scene_.widgets) {
        w.accentColor = scene_.accentColor;
        if (ver >= 2) {
            w.textColor = scene_.textColor;
            w.cornerRadius = scene_.borderRadiusPx;
            if (w.kind != SceneWidgetKind::Shape)
                w.bgColor = scene_.plateColor;
        }
    }
    return true;
}

std::vector<std::string> PatchDocument::undoDescriptions() const
{
    std::vector<std::string> out;
    out.reserve(undoStack_.size());
    for (const auto& u : undoStack_)
        out.push_back(u.description);
    return out;
}

bool PatchDocument::undoTo(size_t historyIndex, const nodes::NodeRegistry& registry)
{
    if (historyIndex >= undoStack_.size())
        return false;
    while (undoStack_.size() > historyIndex) {
        if (!undo(registry))
            return false;
    }
    return true;
}

size_t PatchDocument::batchSwapNodesByType(
    const std::string& fromTypeId, const std::string& toTypeId,
    const nodes::NodeRegistry& registry, bool recordUndo)
{
    if (fromTypeId.empty() || toTypeId.empty() || fromTypeId == toTypeId)
        return 0;
    if (!registry.create(toTypeId))
        return 0;
    std::vector<uint64_t> matches;
    for (const auto& n : nodes_) {
        if (n.typeId == fromTypeId && n.id != masterOutNodeId_)
            matches.push_back(n.id);
    }
    if (matches.empty())
        return 0;
    if (recordUndo)
        pushUndoSnapshot("Batch Swap " + fromTypeId + " -> " + toTypeId);
    size_t swapped = 0;
    for (uint64_t id : matches) {
        if (swapNodePreserveCables(id, registry, toTypeId, false))
            ++swapped;
    }
    return swapped;
}

size_t PatchDocument::batchSetParameter(
    const std::vector<uint64_t>& nodeIds, const std::string& paramName,
    float plainValue, bool recordUndo)
{
    if (nodeIds.empty() || paramName.empty())
        return 0;
    if (recordUndo)
        pushUndoSnapshot("Batch Edit " + paramName);
    size_t updated = 0;
    for (uint64_t nid : nodeIds) {
        if (setNodeParam(nid, paramName, plainValue, false))
            ++updated;
    }
    return updated;
}

void PatchDocument::setCanvasBookmark(int slot, CanvasBookmark bookmark)
{
    if (slot < 0 || slot >= static_cast<int>(canvasBookmarks_.size()))
        return;
    canvasBookmarks_[static_cast<size_t>(slot)] = std::move(bookmark);
    ++changeRevision_;
}

const CanvasBookmark* PatchDocument::canvasBookmark(int slot) const noexcept
{
    if (slot < 0 || slot >= static_cast<int>(canvasBookmarks_.size()))
        return nullptr;
    return &canvasBookmarks_[static_cast<size_t>(slot)];
}

} // namespace plugit::model
