#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/SelectiveNodes.h"
#include "plugit/core/dsp/DynamicsAndTapeKernels.h"
#include "plugit/core/dsp/DspMath.h"
#include <algorithm>
#include <atomic>
#include <cmath>

namespace plugit::nodes {

using namespace plugit::core;
using namespace plugit::core::dsp;

namespace {

// 8. fx.deesser — Split-band dynamic sibilance reducer
class DeEsserNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "fx.deesser"; }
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
            {"freqHz", "Sibilance Hz", 3000.0f, 12000.0f, 6500.0f, 1.0f, "Hz"},
            {"threshDb", "Threshold", -42.0f, 0.0f, -20.0f, 1.0f, "dB"},
            {"range", "Max Reduction", 0.0f, 1.0f, 0.65f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double sr, size_t) override { sr_ = sr; appliedFreq_ = freq_.load(std::memory_order_relaxed); sibL_.setBandpass(sr, appliedFreq_, 2.0f); sibR_.setBandpass(sr, appliedFreq_, 2.0f); dyn_.prepare(sr); reset(); }
    void reset() noexcept override { sibL_.reset(); sibR_.reset(); dyn_.reset(); }
    uint32_t getLatencySamples() const noexcept override { return 16u; }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) freq_.store(std::clamp(v, 3000.0f, 12000.0f), std::memory_order_relaxed);
        else if (idx == 1) thresh_.store(std::clamp(v, -42.0f, 0.0f), std::memory_order_relaxed);
        else if (idx == 2) range_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        const float freq = freq_.load(std::memory_order_relaxed);
        const float thresh = thresh_.load(std::memory_order_relaxed);
        const float blend = std::clamp(range_.load(std::memory_order_relaxed), 0.0f, 1.0f);
        if (freq != appliedFreq_) {
            appliedFreq_ = freq;
            sibL_.setBandpass(sr_, freq, 2.0f);
            sibR_.setBandpass(sr_, freq, 2.0f);
        }
        for (size_t i = 0; i < n; ++i) {
            const float sL = sibL_.process(inputs[0].audioOrCv[i]);
            const float sR = sibR_.process(inputs[1].audioOrCv[i]);
            float oL = 0.0f, oR = 0.0f, gr = 0.0f;
            dyn_.processStereo(inputs[0].audioOrCv[i], inputs[1].audioOrCv[i], sL * 2.0f, sR * 2.0f,
                               oL, oR, thresh, 8.0f, 1.5f, 35.0f, 3.0f, false, false, 16, gr);
            outputs[0].audioOrCv[i] = sanitizeAudio(inputs[0].audioOrCv[i] * (1.0f - blend) + oL * blend);
            outputs[1].audioOrCv[i] = sanitizeAudio(inputs[1].audioOrCv[i] * (1.0f - blend) + oR * blend);
        }
    }

private:
    double sr_ = 48000.0;
    std::atomic<float> freq_{6500.0f}, thresh_{-20.0f}, range_{0.65f};
    float appliedFreq_ = 6500.0f;
    BiquadCore sibL_, sibR_;
    LookaheadDynamicsKernel dyn_;
};

// 9. fx.expander — Downward Gate / Expander with Lookahead
class ExpanderNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "fx.expander"; }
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
            {"threshDb", "Threshold", -72.0f, -6.0f, -40.0f, 1.0f, "dB"},
            {"ratio", "Ratio", 1.0f, 10.0f, 3.0f, 1.0f, ":1"},
            {"releaseMs", "Release", 10.0f, 500.0f, 120.0f, 1.0f, "ms"},
        };
        return kParams;
    }
    void prepare(double sr, size_t) override { dyn_.prepare(sr); reset(); }
    void reset() noexcept override { dyn_.reset(); }
    uint32_t getLatencySamples() const noexcept override { return 32u; }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) thresh_.store(std::clamp(v, -72.0f, -6.0f), std::memory_order_relaxed);
        else if (idx == 1) ratio_.store(std::clamp(v, 1.0f, 10.0f), std::memory_order_relaxed);
        else if (idx == 2) relMs_.store(std::clamp(v, 10.0f, 500.0f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        const float thresh = thresh_.load(std::memory_order_relaxed);
        const float ratio = ratio_.load(std::memory_order_relaxed);
        const float relMs = relMs_.load(std::memory_order_relaxed);
        float gr = 0.0f;
        for (size_t i = 0; i < n; ++i) {
            dyn_.processStereo(inputs[0].audioOrCv[i], inputs[1].audioOrCv[i],
                               inputs[0].audioOrCv[i], inputs[1].audioOrCv[i],
                               outputs[0].audioOrCv[i], outputs[1].audioOrCv[i],
                               thresh, ratio, 2.0f, relMs, 0.0f, false, true, 32, gr);
        }
    }

private:
    std::atomic<float> thresh_{-40.0f}, ratio_{3.0f}, relMs_{120.0f};
    LookaheadDynamicsKernel dyn_;
};

// 10. fx.brickwall_limiter — Mastering True-Peak Lookahead Brickwall Limiter
class BrickwallLimiterNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "fx.brickwall_limiter"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"inL", SignalType::Audio, false}, {"inR", SignalType::Audio, false},
            {"outL", SignalType::Audio, true}, {"outR", SignalType::Audio, true}, {"grCv", SignalType::CV, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"ceilingDb", "Ceiling", -6.0f, 0.0f, -0.3f, 1.0f, "dB"},
            {"gainDb", "Input Drive", 0.0f, 18.0f, 0.0f, 1.0f, "dB"},
            {"releaseMs", "Release", 5.0f, 400.0f, 65.0f, 1.0f, "ms"},
        };
        return kParams;
    }
    void prepare(double sr, size_t) override { dyn_.prepare(sr); reset(); }
    void reset() noexcept override { dyn_.reset(); }
    uint32_t getLatencySamples() const noexcept override { return 64u; }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) {
            const float c = std::clamp(v, -6.0f, 0.0f);
            ceilDb_.store(c, std::memory_order_relaxed);
            ceilLin_.store(dbToGain(c), std::memory_order_relaxed);
        } else if (idx == 1) inGain_.store(dbToGain(std::clamp(v, 0.0f, 18.0f)), std::memory_order_relaxed);
        else if (idx == 2) relMs_.store(std::clamp(v, 5.0f, 400.0f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        const float ceilDb = ceilDb_.load(std::memory_order_relaxed);
        const float ceilLin = ceilLin_.load(std::memory_order_relaxed);
        const float inGain = inGain_.load(std::memory_order_relaxed);
        const float relMs = relMs_.load(std::memory_order_relaxed);
        for (size_t i = 0; i < n; ++i) {
            const float sL = inputs[0].audioOrCv[i] * inGain;
            const float sR = inputs[1].audioOrCv[i] * inGain;
            float oL = 0.0f, oR = 0.0f, gr = 0.0f;
            dyn_.processStereo(sL, sR, sL, sR, oL, oR, ceilDb, 40.0f, 0.4f, relMs, 0.5f, false, false, 64, gr);
            outputs[0].audioOrCv[i] = sanitizeAudio(std::clamp(oL, -ceilLin, ceilLin));
            outputs[1].audioOrCv[i] = sanitizeAudio(std::clamp(oR, -ceilLin, ceilLin));
            outputs[2].audioOrCv[i] = std::clamp(-gr / 24.0f, 0.0f, 1.0f);
        }
    }

private:
    std::atomic<float> ceilDb_{-0.3f}, ceilLin_{0.966f}, inGain_{1.0f}, relMs_{65.0f};
    LookaheadDynamicsKernel dyn_;
};

// 11. fx.upward_comp — OTT-style Upward Quiet-Detail Compressor
class UpwardCompNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "fx.upward_comp"; }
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
            {"threshDb", "Threshold", -48.0f, -6.0f, -26.0f, 1.0f, "dB"},
            {"ratio", "Upward Ratio", 1.0f, 8.0f, 2.5f, 1.0f, ":1"},
            {"mix", "Amount", 0.0f, 1.0f, 0.65f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double sr, size_t) override { dyn_.prepare(sr); reset(); }
    void reset() noexcept override { dyn_.reset(); }
    uint32_t getLatencySamples() const noexcept override { return 32u; }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) thresh_.store(std::clamp(v, -48.0f, -6.0f), std::memory_order_relaxed);
        else if (idx == 1) ratio_.store(std::clamp(v, 1.0f, 8.0f), std::memory_order_relaxed);
        else if (idx == 2) mix_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        const float thresh = thresh_.load(std::memory_order_relaxed);
        const float ratio = ratio_.load(std::memory_order_relaxed);
        const float mix = mix_.load(std::memory_order_relaxed);
        float gr = 0.0f;
        for (size_t i = 0; i < n; ++i) {
            float oL = 0.0f, oR = 0.0f;
            dyn_.processStereo(inputs[0].audioOrCv[i], inputs[1].audioOrCv[i],
                               inputs[0].audioOrCv[i], inputs[1].audioOrCv[i],
                               oL, oR, thresh, ratio, 10.0f, 120.0f, 4.0f, true, false, 32, gr);
            outputs[0].audioOrCv[i] = sanitizeAudio(inputs[0].audioOrCv[i] * (1.0f - mix) + oL * mix);
            outputs[1].audioOrCv[i] = sanitizeAudio(inputs[1].audioOrCv[i] * (1.0f - mix) + oR * mix);
        }
    }

private:
    std::atomic<float> thresh_{-26.0f}, ratio_{2.5f}, mix_{0.65f};
    LookaheadDynamicsKernel dyn_;
};

// 12. fx.sidechain_ducker — Stereo Audio + Sidechain Key Input Ducker
class SidechainDuckerNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "fx.sidechain_ducker"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"inL", SignalType::Audio, false}, {"inR", SignalType::Audio, false},
            {"keyIn", SignalType::Audio, false},
            {"outL", SignalType::Audio, true}, {"outR", SignalType::Audio, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"threshDb", "Threshold", -48.0f, 0.0f, -24.0f, 1.0f, "dB"},
            {"ratio", "Ratio", 1.0f, 20.0f, 8.0f, 1.0f, ":1"},
            {"attackMs", "Attack", 0.5f, 50.0f, 3.0f, 1.0f, "ms"},
            {"releaseMs", "Release", 20.0f, 800.0f, 180.0f, 1.0f, "ms"},
        };
        return kParams;
    }
    void prepare(double sr, size_t) override { dyn_.prepare(sr); reset(); }
    void reset() noexcept override { dyn_.reset(); }
    uint32_t getLatencySamples() const noexcept override { return 16u; }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) thresh_.store(std::clamp(v, -48.0f, 0.0f), std::memory_order_relaxed);
        else if (idx == 1) ratio_.store(std::clamp(v, 1.0f, 20.0f), std::memory_order_relaxed);
        else if (idx == 2) att_.store(std::clamp(v, 0.5f, 50.0f), std::memory_order_relaxed);
        else if (idx == 3) rel_.store(std::clamp(v, 20.0f, 800.0f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        const float thresh = thresh_.load(std::memory_order_relaxed);
        const float ratio = ratio_.load(std::memory_order_relaxed);
        const float att = att_.load(std::memory_order_relaxed);
        const float rel = rel_.load(std::memory_order_relaxed);
        float gr = 0.0f;
        for (size_t i = 0; i < n; ++i) {
            const float k = inputs[2].audioOrCv[i];
            dyn_.processStereo(inputs[0].audioOrCv[i], inputs[1].audioOrCv[i], k, k,
                               outputs[0].audioOrCv[i], outputs[1].audioOrCv[i],
                               thresh, ratio, att, rel, 3.0f, false, false, 16, gr);
        }
    }

private:
    std::atomic<float> thresh_{-24.0f}, ratio_{8.0f}, att_{3.0f}, rel_{180.0f};
    LookaheadDynamicsKernel dyn_;
};

// 13. fx.auto_gain — RMS Automatic Gain Riding / Loudness Match
class AutoGainNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "fx.auto_gain"; }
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
            {"targetRmsDb", "Target RMS", -30.0f, -6.0f, -16.0f, 1.0f, "dB"},
            {"maxBoostDb", "Max Boost", 0.0f, 24.0f, 12.0f, 1.0f, "dB"},
        };
        return kParams;
    }
    void prepare(double sr, size_t) override { sr_ = sr; reset(); }
    void reset() noexcept override { rmsSq_ = 0.01f; gain_ = 1.0f; }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) targetLin_.store(dbToGain(std::clamp(v, -30.0f, -6.0f)), std::memory_order_relaxed);
        else if (idx == 1) maxGain_.store(dbToGain(std::clamp(v, 0.0f, 24.0f)), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        const float targetLin = targetLin_.load(std::memory_order_relaxed);
        const float maxGain = maxGain_.load(std::memory_order_relaxed);
        const float c = std::exp(-1.0f / std::max(1.0f, static_cast<float>(sr_) * 0.25f));
        for (size_t i = 0; i < n; ++i) {
            const float l = inputs[0].audioOrCv[i];
            const float r = inputs[1].audioOrCv[i];
            rmsSq_ = 0.5f * (l * l + r * r) * (1.0f - c) + rmsSq_ * c;
            const float cur = std::sqrt(std::max(1.0e-7f, rmsSq_));
            const float desired = (cur > 0.002f) ? std::clamp(targetLin / cur, 0.25f, maxGain) : 1.0f;
            gain_ = desired * 0.005f + gain_ * 0.995f;
            outputs[0].audioOrCv[i] = sanitizeAudio(l * gain_);
            outputs[1].audioOrCv[i] = sanitizeAudio(r * gain_);
        }
    }

private:
    double sr_ = 48000.0;
    std::atomic<float> targetLin_{0.158f}, maxGain_{3.98f};
    float rmsSq_ = 0.01f, gain_ = 1.0f;
};

// 14. fx.clipper_soft — Cubic / Hyperbolic Soft-Clipper with Variable Knee
class ClipperSoftNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "fx.clipper_soft"; }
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
            {"drive", "Drive", 1.0f, 12.0f, 1.5f, 1.0f, "x"},
            {"knee", "Softness", 0.0f, 1.0f, 0.5f, 1.0f, ""},
            {"ceiling", "Ceiling", 0.1f, 1.0f, 0.98f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double, size_t) override {}
    void reset() noexcept override {}
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) drv_.store(std::clamp(v, 1.0f, 12.0f), std::memory_order_relaxed);
        else if (idx == 1) knee_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
        else if (idx == 2) ceil_.store(std::clamp(v, 0.1f, 1.0f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        const float drv = drv_.load(std::memory_order_relaxed);
        const float knee = knee_.load(std::memory_order_relaxed);
        const float ceil = ceil_.load(std::memory_order_relaxed);
        for (size_t i = 0; i < n; ++i) {
            auto clip = [&](float x) noexcept {
                const float s = x * drv / ceil;
                const float hard = std::clamp(s, -1.0f, 1.0f);
                const float soft = std::tanh(s);
                return (hard * (1.0f - knee) + soft * knee) * ceil;
            };
            outputs[0].audioOrCv[i] = sanitizeAudio(clip(inputs[0].audioOrCv[i]));
            outputs[1].audioOrCv[i] = sanitizeAudio(clip(inputs[1].audioOrCv[i]));
        }
    }

private:
    std::atomic<float> drv_{1.5f}, knee_{0.5f}, ceil_{0.98f};
};

} // namespace

void register_fx_deesser(NodeRegistry& reg)           { reg.registerType<DeEsserNode>("De-Esser", "Dynamics"); }
void register_fx_expander(NodeRegistry& reg)          { reg.registerType<ExpanderNode>("Downward Expander", "Dynamics"); }
void register_fx_brickwall_limiter(NodeRegistry& reg) { reg.registerType<BrickwallLimiterNode>("Brickwall Limiter", "Dynamics"); }
void register_fx_upward_comp(NodeRegistry& reg)       { reg.registerType<UpwardCompNode>("Upward Compressor", "Dynamics"); }
void register_fx_sidechain_ducker(NodeRegistry& reg)  { reg.registerType<SidechainDuckerNode>("Sidechain Ducker", "Dynamics"); }
void register_fx_auto_gain(NodeRegistry& reg)         { reg.registerType<AutoGainNode>("Auto-Gain Rider", "Dynamics"); }
void register_fx_clipper_soft(NodeRegistry& reg)      { reg.registerType<ClipperSoftNode>("Soft Clipper", "Distortion"); }

void registerDistortionDynamicsNodes6BPart2(NodeRegistry& reg)
{
    register_fx_deesser(reg);
    register_fx_expander(reg);
    register_fx_brickwall_limiter(reg);
    register_fx_upward_comp(reg);
    register_fx_sidechain_ducker(reg);
    register_fx_auto_gain(reg);
    register_fx_clipper_soft(reg);
}

} // namespace plugit::nodes
