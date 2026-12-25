#pragma once
#include "plugit/core/datit/DatitBytecode.h"
#include "plugit/core/datit/DatitSharedData.h"
#include "plugit/core/datit/DatitVmDsp.h"
#include "plugit/core/dsp/SpectralStftRunner.h"
#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <span>
#include <utility>
#include <vector>

namespace plugit::core::datit {

enum class VmTrapFlags : uint32_t {
    None                      = 0,
    InstructionBudgetExceeded = 1u << 0,
    LoopGuardTriggered        = 1u << 1,
    CallStackOverflow         = 1u << 2,
    IndexOutOfBounds          = 1u << 3,
    NaNSanitized              = 1u << 4
};

struct VmTelemetrySnapshot {
    uint32_t trapFlags = 0;
    uint64_t totalInstructionsExecuted = 0;
    uint64_t totalSamplesProcessed = 0;
    uint32_t offendingLoopLine = 0;
    uint32_t reportedLatencySamples = 0;
};

class DatitVmInstance {
public:
    static constexpr uint32_t kMaxCallDepth = 16;
    static constexpr uint32_t kMaxLoopNesting = 8;
    static constexpr uint32_t kMaxInstructionsPerStage = 262144;
    static constexpr uint32_t kAvgLoopIterationsPerSample = 2048;
    static constexpr size_t kMaxIoChannels = 16;

    void setSharedDataBank(std::shared_ptr<SharedDataBank> bank);
    void prepare(std::shared_ptr<const DatitBytecodeProgram> program, double sampleRate, size_t maxSubBlockSize);
    void resetRealtimeStateOnly() noexcept;
    void reset() noexcept;
    void setSampleRate(double sampleRate) noexcept;
    void setParam(uint32_t slot, float plainValue) noexcept;
    [[nodiscard]] float getParam(uint32_t slot) const noexcept;
    [[nodiscard]] uint32_t getLatencySamples() const noexcept { return telemetry_.reportedLatencySamples; }

    void executeSubBlock(
        std::span<const std::span<const float>> audioInputs,
        std::span<std::span<float>> audioOutputs,
        size_t numSamples) noexcept;

    // Background worker entry point (DatitFeedWorker only — NEVER call on audio thread)
    void executeFeedBlock(
        uint32_t feedIndex,
        std::span<const float> ch0,
        std::span<const float> ch1,
        uint32_t maxLoopIterations) noexcept;

    // Per-line profiler (active only while IDE window is open)
    void setProfilingEnabled(bool enabled) noexcept;
    void readLineProfile(std::vector<std::pair<uint32_t, double>>& outNsPerSample) const;

    [[nodiscard]] const DatitBytecodeProgram* program() const noexcept { return program_.get(); }
    [[nodiscard]] VmTelemetrySnapshot telemetry() const noexcept { return telemetry_; }
    void clearTraps() noexcept { telemetry_.trapFlags = 0; telemetry_.offendingLoopLine = 0; }
    void copyCompatibleStateFrom(const DatitVmInstance& prev) noexcept;

private:
    struct ExecResult {
        double retF = 0.0;
        int64_t retI = 0;
    };

    void evaluateLatencyInternal() noexcept;
    void runInitInternal() noexcept;
    ExecResult executeRange(uint32_t startPc, uint32_t endPc, uint32_t frameIdx, uint32_t& budget) noexcept;
    void executeStatefulOp(const Instruction& ins, uint32_t regBaseF, uint32_t regBaseI, uint32_t frameIdx, uint32_t& budget) noexcept;
    void runSingleSample(size_t sampleIdx, uint32_t oversampleSubIdx) noexcept;

    std::shared_ptr<const DatitBytecodeProgram> program_;
    std::shared_ptr<SharedDataBank> sharedBank_;
    double baseSampleRate_ = 48000.0;
    double activeSampleRate_ = 48000.0;
    uint32_t oversampleFactor_ = 1;
    uint64_t globalSampleIndex_ = 0;
    VmTelemetrySnapshot telemetry_{};

    // Pre-allocated flat VM memory (zero allocations on audio thread)
    uint32_t regStrideF_ = 64;
    uint32_t regStrideI_ = 64;
    uint32_t localStride_ = 32;
    std::vector<double> regF_;
    std::vector<int64_t> regI_;
    std::vector<double> localsF_;
    std::vector<int64_t> localsI_;

    std::vector<double> params_;
    std::vector<double> portIn_;
    std::vector<double> portOut_;
    std::vector<double> statesF_;
    std::vector<int64_t> statesI_;
    std::vector<double> historyPrev_;
    std::vector<double> historyNext_;
    std::vector<double> z1Values_;
    std::vector<uint8_t> z1Initialized_;
    std::array<double, 8> retSlots_{};

    std::vector<RingBufferState> buffers_;
    std::vector<std::shared_ptr<SharedTableSlot>> sharedTableSlots_;
    std::vector<RingBufferState> tapDelays_;
    std::vector<ZdfSvfKernel> svfKernels_;
    std::vector<BiquadKernel> biquadKernels_;
    std::vector<OnePoleKernel> onePoleKernels_;
    std::vector<OnePoleHpKernel> onePoleHpKernels_;
    std::vector<PhasorKernel> phasorKernels_;
    std::vector<SlewKernel> slewKernels_;
    std::vector<NoiseKernel> noiseKernels_;
    std::vector<SahKernel> sahKernels_;
    std::vector<DcBlockKernel> dcBlockKernels_;
    std::vector<DeltaKernel> deltaKernels_;
    std::vector<CycleKernel> cycleKernels_;
    std::vector<dsp::DatitSpectralStftRunner> spectralRunners_;

    // Current STFT bin state (valid inside SpectralStep callback)
    uint32_t curSpectralBin_ = 0;
    uint32_t curSpectralBins_ = 0;
    double curSpectralFreq_ = 0.0;
    double curSpectralMag_ = 0.0;
    double curSpectralPhase_ = 0.0;

    // Shared loop iteration budget across all loops in a node per sub-block
    uint32_t sharedLoopBudgetLeft_ = 0;

    // Opt-in per-line profiler accumulators (zero audio allocations)
    std::atomic<bool> profilingEnabled_{false};
    uint32_t maxProfiledLine_ = 0;
    std::unique_ptr<std::atomic<uint64_t>[]> lineAccumNs_;
    size_t lineAccumSize_ = 0;
    std::atomic<uint64_t> profiledSampleCount_{0};

    // Oversampling halfband states per channel (up to 4x -> 2 halfband stages each)
    std::array<std::array<HalfbandStage, 2>, kMaxIoChannels> osInputFilters_{};
    std::array<std::array<HalfbandStage, 2>, kMaxIoChannels> osOutputFilters_{};

    std::array<uint32_t, kMaxLoopNesting> loopCounters_{};
    uint32_t loopDepth_ = 0;
};

} // namespace plugit::core::datit
