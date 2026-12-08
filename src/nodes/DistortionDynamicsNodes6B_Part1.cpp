#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/SelectiveNodes.h"
#include "plugit/core/dsp/DynamicsAndTapeKernels.h"
#include "plugit/core/dsp/DspMath.h"
#include "plugit/core/dsp/Oversampler.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>

namespace plugit::nodes {

using namespace plugit::core;
using namespace plugit::core::dsp;

namespace {

// 1. fx.waveshaper_curve — Multi-point piecewise spline transfer shaper + 4x OS
class WaveshaperCurveNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "fx.waveshaper_curve"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"inL", SignalType::Audio, false}, {"inR", SignalType::Audio, false},
            {"driveCv", SignalType::CV, false},
            {"outL", SignalType::Audio, true}, {"outR", SignalType::Audio, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"drive", "Drive", 0.5f, 16.0f, 3.0f, 1.0f, "x"},
            {"shape", "Shape", 0.0f, 4.0f, 0.0f, 1.0f, "", "Tanh|Chebyshev|Rectify|StepFold|Tube", 1.0f},
            {"bias", "DC Bias", -0.5f, 0.5f, 0.0f, 1.0f, ""},
            {"oversample", "Oversample", 0.0f, 2.0f, 1.0f, 1.0f, "", "1x|2x|4x", 1.0f},
            {"mix", "Mix", 0.0f, 1.0f, 1.0f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double, size_t) override { os_.reset(); }
    void reset() noexcept override { os_.reset(); }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) drive_.store(std::clamp(v, 0.5f, 16.0f), std::memory_order_relaxed);
        else if (idx == 1) shape_.store(static_cast<int>(std::clamp(std::round(v), 0.0f, 4.0f)), std::memory_order_relaxed);
        else if (idx == 2) bias_.store(std::clamp(v, -0.5f, 0.5f), std::memory_order_relaxed);
        else if (idx == 3) osMode_.store(static_cast<int>(std::clamp(std::round(v), 0.0f, 2.0f)), std::memory_order_relaxed);
        else if (idx == 4) mix_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        const float drv = drive_.load(std::memory_order_relaxed) * (1.0f + std::max(-0.8f, inputs[2].audioOrCv[0]));
        const int shp = shape_.load(std::memory_order_relaxed);
        const float bs = bias_.load(std::memory_order_relaxed);
        const int factor = (osMode_.load(std::memory_order_relaxed) == 2) ? 4 : (osMode_.load(std::memory_order_relaxed) == 1 ? 2 : 1);
        const float mx = mix_.load(std::memory_order_relaxed);

        auto shapeSample = [drv, shp, bs](float s) noexcept -> float {
            const float x = s * drv + bs;
            switch (shp) {
            case 1: { const float c = std::clamp(x, -1.0f, 1.0f); return (4.0f * c * c * c - 3.0f * c) * 0.7f + 0.3f * std::tanh(x); }
            case 2: return std::tanh(std::abs(x)) * 1.1f - 0.25f;
            case 3: return std::sin(x * 1.8f);
            case 4: return (x >= 0.0f) ? (x / (1.0f + x)) : (std::tanh(x * 0.7f) * 0.85f);
            default: return std::tanh(x);
            }
        };

        std::array<float, kSubBlockSize> wetL{}, wetR{};
        os_.processStereo(factor, n, inputs[0].audioOrCv.data(), inputs[1].audioOrCv.data(), wetL.data(), wetR.data(),
                          [&](size_t count, float* bL, float* bR) noexcept {
            for (size_t i = 0; i < count; ++i) {
                bL[i] = shapeSample(bL[i]);
                bR[i] = shapeSample(bR[i]);
            }
        });

        for (size_t i = 0; i < n; ++i) {
            outputs[0].audioOrCv[i] = sanitizeAudio(inputs[0].audioOrCv[i] * (1.0f - mx) + wetL[i] * mx);
            outputs[1].audioOrCv[i] = sanitizeAudio(inputs[1].audioOrCv[i] * (1.0f - mx) + wetR[i] * mx);
        }
    }
    size_t readWaveformThumb(std::span<float> dst) const noexcept override
    {
        const float drv = drive_.load(std::memory_order_relaxed);
        const float bs = bias_.load(std::memory_order_relaxed);
        const size_t cnt = std::min<size_t>(dst.size(), 64);
        for (size_t i = 0; i < cnt; ++i) {
            const float x = (static_cast<float>(i) / static_cast<float>(std::max<size_t>(1, cnt - 1))) * 2.0f - 1.0f;
            dst[i] = std::tanh(x * drv + bs);
        }
        return cnt;
    }

private:
    StereoOversampler os_;
    std::atomic<float> drive_{3.0f}, bias_{0.0f}, mix_{1.0f};
    std::atomic<int> shape_{0}, osMode_{1};
};

// 2. fx.tube_amp — Dual-triode asymmetric vacuum tube stage + tone stack + sag
class TubeAmpNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "fx.tube_amp"; }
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
            {"pregain", "Pre Gain", 0.5f, 20.0f, 4.0f, 1.0f, "x"},
            {"bias", "Cathode Bias", -0.4f, 0.4f, 0.12f, 1.0f, ""},
            {"tone", "Presence", -12.0f, 12.0f, 2.0f, 1.0f, "dB"},
            {"sag", "PSU Sag", 0.0f, 1.0f, 0.3f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double sr, size_t) override { sr_ = sr; appliedToneDb_ = toneDb_.load(std::memory_order_relaxed); toneL_.setHighShelf(sr, 2800.0f, appliedToneDb_); toneR_.setHighShelf(sr, 2800.0f, appliedToneDb_); reset(); }
    void reset() noexcept override { os_.reset(); toneL_.reset(); toneR_.reset(); dcL_ = 0.0f; dcR_ = 0.0f; sagEnv_ = 0.0f; }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) gain_.store(std::clamp(v, 0.5f, 20.0f), std::memory_order_relaxed);
        else if (idx == 1) bias_.store(std::clamp(v, -0.4f, 0.4f), std::memory_order_relaxed);
        else if (idx == 2) toneDb_.store(std::clamp(v, -12.0f, 12.0f), std::memory_order_relaxed);
        else if (idx == 3) sag_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        const float gain = gain_.load(std::memory_order_relaxed);
        const float bias = bias_.load(std::memory_order_relaxed);
        const float toneDb = toneDb_.load(std::memory_order_relaxed);
        const float sag = sag_.load(std::memory_order_relaxed);
        if (toneDb != appliedToneDb_) {
            appliedToneDb_ = toneDb;
            toneL_.setHighShelf(sr_, 2800.0f, toneDb);
            toneR_.setHighShelf(sr_, 2800.0f, toneDb);
        }
        os_.processStereo(2, n, inputs[0].audioOrCv.data(), inputs[1].audioOrCv.data(),
                          outputs[0].audioOrCv.data(), outputs[1].audioOrCv.data(),
                          [&](size_t count, float* bL, float* bR) noexcept {
            for (size_t i = 0; i < count; ++i) {
                const float env = std::max(std::abs(bL[i]), std::abs(bR[i]));
                sagEnv_ = env * 0.01f + sagEnv_ * 0.99f;
                const float g = gain / (1.0f + sag * sagEnv_ * 2.5f);
                auto shapeTriode = [](float s) noexcept {
                    const float y1 = (s >= -0.3f) ? std::tanh(s * 0.9f) : (-0.3f + std::tanh((s + 0.3f) * 1.4f));
                    return std::tanh(y1 * 1.4f);
                };
                const float zeroOffset = shapeTriode(bias);
                auto triode = [&](float x) noexcept {
                    return shapeTriode(x * g + bias) - zeroOffset;
                };
                bL[i] = toneL_.process(triode(bL[i]));
                bR[i] = toneR_.process(triode(bR[i]));
            }
        });
        for (size_t i = 0; i < n; ++i) {
            dcL_ = dcL_ * 0.995f + outputs[0].audioOrCv[i] * 0.005f;
            dcR_ = dcR_ * 0.995f + outputs[1].audioOrCv[i] * 0.005f;
            outputs[0].audioOrCv[i] = sanitizeAudio((outputs[0].audioOrCv[i] - dcL_) * 0.7f);
            outputs[1].audioOrCv[i] = sanitizeAudio((outputs[1].audioOrCv[i] - dcR_) * 0.7f);
        }
    }

private:
    double sr_ = 48000.0;
    std::atomic<float> gain_{4.0f}, bias_{0.12f}, toneDb_{2.0f}, sag_{0.3f};
    float appliedToneDb_ = 2.0f, sagEnv_ = 0.0f, dcL_ = 0.0f, dcR_ = 0.0f;
    StereoOversampler os_;
    BiquadCore toneL_, toneR_;
};

// 3. fx.tape_sat — Magnetic Tape Hysteresis + Flutter + Head Bump
class TapeSatNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "fx.tape_sat"; }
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
            {"drive", "Tape Drive", 0.5f, 8.0f, 2.2f, 1.0f, "x"},
            {"bias", "Bias/Flutter", 0.0f, 1.0f, 0.25f, 1.0f, ""},
            {"hfRolloff", "HF Warmth", 0.0f, 0.85f, 0.35f, 1.0f, ""},
            {"mix", "Mix", 0.0f, 1.0f, 1.0f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double sr, size_t) override { sr_ = sr; bumpL_.setLowShelf(sr, 95.0f, 2.0f); bumpR_.setLowShelf(sr, 95.0f, 2.0f); reset(); }
    void reset() noexcept override { kL_.reset(); kR_.reset(); bumpL_.reset(); bumpR_.reset(); }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) drv_.store(std::clamp(v, 0.5f, 8.0f), std::memory_order_relaxed);
        else if (idx == 1) bias_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
        else if (idx == 2) hf_.store(std::clamp(v, 0.0f, 0.85f), std::memory_order_relaxed);
        else if (idx == 3) mix_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        const float drv = drv_.load(std::memory_order_relaxed);
        const float bias = bias_.load(std::memory_order_relaxed);
        const float hf = hf_.load(std::memory_order_relaxed);
        const float mix = mix_.load(std::memory_order_relaxed);
        for (size_t i = 0; i < n; ++i) {
            const float wL = kL_.process(bumpL_.process(inputs[0].audioOrCv[i]), sr_, drv, bias, hf);
            const float wR = kR_.process(bumpR_.process(inputs[1].audioOrCv[i]), sr_, drv, bias, hf);
            outputs[0].audioOrCv[i] = inputs[0].audioOrCv[i] * (1.0f - mix) + wL * mix;
            outputs[1].audioOrCv[i] = inputs[1].audioOrCv[i] * (1.0f - mix) + wR * mix;
        }
    }

private:
    double sr_ = 48000.0;
    std::atomic<float> drv_{2.2f}, bias_{0.25f}, hf_{0.35f}, mix_{1.0f};
    TapeHysteresisKernel kL_, kR_;
    BiquadCore bumpL_, bumpR_;
};

// 4. fx.bitcrusher_pro — Bit depth + Fractional sample-rate decimation + jitter
class BitcrusherProNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "fx.bitcrusher_pro"; }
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
            {"bits", "Bit Depth", 1.0f, 24.0f, 8.0f, 1.0f, "bit"},
            {"downsample", "Rate Hold", 1.0f, 64.0f, 4.0f, 1.0f, "x"},
            {"dither", "TPDF Dither", 0.0f, 1.0f, 0.1f, 1.0f, ""},
            {"mix", "Mix", 0.0f, 1.0f, 1.0f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double, size_t) override { reset(); }
    void reset() noexcept override { holdL_ = 0.0f; holdR_ = 0.0f; accum_ = 0.0f; }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) bits_.store(std::clamp(v, 1.0f, 24.0f), std::memory_order_relaxed);
        else if (idx == 1) down_.store(std::clamp(v, 1.0f, 64.0f), std::memory_order_relaxed);
        else if (idx == 2) dither_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
        else if (idx == 3) mix_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        const float levels = std::pow(2.0f, bits_.load(std::memory_order_relaxed) - 1.0f);
        const float down = down_.load(std::memory_order_relaxed);
        const float dither = dither_.load(std::memory_order_relaxed);
        const float mix = mix_.load(std::memory_order_relaxed);
        for (size_t i = 0; i < n; ++i) {
            accum_ += 1.0f;
            if (accum_ >= down) {
                accum_ -= down;
                rng_ = rng_ * 1664525u + 1013904223u;
                const float r1 = (static_cast<float>(rng_ >> 9) * (1.0f / 8388608.0f)) - 0.5f;
                rng_ = rng_ * 1664525u + 1013904223u;
                const float r2 = (static_cast<float>(rng_ >> 9) * (1.0f / 8388608.0f)) - 0.5f;
                const float noise = (r1 - r2) * (dither / levels);
                holdL_ = std::round((inputs[0].audioOrCv[i] + noise) * levels) / levels;
                holdR_ = std::round((inputs[1].audioOrCv[i] + noise) * levels) / levels;
            }
            outputs[0].audioOrCv[i] = sanitizeAudio(inputs[0].audioOrCv[i] * (1.0f - mix) + holdL_ * mix);
            outputs[1].audioOrCv[i] = sanitizeAudio(inputs[1].audioOrCv[i] * (1.0f - mix) + holdR_ * mix);
        }
    }

private:
    std::atomic<float> bits_{8.0f}, down_{4.0f}, dither_{0.1f}, mix_{1.0f};
    float holdL_ = 0.0f, holdR_ = 0.0f, accum_ = 0.0f;
    uint32_t rng_ = 1234567u;
};

// 5. fx.wavefolder_pro — Serge/Buchla multi-stage wavefolder + 4x oversampling
class WavefolderProNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "fx.wavefolder_pro"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"inL", SignalType::Audio, false}, {"inR", SignalType::Audio, false},
            {"foldCv", SignalType::CV, false},
            {"outL", SignalType::Audio, true}, {"outR", SignalType::Audio, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"folds", "Fold Amount", 1.0f, 10.0f, 2.8f, 1.0f, ""},
            {"stages", "Stages", 1.0f, 5.0f, 3.0f, 1.0f, "", "", 1.0f},
            {"symmetry", "Symmetry", -0.4f, 0.4f, 0.0f, 1.0f, ""},
            {"mix", "Mix", 0.0f, 1.0f, 1.0f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double, size_t) override { os_.reset(); }
    void reset() noexcept override { os_.reset(); }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) folds_.store(std::clamp(v, 1.0f, 10.0f), std::memory_order_relaxed);
        else if (idx == 1) stages_.store(static_cast<int>(std::clamp(std::round(v), 1.0f, 5.0f)), std::memory_order_relaxed);
        else if (idx == 2) sym_.store(std::clamp(v, -0.4f, 0.4f), std::memory_order_relaxed);
        else if (idx == 3) mix_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        const float f = std::max(0.5f, folds_.load(std::memory_order_relaxed) + inputs[2].audioOrCv[0] * 3.0f);
        const int stages = stages_.load(std::memory_order_relaxed);
        const float sym = sym_.load(std::memory_order_relaxed);
        const float mix = mix_.load(std::memory_order_relaxed);
        std::array<float, kSubBlockSize> wetL{}, wetR{};
        os_.processStereo(4, n, inputs[0].audioOrCv.data(), inputs[1].audioOrCv.data(), wetL.data(), wetR.data(),
                          [&](size_t count, float* bL, float* bR) noexcept {
            for (size_t i = 0; i < count; ++i) {
                auto fold = [&](float s) noexcept {
                    float x = s * f + sym;
                    for (int st = 0; st < stages; ++st) {
                        x = std::sin(x * 1.5707963f);
                    }
                    return x;
                };
                bL[i] = fold(bL[i]);
                bR[i] = fold(bR[i]);
            }
        });
        for (size_t i = 0; i < n; ++i) {
            outputs[0].audioOrCv[i] = sanitizeAudio(inputs[0].audioOrCv[i] * (1.0f - mix) + wetL[i] * mix);
            outputs[1].audioOrCv[i] = sanitizeAudio(inputs[1].audioOrCv[i] * (1.0f - mix) + wetR[i] * mix);
        }
    }

private:
    StereoOversampler os_;
    std::atomic<float> folds_{2.8f}, sym_{0.0f}, mix_{1.0f};
    std::atomic<int> stages_{3};
};

// 6. fx.multiband_comp — 3-band Linkwitz-Riley Lookahead Multiband Compressor
class MultibandCompNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "fx.multiband_comp"; }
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
            {"lowSplitHz", "Low Split", 60.0f, 800.0f, 220.0f, 0.5f, "Hz"},
            {"highSplitHz", "High Split", 1000.0f, 10000.0f, 3200.0f, 0.5f, "Hz"},
            {"threshDb", "Threshold", -40.0f, 0.0f, -18.0f, 1.0f, "dB"},
            {"ratio", "Ratio", 1.0f, 16.0f, 4.0f, 1.0f, ":1"},
            {"makeupDb", "Makeup", -12.0f, 18.0f, 2.0f, 1.0f, "dB"},
        };
        return kParams;
    }
    void prepare(double sr, size_t) override
    {
        sr_ = sr;
        lastLo_ = loHz_.load(std::memory_order_relaxed);
        lastHi_ = hiHz_.load(std::memory_order_relaxed);
        xoverL_.prepare(sr, lastLo_, lastHi_);
        xoverR_.prepare(sr, lastLo_, lastHi_);
        for (auto& d : bandComp_) d.prepare(sr);
        reset();
    }
    void reset() noexcept override { xoverL_.reset(); xoverR_.reset(); for (auto& d : bandComp_) d.reset(); }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) loHz_.store(std::clamp(v, 60.0f, 800.0f), std::memory_order_relaxed);
        else if (idx == 1) hiHz_.store(std::clamp(v, 1000.0f, 10000.0f), std::memory_order_relaxed);
        else if (idx == 2) thresh_.store(std::clamp(v, -40.0f, 0.0f), std::memory_order_relaxed);
        else if (idx == 3) ratio_.store(std::clamp(v, 1.0f, 16.0f), std::memory_order_relaxed);
        else if (idx == 4) makeup_.store(dbToGain(std::clamp(v, -12.0f, 18.0f)), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const float loHz = loHz_.load(std::memory_order_relaxed);
        const float hiHz = hiHz_.load(std::memory_order_relaxed);
        if (loHz != lastLo_ || hiHz != lastHi_) {
            lastLo_ = loHz;
            lastHi_ = hiHz;
            xoverL_.setSplits(loHz, hiHz);
            xoverR_.setSplits(loHz, hiHz);
        }
        const float thresh = thresh_.load(std::memory_order_relaxed);
        const float ratio = ratio_.load(std::memory_order_relaxed);
        const float makeup = makeup_.load(std::memory_order_relaxed);
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        for (size_t i = 0; i < n; ++i) {
            float lLo, lMd, lHi, rLo, rMd, rHi;
            xoverL_.process(inputs[0].audioOrCv[i], lLo, lMd, lHi);
            xoverR_.process(inputs[1].audioOrCv[i], rLo, rMd, rHi);
            float oLoL, oLoR, oMdL, oMdR, oHiL, oHiR, gr;
            bandComp_[0].processStereo(lLo, rLo, lLo, rLo, oLoL, oLoR, thresh, ratio, 12.0f, 140.0f, 4.0f, false, false, 32, gr);
            bandComp_[1].processStereo(lMd, rMd, lMd, rMd, oMdL, oMdR, thresh, ratio, 8.0f, 95.0f, 4.0f, false, false, 32, gr);
            bandComp_[2].processStereo(lHi, rHi, lHi, rHi, oHiL, oHiR, thresh, ratio, 4.0f, 65.0f, 4.0f, false, false, 32, gr);
            outputs[0].audioOrCv[i] = sanitizeAudio((oLoL + oMdL + oHiL) * makeup);
            outputs[1].audioOrCv[i] = sanitizeAudio((oLoR + oMdR + oHiR) * makeup);
        }
    }

private:
    double sr_ = 48000.0;
    std::atomic<float> loHz_{220.0f}, hiHz_{3200.0f}, thresh_{-18.0f}, ratio_{4.0f}, makeup_{1.25f};
    float lastLo_ = -1.0f, lastHi_ = -1.0f;
    LinkwitzRiley3Band xoverL_, xoverR_;
    std::array<LookaheadDynamicsKernel, 3> bandComp_;
};

// 7. fx.transient_shaper — Differential Attack & Sustain Stereo Transient Shaper
class TransientShaperNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "fx.transient_shaper"; }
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
            {"attack", "Attack", -1.0f, 1.0f, 0.35f, 1.0f, ""},
            {"sustain", "Sustain", -1.0f, 1.0f, 0.0f, 1.0f, ""},
            {"outGain", "Output Gain", 0.0f, 2.0f, 1.0f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double, size_t) override { reset(); }
    void reset() noexcept override { fast_ = 0.0f; slow_ = 0.0f; sustain_ = 0.0f; }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) att_.store(std::clamp(v, -1.0f, 1.0f), std::memory_order_relaxed);
        else if (idx == 1) sus_.store(std::clamp(v, -1.0f, 1.0f), std::memory_order_relaxed);
        else if (idx == 2) outG_.store(std::clamp(v, 0.0f, 2.0f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        const float att = att_.load(std::memory_order_relaxed);
        const float sus = sus_.load(std::memory_order_relaxed);
        const float outG = outG_.load(std::memory_order_relaxed);
        for (size_t i = 0; i < n; ++i) {
            const float l = inputs[0].audioOrCv[i];
            const float r = inputs[1].audioOrCv[i];
            const float x = std::max(std::abs(l), std::abs(r));
            fast_ = (x > fast_) ? (x * 0.25f + fast_ * 0.75f) : (x * 0.015f + fast_ * 0.985f);
            slow_ = x * 0.002f + slow_ * 0.998f;
            sustain_ = (x < sustain_) ? (x * 0.001f + sustain_ * 0.999f) : (x * 0.01f + sustain_ * 0.99f);
            const float trans = std::clamp((fast_ - slow_) * 8.0f, 0.0f, 2.0f);
            const float tail = std::clamp((sustain_ - fast_) * 6.0f, 0.0f, 1.5f);
            const float gain = std::clamp((1.0f + att * trans) * (1.0f + sus * tail), 0.1f, 4.0f) * outG;
            outputs[0].audioOrCv[i] = sanitizeAudio(l * gain);
            outputs[1].audioOrCv[i] = sanitizeAudio(r * gain);
        }
    }

private:
    std::atomic<float> att_{0.35f}, sus_{0.0f}, outG_{1.0f};
    float fast_ = 0.0f, slow_ = 0.0f, sustain_ = 0.0f;
};

} // namespace

void register_fx_waveshaper_curve(NodeRegistry& reg) { reg.registerType<WaveshaperCurveNode>("Waveshaper Curve (4x)", "Distortion"); }
void register_fx_tube_amp(NodeRegistry& reg)         { reg.registerType<TubeAmpNode>("Tube Amp Stage", "Distortion"); }
void register_fx_tape_sat(NodeRegistry& reg)         { reg.registerType<TapeSatNode>("Tape Saturation", "Distortion"); }
void register_fx_bitcrusher_pro(NodeRegistry& reg)   { reg.registerType<BitcrusherProNode>("Bitcrusher Pro", "Distortion"); }
void register_fx_wavefolder_pro(NodeRegistry& reg)   { reg.registerType<WavefolderProNode>("Wavefolder Pro (4x)", "Distortion"); }
void register_fx_multiband_comp(NodeRegistry& reg)   { reg.registerType<MultibandCompNode>("Multiband Compressor", "Dynamics"); }
void register_fx_transient_shaper(NodeRegistry& reg) { reg.registerType<TransientShaperNode>("Transient Shaper", "Dynamics"); }

void registerDistortionDynamicsNodes6BPart1(NodeRegistry& reg)
{
    register_fx_waveshaper_curve(reg);
    register_fx_tube_amp(reg);
    register_fx_tape_sat(reg);
    register_fx_bitcrusher_pro(reg);
    register_fx_wavefolder_pro(reg);
    register_fx_multiband_comp(reg);
    register_fx_transient_shaper(reg);
}

} // namespace plugit::nodes
