#include "plugit/model/PatchDocument.h"
#include <algorithm>
#include <cmath>
#include <queue>
#include <unordered_map>
#include <unordered_set>

namespace plugit::model {

bool PatchDocument::spliceNodeOnCable(uint64_t cableId, uint64_t insertedNodeId, bool recordUndo)
{
    const auto cIt = std::find_if(cables_.begin(), cables_.end(), [cableId](const auto& c) { return c.id == cableId; });
    if (cIt == cables_.end())
        return false;

    const CableModel orig = *cIt;
    if (orig.srcNodeId == insertedNodeId || orig.dstNodeId == insertedNodeId)
        return false;

    const auto* ins = findNode(insertedNodeId);
    if (!ins || !ins->processor)
        return false;

    int firstInIdx = -1;
    int secondInIdx = -1;
    int firstOutIdx = -1;
    int secondOutIdx = -1;
    uint32_t inCount = 0;
    uint32_t outCount = 0;
    for (const auto& port : ins->processor->getPorts()) {
        if (port.isOutput) {
            if (port.type == orig.signalType) {
                if (firstOutIdx < 0) firstOutIdx = static_cast<int>(outCount);
                else if (secondOutIdx < 0) secondOutIdx = static_cast<int>(outCount);
            }
            ++outCount;
        } else {
            if (port.type == orig.signalType) {
                if (firstInIdx < 0) firstInIdx = static_cast<int>(inCount);
                else if (secondInIdx < 0) secondInIdx = static_cast<int>(inCount);
            }
            ++inCount;
        }
    }
    if (firstInIdx < 0 || firstOutIdx < 0)
        return false;

    // Detect stereo pair mate cable across any audio ports (e.g. L/R even when port 0 is MIDI)
    uint64_t mateCableId = 0;
    CableModel mateOrig{};
    if (orig.signalType == core::SignalType::Audio && secondInIdx >= 0 && secondOutIdx >= 0) {
        std::vector<uint32_t> srcAudOuts;
        if (const auto* sn = findNode(orig.srcNodeId); sn && sn->processor) {
            uint32_t idx = 0;
            for (const auto& p : sn->processor->getPorts()) {
                if (p.isOutput) {
                    if (p.type == core::SignalType::Audio) srcAudOuts.push_back(idx);
                    ++idx;
                }
            }
        }
        std::vector<uint32_t> dstAudIns;
        if (const auto* dn = findNode(orig.dstNodeId); dn && dn->processor) {
            uint32_t idx = 0;
            for (const auto& p : dn->processor->getPorts()) {
                if (!p.isOutput) {
                    if (p.type == core::SignalType::Audio) dstAudIns.push_back(idx);
                    ++idx;
                }
            }
        }
        auto findPairPort = [](const std::vector<uint32_t>& vec, uint32_t p) -> uint32_t {
            for (size_t k = 0; k + 1 < vec.size(); k += 2) {
                if (vec[k] == p) return vec[k + 1];
                if (vec[k + 1] == p) return vec[k];
            }
            return UINT32_MAX;
        };
        const uint32_t wantSrcPort = !srcAudOuts.empty() ? findPairPort(srcAudOuts, orig.srcPort)
                                   : ((orig.srcPort == 0u) ? 1u : (orig.srcPort == 1u ? 0u : UINT32_MAX));
        const uint32_t wantDstPort = !dstAudIns.empty() ? findPairPort(dstAudIns, orig.dstPort)
                                   : ((orig.dstPort == 0u) ? 1u : (orig.dstPort == 1u ? 0u : UINT32_MAX));
        if (wantSrcPort != UINT32_MAX && wantDstPort != UINT32_MAX) {
            for (const auto& c : cables_) {
                if (c.id != orig.id && c.signalType == core::SignalType::Audio
                    && c.srcNodeId == orig.srcNodeId && c.dstNodeId == orig.dstNodeId
                    && c.srcPort == wantSrcPort && c.dstPort == wantDstPort) {
                    mateCableId = c.id;
                    mateOrig = c;
                    break;
                }
            }
        }
    }

    if (recordUndo)
        pushUndoSnapshot(mateCableId != 0 ? "Auto-Splice Stereo Pair" : "Auto-Splice Node");

    cables_.erase(std::find_if(cables_.begin(), cables_.end(), [cableId](const auto& c) { return c.id == cableId; }));
    if (mateCableId != 0) {
        const bool origIsLeft = (orig.srcPort < mateOrig.srcPort);
        const uint32_t inA = static_cast<uint32_t>(origIsLeft ? firstInIdx : secondInIdx);
        const uint32_t outA = static_cast<uint32_t>(origIsLeft ? firstOutIdx : secondOutIdx);
        const uint32_t inB = static_cast<uint32_t>(origIsLeft ? secondInIdx : firstInIdx);
        const uint32_t outB = static_cast<uint32_t>(origIsLeft ? secondOutIdx : firstOutIdx);
        cables_.erase(std::find_if(cables_.begin(), cables_.end(), [mateCableId](const auto& c) { return c.id == mateCableId; }));
        addCable(orig.signalType, orig.srcNodeId, orig.srcPort, insertedNodeId, inA, false);
        addCable(orig.signalType, insertedNodeId, outA, orig.dstNodeId, orig.dstPort, false);
        addCable(mateOrig.signalType, mateOrig.srcNodeId, mateOrig.srcPort, insertedNodeId, inB, false);
        addCable(mateOrig.signalType, insertedNodeId, outB, mateOrig.dstNodeId, mateOrig.dstPort, false);
    } else {
        addCable(orig.signalType, orig.srcNodeId, orig.srcPort, insertedNodeId, static_cast<uint32_t>(firstInIdx), false);
        addCable(orig.signalType, insertedNodeId, static_cast<uint32_t>(firstOutIdx), orig.dstNodeId, orig.dstPort, false);
    }
    return true;
}

uint64_t PatchDocument::addGroupFrame(GraphGroupFrame frame, bool recordUndo)
{
    if (recordUndo)
        pushUndoSnapshot();
    if (frame.id == 0)
        frame.id = nextId_++;
    frame.w = std::max(160.0f, frame.w);
    frame.h = std::max(100.0f, frame.h);
    frames_.push_back(std::move(frame));
    return frames_.back().id;
}

bool PatchDocument::removeGroupFrame(uint64_t frameId, bool recordUndo, bool deleteContents)
{
    const auto it = std::find_if(frames_.begin(), frames_.end(), [frameId](const auto& f) { return f.id == frameId; });
    if (it == frames_.end())
        return false;
    if (recordUndo)
        pushUndoSnapshot(deleteContents ? "Delete Frame & Contents" : "Delete Frame");

    const GraphGroupFrame victim = *it;
    frames_.erase(it);

    if (deleteContents) {
        std::vector<uint64_t> insideIds;
        for (const auto& n : nodes_) {
            if (n.x >= victim.x && n.x <= (victim.x + victim.w)
                && n.y >= victim.y && n.y <= (victim.y + victim.h))
                insideIds.push_back(n.id);
        }
        for (uint64_t id : insideIds)
            removeNode(id, false);
    }
    return true;
}

GraphGroupFrame* PatchDocument::findGroupFrame(uint64_t frameId) noexcept
{
    for (auto& f : frames_) {
        if (f.id == frameId)
            return &f;
    }
    return nullptr;
}

const GraphGroupFrame* PatchDocument::findGroupFrame(uint64_t frameId) const noexcept
{
    for (const auto& f : frames_) {
        if (f.id == frameId)
            return &f;
    }
    return nullptr;
}

void PatchDocument::alignSelectedNodes(std::span<const uint64_t> nodeIds, AlignMode mode, bool recordUndo)
{
    std::vector<NodeModel*> targets;
    targets.reserve(nodeIds.size());
    for (uint64_t id : nodeIds) {
        if (auto* nm = findNode(id))
            targets.push_back(nm);
    }
    if (targets.size() < 2)
        return;

    if (recordUndo)
        pushUndoSnapshot();

    switch (mode) {
    case AlignMode::Left: {
        float minX = targets[0]->x;
        for (const auto* n : targets) minX = std::min(minX, n->x);
        for (auto* n : targets) n->x = minX;
        break;
    }
    case AlignMode::Right: {
        float maxX = targets[0]->x;
        for (const auto* n : targets) maxX = std::max(maxX, n->x);
        for (auto* n : targets) n->x = maxX;
        break;
    }
    case AlignMode::Top: {
        float minY = targets[0]->y;
        for (const auto* n : targets) minY = std::min(minY, n->y);
        for (auto* n : targets) n->y = minY;
        break;
    }
    case AlignMode::Bottom: {
        float maxY = targets[0]->y;
        for (const auto* n : targets) maxY = std::max(maxY, n->y);
        for (auto* n : targets) n->y = maxY;
        break;
    }
    case AlignMode::HorizontalCenter: {
        float avgX = 0.0f;
        for (const auto* n : targets) avgX += n->x;
        avgX = std::round((avgX / static_cast<float>(targets.size())) / 24.0f) * 24.0f;
        for (auto* n : targets) n->x = avgX;
        break;
    }
    case AlignMode::VerticalCenter: {
        float avgY = 0.0f;
        for (const auto* n : targets) avgY += n->y;
        avgY = std::round((avgY / static_cast<float>(targets.size())) / 24.0f) * 24.0f;
        for (auto* n : targets) n->y = avgY;
        break;
    }
    case AlignMode::DistributeH: {
        std::sort(targets.begin(), targets.end(), [](const auto* a, const auto* b) { return a->x < b->x; });
        const float minX = targets.front()->x;
        const float maxX = targets.back()->x;
        const float step = (maxX - minX) / static_cast<float>(targets.size() - 1);
        for (size_t i = 0; i < targets.size(); ++i)
            targets[i]->x = minX + step * static_cast<float>(i);
        break;
    }
    case AlignMode::DistributeV:
    case AlignMode::DistributeVLeft: {
        std::sort(targets.begin(), targets.end(), [](const auto* a, const auto* b) { return a->y < b->y; });
        const float minY = targets.front()->y;
        const float maxY = targets.back()->y;
        const float step = (maxY - minY) / static_cast<float>(targets.size() - 1);
        for (size_t i = 0; i < targets.size(); ++i)
            targets[i]->y = minY + step * static_cast<float>(i);
        break;
    }
    case AlignMode::DistributeHTop: {
        std::sort(targets.begin(), targets.end(), [](const auto* a, const auto* b) { return a->x < b->x; });
        const float minX = targets.front()->x;
        const float maxX = targets.back()->x;
        const float step = (maxX - minX) / static_cast<float>(targets.size() - 1);
        for (size_t i = 0; i < targets.size(); ++i)
            targets[i]->x = minX + step * static_cast<float>(i);
        break;
    }
    }
}

void PatchDocument::arrangeNodesAutoLayout(bool recordUndo)
{
    if (nodes_.empty())
        return;
    if (recordUndo)
        pushUndoSnapshot();

    std::unordered_map<uint64_t, size_t> idToIdx;
    for (size_t i = 0; i < nodes_.size(); ++i)
        idToIdx[nodes_[i].id] = i;

    std::vector<std::vector<size_t>> adj(nodes_.size());
    std::vector<size_t> inDeg(nodes_.size(), 0);
    for (const auto& c : cables_) {
        const auto sIt = idToIdx.find(c.srcNodeId);
        const auto dIt = idToIdx.find(c.dstNodeId);
        if (sIt != idToIdx.end() && dIt != idToIdx.end() && sIt->second != dIt->second) {
            adj[sIt->second].push_back(dIt->second);
            ++inDeg[dIt->second];
        }
    }

    std::vector<int> rank(nodes_.size(), 0);
    std::queue<size_t> q;
    for (size_t i = 0; i < nodes_.size(); ++i) {
        if (inDeg[i] == 0)
            q.push(i);
    }

    size_t visited = 0;
    while (!q.empty()) {
        const size_t u = q.front();
        q.pop();
        ++visited;
        for (const size_t v : adj[u]) {
            rank[v] = std::max(rank[v], rank[u] + 1);
            if (--inDeg[v] == 0)
                q.push(v);
        }
    }
    // Assign cycle remnants cleanly after visited nodes
    int maxRank = 0;
    for (int r : rank) maxRank = std::max(maxRank, r);
    if (visited < nodes_.size()) {
        for (size_t i = 0; i < nodes_.size(); ++i) {
            if (inDeg[i] > 0)
                rank[i] = maxRank + 1;
        }
    }

    std::unordered_map<int, std::vector<size_t>> columns;
    for (size_t i = 0; i < nodes_.size(); ++i)
        columns[rank[i]].push_back(i);

    for (auto& [col, indices] : columns) {
        std::sort(indices.begin(), indices.end(), [&](size_t a, size_t b) {
            return nodes_[a].y < nodes_[b].y;
        });
        float y = 72.0f;
        for (const size_t idx : indices) {
            nodes_[idx].x = 72.0f + static_cast<float>(col) * 264.0f;
            nodes_[idx].y = y;
            float estHeight = 120.0f;
            if (nodes_[idx].processor) {
                const size_t pCount = nodes_[idx].processor->getParameters().size();
                const size_t portCount = nodes_[idx].processor->getPorts().size();
                estHeight = 48.0f + static_cast<float>(portCount) * 14.0f + static_cast<float>(pCount) * 22.0f;
            }
            y += std::max(120.0f, estHeight) + 28.0f;
        }
    }
}

ParameterBindingModel* PatchDocument::findMutableBindingForParam(uint64_t nodeId, const std::string& paramName) noexcept
{
    for (auto& w : scene_.widgets) {
        if (w.binding.targetNodeId == nodeId && w.binding.targetParamName == paramName)
            return &w.binding;
        if (w.kind == SceneWidgetKind::XYPad && w.bindingY.targetNodeId == nodeId && w.bindingY.targetParamName == paramName)
            return &w.bindingY;
    }
    for (auto& b : bindings_) {
        if (b.targetNodeId == nodeId && b.targetParamName == paramName)
            return &b;
    }
    return nullptr;
}

const ParameterBindingModel* PatchDocument::findBindingForParam(uint64_t nodeId, const std::string& paramName) const noexcept
{
    for (const auto& w : scene_.widgets) {
        if (w.binding.targetNodeId == nodeId && w.binding.targetParamName == paramName)
            return &w.binding;
        if (w.kind == SceneWidgetKind::XYPad && w.bindingY.targetNodeId == nodeId && w.bindingY.targetParamName == paramName)
            return &w.bindingY;
    }
    for (const auto& b : bindings_) {
        if (b.targetNodeId == nodeId && b.targetParamName == paramName)
            return &b;
    }
    return nullptr;
}

} // namespace plugit::model
