#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/SelectiveNodes.h"
#include "plugit/core/dsp/DspMath.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>

namespace plugit::nodes {
namespace {

using namespace plugit::core;

// 48. mod.dahdsr
class DahdsrNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "mod.dahdsr"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"gateCv", SignalType::CV, false},
            {"envOut", SignalType::CV, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"delay", "Delay", 0.0f, 2.0f, 0.0f, 0.4f, "s"},
            {"attack", "Attack", 0.001f, 4.0f, 0.01f, 0.4f, "s"},
            {"hold", "Hold", 0.0f, 2.0f, 0.02f, 0.4f, "s"},
            {"decay", "Decay", 0.001f, 4.0f, 0.2f, 0.4f, "s"},
            {"sustain", "Sustain", 0.0f, 1.0f, 0.7f, 1.0f, ""},
            {"release", "Release", 0.001f, 6.0f, 0.3f, 0.4f, "s"},
        };
        return kParams;
    }
    void prepare(double sampleRate, size_t) override { sampleRate_ = std::max(1.0, sampleRate); reset(); }
    void reset() noexcept override { stage_ = 0; level_ = 0.0f; timer_ = 0.0f; prevGate_ = false; }
    void setParameter(uint32_t idx, float value) noexcept override
    {
        if (idx < 6) p_[idx].store(std::clamp(value, 0.0f, 10.0f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const float sr = static_cast<float>(sampleRate_);
        const float dlyS = p_[0].load(std::memory_order_relaxed) * sr;
        const float atkR = 1.0f - std::exp(-3.5f / std::max(1.0f, p_[1].load(std::memory_order_relaxed) * sr));
        const float hldS = p_[2].load(std::memory_order_relaxed) * sr;
        const float decR = 1.0f - std::exp(-3.5f / std::max(1.0f, p_[3].load(std::memory_order_relaxed) * sr));
        const float sus  = std::clamp(p_[4].load(std::memory_order_relaxed), 0.0f, 1.0f);
        const float relR = 1.0f - std::exp(-3.5f / std::max(1.0f, p_[5].load(std::memory_order_relaxed) * sr));
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);

        for (size_t i = 0; i < n; ++i) {
            const bool gate = inputs[0].audioOrCv[i] >= 0.5f;
            if (gate && !prevGate_) { stage_ = 1; timer_ = 0.0f; }
            else if (!gate && prevGate_ && stage_ != 0) { stage_ = 6; }
            prevGate_ = gate;

            switch (stage_) {
            case 0: level_ = 0.0f; break;
            case 1: if (++timer_ >= dlyS) { stage_ = 2; } break;
            case 2: level_ += atkR * (1.15f - level_); if (level_ >= 1.0f) { level_ = 1.0f; timer_ = 0.0f; stage_ = 3; } break;
            case 3: level_ = 1.0f; if (++timer_ >= hldS) { stage_ = 4; } break;
            case 4: level_ += decR * (sus - level_); if (std::abs(level_ - sus) < 1e-4f) { level_ = sus; stage_ = 5; } break;
            case 5: level_ = sus; break;
            case 6: level_ -= relR * level_; if (level_ <= 1e-4f) { level_ = 0.0f; stage_ = 0; } break;
            }
            outputs[0].audioOrCv[i] = level_;
        }
    }

private:
    double sampleRate_ = 48000.0;
    int stage_ = 0;
    float level_ = 0.0f, timer_ = 0.0f;
    bool prevGate_ = false;
    std::array<std::atomic<float>, 6> p_{0.0f, 0.01f, 0.02f, 0.2f, 0.7f, 0.3f};
};

// 49. mod.mse (4-stage loopable multi-stage envelope)
class MseNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "mod.mse"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"trigCv", SignalType::CV, false},
            {"out", SignalType::CV, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"rateHz", "Cycle Rate", 0.1f, 20.0f, 1.5f, 0.4f, "Hz"},
            {"p1", "Point 1", 0.0f, 1.0f, 1.0f, 1.0f, ""},
            {"p2", "Point 2", 0.0f, 1.0f, 0.4f, 1.0f, ""},
            {"p3", "Point 3", 0.0f, 1.0f, 0.8f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double sampleRate, size_t) override { invSr_ = 1.0 / std::max(1.0, sampleRate); }
    void reset() noexcept override { phase_ = 0.0; prevTrig_ = false; }
    void setParameter(uint32_t idx, float value) noexcept override
    {
        if (idx == 0) rate_.store(std::clamp(value, 0.05f, 40.0f), std::memory_order_relaxed);
        else if (idx <= 3) pts_[idx - 1].store(std::clamp(value, 0.0f, 1.0f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const float anchors[5] = {0.0f, pts_[0].load(std::memory_order_relaxed), pts_[1].load(std::memory_order_relaxed), pts_[2].load(std::memory_order_relaxed), 0.0f};
        const double dt = static_cast<double>(rate_.load(std::memory_order_relaxed)) * invSr_;
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        for (size_t i = 0; i < n; ++i) {
            const bool trig = inputs[0].audioOrCv[i] >= 0.5f;
            if (trig && !prevTrig_) phase_ = 0.0;
            prevTrig_ = trig;
            const float seg = static_cast<float>(phase_) * 4.0f;
            const size_t idx = std::min(static_cast<size_t>(seg), size_t{3});
            const float frac = seg - static_cast<float>(idx);
            outputs[0].audioOrCv[i] = anchors[idx] + frac * (anchors[idx + 1] - anchors[idx]);
            phase_ += dt;
            if (phase_ >= 1.0) phase_ -= 1.0;
        }
    }

private:
    double invSr_ = 1.0 / 48000.0;
    double phase_ = 0.0;
    bool prevTrig_ = false;
    std::atomic<float> rate_{1.5f};
    std::array<std::atomic<float>, 3> pts_{1.0f, 0.4f, 0.8f};
};

// 50. mod.step_seq (8-step CV + Gate sequencer clocked by Data Bang)
class StepSeqNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "mod.step_seq"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"clockData", SignalType::Data, false},
            {"cvOut", SignalType::CV, true},
            {"stepBang", SignalType::Data, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"s1", "Step 1", -1.0f, 1.0f, 0.0f, 1.0f, ""},
            {"s2", "Step 2", -1.0f, 1.0f, 0.25f, 1.0f, ""},
            {"s3", "Step 3", -1.0f, 1.0f, 0.5f, 1.0f, ""},
            {"s4", "Step 4", -1.0f, 1.0f, 0.75f, 1.0f, ""},
            {"s5", "Step 5", -1.0f, 1.0f, 0.5f, 1.0f, ""},
            {"s6", "Step 6", -1.0f, 1.0f, 0.25f, 1.0f, ""},
            {"s7", "Step 7", -1.0f, 1.0f, -0.25f, 1.0f, ""},
            {"s8", "Step 8", -1.0f, 1.0f, 0.0f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double, size_t) override { step_ = 0; }
    void reset() noexcept override { step_ = 0; }
    void setParameter(uint32_t idx, float value) noexcept override
    {
        if (idx < 8) steps_[idx].store(std::clamp(value, -2.0f, 2.0f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        const size_t dCount = (inputs[0].dataCount != nullptr) ? *inputs[0].dataCount : 0;
        size_t dIdx = 0;
        size_t outData = 0;

        for (size_t i = 0; i < n; ++i) {
            while (dIdx < dCount && inputs[0].dataEvents[dIdx].sampleOffset <= i) {
                ++dIdx;
                step_ = (step_ + 1) & 7u;
                if (outData < outputs[1].dataEvents.size())
                    outputs[1].dataEvents[outData++] = DataAtom{DataAtom::Kind::Int, static_cast<double>(step_), static_cast<uint32_t>(i)};
            }
            outputs[0].audioOrCv[i] = steps_[step_].load(std::memory_order_relaxed);
        }
        *outputs[1].dataCount = outData;
    }

private:
    size_t step_ = 0;
    std::array<std::atomic<float>, 8> steps_{0.0f, 0.25f, 0.5f, 0.75f, 0.5f, 0.25f, -0.25f, 0.0f};
};

// 51. mod.sample_hold
class SampleHoldNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "mod.sample_hold"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"inCv", SignalType::CV, false},
            {"trigCv", SignalType::CV, false},
            {"out", SignalType::CV, true},
        };
        return kPorts;
    }
    void prepare(double, size_t) override { reset(); }
    void reset() noexcept override { held_ = 0.0f; prevTrig_ = false; }
    void setParameter(uint32_t, float) noexcept override {}
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        for (size_t i = 0; i < n; ++i) {
            const bool t = inputs[1].audioOrCv[i] >= 0.5f;
            if (t && !prevTrig_)
                held_ = inputs[0].audioOrCv[i];
            prevTrig_ = t;
            outputs[0].audioOrCv[i] = held_;
        }
    }

private:
    float held_ = 0.0f;
    bool prevTrig_ = false;
};

// 52. mod.chaos (Lorenz attractor dual CV)
class ChaosNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "mod.chaos"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"outX", SignalType::CV, true},
            {"outY", SignalType::CV, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"speed", "Speed", 0.1f, 20.0f, 3.0f, 0.5f, ""},
        };
        return kParams;
    }
    void prepare(double sampleRate, size_t) override { invSr_ = 1.0f / static_cast<float>(std::max(1.0, sampleRate)); reset(); }
    void reset() noexcept override { x_ = 0.1f; y_ = 0.0f; z_ = 0.0f; }
    void setParameter(uint32_t idx, float value) noexcept override
    {
        if (idx == 0) speed_.store(std::clamp(value, 0.05f, 30.0f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView>, std::span<PortView> outputs) noexcept override
    {
        const float dt = std::min(0.004f, speed_.load(std::memory_order_relaxed) * invSr_ * 8.0f);
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        for (size_t i = 0; i < n; ++i) {
            const float dx = 10.0f * (y_ - x_);
            const float dy = x_ * (28.0f - z_) - y_;
            const float dz = x_ * y_ - (8.0f / 3.0f) * z_;
            x_ = std::clamp(x_ + dx * dt, -40.0f, 40.0f);
            y_ = std::clamp(y_ + dy * dt, -40.0f, 40.0f);
            z_ = std::clamp(z_ + dz * dt, 0.0f, 60.0f);
            outputs[0].audioOrCv[i] = std::clamp(x_ * 0.04f, -1.0f, 1.0f);
            outputs[1].audioOrCv[i] = std::clamp(y_ * 0.04f, -1.0f, 1.0f);
        }
    }

private:
    float invSr_ = 1.0f / 48000.0f;
    float x_ = 0.1f, y_ = 0.0f, z_ = 0.0f;
    std::atomic<float> speed_{3.0f};
};

// 53. mod.random_walk
class RandomWalkNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "mod.random_walk"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {{"out", SignalType::CV, true}};
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"stepSize", "Drift", 0.0001f, 0.05f, 0.005f, 0.4f, ""},
        };
        return kParams;
    }
    void prepare(double, size_t) override { reset(); }
    void reset() noexcept override { val_ = 0.0f; }
    void setParameter(uint32_t idx, float value) noexcept override
    {
        if (idx == 0) step_.store(std::clamp(value, 0.00005f, 0.1f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView>, std::span<PortView> outputs) noexcept override
    {
        const float st = step_.load(std::memory_order_relaxed);
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        for (size_t i = 0; i < n; ++i) {
            val_ = std::clamp(val_ * 0.9995f + rng_.nextBipolar() * st, -1.0f, 1.0f);
            outputs[0].audioOrCv[i] = val_;
        }
    }

private:
    float val_ = 0.0f;
    dsp::FastRng rng_;
    std::atomic<float> step_{0.005f};
};

// 54. mod.velocity_curve
class VelocityCurveNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "mod.velocity_curve"; }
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
            {"curve", "Curve Exp", 0.2f, 4.0f, 1.0f, 0.5f, ""},
        };
        return kParams;
    }
    void prepare(double, size_t) override {}
    void reset() noexcept override {}
    void setParameter(uint32_t idx, float value) noexcept override
    {
        if (idx == 0) curve_.store(std::clamp(value, 0.1f, 8.0f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const float c = curve_.load(std::memory_order_relaxed);
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        for (size_t i = 0; i < n; ++i) {
            const float x = std::clamp(inputs[0].audioOrCv[i], 0.0f, 1.0f);
            outputs[0].audioOrCv[i] = std::pow(x, c);
        }
    }

private:
    std::atomic<float> curve_{1.0f};
};

} // namespace

void register_mod_dahdsr(NodeRegistry& r) { r.registerType<DahdsrNode>("DAHDSR Envelope", "Modulation"); }
void register_mod_mse(NodeRegistry& r) { r.registerType<MseNode>("Looping MSE", "Modulation"); }
void register_mod_step_seq(NodeRegistry& r) { r.registerType<StepSeqNode>("8-Step Sequencer", "Modulation"); }
void register_mod_sample_hold(NodeRegistry& r) { r.registerType<SampleHoldNode>("Sample & Hold", "Modulation"); }
void register_mod_chaos(NodeRegistry& r) { r.registerType<ChaosNode>("Lorenz Chaos CV", "Modulation"); }
void register_mod_random_walk(NodeRegistry& r) { r.registerType<RandomWalkNode>("Random Walk CV", "Modulation"); }
void register_mod_velocity_curve(NodeRegistry& r) { r.registerType<VelocityCurveNode>("Velocity Curve", "Modulation"); }

void registerModulationNodes2(NodeRegistry& registry)
{
    register_mod_dahdsr(registry);
    register_mod_mse(registry);
    register_mod_step_seq(registry);
    register_mod_sample_hold(registry);
    register_mod_chaos(registry);
    register_mod_random_walk(registry);
    register_mod_velocity_curve(registry);
}

} // namespace plugit::nodes
