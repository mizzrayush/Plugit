#include "plugit/core/scene/SceneScriptEngine.h"

namespace plugit::core::scene {

SceneScriptWorker::SceneScriptWorker(uint32_t defaultWatchdogMs)
    : defaultWatchdogMs_(std::max(10u, defaultWatchdogMs))
{
    for (auto& a : atomicOutputs_)
        a.store(0.0f, std::memory_order_relaxed);
    thread_ = std::thread([this]() { try { workerMain(); } catch (...) {} });
}

SceneScriptWorker::~SceneScriptWorker()
{
    abortCurrent_.store(true, std::memory_order_release);
    stopRequested_.store(true, std::memory_order_release);
    cv_.notify_all();
    if (thread_.joinable())
        thread_.join();
}

void SceneScriptWorker::submitScript(std::string source, double timeSec, uint32_t overrideWatchdogMs)
{
    abortCurrent_.store(true, std::memory_order_release);
    {
        std::lock_guard<std::mutex> lock(mutex_);
        pendingSource_ = std::move(source);
        pendingTimeSec_ = timeSec;
        pendingWatchdogMs_ = (overrideWatchdogMs > 0u) ? overrideWatchdogMs : defaultWatchdogMs_;
        hasPendingJob_ = true;
        busy_.store(true, std::memory_order_release);
    }
    cv_.notify_one();
}

bool SceneScriptWorker::waitUntilIdle(uint32_t maxWaitMs)
{
    std::unique_lock<std::mutex> lock(mutex_);
    return doneCv_.wait_for(lock, std::chrono::milliseconds(maxWaitMs), [this]() {
        return !hasPendingJob_ && !busy_.load(std::memory_order_acquire);
    });
}

float SceneScriptWorker::readOutput(uint32_t index1Based) const noexcept
{
    if (index1Based == 0 || index1Based > kMaxScriptOutputs)
        return 0.0f;
    return atomicOutputs_[index1Based - 1u].load(std::memory_order_acquire);
}

bool SceneScriptWorker::timedOut() const noexcept
{
    return engine_.timedOut();
}

std::string SceneScriptWorker::lastError() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return cachedError_;
}

std::string SceneScriptWorker::lastPrintLog() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return cachedPrintLog_;
}

void SceneScriptWorker::workerMain()
{
    while (true) {
        std::string src;
        double tSec = 0.0;
        uint32_t watchdogMs = defaultWatchdogMs_;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            cv_.wait(lock, [this]() {
                return stopRequested_.load(std::memory_order_acquire) || hasPendingJob_;
            });
            if (stopRequested_.load(std::memory_order_acquire))
                return;
            src = std::move(pendingSource_);
            tSec = pendingTimeSec_;
            watchdogMs = pendingWatchdogMs_;
            hasPendingJob_ = false;
            abortCurrent_.store(false, std::memory_order_release);
        }

        engine_.executeScript(src, tSec, watchdogMs, abortCurrent_);

        for (uint32_t i = 0; i < kMaxScriptOutputs; ++i)
            atomicOutputs_[i].store(engine_.readOutput(i + 1u), std::memory_order_release);

        {
            std::lock_guard<std::mutex> lock(mutex_);
            cachedError_ = engine_.lastError();
            cachedPrintLog_ = engine_.lastPrintLog();
            if (!hasPendingJob_)
                busy_.store(false, std::memory_order_release);
        }
        doneCv_.notify_all();
    }
}

} // namespace plugit::core::scene
