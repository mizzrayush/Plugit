#pragma once
#include "plugit/core/NodeProcessor.h"
#include "plugit/core/dsp/AudioFileDecoder.h"
#include "plugit/core/dsp/PathSandbox.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <deque>
#include <filesystem>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <thread>

// Phase 7 Section D (tasks 7.87 - 7.102): util.audio_player.
//
// Pure C++20 streaming-safe clip player: decodes WAV / AIFF / FLAC on a worker
// thread into an immutable DecodedAudioClip shared via AudioClipCache, publishes
// active clip pointers via atomic release/acquire + epoch reclamation, and plays
// back on the audio thread with zero locks and zero heap allocations.

namespace plugit::nodes {

class AudioPlayerNode final : public core::NodeProcessor {
public:
    enum class LoadState : uint8_t {
        Empty = 0,
        Loading = 1,
        Loaded = 2,
        MissingFile = 3,
        UnsupportedFormat = 4
    };

    AudioPlayerNode() = default;
    ~AudioPlayerNode() override { shutdownWorker(); }

    const char* getTypeId() const noexcept override { return "util.audio_player"; }

    std::span<const core::PortDescriptor> getPorts() const noexcept override
    {
        using core::SignalType;
        static constexpr core::PortDescriptor kPorts[] = {
            {"Play", SignalType::CV, false},
            {"Stop", SignalType::CV, false},
            {"Seek", SignalType::CV, false},
            {"Speed", SignalType::CV, false},
            {"Gain", SignalType::CV, false},
            {"pathData", SignalType::Data, false},
            {"L", SignalType::Audio, true},
            {"R", SignalType::Audio, true},
            {"Position", SignalType::CV, true},
            {"Playing", SignalType::CV, true},
            {"Done", SignalType::CV, true},
        };
        return kPorts;
    }

    std::span<const core::ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr core::ParameterDescriptor kParams[] = {
            {"start", "Start", 0.0f, 600.0f, 0.0f, 1.0f, "s", "", 0.0f},
            {"loopStart", "Loop Start", 0.0f, 600.0f, 0.0f, 1.0f, "s", "", 0.0f},
            {"loopEnd", "Loop End", 0.0f, 600.0f, 0.0f, 1.0f, "s", "", 0.0f},
            {"loop", "Loop", 0.0f, 1.0f, 0.0f, 1.0f, "", "Off|On", 1.0f},
            {"syncTransport", "Sync to Transport", 0.0f, 1.0f, 0.0f, 1.0f, "", "Off|On", 1.0f},
            {"quality", "Quality", 0.0f, 1.0f, 0.0f, 1.0f, "", "Linear|High", 1.0f},
            {"speed", "Speed", 0.125f, 4.0f, 1.0f, 1.0f, "x", "", 0.0f},
            {"gain", "Gain", 0.0f, 2.0f, 1.0f, 1.0f, "", "", 0.0f},
            {"seek", "Seek", 0.0f, 1.0f, 0.0f, 1.0f, "", "", 0.0f},
            {"play", "Play", 0.0f, 1.0f, 0.0f, 1.0f, "", "Stop|Play", 1.0f},
        };
        return kParams;
    }

    void prepare(double sampleRate, size_t) override
    {
        hostSampleRate_.store(std::clamp(sampleRate, 8000.0, 384000.0), std::memory_order_relaxed);
    }

    void reset() noexcept override
    {
        playing_ = false;
        done_ = false;
        prevPlayCv_ = false;
        prevStopCv_ = false;
        prevTransport_ = false;
        prevPlayParam_ = (playParam_.load(std::memory_order_relaxed) >= 0.5f);
        cursor_ = 0.0;
        xfadePos_ = 0;
        xfadeTotal_ = 0;
        fadeEnv_ = 0.0f;
        fadingOut_ = false;
        posNorm_.store(0.0f, std::memory_order_relaxed);
        playingState_.store(false, std::memory_order_relaxed);
        doneState_.store(false, std::memory_order_relaxed);
    }

    void setParameter(uint32_t idx, float value) noexcept override
    {
        switch (idx) {
        case 0: startSec_.store(std::clamp(value, 0.0f, 600.0f), std::memory_order_relaxed); break;
        case 1: loopStartSec_.store(std::clamp(value, 0.0f, 600.0f), std::memory_order_relaxed); break;
        case 2: loopEndSec_.store(std::clamp(value, 0.0f, 600.0f), std::memory_order_relaxed); break;
        case 3: loop_.store(value >= 0.5f, std::memory_order_relaxed); break;
        case 4: syncTransport_.store(value >= 0.5f, std::memory_order_relaxed); break;
        case 5: highQuality_.store(value >= 0.5f, std::memory_order_relaxed); break;
        case 6: speedParam_.store(std::clamp(value, 0.125f, 4.0f), std::memory_order_relaxed); break;
        case 7: gainParam_.store(std::clamp(value, 0.0f, 2.0f), std::memory_order_relaxed); break;
        case 8: {
            const float norm = std::clamp(value, 0.0f, 1.0f);
            seekParam_.store(norm, std::memory_order_relaxed);
            pendingSeekNorm_.store(norm, std::memory_order_relaxed);
            seekPendingSeq_.fetch_add(1u, std::memory_order_release);
            break;
        }
        case 9: playParam_.store(std::clamp(value, 0.0f, 1.0f), std::memory_order_relaxed); break;
        default: break;
        }
    }

    bool setProgramSource(std::string_view source, std::string* errOut = nullptr) override
    {
        const std::string srcStr(source);
        uint64_t gen = 0;
        {
            std::lock_guard<std::mutex> lock(sourceMutex_);
            if (srcStr == sourcePath_ && loadState_.load(std::memory_order_acquire) == static_cast<int>(LoadState::Loaded))
                return true;
            sourcePath_ = srcStr;
            gen = ++loadGeneration_;
        }

        if (srcStr.empty()) {
            publishClip(nullptr);
            setStatus(LoadState::Empty, {});
            return true;
        }

        const bool isEmbedded = (srcStr.rfind("embedded://", 0) == 0);
        std::string resolvedPath = srcStr;
        if (!isEmbedded) {
            std::vector<std::string> roots;
            {
                std::lock_guard<std::mutex> lock(sourceMutex_);
                roots = allowedRoots_;
            }
            std::string sbErr;
            if (!core::dsp::PathSandbox::validatePath(srcStr, resolvedPath, sbErr, roots)) {
                publishClip(nullptr);
                setStatus(LoadState::MissingFile, sbErr.empty() ? "Access denied" : sbErr);
                if (errOut)
                    *errOut = sbErr;
                return true;
            }
            std::error_code ec;
            if (!std::filesystem::exists(core::dsp::utf8ToPath(resolvedPath), ec) || ec) {
                // 7.94: keep last path for Locate, emit clear status, output silence.
                publishClip(nullptr);
                setStatus(LoadState::MissingFile, "Missing File");
                if (errOut)
                    *errOut = "Missing File";
                return true;
            }
        }

        startWorker();
        {
            std::lock_guard<std::mutex> lock(workerMutex_);
            queuedPath_ = std::move(resolvedPath);
            queuedGen_ = gen;
            hasQueuedJob_ = true;
            loadState_.store(static_cast<int>(LoadState::Loading), std::memory_order_release);
        }
        workerCv_.notify_one();
        return true;
    }

    [[nodiscard]] std::string_view getProgramSource() const noexcept override
    {
        std::lock_guard<std::mutex> lock(sourceMutex_);
        cachedSourceView_ = sourcePath_;
        return cachedSourceView_;
    }

    // Message-thread UI triggers (7.99)
    void triggerPlayFromUi() noexcept { uiPlaySeq_.fetch_add(1u, std::memory_order_release); }
    void triggerStopFromUi() noexcept { uiStopSeq_.fetch_add(1u, std::memory_order_release); }
    void triggerSeekFromUi(float norm) noexcept
    {
        pendingSeekNorm_.store(std::clamp(norm, 0.0f, 1.0f), std::memory_order_relaxed);
        seekPendingSeq_.fetch_add(1u, std::memory_order_release);
    }

    // Telemetry / Test / UI accessors
    [[nodiscard]] LoadState loadState() const noexcept
    {
        return static_cast<LoadState>(loadState_.load(std::memory_order_acquire));
    }
    [[nodiscard]] std::string statusMessage() const
    {
        std::lock_guard<std::mutex> lock(statusMutex_);
        return statusMessage_;
    }
    [[nodiscard]] std::string sourceFileName() const
    {
        std::lock_guard<std::mutex> lock(sourceMutex_);
        if (sourcePath_.empty())
            return {};
        if (sourcePath_.rfind("embedded://", 0) == 0) {
            const auto pos = sourcePath_.find_last_of('/');
            return (pos != std::string::npos) ? sourcePath_.substr(pos + 1) : sourcePath_;
        }
        return core::dsp::pathToUtf8(core::dsp::utf8ToPath(sourcePath_).filename());
    }
    [[nodiscard]] double clipDurationSeconds() const noexcept
    {
        return clipDurationSec_.load(std::memory_order_relaxed);
    }
    [[nodiscard]] uint32_t clipSampleRate() const noexcept
    {
        return clipSampleRate_.load(std::memory_order_relaxed);
    }
    [[nodiscard]] size_t clipFrames() const noexcept
    {
        return clipFrames_.load(std::memory_order_relaxed);
    }
    [[nodiscard]] const core::dsp::DecodedAudioClip* activeClipPointerForTest() const noexcept
    {
        return activeClipPtr_.load(std::memory_order_acquire);
    }
    [[nodiscard]] float currentPositionNormalized() const noexcept { return posNorm_.load(std::memory_order_relaxed); }
    [[nodiscard]] bool isPlaying() const noexcept { return playingState_.load(std::memory_order_relaxed); }
    [[nodiscard]] bool isDone() const noexcept { return doneState_.load(std::memory_order_relaxed); }

    bool waitForPendingWork(int timeoutMs = 2000) override { return waitForLoad(timeoutMs); }
    void setAllowedSandboxRoots(std::vector<std::string> roots) override
    {
        std::lock_guard<std::mutex> lock(sourceMutex_);
        allowedRoots_ = std::move(roots);
    }

    bool waitForLoad(int timeoutMs = 4000) const
    {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
        while (loadState() == LoadState::Loading) {
            if (std::chrono::steady_clock::now() > deadline)
                return false;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return true;
    }

    size_t readWaveformThumb(std::span<float> dst) const noexcept override
    {
        if (dst.empty())
            return 0;
        std::lock_guard<std::mutex> lock(clipLifetimeMutex_);
        const auto* clip = ownedClip_.get();
        if (clip == nullptr || !clip->valid)
            return 0;
        const size_t n = std::min(dst.size(), clip->waveformThumb.size());
        std::copy_n(clip->waveformThumb.data(), n, dst.data());
        return n;
    }

    bool readVisualTelemetry(core::NodeVisualTelemetry& out) const noexcept override
    {
        out.phase = posNorm_.load(std::memory_order_relaxed);
        out.stage = playingState_.load(std::memory_order_relaxed) ? 1 : 0;
        out.primaryValue = lastBlockPeak_.load(std::memory_order_relaxed);
        out.secondaryValue = static_cast<float>(clipDurationSec_.load(std::memory_order_relaxed));
        return true;
    }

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
        auto* outL = outputs[0].audioOrCv.data();
        auto* outR = outputs[1].audioOrCv.data();
        auto* outPos = outputs[2].audioOrCv.data();
        auto* outPlaying = outputs[3].audioOrCv.data();
        auto* outDone = outputs[4].audioOrCv.data();

        const auto* clip = activeClipPtr_.load(std::memory_order_acquire);
        if (clip == nullptr || !clip->valid || clip->numFrames() < 2) {
            std::fill_n(outL, n, 0.0f);
            std::fill_n(outR, n, 0.0f);
            std::fill_n(outPos, n, 0.0f);
            std::fill_n(outPlaying, n, 0.0f);
            std::fill_n(outDone, n, 0.0f);
            lastBlockPeak_.store(0.0f, std::memory_order_relaxed);
            playingState_.store(false, std::memory_order_relaxed);
            doneState_.store(false, std::memory_order_relaxed);
            posNorm_.store(0.0f, std::memory_order_relaxed);
            return;
        }

        const size_t totalFrames = clip->numFrames();
        const double clipSr = static_cast<double>(clip->sampleRate);
        const double hostSr = std::max(8000.0, ctx.sampleRate > 0.0 ? ctx.sampleRate : hostSampleRate_.load(std::memory_order_relaxed));
        const float startS = startSec_.load(std::memory_order_relaxed);
        const float loopStartS = loopStartSec_.load(std::memory_order_relaxed);
        const float loopEndS = loopEndSec_.load(std::memory_order_relaxed);
        const bool loopOn = loop_.load(std::memory_order_relaxed);
        const bool syncOn = syncTransport_.load(std::memory_order_relaxed);
        const bool cubic = highQuality_.load(std::memory_order_relaxed);
        const float speedP = speedParam_.load(std::memory_order_relaxed);
        const float gainP = gainParam_.load(std::memory_order_relaxed);
        const bool playP = (playParam_.load(std::memory_order_relaxed) >= 0.5f);

        const double loopMinF = std::clamp(static_cast<double>(loopStartS) * clipSr, 0.0, static_cast<double>(totalFrames - 1));
        const double loopMaxF = (loopEndS > loopStartS + 1.0e-4f)
            ? std::clamp(static_cast<double>(loopEndS) * clipSr, loopMinF + 2.0, static_cast<double>(totalFrames))
            : static_cast<double>(totalFrames);
        const double loopSpan = std::max(2.0, loopMaxF - loopMinF);
        const double startF = std::clamp(static_cast<double>(startS) * clipSr, 0.0, static_cast<double>(totalFrames - 1));

        const int fadeLen = std::clamp(static_cast<int>(std::round(hostSr * 0.010)), 240, 960);
        const float rampStep = 1.0f / std::max(64.0f, static_cast<float>(hostSr * 0.005));

        auto beginCrossfadeFrom = [&](double prevCursor, double prevStep, double nextCursor) noexcept {
            if (xfadePos_ >= xfadeTotal_ && (playing_ || fadingOut_)) {
                xfadeCursor_ = prevCursor;
                xfadeStep_ = prevStep;
                xfadePos_ = 0;
                xfadeTotal_ = fadeLen;
            }
            cursor_ = nextCursor;
        };

        // Check Play / Stop / Seek edge events (CV, Parameter, or UI buttons)
        const bool playCv = inputs[0].audioOrCv[0] > 0.5f;
        const bool stopCv = inputs[1].audioOrCv[0] > 0.5f;
        const bool wantUiPlay = (uiPlaySeq_.load(std::memory_order_acquire) != lastUiPlaySeq_);
        const bool wantUiStop = (uiStopSeq_.load(std::memory_order_acquire) != lastUiStopSeq_);
        lastUiPlaySeq_ = uiPlaySeq_.load(std::memory_order_acquire);
        lastUiStopSeq_ = uiStopSeq_.load(std::memory_order_acquire);

        const bool playParamRose = (playP && !prevPlayParam_);
        const bool playParamFell = (!playP && prevPlayParam_);
        prevPlayParam_ = playP;

        if ((stopCv && !prevStopCv_) || wantUiStop || playParamFell) {
            if (playing_) {
                playing_ = false;
                fadingOut_ = true;
            }
        }
        prevStopCv_ = stopCv;

        if ((playCv && !prevPlayCv_) || wantUiPlay || playParamRose) {
            if (playing_)
                beginCrossfadeFrom(cursor_, lastStep_, startF);
            else
                cursor_ = startF;
            playing_ = true;
            fadingOut_ = false;
            done_ = false;
        }
        prevPlayCv_ = playCv;

        // Parameter/UI seek request
        const uint32_t seekSeq = seekPendingSeq_.load(std::memory_order_acquire);
        if (seekSeq != lastSeekSeq_) {
            lastSeekSeq_ = seekSeq;
            const double targetF = static_cast<double>(pendingSeekNorm_.load(std::memory_order_relaxed))
                                 * static_cast<double>(totalFrames - 1);
            beginCrossfadeFrom(cursor_, lastStep_, targetF);
            done_ = false;
        }

        // Transport Sync handling (7.92)
        if (syncOn) {
            if (ctx.isPlaying && !prevTransport_) {
                playing_ = true;
                fadingOut_ = false;
                done_ = false;
            } else if (!ctx.isPlaying && prevTransport_) {
                playing_ = false;
                fadingOut_ = true;
            }
            prevTransport_ = ctx.isPlaying;
        } else {
            prevTransport_ = ctx.isPlaying;
        }

        float blockPeak = 0.0f;
        const double invTotal = 1.0 / static_cast<double>(std::max<size_t>(1, totalFrames - 1));

        for (size_t i = 0; i < n; ++i) {
            const float seekCv = std::clamp(inputs[2].audioOrCv[i], 0.0f, 1.0f);
            if (std::abs(seekCv - lastSeekCv_) > 0.005f) {
                lastSeekCv_ = seekCv;
                const double targetF = static_cast<double>(seekCv) * static_cast<double>(totalFrames - 1);
                beginCrossfadeFrom(cursor_, lastStep_, targetF);
                done_ = false;
            }

            const float speedCv = inputs[3].audioOrCv[i];
            const float effSpeed = std::clamp(
                (std::abs(speedCv) > 1.0e-5f) ? (speedP + speedCv) : speedP,
                0.05f, 8.0f);

            const float gainCv = inputs[4].audioOrCv[i];
            const float effGain = std::clamp(
                gainP * ((std::abs(gainCv) > 1.0e-5f) ? std::max(0.0f, gainCv) : 1.0f),
                0.0f, 4.0f);

            double step = (clipSr / hostSr) * static_cast<double>(effSpeed);
            if (syncOn && ctx.isPlaying) {
                // 120 BPM beat base: tempo changes modulate advance rate without cumulative drift.
                const double ppqAtSample = ctx.ppqPosition
                    + (static_cast<double>(i) / hostSr) * (std::max(20.0, ctx.bpm) / 60.0);
                double musicalF = (ppqAtSample * 0.5) * static_cast<double>(effSpeed) * clipSr;
                if (loopOn) {
                    if (musicalF >= loopMaxF || musicalF < loopMinF)
                        musicalF = loopMinF + std::fmod(std::max(0.0, musicalF - loopMinF), loopSpan);
                } else {
                    if (musicalF >= static_cast<double>(totalFrames - 1)) {
                        musicalF = static_cast<double>(totalFrames - 1);
                        if (playing_) {
                            playing_ = false;
                            fadingOut_ = true;
                            done_ = true;
                        }
                    }
                }
                if (playing_ && std::abs(musicalF - cursor_) > std::max(8.0, step * 4.0))
                    beginCrossfadeFrom(cursor_, lastStep_, musicalF);
                else
                    cursor_ = musicalF;
                step = (clipSr / hostSr) * (std::max(20.0, ctx.bpm) / 120.0) * static_cast<double>(effSpeed);
            } else if (playing_ && lastStep_ > 0.0 && std::abs(step - lastStep_) > lastStep_ * 0.25 && i == 0) {
                beginCrossfadeFrom(cursor_, lastStep_, cursor_);
            }
            lastStep_ = step;

            if (playing_) {
                fadeEnv_ = std::min(1.0f, fadeEnv_ + rampStep);
            } else if (fadingOut_) {
                fadeEnv_ = std::max(0.0f, fadeEnv_ - rampStep);
                if (fadeEnv_ <= 0.0f)
                    fadingOut_ = false;
            }

            float sL = 0.0f, sR = 0.0f;
            if (fadeEnv_ > 0.0f) {
                samplePair(*clip, cursor_, cubic, sL, sR);
                if (xfadePos_ < xfadeTotal_) {
                    float oldL = 0.0f, oldR = 0.0f;
                    samplePair(*clip, xfadeCursor_, cubic, oldL, oldR);
                    const float t = (static_cast<float>(xfadePos_) + 0.5f) / static_cast<float>(xfadeTotal_);
                    constexpr float kHalfPi = 1.5707963267948966f;
                    const float gOld = std::cos(t * kHalfPi);
                    const float gNew = std::sin(t * kHalfPi);
                    sL = oldL * gOld + sL * gNew;
                    sR = oldR * gOld + sR * gNew;
                    xfadeCursor_ += xfadeStep_;
                    ++xfadePos_;
                }
                const float amp = fadeEnv_ * effGain;
                sL *= amp;
                sR *= amp;

                if (!syncOn && (playing_ || fadingOut_)) {
                    cursor_ += step;
                    if (loopOn) {
                        if (cursor_ >= loopMaxF) {
                            const double prev = cursor_ - step;
                            const double wrapped = loopMinF + std::fmod(cursor_ - loopMinF, loopSpan);
                            if (xfadePos_ >= xfadeTotal_ && loopSpan > 8.0) {
                                xfadeCursor_ = prev;
                                xfadeStep_ = step;
                                xfadePos_ = 0;
                                xfadeTotal_ = std::clamp(fadeLen, 32, static_cast<int>(loopSpan * 0.25));
                            }
                            cursor_ = wrapped;
                        }
                    } else if (cursor_ >= static_cast<double>(totalFrames - 1)) {
                        cursor_ = static_cast<double>(totalFrames - 1);
                        if (playing_) {
                            playing_ = false;
                            fadingOut_ = true;
                            done_ = true;
                        }
                    }
                }
            }

            outL[i] = std::isfinite(sL) ? sL : 0.0f;
            outR[i] = std::isfinite(sR) ? sR : 0.0f;
            blockPeak = std::max(blockPeak, std::max(std::abs(outL[i]), std::abs(outR[i])));

            outPos[i] = static_cast<float>(std::clamp(cursor_ * invTotal, 0.0, 1.0));
            outPlaying[i] = playing_ ? 1.0f : 0.0f;
            outDone[i] = done_ ? 1.0f : 0.0f;
        }

        lastBlockPeak_.store(blockPeak, std::memory_order_relaxed);
        posNorm_.store(static_cast<float>(std::clamp(cursor_ * invTotal, 0.0, 1.0)), std::memory_order_relaxed);
        playingState_.store(playing_, std::memory_order_relaxed);
        doneState_.store(done_, std::memory_order_relaxed);
    }

private:
    static void samplePair(const core::dsp::DecodedAudioClip& clip, double pos, bool cubic,
                           float& outL, float& outR) noexcept
    {
        const size_t n = clip.numFrames();
        const double clamped = std::clamp(pos, 0.0, static_cast<double>(n - 1));
        const size_t i1 = static_cast<size_t>(clamped);
        const float frac = static_cast<float>(clamped - static_cast<double>(i1));
        const size_t i2 = std::min(i1 + 1u, n - 1u);

        if (!cubic) {
            outL = clip.left[i1] + frac * (clip.left[i2] - clip.left[i1]);
            outR = clip.right[i1] + frac * (clip.right[i2] - clip.right[i1]);
            return;
        }
        const size_t i0 = (i1 > 0u) ? (i1 - 1u) : 0u;
        const size_t i3 = std::min(i1 + 2u, n - 1u);
        auto catmull = [frac](float y0, float y1, float y2, float y3) noexcept -> float {
            const float a0 = -0.5f * y0 + 1.5f * y1 - 1.5f * y2 + 0.5f * y3;
            const float a1 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3;
            const float a2 = -0.5f * y0 + 0.5f * y2;
            return ((a0 * frac + a1) * frac + a2) * frac + y1;
        };
        outL = catmull(clip.left[i0], clip.left[i1], clip.left[i2], clip.left[i3]);
        outR = catmull(clip.right[i0], clip.right[i1], clip.right[i2], clip.right[i3]);
    }

    void setStatus(LoadState st, std::string msg)
    {
        {
            std::lock_guard<std::mutex> lock(statusMutex_);
            statusMessage_ = std::move(msg);
        }
        loadState_.store(static_cast<int>(st), std::memory_order_release);
    }

    void publishClip(std::shared_ptr<const core::dsp::DecodedAudioClip> next)
    {
        std::lock_guard<std::mutex> lock(clipLifetimeMutex_);
        if (ownedClip_)
            retiredClips_.push_back({0u, std::move(ownedClip_), false});
        ownedClip_ = std::move(next);
        activeClipPtr_.store(ownedClip_.get(), std::memory_order_seq_cst);
        clipDurationSec_.store(ownedClip_ ? ownedClip_->durationSeconds() : 0.0, std::memory_order_relaxed);
        clipSampleRate_.store(ownedClip_ ? ownedClip_->sampleRate : 0u, std::memory_order_relaxed);
        clipFrames_.store(ownedClip_ ? ownedClip_->numFrames() : 0u, std::memory_order_relaxed);

        const uint64_t nowEpoch = audioEpoch_.load(std::memory_order_seq_cst);
        for (auto& r : retiredClips_) {
            if (!r.epochAssigned) {
                r.epoch = nowEpoch;
                r.epochAssigned = true;
            }
        }
        const bool audioIdle = (nowEpoch & 1u) == 0u;
        while (!retiredClips_.empty()) {
            const auto& front = retiredClips_.front();
            if ((audioIdle && nowEpoch >= front.epoch) || ((nowEpoch >> 1) > (front.epoch >> 1)))
                retiredClips_.pop_front();
            else
                break;
        }
    }

    void startWorker()
    {
        std::lock_guard<std::mutex> lock(workerMutex_);
        if (worker_.joinable())
            return;
        quitWorker_ = false;
        worker_ = std::thread([this]() { try { workerLoop(); } catch (...) {} });
    }

    void shutdownWorker()
    {
        {
            std::lock_guard<std::mutex> lock(workerMutex_);
            if (!worker_.joinable())
                return;
            quitWorker_ = true;
            hasQueuedJob_ = false;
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
                workerCv_.wait(lock, [this]() { return quitWorker_ || hasQueuedJob_; });
                if (quitWorker_)
                    return;
                path = std::move(queuedPath_);
                jobGen = queuedGen_;
                hasQueuedJob_ = false;
            }

            std::string err;
            auto clip = core::dsp::AudioClipCache::loadOrGet(path, err);
            {
                std::lock_guard<std::mutex> lock(sourceMutex_);
                if (jobGen != loadGeneration_)
                    continue;
            }
            if (!clip || !clip->valid) {
                publishClip(nullptr);
                const bool isMissing = (err == "Missing File");
                setStatus(isMissing ? LoadState::MissingFile : LoadState::UnsupportedFormat,
                          err.empty() ? "Unsupported audio format" : err);
            } else {
                publishClip(std::move(clip));
                setStatus(LoadState::Loaded, "Loaded");
            }
        }
    }

    // Audio-thread playback state
    double cursor_ = 0.0;
    double xfadeCursor_ = 0.0;
    double xfadeStep_ = 1.0;
    double lastStep_ = 1.0;
    int xfadePos_ = 0;
    int xfadeTotal_ = 0;
    float fadeEnv_ = 0.0f;
    float lastSeekCv_ = 0.0f;
    uint32_t lastSeekSeq_ = 0;
    uint32_t lastUiPlaySeq_ = 0;
    uint32_t lastUiStopSeq_ = 0;
    bool playing_ = false;
    bool fadingOut_ = false;
    bool done_ = false;
    bool prevPlayCv_ = false;
    bool prevStopCv_ = false;
    bool prevTransport_ = false;
    bool prevPlayParam_ = false;

    // Atomic parameters & lock-free telemetry
    std::atomic<double> hostSampleRate_{48000.0};
    std::atomic<float> startSec_{0.0f};
    std::atomic<float> loopStartSec_{0.0f};
    std::atomic<float> loopEndSec_{0.0f};
    std::atomic<bool> loop_{false};
    std::atomic<bool> syncTransport_{false};
    std::atomic<bool> highQuality_{false};
    std::atomic<float> speedParam_{1.0f};
    std::atomic<float> gainParam_{1.0f};
    std::atomic<float> seekParam_{0.0f};
    std::atomic<float> playParam_{0.0f};
    std::atomic<float> pendingSeekNorm_{0.0f};
    std::atomic<uint32_t> seekPendingSeq_{0};
    std::atomic<uint32_t> uiPlaySeq_{0};
    std::atomic<uint32_t> uiStopSeq_{0};

    std::atomic<const core::dsp::DecodedAudioClip*> activeClipPtr_{nullptr};
    std::atomic<uint64_t> audioEpoch_{0};
    std::atomic<int> loadState_{static_cast<int>(LoadState::Empty)};
    std::atomic<double> clipDurationSec_{0.0};
    std::atomic<uint32_t> clipSampleRate_{0};
    std::atomic<size_t> clipFrames_{0};
    std::atomic<float> posNorm_{0.0f};
    std::atomic<float> lastBlockPeak_{0.0f};
    std::atomic<bool> playingState_{false};
    std::atomic<bool> doneState_{false};

    mutable std::mutex sourceMutex_;
    std::string sourcePath_;
    mutable std::string cachedSourceView_;
    std::vector<std::string> allowedRoots_;
    uint64_t loadGeneration_ = 0;

    mutable std::mutex statusMutex_;
    std::string statusMessage_;

    struct RetiredClip {
        uint64_t epoch = 0;
        std::shared_ptr<const core::dsp::DecodedAudioClip> clip;
        bool epochAssigned = false;
    };
    mutable std::mutex clipLifetimeMutex_;
    std::shared_ptr<const core::dsp::DecodedAudioClip> ownedClip_;
    std::deque<RetiredClip> retiredClips_;

    std::mutex workerMutex_;
    std::condition_variable workerCv_;
    std::thread worker_;
    std::string queuedPath_;
    uint64_t queuedGen_ = 0;
    bool hasQueuedJob_ = false;
    bool quitWorker_ = false;
};

} // namespace plugit::nodes
