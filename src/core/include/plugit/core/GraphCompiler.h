#pragma once
#include "plugit/core/ExecutionTape.h"
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace plugit::core {

struct GraphNodeDesc {
    uint64_t nodeId = 0;
    NodeProcessor* processor = nullptr;
    bool bypassed = false;
    bool bypassFade = false;
};

struct GraphCableDesc {
    uint64_t sourceNodeId = 0;
    uint32_t sourcePortIndex = 0;
    uint64_t destNodeId = 0;
    uint32_t destPortIndex = 0;
};

struct CompileResult {
    std::unique_ptr<CompiledExecutionTape> tape;
    size_t feedbackDelaysInserted = 0;
    size_t mergeStepsInserted = 0;
    size_t pdcDelaysInserted = 0;
    uint32_t totalLatencySamples = 0;
    bool success = false;
    std::string errorMessage;
};

class GraphCompiler {
public:
    // Compiles a directed modular graph into a flat CompiledExecutionTape.
    // - Validates node IDs, port indices, and matching SignalTypes.
    // - Resolves N-to-1 fan-in via compiler-inserted SumAudio/MergeMidi/MergeData steps.
    // - Breaks feedback cycles deterministically using 1-sub-block (64-sample) delay steps.
    static CompileResult compile(
        std::span<const GraphNodeDesc> nodes,
        std::span<const GraphCableDesc> cables,
        uint64_t masterOutputNodeId);
};

} // namespace plugit::core
