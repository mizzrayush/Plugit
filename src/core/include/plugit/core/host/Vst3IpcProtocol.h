#pragma once
#include <atomic>
#include <cstdint>
#include <cstring>
#include <type_traits>

namespace plugit::core::host {

inline constexpr uint32_t kVst3IpcMagic   = 0x50565333u; // 'PVS3'
inline constexpr uint16_t kVst3IpcVersion = 1u;
inline constexpr uint32_t kVst3SubBlockFrames = 64u;
inline constexpr uint32_t kVst3MaxHostBlockFrames = 2048u;
inline constexpr uint32_t kVst3MaxAudioChannels   = 16u;  // Up to 8 stereo buses / 16 channels
inline constexpr uint32_t kVst3MaxMidiEvents      = 256u;
inline constexpr uint32_t kVst3MaxParamDeltas     = 256u;
inline constexpr uint32_t kVst3MaxControlPayload  = 1048576u; // 1 MB RPC buffer for huge VST3 param catalogs & state chunks
inline constexpr uint32_t kVst3MaxPairedParams    = 64u;
inline constexpr uint32_t kVst3MaxPrograms        = 128u;
inline constexpr uint32_t kVst3TelemetryHistory   = 64u;

enum class WorkerState : uint32_t {
    Booting       = 0,
    Ready         = 1,
    Processing    = 2,
    HangDetected  = 3,
    Crashed       = 4,
    ShuttingDown  = 5
};

enum class BypassTailMode : uint8_t {
    Cut     = 0,
    RingOut = 1
};

enum class UnusedOutputMode : uint8_t {
    Silence = 0,
    Pass    = 1
};

enum class WorkerIsolationMode : uint8_t {
    IsolatedPerPlugin = 0,
    SharedWorkerPool  = 1
};

enum class ControlCommandKind : uint32_t {
    None             = 0,
    LoadPlugin       = 1,
    UnloadPlugin     = 2,
    ConfigureAudio   = 3,
    ResetAudio       = 4,
    SetParameter     = 5,
    GetStateChunk    = 6,
    SetStateChunk    = 7,
    SetProgram       = 8,
    OpenEditorWindow = 9,
    CloseEditorWindow= 10,
    ResizeEditor     = 11,
    QueryMetadata    = 12,
    Heartbeat        = 13,
    Shutdown         = 14,
    AttachPoolSlot   = 15,
    DetachPoolSlot   = 16,
    CaptureEditorThumbnail = 17
};

enum class ControlResponseStatus : uint32_t {
    Pending          = 0,
    Ok               = 1,
    Failed           = 2,
    NotLoaded        = 3,
    Timeout          = 4,
    Crashed          = 5
};

struct alignas(8) IpcMidiEvent {
    uint8_t status = 0;
    uint8_t data1 = 0;
    uint8_t data2 = 0;
    uint8_t channel = 0;
    uint32_t sampleOffset = 0;
};

struct alignas(8) IpcParamDelta {
    uint32_t paramIndex = 0;
    float normalizedValue = 0.0f;
    uint32_t sampleOffset = 0;
    uint32_t flags = 0; // bit 0 = touch/begin, bit 1 = end, bit 2 = readOnly feedback
};

struct alignas(8) IpcTransportState {
    double sampleRate = 48000.0;
    double bpm = 120.0;
    double ppqPosition = 0.0;
    double barStartPpq = 0.0;
    int64_t timeInSamples = 0;
    uint32_t timeSigNumerator = 4;
    uint32_t timeSigDenominator = 4;
    uint8_t isPlaying = 0;
    uint8_t isRecording = 0;
    uint8_t isLooping = 0;
    uint8_t bypassed = 0;
    double loopStartPpq = 0.0;
    double loopEndPpq = 0.0;
};

// Shared-memory control slot for Message-Thread RPC between Supervisor and Worker.
struct alignas(64) SharedControlBlock {
    std::atomic<uint32_t> commandSeq{0};
    std::atomic<uint32_t> ackSeq{0};
    std::atomic<uint32_t> commandKind{static_cast<uint32_t>(ControlCommandKind::None)};
    std::atomic<uint32_t> responseStatus{static_cast<uint32_t>(ControlResponseStatus::Ok)};

    std::atomic<uint64_t> parentHwnd{0};
    std::atomic<uint32_t> editorWidth{800};
    std::atomic<uint32_t> editorHeight{520};
    std::atomic<uint32_t> editorOpen{0};

    std::atomic<double>   requestedSampleRate{48000.0};
    std::atomic<uint32_t> requestedBlockSize{64};
    std::atomic<uint32_t> requestedInChannels{2};
    std::atomic<uint32_t> requestedOutChannels{2};

    std::atomic<uint32_t> paramIndex{0};
    std::atomic<float>    paramValue{0.0f};
    std::atomic<int32_t>  programIndex{0};
    std::atomic<uint32_t> reportedLatencySamples{0};
    std::atomic<double>   reportedTailSeconds{0.0};
    std::atomic<uint32_t> isInstrumentPlugin{0};
    std::atomic<uint32_t> acceptsMidi{0};
    std::atomic<uint32_t> producesMidi{0};
    std::atomic<uint32_t> hasNativeEditor{0};

    std::atomic<uint32_t> requestBytes{0};
    std::atomic<uint32_t> responseBytes{0};
    char requestPayload[kVst3MaxControlPayload]{};
    char responsePayload[kVst3MaxControlPayload]{};
};

// Lock-free atomic header mapped at the front of the audio shared-memory region.
// Audio thread never allocates, never acquires mutexes, and uses release/acquire fences.
struct alignas(64) SharedAudioHeader {
    uint32_t magic = kVst3IpcMagic;
    uint16_t version = kVst3IpcVersion;
    uint16_t reserved = 0;

    std::atomic<uint32_t> workerState{static_cast<uint32_t>(WorkerState::Booting)};
    std::atomic<uint32_t> workerPid{0};
    std::atomic<uint64_t> heartbeatEpochMs{0};

    std::atomic<uint64_t> requestSeq{0};
    std::atomic<uint64_t> responseSeq{0};

    std::atomic<uint32_t> numSamples{kVst3SubBlockFrames};
    std::atomic<uint32_t> activeInputChannels{2};
    std::atomic<uint32_t> activeOutputChannels{2};
    std::atomic<uint32_t> inputMidiCount{0};
    std::atomic<uint32_t> outputMidiCount{0};
    std::atomic<uint32_t> inputParamDeltaCount{0};
    std::atomic<uint32_t> outputParamDeltaCount{0};
    std::atomic<uint32_t> bypassTailMode{static_cast<uint32_t>(BypassTailMode::RingOut)};
    std::atomic<uint32_t> unusedOutputMode{static_cast<uint32_t>(UnusedOutputMode::Silence)};
    std::atomic<uint32_t> latencySamples{0};
    std::atomic<uint32_t> workerProcessTimeUs{0};
    std::atomic<uint32_t> timeoutCounter{0};
    std::atomic<uint32_t> xrunCounter{0};

    IpcTransportState transport{};
};

// Fixed POD shared-memory block mapped cleanly across parent host & PlugitHostWorker.
struct alignas(64) SharedAudioBlock {
    SharedAudioHeader header{};
    IpcMidiEvent inputMidi[kVst3MaxMidiEvents]{};
    IpcMidiEvent outputMidi[kVst3MaxMidiEvents]{};
    IpcParamDelta inputParamDeltas[kVst3MaxParamDeltas]{};
    IpcParamDelta outputParamDeltas[kVst3MaxParamDeltas]{};

    // Contiguous channel-major PCM/CV staging buffers for zero-allocation audio exchange.
    float inputAudio[kVst3MaxAudioChannels][kVst3MaxHostBlockFrames]{};
    float outputAudio[kVst3MaxAudioChannels][kVst3MaxHostBlockFrames]{};

    // Lock-free parameter snapshots mirrored back to the parent node for UI & RO output pins.
    std::atomic<float> paramReadback[kVst3MaxPairedParams]{};
    std::atomic<uint32_t> paramReadbackCount{0};
};

// Complete combined shared memory layout for a single worker session.
struct alignas(64) SharedWorkerSessionMemory {
    SharedAudioBlock audio{};
    SharedControlBlock control{};
};

static_assert(std::atomic<uint32_t>::is_always_lock_free, "uint32_t atomics must be lock-free for IPC");
static_assert(std::atomic<uint64_t>::is_always_lock_free, "uint64_t atomics must be lock-free for IPC");
static_assert(std::atomic<float>::is_always_lock_free,    "float atomics must be lock-free for IPC");
static_assert(std::is_standard_layout_v<IpcMidiEvent>,    "IpcMidiEvent must be standard layout");
static_assert(std::is_standard_layout_v<IpcParamDelta>,   "IpcParamDelta must be standard layout");
static_assert(std::is_standard_layout_v<IpcTransportState>, "IpcTransportState must be standard layout");
static_assert(std::is_standard_layout_v<SharedAudioHeader>, "SharedAudioHeader must be standard layout");
static_assert(std::is_standard_layout_v<SharedAudioBlock>,  "SharedAudioBlock must be standard layout");

} // namespace plugit::core::host
