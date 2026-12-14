#pragma once
#include "plugit/core/CoreVersion.h"
#include "plugit/core/SignalTypes.h"
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace plugit::core {

namespace datit {
class SharedDataBank;
}

struct PortView;
class BusBank;
class ClapPolyModTable;
struct PolyVoiceSummary;
struct UmpPacket;

inline constexpr size_t kMaxAuxOutputBuses = 15;

struct SubgraphIoBridge {
    std::span<const PortView> inputs{};
    std::span<PortView> outputs{};
};

struct ProcessContext {
    double sampleRate = 48000.0;
    size_t numSamples = kSubBlockSize;
    uint64_t samplePosition = 0;
    bool isPlaying = false;
    double bpm = 120.0;
    double ppqPosition = 0.0;
    bool hasHostPpq = false;

    // Optional host sub-block I/O views provided by PlugitAudioProcessor or PolyContainer (zero-copy)
    const float* hostAudioInLeft = nullptr;
    const float* hostAudioInRight = nullptr;
    const float* hostAudioIn[8] = {nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr};
    const float* hostSidechainInLeft[4] = {nullptr, nullptr, nullptr, nullptr};
    const float* hostSidechainInRight[4] = {nullptr, nullptr, nullptr, nullptr};
    float* hostAudioOutLeft = nullptr;
    float* hostAudioOutRight = nullptr;
    float* hostAudioOut[8] = {nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr};
    float* hostAuxOutLeft[kMaxAuxOutputBuses] = {};
    float* hostAuxOutRight[kMaxAuxOutputBuses] = {};
    uint32_t hostAuxOutBusCount = 0;
    uint16_t hostAuxOutEnabledMask = 0;
    uint32_t hostNumAudioInChannels = 2;
    uint32_t hostNumAudioOutChannels = 2;
    std::span<const MidiEvent> hostMidiIn{};
    MidiEvent* hostMidiOutBuffer = nullptr;
    uint32_t* hostMidiOutCount = nullptr;
    uint32_t hostMidiOutCapacity = 0;

    // Optional per-voice telemetry (populated inside PolyContainer voice execution)
    uint32_t voiceIndex = 0;
    float voicePitchCv = 0.0f;
    float voiceVelocity = 0.0f;
    float voiceGate = 0.0f;
    float voiceAftertouch = 0.0f;
    float voiceSlide = 0.0f;
    float voicePitchBendCv = 0.0f;
    float voiceModWheel = 0.0f;
    bool voiceTriggerDip = false;
    std::span<const float> parentCvInputs{};
    const SubgraphIoBridge* subgraphBridge = nullptr;
    BusBank* globalBusBank = nullptr;
    BusBank* localBusBank = nullptr;
    const PolyVoiceSummary* polySummary = nullptr;
    float voiceStackSpread = 0.0f;
    uint32_t parallelCopyCount = 1;
    float hostCpuPercent = 0.0f;
    uint32_t graphLatencySamples = 0;
    uint32_t deterministicSeed = 0;
    bool hostNegotiatesMidi2 = false;
    UmpPacket* hostUmpOutBuffer = nullptr;
    uint32_t* hostUmpOutCount = nullptr;
    uint32_t hostUmpOutCapacity = 0;

    // Phase 7 Section O (7.201-7.203): CLAP Polyphonic Modulation & Note Expressions
    ClapPolyModTable* polyModTable = nullptr;
    int32_t voiceNoteId = -1;
    float voiceExprTuningSemis = 0.0f;
    float voiceExprVolume = 1.0f;
    float voiceExprPan = 0.0f;
    float voiceExprBrightness = 0.0f;
    float voiceExprPressure = 0.0f;
    float voiceExprVibrato = 0.0f;
};

struct ParameterDescriptor {
    const char* id = "";
    const char* displayName = "";
    float minValue = 0.0f;
    float maxValue = 1.0f;
    float defaultValue = 0.0f;
    float skew = 1.0f;
    const char* unit = "";
    const char* choiceLabels = ""; // Optional pipe-separated labels for Choice params (e.g. "LP|BP|HP|Notch")
    float step = 0.0f;             // Optional discrete snap interval in parameter range (0 = continuous)
};

// Pure lock-free case-insensitive Data/Label -> Choice index matcher (Phase 5.13).
[[nodiscard]] inline int resolveChoiceOptionIndex(std::string_view choiceLabels, std::string_view query) noexcept
{
    if (choiceLabels.empty() || query.empty())
        return -1;
    auto lower = [](unsigned char c) noexcept -> unsigned char {
        return (c >= 'A' && c <= 'Z') ? static_cast<unsigned char>(c + ('a' - 'A')) : c;
    };
    int idx = 0;
    size_t pos = 0;
    while (pos <= choiceLabels.size()) {
        size_t bar = choiceLabels.find('|', pos);
        if (bar == std::string_view::npos) bar = choiceLabels.size();
        const std::string_view opt = choiceLabels.substr(pos, bar - pos);
        if (opt.size() == query.size()) {
            bool eq = true;
            for (size_t i = 0; i < opt.size(); ++i) {
                if (lower(static_cast<unsigned char>(opt[i])) != lower(static_cast<unsigned char>(query[i]))) {
                    eq = false;
                    break;
                }
            }
            if (eq) return idx;
        }
        if (bar == choiceLabels.size()) break;
        pos = bar + 1;
        ++idx;
    }
    return -1;
}

struct NodeVisualTelemetry {
    float primaryValue = 0.0f;   // e.g. output RMS / CV level / comp input dB
    float secondaryValue = 0.0f; // e.g. gain reduction dB / morph pos / scale period
    float phase = 0.0f;          // e.g. 0..1 LFO phase, sample playhead, envelope progress
    int32_t stage = 0;           // e.g. envelope stage 0..4, active step index, MIDI note
    uint32_t packedColor = 0;    // e.g. ARGB color or bitmask
};

// Base interface for all DSP, MIDI, CV, and utility nodes.
// Node instances live in a Message-Thread pool across graph recompilations
// so internal filter/oscillator states survive unrelated cable edits.
class NodeProcessor {
public:
    virtual ~NodeProcessor() = default;

    [[nodiscard]] virtual const char* getTypeId() const noexcept = 0;
    [[nodiscard]] virtual std::span<const PortDescriptor> getPorts() const noexcept = 0;
    [[nodiscard]] virtual std::span<const ParameterDescriptor> getParameters() const noexcept { return {}; }

    // Called on Message Thread before audio starts or when sampleRate changes
    virtual void prepare(double sampleRate, size_t maxSubBlockSize) = 0;
    virtual void reset() noexcept = 0;

    // Called when a UI control or DAW parameter updates
    virtual void setParameter(uint32_t paramIndex, float plainOrNormalizedValue) noexcept = 0;

    // REAL-TIME AUDIO THREAD: Strictly lock-free and allocation-free.
    virtual void processSubBlock(
        const ProcessContext& ctx,
        std::span<const PortView> inputs,
        std::span<PortView> outputs) noexcept = 0;

    // Optional lock-free UI telemetry read (Message Thread only, e.g. ScopeTap / Meters).
    virtual size_t readScopePreview(std::span<float> dst) const noexcept
    {
        (void)dst;
        return 0;
    }

    // Optional lock-free UI runtime visual telemetry (zero allocations, callable at 30-60Hz).
    [[nodiscard]] virtual bool readVisualTelemetry(NodeVisualTelemetry& out) const noexcept
    {
        (void)out;
        return false;
    }

    // Optional lock-free decimated waveform / tuning step thumbnail (zero allocations).
    [[nodiscard]] virtual size_t readWaveformThumb(std::span<float> dst) const noexcept
    {
        (void)dst;
        return 0;
    }

    // Optional programmable DSP source attachment (Message Thread only, e.g. datit.vm).
    virtual bool setProgramSource(std::string_view /*source*/, std::string* /*errOut*/ = nullptr) { return false; }
    [[nodiscard]] virtual std::string_view getProgramSource() const noexcept { return {}; }

    // Optional text output / input bridge for Data/Text nodes (Message Thread only, zero audio alloc).
    [[nodiscard]] virtual std::string readTextOutput(uint32_t /*portIdx*/) const { return {}; }
    virtual bool setTextInput(uint32_t /*portIdx*/, std::string_view value) { return setProgramSource(value); }

    // Optional polyphony-shared `shared data` container handle (shared across PolyContainer voices).
    virtual void setSharedDataBankHandle(std::shared_ptr<datit::SharedDataBank> bank) { (void)bank; }
    [[nodiscard]] virtual std::shared_ptr<datit::SharedDataBank> sharedDataBankHandle() const { return nullptr; }

    // Reported algorithmic processing latency in samples (e.g. STFT lookahead / `latency` directive).
    // Queried on Message Thread during GraphCompiler::compile() for automatic parallel-path PDC.
    [[nodiscard]] virtual uint32_t getLatencySamples() const noexcept { return 0; }

    // Wait for any background load/scan initiated before audio starts (Exported/Offline prepare path).
    virtual bool waitForPendingWork(int timeoutMs = 2000) { (void)timeoutMs; return true; }

    // Configure allowed filesystem root boundaries (sandbox enforcement for exported/bundled plugins).
    virtual void setAllowedSandboxRoots(std::vector<std::string> roots) { (void)roots; }
};

} // namespace plugit::core
