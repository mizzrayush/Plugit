#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/SelectiveNodes.h"
#include "plugit/core/dsp/AudioFileDecoder.h"
#include "plugit/core/dsp/DelayLine.h"
#include "plugit/core/dsp/DspMath.h"
#include "plugit/core/dsp/PathSandbox.h"
#include "plugit/core/dsp/ScalaTuning.h"
#include "plugit/core/dsp/WavLoader.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <deque>
#include <fstream>
#include <memory>
#include <mutex>
#include <sstream>
#include <thread>
#include <vector>

namespace plugit::nodes {
namespace {

using namespace plugit::core;

// 104. osc.wavetable_user (RIFF WAV or Morphing Wavetable Oscillator with setProgramSource path support)
class UserWavetableOscNode final : public NodeProcessor {
public:
    static constexpr size_t kTableLen = 1024;
    static constexpr size_t kNumFrames = 8;

    struct WavetableSnapshot {
        std::array<float, kNumFrames * kTableLen> frames{};
    };

    const char* getTypeId() const noexcept override { return "osc.wavetable_user"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"pitchCv", SignalType::CV, false}, {"morphCv", SignalType::CV, false},
            {"out", SignalType::Audio, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"freqHz", "Freq", 20.0f, 8000.0f, 220.0f, 0.35f, "Hz"},
            {"morph", "Morph", 0.0f, 1.0f, 0.25f, 1.0f, ""},
            {"fold", "Wavefold", 0.0f, 1.0f, 0.0f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double sr, size_t) override
    {
        sr_ = std::max(8000.0, sr);
        phase_ = 0.0;
        if (activeSnap_.load(std::memory_order_acquire) == nullptr) {
            auto next = std::make_shared<WavetableSnapshot>();
            for (size_t f = 0; f < kNumFrames; ++f) {
                const double harmCount = 1.0 + static_cast<double>(f) * 3.0;
                for (size_t i = 0; i < kTableLen; ++i) {
                    const double ph = static_cast<double>(i) / static_cast<double>(kTableLen);
                    double sum = 0.0;
                    const int maxH = static_cast<int>(harmCount);
                    for (int h = 1; h <= maxH; ++h)
                        sum += std::sin(dsp::kTwoPi * ph * static_cast<double>(h)) / static_cast<double>(h);
                    next->frames[f * kTableLen + i] = static_cast<float>(sum * 0.65);
                }
            }
            publishSnap(std::move(next));
        }
    }
    void reset() noexcept override { phase_ = 0.0; }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) freq_.store(std::clamp(v, 20.0f, 8000.0f), std::memory_order_relaxed);
        if (idx == 1) {
            morph_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
            rebuildThumb();
        }
        if (idx == 2) fold_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
    }
    void setAllowedSandboxRoots(std::vector<std::string> roots) override
    {
        std::lock_guard<std::mutex> lock(pathMutex_);
        allowedRoots_ = std::move(roots);
    }
    bool setProgramSource(std::string_view wavPath, std::string* errOut = nullptr) override
    {
        std::string resolved;
        std::vector<std::string> roots;
        {
            std::lock_guard<std::mutex> lock(pathMutex_);
            roots = allowedRoots_;
        }
        std::string sbErr;
        if (!dsp::PathSandbox::validatePath(wavPath, resolved, sbErr, roots)) {
            if (errOut) *errOut = sbErr;
            return false;
        }
        std::string decErr;
        auto clip = dsp::AudioClipCache::loadOrGet(resolved, decErr);
        if (!clip || !clip->valid || clip->left.size() < 64) {
            if (errOut) *errOut = decErr.empty() ? "Invalid wavetable audio file" : decErr;
            return false;
        }
        {
            std::lock_guard<std::mutex> lock(pathMutex_);
            sourcePath_ = std::string(wavPath);
        }
        auto next = std::make_shared<WavetableSnapshot>();
        for (size_t f = 0; f < kNumFrames; ++f) {
            const size_t srcStart = (f * clip->left.size()) / kNumFrames;
            for (size_t i = 0; i < kTableLen; ++i) {
                const size_t sIdx = (srcStart + i) % clip->left.size();
                next->frames[f * kTableLen + i] = clip->left[sIdx];
            }
        }
        publishSnap(std::move(next));
        return true;
    }
    std::string_view getProgramSource() const noexcept override
    {
        std::lock_guard<std::mutex> lock(pathMutex_);
        cachedPathView_ = sourcePath_;
        return cachedPathView_;
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const uint64_t enterEpoch = audioEpoch_.fetch_add(1u, std::memory_order_seq_cst);
        struct EpochGuard {
            std::atomic<uint64_t>& e;
            uint64_t base;
            ~EpochGuard() { e.store(base + 2u, std::memory_order_release); }
        } guard{audioEpoch_, enterEpoch};

        const float baseHz = freq_.load(std::memory_order_relaxed);
        const float mBase = morph_.load(std::memory_order_relaxed);
        const float fld = fold_.load(std::memory_order_relaxed);
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        const auto* snap = activeSnap_.load(std::memory_order_acquire);
        if (!snap) {
            std::fill_n(outputs[0].audioOrCv.data(), n, 0.0f);
            return;
        }

        float peak = 0.0f;
        for (size_t i = 0; i < n; ++i) {
            const double hz = dsp::pitchCvToHz(baseHz, inputs[0].audioOrCv[i]);
            const double morph = std::clamp<double>(mBase + inputs[1].audioOrCv[i] * 0.5, 0.0, 0.9999) * static_cast<double>(kNumFrames - 1);
            const size_t f0 = static_cast<size_t>(morph);
            const size_t f1 = std::min<size_t>(kNumFrames - 1, f0 + 1);
            const float fFrac = static_cast<float>(morph - static_cast<double>(f0));

            const double pos = phase_ * static_cast<double>(kTableLen);
            const size_t i0 = static_cast<size_t>(pos) % kTableLen;
            const size_t i1 = (i0 + 1) % kTableLen;
            const float sFrac = static_cast<float>(pos - std::floor(pos));

            const float a = snap->frames[f0 * kTableLen + i0] * (1.0f - sFrac) + snap->frames[f0 * kTableLen + i1] * sFrac;
            const float b = snap->frames[f1 * kTableLen + i0] * (1.0f - sFrac) + snap->frames[f1 * kTableLen + i1] * sFrac;
            float y = a * (1.0f - fFrac) + b * fFrac;
            if (fld > 0.01f) y = std::sin(y * (1.0f + fld * 4.0f));
            outputs[0].audioOrCv[i] = y;
            peak = std::max(peak, std::abs(y));

            phase_ += hz / sr_;
            if (phase_ >= 1.0) phase_ -= std::floor(phase_);
        }
        lastPhase_.store(static_cast<float>(phase_), std::memory_order_relaxed);
        lastPeak_.store(peak, std::memory_order_relaxed);
    }
    bool readVisualTelemetry(NodeVisualTelemetry& out) const noexcept override
    {
        out.primaryValue = lastPeak_.load(std::memory_order_relaxed);
        out.secondaryValue = morph_.load(std::memory_order_relaxed);
        out.phase = lastPhase_.load(std::memory_order_relaxed);
        return true;
    }
    size_t readWaveformThumb(std::span<float> dst) const noexcept override
    {
        const size_t n = std::min(dst.size(), thumb_.size());
        for (size_t i = 0; i < n; ++i)
            dst[i] = thumb_[i].load(std::memory_order_relaxed);
        return n;
    }
private:
    void publishSnap(std::shared_ptr<const WavetableSnapshot> next)
    {
        std::lock_guard<std::mutex> lock(snapLifetimeMutex_);
        if (ownedSnap_)
            retiredSnaps_.push_back({0u, std::move(ownedSnap_), false});
        ownedSnap_ = std::move(next);
        activeSnap_.store(ownedSnap_.get(), std::memory_order_seq_cst);
        const uint64_t nowEpoch = audioEpoch_.load(std::memory_order_seq_cst);
        for (auto& r : retiredSnaps_) {
            if (!r.epochAssigned) {
                r.epoch = nowEpoch;
                r.epochAssigned = true;
            }
        }
        const bool idle = (nowEpoch & 1u) == 0u;
        while (!retiredSnaps_.empty()) {
            const auto& front = retiredSnaps_.front();
            if ((idle && nowEpoch >= front.epoch) || ((nowEpoch >> 1) > (front.epoch >> 1)))
                retiredSnaps_.pop_front();
            else
                break;
        }
        rebuildThumbLocked();
    }
    void rebuildThumb() noexcept
    {
        std::lock_guard<std::mutex> lock(snapLifetimeMutex_);
        rebuildThumbLocked();
    }
    void rebuildThumbLocked() noexcept
    {
        if (!ownedSnap_) return;
        const size_t frameIdx = std::min<size_t>(kNumFrames - 1, static_cast<size_t>(morph_.load(std::memory_order_relaxed) * static_cast<float>(kNumFrames - 1)));
        for (size_t i = 0; i < thumb_.size(); ++i) {
            const size_t src = (i * kTableLen) / thumb_.size();
            thumb_[i].store(ownedSnap_->frames[frameIdx * kTableLen + src], std::memory_order_relaxed);
        }
    }
    double sr_ = 48000.0, phase_ = 0.0;
    std::atomic<const WavetableSnapshot*> activeSnap_{nullptr};
    std::atomic<uint64_t> audioEpoch_{0};
    struct RetiredSnap { uint64_t epoch = 0; std::shared_ptr<const WavetableSnapshot> snap; bool epochAssigned = false; };
    mutable std::mutex snapLifetimeMutex_;
    std::shared_ptr<const WavetableSnapshot> ownedSnap_;
    std::deque<RetiredSnap> retiredSnaps_;
    mutable std::mutex pathMutex_;
    std::string sourcePath_;
    mutable std::string cachedPathView_;
    std::vector<std::string> allowedRoots_;
    std::array<std::atomic<float>, 48> thumb_{};
    std::atomic<float> freq_{220.0f}, morph_{0.25f}, fold_{0.0f};
    std::atomic<float> lastPhase_{0.0f}, lastPeak_{0.0f};
};

// 105. gen.sampler (One-shot / Looping Sample Zone Player with worker-thread swap + 10ms fade)
class SamplerNode final : public NodeProcessor {
public:
    SamplerNode() { startWorker(); }
    ~SamplerNode() override { shutdownWorker(); }

    const char* getTypeId() const noexcept override { return "gen.sampler"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"gateCv", SignalType::CV, false}, {"pitchCv", SignalType::CV, false},
            {"pathData", SignalType::Data, false},
            {"outL", SignalType::Audio, true}, {"outR", SignalType::Audio, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"start", "Start", 0.0f, 0.9f, 0.0f, 1.0f, ""},
            {"loop", "Loop", 0.0f, 1.0f, 0.0f, 1.0f, ""},
            {"reverse", "Reverse", 0.0f, 1.0f, 0.0f, 1.0f, ""},
            {"tuneSt", "Tune", -24.0f, 24.0f, 0.0f, 1.0f, "st"},
        };
        return kParams;
    }
    void prepare(double sr, size_t) override
    {
        sr_ = std::max(8000.0, sr);
        if (!defaultClip_ || defaultClip_->sampleRate != static_cast<uint32_t>(sr_)) {
            auto synth = std::make_shared<dsp::DecodedAudioClip>();
            const size_t len = static_cast<size_t>(sr_ * 0.6);
            synth->sampleRate = static_cast<uint32_t>(sr_);
            synth->numChannels = 2;
            synth->left.resize(len);
            synth->right.resize(len);
            for (size_t i = 0; i < len; ++i) {
                const double t = static_cast<double>(i) / sr_;
                const float env = static_cast<float>(std::exp(-t * 6.0));
                const float v = static_cast<float>(std::sin(dsp::kTwoPi * 261.625565 * t) * 0.7
                                                  + std::sin(dsp::kTwoPi * 523.251 * t) * 0.25) * env;
                synth->left[i] = v;
                synth->right[i] = v;
            }
            synth->valid = true;
            synth->buildWaveformThumb();
            defaultClip_ = std::move(synth);
        }
        if (activeClip_.load(std::memory_order_acquire) == nullptr)
            activeClip_.store(defaultClip_.get(), std::memory_order_release);
        reset();
    }
    void reset() noexcept override { playing_ = false; prevGate_ = false; cursor_ = 0.0; fadePos_ = fadeTotal_; }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) start_.store(std::clamp(v, 0.0f, 0.9f), std::memory_order_relaxed);
        if (idx == 1) loop_.store(v >= 0.5f ? 1 : 0, std::memory_order_relaxed);
        if (idx == 2) rev_.store(v >= 0.5f ? 1 : 0, std::memory_order_relaxed);
        if (idx == 3) tune_.store(std::clamp(v, -24.0f, 24.0f), std::memory_order_relaxed);
    }
    void setAllowedSandboxRoots(std::vector<std::string> roots) override
    {
        std::lock_guard<std::mutex> lock(pathMutex_);
        allowedRoots_ = std::move(roots);
    }
    bool waitForPendingWork(int timeoutMs = 2000) override
    {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
        while (!loadComplete_.load(std::memory_order_acquire)) {
            if (std::chrono::steady_clock::now() > deadline)
                return false;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return true;
    }
    bool setProgramSource(std::string_view wavPath, std::string* errOut = nullptr) override
    {
        std::string resolved;
        if (!wavPath.empty()) {
            std::vector<std::string> roots;
            {
                std::lock_guard<std::mutex> lock(pathMutex_);
                roots = allowedRoots_;
            }
            std::string sbErr;
            if (!dsp::PathSandbox::validatePath(wavPath, resolved, sbErr, roots)) {
                {
                    std::lock_guard<std::mutex> lock(pathMutex_);
                    sourcePath_ = std::string(wavPath);
                }
                loadState_.store(2, std::memory_order_release);
                loadComplete_.store(true, std::memory_order_release);
                if (errOut) *errOut = sbErr;
                return false;
            }
        }
        {
            std::lock_guard<std::mutex> lock(pathMutex_);
            sourcePath_ = std::string(wavPath);
        }
        if (wavPath.empty()) {
            publishClip(nullptr);
            loadState_.store(0, std::memory_order_release);
            loadComplete_.store(true, std::memory_order_release);
            return true;
        }
        const uint64_t nextGen = ++loadGen_;
        loadState_.store(3, std::memory_order_release);
        loadComplete_.store(false, std::memory_order_release);
        {
            std::lock_guard<std::mutex> lock(workerMutex_);
            queuedPath_ = resolved;
            queuedGen_ = nextGen;
            hasJob_ = true;
        }
        workerCv_.notify_one();
        return true;
    }
    std::string_view getProgramSource() const noexcept override
    {
        std::lock_guard<std::mutex> lock(pathMutex_);
        cachedPathView_ = sourcePath_;
        return cachedPathView_;
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const uint64_t enterEpoch = audioEpoch_.fetch_add(1u, std::memory_order_seq_cst);
        struct EpochGuard {
            std::atomic<uint64_t>& e;
            uint64_t base;
            ~EpochGuard() { e.store(base + 2u, std::memory_order_release); }
        } guard{audioEpoch_, enterEpoch};

        const auto* clip = activeClip_.load(std::memory_order_acquire);
        const auto* prevClip = fadingClip_.load(std::memory_order_acquire);
        const size_t len = (clip && clip->valid) ? clip->numFrames() : 0u;
        const size_t prevLen = (prevClip && prevClip->valid) ? prevClip->numFrames() : 0u;
        const float st = start_.load(std::memory_order_relaxed);
        const bool lp = loop_.load(std::memory_order_relaxed) != 0;
        const bool rv = rev_.load(std::memory_order_relaxed) != 0;
        const float tune = tune_.load(std::memory_order_relaxed);
        const double hostSr = std::max(8000.0, ctx.sampleRate > 0.0 ? ctx.sampleRate : sr_);
        const double clipSrRatio = (clip && clip->sampleRate > 0) ? (static_cast<double>(clip->sampleRate) / hostSr) : 1.0;
        const double prevSrRatio = (prevClip && prevClip->sampleRate > 0) ? (static_cast<double>(prevClip->sampleRate) / hostSr) : 1.0;
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);

        const uint32_t seq = swapSeq_.load(std::memory_order_acquire);
        if (seq != lastSwapSeq_) {
            lastSwapSeq_ = seq;
            prevPlaying_ = playing_;
            prevCursor_ = cursor_;
            fadeTotal_ = std::max<size_t>(128u, static_cast<size_t>(std::round(0.010 * hostSr)));
            fadePos_ = 0u;
            if (cursor_ >= static_cast<double>(len > 1 ? len - 1 : 0))
                cursor_ = 0.0;
        }

        for (size_t i = 0; i < n; ++i) {
            const bool gate = inputs[0].audioOrCv[i] > 0.5f;
            if (gate && !prevGate_ && len > 2) {
                playing_ = true;
                cursor_ = rv ? static_cast<double>(len - 2) : static_cast<double>(st) * static_cast<double>(len - 2);
                prevPlaying_ = false;
                fadePos_ = 0u;
                fadeTotal_ = std::max<size_t>(64u, static_cast<size_t>(std::round(0.005 * hostSr)));
            }
            prevGate_ = gate;

            float oL = 0.0f, oR = 0.0f;
            const double pitchRatio = std::pow(2.0, (static_cast<double>(tune) + inputs[1].audioOrCv[i] * 12.0) / 12.0);
            if (playing_ && len > 2) {
                const size_t idx0 = static_cast<size_t>(std::clamp(cursor_, 0.0, static_cast<double>(len - 2)));
                const float frac = static_cast<float>(cursor_ - static_cast<double>(idx0));
                oL = clip->left[idx0] * (1.0f - frac) + clip->left[idx0 + 1] * frac;
                oR = clip->right[idx0] * (1.0f - frac) + clip->right[idx0 + 1] * frac;
                if (fadePos_ < fadeTotal_) {
                    const float t = static_cast<float>(fadePos_) / static_cast<float>(std::max<size_t>(1, fadeTotal_));
                    constexpr float kHalfPi = 1.5707963267948966f;
                    const float gNew = prevPlaying_ ? std::sin(t * kHalfPi) : t;
                    oL *= gNew;
                    oR *= gNew;
                    if (prevPlaying_ && prevClip && prevLen > 2 && prevCursor_ >= 0.0 && prevCursor_ < static_cast<double>(prevLen - 1)) {
                        const size_t p0 = static_cast<size_t>(std::clamp(prevCursor_, 0.0, static_cast<double>(prevLen - 2)));
                        const float pFrac = static_cast<float>(prevCursor_ - static_cast<double>(p0));
                        const float pL = prevClip->left[p0] * (1.0f - pFrac) + prevClip->left[p0 + 1] * pFrac;
                        const float pR = prevClip->right[p0] * (1.0f - pFrac) + prevClip->right[p0 + 1] * pFrac;
                        const float gOld = std::cos(t * kHalfPi);
                        oL += pL * gOld;
                        oR += pR * gOld;
                        const double pStep = pitchRatio * prevSrRatio;
                        prevCursor_ += rv ? -pStep : pStep;
                    }
                    ++fadePos_;
                    if (fadePos_ >= fadeTotal_)
                        prevPlaying_ = false;
                }

                const double rate = pitchRatio * clipSrRatio;
                cursor_ += rv ? -rate : rate;
                if (cursor_ < 0.0 || cursor_ >= static_cast<double>(len - 1)) {
                    if (lp) cursor_ = rv ? static_cast<double>(len - 2) : 0.0;
                    else playing_ = false;
                }
            }
            outputs[0].audioOrCv[i] = dsp::sanitizeSample(oL);
            outputs[1].audioOrCv[i] = dsp::sanitizeSample(oR);
        }
        isPlayingAtom_.store(playing_ ? 1 : 0, std::memory_order_relaxed);
        lastPosNorm_.store(len > 2 ? static_cast<float>(cursor_ / static_cast<double>(len - 1)) : 0.0f, std::memory_order_relaxed);
    }
    bool readVisualTelemetry(NodeVisualTelemetry& out) const noexcept override
    {
        out.phase = lastPosNorm_.load(std::memory_order_relaxed);
        out.stage = isPlayingAtom_.load(std::memory_order_relaxed);
        out.secondaryValue = static_cast<float>(loadState_.load(std::memory_order_acquire));
        return true;
    }
    size_t readWaveformThumb(std::span<float> dst) const noexcept override
    {
        if (dst.empty()) return 0;
        std::lock_guard<std::mutex> lock(clipLifetimeMutex_);
        const auto* clip = ownedClip_ ? ownedClip_.get() : defaultClip_.get();
        if (!clip) return 0;
        const size_t n = std::min(dst.size(), clip->waveformThumb.size());
        std::copy_n(clip->waveformThumb.data(), n, dst.data());
        return n;
    }
private:
    void publishClip(std::shared_ptr<const dsp::DecodedAudioClip> next)
    {
        std::lock_guard<std::mutex> lock(clipLifetimeMutex_);
        if (ownedClip_) {
            if (fadingOwner_)
                retiredClips_.push_back({0u, std::move(fadingOwner_), false});
            fadingOwner_ = std::move(ownedClip_);
            fadingClip_.store(fadingOwner_.get(), std::memory_order_seq_cst);
        } else {
            fadingClip_.store(nullptr, std::memory_order_seq_cst);
        }
        ownedClip_ = std::move(next);
        const dsp::DecodedAudioClip* ptr = ownedClip_ ? ownedClip_.get() : defaultClip_.get();
        activeClip_.store(ptr, std::memory_order_seq_cst);
        swapSeq_.fetch_add(1u, std::memory_order_release);

        const uint64_t nowEpoch = audioEpoch_.load(std::memory_order_seq_cst);
        for (auto& r : retiredClips_) {
            if (!r.epochAssigned) {
                r.epoch = nowEpoch;
                r.epochAssigned = true;
            }
        }
        const bool idle = (nowEpoch & 1u) == 0u;
        while (!retiredClips_.empty()) {
            const auto& front = retiredClips_.front();
            if ((idle && nowEpoch >= front.epoch) || ((nowEpoch >> 1) > (front.epoch >> 1)))
                retiredClips_.pop_front();
            else
                break;
        }
    }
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
            std::string err;
            auto clip = dsp::AudioClipCache::loadOrGet(path, err);
            if (jobGen != loadGen_.load(std::memory_order_acquire))
                continue;
            if (!clip || !clip->valid || clip->left.empty()) {
                loadState_.store(2, std::memory_order_release);
                loadComplete_.store(true, std::memory_order_release);
                continue;
            }
            publishClip(std::move(clip));
            loadState_.store(1, std::memory_order_release);
            loadComplete_.store(true, std::memory_order_release);
        }
    }
    double sr_ = 48000.0, cursor_ = 0.0, prevCursor_ = 0.0;
    bool playing_ = false, prevPlaying_ = false, prevGate_ = false;
    std::shared_ptr<dsp::DecodedAudioClip> defaultClip_;
    std::atomic<const dsp::DecodedAudioClip*> activeClip_{nullptr};
    std::atomic<const dsp::DecodedAudioClip*> fadingClip_{nullptr};
    std::atomic<uint64_t> audioEpoch_{0};
    struct RetiredClip { uint64_t epoch = 0; std::shared_ptr<const dsp::DecodedAudioClip> clip; bool epochAssigned = false; };
    mutable std::mutex clipLifetimeMutex_;
    std::shared_ptr<const dsp::DecodedAudioClip> ownedClip_;
    std::shared_ptr<const dsp::DecodedAudioClip> fadingOwner_;
    std::deque<RetiredClip> retiredClips_;
    std::atomic<uint32_t> swapSeq_{0};
    uint32_t lastSwapSeq_ = 0;
    size_t fadePos_ = 0, fadeTotal_ = 0;
    mutable std::mutex pathMutex_;
    std::string sourcePath_;
    mutable std::string cachedPathView_;
    std::vector<std::string> allowedRoots_;
    std::atomic<float> start_{0.0f}, tune_{0.0f}, lastPosNorm_{0.0f};
    std::atomic<int> loop_{0}, rev_{0}, isPlayingAtom_{0}, loadState_{0};
    std::atomic<bool> loadComplete_{true};
    std::atomic<uint64_t> loadGen_{0};
    std::mutex workerMutex_;
    std::condition_variable workerCv_;
    std::thread worker_;
    bool quitWorker_ = false, hasJob_ = false;
    std::string queuedPath_;
    uint64_t queuedGen_ = 0;
};

// 106. math.scala_quantize
class ScalaQuantizeNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "math.scala_quantize"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"pitchCvIn", SignalType::CV, false}, {"pitchCvOut", SignalType::CV, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"scale", "Scale Preset", 0.0f, 5.0f, 0.0f, 1.0f, ""},
            {"root", "Root Note", 0.0f, 11.0f, 0.0f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double, size_t) override { (void)dsp::ScalaTuningTable::factoryScales(); rebuildThumb(); }
    void reset() noexcept override {}
    bool setProgramSource(std::string_view sclPath, std::string*) override
    {
        std::ifstream is{std::string(sclPath)};
        if (!is.is_open()) return false;
        std::ostringstream ss;
        ss << is.rdbuf();
        customTable_ = dsp::ScalaTuningTable::parseScl(ss.str());
        sourcePath_ = std::string(sclPath);
        hasCustom_.store(true, std::memory_order_release);
        rebuildThumb();
        return true;
    }
    std::string_view getProgramSource() const noexcept override { return sourcePath_; }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) {
            const int nextIdx = static_cast<int>(std::clamp(v, 0.0f, 5.0f));
            if (nextIdx != scaleIdx_.load(std::memory_order_relaxed)) {
                scaleIdx_.store(nextIdx, std::memory_order_relaxed);
                hasCustom_.store(false, std::memory_order_relaxed);
                rebuildThumb();
            }
        }
        if (idx == 1) rootNote_.store(static_cast<int>(std::clamp(v, 0.0f, 11.0f)), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const auto& scales = dsp::ScalaTuningTable::factoryScales();
        const auto& tbl = hasCustom_.load(std::memory_order_acquire)
            ? customTable_
            : scales[static_cast<size_t>(scaleIdx_.load(std::memory_order_relaxed))];
        const int root = 60 + rootNote_.load(std::memory_order_relaxed);
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        for (size_t i = 0; i < n; ++i) {
            outputs[0].audioOrCv[i] = static_cast<float>(tbl.quantizePitchCv(inputs[0].audioOrCv[i], root));
        }
        if (n > 0) lastOutPitch_.store(outputs[0].audioOrCv[n - 1], std::memory_order_relaxed);
    }
    bool readVisualTelemetry(NodeVisualTelemetry& out) const noexcept override
    {
        out.primaryValue = lastOutPitch_.load(std::memory_order_relaxed);
        out.stage = static_cast<int32_t>(stepCount_.load(std::memory_order_relaxed));
        return true;
    }
    size_t readWaveformThumb(std::span<float> dst) const noexcept override
    {
        const size_t cnt = std::min(dst.size(), stepCount_.load(std::memory_order_relaxed));
        for (size_t i = 0; i < cnt; ++i)
            dst[i] = stepFrac_[i].load(std::memory_order_relaxed);
        return cnt;
    }
private:
    void rebuildThumb() noexcept
    {
        const auto& scales = dsp::ScalaTuningTable::factoryScales();
        const auto& tbl = hasCustom_.load(std::memory_order_acquire)
            ? customTable_
            : scales[static_cast<size_t>(scaleIdx_.load(std::memory_order_relaxed))];
        const double period = std::max(1.0, tbl.periodSemitones);
        const size_t cnt = std::min(stepFrac_.size(), tbl.ratioSemitones.size());
        for (size_t i = 0; i < cnt; ++i)
            stepFrac_[i].store(static_cast<float>(std::clamp(tbl.ratioSemitones[i] / period, 0.0, 1.0)), std::memory_order_relaxed);
        stepCount_.store(cnt, std::memory_order_relaxed);
    }
    dsp::ScalaTuningTable customTable_{};
    std::string sourcePath_;
    std::atomic<bool> hasCustom_{false};
    std::atomic<int> scaleIdx_{0}, rootNote_{0};
    std::array<std::atomic<float>, 24> stepFrac_{};
    std::atomic<size_t> stepCount_{12};
    std::atomic<float> lastOutPitch_{0.0f};
};

// 107. midi.scala_tune
class MidiScalaTuneNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "midi.scala_tune"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"midiIn", SignalType::Midi, false},
            {"pitchCv", SignalType::CV, true}, {"gateCv", SignalType::CV, true}, {"velCv", SignalType::CV, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"scale", "Scala Preset", 0.0f, 5.0f, 1.0f, 1.0f, ""},
            {"rootMidi", "Root MIDI", 48.0f, 72.0f, 69.0f, 1.0f, ""},
            {"refHz", "A4 Hz", 415.0f, 466.0f, 440.0f, 1.0f, "Hz"},
        };
        return kParams;
    }
    void prepare(double, size_t) override { (void)dsp::ScalaTuningTable::factoryScales(); reset(); }
    void reset() noexcept override { curPitchCv_ = 0.0f; curVel_ = 0.0f; curGate_ = 0.0f; activeNote_ = -1; }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) scale_.store(static_cast<int>(std::clamp(v, 0.0f, 5.0f)), std::memory_order_relaxed);
        if (idx == 1) rootMidi_.store(static_cast<int>(std::clamp(v, 48.0f, 72.0f)), std::memory_order_relaxed);
        if (idx == 2) refHz_.store(std::clamp(v, 415.0f, 466.0f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const auto& tbl = dsp::ScalaTuningTable::factoryScales()[static_cast<size_t>(scale_.load(std::memory_order_relaxed))];
        const int rootM = rootMidi_.load(std::memory_order_relaxed);
        const float refHz = refHz_.load(std::memory_order_relaxed);
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);

        const size_t mCount = inputs[0].midiCount ? *inputs[0].midiCount : 0;
        for (size_t e = 0; e < mCount && e < inputs[0].midiEvents.size(); ++e) {
            const auto& ev = inputs[0].midiEvents[e];
            const uint8_t st = ev.status & 0xF0u;
            if (st == 0x90u && ev.data2 > 0) {
                activeNote_ = ev.data1;
                curPitchCv_ = static_cast<float>(tbl.midiToSemitones(ev.data1, rootM, refHz));
                curVel_ = static_cast<float>(ev.data2) / 127.0f;
                curGate_ = 1.0f;
            } else if ((st == 0x80u || (st == 0x90u && ev.data2 == 0)) && ev.data1 == activeNote_) {
                curGate_ = 0.0f;
            }
        }
        std::fill_n(outputs[0].audioOrCv.data(), n, curPitchCv_);
        std::fill_n(outputs[1].audioOrCv.data(), n, curGate_);
        std::fill_n(outputs[2].audioOrCv.data(), n, curVel_);
    }
private:
    float curPitchCv_ = 0.0f, curVel_ = 0.0f, curGate_ = 0.0f;
    int activeNote_ = -1;
    std::atomic<int> scale_{1}, rootMidi_{69};
    std::atomic<float> refHz_{440.0f};
};

// 108. fx.beat_repeat
class BeatRepeatNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "fx.beat_repeat"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"inL", SignalType::Audio, false}, {"inR", SignalType::Audio, false},
            {"outL", SignalType::Audio, true}, {"outR", SignalType::Audio, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"repeat", "Repeat", 0.0f, 1.0f, 0.0f, 1.0f, ""},
            {"division", "Slice Ms", 20.0f, 500.0f, 125.0f, 0.5f, "ms"},
            {"pitchDecay", "Decay", 0.5f, 1.0f, 0.96f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double sr, size_t) override { sr_ = std::max(8000.0, sr); dL_.prepare(sr, 1.0); dR_.prepare(sr, 1.0); }
    void reset() noexcept override { dL_.reset(); dR_.reset(); holdGain_ = 1.0f; }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) rep_.store(v >= 0.5f ? 1 : 0, std::memory_order_relaxed);
        if (idx == 1) sliceMs_.store(std::clamp(v, 20.0f, 500.0f), std::memory_order_relaxed);
        if (idx == 2) decay_.store(std::clamp(v, 0.5f, 1.0f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const bool rep = rep_.load(std::memory_order_relaxed) != 0;
        const float delS = static_cast<float>(sliceMs_.load(std::memory_order_relaxed) * 0.001 * sr_);
        const float dec = decay_.load(std::memory_order_relaxed);
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        if (!rep) holdGain_ = 1.0f;
        for (size_t i = 0; i < n; ++i) {
            const float xL = inputs[0].audioOrCv[i];
            const float xR = inputs[1].audioOrCv[i];
            if (rep) {
                const float rL = dL_.readCubic(delS) * dec;
                const float rR = dR_.readCubic(delS) * dec;
                dL_.push(rL); dR_.push(rR);
                outputs[0].audioOrCv[i] = rL;
                outputs[1].audioOrCv[i] = rR;
            } else {
                dL_.push(xL); dR_.push(xR);
                outputs[0].audioOrCv[i] = xL;
                outputs[1].audioOrCv[i] = xR;
            }
        }
    }
private:
    double sr_ = 48000.0;
    dsp::DelayLine dL_, dR_;
    float holdGain_ = 1.0f;
    std::atomic<int> rep_{0};
    std::atomic<float> sliceMs_{125.0f}, decay_{0.96f};
};

// 109. fx.pitch_shifter
class PitchShifterNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "fx.pitch_shifter"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"inL", SignalType::Audio, false}, {"inR", SignalType::Audio, false},
            {"outL", SignalType::Audio, true}, {"outR", SignalType::Audio, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"semitones", "Semitones", -24.0f, 24.0f, 12.0f, 1.0f, "st"},
            {"windowMs", "Window", 15.0f, 120.0f, 45.0f, 1.0f, "ms"},
            {"mix", "Mix", 0.0f, 1.0f, 0.5f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double sr, size_t) override { sr_ = std::max(8000.0, sr); dL_.prepare(sr, 0.5); dR_.prepare(sr, 0.5); ph_ = 0.0; }
    void reset() noexcept override { dL_.reset(); dR_.reset(); ph_ = 0.0; }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) st_.store(std::clamp(v, -24.0f, 24.0f), std::memory_order_relaxed);
        if (idx == 1) winMs_.store(std::clamp(v, 15.0f, 120.0f), std::memory_order_relaxed);
        if (idx == 2) mix_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const double ratio = std::pow(2.0, static_cast<double>(st_.load(std::memory_order_relaxed)) / 12.0);
        const double winSmps = std::clamp(winMs_.load(std::memory_order_relaxed) * 0.001 * sr_, 256.0, 8192.0);
        const double phInc = (1.0 - ratio) / winSmps;
        const float mix = mix_.load(std::memory_order_relaxed);
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);

        for (size_t i = 0; i < n; ++i) {
            const float xL = inputs[0].audioOrCv[i];
            const float xR = inputs[1].audioOrCv[i];
            dL_.push(xL); dR_.push(xR);

            double p2 = ph_ + 0.5;
            if (p2 >= 1.0) p2 -= 1.0;
            const float w1 = static_cast<float>(0.5 - 0.5 * std::cos(dsp::kTwoPi * ph_));
            const float w2 = 1.0f - w1;
            const float del1 = static_cast<float>(4.0 + ph_ * winSmps);
            const float del2 = static_cast<float>(4.0 + p2 * winSmps);
            const float yL = dL_.readCubic(del1) * w1 + dL_.readCubic(del2) * w2;
            const float yR = dR_.readCubic(del1) * w1 + dR_.readCubic(del2) * w2;
            outputs[0].audioOrCv[i] = xL * (1.0f - mix) + yL * mix;
            outputs[1].audioOrCv[i] = xR * (1.0f - mix) + yR * mix;

            ph_ += phInc;
            if (ph_ >= 1.0 || ph_ < 0.0) ph_ -= std::floor(ph_);
        }
    }
private:
    double sr_ = 48000.0, ph_ = 0.0;
    dsp::DelayLine dL_, dR_;
    std::atomic<float> st_{12.0f}, winMs_{45.0f}, mix_{0.5f};
};

// 110. fx.shimmer_reverb (Nacre-style Dual-Pitch Shimmer Tank + Diffusion Reverb)
class ShimmerReverbNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "fx.shimmer_reverb"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"inL", SignalType::Audio, false}, {"inR", SignalType::Audio, false},
            {"outL", SignalType::Audio, true}, {"outR", SignalType::Audio, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"decay", "Decay", 0.2f, 0.96f, 0.85f, 1.0f, ""},
            {"shimmer", "Shimmer", 0.0f, 0.9f, 0.45f, 1.0f, ""},
            {"toneHz", "Damp Hz", 800.0f, 16000.0f, 6500.0f, 0.35f, "Hz"},
            {"mix", "Mix", 0.0f, 1.0f, 0.4f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double sr, size_t) override
    {
        sr_ = std::max(8000.0, sr);
        for (auto& d : tank_) d.prepare(sr_, 0.35);
        shL_.prepare(sr_, 0.25); shR_.prepare(sr_, 0.25);
        reset();
    }
    void reset() noexcept override
    {
        for (auto& d : tank_) d.reset();
        shL_.reset(); shR_.reset();
        lpL_ = lpR_ = 0.0f;
        shPhase_ = 0.0;
    }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) decay_.store(std::clamp(v, 0.2f, 0.96f), std::memory_order_relaxed);
        if (idx == 1) shimmer_.store(std::clamp(v, 0.0f, 0.9f), std::memory_order_relaxed);
        if (idx == 2) toneHz_.store(std::clamp(v, 800.0f, 16000.0f), std::memory_order_relaxed);
        if (idx == 3) mix_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const float dec = decay_.load(std::memory_order_relaxed);
        const float shm = shimmer_.load(std::memory_order_relaxed);
        const float fc = toneHz_.load(std::memory_order_relaxed);
        const float mix = mix_.load(std::memory_order_relaxed);
        const float g = 1.0f - std::exp(-dsp::kTwoPi * fc / static_cast<float>(sr_));
        const double winS = std::clamp(0.055 * sr_, 256.0, 6000.0);
        const double phInc = -1.0 / winS; // +1 octave up
        static constexpr std::array<float, 4> kTankMs = {29.7f, 37.1f, 43.3f, 53.9f};
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);

        for (size_t i = 0; i < n; ++i) {
            const float xL = inputs[0].audioOrCv[i];
            const float xR = inputs[1].audioOrCv[i];
            const float mono = 0.5f * (xL + xR);

            double p2 = shPhase_ + 0.5;
            if (p2 >= 1.0) p2 -= 1.0;
            const float w1 = static_cast<float>(0.5 - 0.5 * std::cos(dsp::kTwoPi * shPhase_));
            const float octL = shL_.readCubic(static_cast<float>(4.0 + shPhase_ * winS)) * w1
                             + shL_.readCubic(static_cast<float>(4.0 + p2 * winS)) * (1.0f - w1);
            const float octR = shR_.readCubic(static_cast<float>(4.0 + shPhase_ * winS)) * w1
                             + shR_.readCubic(static_cast<float>(4.0 + p2 * winS)) * (1.0f - w1);

            std::array<float, 4> rd{};
            for (size_t t = 0; t < 4; ++t)
                rd[t] = tank_[t].readLinear(kTankMs[t] * 0.001f * static_cast<float>(sr_));

            const float house = 0.5f * (rd[0] + rd[1] + rd[2] + rd[3]);
            for (size_t t = 0; t < 4; ++t) {
                const float fb = (rd[t] - 0.5f * house) * dec;
                const float inj = (t < 2) ? (octL * shm) : (octR * shm);
                tank_[t].push(dsp::sanitizeSample(mono * 0.35f + fb + inj * 0.35f));
            }
            const float wetRawL = 0.5f * (rd[0] + rd[2]);
            const float wetRawR = 0.5f * (rd[1] + rd[3]);
            lpL_ += g * (wetRawL - lpL_);
            lpR_ += g * (wetRawR - lpR_);
            shL_.push(lpL_);
            shR_.push(lpR_);

            outputs[0].audioOrCv[i] = xL * (1.0f - mix) + lpL_ * mix;
            outputs[1].audioOrCv[i] = xR * (1.0f - mix) + lpR_ * mix;

            shPhase_ += phInc;
            if (shPhase_ < 0.0) shPhase_ += 1.0;
        }
    }
private:
    double sr_ = 48000.0, shPhase_ = 0.0;
    std::array<dsp::DelayLine, 4> tank_;
    dsp::DelayLine shL_, shR_;
    float lpL_ = 0.0f, lpR_ = 0.0f;
    std::atomic<float> decay_{0.85f}, shimmer_{0.45f}, toneHz_{6500.0f}, mix_{0.4f};
};

} // namespace

void register_osc_wavetable_user(NodeRegistry& r) { r.registerType<UserWavetableOscNode>("User WAV Wavetable Osc", "Oscillators"); }
void register_gen_sampler(NodeRegistry& r)        { r.registerType<SamplerNode>("WAV Sampler Zone", "Generators"); }
void register_math_scala_quantize(NodeRegistry& r){ r.registerType<ScalaQuantizeNode>("Scala Pitch Quantizer", "Math"); }
void register_midi_scala_tune(NodeRegistry& r)    { r.registerType<MidiScalaTuneNode>("MIDI Scala Retuner", "MIDI"); }
void register_fx_beat_repeat(NodeRegistry& r)     { r.registerType<BeatRepeatNode>("Beat Repeat Stutter", "Effects"); }
void register_fx_pitch_shifter(NodeRegistry& r)   { r.registerType<PitchShifterNode>("Pitch Shifter", "Effects"); }
void register_fx_shimmer_reverb(NodeRegistry& r)  { r.registerType<ShimmerReverbNode>("Shimmer Reverb", "Effects"); }

void registerAdvancedDspNodes2(NodeRegistry& r)
{
    register_osc_wavetable_user(r);
    register_gen_sampler(r);
    register_math_scala_quantize(r);
    register_midi_scala_tune(r);
    register_fx_beat_repeat(r);
    register_fx_pitch_shifter(r);
    register_fx_shimmer_reverb(r);
}

} // namespace plugit::nodes
