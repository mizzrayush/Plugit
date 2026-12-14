#include "plugit/nodes/SelectiveNodes.h"
#include "plugit/core/NodeProcessor.h"
#include "plugit/core/dsp/LinearPhaseEqKernel.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace plugit::nodes {

using namespace plugit::core;
using namespace plugit::core::dsp;

namespace {

// Zero-allocation biquad slot used inside Zero-Latency and 2x Natural modes.
struct StereoBiquadSlot {
    float z1L = 0.0f, z2L = 0.0f;
    float z1R = 0.0f, z2R = 0.0f;

    void reset() noexcept { z1L = z2L = z1R = z2R = 0.0f; }

    inline void processStereo(const RbjCoeffs& c, float& l, float& r) noexcept
    {
        const float yL = c.b0 * l + z1L;
        z1L = c.b1 * l - c.a1 * yL + z2L;
        z2L = c.b2 * l - c.a2 * yL;
        l = yL;

        const float yR = c.b0 * r + z1R;
        z1R = c.b1 * r - c.a1 * yR + z2R;
        z2R = c.b2 * r - c.a2 * yR;
        r = yR;
    }
};

} // namespace

// 8-band mastering EQ supporting Zero-Latency RBJ biquads, 2x Natural oversampled biquads,
// and exact Linear-Phase symmetric partitioned FIR convolution with async background rebuilds.
class LinearPhaseEqNode final : public NodeProcessor {
public:
    static constexpr size_t kNumBands = LinearPhaseEqKernel::kNumBands;
    static constexpr int kParamsPerBand = 5; // en, type, freq, gain, q
    static constexpr int kModeParamIdx = static_cast<int>(kNumBands) * kParamsPerBand;
    static constexpr int kOutGainParamIdx = kModeParamIdx + 1;
    static constexpr int kMixParamIdx = kModeParamIdx + 2;

    LinearPhaseEqNode()
    {
        const auto defs = LinearPhaseEqKernel::defaultBands();
        for (size_t b = 0; b < kNumBands; ++b) {
            bands_[b].enabled.store(defs[b].enabled, std::memory_order_relaxed);
            bands_[b].type.store(static_cast<int>(defs[b].type), std::memory_order_relaxed);
            bands_[b].freq.store(defs[b].freqHz, std::memory_order_relaxed);
            bands_[b].gain.store(defs[b].gainDb, std::memory_order_relaxed);
            bands_[b].q.store(defs[b].q, std::memory_order_relaxed);
        }
        startWorker();
    }

    ~LinearPhaseEqNode() override { shutdownWorker(); }

    const char* getTypeId() const noexcept override { return "flt.linear_phase_eq"; }

    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"In L",  SignalType::Audio, false},
            {"In R",  SignalType::Audio, false},
            {"Out L", SignalType::Audio, true},
            {"Out R", SignalType::Audio, true},
        };
        return kPorts;
    }

    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"b0_en",   "Band 1 Enable", 0.0f, 1.0f,     0.0f,     1.0f, "",   "Off|On",                         1.0f},
            {"b0_type", "Band 1 Type",   0.0f, 4.0f,     3.0f,     1.0f, "",   "Bell|LowShelf|HighShelf|LowCut|HighCut", 1.0f},
            {"b0_freq", "Band 1 Freq",   20.0f, 20000.0f, 30.0f,   0.3f, "Hz"},
            {"b0_gain", "Band 1 Gain",   -24.0f, 24.0f,  0.0f,     1.0f, "dB"},
            {"b0_q",    "Band 1 Q",      0.2f, 12.0f,    0.707f,   0.5f, ""},

            {"b1_en",   "Band 2 Enable", 0.0f, 1.0f,     1.0f,     1.0f, "",   "Off|On",                         1.0f},
            {"b1_type", "Band 2 Type",   0.0f, 4.0f,     1.0f,     1.0f, "",   "Bell|LowShelf|HighShelf|LowCut|HighCut", 1.0f},
            {"b1_freq", "Band 2 Freq",   20.0f, 20000.0f, 85.0f,   0.3f, "Hz"},
            {"b1_gain", "Band 2 Gain",   -24.0f, 24.0f,  0.0f,     1.0f, "dB"},
            {"b1_q",    "Band 2 Q",      0.2f, 12.0f,    0.707f,   0.5f, ""},

            {"b2_en",   "Band 3 Enable", 0.0f, 1.0f,     1.0f,     1.0f, "",   "Off|On",                         1.0f},
            {"b2_type", "Band 3 Type",   0.0f, 4.0f,     0.0f,     1.0f, "",   "Bell|LowShelf|HighShelf|LowCut|HighCut", 1.0f},
            {"b2_freq", "Band 3 Freq",   20.0f, 20000.0f, 220.0f,  0.3f, "Hz"},
            {"b2_gain", "Band 3 Gain",   -24.0f, 24.0f,  0.0f,     1.0f, "dB"},
            {"b2_q",    "Band 3 Q",      0.2f, 12.0f,    1.0f,     0.5f, ""},

            {"b3_en",   "Band 4 Enable", 0.0f, 1.0f,     1.0f,     1.0f, "",   "Off|On",                         1.0f},
            {"b3_type", "Band 4 Type",   0.0f, 4.0f,     0.0f,     1.0f, "",   "Bell|LowShelf|HighShelf|LowCut|HighCut", 1.0f},
            {"b3_freq", "Band 4 Freq",   20.0f, 20000.0f, 650.0f,  0.3f, "Hz"},
            {"b3_gain", "Band 4 Gain",   -24.0f, 24.0f,  0.0f,     1.0f, "dB"},
            {"b3_q",    "Band 4 Q",      0.2f, 12.0f,    1.0f,     0.5f, ""},

            {"b4_en",   "Band 5 Enable", 0.0f, 1.0f,     1.0f,     1.0f, "",   "Off|On",                         1.0f},
            {"b4_type", "Band 5 Type",   0.0f, 4.0f,     0.0f,     1.0f, "",   "Bell|LowShelf|HighShelf|LowCut|HighCut", 1.0f},
            {"b4_freq", "Band 5 Freq",   20.0f, 20000.0f, 1800.0f, 0.3f, "Hz"},
            {"b4_gain", "Band 5 Gain",   -24.0f, 24.0f,  0.0f,     1.0f, "dB"},
            {"b4_q",    "Band 5 Q",      0.2f, 12.0f,    1.0f,     0.5f, ""},

            {"b5_en",   "Band 6 Enable", 0.0f, 1.0f,     1.0f,     1.0f, "",   "Off|On",                         1.0f},
            {"b5_type", "Band 6 Type",   0.0f, 4.0f,     0.0f,     1.0f, "",   "Bell|LowShelf|HighShelf|LowCut|HighCut", 1.0f},
            {"b5_freq", "Band 6 Freq",   20.0f, 20000.0f, 4500.0f, 0.3f, "Hz"},
            {"b5_gain", "Band 6 Gain",   -24.0f, 24.0f,  0.0f,     1.0f, "dB"},
            {"b5_q",    "Band 6 Q",      0.2f, 12.0f,    1.0f,     0.5f, ""},

            {"b6_en",   "Band 7 Enable", 0.0f, 1.0f,     1.0f,     1.0f, "",   "Off|On",                         1.0f},
            {"b6_type", "Band 7 Type",   0.0f, 4.0f,     2.0f,     1.0f, "",   "Bell|LowShelf|HighShelf|LowCut|HighCut", 1.0f},
            {"b6_freq", "Band 7 Freq",   20.0f, 20000.0f, 10000.0f,0.3f, "Hz"},
            {"b6_gain", "Band 7 Gain",   -24.0f, 24.0f,  0.0f,     1.0f, "dB"},
            {"b6_q",    "Band 7 Q",      0.2f, 12.0f,    0.707f,   0.5f, ""},

            {"b7_en",   "Band 8 Enable", 0.0f, 1.0f,     0.0f,     1.0f, "",   "Off|On",                         1.0f},
            {"b7_type", "Band 8 Type",   0.0f, 4.0f,     4.0f,     1.0f, "",   "Bell|LowShelf|HighShelf|LowCut|HighCut", 1.0f},
            {"b7_freq", "Band 8 Freq",   20.0f, 20000.0f, 18500.0f,0.3f, "Hz"},
            {"b7_gain", "Band 8 Gain",   -24.0f, 24.0f,  0.0f,     1.0f, "dB"},
            {"b7_q",    "Band 8 Q",      0.2f, 12.0f,    0.707f,   0.5f, ""},

            {"mode",    "Phase Mode",    0.0f, 2.0f,     2.0f,     1.0f, "",   "Zero-Latency|Natural|Linear-Phase", 1.0f},
            {"outGain", "Output Gain",   -24.0f, 24.0f,  0.0f,     1.0f, "dB"},
            {"mix",     "Mix",           0.0f, 1.0f,     1.0f,     1.0f, ""},
        };
        return kParams;
    }

    void prepare(double sampleRate, size_t) override
    {
        sampleRate_.store(std::max(8000.0, sampleRate), std::memory_order_relaxed);
        reset();
        // Synchronously bake initial FIR snapshot during prepare so Linear-Phase mode is immediately ready
        auto snap = std::make_shared<LinearPhaseFirSnapshot>();
        const auto specs = snapshotBands();
        LinearPhaseEqKernel::buildFirSnapshot(specs, sampleRate_.load(std::memory_order_relaxed), *snap);
        publishFirSnapshot(std::move(snap));
        rebuildBiquadCache();
        firDirty_.store(false, std::memory_order_release);
    }

    void reset() noexcept override
    {
        for (auto& bq : biquads_) bq.reset();
        oversampler_.reset();
        firMain_.reset();
        firFade_.reset();
        fadeSamplesRemain_ = 0;
        fadeTotalSamples_ = 1;
        fadingFirRaw_ = nullptr;
        lastObservedFir_ = activeFir_.load(std::memory_order_acquire);
    }

    void setParameter(uint32_t idx, float value) noexcept override
    {
        if (idx < static_cast<uint32_t>(kModeParamIdx)) {
            const size_t band = idx / static_cast<uint32_t>(kParamsPerBand);
            const uint32_t field = idx % static_cast<uint32_t>(kParamsPerBand);
            auto& b = bands_[band];
            bool changed = false;
            switch (field) {
            case 0: {
                const bool en = value >= 0.5f;
                changed = (b.enabled.exchange(en, std::memory_order_relaxed) != en);
                break;
            }
            case 1: {
                const int tp = static_cast<int>(std::clamp(std::round(value), 0.0f, 4.0f));
                changed = (b.type.exchange(tp, std::memory_order_relaxed) != tp);
                break;
            }
            case 2: {
                const float fr = std::clamp(value, 20.0f, 20000.0f);
                changed = (std::abs(b.freq.exchange(fr, std::memory_order_relaxed) - fr) > 1.0e-3f);
                break;
            }
            case 3: {
                const float g = std::clamp(value, -24.0f, 24.0f);
                changed = (std::abs(b.gain.exchange(g, std::memory_order_relaxed) - g) > 1.0e-3f);
                break;
            }
            case 4: {
                const float qv = std::clamp(value, 0.2f, 12.0f);
                changed = (std::abs(b.q.exchange(qv, std::memory_order_relaxed) - qv) > 1.0e-3f);
                break;
            }
            default: break;
            }
            if (changed) {
                biquadDirty_.store(true, std::memory_order_release);
                requestFirRebuild();
            }
            return;
        }

        if (idx == static_cast<uint32_t>(kModeParamIdx)) {
            const int m = static_cast<int>(std::clamp(std::round(value), 0.0f, 2.0f));
            if (mode_.exchange(m, std::memory_order_relaxed) != m)
                biquadDirty_.store(true, std::memory_order_release);
        } else if (idx == static_cast<uint32_t>(kOutGainParamIdx)) {
            outGainDb_.store(std::clamp(value, -24.0f, 24.0f), std::memory_order_relaxed);
        } else if (idx == static_cast<uint32_t>(kMixParamIdx)) {
            mix_.store(std::clamp(value, 0.0f, 1.0f), std::memory_order_relaxed);
        }
    }

    uint32_t getLatencySamples() const noexcept override
    {
        const int m = mode_.load(std::memory_order_relaxed);
        if (m == static_cast<int>(EqPhaseMode::LinearPhase))
            return static_cast<uint32_t>(LinearPhaseEqKernel::kLinearLatencySamples);
        if (m == static_cast<int>(EqPhaseMode::Natural))
            return static_cast<uint32_t>(StereoOversampler::latencySamples(2, OversampleFilterMode::MinimumPhaseIIR));
        return 0u;
    }

    bool waitForPendingWork(int timeoutMs = 2000) override
    {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
        while (firDirty_.load(std::memory_order_acquire) || firWorking_.load(std::memory_order_acquire)) {
            if (std::chrono::steady_clock::now() > deadline)
                return false;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return true;
    }

    void processSubBlock(const ProcessContext& ctx,
                         std::span<const PortView> inputs,
                         std::span<PortView> outputs) noexcept override
    {
        const uint64_t enterEpoch = audioEpoch_.fetch_add(1u, std::memory_order_seq_cst);
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        const float* inL = inputs[0].audioOrCv.data();
        const float* inR = inputs[1].audioOrCv.data();
        float* outL = outputs[0].audioOrCv.data();
        float* outR = outputs[1].audioOrCv.data();

        const int m = mode_.load(std::memory_order_relaxed);
        const float outGain = std::pow(10.0f, outGainDb_.load(std::memory_order_relaxed) / 20.0f);
        const float mix = mix_.load(std::memory_order_relaxed);

        if (biquadDirty_.exchange(false, std::memory_order_acq_rel))
            rebuildBiquadCache();

        if (m == static_cast<int>(EqPhaseMode::LinearPhase)) {
            const LinearPhaseFirSnapshot* fir = activeFir_.load(std::memory_order_acquire);
            if (fir != nullptr && n == LinearPhaseFirSnapshot::kPartSize) {
                if (fir != lastObservedFir_) {
                    if (lastObservedFir_ != nullptr && !fadingFirRaw_) {
                        fadingFirRaw_ = lastObservedFir_;
                        fadeTotalSamples_ = std::max(64, static_cast<int>(sampleRate_.load(std::memory_order_relaxed) * 0.01));
                        fadeSamplesRemain_ = fadeTotalSamples_;
                        firFade_ = firMain_;
                    }
                    lastObservedFir_ = fir;
                }

                firMain_.processBlock64(*fir, n, inL, inR, wetL_.data(), wetR_.data());
                if (fadeSamplesRemain_ > 0 && fadingFirRaw_ != nullptr) {
                    firFade_.processBlock64(*fadingFirRaw_, n, inL, inR, fadeL_.data(), fadeR_.data());
                    for (size_t s = 0; s < n; ++s) {
                        const float t = 1.0f - static_cast<float>(fadeSamplesRemain_) / static_cast<float>(fadeTotalSamples_);
                        const float angle = t * 1.57079632679f;
                        const float c = std::cos(angle);
                        const float sn = std::sin(angle);
                        wetL_[s] = fadeL_[s] * c + wetL_[s] * sn;
                        wetR_[s] = fadeR_[s] * c + wetR_[s] * sn;
                        if (--fadeSamplesRemain_ == 0) {
                            fadingFirRaw_ = nullptr;
                            break;
                        }
                    }
                }
            } else {
                std::copy_n(inL, n, wetL_.data());
                std::copy_n(inR, n, wetR_.data());
            }
        } else if (m == static_cast<int>(EqPhaseMode::Natural)) {
            oversampler_.processStereo(2, n, inL, inR, wetL_.data(), wetR_.data(),
                                       [&](size_t count2x, float* bL, float* bR) noexcept {
                for (size_t s = 0; s < count2x; ++s) {
                    float l = bL[s];
                    float r = bR[s];
                    for (size_t b = 0; b < kNumBands; ++b)
                        biquads_[b].processStereo(coeffs2x_[b], l, r);
                    bL[s] = sanitizeSample(l);
                    bR[s] = sanitizeSample(r);
                }
            });
        } else {
            for (size_t s = 0; s < n; ++s) {
                float l = inL[s];
                float r = inR[s];
                for (size_t b = 0; b < kNumBands; ++b)
                    biquads_[b].processStereo(coeffs1x_[b], l, r);
                wetL_[s] = sanitizeSample(l);
                wetR_[s] = sanitizeSample(r);
            }
        }

        for (size_t s = 0; s < n; ++s) {
            const float dl = sanitizeSample(inL[s]);
            const float dr = sanitizeSample(inR[s]);
            const float wl = wetL_[s] * outGain;
            const float wr = wetR_[s] * outGain;
            outL[s] = sanitizeSample(dl * (1.0f - mix) + wl * mix);
            outR[s] = sanitizeSample(dr * (1.0f - mix) + wr * mix);
        }

        audioEpoch_.store(enterEpoch + 2u, std::memory_order_seq_cst);
    }

    bool readVisualTelemetry(NodeVisualTelemetry& out) const noexcept override
    {
        out.primaryValue = static_cast<float>(mode_.load(std::memory_order_relaxed));
        out.secondaryValue = outGainDb_.load(std::memory_order_relaxed);
        out.stage = static_cast<int32_t>(getLatencySamples());
        return true;
    }

private:
    struct AtomicBand {
        std::atomic<bool> enabled{true};
        std::atomic<int> type{0};
        std::atomic<float> freq{1000.0f};
        std::atomic<float> gain{0.0f};
        std::atomic<float> q{0.707f};
    };

    [[nodiscard]] std::array<EqBandSpec, kNumBands> snapshotBands() const noexcept
    {
        std::array<EqBandSpec, kNumBands> out{};
        for (size_t b = 0; b < kNumBands; ++b) {
            out[b].enabled = bands_[b].enabled.load(std::memory_order_relaxed);
            out[b].type = static_cast<EqFilterType>(bands_[b].type.load(std::memory_order_relaxed));
            out[b].freqHz = bands_[b].freq.load(std::memory_order_relaxed);
            out[b].gainDb = bands_[b].gain.load(std::memory_order_relaxed);
            out[b].q = bands_[b].q.load(std::memory_order_relaxed);
        }
        return out;
    }

    void rebuildBiquadCache() noexcept
    {
        const double sr = sampleRate_.load(std::memory_order_relaxed);
        const auto specs = snapshotBands();
        for (size_t b = 0; b < kNumBands; ++b) {
            coeffs1x_[b] = RbjCoeffs::compute(specs[b], sr);
            coeffs2x_[b] = RbjCoeffs::compute(specs[b], sr * 2.0);
        }
    }

    void requestFirRebuild() noexcept
    {
        firDirty_.store(true, std::memory_order_release);
        firSeq_.fetch_add(1u, std::memory_order_release);
        workerCv_.notify_one();
    }

    void publishFirSnapshot(std::shared_ptr<LinearPhaseFirSnapshot> next)
    {
        auto* raw = next.get();
        activeFir_.store(raw, std::memory_order_seq_cst);

        // Wait until any in-flight audio sub-block has exited AND fade window no longer references retired pointers
        const uint64_t publishEpoch = audioEpoch_.load(std::memory_order_seq_cst);
        if ((publishEpoch & 1u) != 0u) {
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(50);
            while (audioEpoch_.load(std::memory_order_seq_cst) == publishEpoch
                   && std::chrono::steady_clock::now() < deadline) {
                std::this_thread::yield();
            }
        }

        // Keep at most 4 recent snapshots alive in a small ring so crossfading old pointers stay valid past 10 ms fade.
        retiredRing_[retiredWriteIdx_] = std::move(ownedFir_);
        retiredWriteIdx_ = (retiredWriteIdx_ + 1u) % retiredRing_.size();
        ownedFir_ = std::move(next);
    }

    void startWorker()
    {
        std::lock_guard<std::mutex> lock(workerMutex_);
        if (worker_.joinable()) return;
        quitWorker_ = false;
        worker_ = std::thread([this]() { workerLoop(); });
    }

    void shutdownWorker()
    {
        {
            std::lock_guard<std::mutex> lock(workerMutex_);
            if (!worker_.joinable()) return;
            quitWorker_ = true;
        }
        workerCv_.notify_all();
        worker_.join();
    }

    void workerLoop()
    {
        uint64_t seenSeq = 0;
        for (;;) {
            {
                std::unique_lock<std::mutex> lock(workerMutex_);
                workerCv_.wait(lock, [&]() {
                    return quitWorker_ || firSeq_.load(std::memory_order_acquire) != seenSeq;
                });
                if (quitWorker_) return;
            }
            seenSeq = firSeq_.load(std::memory_order_acquire);
            firWorking_.store(true, std::memory_order_release);
            firDirty_.store(false, std::memory_order_release);

            auto snap = std::make_shared<LinearPhaseFirSnapshot>();
            const auto specs = snapshotBands();
            const double sr = sampleRate_.load(std::memory_order_relaxed);
            LinearPhaseEqKernel::buildFirSnapshot(specs, sr, *snap);
            publishFirSnapshot(std::move(snap));

            firWorking_.store(false, std::memory_order_release);
        }
    }

    std::array<AtomicBand, kNumBands> bands_{};
    std::atomic<int> mode_{static_cast<int>(EqPhaseMode::LinearPhase)};
    std::atomic<float> outGainDb_{0.0f};
    std::atomic<float> mix_{1.0f};
    std::atomic<double> sampleRate_{48000.0};

    std::atomic<bool> biquadDirty_{true};
    std::array<RbjCoeffs, kNumBands> coeffs1x_{};
    std::array<RbjCoeffs, kNumBands> coeffs2x_{};
    std::array<StereoBiquadSlot, kNumBands> biquads_{};
    StereoOversampler oversampler_;

    LinearPhaseFirConvolverState firMain_;
    LinearPhaseFirConvolverState firFade_;
    std::atomic<const LinearPhaseFirSnapshot*> activeFir_{nullptr};
    const LinearPhaseFirSnapshot* lastObservedFir_ = nullptr;
    const LinearPhaseFirSnapshot* fadingFirRaw_ = nullptr;
    int fadeSamplesRemain_ = 0;
    int fadeTotalSamples_ = 1;

    std::shared_ptr<LinearPhaseFirSnapshot> ownedFir_;
    std::array<std::shared_ptr<LinearPhaseFirSnapshot>, 4> retiredRing_{};
    size_t retiredWriteIdx_ = 0;

    std::array<float, kSubBlockSize> wetL_{};
    std::array<float, kSubBlockSize> wetR_{};
    std::array<float, kSubBlockSize> fadeL_{};
    std::array<float, kSubBlockSize> fadeR_{};

    std::atomic<uint64_t> audioEpoch_{0};
    std::atomic<uint64_t> firSeq_{0};
    std::atomic<bool> firDirty_{false};
    std::atomic<bool> firWorking_{false};

    std::mutex workerMutex_;
    std::condition_variable workerCv_;
    bool quitWorker_ = false;
    std::thread worker_;
};

void register_flt_linear_phase_eq(NodeRegistry& registry)
{
    registry.registerType<LinearPhaseEqNode>("Linear-Phase EQ", "Filters & EQ");
}

} // namespace plugit::nodes
