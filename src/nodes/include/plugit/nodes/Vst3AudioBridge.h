#pragma once
#include "plugit/core/SignalTypes.h"
#include "plugit/core/host/OsSharedMemory.h"
#include "plugit/core/host/Vst3IpcProtocol.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <span>

namespace plugit::nodes {

struct BridgeTelemetrySnapshot {
    plugit::core::host::WorkerState workerState = plugit::core::host::WorkerState::Booting;
    uint32_t workerPid = 0;
    uint32_t latencySamples = 0;
    uint32_t lastRoundTripUs = 0;
    uint32_t workerProcessTimeUs = 0;
    uint32_t timeoutCount = 0;
    uint32_t totalBlocks = 0;
    float estimatedCpuFraction = 0.0f;
    bool connected = false;
    bool hangTripped = false;
    bool crashTripped = false;
};

// Lock-free, zero-allocation IPC bridge used by Vst3HostNode on the audio thread
// and attached/detached cleanly by Vst3WorkerSupervisor on the Message Thread.
class Vst3AudioBridge {
public:
    Vst3AudioBridge() = default;
    ~Vst3AudioBridge() = default;

    Vst3AudioBridge(const Vst3AudioBridge&) = delete;
    Vst3AudioBridge& operator=(const Vst3AudioBridge&) = delete;

    // Called from Message Thread when attaching or swapping a live worker session.
    void attachSession(plugit::core::host::SharedAudioBlock* sharedAudio,
                       plugit::core::host::OsNamedSignal* reqSignal,
                       plugit::core::host::OsNamedSignal* doneSignal) noexcept;

    // Called from Message Thread before retiring shared memory / worker handles.
    void detachSession() noexcept;

    [[nodiscard]] bool isAttached() const noexcept
    {
        return activeReaderCount_.load(std::memory_order_acquire) >= 0
               && attached_.load(std::memory_order_acquire);
    }

    // Waits briefly on Message Thread until no audio thread is actively inside processBlockLockFree.
    void waitForAudioIdle() const noexcept;

    // Enqueues a lock-free parameter delta from Message/UI thread into the fixed ring buffer.
    void pushParamDelta(uint32_t paramIndex, float normalizedValue) noexcept;

    // Optional test override for calibrated deadline (0 = auto calibrated max(15ms, 0.85*blockMs)).
    void setDeadlineOverrideMs(uint32_t ms) noexcept { deadlineOverrideMs_.store(ms, std::memory_order_release); }

    // Audio-thread processing: ZERO heap allocations, ZERO mutexes, bounded wait watchdog.
    void processBlockLockFree(
        double sampleRate,
        size_t numSamples,
        double bpm,
        uint64_t samplePosition,
        bool isPlaying,
        bool bypassed,
        plugit::core::host::BypassTailMode tailMode,
        plugit::core::host::UnusedOutputMode unusedMode,
        const float* const* inChannels,
        uint32_t numInChannels,
        float* const* outChannels,
        uint32_t numOutChannels,
        std::span<const plugit::core::MidiEvent> midiIn,
        std::span<plugit::core::MidiEvent> midiOut,
        size_t& outMidiCount,
        const float* pairedCvValues,
        const uint32_t* pairedParamIndices,
        uint32_t numPairedCv,
        float* outParamReadbacks,
        uint32_t numReadbacks) noexcept;

    [[nodiscard]] BridgeTelemetrySnapshot readTelemetry() const noexcept;
    void clearFaultFlags() noexcept;

private:
    static void writeFallbackOutputs(size_t numSamples,
                                     plugit::core::host::UnusedOutputMode unusedMode,
                                     const float* const* inChannels,
                                     uint32_t numInChannels,
                                     float* const* outChannels,
                                     uint32_t numOutChannels) noexcept;

    std::atomic<bool> attached_{false};
    std::atomic<plugit::core::host::SharedAudioBlock*> sharedAudio_{nullptr};
    std::atomic<plugit::core::host::OsNamedSignal*> reqSignal_{nullptr};
    std::atomic<plugit::core::host::OsNamedSignal*> doneSignal_{nullptr};
    mutable std::atomic<int32_t> activeReaderCount_{0};

    // Fixed lock-free SPSC ring for parameter changes from Message Thread / setParameter.
    static constexpr size_t kDeltaRingCapacity = 256;
    struct QueuedDelta {
        uint32_t paramIndex = 0;
        float normalizedValue = 0.0f;
    };
    std::array<QueuedDelta, kDeltaRingCapacity> deltaRing_{};
    std::atomic<uint32_t> deltaWritePos_{0};
    std::atomic<uint32_t> deltaReadPos_{0};

    std::array<float, plugit::core::host::kVst3MaxPairedParams> lastSentPairedCv_{};
    std::array<bool, plugit::core::host::kVst3MaxPairedParams> hasLastSentCv_{};

    std::atomic<uint32_t> deadlineOverrideMs_{0};
    std::atomic<uint32_t> lastLatencySamples_{0};
    std::atomic<uint32_t> lastRoundTripUs_{0};
    std::atomic<uint32_t> lastWorkerTimeUs_{0};
    std::atomic<uint32_t> totalBlocks_{0};
    std::atomic<uint32_t> timeoutCount_{0};
    std::atomic<float> smoothedCpuFrac_{0.0f};
    std::atomic<bool> hangTripped_{false};
    std::atomic<bool> crashTripped_{false};
    std::atomic<uint32_t> lastWorkerPid_{0};
    std::atomic<uint32_t> lastWorkerState_{static_cast<uint32_t>(plugit::core::host::WorkerState::Booting)};
};

} // namespace plugit::nodes
