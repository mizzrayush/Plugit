#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/SelectiveNodes.h"
#include "plugit/core/dsp/Biquad.h"
#include "plugit/core/dsp/DelayLine.h"
#include "plugit/core/dsp/DspMath.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>

namespace plugit::nodes {
namespace {

using namespace plugit::core;

// 65. fx.bitcrusher
class BitcrusherNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "fx.bitcrusher"; }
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
            {"bits", "Bit Depth", 2.0f, 16.0f, 8.0f, 1.0f, "bit"},
            {"downsample", "Downsample", 1.0f, 32.0f, 4.0f, 0.5f, "x"},
            {"mix", "Mix", 0.0f, 1.0f, 1.0f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double, size_t) override { reset(); }
    void reset() noexcept override { hold_ = 0.0f; counter_ = 0; }
    void setParameter(uint32_t idx, float value) noexcept override
    {
        if (idx == 0) bits_.store(std::clamp(value, 1.5f, 24.0f), std::memory_order_relaxed);
        if (idx == 1) ds_.store(static_cast<int>(std::clamp(std::round(value), 1.0f, 64.0f)), std::memory_order_relaxed);
        if (idx == 2) mix_.store(std::clamp(value, 0.0f, 1.0f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const float levels = std::pow(2.0f, bits_.load(std::memory_order_relaxed) - 1.0f);
        const int ds = ds_.load(std::memory_order_relaxed);
        const float mix = mix_.load(std::memory_order_relaxed);
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        for (size_t i = 0; i < n; ++i) {
            const float x = inputs[0].audioOrCv[i];
            if (counter_ == 0) {
                hold_ = std::round(std::clamp(x, -1.0f, 1.0f) * levels) / levels;
            }
            if (++counter_ >= ds) counter_ = 0;
            outputs[0].audioOrCv[i] = x * (1.0f - mix) + hold_ * mix;
        }
    }

private:
    float hold_ = 0.0f;
    int counter_ = 0;
    std::atomic<float> bits_{8.0f}, mix_{1.0f};
    std::atomic<int> ds_{4};
};

// 66. fx.phaser
class PhaserNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "fx.phaser"; }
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
            {"rateHz", "Rate", 0.05f, 6.0f, 0.4f, 0.5f, "Hz"},
            {"feedback", "Feedback", -0.85f, 0.85f, 0.45f, 1.0f, ""},
            {"mix", "Mix", 0.0f, 1.0f, 0.5f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double sampleRate, size_t) override
    {
        invSr_ = 1.0 / std::max(1.0, sampleRate);
        for (auto& s : stages_) s.prepare(sampleRate);
        reset();
    }
    void reset() noexcept override { for (auto& s : stages_) s.reset(); fbState_ = 0.0f; phase_ = 0.0; }
    void setParameter(uint32_t idx, float value) noexcept override
    {
        if (idx == 0) rate_.store(std::clamp(value, 0.05f, 10.0f), std::memory_order_relaxed);
        if (idx == 1) fb_.store(std::clamp(value, -0.9f, 0.9f), std::memory_order_relaxed);
        if (idx == 2) mix_.store(std::clamp(value, 0.0f, 1.0f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const double dt = static_cast<double>(rate_.load(std::memory_order_relaxed)) * invSr_;
        const float fb = fb_.load(std::memory_order_relaxed);
        const float mix = mix_.load(std::memory_order_relaxed);
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);

        for (size_t i = 0; i < n; ++i) {
            const float lfo = 0.5f + 0.5f * std::sin(static_cast<float>(phase_ * dsp::kTwoPi));
            const float fc = 250.0f + lfo * 2400.0f;
            const float x = inputs[0].audioOrCv[i];
            float y = x + fbState_ * fb;
            for (size_t s = 0; s < 6; ++s) {
                stages_[s].setCoeffs(dsp::BiquadMode::Allpass, fc * (1.0f + 0.18f * static_cast<float>(s)), 0.707f, 0.0f);
                y = stages_[s].process(y);
            }
            fbState_ = dsp::sanitizeSample(y);
            outputs[0].audioOrCv[i] = x * (1.0f - mix) + 0.5f * (x + fbState_) * mix;
            phase_ += dt; if (phase_ >= 1.0) phase_ -= 1.0;
        }
    }

private:
    double invSr_ = 1.0 / 48000.0, phase_ = 0.0;
    std::array<dsp::Biquad, 6> stages_;
    float fbState_ = 0.0f;
    std::atomic<float> rate_{0.4f}, fb_{0.45f}, mix_{0.5f};
};

// 67. fx.flanger
class FlangerNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "fx.flanger"; }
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
            {"rateHz", "Rate", 0.05f, 5.0f, 0.35f, 0.5f, "Hz"},
            {"feedback", "Feedback", -0.9f, 0.9f, 0.6f, 1.0f, ""},
            {"mix", "Mix", 0.0f, 1.0f, 0.5f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double sampleRate, size_t) override
    {
        sampleRate_ = std::max(1.0, sampleRate);
        line_.prepare(static_cast<size_t>(sampleRate_ * 0.05));
        phase_ = 0.0;
    }
    void reset() noexcept override { line_.reset(); phase_ = 0.0; }
    void setParameter(uint32_t idx, float value) noexcept override
    {
        if (idx == 0) rate_.store(std::clamp(value, 0.05f, 10.0f), std::memory_order_relaxed);
        if (idx == 1) fb_.store(std::clamp(value, -0.92f, 0.92f), std::memory_order_relaxed);
        if (idx == 2) mix_.store(std::clamp(value, 0.0f, 1.0f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const double dt = static_cast<double>(rate_.load(std::memory_order_relaxed)) / sampleRate_;
        const float fb = fb_.load(std::memory_order_relaxed);
        const float mix = mix_.load(std::memory_order_relaxed);
        const float srMs = static_cast<float>(sampleRate_ * 0.001);
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);

        for (size_t i = 0; i < n; ++i) {
            const float lfo = 0.5f + 0.5f * std::sin(static_cast<float>(phase_ * dsp::kTwoPi));
            const float dSamp = (0.4f + lfo * 4.5f) * srMs;
            const float x = inputs[0].audioOrCv[i];
            const float wet = line_.readLinear(dSamp);
            line_.push(dsp::sanitizeSample(x + wet * fb));
            outputs[0].audioOrCv[i] = x * (1.0f - mix) + 0.5f * (x + wet) * mix;
            phase_ += dt; if (phase_ >= 1.0) phase_ -= 1.0;
        }
    }

private:
    double sampleRate_ = 48000.0, phase_ = 0.0;
    dsp::DelayLine line_;
    std::atomic<float> rate_{0.35f}, fb_{0.6f}, mix_{0.5f};
};

// 68. fx.tremolo
class TremoloNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "fx.tremolo"; }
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
            {"rateHz", "Rate", 0.2f, 20.0f, 4.0f, 0.5f, "Hz"},
            {"depth", "Depth", 0.0f, 1.0f, 0.65f, 1.0f, ""},
            {"stereoPhase", "Stereo", 0.0f, 1.0f, 0.5f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double sampleRate, size_t) override { invSr_ = 1.0 / std::max(1.0, sampleRate); }
    void reset() noexcept override { phase_ = 0.0; }
    void setParameter(uint32_t idx, float value) noexcept override
    {
        if (idx == 0) rate_.store(std::clamp(value, 0.1f, 30.0f), std::memory_order_relaxed);
        if (idx == 1) depth_.store(std::clamp(value, 0.0f, 1.0f), std::memory_order_relaxed);
        if (idx == 2) stereo_.store(std::clamp(value, 0.0f, 1.0f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const double dt = static_cast<double>(rate_.load(std::memory_order_relaxed)) * invSr_;
        const float dep = depth_.load(std::memory_order_relaxed);
        const float phOff = stereo_.load(std::memory_order_relaxed) * 0.5f;
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);

        for (size_t i = 0; i < n; ++i) {
            const float gL = 1.0f - dep * (0.5f + 0.5f * std::sin(static_cast<float>(phase_ * dsp::kTwoPi)));
            const float gR = 1.0f - dep * (0.5f + 0.5f * std::sin(static_cast<float>((phase_ + phOff) * dsp::kTwoPi)));
            outputs[0].audioOrCv[i] = inputs[0].audioOrCv[i] * gL;
            outputs[1].audioOrCv[i] = inputs[1].audioOrCv[i] * gR;
            phase_ += dt; if (phase_ >= 1.0) phase_ -= 1.0;
        }
    }

private:
    double invSr_ = 1.0 / 48000.0, phase_ = 0.0;
    std::atomic<float> rate_{4.0f}, depth_{0.65f}, stereo_{0.5f};
};

// 69. fx.ring_mod
class RingModNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "fx.ring_mod"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"in", SignalType::Audio, false},
            {"carrierIn", SignalType::Audio, false},
            {"out", SignalType::Audio, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"freqHz", "Internal Freq", 20.0f, 2000.0f, 180.0f, 0.35f, "Hz"},
            {"extMix", "Ext Carrier", 0.0f, 1.0f, 0.0f, 1.0f, ""},
            {"mix", "Dry/Wet", 0.0f, 1.0f, 0.8f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double sampleRate, size_t) override { invSr_ = 1.0 / std::max(1.0, sampleRate); }
    void reset() noexcept override { phase_ = 0.0; }
    void setParameter(uint32_t idx, float value) noexcept override
    {
        if (idx == 0) freq_.store(std::clamp(value, 1.0f, 8000.0f), std::memory_order_relaxed);
        if (idx == 1) extMix_.store(std::clamp(value, 0.0f, 1.0f), std::memory_order_relaxed);
        if (idx == 2) mix_.store(std::clamp(value, 0.0f, 1.0f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const double dt = static_cast<double>(freq_.load(std::memory_order_relaxed)) * invSr_;
        const float ext = extMix_.load(std::memory_order_relaxed);
        const float mix = mix_.load(std::memory_order_relaxed);
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);

        for (size_t i = 0; i < n; ++i) {
            const float intOsc = std::sin(static_cast<float>(phase_ * dsp::kTwoPi));
            const float car = intOsc * (1.0f - ext) + inputs[1].audioOrCv[i] * ext;
            const float x = inputs[0].audioOrCv[i];
            outputs[0].audioOrCv[i] = x * (1.0f - mix) + (x * car) * mix;
            phase_ += dt; if (phase_ >= 1.0) phase_ -= 1.0;
        }
    }

private:
    double invSr_ = 1.0 / 48000.0, phase_ = 0.0;
    std::atomic<float> freq_{180.0f}, extMix_{0.0f}, mix_{0.8f};
};

// 70. fx.limiter
class LimiterNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "fx.limiter"; }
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
            {"ceiling", "Ceiling", 0.1f, 1.0f, 0.95f, 1.0f, ""},
            {"releaseMs", "Release", 10.0f, 500.0f, 80.0f, 0.5f, "ms"},
        };
        return kParams;
    }
    void prepare(double sampleRate, size_t) override { sampleRate_ = std::max(1.0, sampleRate); gain_ = 1.0f; }
    void reset() noexcept override { gain_ = 1.0f; }
    void setParameter(uint32_t idx, float value) noexcept override
    {
        if (idx == 0) ceil_.store(std::clamp(value, 0.05f, 1.0f), std::memory_order_relaxed);
        if (idx == 1) relMs_.store(std::clamp(value, 5.0f, 1000.0f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const float c = ceil_.load(std::memory_order_relaxed);
        const float relC = 1.0f - std::exp(-1.0f / std::max(1.0f, relMs_.load(std::memory_order_relaxed) * 0.001f * static_cast<float>(sampleRate_)));
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);

        float maxPk = 0.0f;
        float minGain = 1.0f;
        for (size_t i = 0; i < n; ++i) {
            const float l = inputs[0].audioOrCv[i];
            const float r = inputs[1].audioOrCv[i];
            const float peak = std::max(std::abs(l), std::abs(r));
            const float targetG = (peak > c) ? (c / peak) : 1.0f;
            gain_ = (targetG < gain_) ? targetG : (gain_ + relC * (targetG - gain_));
            outputs[0].audioOrCv[i] = std::clamp(l * gain_, -c, c);
            outputs[1].audioOrCv[i] = std::clamp(r * gain_, -c, c);
            maxPk = std::max(maxPk, peak);
            minGain = std::min(minGain, gain_);
        }
        lastInDb_.store(dsp::gainToDb(std::max(1.0e-4f, maxPk)), std::memory_order_relaxed);
        lastGrDb_.store(dsp::gainToDb(std::max(1.0e-4f, minGain)), std::memory_order_relaxed);
    }
    bool readVisualTelemetry(NodeVisualTelemetry& out) const noexcept override
    {
        out.primaryValue = lastInDb_.load(std::memory_order_relaxed);
        out.secondaryValue = lastGrDb_.load(std::memory_order_relaxed);
        return true;
    }

private:
    double sampleRate_ = 48000.0;
    float gain_ = 1.0f;
    std::atomic<float> ceil_{0.95f}, relMs_{80.0f};
    std::atomic<float> lastInDb_{-48.0f}, lastGrDb_{0.0f};
};

// 71. fx.gate
class NoiseGateNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "fx.gate"; }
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
            {"threshDb", "Threshold", -72.0f, -6.0f, -40.0f, 1.0f, "dB"},
            {"releaseMs", "Release", 10.0f, 800.0f, 100.0f, 0.5f, "ms"},
        };
        return kParams;
    }
    void prepare(double sampleRate, size_t) override { sampleRate_ = std::max(1.0, sampleRate); env_ = 0.0f; gateGain_ = 0.0f; }
    void reset() noexcept override { env_ = 0.0f; gateGain_ = 0.0f; }
    void setParameter(uint32_t idx, float value) noexcept override
    {
        if (idx == 0) threshDb_.store(std::clamp(value, -80.0f, 0.0f), std::memory_order_relaxed);
        if (idx == 1) relMs_.store(std::clamp(value, 5.0f, 2000.0f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const float thr = dsp::dbToGain(threshDb_.load(std::memory_order_relaxed));
        const float relC = 1.0f - std::exp(-1.0f / std::max(1.0f, relMs_.load(std::memory_order_relaxed) * 0.001f * static_cast<float>(sampleRate_)));
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        for (size_t i = 0; i < n; ++i) {
            const float x = inputs[0].audioOrCv[i];
            const float ax = std::abs(x);
            env_ = (ax > env_) ? ax : (env_ + relC * (ax - env_));
            const float target = (env_ >= thr) ? 1.0f : 0.0f;
            gateGain_ += ((target > gateGain_) ? 0.05f : relC) * (target - gateGain_);
            outputs[0].audioOrCv[i] = x * gateGain_;
        }
    }

private:
    double sampleRate_ = 48000.0;
    float env_ = 0.0f, gateGain_ = 0.0f;
    std::atomic<float> threshDb_{-40.0f}, relMs_{100.0f};
};

// 72. fx.stereo_enhancer (Haas delay stereoizer)
class StereoEnhancerNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "fx.stereo_enhancer"; }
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
            {"delayMs", "Haas Delay", 0.0f, 25.0f, 8.0f, 1.0f, "ms"},
            {"amount", "Mix", 0.0f, 1.0f, 0.5f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double sampleRate, size_t) override
    {
        sampleRate_ = std::max(1.0, sampleRate);
        delayR_.prepare(static_cast<size_t>(sampleRate_ * 0.05));
    }
    void reset() noexcept override { delayR_.reset(); }
    void setParameter(uint32_t idx, float value) noexcept override
    {
        if (idx == 0) delayMs_.store(std::clamp(value, 0.0f, 35.0f), std::memory_order_relaxed);
        if (idx == 1) amt_.store(std::clamp(value, 0.0f, 1.0f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const float dSamp = delayMs_.load(std::memory_order_relaxed) * 0.001f * static_cast<float>(sampleRate_);
        const float amt = amt_.load(std::memory_order_relaxed);
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        for (size_t i = 0; i < n; ++i) {
            const float l = inputs[0].audioOrCv[i];
            const float r = inputs[1].audioOrCv[i];
            delayR_.push(r);
            const float dR = delayR_.readLinear(dSamp);
            outputs[0].audioOrCv[i] = l;
            outputs[1].audioOrCv[i] = r * (1.0f - amt) + dR * amt;
        }
    }

private:
    double sampleRate_ = 48000.0;
    dsp::DelayLine delayR_;
    std::atomic<float> delayMs_{8.0f}, amt_{0.5f};
};

} // namespace

void register_fx_bitcrusher(NodeRegistry& r) { r.registerType<BitcrusherNode>("Bitcrusher", "Effects"); }
void register_fx_phaser(NodeRegistry& r) { r.registerType<PhaserNode>("6-Stage Phaser", "Effects"); }
void register_fx_flanger(NodeRegistry& r) { r.registerType<FlangerNode>("Flanger", "Effects"); }
void register_fx_tremolo(NodeRegistry& r) { r.registerType<TremoloNode>("Stereo Tremolo", "Effects"); }
void register_fx_ring_mod(NodeRegistry& r) { r.registerType<RingModNode>("Ring Modulator", "Effects"); }
void register_fx_limiter(NodeRegistry& r) { r.registerType<LimiterNode>("Peak Limiter", "Effects"); }
void register_fx_gate(NodeRegistry& r) { r.registerType<NoiseGateNode>("Noise Gate", "Effects"); }
void register_fx_stereo_enhancer(NodeRegistry& r) { r.registerType<StereoEnhancerNode>("Haas Stereoizer", "Effects"); }

void registerEffectNodes2(NodeRegistry& registry)
{
    register_fx_bitcrusher(registry);
    register_fx_phaser(registry);
    register_fx_flanger(registry);
    register_fx_tremolo(registry);
    register_fx_ring_mod(registry);
    register_fx_limiter(registry);
    register_fx_gate(registry);
    register_fx_stereo_enhancer(registry);
}

} // namespace plugit::nodes
