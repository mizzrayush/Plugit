#pragma once
#include "plugit/core/CoreVersion.h"
#include "plugit/core/EpochReclaimer.h"
#include "plugit/core/dsp/DspMath.h"
#include "plugit/core/dsp/MultisampleModel.h"
#include "plugit/core/dsp/SamplePackArchive.h"
#include <array>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace plugit::core::dsp {

enum class WavStreamEncoding : uint8_t {
    NoneFullRam = 0,
    Pcm16       = 1,
    Pcm24       = 2,
    Float32     = 3
};

struct PreloadHeadClip {
    uint32_t sampleRate = 48000;
    uint16_t numChannels = 2;
    uint64_t totalFrames = 0;
    uint64_t preloadFrames = 0;

    WavStreamEncoding wavEncoding = WavStreamEncoding::NoneFullRam;
    std::string sourceFilePath;
    uint64_t audioDataByteOffset = 0;

    std::vector<float> preloadLeft;
    std::vector<float> preloadRight;

    // Populated only when full-RAM fallback is required (embedded://, FLAC/Ogg, DFD off)
    std::vector<float> fullRamLeft;
    std::vector<float> fullRamRight;
    bool valid = false;

    [[nodiscard]] size_t ramBytes() const noexcept
    {
        return (preloadLeft.size() + preloadRight.size() + fullRamLeft.size() + fullRamRight.size()) * sizeof(float);
    }
};

class MultisamplePool {
public:
    static MultisamplePool& shared();

    void setRamBudgetMb(size_t mb) noexcept { ramBudgetBytes_.store(std::max<size_t>(16u, mb) * 1024u * 1024u, std::memory_order_relaxed); }
    [[nodiscard]] size_t ramBudgetBytes() const noexcept { return ramBudgetBytes_.load(std::memory_order_relaxed); }

    [[nodiscard]] std::shared_ptr<const PreloadHeadClip> acquirePreload(
        const std::string& keyUri,
        const std::string& diskFilePath,
        uint64_t fileSliceOffset,
        uint64_t fileSliceSize,
        size_t preloadFrames,
        bool allowDfd);

    void releaseUnused();
    [[nodiscard]] size_t totalPreloadBytes() const;
    [[nodiscard]] size_t cachedEntryCount() const;

private:
    mutable std::mutex mutex_;
    std::unordered_map<std::string, std::shared_ptr<const PreloadHeadClip>> cache_;
    std::atomic<size_t> ramBudgetBytes_{size_t{512} * 1024u * 1024u};
};

struct CompiledRegionEntry {
    MultisampleRegion zone;
    std::shared_ptr<const PreloadHeadClip> clip;
};

struct CompiledMultisampleBank final : public RetiredResource {
    std::string bankName;
    std::string sourcePath;
    std::vector<CompiledRegionEntry> entries;
    MultisampleBank rawModel;
    size_t totalRamBytes = 0;
    bool missingLibrary = false;

    [[nodiscard]] size_t matchRegions(
        int note,
        int velocity127,
        uint64_t roundRobinStep,
        MultisampleTrigger triggerKind,
        std::array<ZoneMatchResult, 16>& outMatches) const noexcept
    {
        return rawModel.matchRegions(note, velocity127, roundRobinStep, triggerKind, outMatches);
    }
};

class DfdStreamEngine {
public:
    static constexpr size_t kMaxVoices = 64;
    static constexpr size_t kStreamRingCapacity = 8192;
    static constexpr size_t kRingMask = kStreamRingCapacity - 1;

    DfdStreamEngine();
    ~DfdStreamEngine();

    DfdStreamEngine(const DfdStreamEngine&) = delete;
    DfdStreamEngine& operator=(const DfdStreamEngine&) = delete;

    void prepare(double sampleRate) noexcept;
    void reset() noexcept;
    void shutdown();

    void setBank(const CompiledMultisampleBank* audioBank,
                 std::shared_ptr<const CompiledMultisampleBank> workerBank = {}) noexcept
    {
        {
            std::lock_guard<std::mutex> lock(workerBankMutex_);
            workerBank_ = std::move(workerBank);
        }
        activeBank_.store(audioBank, std::memory_order_release);
    }

    // Audio-thread voice control (strict zero allocations / zero locks)
    void noteOn(uint8_t note, float velocity01, const CompiledMultisampleBank* bank, float velCurve = 1.0f) noexcept;
    void noteOff(uint8_t note, const CompiledMultisampleBank* bank) noexcept;
    void setSustainPedal(bool down, const CompiledMultisampleBank* bank) noexcept;
    void setPitchBendSemis(float semis) noexcept { pitchBendSemis_ = std::clamp(semis, -24.0f, 24.0f); }
    void allNotesOff() noexcept;

    void processSubBlock(
        size_t numSamples,
        const CompiledMultisampleBank* bank,
        float* mainL,
        float* mainR,
        float* const* auxOutL,
        float* const* auxOutR,
        uint32_t auxBusCount,
        bool multiOutEnabled,
        uint32_t maxPolyphony,
        float pitchOffsetSemis,
        float attackScale,
        float releaseScale,
        float velCurve,
        float masterGain) noexcept;

    // Deterministic sync helper for headless tests & offline bouncing
    bool waitForStreamsReady(int timeoutMs = 1000);

    [[nodiscard]] uint32_t activeVoiceCount() const noexcept { return activeVoicesAtom_.load(std::memory_order_relaxed); }
    [[nodiscard]] uint64_t underrunCount() const noexcept { return underrunCount_.load(std::memory_order_relaxed); }
    void resetUnderruns() noexcept { underrunCount_.store(0, std::memory_order_relaxed); }

private:
    enum class EnvStage : uint8_t { Idle = 0, Attack, Hold, Decay, Sustain, Release, ChokeFade };

    struct alignas(64) VoiceSlot {
        std::atomic<bool> active{false};
        bool gate = false;
        bool sustained = false;
        bool inSustainLoop = false;
        uint8_t note = 60;
        uint8_t velocity127 = 100;
        int group = 0;
        int offBy = 0;
        int outputBus = 0;
        uint64_t age = 0;
        size_t regionIdx = 0;
        double samplePos = 0.0;
        float zoneGain = 1.0f;
        float panLeft = 0.7071f;
        float panRight = 0.7071f;
        EnvStage envStage = EnvStage::Idle;
        float envLevel = 0.0f;
        double stageElapsedSec = 0.0;

        // Audio -> Worker SPSC stream request mailbox
        std::atomic<uint64_t> requestSeq{0};
        std::atomic<uint64_t> streamStartFrame{0};
        std::atomic<uint64_t> audioReadFrame{0};
        std::atomic<size_t> reqRegionIdx{0};

        // Worker -> Audio exclusive publish state (worker ONLY writes streamEndFrame)
        std::atomic<uint64_t> servedSeq{0};
        std::atomic<uint64_t> streamEndFrame{0};
        std::array<float, kStreamRingCapacity> ringL{};
        std::array<float, kStreamRingCapacity> ringR{};
    };

    void startVoice(size_t slotIdx,
                    const CompiledMultisampleBank* bank,
                    size_t regionIdx,
                    uint8_t note,
                    uint8_t vel127,
                    float crossfadeGain,
                    float velCurve) noexcept;

    size_t allocateVoiceSlot() noexcept;

    [[nodiscard]] inline void readStereoFrame(
        const VoiceSlot& slot,
        const PreloadHeadClip& clip,
        uint64_t frameIdx,
        float& outL,
        float& outR) const noexcept;

    [[nodiscard]] float sampleRegionChannel(
        const VoiceSlot& slot,
        const PreloadHeadClip& clip,
        const MultisampleRegion& zone,
        double framePos,
        float& outL,
        float& outR) noexcept;

    void workerLoop();

    double sampleRate_ = 48000.0;
    float pitchBendSemis_ = 0.0f;
    bool sustainPedal_ = false;
    uint64_t ageSeq_ = 1;
    uint64_t rrSeq_ = 0;
    std::array<uint8_t, 128> heldNotes_{};

    std::unique_ptr<std::array<VoiceSlot, kMaxVoices>> voicesStorage_;
    std::array<VoiceSlot, kMaxVoices>& voices_;
    std::atomic<const CompiledMultisampleBank*> activeBank_{nullptr};
    std::mutex workerBankMutex_;
    std::shared_ptr<const CompiledMultisampleBank> workerBank_;
    std::atomic<uint32_t> activeVoicesAtom_{0};
    std::atomic<uint64_t> underrunCount_{0};

    std::atomic<uint32_t> wakeCounter_{0};
    std::atomic<bool> quitWorker_{false};
    std::thread worker_;
};

} // namespace plugit::core::dsp
