#pragma once
#include "plugit/core/NodeProcessor.h"
#include "plugit/core/dsp/PathSandbox.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace plugit::nodes {

// Phase 7 Section E (7.107, 7.116):
// Read-only file metadata probe node running off the audio thread behind an atomic snapshot.
class FileInfoNode final : public core::NodeProcessor {
public:
    struct InfoSnapshot {
        bool valid = false;
        std::string name;
        std::string resolvedPath;
        float sizeMb = 0.0f;
        float modifiedEpoch = 0.0f;
        float lengthSec = 0.0f;
        float channels = 0.0f;
        float sampleRate = 0.0f;
    };

    FileInfoNode() { startWorker(); }
    ~FileInfoNode() override { shutdownWorker(); }

    const char* getTypeId() const noexcept override { return "util.file_info"; }

    std::span<const core::PortDescriptor> getPorts() const noexcept override
    {
        static constexpr core::PortDescriptor kPorts[] = {
            {"Path",        core::SignalType::Data, false},
            {"Name",        core::SignalType::Data, true},
            {"Path Out",    core::SignalType::Data, true},
            {"Size MB",     core::SignalType::CV,   true},
            {"Modified",    core::SignalType::CV,   true},
            {"Length",      core::SignalType::CV,   true},
            {"Channels",    core::SignalType::CV,   true},
            {"Sample Rate", core::SignalType::CV,   true},
        };
        return kPorts;
    }

    void prepare(double, size_t) override {}
    void reset() noexcept override { lastPublishedSeq_ = 0; }
    void setParameter(uint32_t, float) noexcept override {}

    bool setProgramSource(std::string_view path, std::string* errOut = nullptr) override
    {
        return setFilePath(path, errOut);
    }

    bool setTextInput(uint32_t, std::string_view path) override
    {
        return setFilePath(path);
    }

    std::string_view getProgramSource() const noexcept override
    {
        return cachedFilePathView_;
    }

    bool setFilePath(std::string_view path, std::string* errOut = nullptr)
    {
        const uint64_t nextGen = ++probeGen_;
        cachedFilePathView_ = std::string(path);
        {
            std::lock_guard<std::mutex> lock(pathMutex_);
            filePath_ = cachedFilePathView_;
        }
        {
            std::lock_guard<std::mutex> lock(workerMutex_);
            queuedPath_ = std::string(path);
            queuedGen_ = nextGen;
            hasJob_ = true;
        }
        probeComplete_.store(false, std::memory_order_release);
        workerCv_.notify_one();
        if (errOut) errOut->clear();
        return true;
    }

    void setAllowedRoots(std::vector<std::string> roots)
    {
        std::lock_guard<std::mutex> lock(pathMutex_);
        allowedRoots_ = std::move(roots);
    }

    void setAllowedSandboxRoots(std::vector<std::string> roots) override { setAllowedRoots(std::move(roots)); }
    bool waitForPendingWork(int timeoutMs = 2000) override { return waitForProbe(timeoutMs); }

    bool waitForProbe(int timeoutMs = 4000) const
    {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
        while (!probeComplete_.load(std::memory_order_acquire)) {
            if (std::chrono::steady_clock::now() > deadline)
                return false;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return true;
    }

    // Audio-thread execution: strictly zero allocations, zero locks, zero filesystem I/O.
    void processSubBlock(const core::ProcessContext& ctx,
                         std::span<const core::PortView>,
                         std::span<core::PortView> outputs) noexcept override
    {
        const uint64_t enterEpoch = audioEpoch_.fetch_add(1u, std::memory_order_seq_cst);
        struct EpochGuard {
            std::atomic<uint64_t>& e;
            uint64_t base;
            ~EpochGuard() { e.store(base + 2u, std::memory_order_release); }
        } guard{audioEpoch_, enterEpoch};

        const size_t n = std::min(ctx.numSamples, core::kSubBlockSize);
        if (outputs[0].dataCount) *outputs[0].dataCount = 0;
        if (outputs[1].dataCount) *outputs[1].dataCount = 0;

        const auto* snap = activeSnapshot_.load(std::memory_order_acquire);
        const bool ok = (snap != nullptr && snap->valid);
        std::fill_n(outputs[2].audioOrCv.data(), n, ok ? snap->sizeMb : 0.0f);
        std::fill_n(outputs[3].audioOrCv.data(), n, ok ? snap->modifiedEpoch : 0.0f);
        std::fill_n(outputs[4].audioOrCv.data(), n, ok ? snap->lengthSec : 0.0f);
        std::fill_n(outputs[5].audioOrCv.data(), n, ok ? snap->channels : 0.0f);
        std::fill_n(outputs[6].audioOrCv.data(), n, ok ? snap->sampleRate : 0.0f);

        const uint64_t snapSeq = snapshotSeq_.load(std::memory_order_acquire);
        if (snapSeq != lastPublishedSeq_) {
            lastPublishedSeq_ = snapSeq;
            if (outputs[0].dataCount && !outputs[0].dataEvents.empty()) {
                outputs[0].dataEvents[0] = core::DataAtom{core::DataAtom::Kind::Bang, ok ? 1.0 : 0.0, 0};
                *outputs[0].dataCount = 1;
            }
            if (outputs[1].dataCount && !outputs[1].dataEvents.empty()) {
                outputs[1].dataEvents[0] = core::DataAtom{core::DataAtom::Kind::Bang, ok ? 1.0 : 0.0, 0};
                *outputs[1].dataCount = 1;
            }
        }
    }

    std::string readTextOutput(uint32_t portIdx) const override
    {
        std::lock_guard<std::mutex> lock(snapshotMutex_);
        if (!ownedSnapshot_ || !ownedSnapshot_->valid)
            return {};
        if (portIdx == 0) return ownedSnapshot_->name;
        if (portIdx == 1) return ownedSnapshot_->resolvedPath;
        return {};
    }

    [[nodiscard]] std::string statusMessage() const
    {
        std::lock_guard<std::mutex> lock(statusMutex_);
        return statusMessage_;
    }

    [[nodiscard]] core::dsp::AudioFileMetadata lastMetadata() const
    {
        std::lock_guard<std::mutex> lock(statusMutex_);
        return lastMeta_;
    }

private:
    void startWorker()
    {
        std::lock_guard<std::mutex> lock(workerMutex_);
        if (worker_.joinable()) return;
        quitWorker_ = false;
        worker_ = std::thread([this]() { try { workerLoop(); } catch (...) {} });
    }

    void shutdownWorker()
    {
        {
            std::lock_guard<std::mutex> lock(workerMutex_);
            if (!worker_.joinable()) return;
            quitWorker_ = true;
            hasJob_ = false;
        }
        workerCv_.notify_one();
        worker_.join();
    }

    void workerLoop()
    {
        for (;;) {
            std::string path;
            uint64_t jobGen = 0;
            {
                std::unique_lock<std::mutex> lock(workerMutex_);
                workerCv_.wait(lock, [this]() { return quitWorker_ || hasJob_; });
                if (quitWorker_) return;
                path = std::move(queuedPath_);
                jobGen = queuedGen_;
                hasJob_ = false;
            }

            std::vector<std::string> roots;
            {
                std::lock_guard<std::mutex> lock(pathMutex_);
                roots = allowedRoots_;
            }
            const auto meta = core::dsp::AudioFileMetaProbe::probe(path, roots);
            auto next = std::make_shared<InfoSnapshot>();
            next->valid = meta.valid;
            next->name = meta.name;
            next->resolvedPath = meta.resolvedPath;
            next->sizeMb = static_cast<float>(meta.sizeMb);
            next->modifiedEpoch = static_cast<float>(meta.modifiedEpochSec);
            next->lengthSec = static_cast<float>(meta.lengthSec);
            next->channels = static_cast<float>(meta.channels);
            next->sampleRate = static_cast<float>(meta.sampleRate);

            if (jobGen == probeGen_.load(std::memory_order_acquire)) {
                publishSnapshot(std::move(next));
                std::lock_guard<std::mutex> lock(statusMutex_);
                lastMeta_ = meta;
                statusMessage_ = meta.valid ? "Ok" : (meta.error.empty() ? "Unreadable file" : meta.error);
            }
            probeComplete_.store(true, std::memory_order_release);
        }
    }

    void publishSnapshot(std::shared_ptr<const InfoSnapshot> next)
    {
        std::lock_guard<std::mutex> lock(snapshotMutex_);
        if (ownedSnapshot_)
            retiredSnapshots_.push_back({0u, std::move(ownedSnapshot_), false});
        ownedSnapshot_ = std::move(next);
        activeSnapshot_.store(ownedSnapshot_.get(), std::memory_order_seq_cst);
        snapshotSeq_.fetch_add(1u, std::memory_order_release);

        const uint64_t nowEpoch = audioEpoch_.load(std::memory_order_seq_cst);
        for (auto& r : retiredSnapshots_) {
            if (!r.epochAssigned) {
                r.epoch = nowEpoch;
                r.epochAssigned = true;
            }
        }
        const bool idle = (nowEpoch & 1u) == 0u;
        while (!retiredSnapshots_.empty()) {
            const auto& front = retiredSnapshots_.front();
            if ((idle && nowEpoch >= front.epoch) || ((nowEpoch >> 1) > (front.epoch >> 1)))
                retiredSnapshots_.pop_front();
            else
                break;
        }
    }

    std::atomic<const InfoSnapshot*> activeSnapshot_{nullptr};
    std::atomic<uint64_t> audioEpoch_{0};
    std::atomic<uint64_t> snapshotSeq_{0};
    uint64_t lastPublishedSeq_ = 0;

    struct RetiredSnap { uint64_t epoch = 0; std::shared_ptr<const InfoSnapshot> snap; bool epochAssigned = false; };
    mutable std::mutex snapshotMutex_;
    std::shared_ptr<const InfoSnapshot> ownedSnapshot_;
    std::deque<RetiredSnap> retiredSnapshots_;

    mutable std::mutex pathMutex_;
    std::string filePath_;
    std::string cachedFilePathView_;
    std::vector<std::string> allowedRoots_;

    mutable std::mutex statusMutex_;
    std::string statusMessage_{"Missing File"};
    core::dsp::AudioFileMetadata lastMeta_;

    std::atomic<uint64_t> probeGen_{0};
    std::atomic<bool> probeComplete_{true};
    std::mutex workerMutex_;
    std::condition_variable workerCv_;
    std::thread worker_;
    bool quitWorker_ = false;
    bool hasJob_ = false;
    std::string queuedPath_;
    uint64_t queuedGen_ = 0;
};

} // namespace plugit::nodes
