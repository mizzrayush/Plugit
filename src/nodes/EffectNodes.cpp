#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/SelectiveNodes.h"
#include "plugit/core/dsp/DelayLine.h"
#include "plugit/core/dsp/DspMath.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>

namespace plugit::nodes {
namespace {

using namespace plugit::core;

// 27. fx.delay
class StereoDelayNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "fx.delay"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"inL", SignalType::Audio, false},
            {"inR", SignalType::Audio, false},
            {"outL", SignalType::Audio, true},
            {"outR", SignalType::Audio, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"timeMs", "Delay Time", 1.0f, 2000.0f, 320.0f, 0.4f, "ms"},
            {"feedback", "Feedback", 0.0f, 0.95f, 0.4f, 1.0f, ""},
            {"mix", "Dry/Wet", 0.0f, 1.0f, 0.35f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double sampleRate, size_t) override
    {
        sampleRate_ = std::max(1.0, sampleRate);
        const size_t maxSamples = static_cast<size_t>(sampleRate_ * 2.1);
        delL_.prepare(maxSamples);
        delR_.prepare(maxSamples);
    }
    void reset() noexcept override { delL_.reset(); delR_.reset(); }
    void setParameter(uint32_t idx, float value) noexcept override
    {
        if (idx == 0) timeMs_.store(std::clamp(value, 1.0f, 2000.0f), std::memory_order_relaxed);
        if (idx == 1) fb_.store(std::clamp(value, 0.0f, 0.95f), std::memory_order_relaxed);
        if (idx == 2) mix_.store(std::clamp(value, 0.0f, 1.0f), std::memory_order_relaxed);
    }

    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const float dSamples = timeMs_.load(std::memory_order_relaxed) * 0.001f * static_cast<float>(sampleRate_);
        const float fb = fb_.load(std::memory_order_relaxed);
        const float mix = mix_.load(std::memory_order_relaxed);
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);

        for (size_t i = 0; i < n; ++i) {
            const float inL = inputs[0].audioOrCv[i];
            const float inR = inputs[1].audioOrCv[i];
            const float wetL = delL_.readLinear(dSamples);
            const float wetR = delR_.readLinear(dSamples * 1.03f);
            delL_.push(dsp::sanitizeSample(inL + wetL * fb));
            delR_.push(dsp::sanitizeSample(inR + wetR * fb));
            outputs[0].audioOrCv[i] = inL * (1.0f - mix) + wetL * mix;
            outputs[1].audioOrCv[i] = inR * (1.0f - mix) + wetR * mix;
        }
    }

private:
    double sampleRate_ = 48000.0;
    dsp::DelayLine delL_, delR_;
    std::atomic<float> timeMs_{320.0f}, fb_{0.4f}, mix_{0.35f};
};

// 28. fx.reverb (4-comb + 2-allpass Schroeder stereo reverb)
class ReverbNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "fx.reverb"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"inL", SignalType::Audio, false},
            {"inR", SignalType::Audio, false},
            {"outL", SignalType::Audio, true},
            {"outR", SignalType::Audio, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"size", "Room Size", 0.1f, 0.95f, 0.7f, 1.0f, ""},
            {"damp", "Damping", 0.0f, 0.9f, 0.35f, 1.0f, ""},
            {"mix", "Dry/Wet", 0.0f, 1.0f, 0.3f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double sampleRate, size_t) override
    {
        const double scale = std::max(1.0, sampleRate) / 48000.0;
        static constexpr double kCombMs[4] = {29.7, 37.1, 41.1, 43.7};
        static constexpr double kApMs[2] = {5.0, 1.7};
        for (size_t c = 0; c < 4; ++c) {
            combLen_[c] = std::max(8.0f, static_cast<float>(kCombMs[c] * 48.0 * scale));
            combL_[c].prepare(static_cast<size_t>(combLen_[c]) + 16);
            combR_[c].prepare(static_cast<size_t>(combLen_[c]) + 32);
            lpL_[c] = lpR_[c] = 0.0f;
        }
        for (size_t a = 0; a < 2; ++a) {
            apLen_[a] = std::max(4.0f, static_cast<float>(kApMs[a] * 48.0 * scale));
            apL_[a].prepare(static_cast<size_t>(apLen_[a]) + 8);
            apR_[a].prepare(static_cast<size_t>(apLen_[a]) + 8);
        }
    }
    void reset() noexcept override
    {
        for (size_t c = 0; c < 4; ++c) {
            combL_[c].reset(); combR_[c].reset();
            lpL_[c] = lpR_[c] = 0.0f;
        }
        for (size_t a = 0; a < 2; ++a) {
            apL_[a].reset(); apR_[a].reset();
        }
    }
    void setParameter(uint32_t idx, float value) noexcept override
    {
        if (idx == 0) size_.store(std::clamp(value, 0.1f, 0.96f), std::memory_order_relaxed);
        if (idx == 1) damp_.store(std::clamp(value, 0.0f, 0.9f), std::memory_order_relaxed);
        if (idx == 2) mix_.store(std::clamp(value, 0.0f, 1.0f), std::memory_order_relaxed);
    }

    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const float fb = size_.load(std::memory_order_relaxed);
        const float dmp = damp_.load(std::memory_order_relaxed);
        const float mix = mix_.load(std::memory_order_relaxed);
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);

        for (size_t i = 0; i < n; ++i) {
            const float inL = inputs[0].audioOrCv[i];
            const float inR = inputs[1].audioOrCv[i];
            const float mono = (inL + inR) * 0.25f;

            float sumL = 0.0f, sumR = 0.0f;
            for (size_t c = 0; c < 4; ++c) {
                const float yL = combL_[c].readLinear(combLen_[c]);
                lpL_[c] = yL * (1.0f - dmp) + lpL_[c] * dmp;
                combL_[c].push(dsp::sanitizeSample(mono + lpL_[c] * fb));
                sumL += yL;

                const float yR = combR_[c].readLinear(combLen_[c] + 11.0f);
                lpR_[c] = yR * (1.0f - dmp) + lpR_[c] * dmp;
                combR_[c].push(dsp::sanitizeSample(mono + lpR_[c] * fb));
                sumR += yR;
            }

            for (size_t a = 0; a < 2; ++a) {
                const float dL = apL_[a].readLinear(apLen_[a]);
                const float vL = sumL + dL * 0.5f;
                apL_[a].push(dsp::sanitizeSample(vL));
                sumL = dL - vL * 0.5f;

                const float dR = apR_[a].readLinear(apLen_[a]);
                const float vR = sumR + dR * 0.5f;
                apR_[a].push(dsp::sanitizeSample(vR));
                sumR = dR - vR * 0.5f;
            }

            outputs[0].audioOrCv[i] = inL * (1.0f - mix) + sumL * 0.35f * mix;
            outputs[1].audioOrCv[i] = inR * (1.0f - mix) + sumR * 0.35f * mix;
        }
    }

private:
    std::array<dsp::DelayLine, 4> combL_, combR_;
    std::array<dsp::DelayLine, 2> apL_, apR_;
    std::array<float, 4> combLen_{}, lpL_{}, lpR_{};
    std::array<float, 2> apLen_{};
    std::atomic<float> size_{0.7f}, damp_{0.35f}, mix_{0.3f};
};

// 29. fx.chorus
class ChorusNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "fx.chorus"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"inL", SignalType::Audio, false},
            {"inR", SignalType::Audio, false},
            {"outL", SignalType::Audio, true},
            {"outR", SignalType::Audio, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"rateHz", "Rate", 0.05f, 8.0f, 0.8f, 0.5f, "Hz"},
            {"depthMs", "Depth", 0.5f, 15.0f, 4.0f, 1.0f, "ms"},
            {"mix", "Mix", 0.0f, 1.0f, 0.5f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double sampleRate, size_t) override
    {
        sampleRate_ = std::max(1.0, sampleRate);
        const size_t cap = static_cast<size_t>(sampleRate_ * 0.1);
        delL_.prepare(cap);
        delR_.prepare(cap);
    }
    void reset() noexcept override { delL_.reset(); delR_.reset(); phase_ = 0.0; }
    void setParameter(uint32_t idx, float value) noexcept override
    {
        if (idx == 0) rateHz_.store(std::clamp(value, 0.05f, 10.0f), std::memory_order_relaxed);
        if (idx == 1) depthMs_.store(std::clamp(value, 0.1f, 20.0f), std::memory_order_relaxed);
        if (idx == 2) mix_.store(std::clamp(value, 0.0f, 1.0f), std::memory_order_relaxed);
    }

    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const double dt = static_cast<double>(rateHz_.load(std::memory_order_relaxed)) / sampleRate_;
        const float depthSamp = depthMs_.load(std::memory_order_relaxed) * 0.001f * static_cast<float>(sampleRate_);
        const float baseSamp = 0.012f * static_cast<float>(sampleRate_);
        const float mix = mix_.load(std::memory_order_relaxed);
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);

        for (size_t i = 0; i < n; ++i) {
            const float lfoL = 0.5f + 0.5f * std::sin(static_cast<float>(phase_ * dsp::kTwoPi));
            const float lfoR = 0.5f + 0.5f * std::cos(static_cast<float>(phase_ * dsp::kTwoPi));
            const float inL = inputs[0].audioOrCv[i];
            const float inR = inputs[1].audioOrCv[i];
            delL_.push(inL);
            delR_.push(inR);
            const float wetL = delL_.readLinear(baseSamp + lfoL * depthSamp);
            const float wetR = delR_.readLinear(baseSamp + lfoR * depthSamp);
            outputs[0].audioOrCv[i] = inL * (1.0f - mix) + wetL * mix;
            outputs[1].audioOrCv[i] = inR * (1.0f - mix) + wetR * mix;
            phase_ += dt;
            if (phase_ >= 1.0) phase_ -= 1.0;
        }
    }

private:
    double sampleRate_ = 48000.0;
    double phase_ = 0.0;
    dsp::DelayLine delL_, delR_;
    std::atomic<float> rateHz_{0.8f}, depthMs_{4.0f}, mix_{0.5f};
};

// 30. fx.saturator
class SaturatorNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "fx.saturator"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"in", SignalType::Audio, false},
            {"out", SignalType::Audio, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"mode", "Mode", 0.0f, 2.0f, 0.0f, 1.0f, ""}, // 0=Soft(Tanh), 1=HardClip, 2=Wavefold
            {"drive", "Drive", 1.0f, 20.0f, 2.0f, 0.5f, ""},
            {"mix", "Mix", 0.0f, 1.0f, 1.0f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double, size_t) override {}
    void reset() noexcept override {}
    void setParameter(uint32_t idx, float value) noexcept override
    {
        if (idx == 0) mode_.store(static_cast<int>(std::clamp(value, 0.0f, 2.0f)), std::memory_order_relaxed);
        if (idx == 1) drive_.store(std::clamp(value, 0.5f, 30.0f), std::memory_order_relaxed);
        if (idx == 2) mix_.store(std::clamp(value, 0.0f, 1.0f), std::memory_order_relaxed);
    }

    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const int mode = mode_.load(std::memory_order_relaxed);
        const float drv = drive_.load(std::memory_order_relaxed);
        const float mix = mix_.load(std::memory_order_relaxed);
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);

        for (size_t i = 0; i < n; ++i) {
            const float x = inputs[0].audioOrCv[i];
            const float xd = x * drv;
            float wet = xd;
            if (mode == 0) wet = dsp::fastTanh(xd);
            else if (mode == 1) wet = std::clamp(xd, -1.0f, 1.0f);
            else wet = dsp::wavefold(xd);
            outputs[0].audioOrCv[i] = x * (1.0f - mix) + wet * mix;
        }
    }

private:
    std::atomic<int> mode_{0};
    std::atomic<float> drive_{2.0f}, mix_{1.0f};
};

// 31. fx.compressor
class CompressorNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "fx.compressor"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"in", SignalType::Audio, false},
            {"sidechain", SignalType::Audio, false},
            {"out", SignalType::Audio, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"threshDb", "Threshold", -48.0f, 0.0f, -18.0f, 1.0f, "dB"},
            {"ratio", "Ratio", 1.0f, 20.0f, 4.0f, 0.5f, ":1"},
            {"attackMs", "Attack", 0.5f, 100.0f, 10.0f, 0.5f, "ms"},
            {"releaseMs", "Release", 10.0f, 1000.0f, 120.0f, 0.5f, "ms"},
            {"makeupDb", "Makeup", 0.0f, 24.0f, 0.0f, 1.0f, "dB"},
        };
        return kParams;
    }
    void prepare(double sampleRate, size_t) override { sampleRate_ = std::max(1.0, sampleRate); env_ = 0.0f; }
    void reset() noexcept override { env_ = 0.0f; }
    void setParameter(uint32_t idx, float value) noexcept override
    {
        if (idx == 0) threshDb_.store(std::clamp(value, -60.0f, 0.0f), std::memory_order_relaxed);
        if (idx == 1) ratio_.store(std::clamp(value, 1.0f, 20.0f), std::memory_order_relaxed);
        if (idx == 2) atkMs_.store(std::clamp(value, 0.1f, 500.0f), std::memory_order_relaxed);
        if (idx == 3) relMs_.store(std::clamp(value, 5.0f, 2000.0f), std::memory_order_relaxed);
        if (idx == 4) makeupDb_.store(std::clamp(value, -12.0f, 24.0f), std::memory_order_relaxed);
    }

    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const float thresh = threshDb_.load(std::memory_order_relaxed);
        const float ratio = ratio_.load(std::memory_order_relaxed);
        const float aC = 1.0f - std::exp(-1.0f / std::max(1.0f, atkMs_.load(std::memory_order_relaxed) * 0.001f * static_cast<float>(sampleRate_)));
        const float rC = 1.0f - std::exp(-1.0f / std::max(1.0f, relMs_.load(std::memory_order_relaxed) * 0.001f * static_cast<float>(sampleRate_)));
        const float makeup = dsp::dbToGain(makeupDb_.load(std::memory_order_relaxed));
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);

        float peakInDb = -48.0f;
        float maxGrDb = 0.0f;
        for (size_t i = 0; i < n; ++i) {
            const float x = inputs[0].audioOrCv[i];
            const float sc = std::max(std::abs(x), std::abs(inputs[1].audioOrCv[i]));
            env_ += ((sc > env_) ? aC : rC) * (sc - env_);
            const float envDb = dsp::gainToDb(env_);
            float grDb = 0.0f;
            if (envDb > thresh)
                grDb = (thresh - envDb) * (1.0f - 1.0f / ratio);
            outputs[0].audioOrCv[i] = x * dsp::dbToGain(grDb) * makeup;
            peakInDb = std::max(peakInDb, envDb);
            maxGrDb = std::min(maxGrDb, grDb);
        }
        lastInDb_.store(peakInDb, std::memory_order_relaxed);
        lastGrDb_.store(maxGrDb, std::memory_order_relaxed);
    }
    bool readVisualTelemetry(NodeVisualTelemetry& out) const noexcept override
    {
        out.primaryValue = lastInDb_.load(std::memory_order_relaxed);
        out.secondaryValue = lastGrDb_.load(std::memory_order_relaxed);
        return true;
    }

private:
    double sampleRate_ = 48000.0;
    float env_ = 0.0f;
    std::atomic<float> threshDb_{-18.0f}, ratio_{4.0f}, atkMs_{10.0f}, relMs_{120.0f}, makeupDb_{0.0f};
    std::atomic<float> lastInDb_{-48.0f}, lastGrDb_{0.0f};
};

} // namespace

void register_fx_delay(NodeRegistry& r) { r.registerType<StereoDelayNode>("Stereo Delay", "Effects"); }
void register_fx_reverb(NodeRegistry& r) { r.registerType<ReverbNode>("Algorithmic Reverb", "Effects"); }
void register_fx_chorus(NodeRegistry& r) { r.registerType<ChorusNode>("Stereo Chorus", "Effects"); }
void register_fx_saturator(NodeRegistry& r) { r.registerType<SaturatorNode>("Saturator / Shaper", "Effects"); }
void register_fx_compressor(NodeRegistry& r) { r.registerType<CompressorNode>("VCA Compressor", "Effects"); }

void registerEffectNodes(NodeRegistry& registry)
{
    register_fx_delay(registry);
    register_fx_reverb(registry);
    register_fx_chorus(registry);
    register_fx_saturator(registry);
    register_fx_compressor(registry);
}

} // namespace plugit::nodes
