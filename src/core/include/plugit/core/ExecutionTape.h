#pragma once
#include "plugit/core/NodeProcessor.h"
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace plugit::core {

enum class ExecutionStepKind : uint8_t {
    ProcessNode     = 0, // Calls NodeProcessor::processSubBlock
    SumAudio        = 1, // N-to-1 additive sum of Audio or CV buffers
    MergeMidi       = 2, // N-to-1 timestamp-sorted merge of MidiEvent streams
    MergeData       = 3, // N-to-1 timestamp-sorted merge of DataAtom streams
    DelayRead       = 4, // Reads previous sub-block feedback buffer into output arena
    DelayWrite      = 5, // Captures current sub-block source arena into feedback buffer
    DelayComp       = 6, // Parallel-path PDC alignment delay (arbitrary sample count, zero-alloc)
    ConvertCvToData = 7, // Hybrid Audio/CV -> Data sampling bridge (zero-alloc)
    ConvertDataToCv = 8  // Hybrid Data -> Audio/CV S&H hold bridge (zero-alloc)
};

struct ExecutionStep {
    ExecutionStepKind kind = ExecutionStepKind::ProcessNode;

    // ProcessNode fields (slices into tape.portViewStorage)
    NodeProcessor* processor = nullptr;
    size_t inputStart = 0;
    size_t inputCount = 0;
    size_t outputStart = 0;
    size_t outputCount = 0;
    bool bypassed = false;
    bool bypassSilencesAudio = false;
    bool bypassSilencesCv = false;
    bool bypassFade = false;
    uint32_t bypassFadeSlot = 0;
    uint32_t bypassPdcStart = 0;
    uint32_t bypassPdcCount = 0;

    // Merge / Delay / PDC fields
    SignalType signalType = SignalType::Audio;
    size_t srcSliceStart = 0; // Index into tape.mergePortIndices
    size_t srcSliceCount = 0;
    size_t dstPortIndex = 0;  // Index into tape.portPool
    size_t pdcSrcPortIndex = 0;
    size_t delaySlotIndex = 0;
};

// Immutable compiled snapshot of the entire DSP graph.
// Built on the Message Thread; read-only and allocation-free on the Audio Thread.
struct CompiledExecutionTape {
    // Contiguous signal arenas
    std::vector<float> audioArena;
    std::vector<MidiEvent> midiArena;
    std::vector<size_t> midiCounters;
    std::vector<DataAtom> dataArena;
    std::vector<size_t> dataCounters;

    // Dedicated feedback delay backing storage (initialized to silence/empty)
    std::vector<float> delayAudioBuffers;
    std::vector<MidiEvent> delayMidiBuffers;
    std::vector<size_t> delayMidiCounters;
    std::vector<DataAtom> delayDataBuffers;
    std::vector<size_t> delayDataCounters;

    // Pre-bound PortViews and step index arrays (no per-step heap vectors)
    std::vector<PortView> portPool;
    std::vector<PortView> stepPortViews;
    std::vector<size_t> mergeSourcePortIndices;
    std::vector<ExecutionStep> steps;

    // Parallel-path & Latency-preserving Bypass PDC compensation storage (zero-alloc on audio thread)
    static constexpr uint32_t kInvalidPdcSlot = static_cast<uint32_t>(-1);
    struct PdcSlotDesc {
        size_t offset = 0;
        uint32_t ringSize = 1;
        uint32_t writePos = 0;
        uint32_t delaySamples = 0;
    };
    std::vector<float> pdcAudioBuffers;
    std::vector<PdcSlotDesc> pdcSlots;
    std::vector<uint32_t> bypassPdcSlots;
    static constexpr uint16_t kBypassFadeSamples = 256u;
    std::vector<uint16_t> bypassFadeDone;

    // Hybrid CV/Data conversion state slots (zero-alloc on audio thread)
    std::vector<float> convertHoldValues;
    std::vector<uint8_t> convertHasLast;

    // Per-node and total graph PDC telemetry
    uint32_t totalLatencySamples = 0;
    uint32_t oversamplingFactor = 1;
    struct NodeLatencyInfo {
        uint64_t nodeId = 0;
        uint32_t addsSamples = 0;
        uint32_t totalToHereSamples = 0;
    };
    std::vector<NodeLatencyInfo> nodeLatencies;

    [[nodiscard]] const NodeLatencyInfo* findNodeLatency(uint64_t nodeId) const noexcept
    {
        for (const auto& info : nodeLatencies) {
            if (info.nodeId == nodeId)
                return &info;
        }
        return nullptr;
    }

    // Internal compiler-owned helper nodes (if any) reclaimed with the tape
    std::vector<std::unique_ptr<NodeProcessor>> internalNodes;

    // Runtime parameter bindings snapshotted at compile time for lock-free audio thread updates
    struct ParamBindingRuntime {
        uint32_t dawSlot = 0;
        size_t targetStart = 0; // Slice into paramTargetNodes (supports 1 mono node or 16 poly voice clones)
        size_t targetCount = 0;
        uint32_t targetParamIndex = 0;
        float minValue = 0.0f;
        float maxValue = 1.0f;
        float skew = 1.0f;
    };
    std::vector<NodeProcessor*> paramTargetNodes;
    std::vector<ParamBindingRuntime> paramBindings;

    // Master stereo output arena offsets (invalid/npos if not present)
    size_t masterOutLeftOffset = kInvalidOffset;
    size_t masterOutRightOffset = kInvalidOffset;
    bool hasMasterOutput = false;
    bool hasMidiOutput = false;

    static constexpr size_t kInvalidOffset = static_cast<size_t>(-1);

    // Pre-resolved signal probe entries for zero-alloc audio-thread UI hover readouts
    struct PortProbeEntry {
        uint64_t nodeId = 0;
        uint32_t portIndex = 0;
        bool isOutput = false;
        SignalType type = SignalType::Audio;
        size_t audioArenaOffset = kInvalidOffset;
        size_t counterIndex = kInvalidOffset;
    };
    std::vector<PortProbeEntry> portProbes;

    [[nodiscard]] const PortProbeEntry* findPortProbe(uint64_t nodeId, uint32_t portIndex, bool isOutput) const noexcept
    {
        for (const auto& p : portProbes) {
            if (p.nodeId == nodeId && p.portIndex == portIndex && p.isOutput == isOutput)
                return &p;
        }
        return nullptr;
    }

    [[nodiscard]] std::span<const float> masterLeft(size_t numSamples) const noexcept;
    [[nodiscard]] std::span<const float> masterRight(size_t numSamples) const noexcept;

    // REAL-TIME AUDIO THREAD: Zero allocations, zero locks.
    void executeSubBlock(const ProcessContext& ctx) noexcept;
};

} // namespace plugit::core
