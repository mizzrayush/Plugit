#include "plugit/core/GraphCompiler.h"
#include <algorithm>
#include <map>
#include <queue>
#include <unordered_map>

namespace plugit::core {

namespace {

struct PortMeta {
    uint32_t localIndex = 0; // Index among inputs OR among outputs
    PortDescriptor desc{};
};

struct NodeBuildInfo {
    uint64_t nodeId = 0;
    NodeProcessor* processor = nullptr;
    bool bypassed = false;
    bool bypassFade = false;
    std::vector<PortMeta> inputPorts;
    std::vector<PortMeta> outputPorts;
    std::vector<size_t> outputPoolIndices;
};

struct CableBuildEdge {
    size_t srcNodeIdx = 0;
    uint32_t srcOutLocalIdx = 0;
    size_t dstNodeIdx = 0;
    uint32_t dstInLocalIdx = 0;
    SignalType type = SignalType::Audio;
    SignalType srcType = SignalType::Audio;
    SignalType dstType = SignalType::Audio;
    bool isFeedbackDelayed = false;
    size_t delaySlotIndex = 0;
    size_t delayReadPoolIdx = 0;
};

// Allocates a single port buffer slot in the tape's arenas and returns its index in tape.portPool.
size_t allocatePortBuffer(CompiledExecutionTape& tape, SignalType type)
{
    PortView pv{};
    pv.type = type;

    switch (type) {
    case SignalType::Audio:
    case SignalType::CV: {
        const size_t offset = tape.audioArena.size();
        tape.audioArena.resize(offset + kSubBlockSize, 0.0f);
        // Temporary index stored in span size/offset; bound cleanly after arena resizing finishes.
        pv.audioOrCv = std::span<float>(reinterpret_cast<float*>(offset), kSubBlockSize);
        break;
    }
    case SignalType::Midi: {
        const size_t evOffset = tape.midiArena.size();
        const size_t cntOffset = tape.midiCounters.size();
        tape.midiArena.resize(evOffset + kMaxEventsPerSubBlock);
        tape.midiCounters.push_back(0);
        pv.midiEvents = std::span<MidiEvent>(reinterpret_cast<MidiEvent*>(evOffset), kMaxEventsPerSubBlock);
        pv.midiCount = reinterpret_cast<size_t*>(cntOffset);
        break;
    }
    case SignalType::Data:
    case SignalType::SceneObject:
    case SignalType::SceneMaterial:
    case SignalType::SceneSurface: {
        const size_t evOffset = tape.dataArena.size();
        const size_t cntOffset = tape.dataCounters.size();
        tape.dataArena.resize(evOffset + kMaxEventsPerSubBlock);
        tape.dataCounters.push_back(0);
        pv.dataEvents = std::span<DataAtom>(reinterpret_cast<DataAtom*>(evOffset), kMaxEventsPerSubBlock);
        pv.dataCount = reinterpret_cast<size_t*>(cntOffset);
        break;
    }
    }

    tape.portPool.push_back(pv);
    return tape.portPool.size() - 1;
}

void finalizeArenaPointers(CompiledExecutionTape& tape)
{
    for (auto& pv : tape.portPool) {
        switch (pv.type) {
        case SignalType::Audio:
        case SignalType::CV: {
            const auto offset = reinterpret_cast<size_t>(pv.audioOrCv.data());
            pv.audioOrCv = std::span<float>(tape.audioArena.data() + offset, kSubBlockSize);
            break;
        }
        case SignalType::Midi: {
            const auto evOffset = reinterpret_cast<size_t>(pv.midiEvents.data());
            const auto cntOffset = reinterpret_cast<size_t>(pv.midiCount);
            pv.midiEvents = std::span<MidiEvent>(tape.midiArena.data() + evOffset, kMaxEventsPerSubBlock);
            pv.midiCount = &tape.midiCounters[cntOffset];
            break;
        }
        case SignalType::Data:
        case SignalType::SceneObject:
        case SignalType::SceneMaterial:
        case SignalType::SceneSurface: {
            const auto evOffset = reinterpret_cast<size_t>(pv.dataEvents.data());
            const auto cntOffset = reinterpret_cast<size_t>(pv.dataCount);
            pv.dataEvents = std::span<DataAtom>(tape.dataArena.data() + evOffset, kMaxEventsPerSubBlock);
            pv.dataCount = &tape.dataCounters[cntOffset];
            break;
        }
        }
    }
}

size_t allocateDelaySlot(CompiledExecutionTape& tape, SignalType type)
{
    switch (type) {
    case SignalType::Audio:
    case SignalType::CV: {
        const size_t slot = tape.delayAudioBuffers.size() / kSubBlockSize;
        tape.delayAudioBuffers.resize((slot + 1) * kSubBlockSize, 0.0f);
        return slot;
    }
    case SignalType::Midi: {
        const size_t slot = tape.delayMidiCounters.size();
        tape.delayMidiBuffers.resize((slot + 1) * kMaxEventsPerSubBlock);
        tape.delayMidiCounters.push_back(0);
        return slot;
    }
    case SignalType::Data:
    case SignalType::SceneObject:
    case SignalType::SceneMaterial:
    case SignalType::SceneSurface: {
        const size_t slot = tape.delayDataCounters.size();
        tape.delayDataBuffers.resize((slot + 1) * kMaxEventsPerSubBlock);
        tape.delayDataCounters.push_back(0);
        return slot;
    }
    }
    return 0;
}

uint32_t allocatePdcSlot(CompiledExecutionTape& tape, uint32_t delaySamples)
{
    const uint32_t ringSize = delaySamples + 1u;
    const size_t offset = tape.pdcAudioBuffers.size();
    tape.pdcAudioBuffers.resize(offset + ringSize, 0.0f);
    const uint32_t slotIdx = static_cast<uint32_t>(tape.pdcSlots.size());
    tape.pdcSlots.push_back(CompiledExecutionTape::PdcSlotDesc{offset, ringSize, 0u, delaySamples});
    return slotIdx;
}

// Finds one deterministic back-edge in the unvisited subgraph using DFS.
bool findCycleBackEdge(
    size_t numNodes,
    const std::vector<bool>& visitedInKahn,
    const std::vector<std::vector<size_t>>& outEdgesByNode,
    const std::vector<CableBuildEdge>& edges,
    size_t& outEdgeIndex)
{
    enum class Color : uint8_t { White, Gray, Black };
    std::vector<Color> color(numNodes, Color::White);

    auto dfs = [&](auto& self, size_t u) -> bool {
        color[u] = Color::Gray;
        for (const size_t edgeIdx : outEdgesByNode[u]) {
            const auto& e = edges[edgeIdx];
            if (e.isFeedbackDelayed || visitedInKahn[e.dstNodeIdx])
                continue;
            if (color[e.dstNodeIdx] == Color::Gray) {
                outEdgeIndex = edgeIdx;
                return true;
            }
            if (color[e.dstNodeIdx] == Color::White && self(self, e.dstNodeIdx)) {
                return true;
            }
        }
        color[u] = Color::Black;
        return false;
    };

    for (size_t i = 0; i < numNodes; ++i) {
        if (!visitedInKahn[i] && color[i] == Color::White) {
            if (dfs(dfs, i))
                return true;
        }
    }
    return false;
}

} // namespace

CompileResult GraphCompiler::compile(
    std::span<const GraphNodeDesc> nodes,
    std::span<const GraphCableDesc> cables,
    uint64_t masterOutputNodeId)
{
    CompileResult result{};
    auto tape = std::make_unique<CompiledExecutionTape>();

    // 1. Index nodes deterministically sorted by nodeId
    std::vector<GraphNodeDesc> sortedNodes(nodes.begin(), nodes.end());
    std::sort(sortedNodes.begin(), sortedNodes.end(), [](const auto& a, const auto& b) {
        return a.nodeId < b.nodeId;
    });

    std::unordered_map<uint64_t, size_t> idToIndex;
    idToIndex.reserve(sortedNodes.size());

    std::vector<NodeBuildInfo> buildNodes;
    buildNodes.reserve(sortedNodes.size());

    for (const auto& desc : sortedNodes) {
        if (desc.processor == nullptr) {
            result.errorMessage = "Null NodeProcessor encountered for nodeId " + std::to_string(desc.nodeId);
            return result;
        }
        if (idToIndex.contains(desc.nodeId)) {
            result.errorMessage = "Duplicate nodeId " + std::to_string(desc.nodeId);
            return result;
        }

        NodeBuildInfo info;
        info.nodeId = desc.nodeId;
        info.processor = desc.processor;
        info.bypassed = desc.bypassed;
        info.bypassFade = desc.bypassFade;

        uint32_t inIdx = 0;
        uint32_t outIdx = 0;
        for (const auto& p : desc.processor->getPorts()) {
            if (p.isOutput) {
                info.outputPorts.push_back(PortMeta{outIdx++, p});
                info.outputPoolIndices.push_back(allocatePortBuffer(*tape, p.type));
            } else {
                info.inputPorts.push_back(PortMeta{inIdx++, p});
            }
        }

        idToIndex.emplace(desc.nodeId, buildNodes.size());
        buildNodes.push_back(std::move(info));
    }

    // 2. Validate cables and build adjacency structures
    std::vector<CableBuildEdge> edges;
    edges.reserve(cables.size());
    std::vector<std::vector<size_t>> outEdgesByNode(buildNodes.size());
    std::vector<size_t> inDegree(buildNodes.size(), 0);

    // Map (dstNodeIdx, dstInLocalIdx) -> list of edge indices
    std::map<std::pair<size_t, uint32_t>, std::vector<size_t>> incomingByInputPort;

    for (const auto& c : cables) {
        const auto srcIt = idToIndex.find(c.sourceNodeId);
        const auto dstIt = idToIndex.find(c.destNodeId);
        if (srcIt == idToIndex.end() || dstIt == idToIndex.end()) {
            result.errorMessage = "Cable references unknown nodeId";
            return result;
        }

        const size_t srcIdx = srcIt->second;
        const size_t dstIdx = dstIt->second;
        const auto& srcNode = buildNodes[srcIdx];
        const auto& dstNode = buildNodes[dstIdx];

        if (c.sourcePortIndex >= srcNode.outputPorts.size()) {
            result.errorMessage = "Cable sourcePortIndex out of range";
            return result;
        }
        if (c.destPortIndex >= dstNode.inputPorts.size()) {
            result.errorMessage = "Cable destPortIndex out of range";
            return result;
        }

        const SignalType srcType = srcNode.outputPorts[c.sourcePortIndex].desc.type;
        const SignalType dstType = dstNode.inputPorts[c.destPortIndex].desc.type;
        if (!areSignalTypesCompatible(srcType, dstType)) {
            result.errorMessage = "SignalType mismatch on cable";
            return result;
        }

        const size_t edgeIdx = edges.size();
        edges.push_back(CableBuildEdge{
            srcIdx, c.sourcePortIndex, dstIdx, c.destPortIndex, srcType, srcType, dstType, false, 0, 0
        });
        outEdgesByNode[srcIdx].push_back(edgeIdx);
        inDegree[dstIdx]++;
        incomingByInputPort[{dstIdx, c.destPortIndex}].push_back(edgeIdx);
    }

    // 2b. Soft topological ordering for wireless BusBank send->recv pairs (cycle-safe; falls back to 1-subblock delay on feedback)
    std::vector<std::vector<size_t>> extraOrderEdges(buildNodes.size());
    {
        auto parseBusEndpoint = [](std::string_view tid, bool& isSend, std::string_view& busSig) -> bool {
            if (tid.starts_with("bus.send_")) { isSend = true; busSig = tid.substr(9); return true; }
            if (tid.starts_with("bus.recv_")) { isSend = false; busSig = tid.substr(9); return true; }
            if (tid.starts_with("sub.send_")) { isSend = true; busSig = tid.substr(9); return true; }
            if (tid.starts_with("sub.recv_")) { isSend = false; busSig = tid.substr(9); return true; }
            return false;
        };
        auto reaches = [&](size_t start, size_t target) -> bool {
            std::vector<uint8_t> seen(buildNodes.size(), 0);
            std::vector<size_t> stack{start};
            seen[start] = 1;
            while (!stack.empty()) {
                const size_t cur = stack.back();
                stack.pop_back();
                if (cur == target) return true;
                for (const size_t ei : outEdgesByNode[cur]) {
                    const size_t nxt = edges[ei].dstNodeIdx;
                    if (!seen[nxt]) { seen[nxt] = 1; stack.push_back(nxt); }
                }
                for (const size_t nxt : extraOrderEdges[cur]) {
                    if (!seen[nxt]) { seen[nxt] = 1; stack.push_back(nxt); }
                }
            }
            return false;
        };
        for (size_t sIdx = 0; sIdx < buildNodes.size(); ++sIdx) {
            bool isSend = false;
            std::string_view sSig;
            if (!buildNodes[sIdx].processor || !parseBusEndpoint(buildNodes[sIdx].processor->getTypeId(), isSend, sSig) || !isSend)
                continue;
            const bool sGlobal = std::string_view(buildNodes[sIdx].processor->getTypeId()).starts_with("bus.");
            const auto sName = buildNodes[sIdx].processor->getProgramSource();
            for (size_t rIdx = 0; rIdx < buildNodes.size(); ++rIdx) {
                if (sIdx == rIdx || !buildNodes[rIdx].processor) continue;
                bool rSend = false;
                std::string_view rSig;
                if (!parseBusEndpoint(buildNodes[rIdx].processor->getTypeId(), rSend, rSig) || rSend)
                    continue;
                const bool rGlobal = std::string_view(buildNodes[rIdx].processor->getTypeId()).starts_with("bus.");
                if (sGlobal != rGlobal || sSig != rSig)
                    continue;
                const auto rName = buildNodes[rIdx].processor->getProgramSource();
                if (!sName.empty() && !rName.empty() && sName != rName)
                    continue;
                if (!reaches(rIdx, sIdx)) {
                    extraOrderEdges[sIdx].push_back(rIdx);
                    inDegree[rIdx]++;
                }
            }
        }
    }

    // 3. Kahn's topological sort with deterministic cycle breaking
    std::vector<bool> visited(buildNodes.size(), false);
    std::vector<size_t> topoOrder;
    topoOrder.reserve(buildNodes.size());

    // Min-heap of node indices (sorted by nodeId because buildNodes is sorted)
    std::priority_queue<size_t, std::vector<size_t>, std::greater<size_t>> readyQueue;
    for (size_t i = 0; i < buildNodes.size(); ++i) {
        if (inDegree[i] == 0)
            readyQueue.push(i);
    }

    std::vector<size_t> delayedEdges;

    while (topoOrder.size() < buildNodes.size()) {
        while (!readyQueue.empty()) {
            const size_t u = readyQueue.top();
            readyQueue.pop();
            if (visited[u])
                continue;
            visited[u] = true;
            topoOrder.push_back(u);

            for (const size_t edgeIdx : outEdgesByNode[u]) {
                const auto& e = edges[edgeIdx];
                if (e.isFeedbackDelayed)
                    continue;
                if (--inDegree[e.dstNodeIdx] == 0) {
                    readyQueue.push(e.dstNodeIdx);
                }
            }
            for (const size_t dstBusIdx : extraOrderEdges[u]) {
                if (--inDegree[dstBusIdx] == 0)
                    readyQueue.push(dstBusIdx);
            }
        }

        if (topoOrder.size() < buildNodes.size()) {
            size_t backEdgeIdx = 0;
            if (!findCycleBackEdge(buildNodes.size(), visited, outEdgesByNode, edges, backEdgeIdx)) {
                result.errorMessage = "Internal graph compiler error: cycle undetected";
                return result;
            }
            auto& backEdge = edges[backEdgeIdx];
            backEdge.isFeedbackDelayed = true;
            backEdge.delaySlotIndex = allocateDelaySlot(*tape, backEdge.type);
            backEdge.delayReadPoolIdx = allocatePortBuffer(*tape, backEdge.type);
            delayedEdges.push_back(backEdgeIdx);
            result.feedbackDelaysInserted++;

            if (--inDegree[backEdge.dstNodeIdx] == 0) {
                readyQueue.push(backEdge.dstNodeIdx);
            }
        }
    }

    // 4. Compute per-node latency & automatic parallel-path PDC arrival map (zero cost if all 0 latency)
    std::vector<uint32_t> ownLatency(buildNodes.size(), 0);
    std::vector<uint32_t> arrivalLatency(buildNodes.size(), 0);
    std::vector<uint32_t> outputLatency(buildNodes.size(), 0);
    bool anyLatency = false;
    for (size_t i = 0; i < buildNodes.size(); ++i) {
        ownLatency[i] = buildNodes[i].processor ? buildNodes[i].processor->getLatencySamples() : 0u;
        if (ownLatency[i] > 0)
            anyLatency = true;
    }

    std::vector<std::vector<size_t>> inEdgesByNode(buildNodes.size());
    std::vector<std::vector<size_t>> inBusSendersByNode(buildNodes.size());
    for (size_t ei = 0; ei < edges.size(); ++ei) {
        if (!edges[ei].isFeedbackDelayed)
            inEdgesByNode[edges[ei].dstNodeIdx].push_back(ei);
    }
    for (size_t sIdx = 0; sIdx < extraOrderEdges.size(); ++sIdx) {
        for (const size_t rIdx : extraOrderEdges[sIdx])
            inBusSendersByNode[rIdx].push_back(sIdx);
    }

    for (const size_t u : topoOrder) {
        uint32_t maxArrival = 0;
        for (const size_t ei : inEdgesByNode[u]) {
            const auto& e = edges[ei];
            if (e.type == SignalType::Audio || e.type == SignalType::CV)
                maxArrival = std::max(maxArrival, outputLatency[e.srcNodeIdx]);
        }
        for (const size_t sIdx : inBusSendersByNode[u]) {
            maxArrival = std::max(maxArrival, outputLatency[sIdx]);
        }
        arrivalLatency[u] = maxArrival;
        outputLatency[u] = maxArrival + ownLatency[u];
    }

    uint32_t globalMaxLatency = 0;
    for (size_t i = 0; i < buildNodes.size(); ++i) {
        tape->nodeLatencies.push_back(CompiledExecutionTape::NodeLatencyInfo{
            buildNodes[i].nodeId, ownLatency[i], outputLatency[i]
        });
        globalMaxLatency = std::max(globalMaxLatency, outputLatency[i]);
    }
    if (masterOutputNodeId != 0) {
        const auto mIt = idToIndex.find(masterOutputNodeId);
        tape->totalLatencySamples = (mIt != idToIndex.end()) ? outputLatency[mIt->second] : globalMaxLatency;
    } else {
        tape->totalLatencySamples = globalMaxLatency;
    }
    result.totalLatencySamples = tape->totalLatencySamples;

    // 4b. Allocate silent fallback buffers for unwired inputs & merged scratch buffers for N-to-1 inputs
    std::vector<size_t> silentInputPool(kSignalTypeCount, CompiledExecutionTape::kInvalidOffset);
    auto getSilentBuffer = [&](SignalType t) -> size_t {
        const auto idx = static_cast<size_t>(t);
        if (silentInputPool[idx] == CompiledExecutionTape::kInvalidOffset) {
            silentInputPool[idx] = allocatePortBuffer(*tape, t);
        }
        return silentInputPool[idx];
    };

    // Emit DelayRead steps at the beginning of the tape (read t-1 values before any node runs)
    for (const size_t edgeIdx : delayedEdges) {
        const auto& e = edges[edgeIdx];
        ExecutionStep readStep{};
        readStep.kind = ExecutionStepKind::DelayRead;
        readStep.signalType = e.type;
        readStep.dstPortIndex = e.delayReadPoolIdx;
        readStep.delaySlotIndex = e.delaySlotIndex;
        tape->steps.push_back(readStep);
    }

    // 5. Emit Merge + ProcessNode steps in topological order
    std::vector<size_t> nodeBoundInputPoolIndices;
    for (const size_t nodeIdx : topoOrder) {
        const auto& bn = buildNodes[nodeIdx];
        nodeBoundInputPoolIndices.assign(bn.inputPorts.size(), 0);

        for (size_t inPortIdx = 0; inPortIdx < bn.inputPorts.size(); ++inPortIdx) {
            const SignalType sigType = bn.inputPorts[inPortIdx].desc.type;
            const auto it = incomingByInputPort.find({nodeIdx, static_cast<uint32_t>(inPortIdx)});
            if (it == incomingByInputPort.end() || it->second.empty()) {
                nodeBoundInputPoolIndices[inPortIdx] = getSilentBuffer(sigType);
                continue;
            }

            const auto& incomingEdges = it->second;
            auto getEdgeSourcePoolIdx = [&](size_t edgeIdx) -> size_t {
                const auto& e = edges[edgeIdx];
                size_t resolvedIdx = e.isFeedbackDelayed
                    ? e.delayReadPoolIdx
                    : buildNodes[e.srcNodeIdx].outputPoolIndices[e.srcOutLocalIdx];
                if (!e.isFeedbackDelayed && anyLatency && (e.srcType == SignalType::Audio || e.srcType == SignalType::CV)) {
                    const uint32_t srcOutLat = outputLatency[e.srcNodeIdx];
                    const uint32_t diff = (arrivalLatency[nodeIdx] > srcOutLat)
                        ? (arrivalLatency[nodeIdx] - srcOutLat) : 0u;
                    if (diff > 0) {
                        const uint32_t pdcSlot = allocatePdcSlot(*tape, diff);
                        const size_t compPoolIdx = allocatePortBuffer(*tape, e.srcType);
                        ExecutionStep compStep{};
                        compStep.kind = ExecutionStepKind::DelayComp;
                        compStep.signalType = e.srcType;
                        compStep.pdcSrcPortIndex = resolvedIdx;
                        compStep.dstPortIndex = compPoolIdx;
                        compStep.delaySlotIndex = pdcSlot;
                        tape->steps.push_back(compStep);
                        result.pdcDelaysInserted++;
                        resolvedIdx = compPoolIdx;
                    }
                }
                const bool srcCont = (e.srcType == SignalType::Audio || e.srcType == SignalType::CV);
                const bool dstCont = (e.dstType == SignalType::Audio || e.dstType == SignalType::CV);
                if (srcCont && e.dstType == SignalType::Data) {
                    const size_t convSlot = tape->convertHoldValues.size();
                    tape->convertHoldValues.push_back(0.0f);
                    tape->convertHasLast.push_back(0u);
                    const size_t convPoolIdx = allocatePortBuffer(*tape, SignalType::Data);
                    ExecutionStep convStep{};
                    convStep.kind = ExecutionStepKind::ConvertCvToData;
                    convStep.signalType = SignalType::Data;
                    convStep.pdcSrcPortIndex = resolvedIdx;
                    convStep.dstPortIndex = convPoolIdx;
                    convStep.delaySlotIndex = convSlot;
                    tape->steps.push_back(convStep);
                    return convPoolIdx;
                }
                if (e.srcType == SignalType::Data && dstCont) {
                    const size_t convSlot = tape->convertHoldValues.size();
                    tape->convertHoldValues.push_back(0.0f);
                    tape->convertHasLast.push_back(0u);
                    const size_t convPoolIdx = allocatePortBuffer(*tape, sigType);
                    ExecutionStep convStep{};
                    convStep.kind = ExecutionStepKind::ConvertDataToCv;
                    convStep.signalType = sigType;
                    convStep.pdcSrcPortIndex = resolvedIdx;
                    convStep.dstPortIndex = convPoolIdx;
                    convStep.delaySlotIndex = convSlot;
                    tape->steps.push_back(convStep);
                    return convPoolIdx;
                }
                return resolvedIdx;
            };

            if (incomingEdges.size() == 1) {
                nodeBoundInputPoolIndices[inPortIdx] = getEdgeSourcePoolIdx(incomingEdges[0]);
            } else {
                // N-to-1 fan-in: allocate merged buffer and emit merge step
                const size_t mergedPoolIdx = allocatePortBuffer(*tape, sigType);
                const size_t sliceStart = tape->mergeSourcePortIndices.size();
                for (const size_t edgeIdx : incomingEdges) {
                    tape->mergeSourcePortIndices.push_back(getEdgeSourcePoolIdx(edgeIdx));
                }

                ExecutionStep mergeStep{};
                mergeStep.signalType = sigType;
                mergeStep.srcSliceStart = sliceStart;
                mergeStep.srcSliceCount = incomingEdges.size();
                mergeStep.dstPortIndex = mergedPoolIdx;

                switch (sigType) {
                case SignalType::Audio:
                case SignalType::CV:
                    mergeStep.kind = ExecutionStepKind::SumAudio;
                    break;
                case SignalType::Midi:
                    mergeStep.kind = ExecutionStepKind::MergeMidi;
                    break;
                case SignalType::Data:
                case SignalType::SceneObject:
                case SignalType::SceneMaterial:
                case SignalType::SceneSurface:
                    mergeStep.kind = ExecutionStepKind::MergeData;
                    break;
                }

                tape->steps.push_back(mergeStep);
                result.mergeStepsInserted++;
                nodeBoundInputPoolIndices[inPortIdx] = mergedPoolIdx;
            }
        }

        // Bind stepPortViews (note: finalized below after all arena resizes complete)
        ExecutionStep procStep{};
        procStep.kind = ExecutionStepKind::ProcessNode;
        procStep.processor = bn.processor;
        procStep.bypassed = bn.bypassed;
        procStep.bypassFade = bn.bypassFade;
        if (procStep.bypassFade) {
            procStep.bypassFadeSlot = static_cast<uint32_t>(tape->bypassFadeDone.size());
            tape->bypassFadeDone.push_back(0u);
        }
        if (bn.processor != nullptr) {
            const std::string_view tid(bn.processor->getTypeId());
            if (tid == "core.midi_out" || tid == "host.vst3")
                tape->hasMidiOutput = true;
            const bool isContainerMod = (tid == "mod.module" || tid == "mod.subgraph"
                || tid == "mod.zdf_subgraph"
                || tid == "mod.poly_module" || tid == "mod.parallel_module" || tid == "mod.rack_canvas");
            const bool silenceAudioAndCv = tid.starts_with("ana.")
                || tid.starts_with("analysis.")
                || tid.starts_with("util.meter")
                || tid.starts_with("util.scope")
                || (!isContainerMod && tid.starts_with("mod."))
                || tid.starts_with("osc.")
                || tid.starts_with("gen.");
            const bool silenceSideCvOnly = tid.starts_with("dyn.")
                || tid == "fx.compressor"
                || tid == "fx.brickwall_limiter"
                || tid == "fx.upward_comp"
                || tid == "fx.deesser"
                || tid == "fx.expander"
                || tid == "fx.sidechain_ducker"
                || tid == "fx.auto_gain"
                || tid.starts_with("util.sig_to_");
            procStep.bypassSilencesAudio = silenceAudioAndCv;
            procStep.bypassSilencesCv = silenceAudioAndCv || silenceSideCvOnly;
        }
        procStep.inputStart = tape->stepPortViews.size();
        procStep.inputCount = nodeBoundInputPoolIndices.size();
        for (const size_t poolIdx : nodeBoundInputPoolIndices) {
            // Temporarily store poolIdx inside stepPortViews' midiCount slot; resolved after finalizeArenaPointers
            PortView placeholder{};
            placeholder.midiCount = reinterpret_cast<size_t*>(poolIdx);
            tape->stepPortViews.push_back(placeholder);
        }

        procStep.outputStart = tape->stepPortViews.size();
        procStep.outputCount = bn.outputPoolIndices.size();
        for (const size_t poolIdx : bn.outputPoolIndices) {
            PortView placeholder{};
            placeholder.midiCount = reinterpret_cast<size_t*>(poolIdx);
            tape->stepPortViews.push_back(placeholder);
        }

        if (bn.bypassed && ownLatency[nodeIdx] > 0) {
            procStep.bypassPdcStart = static_cast<uint32_t>(tape->bypassPdcSlots.size());
            procStep.bypassPdcCount = static_cast<uint32_t>(bn.outputPorts.size());
            for (const auto& op : bn.outputPorts) {
                if (op.desc.type == SignalType::Audio || op.desc.type == SignalType::CV) {
                    tape->bypassPdcSlots.push_back(allocatePdcSlot(*tape, ownLatency[nodeIdx]));
                    result.pdcDelaysInserted++;
                } else {
                    tape->bypassPdcSlots.push_back(CompiledExecutionTape::kInvalidPdcSlot);
                }
            }
        }

        tape->steps.push_back(procStep);
    }

    // 6. Emit DelayWrite steps at the end of the tape (all sources have completed)
    for (const size_t edgeIdx : delayedEdges) {
        const auto& e = edges[edgeIdx];
        const size_t srcPoolIdx = buildNodes[e.srcNodeIdx].outputPoolIndices[e.srcOutLocalIdx];
        const size_t sliceStart = tape->mergeSourcePortIndices.size();
        tape->mergeSourcePortIndices.push_back(srcPoolIdx);

        ExecutionStep writeStep{};
        writeStep.kind = ExecutionStepKind::DelayWrite;
        writeStep.signalType = e.type;
        writeStep.srcSliceStart = sliceStart;
        writeStep.srcSliceCount = 1;
        writeStep.delaySlotIndex = e.delaySlotIndex;
        tape->steps.push_back(writeStep);
    }

    // 7. Finalize all arena spans & copy bound PortViews into stepPortViews
    finalizeArenaPointers(*tape);
    for (auto& pv : tape->stepPortViews) {
        const auto poolIdx = reinterpret_cast<size_t>(pv.midiCount);
        pv = tape->portPool[poolIdx];
    }

    // 7b. Populate zero-alloc port probe offsets for UI live signal inspection
    for (size_t ni = 0; ni < nodes.size(); ++ni) {
        const auto& bn = buildNodes[ni];
        for (uint32_t outIdx = 0; outIdx < static_cast<uint32_t>(bn.outputPoolIndices.size()); ++outIdx) {
            const auto& pv = tape->portPool[bn.outputPoolIndices[outIdx]];
            CompiledExecutionTape::PortProbeEntry entry{};
            entry.nodeId = bn.nodeId;
            entry.portIndex = outIdx;
            entry.isOutput = true;
            entry.type = pv.type;
            if ((pv.type == SignalType::Audio || pv.type == SignalType::CV) && !pv.audioOrCv.empty())
                entry.audioArenaOffset = static_cast<size_t>(pv.audioOrCv.data() - tape->audioArena.data());
            else if (pv.type == SignalType::Midi && pv.midiCount != nullptr && !tape->midiCounters.empty())
                entry.counterIndex = static_cast<size_t>(pv.midiCount - tape->midiCounters.data());
            else if (isDataLikeSignal(pv.type) && pv.dataCount != nullptr && !tape->dataCounters.empty())
                entry.counterIndex = static_cast<size_t>(pv.dataCount - tape->dataCounters.data());
            tape->portProbes.push_back(entry);
        }
    }
    for (size_t stepIdx = 0, procCounter = 0; stepIdx < tape->steps.size(); ++stepIdx) {
        const auto& st = tape->steps[stepIdx];
        if (st.kind != ExecutionStepKind::ProcessNode) continue;
        if (procCounter < topoOrder.size()) {
            const uint64_t nid = buildNodes[topoOrder[procCounter]].nodeId;
            for (uint32_t inIdx = 0; inIdx < static_cast<uint32_t>(st.inputCount); ++inIdx) {
                const auto& pv = tape->stepPortViews[st.inputStart + inIdx];
                CompiledExecutionTape::PortProbeEntry entry{};
                entry.nodeId = nid;
                entry.portIndex = inIdx;
                entry.isOutput = false;
                entry.type = pv.type;
                if ((pv.type == SignalType::Audio || pv.type == SignalType::CV) && !pv.audioOrCv.empty())
                    entry.audioArenaOffset = static_cast<size_t>(pv.audioOrCv.data() - tape->audioArena.data());
                else if (pv.type == SignalType::Midi && pv.midiCount != nullptr && !tape->midiCounters.empty())
                    entry.counterIndex = static_cast<size_t>(pv.midiCount - tape->midiCounters.data());
                else if (isDataLikeSignal(pv.type) && pv.dataCount != nullptr && !tape->dataCounters.empty())
                    entry.counterIndex = static_cast<size_t>(pv.dataCount - tape->dataCounters.data());
                tape->portProbes.push_back(entry);
            }
            ++procCounter;
        }
    }

    // 8. Locate master stereo output if requested
    if (masterOutputNodeId != 0) {
        const auto mIt = idToIndex.find(masterOutputNodeId);
        if (mIt != idToIndex.end()) {
            const auto& masterNode = buildNodes[mIt->second];
            // Capture audio inputs wired into masterOutputNode (or its first two audio inputs)
            std::vector<size_t> audioInOffsets;
            for (const auto& step : tape->steps) {
                if (step.kind == ExecutionStepKind::ProcessNode && step.processor == masterNode.processor) {
                    for (size_t i = 0; i < step.inputCount; ++i) {
                        const auto& pv = tape->stepPortViews[step.inputStart + i];
                        if (pv.type == SignalType::Audio && !pv.audioOrCv.empty()) {
                            audioInOffsets.push_back(static_cast<size_t>(pv.audioOrCv.data() - tape->audioArena.data()));
                        }
                    }
                    break;
                }
            }
            if (!audioInOffsets.empty()) {
                tape->masterOutLeftOffset = audioInOffsets[0];
                tape->masterOutRightOffset = audioInOffsets.size() > 1 ? audioInOffsets[1] : audioInOffsets[0];
                tape->hasMasterOutput = true;
            }
        }
    }

    result.tape = std::move(tape);
    result.success = true;
    return result;
}

} // namespace plugit::core
