#pragma once
#include "plugit/core/NodeProcessor.h"
#include "plugit/nodes/WavStreamWriter.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <mutex>
#include <span>
#include <string>
#include <thread>
#include <vector>

// Phase 7 Section C (tasks 7.49 - 7.78): util.recorder.
//
// The audio callback copies interleaved frames into a preallocated lock-free
// SPSC ring and never opens, writes or closes a file. A dedicated writer
// thread drains the ring into a WAV file, so no allocation, lock or syscall
// happens on the audio thread (7.52 / 7.53 / 7.65).

namespace plugit::nodes {

namespace recorder_detail {

constexpr uint32_t kMaxRecordChannels = 8;

inline size_t nextPow2(size_t v)
{
    size_t p = 1;
    while (p < v)
        p <<= 1;
    return p;
}

inline std::string makeTimestamp()
{
    const auto now = std::chrono::system_clock::now();
    const std::time_t t = std::chrono::system_clock::to_time_t(now);
    std::tm tm{};
#ifdef _WIN32
    localtime_s(&tm, &t);
#else
    localtime_r(&t, &tm);
#endif
    char buf[32]{};
    std::snprintf(buf, sizeof(buf), "%04d%02d%02d_%02d%02d%02d",
                  tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday,
                  tm.tm_hour, tm.tm_min, tm.tm_sec);
    return buf;
}

inline bool ensureWritableDir(const std::filesystem::path& dir)
{
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    if (ec)
        return false;
    const auto probe = dir / ".plugit_write_probe";
    { std::FILE* f = std::fopen(probe.string().c_str(), "wb"); if (f == nullptr) return false; std::fclose(f); }
    std::filesystem::remove(probe, ec);
    return true;
}

inline std::filesystem::path defaultMusicDir()
{
    if (const char* home = std::getenv("USERPROFILE"))
        return std::filesystem::path(home) / "Music" / "Plugit Recordings";
    return {};
}

// 7.58 / 7.69: requested folder, else Music, else temp. Missing and read-only
// folders fall through to the next choice instead of failing the take.
inline std::filesystem::path resolveRecordingDir(const std::filesystem::path& requested)
{
    std::error_code ec;
    if (!requested.empty() && ensureWritableDir(requested))
        return requested;
    const auto music = defaultMusicDir();
    if (!music.empty() && ensureWritableDir(music))
        return music;
    auto temp = std::filesystem::temp_directory_path(ec) / "Plugit Recordings";
    if (!ec && ensureWritableDir(temp))
        return temp;
    return std::filesystem::temp_directory_path(ec);
}

} // namespace recorder_detail

class RecorderNode final : public core::NodeProcessor {
public:
    RecorderNode() = default;
    ~RecorderNode() override { shutdownWorker(); }

    const char* getTypeId() const noexcept override { return "util.recorder"; }

    std::span<const core::PortDescriptor> getPorts() const noexcept override
    {
        using core::SignalType;
        static constexpr core::PortDescriptor kPorts[] = {
            {"In 1", SignalType::Audio, false}, {"In 2", SignalType::Audio, false},
            {"In 3", SignalType::Audio, false}, {"In 4", SignalType::Audio, false},
            {"In 5", SignalType::Audio, false}, {"In 6", SignalType::Audio, false},
            {"In 7", SignalType::Audio, false}, {"In 8", SignalType::Audio, false},
            {"Arm", SignalType::CV, false}, {"Record", SignalType::CV, false},
            {"Stop", SignalType::CV, false}, {"Punch", SignalType::CV, false},
            {"Recording", SignalType::CV, true}, {"Elapsed", SignalType::CV, true},
            {"Remaining", SignalType::CV, true}, {"Dropped", SignalType::CV, true},
            {"File", SignalType::Data, true},
        };
        return kPorts;
    }

    std::span<const core::ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr core::ParameterDescriptor kParams[] = {
            {"bitDepth", "Bit Depth", 0.0f, 2.0f, 1.0f, 1.0f, "", "16|24|32f", 1.0f},
            {"channels", "Channels", 1.0f, 8.0f, 2.0f, 1.0f, "", "", 1.0f},
            {"punchGate", "Punch Gate", 0.0f, 1.0f, 0.0f, 1.0f, "", "Off|On", 1.0f},
            {"followTransport", "Follow Transport", 0.0f, 1.0f, 0.0f, 1.0f, "", "Off|On", 1.0f},
            {"loopMode", "Loop Mode", 0.0f, 1.0f, 0.0f, 1.0f, "", "Append|Overwrite", 1.0f},
            {"maxMinutes", "Max Minutes", 1.0f, 240.0f, 60.0f, 1.0f, "min", "", 1.0f},
        };
        return kParams;
    }

    void prepare(double sampleRate, size_t) override
    {
        if (recording_.load(std::memory_order_acquire))
            requestStop();
        waitForIdle(1000);

        sampleRate_.store(sampleRate, std::memory_order_relaxed);
        const size_t capacity = recorder_detail::nextPow2(
            static_cast<size_t>(std::max(1024.0, sampleRate * 4.0)));
        if (ring_.size() != capacity * recorder_detail::kMaxRecordChannels) {
            // Reallocation is allowed here: prepare runs on the message thread.
            ring_.assign(capacity * recorder_detail::kMaxRecordChannels, 0.0f);
            capacityFrames_ = capacity;
        }
        writeFrames_.store(0, std::memory_order_relaxed);
        readFrames_.store(0, std::memory_order_relaxed);
        startWorker();
    }

    void reset() noexcept override { droppedFrames_.store(0, std::memory_order_relaxed); }

    void setParameter(uint32_t idx, float value) noexcept override
    {
        switch (idx) {
        case 0: bitDepth_.store(static_cast<int>(std::clamp(std::round(value), 0.0f, 2.0f)), std::memory_order_relaxed); break;
        case 1: channels_.store(static_cast<int>(std::clamp(std::round(value), 1.0f, 8.0f)), std::memory_order_relaxed); break;
        case 2: punchGate_.store(value > 0.5f, std::memory_order_relaxed); break;
        case 3: followTransport_.store(value > 0.5f, std::memory_order_relaxed); break;
        case 4: loopMode_.store(static_cast<int>(std::clamp(std::round(value), 0.0f, 1.0f)), std::memory_order_relaxed); break;
        case 5: maxMinutes_.store(std::clamp(value, 1.0f, 240.0f), std::memory_order_relaxed); break;
        default: break;
        }
    }

    void processSubBlock(const core::ProcessContext& ctx, std::span<const core::PortView> inputs,
                         std::span<core::PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, core::kSubBlockSize);
        const bool arm = inputs[8].audioOrCv[0] > 0.5f;
        const bool record = inputs[9].audioOrCv[0] > 0.5f;
        const bool stop = inputs[10].audioOrCv[0] > 0.5f;

        const bool transport = ctx.isPlaying;
        const bool follow = followTransport_.load(std::memory_order_relaxed);
        const bool wantStart = follow ? (transport && !prevTransport_) : (record && !prevRecord_);
        const bool wantStop = follow ? (!transport && prevTransport_) : stop;
        prevRecord_ = record;
        prevTransport_ = transport;

        if (wantStop)
            requestStop();
        if (wantStart && (follow || arm))
            requestStart();

        const bool takeOpen = takeAccepting_.load(std::memory_order_acquire);
        const bool gatePunch = punchGate_.load(std::memory_order_relaxed);
        const int maxCh = channels_.load(std::memory_order_relaxed);

        // Lock-free peak telemetry for InlineRecorderNodeView (7.82).
        float subBlockPeak = 0.0f;
        for (size_t i = 0; i < n; ++i) {
            for (int c = 0; c < maxCh; ++c) {
                const float s = inputs[static_cast<size_t>(c)].audioOrCv[i];
                if (std::isfinite(s))
                    subBlockPeak = std::max(subBlockPeak, std::abs(s));
            }
        }
        currentPeak_.store(subBlockPeak, std::memory_order_relaxed);
        blockPeakAccum_ = std::max(blockPeakAccum_, subBlockPeak);
        peakSampleAccum_ += static_cast<uint32_t>(n);
        if (peakSampleAccum_ >= 256u) {
            const uint32_t idx = meterWriteIdx_.load(std::memory_order_relaxed);
            meterBins_[idx & (kMeterBinCount - 1)].store(blockPeakAccum_, std::memory_order_relaxed);
            meterWriteIdx_.store(idx + 1u, std::memory_order_release);
            blockPeakAccum_ = 0.0f;
            peakSampleAccum_ = 0u;
        }

        if (takeOpen) {
            size_t w = writeFrames_.load(std::memory_order_relaxed);
            const size_t r = readFrames_.load(std::memory_order_acquire);
            for (size_t i = 0; i < n; ++i) {
                const bool gate = !gatePunch || (inputs[11].audioOrCv[i] > 0.5f);
                if (!gate)
                    continue;
                if (w - r >= capacityFrames_) {
                    droppedFrames_.fetch_add(1, std::memory_order_relaxed);
                    continue;
                }
                float* dst = ring_.data()
                    + (w & (capacityFrames_ - 1)) * recorder_detail::kMaxRecordChannels;
                for (int c = 0; c < maxCh; ++c)
                    dst[c] = inputs[static_cast<size_t>(c)].audioOrCv[i];
                for (size_t c = static_cast<size_t>(maxCh); c < recorder_detail::kMaxRecordChannels; ++c)
                    dst[c] = 0.0f;
                ++w;
            }
            writeFrames_.store(w, std::memory_order_release);
            const uint64_t startF = takeStartFrame_.load(std::memory_order_acquire);
            const uint64_t recordedF = (w >= startF) ? (w - startF) : 0ull;
            const double elapsed = static_cast<double>(recordedF) / std::max(1.0, sampleRate_.load());
            elapsedSeconds_.store(elapsed, std::memory_order_relaxed);
            double maxSeconds = static_cast<double>(maxMinutes_.load(std::memory_order_relaxed)) * 60.0;
            const double testMax = testMaxSeconds_.load(std::memory_order_relaxed);
            if (testMax > 0.0)
                maxSeconds = std::min(maxSeconds, testMax);
            if (elapsed >= maxSeconds)
                requestStop();
        } else {
            elapsedSeconds_.store(0.0, std::memory_order_relaxed);
        }

        const bool rec = recording_.load(std::memory_order_relaxed);
        const float recVal = rec ? 1.0f : 0.0f;
        const float elapsedVal = static_cast<float>(elapsedSeconds_.load(std::memory_order_relaxed));
        double maxSeconds = static_cast<double>(maxMinutes_.load()) * 60.0;
        const double testMax = testMaxSeconds_.load(std::memory_order_relaxed);
        if (testMax > 0.0)
            maxSeconds = std::min(maxSeconds, testMax);
        const float remainingVal = static_cast<float>(std::max(0.0, maxSeconds - elapsedVal));
        const float droppedVal = static_cast<float>(droppedFrames_.load(std::memory_order_relaxed));

        // Fill the entire sub-block for CV telemetry outputs (7.83).
        std::fill_n(outputs[0].audioOrCv.data(), n, recVal);
        std::fill_n(outputs[1].audioOrCv.data(), n, elapsedVal);
        std::fill_n(outputs[2].audioOrCv.data(), n, remainingVal);
        std::fill_n(outputs[3].audioOrCv.data(), n, droppedVal);

        // Emit Data pulse on the File output pin when a take opens or closes (7.83).
        if (outputs.size() > 4 && outputs[4].dataCount != nullptr && !outputs[4].dataEvents.empty()) {
            const uint64_t seq = takeEventSeq_.load(std::memory_order_acquire);
            if (seq != lastEmittedTakeSeq_) {
                outputs[4].dataEvents[0] = core::DataAtom{
                    core::DataAtom::Kind::Int, static_cast<double>(seq), 0};
                *outputs[4].dataCount = 1;
                lastEmittedTakeSeq_ = seq;
            } else {
                *outputs[4].dataCount = 0;
            }
        }
    }

    // Patches persist the destination through the generic program-source slot:
    // a directory, or a `.wav` path whose parent/stem become folder/name.
    bool setProgramSource(std::string_view source, std::string* /*errOut*/ = nullptr) override
    {
        if (source.empty())
            return false;
        const std::filesystem::path p{ std::string(source) };
        if (p.has_extension()) {
            auto stem = p.stem().string();
            setDestination(p.parent_path(), stem);
        } else {
            setDestination(p, "recording");
        }
        return true;
    }

    // ---------------------------------------------------------------- config
    void setDestination(std::filesystem::path folder, std::string baseName)
    {
        {
            std::lock_guard<std::mutex> lock(configMutex_);
            requestedFolder_ = std::move(folder);
            baseName_ = baseName.empty() ? std::string("recording") : std::move(baseName);
        }
        {
            std::lock_guard<std::mutex> lock(pathMutex_);
            lastPath_.clear();
            hasTake_ = false;
        }
    }

    [[nodiscard]] std::filesystem::path lastFilePath() const
    {
        std::lock_guard<std::mutex> lock(pathMutex_);
        return lastPath_;
    }

    static constexpr size_t kMeterBinCount = 32;

    [[nodiscard]] bool isRecording() const noexcept { return recording_.load(std::memory_order_relaxed); }
    [[nodiscard]] double elapsedSeconds() const noexcept { return elapsedSeconds_.load(std::memory_order_relaxed); }
    [[nodiscard]] bool hasWriteError() const noexcept { return writeError_.load(std::memory_order_relaxed); }
    [[nodiscard]] uint64_t droppedFrames() const noexcept { return droppedFrames_.load(std::memory_order_relaxed); }
    [[nodiscard]] float currentPeakLevel() const noexcept { return currentPeak_.load(std::memory_order_relaxed); }

    void copyMeterHistory(std::span<float> dst) const noexcept
    {
        const uint32_t head = meterWriteIdx_.load(std::memory_order_acquire);
        const size_t count = std::min(dst.size(), kMeterBinCount);
        const uint32_t start = head - static_cast<uint32_t>(count);
        for (size_t i = 0; i < count; ++i)
            dst[i] = meterBins_[(start + static_cast<uint32_t>(i)) & (kMeterBinCount - 1)].load(
                std::memory_order_relaxed);
    }

    // Test seams (message thread). Production callers use the parameters.
    void setTestByteLimit(uint64_t limit) noexcept { testByteLimit_.store(limit, std::memory_order_relaxed); }
    void setMaxDurationSecondsForTest(double seconds) noexcept { testMaxSeconds_.store(seconds, std::memory_order_relaxed); }

    bool waitForIdle(int timeoutMs)
    {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
        while (request_.load(std::memory_order_acquire) != static_cast<int>(Request::None)
               || takeAccepting_.load(std::memory_order_acquire)
               || recording_.load(std::memory_order_acquire)) {
            if (std::chrono::steady_clock::now() > deadline)
                return false;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return true;
    }

private:
    enum class Request : int { None = 0, Start = 1, Stop = 2, Shutdown = 3 };

    void wakeWorker() noexcept
    {
        wakeSeq_.fetch_add(1u, std::memory_order_release);
    }

    void requestStart() noexcept
    {
        int expected = static_cast<int>(Request::None);
        const int next = static_cast<int>(Request::Start);
        if (request_.compare_exchange_strong(expected, next, std::memory_order_acq_rel)) {
            takeStartFrame_.store(writeFrames_.load(std::memory_order_acquire), std::memory_order_release);
            stopPending_.store(false, std::memory_order_release);
            takeAccepting_.store(true, std::memory_order_release);
            // Report Recording on the same block as the edge, before the
            // writer thread has finished opening the file (7.63).
            recording_.store(true, std::memory_order_release);
            wakeWorker();
        }
    }

    void requestStop() noexcept
    {
        takeAccepting_.store(false, std::memory_order_release);
        stopPending_.store(true, std::memory_order_release);
        int expected = static_cast<int>(Request::None);
        // If a Start is still queued, leave it queued: the worker opens the
        // file, drains it and then honours stopPending_. Overwriting it would
        // lose a very short take entirely.
        request_.compare_exchange_strong(expected, static_cast<int>(Request::Stop),
                                         std::memory_order_acq_rel);
        wakeWorker();
    }

    void startWorker()
    {
        if (worker_.joinable())
            return;
        idle_.store(false, std::memory_order_release);
        quit_.store(false, std::memory_order_release);
        worker_ = std::thread([this]() { try { workerLoop(); } catch (...) {} });
    }

    void shutdownWorker()
    {
        if (!worker_.joinable())
            return;
        takeAccepting_.store(false, std::memory_order_release);
        quit_.store(true, std::memory_order_release);
        request_.store(static_cast<int>(Request::Shutdown), std::memory_order_release);
        wakeWorker();
        worker_.join();
    }

    [[nodiscard]] std::filesystem::path buildTakePath(const std::filesystem::path& dir,
                                                      const std::string& base) const
    {
        // 7.58: keep the generated name portable on Windows.
        std::string safeBase = base;
        for (char& ch : safeBase)
            if (std::string_view("<>:\"/\\|?*").find(ch) != std::string_view::npos || ch < 32)
                ch = '_';
        if (safeBase.empty())
            safeBase = "recording";
        const std::string stamp = recorder_detail::makeTimestamp();
        auto candidate = dir / (safeBase + "_" + stamp + ".wav");
        std::error_code ec;
        int suffix = 2;
        while (std::filesystem::exists(candidate, ec)) {
            candidate = dir / (safeBase + "_" + stamp + "_" + std::to_string(suffix) + ".wav");
            ++suffix;
        }
        return candidate;
    }

    void workerLoop()
    {
        std::vector<float> staging(4096 * recorder_detail::kMaxRecordChannels, 0.0f);

        while (!quit_.load(std::memory_order_acquire)) {
            const int req = request_.exchange(static_cast<int>(Request::None),
                                              std::memory_order_acq_rel);
            if (req != static_cast<int>(Request::None)) {
                idle_.store(false, std::memory_order_release);
                if (req == static_cast<int>(Request::Start))
                    beginTake();
                else if (req == static_cast<int>(Request::Stop))
                    endTake();
            }

            if (writer_.isOpen() && stopPending_.exchange(false, std::memory_order_acq_rel))
                endTake();

            if (!writer_.isOpen()) {
                (void)wakeSeq_.load(std::memory_order_acquire);
                if (request_.load(std::memory_order_acquire) == static_cast<int>(Request::None)
                    && !quit_.load(std::memory_order_acquire)) {
                    idle_.store(true, std::memory_order_release);
                    std::this_thread::sleep_for(std::chrono::milliseconds(1));
                }
                continue;
            }
            idle_.store(false, std::memory_order_release);

            const size_t w = writeFrames_.load(std::memory_order_acquire);
            const size_t r = readFrames_.load(std::memory_order_relaxed);
            const size_t available = w - r;
            if (available == 0) {
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
                continue;
            }

            const size_t chunk = std::min(available, staging.size() / recorder_detail::kMaxRecordChannels);
            for (size_t f = 0; f < chunk; ++f) {
                const float* src = ring_.data()
                    + ((r + f) & (capacityFrames_ - 1)) * recorder_detail::kMaxRecordChannels;
                for (int c = 0; c < takeChannels_; ++c)
                    staging[f * static_cast<size_t>(takeChannels_) + static_cast<size_t>(c)] =
                        src[static_cast<size_t>(c)];
            }
            const bool ok = writer_.appendInterleaved(staging.data(), chunk);
            readFrames_.store(r + chunk, std::memory_order_release);

            if (!ok) {
                writeError_.store(true, std::memory_order_relaxed);
                endTake();
            } else {
                const uint64_t limit = testByteLimit_.load(std::memory_order_relaxed);
                if (limit != 0 && writer_.bytesWritten() >= limit) {
                    writeError_.store(true, std::memory_order_relaxed);
                    endTake();
                }
            }
        }
        if (writer_.isOpen())
            endTake();
        idle_.store(true, std::memory_order_release);
    }

    void beginTake()
    {
        if (writer_.isOpen())
            writer_.close();

        std::filesystem::path folder;
        std::string base;
        {
            std::lock_guard<std::mutex> lock(configMutex_);
            folder = requestedFolder_;
            base = baseName_;
        }
        const auto dir = recorder_detail::resolveRecordingDir(folder);

        takeChannels_ = std::clamp(channels_.load(std::memory_order_relaxed), 1, 8);
        const int depth = std::clamp(bitDepth_.load(std::memory_order_relaxed), 0, 2);
        const auto format = depth == 0 ? WavStreamWriter::Format::Pcm16
                          : depth == 1 ? WavStreamWriter::Format::Pcm24
                                       : WavStreamWriter::Format::Float32;

        const double rate = sampleRate_.load(std::memory_order_relaxed);
        const bool overwrite = loopMode_.load(std::memory_order_relaxed) == 1;

        // 7.61: a later take stays on the same file. Append continues it;
        // Overwrite truncates it back to zero. A different format or rate
        // cannot be appended, so it starts a new file.
        std::filesystem::path path;
        bool reuse = false;
        {
            std::lock_guard<std::mutex> lock(pathMutex_);
            if (hasTake_ && !lastPath_.empty()
                && lastTakeRate_ == rate && lastTakeChannels_ == takeChannels_
                && lastTakeDepth_ == depth) {
                path = lastPath_;
                reuse = true;
            }
        }
        if (path.empty())
            path = buildTakePath(dir, base);

        bool opened = false;
        if (reuse)
            opened = overwrite ? writer_.open(path, rate, takeChannels_, format)
                              : writer_.openAppend(path, rate, takeChannels_, format);
        else
            opened = writer_.open(path, rate, takeChannels_, format);
        if (!opened && reuse && !overwrite) {
            path = buildTakePath(dir, base);
            opened = writer_.open(path, rate, takeChannels_, format);
        }
        if (!opened) {
            writeError_.store(true, std::memory_order_relaxed);
            takeAccepting_.store(false, std::memory_order_release);
            recording_.store(false, std::memory_order_release);
            return;
        }
        {
            std::lock_guard<std::mutex> lock(pathMutex_);
            lastPath_ = path;
            hasTake_ = true;
            lastTakeRate_ = rate;
            lastTakeChannels_ = takeChannels_;
            lastTakeDepth_ = depth;
        }
        writeError_.store(false, std::memory_order_relaxed);
        recording_.store(true, std::memory_order_release);
        takeEventSeq_.fetch_add(1u, std::memory_order_release);
    }

    // Flushes anything the audio thread queued before the stop was seen, so a
    // stop never truncates the tail of a take (7.54).
    void drainRing()
    {
        std::vector<float> staging(2048 * recorder_detail::kMaxRecordChannels, 0.0f);
        for (;;) {
            const size_t w = writeFrames_.load(std::memory_order_acquire);
            size_t r = readFrames_.load(std::memory_order_relaxed);
            if (r >= w)
                return;
            const size_t chunk = std::min(w - r, staging.size() / recorder_detail::kMaxRecordChannels);
            for (size_t f = 0; f < chunk; ++f) {
                const float* src = ring_.data()
                    + ((r + f) & (capacityFrames_ - 1)) * recorder_detail::kMaxRecordChannels;
                for (int c = 0; c < takeChannels_; ++c)
                    staging[f * static_cast<size_t>(takeChannels_) + static_cast<size_t>(c)] =
                        src[static_cast<size_t>(c)];
            }
            if (!writer_.appendInterleaved(staging.data(), chunk)) {
                writeError_.store(true, std::memory_order_relaxed);
                readFrames_.store(r + chunk, std::memory_order_release);
                return;
            }
            readFrames_.store(r + chunk, std::memory_order_release);
        }
    }

    void endTake()
    {
        drainRing();
        writer_.close();
        recording_.store(false, std::memory_order_release);
        takeAccepting_.store(false, std::memory_order_release);
        takeEventSeq_.fetch_add(1u, std::memory_order_release);
    }

    std::vector<float> ring_{};
    size_t capacityFrames_ = 0;
    std::atomic<uint64_t> takeStartFrame_{0};
    int takeChannels_ = 2;

    std::atomic<uint64_t> writeFrames_{0};
    std::atomic<uint64_t> readFrames_{0};
    std::atomic<bool> takeAccepting_{false};
    std::atomic<bool> stopPending_{false};
    std::atomic<bool> recording_{false};
    std::atomic<bool> writeError_{false};
    std::atomic<double> elapsedSeconds_{0.0};
    std::atomic<double> sampleRate_{48000.0};
    std::atomic<uint64_t> droppedFrames_{0};
    std::atomic<int> bitDepth_{1};
    std::atomic<int> channels_{2};
    std::atomic<int> loopMode_{0};
    std::atomic<float> maxMinutes_{60.0f};
    std::atomic<bool> punchGate_{false};
    std::atomic<bool> followTransport_{false};
    std::atomic<uint64_t> testByteLimit_{0};
    std::atomic<double> testMaxSeconds_{0.0};
    std::atomic<int> request_{static_cast<int>(Request::None)};
    std::atomic<bool> quit_{false};
    std::atomic<bool> idle_{true};
    std::atomic<uint32_t> wakeSeq_{0};
    std::atomic<uint64_t> takeEventSeq_{0};
    uint64_t lastEmittedTakeSeq_ = 0;

    std::array<std::atomic<float>, kMeterBinCount> meterBins_{};
    std::atomic<uint32_t> meterWriteIdx_{0};
    std::atomic<float> currentPeak_{0.0f};
    float blockPeakAccum_ = 0.0f;
    uint32_t peakSampleAccum_ = 0;

    bool prevRecord_ = false;
    bool prevTransport_ = false;

    mutable std::mutex configMutex_;
    std::filesystem::path requestedFolder_;
    std::string baseName_{"recording"};

    mutable std::mutex pathMutex_;
    std::filesystem::path lastPath_;
    bool hasTake_ = false;
    double lastTakeRate_ = 0.0;
    int lastTakeChannels_ = 0;
    int lastTakeDepth_ = -1;

    WavStreamWriter writer_;
    std::thread worker_;
};

} // namespace plugit::nodes
