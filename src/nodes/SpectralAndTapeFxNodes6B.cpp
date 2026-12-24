#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/SelectiveNodes.h"
#include "plugit/core/dsp/DelayLine.h"
#include "plugit/core/dsp/DynamicsAndTapeKernels.h"
#include "plugit/core/dsp/DspMath.h"
#include "plugit/core/dsp/SpectralDspKernels.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <memory>

namespace plugit::nodes {

using namespace plugit::core;
using namespace plugit::core::dsp;

namespace {

// 1-4 & 6. Spectral Freeze / Blur / Gate / Shift / Pitch Shifter powered by StftSpectralEngine
class SpectralFxNode final : public NodeProcessor {
public:
    SpectralFxNode(const char* typeId, StftSpectralEngine::Mode mode, float defA, float defB)
        : typeId_(typeId), mode_(mode), paramA_(defA), paramB_(defB)
    {
        stftL_ = std::make_unique<StftSpectralEngine>();
        stftR_ = std::make_unique<StftSpectralEngine>();
    }
    const char* getTypeId() const noexcept override { return typeId_; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"inL", SignalType::Audio, false}, {"inR", SignalType::Audio, false},
            {"modCv", SignalType::CV, false},
            {"outL", SignalType::Audio, true}, {"outR", SignalType::Audio, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"paramA", "Amount / Ratio", 0.0f, 2.0f, 0.65f, 1.0f, ""},
            {"paramB", "Damp / Smooth", 0.0f, 1.0f, 0.35f, 1.0f, ""},
            {"freeze", "Freeze Gate", 0.0f, 1.0f, 0.0f, 1.0f, "", "Live|Frozen", 1.0f},
            {"mix", "Dry/Wet", 0.0f, 1.0f, 1.0f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double, size_t) override { reset(); }
    void reset() noexcept override { if (stftL_) stftL_->reset(); if (stftR_) stftR_->reset(); }
    uint32_t getLatencySamples() const noexcept override { return static_cast<uint32_t>(StftSpectralEngine::kN); }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) paramA_.store(std::clamp(v, 0.0f, 2.0f), std::memory_order_relaxed);
        else if (idx == 1) paramB_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
        else if (idx == 2) freeze_.store(v >= 0.5f, std::memory_order_relaxed);
        else if (idx == 3) mix_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        const float paramA = paramA_.load(std::memory_order_relaxed);
        const float paramB = paramB_.load(std::memory_order_relaxed);
        const float mix = mix_.load(std::memory_order_relaxed);
        const bool fr = freeze_.load(std::memory_order_relaxed);
        for (size_t i = 0; i < n; ++i) {
            const float mod = inputs[2].audioOrCv[i];
            const float pA = (mode_ == StftSpectralEngine::Mode::PitchShift)
                ? std::clamp(0.5f + paramA * 0.75f + mod * 0.5f, 0.25f, 4.0f)
                : std::clamp(paramA + mod * 0.5f, 0.0f, 2.0f);
            const float wL = stftL_ ? stftL_->processSample(inputs[0].audioOrCv[i], mode_, pA, paramB, fr) : 0.0f;
            const float wR = stftR_ ? stftR_->processSample(inputs[1].audioOrCv[i], mode_, pA, paramB, fr) : 0.0f;
            outputs[0].audioOrCv[i] = sanitizeAudio(inputs[0].audioOrCv[i] * (1.0f - mix) + wL * mix);
            outputs[1].audioOrCv[i] = sanitizeAudio(inputs[1].audioOrCv[i] * (1.0f - mix) + wR * mix);
        }
    }

private:
    const char* typeId_;
    StftSpectralEngine::Mode mode_;
    std::unique_ptr<StftSpectralEngine> stftL_, stftR_;
    std::atomic<float> paramA_{0.65f}, paramB_{0.35f}, mix_{1.0f};
    std::atomic<bool> freeze_{false};
};

// 5. fx.vocoder_16 — 16-band Analog Channel Vocoder (Modulator + Carrier)
class Vocoder16Node final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "fx.vocoder_16"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"carrierIn", SignalType::Audio, false},
            {"modulatorIn", SignalType::Audio, false},
            {"outL", SignalType::Audio, true},
            {"outR", SignalType::Audio, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"formantShift", "Formant Shift", 0.5f, 2.0f, 1.0f, 1.0f, "x"},
            {"q", "Band Q", 2.0f, 18.0f, 8.0f, 1.0f, ""},
            {"releaseMs", "Env Release", 5.0f, 200.0f, 28.0f, 1.0f, "ms"},
            {"mix", "Mix", 0.0f, 1.0f, 1.0f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double sr, size_t) override
    {
        sr_ = std::max(8000.0, sr);
        lastShift_ = shift_.load(std::memory_order_relaxed);
        lastQ_ = q_.load(std::memory_order_relaxed);
        retuneBands(lastShift_, lastQ_);
        reset();
    }
    void reset() noexcept override
    {
        for (size_t b = 0; b < 16; ++b) { modBp_[b].reset(); carBp_[b].reset(); env_[b] = 0.0f; }
    }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) shift_.store(std::clamp(v, 0.5f, 2.0f), std::memory_order_relaxed);
        else if (idx == 1) q_.store(std::clamp(v, 2.0f, 18.0f), std::memory_order_relaxed);
        else if (idx == 2) relMs_.store(std::clamp(v, 5.0f, 200.0f), std::memory_order_relaxed);
        else if (idx == 3) mix_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const float shift = shift_.load(std::memory_order_relaxed);
        const float q = q_.load(std::memory_order_relaxed);
        if (shift != lastShift_ || q != lastQ_) {
            lastShift_ = shift;
            lastQ_ = q;
            retuneBands(shift, q);
        }
        const float relMs = relMs_.load(std::memory_order_relaxed);
        const float mix = mix_.load(std::memory_order_relaxed);
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        const float relC = std::exp(-1.0f / std::max(1.0f, static_cast<float>(sr_) * relMs * 0.001f));
        for (size_t i = 0; i < n; ++i) {
            const float car = inputs[0].audioOrCv[i];
            const float mod = inputs[1].audioOrCv[i];
            float sumL = 0.0f, sumR = 0.0f;
            for (size_t b = 0; b < 16; ++b) {
                const float mBand = std::abs(modBp_[b].process(mod));
                env_[b] = (mBand > env_[b]) ? (mBand * 0.25f + env_[b] * 0.75f) : (mBand * (1.0f - relC) + env_[b] * relC);
                const float y = carBp_[b].process(car) * env_[b] * 4.5f;
                if (b % 2 == 0) sumL += y; else sumR += y;
            }
            const float outL = sumL * 0.8f + sumR * 0.4f;
            const float outR = sumR * 0.8f + sumL * 0.4f;
            outputs[0].audioOrCv[i] = sanitizeAudio(car * (1.0f - mix) + outL * mix);
            outputs[1].audioOrCv[i] = sanitizeAudio(car * (1.0f - mix) + outR * mix);
        }
    }

private:
    void retuneBands(float shift, float q) noexcept
    {
        for (size_t b = 0; b < 16; ++b) {
            const float modHz = 110.0f * std::pow(1.28f, static_cast<float>(b));
            const float carHz = modHz * shift;
            modBp_[b].setBandpass(sr_, modHz, q);
            carBp_[b].setBandpass(sr_, carHz, q);
        }
    }
    double sr_ = 48000.0;
    std::atomic<float> shift_{1.0f}, q_{8.0f}, relMs_{28.0f}, mix_{1.0f};
    float lastShift_ = -1.0f, lastQ_ = -1.0f;
    std::array<BiquadCore, 16> modBp_{}, carBp_{};
    std::array<float, 16> env_{};
};

// 7-8. BBD Analog Chorus/Delay & Magnetic Tape Echo
class ModTapeDelayNode final : public NodeProcessor {
public:
    ModTapeDelayNode(const char* typeId, bool tapeMode) : typeId_(typeId), tapeMode_(tapeMode)
    {
        delL_.reserve(96000);
        delR_.reserve(96000);
    }
    const char* getTypeId() const noexcept override { return typeId_; }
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
            {"timeMs", "Delay Time", 5.0f, 1200.0f, 240.0f, 0.5f, "ms"},
            {"feedback", "Feedback", 0.0f, 0.95f, 0.45f, 1.0f, ""},
            {"modDepth", "Mod / Wow", 0.0f, 1.0f, 0.28f, 1.0f, ""},
            {"tone", "Warmth / Damp", 0.0f, 0.9f, 0.42f, 1.0f, ""},
            {"mix", "Dry/Wet", 0.0f, 1.0f, 0.35f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double sr, size_t) override { sr_ = std::max(8000.0, sr); reset(); }
    void reset() noexcept override { delL_.clear(); delR_.clear(); tapeL_.reset(); tapeR_.reset(); lfoPh_ = 0.0f; }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) timeMs_.store(std::clamp(v, 5.0f, 1200.0f), std::memory_order_relaxed);
        else if (idx == 1) fb_.store(std::clamp(v, 0.0f, 0.95f), std::memory_order_relaxed);
        else if (idx == 2) modDepth_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
        else if (idx == 3) tone_.store(std::clamp(v, 0.0f, 0.9f), std::memory_order_relaxed);
        else if (idx == 4) mix_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        const float srF = static_cast<float>(sr_);
        const float lfoRate = tapeMode_ ? 0.65f : 1.4f;
        const float timeMs = timeMs_.load(std::memory_order_relaxed);
        const float fb = fb_.load(std::memory_order_relaxed);
        const float modDepth = modDepth_.load(std::memory_order_relaxed);
        const float tone = tone_.load(std::memory_order_relaxed);
        const float mix = mix_.load(std::memory_order_relaxed);
        for (size_t i = 0; i < n; ++i) {
            lfoPh_ += kTwoPi * lfoRate / srF;
            if (lfoPh_ > kTwoPi) lfoPh_ -= kTwoPi;
            const float modSmp = std::sin(lfoPh_) * modDepth * (tapeMode_ ? 48.0f : 28.0f);
            const float dL = std::clamp(timeMs * 0.001f * srF + modSmp, 8.0f, 95000.0f);
            const float dR = std::clamp(timeMs * 0.001f * srF * (tapeMode_ ? 1.02f : 0.98f) - modSmp, 8.0f, 95000.0f);
            float tL = delL_.readInterpolated(dL);
            float tR = delR_.readInterpolated(dR);
            const float tapeDrive = tapeMode_ ? 1.45f : 1.1f;
            const float invTapeDrive = 1.0f / tapeDrive;
            tL = tapeL_.process(tL, sr_, tapeDrive, modDepth * 0.2f, tone) * invTapeDrive;
            tR = tapeR_.process(tR, sr_, tapeDrive, modDepth * 0.2f, tone) * invTapeDrive;
            delL_.push(sanitizeAudio(inputs[0].audioOrCv[i] + tL * fb));
            delR_.push(sanitizeAudio(inputs[1].audioOrCv[i] + tR * fb));
            outputs[0].audioOrCv[i] = sanitizeAudio(inputs[0].audioOrCv[i] * (1.0f - mix) + tL * mix);
            outputs[1].audioOrCv[i] = sanitizeAudio(inputs[1].audioOrCv[i] * (1.0f - mix) + tR * mix);
        }
    }

private:
    const char* typeId_;
    bool tapeMode_ = false;
    double sr_ = 48000.0;
    std::atomic<float> timeMs_{240.0f}, fb_{0.45f}, modDepth_{0.28f}, tone_{0.42f}, mix_{0.35f};
    float lfoPh_ = 0.0f;
    DelayLine delL_, delR_;
    TapeHysteresisKernel tapeL_, tapeR_;
};

// 9. fx.granular_delay — 4-voice overlapping windowed granular cloud delay
class GranularDelayNode final : public NodeProcessor {
public:
    GranularDelayNode() { bufL_.reserve(96000); bufR_.reserve(96000); }
    const char* getTypeId() const noexcept override { return "fx.granular_delay"; }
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
            {"grainMs", "Grain Size", 15.0f, 350.0f, 95.0f, 1.0f, "ms"},
            {"pitch", "Grain Pitch", 0.5f, 2.0f, 1.5f, 1.0f, "x"},
            {"feedback", "Feedback", 0.0f, 0.85f, 0.35f, 1.0f, ""},
            {"mix", "Dry/Wet", 0.0f, 1.0f, 0.45f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double sr, size_t) override { sr_ = std::max(8000.0, sr); reset(); }
    void reset() noexcept override
    {
        bufL_.clear(); bufR_.clear();
        for (size_t g = 0; g < 4; ++g) { gPhase_[g] = static_cast<float>(g) * 0.25f; gOff_[g] = 800.0f * static_cast<float>(g + 1); }
    }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) grainMs_.store(std::clamp(v, 15.0f, 350.0f), std::memory_order_relaxed);
        else if (idx == 1) pitch_.store(std::clamp(v, 0.5f, 2.0f), std::memory_order_relaxed);
        else if (idx == 2) fb_.store(std::clamp(v, 0.0f, 0.85f), std::memory_order_relaxed);
        else if (idx == 3) mix_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        const float srF = static_cast<float>(sr_);
        const float grainMs = grainMs_.load(std::memory_order_relaxed);
        const float pitch = pitch_.load(std::memory_order_relaxed);
        const float fb = fb_.load(std::memory_order_relaxed);
        const float mix = mix_.load(std::memory_order_relaxed);
        const float inc = 1.0f / std::max(64.0f, grainMs * 0.001f * srF);
        for (size_t i = 0; i < n; ++i) {
            float sumL = 0.0f, sumR = 0.0f;
            for (size_t g = 0; g < 4; ++g) {
                gPhase_[g] += inc;
                if (gPhase_[g] >= 1.0f) {
                    gPhase_[g] -= 1.0f;
                    rng_ = rng_ * 1664525u + 1013904223u;
                    gOff_[g] = 400.0f + static_cast<float>((rng_ >> 16) % 16000);
                }
                gOff_[g] = std::clamp(gOff_[g] + (1.0f - pitch), 40.0f, 92000.0f);
                const float win = 0.5f * (1.0f - std::cos(kTwoPi * gPhase_[g]));
                sumL += bufL_.readInterpolated(gOff_[g]) * win * 0.5f;
                sumR += bufR_.readInterpolated(gOff_[g] + 120.0f) * win * 0.5f;
            }
            bufL_.push(sanitizeAudio(inputs[0].audioOrCv[i] + sumL * fb));
            bufR_.push(sanitizeAudio(inputs[1].audioOrCv[i] + sumR * fb));
            outputs[0].audioOrCv[i] = sanitizeAudio(inputs[0].audioOrCv[i] * (1.0f - mix) + sumL * mix);
            outputs[1].audioOrCv[i] = sanitizeAudio(inputs[1].audioOrCv[i] * (1.0f - mix) + sumR * mix);
        }
    }

private:
    double sr_ = 48000.0;
    std::atomic<float> grainMs_{95.0f}, pitch_{1.5f}, fb_{0.35f}, mix_{0.45f};
    std::array<float, 4> gPhase_{}, gOff_{};
    uint32_t rng_ = 9876543u;
    DelayLine bufL_, bufR_;
};

// 10. fx.multitap_delay — 4-Tap Rhythmic Stereo Ping-Pong Delay
class MultitapDelayNode final : public NodeProcessor {
public:
    MultitapDelayNode() { delL_.reserve(96000); delR_.reserve(96000); }
    const char* getTypeId() const noexcept override { return "fx.multitap_delay"; }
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
            {"baseMs", "Base Time", 20.0f, 600.0f, 180.0f, 1.0f, "ms"},
            {"feedback", "Feedback", 0.0f, 0.9f, 0.38f, 1.0f, ""},
            {"spread", "Tap Spread", 0.25f, 2.0f, 1.0f, 1.0f, "x"},
            {"mix", "Dry/Wet", 0.0f, 1.0f, 0.38f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double sr, size_t) override { sr_ = std::max(8000.0, sr); reset(); }
    void reset() noexcept override { delL_.clear(); delR_.clear(); }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) baseMs_.store(std::clamp(v, 20.0f, 600.0f), std::memory_order_relaxed);
        else if (idx == 1) fb_.store(std::clamp(v, 0.0f, 0.9f), std::memory_order_relaxed);
        else if (idx == 2) spread_.store(std::clamp(v, 0.25f, 2.0f), std::memory_order_relaxed);
        else if (idx == 3) mix_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        const float srF = static_cast<float>(sr_);
        const float baseMs = baseMs_.load(std::memory_order_relaxed);
        const float fb = fb_.load(std::memory_order_relaxed);
        const float spread = spread_.load(std::memory_order_relaxed);
        const float mix = mix_.load(std::memory_order_relaxed);
        const float unit = baseMs * 0.001f * srF;
        for (size_t i = 0; i < n; ++i) {
            const float t1 = delL_.readInterpolated(std::clamp(unit * 1.0f, 16.0f, 94000.0f));
            const float t2 = delR_.readInterpolated(std::clamp(unit * 1.5f * spread, 16.0f, 94000.0f));
            const float t3 = delL_.readInterpolated(std::clamp(unit * 2.0f * spread, 16.0f, 94000.0f));
            const float t4 = delR_.readInterpolated(std::clamp(unit * 3.0f * spread, 16.0f, 94000.0f));
            const float wL = t1 * 0.45f + t2 * 0.25f + t3 * 0.35f;
            const float wR = t2 * 0.45f + t3 * 0.25f + t4 * 0.35f;
            delL_.push(sanitizeAudio(inputs[0].audioOrCv[i] + t4 * fb));
            delR_.push(sanitizeAudio(inputs[1].audioOrCv[i] + t3 * fb));
            outputs[0].audioOrCv[i] = sanitizeAudio(inputs[0].audioOrCv[i] * (1.0f - mix) + wL * mix);
            outputs[1].audioOrCv[i] = sanitizeAudio(inputs[1].audioOrCv[i] * (1.0f - mix) + wR * mix);
        }
    }

private:
    double sr_ = 48000.0;
    std::atomic<float> baseMs_{180.0f}, fb_{0.38f}, spread_{1.0f}, mix_{0.38f};
    DelayLine delL_, delR_;
};

// 11. fx.phaser_allpass — 8-Stage Analog Optical Allpass Phaser with Feedback
class PhaserAllpassNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "fx.phaser_allpass"; }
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
            {"rateHz", "LFO Rate", 0.05f, 8.0f, 0.55f, 0.5f, "Hz"},
            {"depth", "Sweep Depth", 0.0f, 1.0f, 0.75f, 1.0f, ""},
            {"feedback", "Feedback", -0.85f, 0.85f, 0.45f, 1.0f, ""},
            {"mix", "Dry/Wet", 0.0f, 1.0f, 0.5f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double sr, size_t) override { sr_ = std::max(8000.0, sr); reset(); }
    void reset() noexcept override { apL_.fill(0.0f); apR_.fill(0.0f); fbL_ = 0.0f; fbR_ = 0.0f; lfo_ = 0.0f; }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) rate_.store(std::clamp(v, 0.05f, 8.0f), std::memory_order_relaxed);
        else if (idx == 1) depth_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
        else if (idx == 2) fb_.store(std::clamp(v, -0.85f, 0.85f), std::memory_order_relaxed);
        else if (idx == 3) mix_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        const float srF = static_cast<float>(sr_);
        const float rate = rate_.load(std::memory_order_relaxed);
        const float depth = depth_.load(std::memory_order_relaxed);
        const float fb = fb_.load(std::memory_order_relaxed);
        const float mix = mix_.load(std::memory_order_relaxed);
        for (size_t i = 0; i < n; ++i) {
            lfo_ += kTwoPi * rate / srF;
            if (lfo_ > kTwoPi) lfo_ -= kTwoPi;
            auto runChain = [&](float x, float phOff, std::array<float, 8>& z, float& fbState) noexcept {
                const float fc = 220.0f * std::pow(2.0f, (0.5f + 0.5f * std::sin(lfo_ + phOff)) * depth * 4.2f);
                const float g = std::tan(3.14159265f * std::clamp(fc / srF, 0.002f, 0.4f));
                const float a = (g - 1.0f) / (g + 1.0f);
                float v = x + fbState * fb;
                for (size_t s = 0; s < 8; ++s) {
                    const float y = -a * v + z[s];
                    z[s] = v + a * y;
                    v = y;
                }
                fbState = v;
                return v;
            };
            const float wL = runChain(inputs[0].audioOrCv[i], 0.0f, apL_, fbL_);
            const float wR = runChain(inputs[1].audioOrCv[i], 1.1f, apR_, fbR_);
            outputs[0].audioOrCv[i] = sanitizeAudio(inputs[0].audioOrCv[i] * (1.0f - mix) + wL * mix);
            outputs[1].audioOrCv[i] = sanitizeAudio(inputs[1].audioOrCv[i] * (1.0f - mix) + wR * mix);
        }
    }

private:
    double sr_ = 48000.0;
    std::atomic<float> rate_{0.55f}, depth_{0.75f}, fb_{0.45f}, mix_{0.5f};
    float lfo_ = 0.0f, fbL_ = 0.0f, fbR_ = 0.0f;
    std::array<float, 8> apL_{}, apR_{};
};

// 12. fx.rotary_speaker — Horn/Drum Crossover + Doppler + Stereo Mic Rotation
class RotarySpeakerNode final : public NodeProcessor {
public:
    RotarySpeakerNode() { hornDel_.reserve(2048); }
    const char* getTypeId() const noexcept override { return "fx.rotary_speaker"; }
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
            {"speed", "Speed (Slow/Fast)", 0.0f, 1.0f, 0.7f, 1.0f, ""},
            {"hornMix", "Horn Balance", 0.0f, 1.0f, 0.6f, 1.0f, ""},
            {"doppler", "Doppler Width", 0.0f, 1.0f, 0.65f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double sr, size_t) override { sr_ = std::max(8000.0, sr); lpBass_.setLowpass(sr_, 800.0f, 0.707f); hpHorn_.setHighpass(sr_, 800.0f, 0.707f); reset(); }
    void reset() noexcept override { hornDel_.clear(); lpBass_.reset(); hpHorn_.reset(); hornPh_ = 0.0f; drumPh_ = 0.0f; curSpeed_ = 0.7f; }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) speed_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
        else if (idx == 1) hornBal_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
        else if (idx == 2) doppler_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        const float srF = static_cast<float>(sr_);
        const float speed = speed_.load(std::memory_order_relaxed);
        const float hornBal = hornBal_.load(std::memory_order_relaxed);
        const float doppler = doppler_.load(std::memory_order_relaxed);
        for (size_t i = 0; i < n; ++i) {
            curSpeed_ = speed * 0.0005f + curSpeed_ * 0.9995f;
            const float hHz = 0.75f + curSpeed_ * 6.2f;
            const float dHz = 0.65f + curSpeed_ * 4.8f;
            hornPh_ += kTwoPi * hHz / srF; if (hornPh_ > kTwoPi) hornPh_ -= kTwoPi;
            drumPh_ += kTwoPi * dHz / srF; if (drumPh_ > kTwoPi) drumPh_ -= kTwoPi;

            const float mono = 0.5f * (inputs[0].audioOrCv[i] + inputs[1].audioOrCv[i]);
            const float low = lpBass_.process(mono);
            const float hi = hpHorn_.process(mono);
            hornDel_.push(hi);
            const float hL = hornDel_.readInterpolated(24.0f + (1.0f + std::sin(hornPh_)) * 18.0f * doppler) * (0.65f + 0.35f * std::cos(hornPh_));
            const float hR = hornDel_.readInterpolated(24.0f + (1.0f + std::sin(hornPh_ + 1.7f)) * 18.0f * doppler) * (0.65f + 0.35f * std::cos(hornPh_ + 1.7f));
            const float dL = low * (0.75f + 0.25f * std::sin(drumPh_));
            const float dR = low * (0.75f + 0.25f * std::sin(drumPh_ + 1.5f));

            outputs[0].audioOrCv[i] = sanitizeAudio(dL * (1.2f - hornBal * 0.5f) + hL * hornBal * 1.3f);
            outputs[1].audioOrCv[i] = sanitizeAudio(dR * (1.2f - hornBal * 0.5f) + hR * hornBal * 1.3f);
        }
    }

private:
    double sr_ = 48000.0;
    std::atomic<float> speed_{0.7f}, hornBal_{0.6f}, doppler_{0.65f};
    float curSpeed_ = 0.7f;
    float hornPh_ = 0.0f, drumPh_ = 0.0f;
    DelayLine hornDel_;
    BiquadCore lpBass_, hpHorn_;
};

} // namespace

template <typename NodeT, typename... Args>
void regSpecFx(NodeRegistry& reg, const char* id, const char* name, const char* cat, Args... args)
{
    NodeT proto(args...);
    auto ports = proto.getPorts();
    auto params = proto.getParameters();
    NodeMetadata meta{
        .typeId = id, .displayName = name, .category = cat,
        .ports = std::vector<PortDescriptor>(ports.begin(), ports.end()),
        .parameters = std::vector<ParameterDescriptor>(params.begin(), params.end()),
    };
    reg.registerNode(std::move(meta), [args...]() { return std::make_unique<NodeT>(args...); });
}

void register_fx_spectral_freeze_pro(NodeRegistry& reg) { regSpecFx<SpectralFxNode>(reg, "fx.spectral_freeze_pro", "Spectral Freeze Pro (STFT)", "Spectral FX", "fx.spectral_freeze_pro", StftSpectralEngine::Mode::Freeze, 0.0f, 0.9f); }
void register_fx_spectral_blur(NodeRegistry& reg)    { regSpecFx<SpectralFxNode>(reg, "fx.spectral_blur", "Spectral Blur", "Spectral FX", "fx.spectral_blur", StftSpectralEngine::Mode::Blur, 0.88f, 0.2f); }
void register_fx_spectral_gate(NodeRegistry& reg)    { regSpecFx<SpectralFxNode>(reg, "fx.spectral_gate", "Spectral Denoiser Gate", "Spectral FX", "fx.spectral_gate", StftSpectralEngine::Mode::Gate, 0.45f, 0.1f); }
void register_fx_spectral_shift(NodeRegistry& reg)   { regSpecFx<SpectralFxNode>(reg, "fx.spectral_shift", "Spectral Bin Shift", "Spectral FX", "fx.spectral_shift", StftSpectralEngine::Mode::BinShift, 0.35f, 0.0f); }
void register_fx_pitch_shifter_pro(NodeRegistry& reg){ regSpecFx<SpectralFxNode>(reg, "fx.pitch_shifter_pro", "Spectral Pitch Shifter", "Spectral FX", "fx.pitch_shifter_pro", StftSpectralEngine::Mode::PitchShift, 0.65f, 0.0f); }
void register_fx_vocoder_16(NodeRegistry& reg)       { reg.registerType<Vocoder16Node>("16-Band Vocoder", "Spectral FX"); }
void register_fx_bbd_delay(NodeRegistry& reg)        { regSpecFx<ModTapeDelayNode>(reg, "fx.bbd_delay", "Analog BBD Delay", "Delay & Modulation", "fx.bbd_delay", false); }
void register_fx_tape_echo(NodeRegistry& reg)        { regSpecFx<ModTapeDelayNode>(reg, "fx.tape_echo", "Space Tape Echo", "Delay & Modulation", "fx.tape_echo", true); }
void register_fx_granular_delay(NodeRegistry& reg)   { reg.registerType<GranularDelayNode>("Granular Cloud Delay", "Delay & Modulation"); }
void register_fx_multitap_delay(NodeRegistry& reg)   { reg.registerType<MultitapDelayNode>("Multitap Ping-Pong", "Delay & Modulation"); }
void register_fx_phaser_allpass(NodeRegistry& reg)   { reg.registerType<PhaserAllpassNode>("8-Stage Allpass Phaser", "Delay & Modulation"); }
void register_fx_rotary_speaker(NodeRegistry& reg)   { reg.registerType<RotarySpeakerNode>("Rotary Speaker Cab", "Delay & Modulation"); }

void registerSpectralAndTapeFxNodes6B(NodeRegistry& reg)
{
    register_fx_spectral_freeze_pro(reg);
    register_fx_spectral_blur(reg);
    register_fx_spectral_gate(reg);
    register_fx_spectral_shift(reg);
    register_fx_pitch_shifter_pro(reg);
    register_fx_vocoder_16(reg);
    register_fx_bbd_delay(reg);
    register_fx_tape_echo(reg);
    register_fx_granular_delay(reg);
    register_fx_multitap_delay(reg);
    register_fx_phaser_allpass(reg);
    register_fx_rotary_speaker(reg);
}

} // namespace plugit::nodes
