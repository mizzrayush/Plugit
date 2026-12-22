#include "plugit/model/PatchDocument.h"
#include "plugit/model/ExposedParameterBindings.h"
#include "plugit/nodes/ContainerNodes6B.h"
#include "plugit/nodes/DatitVmNode.h"
#include "plugit/nodes/PolyContainerNode.h"
#include <algorithm>
#include <cmath>
#include <unordered_set>

namespace plugit::model {

NodeModel* PatchDocument::findNode(uint64_t nodeId) noexcept
{
    for (auto& n : nodes_) {
        if (n.id == nodeId)
            return &n;
    }
    return nullptr;
}

const NodeModel* PatchDocument::findNode(uint64_t nodeId) const noexcept
{
    for (const auto& n : nodes_) {
        if (n.id == nodeId)
            return &n;
    }
    return nullptr;
}

NodeModel* PatchDocument::findNodeRecursive(uint64_t nodeId) noexcept
{
    if (auto* direct = findNode(nodeId))
        return direct;
    for (auto& n : nodes_) {
        if (n.subgraph) {
            if (auto* sub = n.subgraph->findNodeRecursive(nodeId))
                return sub;
        }
    }
    return nullptr;
}

const NodeModel* PatchDocument::findNodeRecursive(uint64_t nodeId) const noexcept
{
    if (const auto* direct = findNode(nodeId))
        return direct;
    for (const auto& n : nodes_) {
        if (n.subgraph) {
            if (const auto* sub = n.subgraph->findNodeRecursive(nodeId))
                return sub;
        }
    }
    return nullptr;
}

void PatchDocument::collectTargetProcessors(uint64_t nodeId, std::vector<core::NodeProcessor*>& out) noexcept
{
    auto collectFromPoolEntry = [&](SubgraphVoiceEntry& entry, auto& selfFn) -> void {
        if (entry.nestedPools) {
            for (auto& np : *entry.nestedPools) {
                if (auto nit = np.find(nodeId); nit != np.end()) {
                    if (nit->second.processor) out.push_back(nit->second.processor.get());
                } else {
                    for (auto& [_, subEntry] : np)
                        selfFn(subEntry, selfFn);
                }
            }
        }
    };

    if (auto* direct = findNode(nodeId); direct && direct->processor) {
        out.push_back(direct->processor.get());
        return;
    }
    for (auto& n : nodes_) {
        if (!n.subgraph)
            continue;
        if (auto* sub = n.subgraph->findNode(nodeId)) {
            if (sub->processor)
                out.push_back(sub->processor.get());
            for (auto& pool : n.voicePools) {
                if (auto it = pool.find(nodeId); it != pool.end() && it->second.processor)
                    out.push_back(it->second.processor.get());
            }
            return;
        }
        for (auto& pool : n.voicePools) {
            for (auto& [_, entry] : pool)
                collectFromPoolEntry(entry, collectFromPoolEntry);
        }
        n.subgraph->collectTargetProcessors(nodeId, out);
    }
}

void PatchDocument::pushUndoSnapshot(std::string description)
{
    ++changeRevision_;
    undoStack_.push_back(UndoEntry{std::move(description), toJson()});
    if (undoStack_.size() > kMaxHistory)
        undoStack_.erase(undoStack_.begin());
    redoStack_.clear();
}

void PatchDocument::commitHistoryCheckpoint(std::string description)
{
    pushUndoSnapshot(std::move(description));
}

void PatchDocument::setExportFactoryBank(FactoryPresetBank bank, bool recordUndo)
{
    // One bank replacement is one undo step (7.27): the dialog edits a copy and
    // commits it here, so Rename / Duplicate / Delete / Reorder / Set Default
    // each restore exactly the previous bank.
    if (recordUndo) {
        pushUndoSnapshot("Edit Factory Presets");
    } else {
        ++changeRevision_;
    }
    exportFactoryBank_ = std::move(bank);
}

void PatchDocument::clearHistory()
{
    undoStack_.clear();
    redoStack_.clear();
}

void PatchDocument::applyParamsToProcessor(const NodeModel& node, core::NodeProcessor& proc) const
{
    const auto descs = proc.getParameters();
    for (uint32_t i = 0; i < descs.size(); ++i) {
        const auto it = node.params.find(descs[i].id);
        if (it != node.params.end())
            proc.setParameter(i, it->second);
    }
}

void PatchDocument::retireAllNodeProcessors(NodeModel& nm)
{
    auto retireVoiceEntry = [&](SubgraphVoiceEntry& entry, auto& selfFn) -> void {
        if (entry.processor)
            pendingRetiredNodes_.push_back(std::move(entry.processor));
        if (entry.nestedPools) {
            for (auto& np : *entry.nestedPools) {
                for (auto& [_, nestedEntry] : np)
                    selfFn(nestedEntry, selfFn);
                np.clear();
            }
            entry.nestedPools.reset();
        }
    };

    if (nm.processor)
        pendingRetiredNodes_.push_back(std::move(nm.processor));
    for (auto& pool : nm.voicePools) {
        for (auto& [sid, entry] : pool)
            retireVoiceEntry(entry, retireVoiceEntry);
        pool.clear();
    }
    if (nm.subgraph) {
        for (auto& sn : nm.subgraph->nodes_)
            retireAllNodeProcessors(sn);
        for (auto& r : nm.subgraph->takePendingRetiredNodes())
            pendingRetiredNodes_.push_back(std::move(r));
        for (auto& res : nm.subgraph->takePendingRetiredResources())
            pendingRetiredResources_.push_back(std::move(res));
    }
}

uint64_t PatchDocument::addNode(const nodes::NodeRegistry& registry, const std::string& typeId, float x, float y, bool recordUndo)
{
    auto proc = registry.create(typeId);
    if (!proc)
        return 0;

    if (recordUndo)
        pushUndoSnapshot();

    const uint64_t id = nextId_++;
    NodeModel nm;
    nm.id = id;
    nm.typeId = typeId;
    if (const auto* meta = registry.find(typeId))
        nm.label = meta->displayName;
    else
        nm.label = typeId;
    nm.x = x;
    nm.y = y;

    for (const auto& p : proc->getParameters())
        nm.params[p.id] = p.defaultValue;
    nm.processor = std::move(proc);

    if (typeId == "core.poly_container" || typeId == "core.macro_group"
        || typeId == "mod.poly_module" || typeId == "mod.parallel_module"
        || typeId == "mod.module" || typeId == "mod.subgraph" || typeId == "mod.zdf_subgraph") {
        nm.subgraph = std::make_unique<PatchDocument>();
        nm.subgraph->minNextId_ = 10000 + id * 1000;
        nm.subgraph->nextId_ = nm.subgraph->minNextId_;
        const uint64_t pMidi = nm.subgraph->addNode(registry, "poly.midi_in", 40.0f, 160.0f, false);
        const uint64_t pInfo = nm.subgraph->addNode(registry, "poly.voice_info", 40.0f, 300.0f, false);
        const uint64_t pOut  = nm.subgraph->addNode(registry, "poly.audio_out", 760.0f, 160.0f, false);
        if (typeId == "core.poly_container" || typeId == "mod.poly_module") {
            const uint64_t pOsc = nm.subgraph->addNode(registry, "osc.basic", 290.0f, 120.0f, false);
            const uint64_t pAdsr = nm.subgraph->addNode(registry, "mod.adsr", 290.0f, 300.0f, false);
            const uint64_t pVca = nm.subgraph->addNode(registry, "util.gain", 540.0f, 160.0f, false);
            nm.subgraph->setNodeParam(pVca, "gain", 0.0f, false);
            nm.subgraph->addCable(core::SignalType::CV, pInfo, 0, pOsc, 0, false);
            nm.subgraph->addCable(core::SignalType::CV, pInfo, 2, pAdsr, 0, false);
            nm.subgraph->addCable(core::SignalType::Audio, pOsc, 0, pVca, 0, false);
            nm.subgraph->addCable(core::SignalType::CV, pAdsr, 0, pVca, 1, false);
            nm.subgraph->addCable(core::SignalType::Audio, pVca, 0, pOut, 0, false);
            nm.subgraph->addCable(core::SignalType::Audio, pVca, 0, pOut, 1, false);
            (void)pMidi;
        } else {
            const uint64_t pIn = nm.subgraph->addNode(registry, "poly.audio_in", 40.0f, 60.0f, false);
            nm.subgraph->addCable(core::SignalType::Audio, pIn, 0, pOut, 0, false);
            nm.subgraph->addCable(core::SignalType::Audio, pIn, 1, pOut, 1, false);
            (void)pMidi;
            (void)pInfo;
        }
    }

    if ((typeId == "core.audio_out" || typeId == "poly.audio_out") && masterOutNodeId_ == 0)
        masterOutNodeId_ = id;

    nodes_.push_back(std::move(nm));
    return id;
}

bool PatchDocument::removeNode(uint64_t nodeId, bool recordUndo)
{
    const auto it = std::find_if(nodes_.begin(), nodes_.end(), [nodeId](const auto& n) { return n.id == nodeId; });
    if (it == nodes_.end())
        return false;

    if (recordUndo)
        pushUndoSnapshot();

    retireAllNodeProcessors(*it);
    nodes_.erase(it);

    cables_.erase(std::remove_if(cables_.begin(), cables_.end(), [nodeId](const auto& c) {
        return c.srcNodeId == nodeId || c.dstNodeId == nodeId;
    }), cables_.end());

    bindings_.erase(std::remove_if(bindings_.begin(), bindings_.end(), [nodeId](const auto& b) {
        return b.targetNodeId == nodeId;
    }), bindings_.end());

    if (masterOutNodeId_ == nodeId) {
        masterOutNodeId_ = 0;
        for (const auto& n : nodes_) {
            if (n.typeId == "core.audio_out" || n.typeId == "poly.audio_out") {
                masterOutNodeId_ = n.id;
                break;
            }
        }
    }
    return true;
}

bool PatchDocument::moveNode(uint64_t nodeId, float x, float y, bool recordUndo)
{
    auto* n = findNode(nodeId);
    if (!n)
        return false;
    if (recordUndo)
        pushUndoSnapshot();
    n->x = x;
    n->y = y;
    return true;
}

bool PatchDocument::setNodeBypassed(uint64_t nodeId, bool bypassed, bool recordUndo)
{
    auto* n = findNode(nodeId);
    if (!n)
        return false;
    if (recordUndo)
        pushUndoSnapshot();
    n->bypassed = bypassed;
    return true;
}

bool PatchDocument::setNodeParam(uint64_t nodeId, const std::string& paramName, float plainValue, bool recordUndo)
{
    auto* n = findNodeRecursive(nodeId);
    if (!n || !n->processor)
        return false;

    const auto descs = n->processor->getParameters();
    for (uint32_t i = 0; i < descs.size(); ++i) {
        if (paramName == descs[i].id) {
            if (recordUndo)
                pushUndoSnapshot();
            else
                ++changeRevision_;
            const float clamped = std::clamp(plainValue, descs[i].minValue, descs[i].maxValue);
            n->params[paramName] = clamped;

            std::vector<core::NodeProcessor*> targets;
            collectTargetProcessors(nodeId, targets);
            for (auto* proc : targets) {
                if (proc) proc->setParameter(i, clamped);
            }
            return true;
        }
    }
    return false;
}

uint64_t PatchDocument::addCable(core::SignalType type, uint64_t srcNodeId, uint32_t srcPort,
                                 uint64_t dstNodeId, uint32_t dstPort, bool recordUndo)
{
    const auto* src = findNode(srcNodeId);
    const auto* dst = findNode(dstNodeId);
    if (!src || !dst || !src->processor || !dst->processor)
        return 0;

    uint32_t outCount = 0;
    core::SignalType srcType = type;
    bool foundSrc = false;
    for (const auto& p : src->processor->getPorts()) {
        if (p.isOutput && outCount++ == srcPort) { srcType = p.type; foundSrc = true; break; }
    }
    uint32_t inCount = 0;
    core::SignalType dstType = type;
    bool foundDst = false;
    for (const auto& p : dst->processor->getPorts()) {
        if (!p.isOutput && inCount++ == dstPort) { dstType = p.type; foundDst = true; break; }
    }
    if (!foundSrc || !foundDst || !core::areSignalTypesCompatible(srcType, dstType))
        return 0;

    for (const auto& existing : cables_) {
        if (existing.srcNodeId == srcNodeId && existing.srcPort == srcPort
            && existing.dstNodeId == dstNodeId && existing.dstPort == dstPort)
            return existing.id;
    }

    if (recordUndo)
        pushUndoSnapshot();

    const uint64_t id = nextId_++;
    cables_.push_back(CableModel{id, srcType, srcNodeId, srcPort, dstNodeId, dstPort});
    return id;
}

bool PatchDocument::removeCable(uint64_t cableId, bool recordUndo)
{
    const auto it = std::find_if(cables_.begin(), cables_.end(), [cableId](const auto& c) { return c.id == cableId; });
    if (it == cables_.end())
        return false;
    if (recordUndo)
        pushUndoSnapshot();
    cables_.erase(it);
    return true;
}

uint64_t PatchDocument::addSceneWidget(SceneWidgetModel widget, bool recordUndo)
{
    if (recordUndo)
        pushUndoSnapshot();
    if (widget.id == 0)
        widget.id = nextId_++;
    if (widget.binding.widgetId == 0)
        widget.binding.widgetId = widget.id;
    scene_.widgets.push_back(std::move(widget));
    return scene_.widgets.back().id;
}

bool PatchDocument::removeSceneWidget(uint64_t widgetId, bool recordUndo)
{
    const auto it = std::find_if(scene_.widgets.begin(), scene_.widgets.end(), [widgetId](const auto& w) { return w.id == widgetId; });
    if (it == scene_.widgets.end())
        return false;
    if (recordUndo)
        pushUndoSnapshot();
    scene_.widgets.erase(it);
    return true;
}

void PatchDocument::addOrUpdateBinding(ParameterBindingModel binding, bool recordUndo)
{
    if (recordUndo)
        pushUndoSnapshot();
    for (auto& existing : bindings_) {
        if (existing.targetNodeId == binding.targetNodeId && existing.targetParamName == binding.targetParamName) {
            existing = std::move(binding);
            return;
        }
    }
    bindings_.push_back(std::move(binding));
}

void PatchDocument::clear(bool recordUndo)
{
    if (recordUndo)
        pushUndoSnapshot("Clear Patch");
    for (auto& n : nodes_)
        retireAllNodeProcessors(n);
    nodes_.clear();
    cables_.clear();
    cableTies_.clear();
    frames_.clear();
    bindings_.clear();
    prevCompiledBypass_.clear();
    scene_ = SceneModel{};
    exportConfig_ = ExportConfig{};
    araState_.clear();
    if (!recordUndo) {
        meta_ = PatchMetadata{};
        nextId_ = minNextId_;
    }
    masterOutNodeId_ = 0;
    if (!recordUndo)
        markSaved();
}

std::vector<std::unique_ptr<core::NodeProcessor>> PatchDocument::takePendingRetiredNodes()
{
    auto out = std::move(pendingRetiredNodes_);
    pendingRetiredNodes_.clear();
    return out;
}

std::vector<std::unique_ptr<core::RetiredResource>> PatchDocument::takePendingRetiredResources()
{
    auto out = std::move(pendingRetiredResources_);
    pendingRetiredResources_.clear();
    return out;
}

void PatchDocument::compileNestedSubgraphs(double sampleRate, size_t maxSubBlockSize, const nodes::NodeRegistry& registry,
                                          const std::vector<ParameterBindingModel>* rootBindings,
                                          bool useDenseExportSlots)
{
    auto readOversampleFactor = [](const NodeModel& node) -> int {
        const auto it = node.params.find("oversample");
        if (it == node.params.end())
            return 1;
        const int choice = static_cast<int>(std::round(it->second));
        if (choice >= 3) return 8;
        if (choice == 2) return 4;
        if (choice == 1) return 2;
        return 1;
    };

    auto retireVoiceEntry = [&](SubgraphVoiceEntry& entry, auto& selfRetire) -> void {
        if (entry.processor)
            pendingRetiredNodes_.push_back(std::move(entry.processor));
        if (entry.nestedPools) {
            for (auto& np : *entry.nestedPools) {
                for (auto& [_, child] : np)
                    selfRetire(child, selfRetire);
                np.clear();
            }
            entry.nestedPools.reset();
        }
    };

    auto compileVoicePoolNode = [&](auto& selfVoiceFn,
                                    NodeModel& containerNode,
                                    core::NodeProcessor* containerProc,
                                    std::array<std::unordered_map<uint64_t, SubgraphVoiceEntry>, core::kMaxPolyVoices>& pools,
                                    double hostSr) -> void {
        if (!containerNode.subgraph)
            return;

        std::vector<core::GraphCableDesc> subCables;
        subCables.reserve(containerNode.subgraph->cables_.size());
        for (const auto& c : containerNode.subgraph->cables_)
            subCables.push_back(core::GraphCableDesc{c.srcNodeId, c.srcPort, c.dstNodeId, c.dstPort});

        const bool isPool6B = (containerNode.typeId == "mod.poly_module" || containerNode.typeId == "mod.parallel_module");
        const int osFactor = readOversampleFactor(containerNode);
        const double effectiveSr = hostSr * static_cast<double>(osFactor);

        auto snap = isPool6B ? nullptr : std::make_unique<nodes::PolyVoiceSnapshot>();
        auto snap6B = isPool6B ? std::make_unique<nodes::PolyVoiceSnapshot6B>() : nullptr;
        if (snap) {
            snap->voiceCount = core::kMaxPolyVoices;
            snap->bakedOsFactor = osFactor;
        }
        if (snap6B) {
            snap6B->voiceCount = core::kMaxPolyVoices;
            snap6B->bakedOsFactor = osFactor;
        }

        std::unordered_set<uint64_t> activeSubIds;
        for (const auto& sn : containerNode.subgraph->nodes_) activeSubIds.insert(sn.id);

        for (size_t v = 0; v < core::kMaxPolyVoices; ++v) {
            auto& pool = pools[v];
            for (auto it = pool.begin(); it != pool.end();) {
                if (!activeSubIds.contains(it->first)) {
                    retireVoiceEntry(it->second, retireVoiceEntry);
                    it = pool.erase(it);
                } else {
                    ++it;
                }
            }

            std::vector<core::GraphNodeDesc> vNodes;
            vNodes.reserve(containerNode.subgraph->nodes_.size());
            for (auto& sn : containerNode.subgraph->nodes_) {
                auto& entry = pool[sn.id];
                if (!entry.processor || entry.typeId != sn.typeId) {
                    retireVoiceEntry(entry, retireVoiceEntry);
                    entry.typeId = sn.typeId;
                    entry.processor = registry.create(sn.typeId);
                }
                if (entry.processor) {
                    if (sn.processor) {
                        if (auto bank = sn.processor->sharedDataBankHandle())
                            entry.processor->setSharedDataBankHandle(std::move(bank));
                    }
                    if (auto* srcDatit = dynamic_cast<nodes::DatitVmNode*>(sn.processor.get())) {
                        if (auto* dstDatit = dynamic_cast<nodes::DatitVmNode*>(entry.processor.get())) {
                            dstDatit->setSharedDataBank(srcDatit->sharedDataBank());
                            const auto srcCode = srcDatit->getProgramSource();
                            if (!srcCode.empty() && dstDatit->getProgramSource() != srcCode)
                                dstDatit->setProgramSource(srcCode);
                        }
                    } else if (sn.processor) {
                        const auto srcProg = sn.processor->getProgramSource();
                        if (!srcProg.empty() && entry.processor->getProgramSource() != srcProg)
                            entry.processor->setProgramSource(srcProg);
                    }
                    if (sn.subgraph) {
                        if (sn.typeId == "core.poly_container" || sn.typeId == "mod.poly_module" || sn.typeId == "mod.parallel_module") {
                            if (!entry.nestedPools)
                                entry.nestedPools = std::make_unique<std::array<std::unordered_map<uint64_t, SubgraphVoiceEntry>, core::kMaxPolyVoices>>();
                            selfVoiceFn(selfVoiceFn, sn, entry.processor.get(), *entry.nestedPools, effectiveSr);
                        } else if (sn.typeId == "core.macro_group" || sn.typeId == "mod.module" || sn.typeId == "mod.subgraph" || sn.typeId == "mod.zdf_subgraph") {
                            sn.subgraph->syncMacroGroupPorts(sn);
                            if (auto* macroEntry = dynamic_cast<nodes::MacroGroupNode*>(entry.processor.get())) {
                                auto dPorts = sn.processor ? sn.processor->getPorts() : std::span<const core::PortDescriptor>{};
                                std::vector<core::PortDescriptor> pv(dPorts.begin(), dPorts.end());
                                std::vector<std::string> pn; pn.reserve(pv.size());
                                for (const auto& pd : pv) pn.push_back(pd.name);
                                if (!pv.empty()) macroEntry->setDynamicPorts(std::move(pv), std::move(pn));
                            } else if (auto* modEntry = dynamic_cast<nodes::ModuleContainerNode*>(entry.processor.get())) {
                                auto dPorts = sn.processor ? sn.processor->getPorts() : std::span<const core::PortDescriptor>{};
                                std::vector<core::PortDescriptor> pv(dPorts.begin(), dPorts.end());
                                std::vector<std::string> pn; pn.reserve(pv.size());
                                for (const auto& pd : pv) pn.push_back(pd.name);
                                if (!pv.empty()) modEntry->setDynamicPorts(std::move(pv), std::move(pn));
                            } else if (auto* subEntry = dynamic_cast<nodes::SubgraphContainerNode*>(entry.processor.get())) {
                                auto dPorts = sn.processor ? sn.processor->getPorts() : std::span<const core::PortDescriptor>{};
                                std::vector<core::PortDescriptor> pv(dPorts.begin(), dPorts.end());
                                std::vector<std::string> pn; pn.reserve(pv.size());
                                for (const auto& pd : pv) pn.push_back(pd.name);
                                if (!pv.empty()) subEntry->setDynamicPorts(std::move(pv), std::move(pn));
                            } else if (auto* zdfEntry = dynamic_cast<nodes::ZdfSubgraphNode*>(entry.processor.get())) {
                                auto dPorts = sn.processor ? sn.processor->getPorts() : std::span<const core::PortDescriptor>{};
                                std::vector<core::PortDescriptor> pv(dPorts.begin(), dPorts.end());
                                std::vector<std::string> pn; pn.reserve(pv.size());
                                for (const auto& pd : pv) pn.push_back(pd.name);
                                if (!pv.empty()) zdfEntry->setDynamicPorts(std::move(pv), std::move(pn));
                            }

                            if (!entry.nestedPools)
                                entry.nestedPools = std::make_unique<std::array<std::unordered_map<uint64_t, SubgraphVoiceEntry>, core::kMaxPolyVoices>>();
                            auto& childPool = (*entry.nestedPools)[0];
                            std::unordered_set<uint64_t> activeChildIds;
                            for (const auto& cn : sn.subgraph->nodes_) activeChildIds.insert(cn.id);
                            for (auto cit = childPool.begin(); cit != childPool.end();) {
                                if (!activeChildIds.contains(cit->first)) {
                                    retireVoiceEntry(cit->second, retireVoiceEntry);
                                    cit = childPool.erase(cit);
                                } else {
                                    ++cit;
                                }
                            }
                            int nestedOs = 1;
                            if (sn.typeId == "mod.module") {
                                if (auto* nmMod = dynamic_cast<const nodes::ModuleContainerNode*>(sn.processor.get())) {
                                    if (!nmMod->hasDynamicPorts())
                                        nestedOs = readOversampleFactor(sn);
                                }
                            } else if (sn.typeId == "core.macro_group") {
                                if (auto* nmMac = dynamic_cast<const nodes::MacroGroupNode*>(sn.processor.get())) {
                                    if (!nmMac->hasDynamicPorts())
                                        nestedOs = readOversampleFactor(sn);
                                }
                            }
                            const double nestedSr = effectiveSr * static_cast<double>(nestedOs);
                            std::vector<core::GraphNodeDesc> childDescs;
                            childDescs.reserve(sn.subgraph->nodes_.size());
                            for (auto& cn : sn.subgraph->nodes_) {
                                auto& cEntry = childPool[cn.id];
                                if (!cEntry.processor || cEntry.typeId != cn.typeId) {
                                    retireVoiceEntry(cEntry, retireVoiceEntry);
                                    cEntry.typeId = cn.typeId;
                                    cEntry.processor = registry.create(cn.typeId);
                                }
                                if (cEntry.processor) {
                                    if (cn.processor) {
                                        if (auto bank = cn.processor->sharedDataBankHandle())
                                            cEntry.processor->setSharedDataBankHandle(std::move(bank));
                                        const auto srcProg = cn.processor->getProgramSource();
                                        if (!srcProg.empty() && cEntry.processor->getProgramSource() != srcProg)
                                            cEntry.processor->setProgramSource(srcProg);
                                    }
                                    if (cn.subgraph && (cn.typeId == "core.poly_container" || cn.typeId == "mod.poly_module" || cn.typeId == "mod.parallel_module")) {
                                        if (!cEntry.nestedPools)
                                            cEntry.nestedPools = std::make_unique<std::array<std::unordered_map<uint64_t, SubgraphVoiceEntry>, core::kMaxPolyVoices>>();
                                        selfVoiceFn(selfVoiceFn, cn, cEntry.processor.get(), *cEntry.nestedPools, nestedSr);
                                    }
                                    cEntry.processor->prepare(nestedSr, maxSubBlockSize);
                                    applyParamsToProcessor(cn, *cEntry.processor);
                                    const bool cBypassTrans = sn.subgraph->checkAndRecordBypassTransition(cn.id, cn.bypassed);
                                    childDescs.push_back(core::GraphNodeDesc{cn.id, cEntry.processor.get(), cn.bypassed, cBypassTrans});
                                }
                            }
                            std::vector<core::GraphCableDesc> childCables;
                            childCables.reserve(sn.subgraph->cables_.size());
                            for (const auto& cc : sn.subgraph->cables_)
                                childCables.push_back(core::GraphCableDesc{cc.srcNodeId, cc.srcPort, cc.dstNodeId, cc.dstPort});
                            auto mRes = core::GraphCompiler::compile(childDescs, childCables, sn.subgraph->masterOutNodeId_);
                            if (mRes.success && mRes.tape) {
                                if (auto* macroNode = dynamic_cast<nodes::MacroGroupNode*>(entry.processor.get())) {
                                    auto ms = std::make_unique<nodes::MacroSnapshot>();
                                    ms->tape = std::move(mRes.tape);
                                    ms->bakedOsFactor = nestedOs;
                                    if (auto oldS = macroNode->swapSnapshot(std::move(ms)))
                                        pendingRetiredResources_.push_back(std::move(oldS));
                                } else if (auto* modNode = dynamic_cast<nodes::ModuleContainerNode*>(entry.processor.get())) {
                                    auto ms = std::make_unique<nodes::MacroSnapshot6B>();
                                    ms->tape = std::move(mRes.tape);
                                    ms->bakedOsFactor = nestedOs;
                                    if (auto oldS = modNode->swapSnapshot(std::move(ms)))
                                        pendingRetiredResources_.push_back(std::move(oldS));
                                } else if (auto* subNode = dynamic_cast<nodes::SubgraphContainerNode*>(entry.processor.get())) {
                                    auto ms = std::make_unique<nodes::MacroSnapshot6B>();
                                    ms->tape = std::move(mRes.tape);
                                    ms->bakedOsFactor = nestedOs;
                                    if (auto oldS = subNode->swapSnapshot(std::move(ms)))
                                        pendingRetiredResources_.push_back(std::move(oldS));
                                } else if (auto* zdfNode = dynamic_cast<nodes::ZdfSubgraphNode*>(entry.processor.get())) {
                                    auto ms = std::make_unique<nodes::MacroSnapshot6B>();
                                    ms->tape = std::move(mRes.tape);
                                    ms->bakedOsFactor = nestedOs;
                                    if (auto oldS = zdfNode->swapSnapshot(std::move(ms)))
                                        pendingRetiredResources_.push_back(std::move(oldS));
                                }
                            }
                        }
                    }
                    entry.processor->prepare(effectiveSr, maxSubBlockSize);
                    applyParamsToProcessor(sn, *entry.processor);
                    const bool sBypassTrans = containerNode.subgraph->checkAndRecordBypassTransition(sn.id, sn.bypassed);
                    vNodes.push_back(core::GraphNodeDesc{sn.id, entry.processor.get(), sn.bypassed, sBypassTrans});
                }
            }

            auto vRes = core::GraphCompiler::compile(vNodes, subCables, containerNode.subgraph->masterOutNodeId_);
            if (vRes.success) {
                if (snap) snap->voiceTapes[v] = std::move(vRes.tape);
                if (snap6B) snap6B->voiceTapes[v] = std::move(vRes.tape);
            }
        }

        if (snap) {
            snap->voiceCount = core::kMaxPolyVoices;
            if (rootBindings != nullptr) {
                for (size_t bi = 0; bi < rootBindings->size(); ++bi) {
                    const auto& b = (*rootBindings)[bi];
                    const uint32_t effSlot = useDenseExportSlots
                        ? static_cast<uint32_t>(bi)
                        : ((b.dawSlotIndex >= 0) ? static_cast<uint32_t>(b.dawSlotIndex) : static_cast<uint32_t>(bi));
                    if (effSlot >= core::kMaxClapModSlots)
                        continue;
                    if (const auto* snModel = containerNode.subgraph->findNode(b.targetNodeId); snModel && snModel->processor) {
                        const auto pDescs = snModel->processor->getParameters();
                        for (uint32_t pi = 0; pi < pDescs.size(); ++pi) {
                            if (b.targetParamName == pDescs[pi].id) {
                                core::PolyVoiceParamModBinding pmb;
                                pmb.dawSlot = effSlot;
                                pmb.paramIndex = pi;
                                pmb.minValue = b.minValue;
                                pmb.maxValue = b.maxValue;
                                pmb.skew = b.skew;
                                const auto pIt = snModel->params.find(b.targetParamName);
                                pmb.basePlain = (pIt != snModel->params.end()) ? pIt->second : pDescs[pi].defaultValue;
                                for (size_t vv = 0; vv < core::kMaxPolyVoices; ++vv) {
                                    if (auto vit = pools[vv].find(b.targetNodeId); vit != pools[vv].end())
                                        pmb.voiceProcs[vv] = vit->second.processor.get();
                                }
                                snap->polyModBindings.push_back(pmb);
                                break;
                            }
                        }
                    }
                }
            }
        }
        if (snap6B && containerNode.typeId == "mod.poly_module") {
            snap6B->voiceCount = core::kMaxPolyVoices;
            if (rootBindings != nullptr) {
                for (size_t bi = 0; bi < rootBindings->size(); ++bi) {
                    const auto& b = (*rootBindings)[bi];
                    const uint32_t effSlot = useDenseExportSlots
                        ? static_cast<uint32_t>(bi)
                        : ((b.dawSlotIndex >= 0) ? static_cast<uint32_t>(b.dawSlotIndex) : static_cast<uint32_t>(bi));
                    if (effSlot >= core::kMaxClapModSlots)
                        continue;
                    if (const auto* snModel = containerNode.subgraph->findNode(b.targetNodeId); snModel && snModel->processor) {
                        const auto pDescs = snModel->processor->getParameters();
                        for (uint32_t pi = 0; pi < pDescs.size(); ++pi) {
                            if (b.targetParamName == pDescs[pi].id) {
                                core::PolyVoiceParamModBinding pmb;
                                pmb.dawSlot = effSlot;
                                pmb.paramIndex = pi;
                                pmb.minValue = b.minValue;
                                pmb.maxValue = b.maxValue;
                                pmb.skew = b.skew;
                                const auto pIt = snModel->params.find(b.targetParamName);
                                pmb.basePlain = (pIt != snModel->params.end()) ? pIt->second : pDescs[pi].defaultValue;
                                for (size_t vv = 0; vv < core::kMaxPolyVoices; ++vv) {
                                    if (auto vit = pools[vv].find(b.targetNodeId); vit != pools[vv].end())
                                        pmb.voiceProcs[vv] = vit->second.processor.get();
                                }
                                snap6B->polyModBindings.push_back(pmb);
                                break;
                            }
                        }
                    }
                }
            }
        }
        if (auto* polyNode = dynamic_cast<nodes::PolyContainerNode*>(containerProc)) {
            if (auto oldSnap = polyNode->swapSnapshot(std::move(snap)))
                pendingRetiredResources_.push_back(std::move(oldSnap));
        } else if (auto* polyMod = dynamic_cast<nodes::PolyModuleNode*>(containerProc)) {
            if (auto oldSnap = polyMod->swapSnapshot(std::move(snap6B)))
                pendingRetiredResources_.push_back(std::move(oldSnap));
        } else if (auto* parMod = dynamic_cast<nodes::ParallelModuleNode*>(containerProc)) {
            if (auto oldSnap = parMod->swapSnapshot(std::move(snap6B)))
                pendingRetiredResources_.push_back(std::move(oldSnap));
        }
    };

    for (auto& n : nodes_) {
        if (!n.subgraph)
            continue;

        int containerOs = 1;
        if (n.typeId == "mod.module") {
            if (auto* nmMod = dynamic_cast<const nodes::ModuleContainerNode*>(n.processor.get())) {
                if (!nmMod->hasDynamicPorts())
                    containerOs = readOversampleFactor(n);
            }
        } else if (n.typeId == "core.macro_group") {
            if (auto* nmMac = dynamic_cast<const nodes::MacroGroupNode*>(n.processor.get())) {
                if (!nmMac->hasDynamicPorts())
                    containerOs = readOversampleFactor(n);
            }
        } else if (n.typeId == "core.poly_container" || n.typeId == "mod.poly_module" || n.typeId == "mod.parallel_module") {
            containerOs = readOversampleFactor(n);
        }
        const double containerSr = sampleRate * static_cast<double>(containerOs);

        // Compile any deeper nested subgraphs first
        n.subgraph->compileNestedSubgraphs(containerSr, maxSubBlockSize, registry, rootBindings, useDenseExportSlots);

        if (n.typeId == "core.poly_container" || n.typeId == "mod.poly_module" || n.typeId == "mod.parallel_module") {
            compileVoicePoolNode(compileVoicePoolNode, n, n.processor.get(), n.voicePools, sampleRate);
        } else if (n.typeId == "core.macro_group" || n.typeId == "mod.module" || n.typeId == "mod.subgraph" || n.typeId == "mod.zdf_subgraph") {
            syncMacroGroupPorts(n);
            auto mRes = n.subgraph->compile(containerSr, maxSubBlockSize, registry);
            for (auto& rn : n.subgraph->takePendingRetiredNodes())
                pendingRetiredNodes_.push_back(std::move(rn));
            for (auto& rr : n.subgraph->takePendingRetiredResources())
                pendingRetiredResources_.push_back(std::move(rr));

            if (mRes.success && mRes.tape) {
                if (auto* macroNode = dynamic_cast<nodes::MacroGroupNode*>(n.processor.get())) {
                    auto snap = std::make_unique<nodes::MacroSnapshot>();
                    snap->tape = std::move(mRes.tape);
                    snap->bakedOsFactor = containerOs;
                    if (auto oldSnap = macroNode->swapSnapshot(std::move(snap)))
                        pendingRetiredResources_.push_back(std::move(oldSnap));
                } else if (auto* modNode = dynamic_cast<nodes::ModuleContainerNode*>(n.processor.get())) {
                    auto snap = std::make_unique<nodes::MacroSnapshot6B>();
                    snap->tape = std::move(mRes.tape);
                    snap->bakedOsFactor = containerOs;
                    if (auto oldSnap = modNode->swapSnapshot(std::move(snap)))
                        pendingRetiredResources_.push_back(std::move(oldSnap));
                } else if (auto* subNode = dynamic_cast<nodes::SubgraphContainerNode*>(n.processor.get())) {
                    auto snap = std::make_unique<nodes::MacroSnapshot6B>();
                    snap->tape = std::move(mRes.tape);
                    snap->bakedOsFactor = containerOs;
                    if (auto oldSnap = subNode->swapSnapshot(std::move(snap)))
                        pendingRetiredResources_.push_back(std::move(oldSnap));
                } else if (auto* zdfNode = dynamic_cast<nodes::ZdfSubgraphNode*>(n.processor.get())) {
                    auto snap = std::make_unique<nodes::MacroSnapshot6B>();
                    snap->tape = std::move(mRes.tape);
                    snap->bakedOsFactor = containerOs;
                    if (auto oldSnap = zdfNode->swapSnapshot(std::move(snap)))
                        pendingRetiredResources_.push_back(std::move(oldSnap));
                }
            }
        }
    }
}

bool PatchDocument::checkAndRecordBypassTransition(uint64_t nodeId, bool bypassed)
{
    const auto prevIt = prevCompiledBypass_.find(nodeId);
    const bool transitioned = (prevIt != prevCompiledBypass_.end()) && (prevIt->second != bypassed);
    prevCompiledBypass_[nodeId] = bypassed;
    return transitioned;
}

void PatchDocument::setCustomCppNodes(std::vector<CustomCppNodeSpec> specs, bool recordUndo)
{
    if (recordUndo)
        pushUndoSnapshot("Update Custom C++ Nodes");
    customCppNodes_ = std::move(specs);
    ++changeRevision_;
}

bool PatchDocument::addCustomCppNode(CustomCppNodeSpec spec, bool recordUndo)
{
    if (spec.sourcePath.empty() && spec.typeId.empty())
        return false;
    if (recordUndo)
        pushUndoSnapshot("Add Custom C++ Node");
    for (auto& existing : customCppNodes_) {
        if ((!spec.typeId.empty() && existing.typeId == spec.typeId)
            || (!spec.sourcePath.empty() && existing.sourcePath == spec.sourcePath)) {
            existing = std::move(spec);
            ++changeRevision_;
            return true;
        }
    }
    customCppNodes_.push_back(std::move(spec));
    ++changeRevision_;
    return true;
}

bool PatchDocument::removeCustomCppNode(const std::string& typeIdOrSourcePath, bool recordUndo)
{
    auto it = std::remove_if(customCppNodes_.begin(), customCppNodes_.end(),
        [&](const CustomCppNodeSpec& s) {
            return s.typeId == typeIdOrSourcePath || s.sourcePath == typeIdOrSourcePath;
        });
    if (it == customCppNodes_.end())
        return false;
    if (recordUndo)
        pushUndoSnapshot("Remove Custom C++ Node");
    customCppNodes_.erase(it, customCppNodes_.end());
    ++changeRevision_;
    return true;
}

core::CompileResult PatchDocument::compile(double sampleRate, size_t maxSubBlockSize)
{
    nodes::NodeRegistry empty;
    return compile(sampleRate, maxSubBlockSize, empty);
}

core::CompileResult PatchDocument::compile(double sampleRate, size_t maxSubBlockSize,
                                           const nodes::NodeRegistry& registry,
                                           bool useDenseExportSlots)
{
    if (registry.count() > 0) {
        const auto expCol = collectExposedParameterBindings(*this);
        compileNestedSubgraphs(sampleRate, maxSubBlockSize, registry, &expCol.parameters, useDenseExportSlots);
    }

    std::vector<core::GraphNodeDesc> nodeDescs;
    nodeDescs.reserve(nodes_.size());
    for (auto& n : nodes_) {
        if (n.processor) {
            n.processor->prepare(sampleRate, maxSubBlockSize);
            applyParamsToProcessor(n, *n.processor);
            const bool bypassTrans = checkAndRecordBypassTransition(n.id, n.bypassed);
            nodeDescs.push_back(core::GraphNodeDesc{n.id, n.processor.get(), n.bypassed, bypassTrans});
        }
    }

    std::vector<core::GraphCableDesc> cableDescs;
    cableDescs.reserve(cables_.size());
    for (const auto& c : cables_)
        cableDescs.push_back(core::GraphCableDesc{c.srcNodeId, c.srcPort, c.dstNodeId, c.dstPort});

    auto res = core::GraphCompiler::compile(nodeDescs, cableDescs, masterOutNodeId_);
    if (res.success && res.tape) {
        auto appendBinding = [&](const ParameterBindingModel& b) {
            if (b.dawSlotIndex < 0 || b.dawSlotIndex >= static_cast<int32_t>(core::kMaxStudioDawParameters))
                return;
            const auto* targetNode = findNodeRecursive(b.targetNodeId);
            if (!targetNode || !targetNode->processor)
                return;
            const auto pDescs = targetNode->processor->getParameters();
            for (uint32_t i = 0; i < pDescs.size(); ++i) {
                if (b.targetParamName == pDescs[i].id) {
                    std::vector<core::NodeProcessor*> targets;
                    collectTargetProcessors(b.targetNodeId, targets);
                    if (!targets.empty()) {
                        const size_t start = res.tape->paramTargetNodes.size();
                        for (auto* tp : targets) res.tape->paramTargetNodes.push_back(tp);
                        res.tape->paramBindings.push_back(core::CompiledExecutionTape::ParamBindingRuntime{
                            static_cast<uint32_t>(b.dawSlotIndex),
                            start,
                            targets.size(),
                            i,
                            b.minValue,
                            b.maxValue,
                            b.skew,
                        });
                    }
                    break;
                }
            }
        };

        for (const auto& b : bindings_)
            appendBinding(b);
        for (const auto& w : scene_.widgets) {
            if (w.binding.targetNodeId != 0)
                appendBinding(w.binding);
            if ((w.kind == SceneWidgetKind::XYPad || w.kind == SceneWidgetKind::ShaderOrb)
                && w.bindingY.targetNodeId != 0)
                appendBinding(w.bindingY);
        }
    }
    return res;
}

} // namespace plugit::model
