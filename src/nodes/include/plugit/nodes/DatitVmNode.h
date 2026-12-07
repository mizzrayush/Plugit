#pragma once
#include "plugit/core/NodeProcessor.h"
#include "plugit/core/datit/DatitCompiler.h"
#include "plugit/core/datit/DatitFeedWorker.h"
#include "plugit/core/datit/DatitSharedData.h"
#include "plugit/core/datit/DatitVm.h"
#include "plugit/nodes/NodeRegistry.h"
#include <array>
#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace plugit::nodes {

// Lock-free, zero-allocation programmable DSP node powered by the Datit v2 Bytecode VM.
// Source compilation happens exclusively on non-audio threads; newly compiled VM slots
// swap in atomically with epoch reclamation and smooth clickless crossfade.
class DatitVmNode final : public core::NodeProcessor {
public:
    static constexpr uint32_t kNumMacroParams = 32;
    static constexpr uint32_t kParamMix = 32;
    static constexpr size_t kMaxDynamicChannels = 16;
    static constexpr size_t kMaxDryPdc = 16384;

    DatitVmNode();
    ~DatitVmNode() override = default;

    [[nodiscard]] const char* getTypeId() const noexcept override { return "datit.vm"; }
    [[nodiscard]] std::span<const core::PortDescriptor> getPorts() const noexcept override;
    [[nodiscard]] std::span<const core::ParameterDescriptor> getParameters() const noexcept override;

    void prepare(double sampleRate, size_t maxSubBlockSize) override;
    void reset() noexcept override;
    void setParameter(uint32_t paramIndex, float plainOrNormalizedValue) noexcept override;
    [[nodiscard]] uint32_t getLatencySamples() const noexcept override;

    void processSubBlock(
        const core::ProcessContext& ctx,
        std::span<const core::PortView> inputs,
        std::span<core::PortView> outputs) noexcept override;

    bool setProgramSource(std::string_view source, std::string* errOut = nullptr) override;
    [[nodiscard]] std::string_view getProgramSource() const noexcept override;

    // Explicit `Run` reset (clears history, zeroes delays, clears shared data, re-runs init)
    void resetProgramState();

    // Polyphony-shared `shared data` container attachment (1 allocation across all 16 voices)
    void setSharedDataBank(std::shared_ptr<core::datit::SharedDataBank> bank);
    [[nodiscard]] std::shared_ptr<core::datit::SharedDataBank> sharedDataBank() const;
    void setSharedDataBankHandle(std::shared_ptr<core::datit::SharedDataBank> bank) override { setSharedDataBank(std::move(bank)); }
    [[nodiscard]] std::shared_ptr<core::datit::SharedDataBank> sharedDataBankHandle() const override { return sharedDataBank(); }

    // Background `feed <source> { ... }` triggers (non-audio thread)
    [[nodiscard]] size_t feedCount() const;
    [[nodiscard]] std::string feedName(size_t index) const;
    bool triggerFeedFile(uint32_t feedIndex, const std::string& wavPath, bool syncForTests = false);
    bool triggerFeedSamples(uint32_t feedIndex, std::span<const float> ch0, std::span<const float> ch1, double sourceSampleRate, bool syncForTests = false);

    // IDE opt-in per-line profiler
    void setProfilingEnabled(bool enabled) noexcept;
    void readLineProfile(std::vector<std::pair<uint32_t, double>>& outNsPerSample) const;

    [[nodiscard]] core::datit::VmTelemetrySnapshot readTelemetrySnapshot() const noexcept;
    [[nodiscard]] std::string lastDiagnosticsFormatted() const;
    [[nodiscard]] uint32_t lastOffendingLoopLine() const noexcept { return lastOffendingLoopLine_.load(std::memory_order_relaxed); }

private:
    struct VmSlot {
        std::shared_ptr<const core::datit::DatitBytecodeProgram> program;
        core::datit::DatitVmInstance vm;
        std::array<float, kNumMacroParams> appliedParams{};
    };

    struct RetiredSlot {
        std::unique_ptr<VmSlot> slot;
        uint64_t retireEpoch = 0;
    };

    void rebuildPortDescriptorsLocked(const core::datit::DatitBytecodeProgram& prog);
    void publishSlot(std::unique_ptr<VmSlot> nextSlot, bool triggerFade = true);
    void reclaimRetiredLocked();

    static double mapMacroToPlain(const core::datit::CompiledParamDesc& p, float norm) noexcept;

    mutable std::mutex compileMutex_;
    std::string source_;
    std::string lastDiagnostics_;
    double sampleRate_ = 48000.0;
    size_t maxSubBlockSize_ = core::kSubBlockSize;

    std::shared_ptr<core::datit::SharedDataBank> sharedBank_;
    std::vector<core::PortDescriptor> activePorts_;
    std::vector<std::string> portNameStorage_;
    std::array<core::ParameterDescriptor, 33> activeParams_{};
    std::vector<core::ParameterDescriptor> exposedParams_;
    std::array<std::string, 32> paramNameStorage_;
    std::array<std::string, 32> paramUnitStorage_;
    std::atomic<uint32_t> activeScriptParamCount_{0};
    std::atomic<uint64_t> resetGen_{0};
    std::atomic<bool> clearTrapsRequested_{false};
    uint64_t seenResetGen_{0};

    std::atomic<VmSlot*> activeSlot_{nullptr};
    std::atomic<uint64_t> audioEpoch_{0};
    std::unique_ptr<VmSlot> ownedActiveSlot_;
    std::vector<RetiredSlot> retiredSlots_;

    std::array<std::atomic<float>, kNumMacroParams + 1> macroParams_{};
    std::atomic<uint32_t> fadeTriggerCounter_{0};
    uint32_t seenFadeTrigger_{0};
    int32_t fadeSamplesLeft_{0};
    int32_t fadeTotalSamples_{64};

    std::atomic<uint32_t> reportedLatencySamples_{0};
    std::atomic<uint32_t> lastTrapFlags_{0};
    std::atomic<uint32_t> lastOffendingLoopLine_{0};
    std::atomic<uint64_t> lastInstructions_{0};
    std::atomic<uint64_t> lastSamples_{0};
    std::atomic<bool> profilingEnabled_{false};

    // Pre-allocated audio-thread scratch buffers for up to 16 in / 16 out channels + dry PDC rings
    std::array<std::array<float, core::kSubBlockSize>, kMaxDynamicChannels> scratchIn_{};
    std::array<std::array<float, core::kSubBlockSize>, kMaxDynamicChannels> scratchOut_{};
    std::array<std::vector<float>, kMaxDynamicChannels> dryPdcRing_{};
    size_t dryPdcWritePos_{0};
};

void registerDatitNodes(NodeRegistry& registry);

} // namespace plugit::nodes
