#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/SelectiveNodes.h"
#include "plugit/core/dsp/Biquad.h"
#include "plugit/core/dsp/DspMath.h"
#include "plugit/core/dsp/ZdfSvf.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>

namespace plugit::nodes {
namespace {

using namespace plugit::core;

// 42. flt.tilt
class TiltEqNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "flt.tilt"; }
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
            {"tiltDb", "Tilt", -12.0f, 12.0f, 0.0f, 1.0f, "dB"},
            {"pivotHz", "Pivot", 200.0f, 4000.0f, 900.0f, 0.4f, "Hz"},
        };
        return kParams;
    }
    void prepare(double sampleRate, size_t) override { low_.prepare(sampleRate); high_.prepare(sampleRate); }
    void reset() noexcept override { low_.reset(); high_.reset(); }
    void setParameter(uint32_t idx, float value) noexcept override
    {
        if (idx == 0) tilt_.store(std::clamp(value, -18.0f, 18.0f), std::memory_order_relaxed);
        if (idx == 1) pivot_.store(std::clamp(value, 100.0f, 8000.0f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const float t = tilt_.load(std::memory_order_relaxed);
        const float p = pivot_.load(std::memory_order_relaxed);
        low_.setCoeffs(dsp::BiquadMode::LowShelf, p, 0.707f, -t * 0.5f);
        high_.setCoeffs(dsp::BiquadMode::HighShelf, p, 0.707f, t * 0.5f);
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        for (size_t i = 0; i < n; ++i)
            outputs[0].audioOrCv[i] = high_.process(low_.process(inputs[0].audioOrCv[i]));
    }

private:
    dsp::Biquad low_, high_;
    std::atomic<float> tilt_{0.0f}, pivot_{900.0f};
};

// 43. flt.dc_block
class DcBlockNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "flt.dc_block"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"in", SignalType::Audio, false},
            {"out", SignalType::Audio, true},
        };
        return kPorts;
    }
    void prepare(double sampleRate, size_t) override
    {
        r_ = 1.0f - (dsp::kTwoPi * 5.0f / static_cast<float>(std::max(1.0, sampleRate)));
        reset();
    }
    void reset() noexcept override { x1_ = y1_ = 0.0f; }
    void setParameter(uint32_t, float) noexcept override {}
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        for (size_t i = 0; i < n; ++i) {
            const float x = inputs[0].audioOrCv[i];
            const float y = x - x1_ + r_ * y1_;
            x1_ = x;
            y1_ = dsp::sanitizeSample(y);
            outputs[0].audioOrCv[i] = y1_;
        }
    }

private:
    float r_ = 0.999f, x1_ = 0.0f, y1_ = 0.0f;
};

// 44. flt.vowel (Formant A-E-I-O-U morph filter)
class VowelFilterNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "flt.vowel"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"in", SignalType::Audio, false},
            {"vowelCv", SignalType::CV, false},
            {"out", SignalType::Audio, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"vowel", "Vowel (A-U)", 0.0f, 1.0f, 0.25f, 1.0f, ""},
            {"resonance", "Resonance", 0.3f, 0.96f, 0.85f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double sampleRate, size_t) override { f1_.prepare(sampleRate); f2_.prepare(sampleRate); }
    void reset() noexcept override { f1_.reset(); f2_.reset(); }
    void setParameter(uint32_t idx, float value) noexcept override
    {
        if (idx == 0) vowel_.store(std::clamp(value, 0.0f, 1.0f), std::memory_order_relaxed);
        if (idx == 1) res_.store(std::clamp(value, 0.1f, 0.96f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        static constexpr float kF1[5] = {800.0f, 400.0f, 350.0f, 450.0f, 325.0f};
        static constexpr float kF2[5] = {1150.0f, 1600.0f, 1700.0f, 800.0f, 700.0f};
        const float vBase = vowel_.load(std::memory_order_relaxed);
        const float r = res_.load(std::memory_order_relaxed);
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);

        for (size_t i = 0; i < n; ++i) {
            const float m = std::clamp(vBase + inputs[1].audioOrCv[i] * 0.5f, 0.0f, 1.0f) * 4.0f;
            const size_t idx0 = std::min(static_cast<size_t>(m), size_t{3});
            const size_t idx1 = idx0 + 1;
            const float frac = m - static_cast<float>(idx0);
            const float freq1 = kF1[idx0] + frac * (kF1[idx1] - kF1[idx0]);
            const float freq2 = kF2[idx0] + frac * (kF2[idx1] - kF2[idx0]);
            const float x = inputs[0].audioOrCv[i];
            outputs[0].audioOrCv[i] = (f1_.process(x, dsp::SvfMode::Bandpass, freq1, r)
                                    + f2_.process(x, dsp::SvfMode::Bandpass, freq2, r)) * 0.7f;
        }
    }

private:
    dsp::ZdfSvf f1_, f2_;
    std::atomic<float> vowel_{0.25f}, res_{0.85f};
};

// 45. flt.one_pole
class OnePoleFilterNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "flt.one_pole"; }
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
            {"mode", "LP/HP", 0.0f, 1.0f, 0.0f, 1.0f, ""},
            {"cutoffHz", "Cutoff", 20.0f, 20000.0f, 1200.0f, 0.35f, "Hz"},
        };
        return kParams;
    }
    void prepare(double sampleRate, size_t) override { sampleRate_ = std::max(1.0, sampleRate); z1_ = 0.0f; }
    void reset() noexcept override { z1_ = 0.0f; }
    void setParameter(uint32_t idx, float value) noexcept override
    {
        if (idx == 0) mode_.store(value >= 0.5f ? 1 : 0, std::memory_order_relaxed);
        if (idx == 1) cutoff_.store(std::clamp(value, 15.0f, 20000.0f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const float fc = std::clamp(cutoff_.load(std::memory_order_relaxed), 15.0f, static_cast<float>(sampleRate_ * 0.45));
        const float g = 1.0f - std::exp(-dsp::kTwoPi * fc / static_cast<float>(sampleRate_));
        const bool hp = mode_.load(std::memory_order_relaxed) != 0;
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        for (size_t i = 0; i < n; ++i) {
            const float x = inputs[0].audioOrCv[i];
            z1_ += g * (x - z1_);
            outputs[0].audioOrCv[i] = hp ? (x - z1_) : z1_;
        }
    }

private:
    double sampleRate_ = 48000.0;
    float z1_ = 0.0f;
    std::atomic<int> mode_{0};
    std::atomic<float> cutoff_{1200.0f};
};

// 46. flt.notch_bank (4-stage cascaded allpass phaser core)
class NotchBankNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "flt.notch_bank"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"in", SignalType::Audio, false},
            {"freqCv", SignalType::CV, false},
            {"out", SignalType::Audio, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"freqHz", "Center Freq", 80.0f, 8000.0f, 700.0f, 0.35f, "Hz"},
            {"feedback", "Feedback", -0.9f, 0.9f, 0.5f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double sampleRate, size_t) override { for (auto& ap : stages_) ap.prepare(sampleRate); fbState_ = 0.0f; }
    void reset() noexcept override { for (auto& ap : stages_) ap.reset(); fbState_ = 0.0f; }
    void setParameter(uint32_t idx, float value) noexcept override
    {
        if (idx == 0) freq_.store(std::clamp(value, 50.0f, 12000.0f), std::memory_order_relaxed);
        if (idx == 1) fb_.store(std::clamp(value, -0.95f, 0.95f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const float fBase = freq_.load(std::memory_order_relaxed);
        const float fb = fb_.load(std::memory_order_relaxed);
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        for (size_t i = 0; i < n; ++i) {
            const float f = dsp::pitchCvToHz(fBase, inputs[1].audioOrCv[i] * 3.0f);
            float y = inputs[0].audioOrCv[i] + fbState_ * fb;
            for (size_t s = 0; s < 4; ++s) {
                stages_[s].setCoeffs(dsp::BiquadMode::Allpass, f * (1.0f + 0.3f * static_cast<float>(s)), 0.707f, 0.0f);
                y = stages_[s].process(y);
            }
            fbState_ = dsp::sanitizeSample(y);
            outputs[0].audioOrCv[i] = 0.5f * (inputs[0].audioOrCv[i] + fbState_);
        }
    }

private:
    std::array<dsp::Biquad, 4> stages_;
    float fbState_ = 0.0f;
    std::atomic<float> freq_{700.0f}, fb_{0.5f};
};

// 47. flt.stereo_width (M/S width + mono-bass crossover)
class StereoWidthNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "flt.stereo_width"; }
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
            {"width", "Width", 0.0f, 2.0f, 1.0f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double, size_t) override {}
    void reset() noexcept override {}
    void setParameter(uint32_t idx, float value) noexcept override
    {
        if (idx == 0) width_.store(std::clamp(value, 0.0f, 2.0f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const float w = width_.load(std::memory_order_relaxed);
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        for (size_t i = 0; i < n; ++i) {
            const float l = inputs[0].audioOrCv[i];
            const float r = inputs[1].audioOrCv[i];
            const float mid = 0.5f * (l + r);
            const float side = 0.5f * (l - r) * w;
            outputs[0].audioOrCv[i] = mid + side;
            outputs[1].audioOrCv[i] = mid - side;
        }
    }

private:
    std::atomic<float> width_{1.0f};
};

} // namespace

void register_flt_tilt(NodeRegistry& r) { r.registerType<TiltEqNode>("Tilt EQ", "Filters"); }
void register_flt_dc_block(NodeRegistry& r) { r.registerType<DcBlockNode>("DC Blocker", "Filters"); }
void register_flt_vowel(NodeRegistry& r) { r.registerType<VowelFilterNode>("Vowel Formant Filter", "Filters"); }
void register_flt_one_pole(NodeRegistry& r) { r.registerType<OnePoleFilterNode>("One-Pole 6dB Filter", "Filters"); }
void register_flt_notch_bank(NodeRegistry& r) { r.registerType<NotchBankNode>("4-Stage Notch Bank", "Filters"); }
void register_flt_stereo_width(NodeRegistry& r) { r.registerType<StereoWidthNode>("M/S Stereo Width", "Filters"); }

void registerFilterNodes2(NodeRegistry& registry)
{
    register_flt_tilt(registry);
    register_flt_dc_block(registry);
    register_flt_vowel(registry);
    register_flt_one_pole(registry);
    register_flt_notch_bank(registry);
    register_flt_stereo_width(registry);
}

} // namespace plugit::nodes
