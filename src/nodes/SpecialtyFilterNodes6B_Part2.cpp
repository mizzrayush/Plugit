#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/SelectiveNodes.h"
#include "plugit/core/dsp/DspMath.h"
#include "plugit/core/dsp/FilterTopologies6B.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <memory>

namespace plugit::nodes {

using namespace plugit::core;
using namespace plugit::core::dsp;

namespace {

// 5. flt.sallen_key — 2-pole nonlinear Sallen-Key op-amp filter w/ diode feedback clipping
class SallenKeyNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "flt.sallen_key"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"in", SignalType::Audio, false}, {"cutoffCv", SignalType::CV, false}, {"out", SignalType::Audio, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"cutoffHz", "Cutoff Hz", 30.0f, 16000.0f, 1200.0f, 0.35f, "Hz"},
            {"resonance", "Resonance", 0.0f, 1.0f, 0.5f, 1.0f, ""},
            {"mode", "Mode (LP/HP)", 0.0f, 1.0f, 0.0f, 1.0f, "", "LP|HP", 1.0f},
        };
        return kParams;
    }
    void prepare(double sr, size_t) override { kernel_.prepare(sr); }
    void reset() noexcept override { kernel_.reset(); }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) cutoff_.store(std::clamp(v, 30.0f, 16000.0f), std::memory_order_relaxed);
        else if (idx == 1) res_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
        else if (idx == 2) hp_.store(v >= 0.5f, std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        const float cutoff = cutoff_.load(std::memory_order_relaxed);
        const float res = res_.load(std::memory_order_relaxed);
        const bool hp = hp_.load(std::memory_order_relaxed);
        for (size_t i = 0; i < n; ++i) {
            const float fc = cutoff * std::pow(2.0f, inputs[1].audioOrCv[i] * 2.0f);
            outputs[0].audioOrCv[i] = kernel_.processSample(inputs[0].audioOrCv[i], fc, res, hp);
        }
    }

private:
    SallenKeyDiodeFilter kernel_;
    std::atomic<float> cutoff_{1200.0f}, res_{0.5f};
    std::atomic<bool> hp_{false};
};

// 6. flt.formant_vowel — 5-Band Parallel Vocal Formant Bank (A-E-I-O-U)
class FormantVowelNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "flt.formant_vowel"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"in", SignalType::Audio, false}, {"vowelCv", SignalType::CV, false}, {"out", SignalType::Audio, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"vowel", "Vowel (A-E-I-O-U)", 0.0f, 4.0f, 0.0f, 1.0f, ""},
            {"q", "Resonance Q", 4.0f, 24.0f, 10.0f, 1.0f, ""},
            {"mix", "Mix", 0.0f, 1.0f, 1.0f, 1.0f, ""},
            {"timbreShift", "Formant Shift", 0.65f, 1.45f, 1.0f, 1.0f, "x"},
        };
        return kParams;
    }
    void prepare(double sr, size_t) override { bank_.prepare(sr); }
    void reset() noexcept override { bank_.reset(); }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) vowel_.store(std::clamp(v, 0.0f, 4.0f), std::memory_order_relaxed);
        else if (idx == 1) q_.store(std::clamp(v, 4.0f, 24.0f), std::memory_order_relaxed);
        else if (idx == 2) mix_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
        else if (idx == 3) shift_.store(std::clamp(v, 0.65f, 1.45f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        const float vowel = vowel_.load(std::memory_order_relaxed);
        const float q = q_.load(std::memory_order_relaxed);
        const float mix = mix_.load(std::memory_order_relaxed);
        const float shift = shift_.load(std::memory_order_relaxed);
        bank_.setVowel(vowel + inputs[1].audioOrCv[0] * 2.0f, q, shift);
        for (size_t i = 0; i < n; ++i) {
            const float x = inputs[0].audioOrCv[i];
            const float y = bank_.processSample(x);
            outputs[0].audioOrCv[i] = sanitizeAudio(x * (1.0f - mix) + y * mix);
        }
    }

private:
    FormantVowelBank5 bank_;
    std::atomic<float> vowel_{0.0f}, q_{10.0f}, mix_{1.0f}, shift_{1.0f};
};

// 7. flt.tilt_eq — Baxandall Tilt Shelf Mastering EQ
class TiltEqNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "flt.tilt_eq"; }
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
            {"tiltDb", "Tilt dB", -12.0f, 12.0f, 0.0f, 1.0f, "dB"},
            {"pivotHz", "Pivot Hz", 180.0f, 3500.0f, 800.0f, 0.5f, "Hz"},
        };
        return kParams;
    }
    void prepare(double sr, size_t) override
    {
        sr_ = std::max(8000.0, sr);
        lastTilt_ = tilt_.load(std::memory_order_relaxed);
        lastPivot_ = pivot_.load(std::memory_order_relaxed);
        update(lastTilt_, lastPivot_);
        reset();
    }
    void reset() noexcept override { loL_.reset(); hiL_.reset(); loR_.reset(); hiR_.reset(); }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) tilt_.store(std::clamp(v, -12.0f, 12.0f), std::memory_order_relaxed);
        else if (idx == 1) pivot_.store(std::clamp(v, 180.0f, 3500.0f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const float tilt = tilt_.load(std::memory_order_relaxed);
        const float pivot = pivot_.load(std::memory_order_relaxed);
        if (tilt != lastTilt_ || pivot != lastPivot_) {
            lastTilt_ = tilt;
            lastPivot_ = pivot;
            update(tilt, pivot);
        }
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        for (size_t i = 0; i < n; ++i) {
            outputs[0].audioOrCv[i] = sanitizeAudio(hiL_.process(loL_.process(inputs[0].audioOrCv[i])));
            outputs[1].audioOrCv[i] = sanitizeAudio(hiR_.process(loR_.process(inputs[1].audioOrCv[i])));
        }
    }

private:
    void update(float tilt, float pivot) noexcept
    {
        loL_.setLowShelf(sr_, pivot, -tilt * 0.5f);
        loR_.setLowShelf(sr_, pivot, -tilt * 0.5f);
        hiL_.setHighShelf(sr_, pivot, tilt * 0.5f);
        hiR_.setHighShelf(sr_, pivot, tilt * 0.5f);
    }
    double sr_ = 48000.0;
    std::atomic<float> tilt_{0.0f}, pivot_{800.0f};
    float lastTilt_ = -999.0f, lastPivot_ = -999.0f;
    BiquadCore loL_, hiL_, loR_, hiR_;
};

// 8. flt.parametric_eq4 — 4-Band Stereo Parametric EQ
class ParametricEq4Node final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "flt.parametric_eq4"; }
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
            {"f1", "Low Hz", 40.0f, 400.0f, 110.0f, 0.5f, "Hz"}, {"g1", "Low dB", -15.0f, 15.0f, 0.0f, 1.0f, "dB"},
            {"f2", "LMid Hz", 200.0f, 1800.0f, 520.0f, 0.5f, "Hz"}, {"g2", "LMid dB", -15.0f, 15.0f, 0.0f, 1.0f, "dB"},
            {"f3", "HMid Hz", 1000.0f, 6500.0f, 2400.0f, 0.5f, "Hz"}, {"g3", "HMid dB", -15.0f, 15.0f, 0.0f, 1.0f, "dB"},
            {"f4", "High Hz", 4000.0f, 16000.0f, 8500.0f, 0.5f, "Hz"}, {"g4", "High dB", -15.0f, 15.0f, 0.0f, 1.0f, "dB"},
        };
        return kParams;
    }
    void prepare(double sr, size_t) override
    {
        eq_.prepare(sr);
        for (size_t i = 0; i < 8; ++i) lastVals_[i] = vals_[i].load(std::memory_order_relaxed);
        eq_.updateCoefficients(lastVals_);
    }
    void reset() noexcept override { eq_.reset(); }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx < 8) vals_[idx].store(v, std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        bool changed = false;
        for (size_t i = 0; i < 8; ++i) {
            const float v = vals_[i].load(std::memory_order_relaxed);
            if (v != lastVals_[i]) {
                lastVals_[i] = v;
                changed = true;
            }
        }
        if (changed) eq_.updateCoefficients(lastVals_);
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        for (size_t i = 0; i < n; ++i)
            eq_.processSample(inputs[0].audioOrCv[i], inputs[1].audioOrCv[i], outputs[0].audioOrCv[i], outputs[1].audioOrCv[i]);
    }

private:
    std::array<std::atomic<float>, 8> vals_{{110.0f, 0.0f, 520.0f, 0.0f, 2400.0f, 0.0f, 8500.0f, 0.0f}};
    std::array<float, 8> lastVals_{110.0f, 0.0f, 520.0f, 0.0f, 2400.0f, 0.0f, 8500.0f, 0.0f};
    ParametricEq4Kernel eq_;
};

// 9. flt.graphic_eq10 — 10-Band ISO Octave Graphic EQ
class GraphicEq10Node final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "flt.graphic_eq10"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {{"in", SignalType::Audio, false}, {"out", SignalType::Audio, true}};
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"b0", "31 Hz", -15.0f, 15.0f, 0.0f, 1.0f, "dB"}, {"b1", "62 Hz", -15.0f, 15.0f, 0.0f, 1.0f, "dB"},
            {"b2", "125 Hz", -15.0f, 15.0f, 0.0f, 1.0f, "dB"}, {"b3", "250 Hz", -15.0f, 15.0f, 0.0f, 1.0f, "dB"},
            {"b4", "500 Hz", -15.0f, 15.0f, 0.0f, 1.0f, "dB"}, {"b5", "1 kHz", -15.0f, 15.0f, 0.0f, 1.0f, "dB"},
            {"b6", "2 kHz", -15.0f, 15.0f, 0.0f, 1.0f, "dB"}, {"b7", "4 kHz", -15.0f, 15.0f, 0.0f, 1.0f, "dB"},
            {"b8", "8 kHz", -15.0f, 15.0f, 0.0f, 1.0f, "dB"}, {"b9", "16 kHz", -15.0f, 15.0f, 0.0f, 1.0f, "dB"},
        };
        return kParams;
    }
    void prepare(double sr, size_t) override
    {
        eq_.prepare(sr);
        for (size_t i = 0; i < 10; ++i) lastGains_[i] = gains_[i].load(std::memory_order_relaxed);
        eq_.updateGains(lastGains_);
    }
    void reset() noexcept override { eq_.reset(); }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx < 10) gains_[idx].store(std::clamp(v, -15.0f, 15.0f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        bool changed = false;
        for (size_t i = 0; i < 10; ++i) {
            const float g = gains_[i].load(std::memory_order_relaxed);
            if (g != lastGains_[i]) {
                lastGains_[i] = g;
                changed = true;
            }
        }
        if (changed) eq_.updateGains(lastGains_);
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        for (size_t i = 0; i < n; ++i)
            outputs[0].audioOrCv[i] = eq_.processSample(inputs[0].audioOrCv[i]);
    }

private:
    std::array<std::atomic<float>, 10> gains_{};
    std::array<float, 10> lastGains_{};
    GraphicEq10Kernel eq_;
};

// 10. flt.allpass_bank — 8-Stage Dispersion Allpass Laser/Spring Disperser
class AllpassBankNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "flt.allpass_bank"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {{"in", SignalType::Audio, false}, {"out", SignalType::Audio, true}};
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"freqHz", "Center Hz", 100.0f, 8000.0f, 950.0f, 0.5f, "Hz"},
            {"spread", "Stage Spread", 0.0f, 1.0f, 0.35f, 1.0f, ""},
            {"stages", "Stages", 1.0f, 8.0f, 6.0f, 1.0f, "", "", 1.0f},
        };
        return kParams;
    }
    void prepare(double sr, size_t) override { bank_.prepare(sr); }
    void reset() noexcept override { bank_.reset(); }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) fc_.store(std::clamp(v, 100.0f, 8000.0f), std::memory_order_relaxed);
        else if (idx == 1) spread_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
        else if (idx == 2) stages_.store(static_cast<size_t>(std::clamp(std::round(v), 1.0f, 8.0f)), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        const float fc = fc_.load(std::memory_order_relaxed);
        const float spread = spread_.load(std::memory_order_relaxed);
        const size_t stages = stages_.load(std::memory_order_relaxed);
        for (size_t i = 0; i < n; ++i)
            outputs[0].audioOrCv[i] = bank_.processSample(inputs[0].audioOrCv[i], fc, spread, stages);
    }

private:
    AllpassDispersionBank8 bank_;
    std::atomic<float> fc_{950.0f}, spread_{0.35f};
    std::atomic<size_t> stages_{6};
};

} // namespace

void register_flt_sallen_key(NodeRegistry& reg)     { reg.registerType<SallenKeyNode>("Sallen-Key 2P", "Filters"); }
void register_flt_formant_vowel(NodeRegistry& reg)  { reg.registerType<FormantVowelNode>("Vocal Formant Filter", "Filters"); }
void register_flt_tilt_eq(NodeRegistry& reg)        { reg.registerType<TiltEqNode>("Baxandall Tilt EQ", "Filters"); }
void register_flt_parametric_eq4(NodeRegistry& reg) { reg.registerType<ParametricEq4Node>("4-Band Parametric EQ", "Filters"); }
void register_flt_graphic_eq10(NodeRegistry& reg)   { reg.registerType<GraphicEq10Node>("10-Band Graphic EQ", "Filters"); }
void register_flt_allpass_bank(NodeRegistry& reg)   { reg.registerType<AllpassBankNode>("Allpass Dispersion Bank", "Filters"); }

void registerSpecialtyFilterNodes6BPart2(NodeRegistry& reg)
{
    register_flt_sallen_key(reg);
    register_flt_formant_vowel(reg);
    register_flt_tilt_eq(reg);
    register_flt_parametric_eq4(reg);
    register_flt_graphic_eq10(reg);
    register_flt_allpass_bank(reg);
}

} // namespace plugit::nodes
