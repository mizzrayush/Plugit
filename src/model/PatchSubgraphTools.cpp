#include "plugit/model/PatchDocument.h"
#include "plugit/nodes/ContainerNodes6B.h"
#include "plugit/nodes/PolyContainerNode.h"
#include <algorithm>
#include <cmath>
#include <fstream>
#include <map>
#include <unordered_map>
#include <unordered_set>

namespace plugit::model {
namespace {

bool isSubInType(std::string_view tid, core::SignalType& outType) noexcept
{
    if (tid == "sub.in_audio") { outType = core::SignalType::Audio; return true; }
    if (tid == "sub.in_cv")    { outType = core::SignalType::CV;    return true; }
    if (tid == "sub.in_midi")  { outType = core::SignalType::Midi;  return true; }
    if (tid == "sub.in_data")  { outType = core::SignalType::Data;  return true; }
    return false;
}

bool isSubOutType(std::string_view tid, core::SignalType& outType) noexcept
{
    if (tid == "sub.out_audio") { outType = core::SignalType::Audio; return true; }
    if (tid == "sub.out_cv")    { outType = core::SignalType::CV;    return true; }
    if (tid == "sub.out_midi")  { outType = core::SignalType::Midi;  return true; }
    if (tid == "sub.out_data")  { outType = core::SignalType::Data;  return true; }
    return false;
}

const char* subInTypeForSignal(core::SignalType t) noexcept
{
    switch (t) {
    case core::SignalType::CV:   return "sub.in_cv";
    case core::SignalType::Midi: return "sub.in_midi";
    case core::SignalType::Data:
    case core::SignalType::SceneObject:
    case core::SignalType::SceneMaterial:
    case core::SignalType::SceneSurface: return "sub.in_data";
    default: return "sub.in_audio";
    }
}

const char* subOutTypeForSignal(core::SignalType t) noexcept
{
    switch (t) {
    case core::SignalType::CV:   return "sub.out_cv";
    case core::SignalType::Midi: return "sub.out_midi";
    case core::SignalType::Data:
    case core::SignalType::SceneObject:
    case core::SignalType::SceneMaterial:
    case core::SignalType::SceneSurface: return "sub.out_data";
    default: return "sub.out_audio";
    }
}

int readPortOrder(const NodeModel& nm) noexcept
{
    if (const auto it = nm.params.find("portIndex"); it != nm.params.end())
        return static_cast<int>(std::round(it->second));
    return 0;
}

} // namespace

void PatchDocument::syncMacroGroupPorts(NodeModel& groupNode)
{
    auto* macro = dynamic_cast<nodes::MacroGroupNode*>(groupNode.processor.get());
    auto* mod = dynamic_cast<nodes::ModuleContainerNode*>(groupNode.processor.get());
    auto* sub = dynamic_cast<nodes::SubgraphContainerNode*>(groupNode.processor.get());
    auto* zdf = dynamic_cast<nodes::ZdfSubgraphNode*>(groupNode.processor.get());
    if ((!macro && !mod && !sub && !zdf) || !groupNode.subgraph)
        return;

    struct Entry {
        NodeModel* node = nullptr;
        core::SignalType sig = core::SignalType::Audio;
        bool isOutput = false;
        int order = 0;
    };
    std::vector<Entry> ins, outs;
    for (auto& sn : groupNode.subgraph->nodes_) {
        core::SignalType sig = core::SignalType::Audio;
        if (isSubInType(sn.typeId, sig))
            ins.push_back(Entry{&sn, sig, false, readPortOrder(sn)});
        else if (isSubOutType(sn.typeId, sig))
            outs.push_back(Entry{&sn, sig, true, readPortOrder(sn)});
    }

    if (ins.empty() && outs.empty()) {
        if (macro) macro->clearDynamicPorts();
        if (mod) mod->clearDynamicPorts();
        if (sub) sub->clearDynamicPorts();
        if (zdf) zdf->clearDynamicPorts();
        return;
    }

    auto cmp = [](const Entry& a, const Entry& b) {
        if (a.order != b.order) return a.order < b.order;
        return a.node->id < b.node->id;
    };
    std::sort(ins.begin(), ins.end(), cmp);
    std::sort(outs.begin(), outs.end(), cmp);

    std::vector<core::PortDescriptor> descs;
    std::vector<std::string> names;
    descs.reserve(ins.size() + outs.size());
    names.reserve(ins.size() + outs.size());

    for (size_t i = 0; i < ins.size(); ++i) {
        const float idxF = static_cast<float>(i);
        ins[i].node->params["portIndex"] = idxF;
        if (ins[i].node->processor) ins[i].node->processor->setParameter(0, idxF);
        names.push_back(ins[i].node->label.empty() ? ("In " + std::to_string(i + 1)) : ins[i].node->label);
        descs.push_back(core::PortDescriptor{"", ins[i].sig, false});
    }
    for (size_t i = 0; i < outs.size(); ++i) {
        const float idxF = static_cast<float>(i);
        outs[i].node->params["portIndex"] = idxF;
        if (outs[i].node->processor) outs[i].node->processor->setParameter(0, idxF);
        names.push_back(outs[i].node->label.empty() ? ("Out " + std::to_string(i + 1)) : outs[i].node->label);
        descs.push_back(core::PortDescriptor{"", outs[i].sig, true});
    }

    if (macro)
        macro->setDynamicPorts(std::move(descs), std::move(names));
    else if (mod)
        mod->setDynamicPorts(std::move(descs), std::move(names));
    else if (sub)
        sub->setDynamicPorts(std::move(descs), std::move(names));
    else if (zdf)
        zdf->setDynamicPorts(std::move(descs), std::move(names));
}

uint64_t PatchDocument::encapsulateSelectionIntoSubgraph(
    std::span<const uint64_t> nodeIds,
    const nodes::NodeRegistry& registry,
    const std::string& groupName,
    bool recordUndo,
    const std::string& containerTypeId)
{
    std::unordered_set<uint64_t> sel;
    for (uint64_t id : nodeIds) {
        if (const auto* n = findNode(id)) {
            if (n->id != masterOutNodeId_ && n->typeId != "core.audio_out")
                sel.insert(id);
        }
    }
    if (sel.empty())
        return 0;

    const std::string chosenType = (!containerTypeId.empty() && registry.contains(containerTypeId))
        ? containerTypeId
        : std::string("core.macro_group");
    auto macroProc = registry.create(chosenType);
    if (!macroProc)
        return 0;

    if (recordUndo)
        pushUndoSnapshot(chosenType == "mod.module" ? "Group Selection into Module" : "Group Selection into Subgraph");

    float sumX = 0.0f, sumY = 0.0f;
    float minX = 1.0e9f, maxX = -1.0e9f, minY = 1.0e9f;
    size_t count = 0;
    for (const auto& n : nodes_) {
        if (sel.contains(n.id)) {
            sumX += n.x; sumY += n.y;
            minX = std::min(minX, n.x);
            maxX = std::max(maxX, n.x);
            minY = std::min(minY, n.y);
            ++count;
        }
    }
    const float cx = count > 0 ? sumX / static_cast<float>(count) : 240.0f;
    const float cy = count > 0 ? sumY / static_cast<float>(count) : 160.0f;

    const uint64_t groupId = nextId_++;
    NodeModel group;
    group.id = groupId;
    group.typeId = chosenType;
    group.label = groupName.empty() ? (chosenType == "mod.module" ? "Module" : "Subgraph") : groupName;
    group.x = cx;
    group.y = cy;
    for (const auto& p : macroProc->getParameters())
        group.params[p.id] = p.defaultValue;
    group.processor = std::move(macroProc);
    group.subgraph = std::make_unique<PatchDocument>();
    group.subgraph->nextId_ = std::max<uint64_t>(nextId_ + 10000, 20000);

    // Move selected nodes into group.subgraph
    std::vector<NodeModel> remainingNodes;
    remainingNodes.reserve(nodes_.size());
    for (auto& n : nodes_) {
        if (sel.contains(n.id)) {
            group.subgraph->nextId_ = std::max(group.subgraph->nextId_, n.id + 1);
            group.subgraph->nodes_.push_back(std::move(n));
        } else {
            remainingNodes.push_back(std::move(n));
        }
    }
    nodes_ = std::move(remainingNodes);

    // Partition cables: internal, incoming (ext->sel), outgoing (sel->ext), external
    std::vector<CableModel> remainingCables;
    std::vector<CableModel> incomingCables;
    std::vector<CableModel> outgoingCables;
    for (auto& c : cables_) {
        const bool srcIn = sel.contains(c.srcNodeId);
        const bool dstIn = sel.contains(c.dstNodeId);
        if (srcIn && dstIn) {
            group.subgraph->nextId_ = std::max(group.subgraph->nextId_, c.id + 1);
            group.subgraph->cables_.push_back(std::move(c));
        } else if (!srcIn && dstIn) {
            incomingCables.push_back(std::move(c));
        } else if (srcIn && !dstIn) {
            outgoingCables.push_back(std::move(c));
        } else {
            remainingCables.push_back(std::move(c));
        }
    }
    cables_ = std::move(remainingCables);

    // Create sub.in_* nodes (deduplicated per external source endpoint)
    std::map<std::pair<uint64_t, uint32_t>, std::pair<uint64_t, uint32_t>> inMap; // (extSrc, extPort) -> (subInId, groupInIdx)
    uint32_t nextInIdx = 0;
    for (const auto& ic : incomingCables) {
        const auto key = std::make_pair(ic.srcNodeId, ic.srcPort);
        uint64_t subInId = 0;
        uint32_t groupInPort = 0;
        if (const auto it = inMap.find(key); it != inMap.end()) {
            subInId = it->second.first;
            groupInPort = it->second.second;
        } else {
            groupInPort = nextInIdx++;
            subInId = group.subgraph->addNode(
                registry, subInTypeForSignal(ic.signalType),
                minX - 240.0f, minY + static_cast<float>(groupInPort) * 90.0f, false);
            if (auto* sn = group.subgraph->findNode(subInId)) {
                sn->label = "In " + std::to_string(groupInPort + 1);
                group.subgraph->setNodeParam(subInId, "portIndex", static_cast<float>(groupInPort), false);
            }
            inMap[key] = {subInId, groupInPort};
            cables_.push_back(CableModel{nextId_++, ic.signalType, ic.srcNodeId, ic.srcPort, groupId, groupInPort});
        }
        if (subInId != 0)
            group.subgraph->addCable(ic.signalType, subInId, 0u, ic.dstNodeId, ic.dstPort, false);
    }

    // Create sub.out_* nodes (deduplicated per internal source endpoint)
    std::map<std::pair<uint64_t, uint32_t>, std::pair<uint64_t, uint32_t>> outMap; // (intSrc, intPort) -> (subOutId, groupOutIdx)
    uint32_t nextOutIdx = 0;
    for (const auto& oc : outgoingCables) {
        const auto key = std::make_pair(oc.srcNodeId, oc.srcPort);
        uint64_t subOutId = 0;
        uint32_t groupOutPort = 0;
        if (const auto it = outMap.find(key); it != outMap.end()) {
            subOutId = it->second.first;
            groupOutPort = it->second.second;
        } else {
            groupOutPort = nextOutIdx++;
            subOutId = group.subgraph->addNode(
                registry, subOutTypeForSignal(oc.signalType),
                maxX + 240.0f, minY + static_cast<float>(groupOutPort) * 90.0f, false);
            if (auto* sn = group.subgraph->findNode(subOutId)) {
                sn->label = "Out " + std::to_string(groupOutPort + 1);
                group.subgraph->setNodeParam(subOutId, "portIndex", static_cast<float>(groupOutPort), false);
            }
            outMap[key] = {subOutId, groupOutPort};
            if (subOutId != 0)
                group.subgraph->addCable(oc.signalType, oc.srcNodeId, oc.srcPort, subOutId, 0u, false);
        }
        cables_.push_back(CableModel{nextId_++, oc.signalType, groupId, groupOutPort, oc.dstNodeId, oc.dstPort});
    }

    syncMacroGroupPorts(group);
    nodes_.push_back(std::move(group));
    return groupId;
}

uint64_t PatchDocument::encapsulateSelectionIntoModule(
    std::span<const uint64_t> nodeIds,
    const nodes::NodeRegistry& registry,
    const std::string& moduleName,
    bool recordUndo)
{
    const std::string typeId = registry.contains("mod.module") ? "mod.module" : "core.macro_group";
    return encapsulateSelectionIntoSubgraph(nodeIds, registry, moduleName, recordUndo, typeId);
}

bool PatchDocument::reorderSubgraphPort(uint64_t groupNodeId, uint64_t ioNodeId, int delta, bool recordUndo)
{
    auto* grp = findNodeRecursive(groupNodeId);
    if (!grp || !grp->subgraph || delta == 0)
        return false;

    auto* target = grp->subgraph->findNode(ioNodeId);
    if (!target)
        return false;

    core::SignalType sig = core::SignalType::Audio;
    const bool isIn = isSubInType(target->typeId, sig);
    const bool isOut = !isIn && isSubOutType(target->typeId, sig);
    if (!isIn && !isOut)
        return false;

    std::vector<NodeModel*> list;
    for (auto& sn : grp->subgraph->nodes_) {
        core::SignalType s2 = core::SignalType::Audio;
        if ((isIn && isSubInType(sn.typeId, s2)) || (isOut && isSubOutType(sn.typeId, s2)))
            list.push_back(&sn);
    }
    std::sort(list.begin(), list.end(), [](const NodeModel* a, const NodeModel* b) {
        const int oa = readPortOrder(*a), ob = readPortOrder(*b);
        return (oa != ob) ? (oa < ob) : (a->id < b->id);
    });

    const auto it = std::find(list.begin(), list.end(), target);
    if (it == list.end())
        return false;
    const ptrdiff_t pos = std::distance(list.begin(), it);
    const ptrdiff_t swapPos = pos + (delta < 0 ? -1 : 1);
    if (swapPos < 0 || swapPos >= static_cast<ptrdiff_t>(list.size()))
        return false;

    if (recordUndo)
        pushUndoSnapshot("Reorder Subgraph Port");

    std::swap(list[static_cast<size_t>(pos)], list[static_cast<size_t>(swapPos)]);
    for (size_t i = 0; i < list.size(); ++i)
        grp->subgraph->setNodeParam(list[i]->id, "portIndex", static_cast<float>(i), false);

    // Remap outer cables in this document connected to groupNodeId so wires follow swapped port indices
    const uint32_t idxA = static_cast<uint32_t>(pos);
    const uint32_t idxB = static_cast<uint32_t>(swapPos);
    for (auto& c : cables_) {
        if (!isIn && c.srcNodeId == groupNodeId) {
            if (c.srcPort == idxA) c.srcPort = idxB;
            else if (c.srcPort == idxB) c.srcPort = idxA;
        } else if (isIn && c.dstNodeId == groupNodeId) {
            if (c.dstPort == idxA) c.dstPort = idxB;
            else if (c.dstPort == idxB) c.dstPort = idxA;
        }
    }

    syncMacroGroupPorts(*grp);
    return true;
}

bool PatchDocument::exportSubgraphToFile(uint64_t groupNodeId, const std::string& filePath) const
{
    const auto* grp = findNodeRecursive(groupNodeId);
    if (!grp || !grp->subgraph)
        return false;

    const nlohmann::json j = {
        {"format", "plugit-subgraph"},
        {"schemaVersion", 1},
        {"name", grp->label},
        {"typeId", grp->typeId},
        {"subgraph", grp->subgraph->toJson()["graph"]},
    };
    std::ofstream ofs(filePath, std::ios::trunc);
    if (!ofs.is_open())
        return false;
    ofs << j.dump(2);
    return ofs.good();
}

uint64_t PatchDocument::importSubgraphFromFile(
    const std::string& filePath, const nodes::NodeRegistry& registry, float x, float y, bool recordUndo)
{
    std::ifstream ifs(filePath);
    if (!ifs.is_open())
        return 0;
    const auto j = nlohmann::json::parse(ifs, nullptr, false);
    if (!j.is_object() || j.value("format", "") != "plugit-subgraph" || !j.contains("subgraph"))
        return 0;

    auto proc = registry.create("core.macro_group");
    if (!proc)
        return 0;

    if (recordUndo)
        pushUndoSnapshot("Import .plugsubgraph");

    const uint64_t gid = nextId_++;
    NodeModel grp;
    grp.id = gid;
    grp.typeId = "core.macro_group";
    grp.label = j.value("name", std::string("Subgraph"));
    grp.x = x;
    grp.y = y;
    for (const auto& p : proc->getParameters())
        grp.params[p.id] = p.defaultValue;
    grp.processor = std::move(proc);
    grp.subgraph = std::make_unique<PatchDocument>();

    const nlohmann::json wrapper = {{"schemaVersion", 1}, {"graph", j["subgraph"]}};
    if (!grp.subgraph->fromJson(wrapper, registry))
        return 0;

    syncMacroGroupPorts(grp);
    nodes_.push_back(std::move(grp));
    return gid;
}

} // namespace plugit::model
