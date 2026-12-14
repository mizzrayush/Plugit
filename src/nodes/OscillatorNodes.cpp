#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/SelectiveNodes.h"
#include "plugit/core/dsp/DspMath.h"
#include "plugit/core/dsp/PolyBlepOsc.h"
#include "plugit/core/dsp/WavetableOsc.h"
#include <algorithm>
#include <atomic>
#include <cmath>

namespace plugit::nodes {
namespace {

using namespace plugit::core;

// 5. osc.basic
class BasicOscNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "osc.basic"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"pitchCv", SignalType::CV, false},
            {"fmCv", SignalType::CV, false},
            {"pwCv", SignalType::CV, false},
            {"out", SignalType::Audio, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"waveform", "Waveform", 0.0f, 3.0f, 2.0f, 1.0f, "", "Sine|Tri|Saw|Square"},
            {"freqHz", "Base Freq", 20.0f, 2000.0f, dsp::kC4Hz, 0.35f, "Hz"},
            {"pulseWidth", "Pulse Width", 0.05f, 0.95f, 0.5f, 1.0f, ""},
            {"fmAmount", "FM Amount", 0.0f, 1000.0f, 0.0f, 0.5f, "Hz"},
            {"level", "Level", 0.0f, 1.0f, 0.8f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double sampleRate, size_t) override
    {
        osc_.prepare(sampleRate);
        levelSmoother_.prepare(sampleRate, 5.0f);
        levelSmoother_.reset(level_.load(std::memory_order_relaxed));
    }
    void reset() noexcept override { osc_.reset(); }
    void setParameter(uint32_t idx, float value) noexcept override
    {
        switch (idx) {
        case 0: waveform_.store(static_cast<int>(std::clamp(value, 0.0f, 3.0f)), std::memory_order_relaxed); break;
        case 1: freqHz_.store(std::clamp(value, 1.0f, 20000.0f), std::memory_order_relaxed); break;
        case 2: pulseWidth_.store(std::clamp(value, 0.05f, 0.95f), std::memory_order_relaxed); break;
        case 3: fmAmount_.store(std::clamp(value, 0.0f, 5000.0f), std::memory_order_relaxed); break;
        case 4: level_.store(std::clamp(value, 0.0f, 2.0f), std::memory_order_relaxed); break;
        default: break;
        }
    }

    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const auto wf = static_cast<dsp::BasicWaveform>(waveform_.load(std::memory_order_relaxed));
        const float baseFreq = freqHz_.load(std::memory_order_relaxed);
        const float pwBase = pulseWidth_.load(std::memory_order_relaxed);
        const float fmAmt = fmAmount_.load(std::memory_order_relaxed);
        levelSmoother_.setTarget(level_.load(std::memory_order_relaxed));

        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        for (size_t i = 0; i < n; ++i) {
            const float f = std::clamp(dsp::pitchCvToHz(baseFreq, inputs[0].audioOrCv[i]) + inputs[1].audioOrCv[i] * fmAmt, 1.0f, 22000.0f);
            const float pw = pwBase + inputs[2].audioOrCv[i] * 0.45f;
            outputs[0].audioOrCv[i] = osc_.process(wf, f, pw) * levelSmoother_.next();
        }
    }

private:
    dsp::PolyBlepOsc osc_;
    dsp::OnePoleSmoother levelSmoother_;
    std::atomic<int> waveform_{2};
    std::atomic<float> freqHz_{dsp::kC4Hz};
    std::atomic<float> pulseWidth_{0.5f};
    std::atomic<float> fmAmount_{0.0f};
    std::atomic<float> level_{0.8f};
};

// 6. osc.wavetable
class WavetableOscNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "osc.wavetable"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"pitchCv", SignalType::CV, false},
            {"morphCv", SignalType::CV, false},
            {"out", SignalType::Audio, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"freqHz", "Base Freq", 20.0f, 2000.0f, dsp::kC4Hz, 0.35f, "Hz"},
            {"morph", "Morph", 0.0f, 1.0f, 0.5f, 1.0f, ""},
            {"level", "Level", 0.0f, 1.0f, 0.8f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double sampleRate, size_t) override { osc_.prepare(sampleRate); }
    void reset() noexcept override { osc_.reset(); }
    void setParameter(uint32_t idx, float value) noexcept override
    {
        if (idx == 0) freqHz_.store(std::clamp(value, 1.0f, 20000.0f), std::memory_order_relaxed);
        if (idx == 1) morph_.store(std::clamp(value, 0.0f, 1.0f), std::memory_order_relaxed);
        if (idx == 2) level_.store(std::clamp(value, 0.0f, 2.0f), std::memory_order_relaxed);
    }

    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const float baseFreq = freqHz_.load(std::memory_order_relaxed);
        const float morphBase = morph_.load(std::memory_order_relaxed);
        const float lvl = level_.load(std::memory_order_relaxed);
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        for (size_t i = 0; i < n; ++i) {
            const float f = dsp::pitchCvToHz(baseFreq, inputs[0].audioOrCv[i]);
            const float m = std::clamp(morphBase + inputs[1].audioOrCv[i], 0.0f, 1.0f);
            outputs[0].audioOrCv[i] = osc_.process(f, m) * lvl;
        }
    }

private:
    dsp::WavetableOsc osc_;
    std::atomic<float> freqHz_{dsp::kC4Hz};
    std::atomic<float> morph_{0.5f};
    std::atomic<float> level_{0.8f};
};

// 7. osc.noise
class NoiseOscNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "osc.noise"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {{"out", SignalType::Audio, true}};
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"color", "Noise Color", 0.0f, 1.0f, 0.0f, 1.0f, ""}, // 0=White, 1=Pink
            {"level", "Level", 0.0f, 1.0f, 0.5f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double, size_t) override { reset(); }
    void reset() noexcept override { b0_ = b1_ = b2_ = 0.0f; appliedSeed_ = 0; }
    void setParameter(uint32_t idx, float value) noexcept override
    {
        if (idx == 0) color_.store(std::clamp(value, 0.0f, 1.0f), std::memory_order_relaxed);
        if (idx == 1) level_.store(std::clamp(value, 0.0f, 2.0f), std::memory_order_relaxed);
    }

    void processSubBlock(const ProcessContext& ctx, std::span<const PortView>, std::span<PortView> outputs) noexcept override
    {
        if (ctx.deterministicSeed != 0 && ctx.deterministicSeed != appliedSeed_) {
            appliedSeed_ = ctx.deterministicSeed;
            rng_.state = (ctx.deterministicSeed ^ 0x9E3779B9u) | 1u;
        }
        const float c = color_.load(std::memory_order_relaxed);
        const float lvl = level_.load(std::memory_order_relaxed);
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        for (size_t i = 0; i < n; ++i) {
            const float white = rng_.nextBipolar();
            b0_ = 0.99765f * b0_ + white * 0.0990460f;
            b1_ = 0.96300f * b1_ + white * 0.2965164f;
            b2_ = 0.57000f * b2_ + white * 1.0526913f;
            const float pink = (b0_ + b1_ + b2_ + white * 0.1848f) * 0.25f;
            outputs[0].audioOrCv[i] = (white * (1.0f - c) + pink * c) * lvl;
        }
    }

private:
    dsp::FastRng rng_;
    uint32_t appliedSeed_ = 0;
    float b0_ = 0.0f, b1_ = 0.0f, b2_ = 0.0f;
    std::atomic<float> color_{0.0f};
    std::atomic<float> level_{0.5f};
};

// 8. osc.sub
class SubOscNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "osc.sub"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"pitchCv", SignalType::CV, false},
            {"out", SignalType::Audio, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"octavesDown", "Octaves Down", 1.0f, 2.0f, 1.0f, 1.0f, "oct"},
            {"squareMix", "Square Mix", 0.0f, 1.0f, 0.5f, 1.0f, ""},
            {"level", "Level", 0.0f, 1.0f, 0.7f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double sampleRate, size_t) override
    {
        sineOsc_.prepare(sampleRate);
        sqOsc_.prepare(sampleRate);
    }
    void reset() noexcept override
    {
        sineOsc_.reset();
        sqOsc_.reset();
    }
    void setParameter(uint32_t idx, float value) noexcept override
    {
        if (idx == 0) octDown_.store(std::clamp(value, 1.0f, 2.0f), std::memory_order_relaxed);
        if (idx == 1) squareMix_.store(std::clamp(value, 0.0f, 1.0f), std::memory_order_relaxed);
        if (idx == 2) level_.store(std::clamp(value, 0.0f, 2.0f), std::memory_order_relaxed);
    }

    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const float octShift = -std::round(octDown_.load(std::memory_order_relaxed));
        const float sqMix = squareMix_.load(std::memory_order_relaxed);
        const float lvl = level_.load(std::memory_order_relaxed);
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        for (size_t i = 0; i < n; ++i) {
            const float f = dsp::pitchCvToHz(dsp::kC4Hz, inputs[0].audioOrCv[i] + octShift);
            const float s = sineOsc_.process(dsp::BasicWaveform::Sine, f);
            const float q = sqOsc_.process(dsp::BasicWaveform::Pulse, f, 0.5f);
            outputs[0].audioOrCv[i] = (s * (1.0f - sqMix) + q * sqMix) * lvl;
        }
    }

private:
    dsp::PolyBlepOsc sineOsc_;
    dsp::PolyBlepOsc sqOsc_;
    std::atomic<float> octDown_{1.0f};
    std::atomic<float> squareMix_{0.5f};
    std::atomic<float> level_{0.7f};
};

// 9. gen.impulse
class ImpulseGenNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "gen.impulse"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"trigData", SignalType::Data, false},
            {"trigCv", SignalType::CV, false},
            {"out", SignalType::Audio, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"amp", "Amplitude", 0.0f, 2.0f, 1.0f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double, size_t) override { prevCv_ = 0.0f; }
    void reset() noexcept override { prevCv_ = 0.0f; }
    void setParameter(uint32_t idx, float value) noexcept override
    {
        if (idx == 0) amp_.store(std::clamp(value, 0.0f, 2.0f), std::memory_order_relaxed);
    }

    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        const float amp = amp_.load(std::memory_order_relaxed);
        std::fill_n(outputs[0].audioOrCv.data(), n, 0.0f);

        const size_t dCount = (inputs[0].dataCount != nullptr) ? *inputs[0].dataCount : 0;
        for (size_t e = 0; e < dCount; ++e) {
            const size_t off = inputs[0].dataEvents[e].sampleOffset;
            if (off < n)
                outputs[0].audioOrCv[off] = amp;
        }

        for (size_t i = 0; i < n; ++i) {
            const float cv = inputs[1].audioOrCv[i];
            if (cv >= 0.5f && prevCv_ < 0.5f)
                outputs[0].audioOrCv[i] = amp;
            prevCv_ = cv;
        }
    }

private:
    float prevCv_ = 0.0f;
    std::atomic<float> amp_{1.0f};
};

} // namespace

void register_osc_basic(NodeRegistry& r) { r.registerType<BasicOscNode>("Basic Oscillator", "Oscillators"); }
void register_osc_wavetable(NodeRegistry& r) { r.registerType<WavetableOscNode>("Wavetable Oscillator", "Oscillators"); }
void register_osc_noise(NodeRegistry& r) { r.registerType<NoiseOscNode>("Noise Generator", "Oscillators"); }
void register_osc_sub(NodeRegistry& r) { r.registerType<SubOscNode>("Sub Oscillator", "Oscillators"); }
void register_gen_impulse(NodeRegistry& r) { r.registerType<ImpulseGenNode>("Impulse Generator", "Oscillators"); }

void registerOscillatorNodes(NodeRegistry& registry)
{
    register_osc_basic(registry);
    register_osc_wavetable(registry);
    register_osc_noise(registry);
    register_osc_sub(registry);
    register_gen_impulse(registry);
}

} // namespace plugit::nodes
