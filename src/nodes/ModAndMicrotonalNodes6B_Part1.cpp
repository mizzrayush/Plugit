#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/SelectiveNodes.h"
#include "plugit/core/dsp/CurvePresets52.h"
#include "plugit/core/dsp/DspMath.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>

namespace plugit::nodes {

using namespace plugit::core;
using namespace plugit::core::dsp;

namespace {

// 1. mod.lfo_wide — Wide-Range (-20kHz..+20kHz) LFO with 52 Curve Presets & Phase Sync
class LfoWideNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "mod.lfo_wide"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"fmCv", SignalType::CV, false}, {"syncCv", SignalType::CV, false},
            {"out", SignalType::CV, true}, {"unipolarOut", SignalType::CV, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"rateHz", "Rate Hz", -20000.0f, 20000.0f, 2.5f, 1.0f, "Hz"},
            {"curve", "Curve (1-52)", 0.0f, 51.0f, 0.0f, 1.0f, "", "", 1.0f},
            {"depth", "Depth", 0.0f, 2.0f, 1.0f, 1.0f, ""},
            {"phaseOff", "Phase Offset", 0.0f, 1.0f, 0.0f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double sr, size_t) override { sr_ = std::max(8000.0, sr); reset(); }
    void reset() noexcept override { phase_ = 0.0; prevSync_ = 0.0f; }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) rateHz_.store(std::clamp(v, -20000.0f, 20000.0f), std::memory_order_relaxed);
        else if (idx == 1) curve_.store(static_cast<int>(std::clamp(std::round(v), 0.0f, 51.0f)), std::memory_order_relaxed);
        else if (idx == 2) depth_.store(std::clamp(v, 0.0f, 2.0f), std::memory_order_relaxed);
        else if (idx == 3) phaseOff_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        const float rate = rateHz_.load(std::memory_order_relaxed);
        const int crv = curve_.load(std::memory_order_relaxed);
        const float dp = depth_.load(std::memory_order_relaxed);
        const float po = phaseOff_.load(std::memory_order_relaxed);
        for (size_t i = 0; i < n; ++i) {
            const float sync = inputs[1].audioOrCv[i];
            if (sync > 0.5f && prevSync_ <= 0.5f) phase_ = 0.0;
            prevSync_ = sync;
            const float f = std::clamp(rate * std::pow(2.0f, std::clamp(inputs[0].audioOrCv[i], -4.0f, 4.0f)), -20000.0f, 20000.0f);
            phase_ += static_cast<double>(f) / sr_;
            phase_ -= std::floor(phase_);
            const float y = evalCurvePreset52(static_cast<float>(phase_) + po, crv) * dp;
            outputs[0].audioOrCv[i] = sanitizeAudio(y);
            outputs[1].audioOrCv[i] = sanitizeAudio(y * 0.5f + 0.5f);
        }
    }
    size_t readWaveformThumb(std::span<float> dst) const noexcept override
    {
        const int crv = curve_.load(std::memory_order_relaxed);
        const size_t cnt = std::min<size_t>(dst.size(), 64);
        for (size_t i = 0; i < cnt; ++i)
            dst[i] = evalCurvePreset52(static_cast<float>(i) / static_cast<float>(cnt), crv);
        return cnt;
    }

private:
    double sr_ = 48000.0;
    double phase_ = 0.0;
    float prevSync_ = 0.0f;
    std::atomic<float> rateHz_{2.5f}, depth_{1.0f}, phaseOff_{0.0f};
    std::atomic<int> curve_{0};
};

// 2. mod.curve_shaper — 52-Curve Transfer & Modulation Curve Shaper
class CurveShaper52Node final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "mod.curve_shaper"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {{"in", SignalType::CV, false}, {"out", SignalType::CV, true}};
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"curve", "Curve (1-52)", 0.0f, 51.0f, 16.0f, 1.0f, "", "", 1.0f},
            {"bipolar", "Bipolar In", 0.0f, 1.0f, 1.0f, 1.0f, "", "0..1|-1..1", 1.0f},
            {"mix", "Amount", 0.0f, 1.0f, 1.0f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double, size_t) override {}
    void reset() noexcept override {}
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) curve_.store(static_cast<int>(std::clamp(std::round(v), 0.0f, 51.0f)), std::memory_order_relaxed);
        else if (idx == 1) bip_.store(v >= 0.5f, std::memory_order_relaxed);
        else if (idx == 2) mix_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        const int curve = curve_.load(std::memory_order_relaxed);
        const bool bip = bip_.load(std::memory_order_relaxed);
        const float mix = mix_.load(std::memory_order_relaxed);
        for (size_t i = 0; i < n; ++i) {
            const float in = inputs[0].audioOrCv[i];
            const float norm = bip ? std::clamp(in * 0.5f + 0.5f, 0.0f, 0.9999f) : std::clamp(in, 0.0f, 0.9999f);
            const float shaped = evalCurvePreset52(norm, curve);
            outputs[0].audioOrCv[i] = sanitizeAudio(in * (1.0f - mix) + shaped * mix);
        }
    }

private:
    std::atomic<int> curve_{16};
    std::atomic<bool> bip_{true};
    std::atomic<float> mix_{1.0f};
};

// 3. mod.mseg_env — 16-Breakpoint Multi-Stage Looping MSEG Envelope
class MsegEnvNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "mod.mseg_env"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"gateCv", SignalType::CV, false}, {"out", SignalType::CV, true}, {"endTrig", SignalType::CV, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"rateHz", "Loop Speed", 0.05f, 20.0f, 1.0f, 0.5f, "Hz"},
            {"loop", "Loop Mode", 0.0f, 1.0f, 1.0f, 1.0f, "", "OneShot|Loop", 1.0f},
            {"shape", "Segment Tension", -1.0f, 1.0f, 0.0f, 1.0f, ""},
            {"sustainPt", "Sustain Point", 1.0f, 15.0f, 10.0f, 1.0f, "", "", 1.0f},
        };
        return kParams;
    }
    void prepare(double sr, size_t) override { sr_ = std::max(8000.0, sr); reset(); }
    void reset() noexcept override { pos_ = 0.0f; prevGate_ = 0.0f; running_ = false; }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) rate_.store(std::clamp(v, 0.05f, 20.0f), std::memory_order_relaxed);
        else if (idx == 1) loop_.store(v >= 0.5f, std::memory_order_relaxed);
        else if (idx == 2) tension_.store(std::clamp(v, -1.0f, 1.0f), std::memory_order_relaxed);
        else if (idx == 3) susPt_.store(static_cast<int>(std::clamp(std::round(v), 1.0f, 15.0f)), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        static constexpr std::array<float, 16> kPts = {0.0f, 1.0f, 0.6f, 0.88f, 0.45f, 0.72f, 0.55f, 0.65f, 0.6f, 0.5f, 0.5f, 0.42f, 0.3f, 0.18f, 0.06f, 0.0f};
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        const float srF = static_cast<float>(sr_);
        const float inc = rate_.load(std::memory_order_relaxed) / srF;
        const bool lp = loop_.load(std::memory_order_relaxed);
        const float tens = tension_.load(std::memory_order_relaxed);
        for (size_t i = 0; i < n; ++i) {
            const float g = inputs[0].audioOrCv[i];
            if (g > 0.5f && prevGate_ <= 0.5f) { pos_ = 0.0f; running_ = true; }
            prevGate_ = g;
            float eof = 0.0f;
            if (running_) {
                pos_ += inc;
                if (pos_ >= 1.0f) {
                    eof = 1.0f;
                    if (lp && g > 0.5f) pos_ -= 1.0f;
                    else { pos_ = 1.0f; running_ = false; }
                }
            }
            const float fIdx = std::clamp(pos_, 0.0f, 0.9999f) * 15.0f;
            const size_t i0 = std::min<size_t>(14, static_cast<size_t>(fIdx));
            float t = fIdx - static_cast<float>(i0);
            t = std::pow(t, std::pow(2.0f, -tens * 1.5f));
            outputs[0].audioOrCv[i] = kPts[i0] * (1.0f - t) + kPts[i0 + 1] * t;
            outputs[1].audioOrCv[i] = eof;
        }
        curPhase_.store(pos_, std::memory_order_relaxed);
    }
    bool readVisualTelemetry(NodeVisualTelemetry& out) const noexcept override
    {
        out.phase = curPhase_.load(std::memory_order_relaxed);
        return true;
    }

private:
    double sr_ = 48000.0;
    float pos_ = 0.0f, prevGate_ = 0.0f;
    bool running_ = false;
    std::atomic<float> rate_{1.0f}, tension_{0.0f}, curPhase_{0.0f};
    std::atomic<bool> loop_{true};
    std::atomic<int> susPt_{10};
};

// 4. mod.chaos_lorenz — 3-Axis Lorenz Strange Attractor Modulator
class ChaosLorenzNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "mod.chaos_lorenz"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"rateCv", SignalType::CV, false}, {"xOut", SignalType::CV, true}, {"yOut", SignalType::CV, true}, {"zOut", SignalType::CV, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"speed", "Attractor Speed", 0.05f, 20.0f, 1.5f, 0.5f, "x"},
            {"rho", "Chaos Rho", 14.0f, 36.0f, 28.0f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double sr, size_t) override { sr_ = std::max(8000.0, sr); reset(); }
    void reset() noexcept override { x_ = 0.1f; y_ = 0.0f; z_ = 0.0f; }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) spd_.store(std::clamp(v, 0.05f, 20.0f), std::memory_order_relaxed);
        else if (idx == 1) rho_.store(std::clamp(v, 14.0f, 36.0f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        const float srF = static_cast<float>(sr_);
        const float spd = spd_.load(std::memory_order_relaxed);
        const float rho = rho_.load(std::memory_order_relaxed);
        for (size_t i = 0; i < n; ++i) {
            const float dt = (spd * 1.2f * (1.0f + std::max(-0.8f, inputs[0].audioOrCv[i]))) / srF;
            const float dx = 10.0f * (y_ - x_);
            const float dy = x_ * (rho - z_) - y_;
            const float dz = x_ * y_ - (8.0f / 3.0f) * z_;
            x_ = std::clamp(x_ + dx * dt, -35.0f, 35.0f);
            y_ = std::clamp(y_ + dy * dt, -35.0f, 35.0f);
            z_ = std::clamp(z_ + dz * dt, -5.0f, 65.0f);
            outputs[0].audioOrCv[i] = sanitizeAudio(x_ * 0.045f);
            outputs[1].audioOrCv[i] = sanitizeAudio(y_ * 0.040f);
            outputs[2].audioOrCv[i] = sanitizeAudio((z_ - 25.0f) * 0.040f);
        }
    }

private:
    double sr_ = 48000.0;
    std::atomic<float> spd_{1.5f}, rho_{28.0f};
    float x_ = 0.1f, y_ = 0.0f, z_ = 0.0f;
};

// 5-8. SampleHoldPro, SlewLimiterPro, EnvFollowerPro, MacroMorph8
class ModProUtilityNode final : public NodeProcessor {
public:
    enum class Kind { SampleHoldPro, SlewLimiterPro, EnvFollowerPro, MacroMorph8 };
    ModProUtilityNode(const char* id, Kind k) : typeId_(id), kind_(k) {}

    const char* getTypeId() const noexcept override { return typeId_; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"in", SignalType::CV, false}, {"trigOrB", SignalType::CV, false}, {"out", SignalType::CV, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"paramA", "Rise / Prob / Morp", 0.0f, 1.0f, 0.25f, 1.0f, ""},
            {"paramB", "Fall / Slew / Rel", 0.0f, 1.0f, 0.35f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double sr, size_t) override { sr_ = std::max(8000.0, sr); reset(); }
    void reset() noexcept override { state_ = 0.0f; prevTrig_ = 0.0f; held_ = 0.0f; }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) pA_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
        else if (idx == 1) pB_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        const float srF = static_cast<float>(sr_);
        const float pA = pA_.load(std::memory_order_relaxed);
        const float pB = pB_.load(std::memory_order_relaxed);
        const float cA = std::exp(-1.0f / std::max(1.0f, (0.001f + pA * 0.5f) * srF));
        const float cB = std::exp(-1.0f / std::max(1.0f, (0.001f + pB * 0.8f) * srF));
        for (size_t i = 0; i < n; ++i) {
            const float x = inputs[0].audioOrCv[i];
            const float b = inputs[1].audioOrCv[i];
            if (kind_ == Kind::SampleHoldPro) {
                if (b > 0.5f && prevTrig_ <= 0.5f) {
                    rng_ = rng_ * 1664525u + 1013904223u;
                    const float rnd = static_cast<float>(rng_ >> 8) / 16777216.0f;
                    if (rnd <= (1.0f - pA * 0.5f)) held_ = x;
                }
                prevTrig_ = b;
                state_ = held_ * (1.0f - pB * 0.96f) + state_ * (pB * 0.96f);
                outputs[0].audioOrCv[i] = sanitizeAudio(state_);
            } else if (kind_ == Kind::SlewLimiterPro) {
                const float c = (x > state_) ? cA : cB;
                state_ = x + c * (state_ - x);
                outputs[0].audioOrCv[i] = sanitizeAudio(state_);
            } else if (kind_ == Kind::EnvFollowerPro) {
                const float ax = std::abs(x);
                const float c = (ax > state_) ? cA : cB;
                state_ = ax + c * (state_ - ax);
                outputs[0].audioOrCv[i] = sanitizeAudio(state_);
            } else {
                const float m = std::clamp(pA + b * 0.5f, 0.0f, 1.0f);
                outputs[0].audioOrCv[i] = sanitizeAudio(x * (1.0f - m) + (pB * 2.0f - 1.0f) * m);
            }
        }
    }

private:
    const char* typeId_;
    Kind kind_;
    double sr_ = 48000.0;
    std::atomic<float> pA_{0.25f}, pB_{0.35f};
    float state_ = 0.0f, prevTrig_ = 0.0f, held_ = 0.0f;
    uint32_t rng_ = 314159u;
};

} // namespace

template <typename NodeT, typename... Args>
void regMod6B1(NodeRegistry& reg, const char* id, const char* name, Args... args)
{
    NodeT proto(id, args...);
    auto ports = proto.getPorts();
    auto params = proto.getParameters();
    NodeMetadata meta{
        .typeId = id, .displayName = name, .category = "Modulation",
        .ports = std::vector<PortDescriptor>(ports.begin(), ports.end()),
        .parameters = std::vector<ParameterDescriptor>(params.begin(), params.end()),
    };
    reg.registerNode(std::move(meta), [id, args...]() { return std::make_unique<NodeT>(id, args...); });
}

void register_mod_lfo_wide(NodeRegistry& reg)              { reg.registerType<LfoWideNode>("Wide LFO (-20k..+20k, 52 Curves)", "Modulation"); }
void register_mod_curve_shaper(NodeRegistry& reg)          { reg.registerType<CurveShaper52Node>("52-Curve CV Shaper", "Modulation"); }
void register_mod_mseg_env(NodeRegistry& reg)              { reg.registerType<MsegEnvNode>("16-Point MSEG Envelope", "Modulation"); }
void register_mod_chaos_lorenz(NodeRegistry& reg)          { reg.registerType<ChaosLorenzNode>("Lorenz Chaos Attractor", "Modulation"); }
void register_mod_sample_hold_pro(NodeRegistry& reg)       { regMod6B1<ModProUtilityNode>(reg, "mod.sample_hold_pro", "Sample & Hold Pro", ModProUtilityNode::Kind::SampleHoldPro); }
void register_mod_slew_limiter_pro(NodeRegistry& reg)      { regMod6B1<ModProUtilityNode>(reg, "mod.slew_limiter_pro", "Dual Slew Limiter", ModProUtilityNode::Kind::SlewLimiterPro); }
void register_mod_envelope_follower_pro(NodeRegistry& reg) { regMod6B1<ModProUtilityNode>(reg, "mod.envelope_follower_pro", "Env Follower Pro", ModProUtilityNode::Kind::EnvFollowerPro); }
void register_mod_macro_morph8(NodeRegistry& reg)          { regMod6B1<ModProUtilityNode>(reg, "mod.macro_morph8", "Macro Morph CV", ModProUtilityNode::Kind::MacroMorph8); }

void registerModAndMicrotonalNodes6BPart1(NodeRegistry& reg)
{
    register_mod_lfo_wide(reg);
    register_mod_curve_shaper(reg);
    register_mod_mseg_env(reg);
    register_mod_chaos_lorenz(reg);
    register_mod_sample_hold_pro(reg);
    register_mod_slew_limiter_pro(reg);
    register_mod_envelope_follower_pro(reg);
    register_mod_macro_morph8(reg);
}

} // namespace plugit::nodes
