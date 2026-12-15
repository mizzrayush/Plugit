#pragma once
#include "plugit/core/ara/AraTypes.h"
#include <atomic>
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace plugit::core::ara {

// Lock-free active clip publisher + Message-Thread epoch reclamation (ADR-001).
// Audio Thread NEVER touches mutexes, shared_ptr, or heap allocations.
class AraSharedClipStore {
public:
    static_assert(std::atomic<const AraRenderedClip*>::is_always_lock_free,
                  "ARA clip pointer atomics must be lock-free");
    static_assert(std::atomic<uint64_t>::is_always_lock_free,
                  "64-bit epoch atomics must be lock-free");

    AraSharedClipStore() = default;
    ~AraSharedClipStore() { clearAll(); }

    AraSharedClipStore(const AraSharedClipStore&) = delete;
    AraSharedClipStore& operator=(const AraSharedClipStore&) = delete;

    class ScopedClipReader {
    public:
        explicit ScopedClipReader(const AraSharedClipStore& store) noexcept
            : store_(store)
        {
            store_.audioEpoch_.fetch_add(1, std::memory_order_seq_cst);
            clip_ = store_.activeClip_.load(std::memory_order_acquire);
        }

        ~ScopedClipReader() noexcept
        {
            store_.audioEpoch_.fetch_add(1, std::memory_order_seq_cst);
        }

        ScopedClipReader(const ScopedClipReader&) = delete;
        ScopedClipReader& operator=(const ScopedClipReader&) = delete;

        [[nodiscard]] const AraRenderedClip* clip() const noexcept { return clip_; }

    private:
        const AraSharedClipStore& store_;
        const AraRenderedClip* clip_ = nullptr;
    };

    void publishClip(std::unique_ptr<AraRenderedClip> nextClip);
    size_t reclaimRetired();
    void clearAll();

    // Audio Thread: lock-free, zero-allocation Hermite stereo sample read + note telemetry lookup.
    void readStereoBlock(
        double fractionalStartSample,
        double increment,
        size_t numSamples,
        bool loopEnabled,
        int64_t loopStartSample,
        int64_t loopEndSample,
        float* outLeft,
        float* outRight,
        float& outMidiPitch,
        bool& outGateActive,
        bool& outTransientPulse) const noexcept;

    [[nodiscard]] uint64_t publishedVersion() const noexcept
    {
        return version_.load(std::memory_order_acquire);
    }
    [[nodiscard]] int64_t clipNumSamples() const noexcept
    {
        return clipNumSamples_.load(std::memory_order_acquire);
    }

    // Message-thread snapshot copy (protected by host mutex, never called on audio thread)
    [[nodiscard]] bool copySnapshotClip(AraRenderedClip& outCopy) const;

    void setAuditionPlaying(bool playing) noexcept { auditionPlaying_.store(playing, std::memory_order_release); }
    [[nodiscard]] bool isAuditionPlaying() const noexcept { return auditionPlaying_.load(std::memory_order_acquire); }
    void setPlayheadSample(int64_t s) noexcept { playheadSample_.store(s, std::memory_order_release); }
    [[nodiscard]] int64_t playheadSample() const noexcept { return playheadSample_.load(std::memory_order_acquire); }

private:
    struct RetiredClipEntry {
        std::unique_ptr<AraRenderedClip> clip;
        uint64_t retireEpoch = 0;
    };

    mutable std::atomic<const AraRenderedClip*> activeClip_{nullptr};
    mutable std::atomic<uint64_t> audioEpoch_{0};
    std::atomic<uint64_t> version_{0};
    std::atomic<int64_t> clipNumSamples_{0};
    std::atomic<bool> auditionPlaying_{false};
    std::atomic<int64_t> playheadSample_{0};

    mutable std::mutex lifecycleMutex_;
    std::unique_ptr<AraRenderedClip> ownedActive_;
    std::vector<RetiredClipEntry> retired_;
};

// Background worker thread for async pitch/transient analysis & Signalsmith re-render.
class AraAnalysisWorker {
public:
    using CompletionCallback = std::function<void(std::unique_ptr<AraRenderedClip>, AraAnalysisResult)>;

    explicit AraAnalysisWorker(AraSharedClipStore& store);
    ~AraAnalysisWorker();

    AraAnalysisWorker(const AraAnalysisWorker&) = delete;
    AraAnalysisWorker& operator=(const AraAnalysisWorker&) = delete;

    void submitAnalyzeAndRender(
        AraSourceAudio source,
        AraMusicalContext musicalCtx,
        AraRenderSettings settings,
        CompletionCallback onComplete = {});

    void submitReRender(
        AraSourceAudio source,
        AraAnalysisResult analysis,
        AraMusicalContext musicalCtx,
        AraRenderSettings settings,
        CompletionCallback onComplete = {});

    [[nodiscard]] float progress() const noexcept { return progress_.load(std::memory_order_acquire); }
    [[nodiscard]] bool isBusy() const noexcept { return busy_.load(std::memory_order_acquire); }
    void cancelPending() noexcept { cancelFlag_.store(true, std::memory_order_release); }

private:
    struct Job {
        bool runAnalysis = true;
        AraSourceAudio source;
        AraAnalysisResult analysis;
        AraMusicalContext musicalCtx;
        AraRenderSettings settings;
        CompletionCallback onComplete;
    };

    void threadMain();

    AraSharedClipStore& store_;
    std::mutex jobMutex_;
    std::condition_variable jobCv_;
    std::vector<Job> pendingJobs_;
    bool stopRequested_ = false;
    std::atomic<bool> cancelFlag_{false};
    std::atomic<bool> busy_{false};
    std::atomic<float> progress_{1.0f};
    std::thread worker_;
};

} // namespace plugit::core::ara
