#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/SelectiveNodes.h"
#include "plugit/core/dsp/Biquad.h"
#include "plugit/core/dsp/DelayLine.h"
#include "plugit/core/dsp/DspMath.h"
#include "plugit/core/dsp/LadderFilter.h"
#include "plugit/core/dsp/ZdfSvf.h"
#include <algorithm>
#include <atomic>

namespace plugit::nodes {
namespace {

using namespace plugit::core;

// 10. flt.svf
class SvfFilterNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "flt.svf"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"in", SignalType::Audio, false},
            {"cutoffCv", SignalType::CV, false},
            {"resCv", SignalType::CV, false},
            {"out", SignalType::Audio, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"mode", "Mode", 0.0f, 3.0f, 0.0f, 1.0f, "", "LP|BP|HP|Notch"},
            {"cutoffHz", "Cutoff", 20.0f, 20000.0f, 1800.0f, 0.35f, "Hz"},
            {"resonance", "Resonance", 0.0f, 0.98f, 0.25f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double sampleRate, size_t) override { svf_.prepare(sampleRate); }
    void reset() noexcept override { svf_.reset(); }
    void setParameter(uint32_t idx, float value) noexcept override
    {
        if (idx == 0) mode_.store(static_cast<int>(std::clamp(value, 0.0f, 3.0f)), std::memory_order_relaxed);
        if (idx == 1) cutoffHz_.store(std::clamp(value, 20.0f, 20000.0f), std::memory_order_relaxed);
        if (idx == 2) res_.store(std::clamp(value, 0.0f, 0.98f), std::memory_order_relaxed);
    }

    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const auto mode = static_cast<dsp::SvfMode>(mode_.load(std::memory_order_relaxed));
        const float cut = cutoffHz_.load(std::memory_order_relaxed);
        const float res = res_.load(std::memory_order_relaxed);
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        float peak = 0.0f;
        for (size_t i = 0; i < n; ++i) {
            const float c = dsp::pitchCvToHz(cut, inputs[1].audioOrCv[i] * 4.0f);
            const float r = std::clamp(res + inputs[2].audioOrCv[i] * 0.5f, 0.0f, 0.98f);
            const float y = svf_.process(inputs[0].audioOrCv[i], mode, c, r);
            outputs[0].audioOrCv[i] = y;
            peak = std::max(peak, std::abs(y));
        }
        lastPeak_.store(peak, std::memory_order_relaxed);
    }
    bool readVisualTelemetry(NodeVisualTelemetry& out) const noexcept override
    {
        out.primaryValue = lastPeak_.load(std::memory_order_relaxed);
        out.secondaryValue = cutoffHz_.load(std::memory_order_relaxed);
        out.stage = mode_.load(std::memory_order_relaxed);
        return true;
    }

private:
    dsp::ZdfSvf svf_;
    std::atomic<int> mode_{0};
    std::atomic<float> cutoffHz_{1800.0f};
    std::atomic<float> res_{0.25f};
    std::atomic<float> lastPeak_{0.0f};
};

// 11. flt.ladder
class LadderFilterNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "flt.ladder"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"in", SignalType::Audio, false},
            {"cutoffCv", SignalType::CV, false},
            {"out", SignalType::Audio, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"cutoffHz", "Cutoff", 20.0f, 18000.0f, 1500.0f, 0.35f, "Hz"},
            {"resonance", "Resonance", 0.0f, 0.98f, 0.3f, 1.0f, ""},
            {"drive", "Drive", 0.5f, 4.0f, 1.0f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double sampleRate, size_t) override { ladder_.prepare(sampleRate); }
    void reset() noexcept override { ladder_.reset(); }
    void setParameter(uint32_t idx, float value) noexcept override
    {
        if (idx == 0) cutoffHz_.store(std::clamp(value, 20.0f, 18000.0f), std::memory_order_relaxed);
        if (idx == 1) res_.store(std::clamp(value, 0.0f, 0.98f), std::memory_order_relaxed);
        if (idx == 2) drive_.store(std::clamp(value, 0.5f, 4.0f), std::memory_order_relaxed);
    }

    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const float cut = cutoffHz_.load(std::memory_order_relaxed);
        const float res = res_.load(std::memory_order_relaxed);
        const float drv = drive_.load(std::memory_order_relaxed);
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        for (size_t i = 0; i < n; ++i) {
            const float c = dsp::pitchCvToHz(cut, inputs[1].audioOrCv[i] * 4.0f);
            outputs[0].audioOrCv[i] = ladder_.process(inputs[0].audioOrCv[i], c, res, drv);
        }
    }

private:
    dsp::LadderFilter ladder_;
    std::atomic<float> cutoffHz_{1500.0f};
    std::atomic<float> res_{0.3f};
    std::atomic<float> drive_{1.0f};
};

// 12. flt.biquad
class BiquadFilterNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "flt.biquad"; }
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
            {"mode", "Mode", 0.0f, 3.0f, 0.0f, 1.0f, ""},
            {"freqHz", "Frequency", 20.0f, 20000.0f, 1000.0f, 0.35f, "Hz"},
            {"q", "Q", 0.2f, 15.0f, 0.707f, 0.5f, ""},
            {"gainDb", "Gain", -24.0f, 24.0f, 0.0f, 1.0f, "dB"},
        };
        return kParams;
    }
    void prepare(double sampleRate, size_t) override { biquad_.prepare(sampleRate); }
    void reset() noexcept override { biquad_.reset(); }
    void setParameter(uint32_t idx, float value) noexcept override
    {
        if (idx == 0) mode_.store(static_cast<int>(std::clamp(value, 0.0f, 3.0f)), std::memory_order_relaxed);
        if (idx == 1) freqHz_.store(std::clamp(value, 20.0f, 20000.0f), std::memory_order_relaxed);
        if (idx == 2) q_.store(std::clamp(value, 0.2f, 15.0f), std::memory_order_relaxed);
        if (idx == 3) gainDb_.store(std::clamp(value, -24.0f, 24.0f), std::memory_order_relaxed);
    }

    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        biquad_.setCoeffs(
            static_cast<dsp::BiquadMode>(mode_.load(std::memory_order_relaxed)),
            freqHz_.load(std::memory_order_relaxed),
            q_.load(std::memory_order_relaxed),
            gainDb_.load(std::memory_order_relaxed));

        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        for (size_t i = 0; i < n; ++i)
            outputs[0].audioOrCv[i] = biquad_.process(inputs[0].audioOrCv[i]);
    }

private:
    dsp::Biquad biquad_;
    std::atomic<int> mode_{0};
    std::atomic<float> freqHz_{1000.0f};
    std::atomic<float> q_{0.707f};
    std::atomic<float> gainDb_{0.0f};
};

// 13. flt.comb
class CombFilterNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "flt.comb"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"in", SignalType::Audio, false},
            {"delayMsCv", SignalType::CV, false},
            {"out", SignalType::Audio, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"delayMs", "Delay", 0.5f, 50.0f, 5.0f, 0.5f, "ms"},
            {"feedback", "Feedback", -0.95f, 0.95f, 0.6f, 1.0f, ""},
            {"damp", "Damping", 0.0f, 0.9f, 0.2f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double sampleRate, size_t) override
    {
        sampleRate_ = std::max(1.0, sampleRate);
        delay_.prepare(static_cast<size_t>(sampleRate_ * 0.1));
        lpState_ = 0.0f;
    }
    void reset() noexcept override
    {
        delay_.reset();
        lpState_ = 0.0f;
    }
    void setParameter(uint32_t idx, float value) noexcept override
    {
        if (idx == 0) delayMs_.store(std::clamp(value, 0.5f, 50.0f), std::memory_order_relaxed);
        if (idx == 1) feedback_.store(std::clamp(value, -0.95f, 0.95f), std::memory_order_relaxed);
        if (idx == 2) damp_.store(std::clamp(value, 0.0f, 0.9f), std::memory_order_relaxed);
    }

    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const float msBase = delayMs_.load(std::memory_order_relaxed);
        const float fb = feedback_.load(std::memory_order_relaxed);
        const float dmp = damp_.load(std::memory_order_relaxed);
        const float samplesPerMs = static_cast<float>(sampleRate_ * 0.001);
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);

        for (size_t i = 0; i < n; ++i) {
            const float dSamp = std::clamp((msBase + inputs[1].audioOrCv[i] * 10.0f) * samplesPerMs, 1.0f, samplesPerMs * 80.0f);
            const float delayed = delay_.readLinear(dSamp);
            lpState_ = delayed * (1.0f - dmp) + lpState_ * dmp;
            const float inS = inputs[0].audioOrCv[i];
            delay_.push(dsp::sanitizeSample(inS + lpState_ * fb));
            outputs[0].audioOrCv[i] = delayed;
        }
    }

private:
    double sampleRate_ = 48000.0;
    dsp::DelayLine delay_;
    float lpState_ = 0.0f;
    std::atomic<float> delayMs_{5.0f};
    std::atomic<float> feedback_{0.6f};
    std::atomic<float> damp_{0.2f};
};

} // namespace

void register_flt_svf(NodeRegistry& r) { r.registerType<SvfFilterNode>("SVF Filter", "Filters"); }
void register_flt_ladder(NodeRegistry& r) { r.registerType<LadderFilterNode>("Ladder Filter", "Filters"); }
void register_flt_biquad(NodeRegistry& r) { r.registerType<BiquadFilterNode>("Biquad EQ", "Filters"); }
void register_flt_comb(NodeRegistry& r) { r.registerType<CombFilterNode>("Comb Filter", "Filters"); }

void registerFilterNodes(NodeRegistry& registry)
{
    register_flt_svf(registry);
    register_flt_ladder(registry);
    register_flt_biquad(registry);
    register_flt_comb(registry);
}

} // namespace plugit::nodes
