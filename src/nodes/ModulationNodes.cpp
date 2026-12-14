#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/SelectiveNodes.h"
#include "plugit/core/dsp/AdsrEnvelope.h"
#include "plugit/core/dsp/DspMath.h"
#include <algorithm>
#include <atomic>
#include <cmath>

namespace plugit::nodes {
namespace {

using namespace plugit::core;

// 14. mod.adsr
class AdsrNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "mod.adsr"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"gateCv", SignalType::CV, false},
            {"envOut", SignalType::CV, true},
            {"eocData", SignalType::Data, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"attack", "Attack", 0.001f, 5.0f, 0.01f, 0.4f, "s"},
            {"decay", "Decay", 0.001f, 5.0f, 0.2f, 0.4f, "s"},
            {"sustain", "Sustain", 0.0f, 1.0f, 0.7f, 1.0f, ""},
            {"release", "Release", 0.001f, 8.0f, 0.3f, 0.4f, "s"},
        };
        return kParams;
    }
    void prepare(double sampleRate, size_t) override { env_.prepare(sampleRate); }
    void reset() noexcept override { env_.reset(); }
    void setParameter(uint32_t idx, float value) noexcept override
    {
        if (idx == 0) a_.store(std::clamp(value, 0.001f, 10.0f), std::memory_order_relaxed);
        if (idx == 1) d_.store(std::clamp(value, 0.001f, 10.0f), std::memory_order_relaxed);
        if (idx == 2) s_.store(std::clamp(value, 0.0f, 1.0f), std::memory_order_relaxed);
        if (idx == 3) r_.store(std::clamp(value, 0.001f, 20.0f), std::memory_order_relaxed);
    }

    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        env_.setParams(a_.load(std::memory_order_relaxed), d_.load(std::memory_order_relaxed),
                       s_.load(std::memory_order_relaxed), r_.load(std::memory_order_relaxed));
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        size_t eocCount = 0;
        for (size_t i = 0; i < n; ++i) {
            bool eoc = false;
            outputs[0].audioOrCv[i] = env_.process(inputs[0].audioOrCv[i] >= 0.5f, eoc);
            if (eoc && eocCount < outputs[1].dataEvents.size()) {
                outputs[1].dataEvents[eocCount++] = DataAtom{DataAtom::Kind::Bang, 1.0, static_cast<uint32_t>(i)};
            }
        }
        *outputs[1].dataCount = eocCount;
        if (n > 0) teleLvl_.store(outputs[0].audioOrCv[n - 1], std::memory_order_relaxed);
    }
    bool readVisualTelemetry(NodeVisualTelemetry& out) const noexcept override
    {
        out.primaryValue = teleLvl_.load(std::memory_order_relaxed);
        out.stage = (out.primaryValue > 0.001f) ? 1 : 0;
        return true;
    }

private:
    dsp::AdsrEnvelope env_;
    std::atomic<float> a_{0.01f}, d_{0.2f}, s_{0.7f}, r_{0.3f};
    std::atomic<float> teleLvl_{0.0f};
};

// 15. mod.ar
class ArNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "mod.ar"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"trigCv", SignalType::CV, false},
            {"envOut", SignalType::CV, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"attack", "Attack", 0.001f, 4.0f, 0.005f, 0.4f, "s"},
            {"release", "Release", 0.001f, 6.0f, 0.25f, 0.4f, "s"},
        };
        return kParams;
    }
    void prepare(double sampleRate, size_t) override
    {
        sampleRate_ = std::max(1.0, sampleRate);
        reset();
    }
    void reset() noexcept override { level_ = 0.0f; rising_ = false; prevTrig_ = false; }
    void setParameter(uint32_t idx, float value) noexcept override
    {
        if (idx == 0) a_.store(std::clamp(value, 0.001f, 10.0f), std::memory_order_relaxed);
        if (idx == 1) r_.store(std::clamp(value, 0.001f, 10.0f), std::memory_order_relaxed);
    }

    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const float aRate = 1.0f - std::exp(-3.5f / std::max(1.0f, a_.load(std::memory_order_relaxed) * static_cast<float>(sampleRate_)));
        const float rRate = 1.0f - std::exp(-3.5f / std::max(1.0f, r_.load(std::memory_order_relaxed) * static_cast<float>(sampleRate_)));
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        for (size_t i = 0; i < n; ++i) {
            const bool trig = inputs[0].audioOrCv[i] >= 0.5f;
            if (trig && !prevTrig_)
                rising_ = true;
            prevTrig_ = trig;
            if (rising_) {
                level_ += aRate * (1.1f - level_);
                if (level_ >= 1.0f) {
                    level_ = 1.0f;
                    rising_ = false;
                }
            } else {
                level_ -= rRate * level_;
                if (level_ < 1.0e-5f) level_ = 0.0f;
            }
            outputs[0].audioOrCv[i] = level_;
        }
    }

private:
    double sampleRate_ = 48000.0;
    float level_ = 0.0f;
    bool rising_ = false;
    bool prevTrig_ = false;
    std::atomic<float> a_{0.005f}, r_{0.25f};
};

// 16. mod.lfo
class LfoNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "mod.lfo"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"rateCv", SignalType::CV, false},
            {"resetCv", SignalType::CV, false},
            {"out", SignalType::CV, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"shape", "Shape", 0.0f, 4.0f, 0.0f, 1.0f, ""}, // Sine, Tri, Saw, Square, S&H
            {"rateHz", "Rate", 0.05f, 40.0f, 2.0f, 0.4f, "Hz"},
            {"depth", "Depth", 0.0f, 1.0f, 1.0f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double sampleRate, size_t) override { invSr_ = 1.0 / std::max(1.0, sampleRate); }
    void reset() noexcept override { phase_ = 0.0; prevReset_ = false; held_ = 0.0f; }
    void setParameter(uint32_t idx, float value) noexcept override
    {
        if (idx == 0) shape_.store(static_cast<int>(std::clamp(value, 0.0f, 4.0f)), std::memory_order_relaxed);
        if (idx == 1) rateHz_.store(std::clamp(value, 0.01f, 100.0f), std::memory_order_relaxed);
        if (idx == 2) depth_.store(std::clamp(value, 0.0f, 1.0f), std::memory_order_relaxed);
    }

    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        if (ctx.deterministicSeed != 0 && ctx.deterministicSeed != appliedSeed_) {
            appliedSeed_ = ctx.deterministicSeed;
            rng_.state = (ctx.deterministicSeed ^ 0x51A7BEEFu) | 1u;
        }
        const int shp = shape_.load(std::memory_order_relaxed);
        const float rate = rateHz_.load(std::memory_order_relaxed);
        const float depth = depth_.load(std::memory_order_relaxed);
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);

        for (size_t i = 0; i < n; ++i) {
            const bool rst = inputs[1].audioOrCv[i] >= 0.5f;
            if (rst && !prevReset_) phase_ = 0.0;
            prevReset_ = rst;

            const double dt = std::clamp(static_cast<double>(dsp::pitchCvToHz(rate, inputs[0].audioOrCv[i] * 2.0f)) * invSr_, 0.0, 0.25);
            float val = 0.0f;
            switch (shp) {
            case 0: val = std::sin(static_cast<float>(phase_ * dsp::kTwoPi)); break;
            case 1: val = 1.0f - 4.0f * std::abs(static_cast<float>(phase_) - 0.5f); break;
            case 2: val = 2.0f * static_cast<float>(phase_) - 1.0f; break;
            case 3: val = (phase_ < 0.5) ? 1.0f : -1.0f; break;
            case 4: val = held_; break;
            default: break;
            }
            phase_ += dt;
            if (phase_ >= 1.0) {
                phase_ -= 1.0;
                held_ = rng_.nextBipolar();
            }
            outputs[0].audioOrCv[i] = val * depth;
        }
        telePhase_.store(static_cast<float>(phase_), std::memory_order_relaxed);
        if (n > 0) teleVal_.store(outputs[0].audioOrCv[n - 1], std::memory_order_relaxed);
    }
    bool readVisualTelemetry(NodeVisualTelemetry& out) const noexcept override
    {
        out.primaryValue = teleVal_.load(std::memory_order_relaxed);
        out.phase = telePhase_.load(std::memory_order_relaxed);
        return true;
    }

private:
    double invSr_ = 1.0 / 48000.0;
    double phase_ = 0.0;
    bool prevReset_ = false;
    float held_ = 0.0f;
    dsp::FastRng rng_;
    uint32_t appliedSeed_ = 0;
    std::atomic<int> shape_{0};
    std::atomic<float> rateHz_{2.0f};
    std::atomic<float> depth_{1.0f};
    std::atomic<float> telePhase_{0.0f}, teleVal_{0.0f};
};

// 17. mod.slew
class SlewNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "mod.slew"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"in", SignalType::CV, false},
            {"out", SignalType::CV, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"riseMs", "Rise", 0.1f, 2000.0f, 15.0f, 0.4f, "ms"},
            {"fallMs", "Fall", 0.1f, 2000.0f, 15.0f, 0.4f, "ms"},
        };
        return kParams;
    }
    void prepare(double sampleRate, size_t) override { sampleRate_ = std::max(1.0, sampleRate); y_ = 0.0f; }
    void reset() noexcept override { y_ = 0.0f; }
    void setParameter(uint32_t idx, float value) noexcept override
    {
        if (idx == 0) riseMs_.store(std::clamp(value, 0.1f, 5000.0f), std::memory_order_relaxed);
        if (idx == 1) fallMs_.store(std::clamp(value, 0.1f, 5000.0f), std::memory_order_relaxed);
    }

    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const float rCoeff = 1.0f - std::exp(-1.0f / std::max(1.0f, riseMs_.load(std::memory_order_relaxed) * 0.001f * static_cast<float>(sampleRate_)));
        const float fCoeff = 1.0f - std::exp(-1.0f / std::max(1.0f, fallMs_.load(std::memory_order_relaxed) * 0.001f * static_cast<float>(sampleRate_)));
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        for (size_t i = 0; i < n; ++i) {
            const float target = inputs[0].audioOrCv[i];
            y_ += ((target > y_) ? rCoeff : fCoeff) * (target - y_);
            outputs[0].audioOrCv[i] = y_;
        }
    }

private:
    double sampleRate_ = 48000.0;
    float y_ = 0.0f;
    std::atomic<float> riseMs_{15.0f}, fallMs_{15.0f};
};

// 18. mod.env_follower
class EnvFollowerNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "mod.env_follower"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"in", SignalType::Audio, false},
            {"out", SignalType::CV, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"attackMs", "Attack", 0.5f, 500.0f, 5.0f, 0.4f, "ms"},
            {"releaseMs", "Release", 1.0f, 2000.0f, 80.0f, 0.4f, "ms"},
        };
        return kParams;
    }
    void prepare(double sampleRate, size_t) override { sampleRate_ = std::max(1.0, sampleRate); env_ = 0.0f; }
    void reset() noexcept override { env_ = 0.0f; }
    void setParameter(uint32_t idx, float value) noexcept override
    {
        if (idx == 0) atkMs_.store(std::clamp(value, 0.1f, 1000.0f), std::memory_order_relaxed);
        if (idx == 1) relMs_.store(std::clamp(value, 0.5f, 3000.0f), std::memory_order_relaxed);
    }

    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const float aC = 1.0f - std::exp(-1.0f / std::max(1.0f, atkMs_.load(std::memory_order_relaxed) * 0.001f * static_cast<float>(sampleRate_)));
        const float rC = 1.0f - std::exp(-1.0f / std::max(1.0f, relMs_.load(std::memory_order_relaxed) * 0.001f * static_cast<float>(sampleRate_)));
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        for (size_t i = 0; i < n; ++i) {
            const float x = std::abs(inputs[0].audioOrCv[i]);
            env_ += ((x > env_) ? aC : rC) * (x - env_);
            outputs[0].audioOrCv[i] = env_;
        }
    }

private:
    double sampleRate_ = 48000.0;
    float env_ = 0.0f;
    std::atomic<float> atkMs_{5.0f}, relMs_{80.0f};
};

} // namespace

void register_mod_adsr(NodeRegistry& r) { r.registerType<AdsrNode>("ADSR Envelope", "Modulation"); }
void register_mod_ar(NodeRegistry& r) { r.registerType<ArNode>("AR Envelope", "Modulation"); }
void register_mod_lfo(NodeRegistry& r) { r.registerType<LfoNode>("LFO", "Modulation"); }
void register_mod_slew(NodeRegistry& r) { r.registerType<SlewNode>("Slew Limiter", "Modulation"); }
void register_mod_env_follower(NodeRegistry& r) { r.registerType<EnvFollowerNode>("Envelope Follower", "Modulation"); }

void registerModulationNodes(NodeRegistry& registry)
{
    register_mod_adsr(registry);
    register_mod_ar(registry);
    register_mod_lfo(registry);
    register_mod_slew(registry);
    register_mod_env_follower(registry);
}

} // namespace plugit::nodes
