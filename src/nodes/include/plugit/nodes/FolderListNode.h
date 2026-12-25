#pragma once
#include "plugit/core/NodeProcessor.h"
#include "plugit/core/dsp/PathSandbox.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cctype>
#include <cmath>
#include <condition_variable>
#include <deque>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace plugit::nodes {

// Phase 7 Section E (7.103 - 7.106, 7.115, 7.116):
// Worker-thread directory scanner publishing immutable snapshots behind an atomic pointer + epoch guard.
class FolderListNode final : public core::NodeProcessor {
public:
    enum class SortMode : int { Name = 0, Date = 1, Size = 2 };
    enum class StatusKind : int { Idle = 0, Ok = 1, EmptyFolder = 2, MissingFolder = 3, AccessDenied = 4 };

    struct FileEntry {
        std::string name;
        std::string fullPath;
        uint64_t sizeBytes = 0;
        int64_t modTimeTicks = 0;
    };

    struct FolderSnapshot {
        std::vector<FileEntry> entries;
        std::string joinedNames;
        int64_t dirMtimeTicks = 0;
    };

    // Optional injectable scan backend for <10 ms host-sandbox denial simulation (7.115).
    using ScanBackendFn = std::function<bool(const std::string& folder,
                                             const std::string& filter,
                                             SortMode sortMode,
                                             bool recursive,
                                             size_t maxItems,
                                             FolderSnapshot& outSnap,
                                             StatusKind& outStatus,
                                             std::string& outMessage)>;

    FolderListNode() { startWorker(); }
    ~FolderListNode() override { shutdownWorker(); }

    const char* getTypeId() const noexcept override { return "util.folder_list"; }

    std::span<const core::PortDescriptor> getPorts() const noexcept override
    {
        static constexpr core::PortDescriptor kPorts[] = {
            {"Rescan",        core::SignalType::CV,   false},
            {"Index",         core::SignalType::CV,   false},
            {"Items",         core::SignalType::Data, true},
            {"Count",         core::SignalType::CV,   true},
            {"Selected Name", core::SignalType::Data, true},
            {"Selected Path", core::SignalType::Data, true},
        };
        return kPorts;
    }

    std::span<const core::ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr core::ParameterDescriptor kParams[] = {
            {"sort",      "Sort",       0.0f, 2.0f,    0.0f, 1.0f, "", "Name|Date|Size", 1.0f},
            {"recursive", "Recursive",  0.0f, 1.0f,    0.0f, 1.0f, "", "",               1.0f},
            {"maxItems",  "Max Items",  1.0f, 1024.0f, 256.0f, 1.0f, "", "",             1.0f},
            {"index",     "Index",      0.0f, 1023.0f, 0.0f, 1.0f, "", "",               1.0f},
            {"watch",     "Watch Dir",  0.0f, 1.0f,    0.0f, 1.0f, "", "",               1.0f},
        };
        return kParams;
    }

    void prepare(double, size_t) override { prevRescanCv_ = false; }
    void reset() noexcept override { prevRescanCv_ = false; lastPublishedCount_ = -1; lastPublishedSel_ = -1; }

    void setParameter(uint32_t idx, float value) noexcept override
    {
        switch (idx) {
        case 0: {
            const int s = static_cast<int>(std::clamp(std::round(value), 0.0f, 2.0f));
            if (sortMode_.exchange(s, std::memory_order_relaxed) != s)
                paramsDirtySeq_.fetch_add(1u, std::memory_order_release);
            break;
        }
        case 1: {
            const bool r = (value >= 0.5f);
            if (recursive_.exchange(r, std::memory_order_relaxed) != r)
                paramsDirtySeq_.fetch_add(1u, std::memory_order_release);
            break;
        }
        case 2: {
            const size_t m = static_cast<size_t>(std::clamp(std::round(value), 1.0f, 1024.0f));
            if (maxItems_.exchange(m, std::memory_order_relaxed) != m)
                paramsDirtySeq_.fetch_add(1u, std::memory_order_release);
            break;
        }
        case 3:
            indexParam_.store(static_cast<int>(std::clamp(std::round(value), 0.0f, 1023.0f)),
                              std::memory_order_relaxed);
            effectiveIndexCv_.store(-1, std::memory_order_relaxed);
            break;
        case 4:
            watchEnabled_.store(value >= 0.5f, std::memory_order_relaxed);
            break;
        default:
            break;
        }
    }

    bool setProgramSource(std::string_view folderPath, std::string* errOut = nullptr) override
    {
        return setFolder(folderPath, errOut);
    }

    std::string_view getProgramSource() const noexcept override
    {
        return cachedFolderPathView_;
    }

    bool setFolder(std::string_view folderPath, std::string* errOut = nullptr)
    {
        cachedFolderPathView_ = std::string(folderPath);
        {
            std::lock_guard<std::mutex> lock(configMutex_);
            folderPath_ = cachedFolderPathView_;
        }
        if (errOut)
            errOut->clear();
        triggerRescan();
        return true;
    }

    void setFilter(std::string_view filterList)
    {
        {
            std::lock_guard<std::mutex> lock(configMutex_);
            filterSpec_ = filterList.empty() ? std::string("wav;aif;aiff;flac") : std::string(filterList);
        }
        triggerRescan();
    }

    [[nodiscard]] std::string filter() const
    {
        std::lock_guard<std::mutex> lock(configMutex_);
        return filterSpec_;
    }

    void setAllowedRoots(std::vector<std::string> roots)
    {
        std::lock_guard<std::mutex> lock(configMutex_);
        allowedRoots_ = std::move(roots);
    }

    void setAllowedSandboxRoots(std::vector<std::string> roots) override { setAllowedRoots(std::move(roots)); }
    bool waitForPendingWork(int timeoutMs = 2000) override { return waitForScan(timeoutMs); }

    void setScanBackendForTest(ScanBackendFn fn)
    {
        std::lock_guard<std::mutex> lock(configMutex_);
        scanBackend_ = std::move(fn);
    }

    void triggerRescan()
    {
        const uint64_t nextGen = ++scanGen_;
        {
            std::lock_guard<std::mutex> lock(workerMutex_);
            queuedGen_ = nextGen;
            hasJob_ = true;
        }
        scanComplete_.store(false, std::memory_order_release);
        workerCv_.notify_one();
    }

    // Message-thread service: dispatches audio-thread Rescan requests or parameter changes (zero filesystem I/O).
    void pollMessageThread()
    {
        bool needScan = rescanRequestedFromAudio_.exchange(false, std::memory_order_acq_rel);
        const uint32_t pSeq = paramsDirtySeq_.load(std::memory_order_acquire);
        if (pSeq != lastServicedParamSeq_) {
            lastServicedParamSeq_ = pSeq;
            needScan = true;
        }
        if (needScan)
            triggerRescan();
    }

    bool waitForScan(int timeoutMs = 4000) const
    {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
        while (!scanComplete_.load(std::memory_order_acquire)) {
            if (std::chrono::steady_clock::now() > deadline)
                return false;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return true;
    }

    // Audio-thread execution: strictly zero allocations, zero locks, zero filesystem I/O.
    void processSubBlock(const core::ProcessContext& ctx,
                         std::span<const core::PortView> inputs,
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
        if (outputs[2].dataCount) *outputs[2].dataCount = 0;
        if (outputs[3].dataCount) *outputs[3].dataCount = 0;

        const bool rescanCv = inputs[0].audioOrCv[0] > 0.5f;
        if (rescanCv && !prevRescanCv_)
            rescanRequestedFromAudio_.store(true, std::memory_order_release);
        prevRescanCv_ = rescanCv;

        const float cvIdx = inputs[1].audioOrCv[0];
        if (std::abs(cvIdx - prevIndexCv_) > 1.0e-4f) {
            prevIndexCv_ = cvIdx;
            if (cvIdx >= 0.0f)
                effectiveIndexCv_.store(static_cast<int>(std::round(cvIdx)), std::memory_order_relaxed);
        }

        const auto* snap = activeSnapshot_.load(std::memory_order_acquire);
        const int count = (snap != nullptr) ? static_cast<int>(snap->entries.size()) : 0;
        std::fill_n(outputs[1].audioOrCv.data(), n, static_cast<float>(count));
        lastCountAtom_.store(count, std::memory_order_relaxed);

        const int rawSel = (effectiveIndexCv_.load(std::memory_order_relaxed) >= 0)
            ? effectiveIndexCv_.load(std::memory_order_relaxed)
            : indexParam_.load(std::memory_order_relaxed);
        const int clampedSel = (count > 0) ? std::clamp(rawSel, 0, count - 1) : -1;
        selectedIndexAtom_.store(clampedSel, std::memory_order_relaxed);

        if (count != lastPublishedCount_) {
            lastPublishedCount_ = count;
            if (outputs[0].dataCount && !outputs[0].dataEvents.empty()) {
                outputs[0].dataEvents[0] = core::DataAtom{core::DataAtom::Kind::Int, static_cast<double>(count), 0};
                *outputs[0].dataCount = 1;
            }
        }
        if (clampedSel != lastPublishedSel_ && clampedSel >= 0) {
            lastPublishedSel_ = clampedSel;
            if (outputs[2].dataCount && !outputs[2].dataEvents.empty()) {
                outputs[2].dataEvents[0] = core::DataAtom{core::DataAtom::Kind::Int, static_cast<double>(clampedSel), 0};
                *outputs[2].dataCount = 1;
            }
            if (outputs[3].dataCount && !outputs[3].dataEvents.empty()) {
                outputs[3].dataEvents[0] = core::DataAtom{core::DataAtom::Kind::Int, static_cast<double>(clampedSel), 0};
                *outputs[3].dataCount = 1;
            }
        }
    }

    // Message-thread text output bridge (`Items` = 0, `Selected Name` = 2, `Selected Path` = 3).
    std::string readTextOutput(uint32_t portIdx) const override
    {
        std::lock_guard<std::mutex> lock(snapshotMutex_);
        if (!ownedSnapshot_)
            return {};
        const int count = static_cast<int>(ownedSnapshot_->entries.size());
        if (portIdx == 0)
            return ownedSnapshot_->joinedNames;
        if (count <= 0)
            return {};
        int sel = selectedIndexAtom_.load(std::memory_order_relaxed);
        if (sel < 0) {
            const int pIdx = indexParam_.load(std::memory_order_relaxed);
            sel = std::clamp(pIdx, 0, count - 1);
        } else {
            sel = std::clamp(sel, 0, count - 1);
        }
        const auto& e = ownedSnapshot_->entries[static_cast<size_t>(sel)];
        if (portIdx == 2) return e.name;
        if (portIdx == 3) return e.fullPath;
        return {};
    }

    [[nodiscard]] int itemCount() const noexcept { return lastCountAtom_.load(std::memory_order_relaxed); }
    [[nodiscard]] StatusKind statusKind() const noexcept { return static_cast<StatusKind>(statusKind_.load(std::memory_order_acquire)); }
    [[nodiscard]] std::string statusMessage() const
    {
        std::lock_guard<std::mutex> lock(statusMutex_);
        return statusMessage_;
    }

    bool readVisualTelemetry(core::NodeVisualTelemetry& out) const noexcept override
    {
        out.primaryValue = static_cast<float>(lastCountAtom_.load(std::memory_order_relaxed));
        out.secondaryValue = static_cast<float>(selectedIndexAtom_.load(std::memory_order_relaxed));
        out.stage = statusKind_.load(std::memory_order_relaxed);
        return true;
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
            uint64_t jobGen = 0;
            bool runJob = false;
            {
                std::unique_lock<std::mutex> lock(workerMutex_);
                if (watchEnabled_.load(std::memory_order_acquire)) {
                    workerCv_.wait_for(lock, std::chrono::milliseconds(250),
                                       [this]() { return quitWorker_ || hasJob_; });
                } else {
                    workerCv_.wait(lock, [this]() { return quitWorker_ || hasJob_; });
                }
                if (quitWorker_) return;
                if (hasJob_) {
                    jobGen = queuedGen_;
                    hasJob_ = false;
                    runJob = true;
                }
            }
            if (runJob) {
                executeScanJob(jobGen);
                continue;
            }
            if (watchEnabled_.load(std::memory_order_acquire)) {
                std::string dir;
                std::vector<std::string> roots;
                {
                    std::lock_guard<std::mutex> lock(configMutex_);
                    dir = folderPath_;
                    roots = allowedRoots_;
                }
                if (!dir.empty()) {
                    std::string resolved, err;
                    if (core::dsp::PathSandbox::validatePath(dir, resolved, err, roots)) {
                        std::error_code ec;
                        const auto mt = std::filesystem::last_write_time(core::dsp::utf8ToPath(resolved), ec);
                        const int64_t ticks = ec ? 0 : static_cast<int64_t>(mt.time_since_epoch().count());
                        if (ticks != 0 && ticks != lastObservedDirMtime_.load(std::memory_order_acquire)) {
                            const uint64_t watchGen = ++scanGen_;
                            scanComplete_.store(false, std::memory_order_release);
                            executeScanJob(watchGen);
                        }
                    }
                }
            }
        }
    }

    void executeScanJob(uint64_t jobGen)
    {
        std::string folder, filter;
        std::vector<std::string> roots;
        ScanBackendFn customBackend;
        {
            std::lock_guard<std::mutex> lock(configMutex_);
            folder = folderPath_;
            filter = filterSpec_;
            roots = allowedRoots_;
            customBackend = scanBackend_;
        }

        auto next = std::make_shared<FolderSnapshot>();
        StatusKind st = StatusKind::Ok;
        std::string msg = "Ok";
        const auto sortM = static_cast<SortMode>(sortMode_.load(std::memory_order_relaxed));
        const bool rec = recursive_.load(std::memory_order_relaxed);
        const size_t maxN = maxItems_.load(std::memory_order_relaxed);

        if (customBackend) {
            (void)customBackend(folder, filter, sortM, rec, maxN, *next, st, msg);
        } else {
            runFilesystemScan(folder, filter, sortM, rec, maxN, roots, *next, st, msg);
        }

        if (jobGen == scanGen_.load(std::memory_order_acquire)) {
            lastObservedDirMtime_.store(next->dirMtimeTicks, std::memory_order_relaxed);
            publishSnapshot(std::move(next));
            {
                std::lock_guard<std::mutex> lock(statusMutex_);
                statusMessage_ = msg;
            }
            statusKind_.store(static_cast<int>(st), std::memory_order_release);
            lastCountAtom_.store(static_cast<int>(activeSnapshot_.load(std::memory_order_acquire)
                                                  ? activeSnapshot_.load(std::memory_order_acquire)->entries.size()
                                                  : 0u),
                                 std::memory_order_relaxed);
        }
        scanComplete_.store(true, std::memory_order_release);
    }

    static std::vector<std::string> parseExtensions(std::string_view spec)
    {
        std::vector<std::string> exts;
        size_t pos = 0;
        while (pos < spec.size()) {
            size_t end = spec.find_first_of(";,", pos);
            if (end == std::string_view::npos) end = spec.size();
            std::string tok(spec.substr(pos, end - pos));
            while (!tok.empty() && (tok.front() == ' ' || tok.front() == '*' || tok.front() == '.'))
                tok.erase(tok.begin());
            while (!tok.empty() && tok.back() == ' ')
                tok.pop_back();
            for (auto& c : tok)
                c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (!tok.empty())
                exts.push_back("." + tok);
            pos = end + 1;
        }
        return exts;
    }

    static void runFilesystemScan(const std::string& folder,
                                  const std::string& filter,
                                  SortMode sortMode,
                                  bool recursive,
                                  size_t maxItems,
                                  std::span<const std::string> roots,
                                  FolderSnapshot& outSnap,
                                  StatusKind& outStatus,
                                  std::string& outMsg)
    {
        if (folder.empty()) {
            outStatus = StatusKind::MissingFolder;
            outMsg = "Missing folder";
            return;
        }
        std::string resolved, sbErr;
        if (!core::dsp::PathSandbox::validatePath(folder, resolved, sbErr, roots)) {
            outStatus = StatusKind::AccessDenied;
            outMsg = sbErr.empty() ? "Access denied" : sbErr;
            return;
        }

        std::error_code ec;
        const std::filesystem::path dir = core::dsp::utf8ToPath(resolved);
        const auto st = std::filesystem::status(dir, ec);
        if (ec == std::errc::permission_denied) {
            outStatus = StatusKind::AccessDenied;
            outMsg = "Access denied";
            return;
        }
        if (ec || !std::filesystem::exists(st) || !std::filesystem::is_directory(st)) {
            outStatus = StatusKind::MissingFolder;
            outMsg = "Missing folder";
            return;
        }
        const auto dirMt = std::filesystem::last_write_time(dir, ec);
        outSnap.dirMtimeTicks = ec ? 0 : static_cast<int64_t>(dirMt.time_since_epoch().count());

        const auto exts = parseExtensions(filter);
        auto matchesFilter = [&](const std::filesystem::path& p) -> bool {
            if (exts.empty()) return true;
            std::string ext = core::dsp::pathToUtf8(p.extension());
            for (auto& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            return std::find(exts.begin(), exts.end(), ext) != exts.end();
        };

        auto collectEntry = [&](const std::filesystem::directory_entry& de) {
            std::error_code dec;
            if (!de.is_regular_file(dec) || dec) return;
            if (!matchesFilter(de.path())) return;
            FileEntry fe;
            fe.name = core::dsp::pathToUtf8(de.path().filename());
            fe.fullPath = core::dsp::pathToUtf8(de.path().lexically_normal());
            const auto sz = de.file_size(dec);
            fe.sizeBytes = dec ? 0u : static_cast<uint64_t>(sz);
            const auto mt = de.last_write_time(dec);
            fe.modTimeTicks = dec ? 0 : static_cast<int64_t>(mt.time_since_epoch().count());
            outSnap.entries.push_back(std::move(fe));
        };

        if (recursive) {
            std::filesystem::recursive_directory_iterator it(
                dir, std::filesystem::directory_options::skip_permission_denied, ec);
            if (ec == std::errc::permission_denied) {
                outStatus = StatusKind::AccessDenied;
                outMsg = "Access denied";
                return;
            }
            for (const auto& de : it)
                collectEntry(de);
        } else {
            std::filesystem::directory_iterator it(
                dir, std::filesystem::directory_options::skip_permission_denied, ec);
            if (ec == std::errc::permission_denied) {
                outStatus = StatusKind::AccessDenied;
                outMsg = "Access denied";
                return;
            }
            for (const auto& de : it)
                collectEntry(de);
        }

        std::sort(outSnap.entries.begin(), outSnap.entries.end(),
                  [sortMode](const FileEntry& a, const FileEntry& b) {
                      if (sortMode == SortMode::Date && a.modTimeTicks != b.modTimeTicks)
                          return a.modTimeTicks > b.modTimeTicks;
                      if (sortMode == SortMode::Size && a.sizeBytes != b.sizeBytes)
                          return a.sizeBytes > b.sizeBytes;
                      return a.name < b.name;
                  });
        if (outSnap.entries.size() > maxItems)
            outSnap.entries.resize(maxItems);

        for (size_t i = 0; i < outSnap.entries.size(); ++i) {
            if (i > 0) outSnap.joinedNames.push_back('|');
            outSnap.joinedNames += outSnap.entries[i].name;
        }
        if (outSnap.entries.empty()) {
            outStatus = StatusKind::EmptyFolder;
            outMsg = "Empty folder";
        } else {
            outStatus = StatusKind::Ok;
            outMsg = "Ok";
        }
    }

    void publishSnapshot(std::shared_ptr<const FolderSnapshot> next)
    {
        std::lock_guard<std::mutex> lock(snapshotMutex_);
        if (ownedSnapshot_)
            retiredSnapshots_.push_back({0u, std::move(ownedSnapshot_), false});
        ownedSnapshot_ = std::move(next);
        activeSnapshot_.store(ownedSnapshot_.get(), std::memory_order_seq_cst);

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

    std::atomic<const FolderSnapshot*> activeSnapshot_{nullptr};
    std::atomic<uint64_t> audioEpoch_{0};
    struct RetiredSnap { uint64_t epoch = 0; std::shared_ptr<const FolderSnapshot> snap; bool epochAssigned = false; };
    mutable std::mutex snapshotMutex_;
    std::shared_ptr<const FolderSnapshot> ownedSnapshot_;
    std::deque<RetiredSnap> retiredSnapshots_;

    std::atomic<int> sortMode_{0};
    std::atomic<bool> recursive_{false};
    std::atomic<size_t> maxItems_{256};
    std::atomic<int> indexParam_{0};
    std::atomic<bool> watchEnabled_{false};
    std::atomic<int> effectiveIndexCv_{-1};
    float prevIndexCv_ = 0.0f;
    bool prevRescanCv_ = false;
    std::atomic<bool> rescanRequestedFromAudio_{false};
    std::atomic<uint32_t> paramsDirtySeq_{0};
    uint32_t lastServicedParamSeq_ = 0;
    std::atomic<int64_t> lastObservedDirMtime_{0};
    std::atomic<int> lastCountAtom_{0};
    std::atomic<int> selectedIndexAtom_{-1};
    int lastPublishedCount_ = -1;
    int lastPublishedSel_ = -1;

    mutable std::mutex configMutex_;
    std::string folderPath_;
    std::string cachedFolderPathView_;
    std::string filterSpec_{"wav;aif;aiff;flac"};
    std::vector<std::string> allowedRoots_;
    ScanBackendFn scanBackend_;

    mutable std::mutex statusMutex_;
    std::string statusMessage_{"Missing folder"};
    std::atomic<int> statusKind_{static_cast<int>(StatusKind::MissingFolder)};

    std::atomic<uint64_t> scanGen_{0};
    std::atomic<bool> scanComplete_{true};
    std::mutex workerMutex_;
    std::condition_variable workerCv_;
    std::thread worker_;
    bool quitWorker_ = false;
    bool hasJob_ = false;
    uint64_t queuedGen_ = 0;
};

} // namespace plugit::nodes
