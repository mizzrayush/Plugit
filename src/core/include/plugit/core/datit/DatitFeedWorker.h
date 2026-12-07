#pragma once
#include "plugit/core/datit/DatitBytecode.h"
#include "plugit/core/datit/DatitSharedData.h"
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace plugit::core::datit {

struct FeedJobRequest {
    std::shared_ptr<const DatitBytecodeProgram> program;
    std::shared_ptr<SharedDataBank> sharedBank;
    uint32_t feedIndex = 0;
    double targetSampleRate = 48000.0;
    double sourceSampleRate = 48000.0;
    std::vector<float> leftChannel;
    std::vector<float> rightChannel;
    std::vector<double> paramValues;
    std::function<void(bool success, uint32_t trapFlags, std::string message)> onComplete;
};

// Dedicated off-audio-thread background worker for executing Datit v2 `feed <source> { ... }`
// blocks (including spectral analysis over dropped audio files up to 16,777,216 samples)
// with a 4,000,000 iteration loop cap and zero audio-thread allocations/locks.
class DatitFeedWorker {
public:
    static constexpr uint32_t kMaxFeedLoopIterations = 4000000u;
    static constexpr uint32_t kMaxFeedSamples = 16777216u;

    static DatitFeedWorker& instance();

    DatitFeedWorker();
    ~DatitFeedWorker();

    void enqueue(FeedJobRequest job);

    // Synchronous execution helper usable both by the worker thread and deterministic tests
    static bool runFeedSynchronously(const FeedJobRequest& job, uint32_t& outTrapFlags, std::string& outMsg);

private:
    void workerLoop();

    std::mutex queueMutex_;
    std::condition_variable cv_;
    std::deque<FeedJobRequest> queue_;
    bool stopping_ = false;
    std::thread thread_;
};

} // namespace plugit::core::datit
