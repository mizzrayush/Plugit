#include "plugit/core/datit/DatitFeedWorker.h"
#include "plugit/core/datit/DatitVm.h"
#include <algorithm>
#include <cmath>

namespace plugit::core::datit {

namespace {

std::vector<float> resampleLinear(const std::vector<float>& src, double srcSr, double dstSr, uint32_t maxSamples)
{
    if (src.empty())
        return {};
    if (std::abs(srcSr - dstSr) < 1.0) {
        if (src.size() <= maxSamples)
            return src;
        return std::vector<float>(src.begin(), src.begin() + maxSamples);
    }
    const double ratio = std::max(8000.0, srcSr) / std::max(8000.0, dstSr);
    const size_t outLen = std::clamp<size_t>(
        static_cast<size_t>(std::llround(static_cast<double>(src.size()) / ratio)),
        1u,
        maxSamples);

    std::vector<float> out(outLen, 0.0f);
    for (size_t i = 0; i < outLen; ++i) {
        const double pos = static_cast<double>(i) * ratio;
        const size_t i0 = std::min(static_cast<size_t>(pos), src.size() - 1);
        const size_t i1 = std::min(i0 + 1u, src.size() - 1);
        const float frac = static_cast<float>(pos - std::floor(pos));
        out[i] = src[i0] + (src[i1] - src[i0]) * frac;
    }
    return out;
}

} // namespace

DatitFeedWorker& DatitFeedWorker::instance()
{
    static DatitFeedWorker sInstance;
    return sInstance;
}

DatitFeedWorker::DatitFeedWorker()
{
    thread_ = std::thread([this]() { try { workerLoop(); } catch (...) {} });
}

DatitFeedWorker::~DatitFeedWorker()
{
    {
        std::lock_guard<std::mutex> lock(queueMutex_);
        stopping_ = true;
    }
    cv_.notify_all();
    if (thread_.joinable())
        thread_.join();
}

void DatitFeedWorker::enqueue(FeedJobRequest job)
{
    {
        std::lock_guard<std::mutex> lock(queueMutex_);
        if (stopping_) return;
        queue_.push_back(std::move(job));
    }
    cv_.notify_one();
}

bool DatitFeedWorker::runFeedSynchronously(const FeedJobRequest& job, uint32_t& outTrapFlags, std::string& outMsg)
{
    outTrapFlags = 0;
    if (!job.program || job.feedIndex >= job.program->feeds.size()) {
        outMsg = "Invalid feed index or missing program";
        return false;
    }

    const double dstSr = std::max(8000.0, job.targetSampleRate);
    const double srcSr = (job.sourceSampleRate > 0.0) ? job.sourceSampleRate : dstSr;
    const auto resL = resampleLinear(job.leftChannel, srcSr, dstSr, kMaxFeedSamples);
    const auto resR = job.rightChannel.empty() ? resL : resampleLinear(job.rightChannel, srcSr, dstSr, kMaxFeedSamples);

    // Stage shared data writes privately before atomically swapping into live bank
    auto stagingBank = std::make_shared<SharedDataBank>();
    for (const auto& buf : job.program->buffers) {
        if (!buf.isShared) continue;
        auto staged = stagingBank->getOrCreate(buf.name, buf.capacity);
        if (job.sharedBank) {
            if (auto liveSlot = job.sharedBank->find(buf.name)) {
                const float* p = liveSlot->readPtr();
                const uint32_t n = std::min(liveSlot->size(), staged->size());
                if (p && n > 0) {
                    std::vector<float> copy(p, p + n);
                    staged->publishBuffer(std::move(copy));
                }
            }
        }
    }

    DatitVmInstance workerVm;
    workerVm.setSharedDataBank(stagingBank);
    workerVm.prepare(job.program, dstSr, 64);

    for (size_t i = 0; i < job.paramValues.size() && i < job.program->params.size(); ++i)
        workerVm.setParam(static_cast<uint32_t>(i), static_cast<float>(job.paramValues[i]));

    workerVm.executeFeedBlock(job.feedIndex, resL, resR, kMaxFeedLoopIterations);
    const auto tel = workerVm.telemetry();
    outTrapFlags = tel.trapFlags;

    if (job.sharedBank) {
        for (const auto& buf : job.program->buffers) {
            if (!buf.isShared) continue;
            auto staged = stagingBank->find(buf.name);
            auto live = job.sharedBank->getOrCreate(buf.name, buf.capacity);
            if (staged && live) {
                const float* p = staged->readPtr();
                const uint32_t n = staged->size();
                if (p && n > 0)
                    live->publishBuffer(std::vector<float>(p, p + n));
            }
        }
    }

    if ((outTrapFlags & static_cast<uint32_t>(VmTrapFlags::LoopGuardTriggered)) != 0) {
        outMsg = "Feed loop exceeded 4,000,000 iteration cap";
        return false;
    }

    outMsg = "Feed completed (" + std::to_string(std::max(resL.size(), resR.size())) + " samples)";
    return true;
}

void DatitFeedWorker::workerLoop()
{
    while (true) {
        FeedJobRequest job;
        {
            std::unique_lock<std::mutex> lock(queueMutex_);
            cv_.wait(lock, [this]() { return stopping_ || !queue_.empty(); });
            if (stopping_ && queue_.empty())
                return;
            job = std::move(queue_.front());
            queue_.pop_front();
        }

        uint32_t traps = 0;
        std::string msg;
        const bool ok = runFeedSynchronously(job, traps, msg);
        if (job.onComplete)
            job.onComplete(ok, traps, std::move(msg));
    }
}

} // namespace plugit::core::datit
