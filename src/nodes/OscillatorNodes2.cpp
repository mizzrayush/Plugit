#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/SelectiveNodes.h"
#include "plugit/core/dsp/DelayLine.h"
#include "plugit/core/dsp/DspMath.h"
#include "plugit/core/dsp/PolyBlepOsc.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>

namespace plugit::nodes {
namespace {

using namespace plugit::core;

// 36. osc.fm2 (2-Op Phase Modulation synth with 1-sample feedback z^-1)
class Fm2OscNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "osc.fm2"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"pitchCv", SignalType::CV, false},
            {"indexCv", SignalType::CV, false},
            {"out", SignalType::Audio, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"ratio", "Mod Ratio", 0.25f, 12.0f, 2.0f, 0.5f, ""},
            {"index", "FM Index", 0.0f, 8.0f, 1.5f, 0.5f, ""},
            {"feedback", "Mod Feedback", 0.0f, 1.0f, 0.1f, 1.0f, ""},
            {"level", "Level", 0.0f, 1.0f, 0.8f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double sampleRate, size_t) override { invSr_ = 1.0 / std::max(1.0, sampleRate); reset(); }
    void reset() noexcept override { cPhase_ = mPhase_ = 0.0; z1_ = 0.0f; }
    void setParameter(uint32_t idx, float value) noexcept override
    {
        if (idx == 0) ratio_.store(std::clamp(value, 0.125f, 16.0f), std::memory_order_relaxed);
        if (idx == 1) index_.store(std::clamp(value, 0.0f, 12.0f), std::memory_order_relaxed);
        if (idx == 2) fb_.store(std::clamp(value, 0.0f, 1.5f), std::memory_order_relaxed);
        if (idx == 3) level_.store(std::clamp(value, 0.0f, 2.0f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const float ratio = ratio_.load(std::memory_order_relaxed);
        const float idxBase = index_.load(std::memory_order_relaxed);
        const float fb = fb_.load(std::memory_order_relaxed);
        const float lvl = level_.load(std::memory_order_relaxed);
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);

        for (size_t i = 0; i < n; ++i) {
            const float f = dsp::pitchCvToHz(dsp::kC4Hz, inputs[0].audioOrCv[i]);
            const double dC = static_cast<double>(f) * invSr_;
            const double dM = dC * static_cast<double>(ratio);
            const float mod = std::sin(static_cast<float>(mPhase_ * dsp::kTwoPi) + z1_ * fb);
            z1_ = mod;
            const float idx = std::max(0.0f, idxBase + inputs[1].audioOrCv[i] * 4.0f);
            outputs[0].audioOrCv[i] = std::sin(static_cast<float>(cPhase_ * dsp::kTwoPi) + mod * idx) * lvl;
            cPhase_ += dC; if (cPhase_ >= 1.0) cPhase_ -= 1.0;
            mPhase_ += dM; if (mPhase_ >= 1.0) mPhase_ -= 1.0;
        }
    }

private:
    double invSr_ = 1.0 / 48000.0;
    double cPhase_ = 0.0, mPhase_ = 0.0;
    float z1_ = 0.0f;
    std::atomic<float> ratio_{2.0f}, index_{1.5f}, fb_{0.1f}, level_{0.8f};
};

// 37. osc.supersaw (7-voice stereo detuned PolyBLEP saw)
class SupersawOscNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "osc.supersaw"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"pitchCv", SignalType::CV, false},
            {"detuneCv", SignalType::CV, false},
            {"outL", SignalType::Audio, true},
            {"outR", SignalType::Audio, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"detune", "Detune", 0.0f, 1.0f, 0.35f, 1.0f, ""},
            {"spread", "Stereo Spread", 0.0f, 1.0f, 0.7f, 1.0f, ""},
            {"level", "Level", 0.0f, 1.0f, 0.7f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double sampleRate, size_t) override
    {
        for (size_t i = 0; i < 7; ++i) {
            oscs_[i].prepare(sampleRate);
            oscs_[i].reset(static_cast<double>(i) * 0.137);
        }
    }
    void reset() noexcept override
    {
        for (size_t i = 0; i < 7; ++i) oscs_[i].reset(static_cast<double>(i) * 0.137);
    }
    void setParameter(uint32_t idx, float value) noexcept override
    {
        if (idx == 0) detune_.store(std::clamp(value, 0.0f, 1.0f), std::memory_order_relaxed);
        if (idx == 1) spread_.store(std::clamp(value, 0.0f, 1.0f), std::memory_order_relaxed);
        if (idx == 2) level_.store(std::clamp(value, 0.0f, 2.0f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        static constexpr float kOffsets[7] = {-0.110f, -0.062f, -0.020f, 0.0f, 0.020f, 0.062f, 0.110f};
        static constexpr float kPans[7]    = {-1.0f,   -0.66f,  -0.33f,  0.0f, 0.33f,  0.66f,  1.0f};
        const float detBase = detune_.load(std::memory_order_relaxed);
        const float spr = spread_.load(std::memory_order_relaxed);
        const float lvl = level_.load(std::memory_order_relaxed) * 0.25f;
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);

        for (size_t i = 0; i < n; ++i) {
            const float fBase = dsp::pitchCvToHz(dsp::kC4Hz, inputs[0].audioOrCv[i]);
            const float det = std::clamp(detBase + inputs[1].audioOrCv[i] * 0.5f, 0.0f, 1.0f);
            float l = 0.0f, r = 0.0f;
            for (size_t v = 0; v < 7; ++v) {
                const float fv = fBase * (1.0f + kOffsets[v] * det * 0.6f);
                const float s = oscs_[v].process(dsp::BasicWaveform::Saw, fv);
                const float pan = 0.5f + 0.5f * kPans[v] * spr;
                l += s * (1.0f - pan);
                r += s * pan;
            }
            outputs[0].audioOrCv[i] = l * lvl;
            outputs[1].audioOrCv[i] = r * lvl;
        }
    }

private:
    std::array<dsp::PolyBlepOsc, 7> oscs_;
    std::atomic<float> detune_{0.35f}, spread_{0.7f}, level_{0.7f};
};

// 38. osc.chord (4-voice chord oscillator)
class ChordOscNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "osc.chord"; }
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
            {"chordType", "Chord Type", 0.0f, 3.0f, 0.0f, 1.0f, ""}, // Min, Maj, Min7, Maj7
            {"level", "Level", 0.0f, 1.0f, 0.7f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double sampleRate, size_t) override { for (auto& o : oscs_) o.prepare(sampleRate); }
    void reset() noexcept override { for (auto& o : oscs_) o.reset(); }
    void setParameter(uint32_t idx, float value) noexcept override
    {
        if (idx == 0) chordType_.store(static_cast<int>(std::clamp(value, 0.0f, 3.0f)), std::memory_order_relaxed);
        if (idx == 1) level_.store(std::clamp(value, 0.0f, 2.0f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        static constexpr float kIntervals[4][4] = {
            {0, 3, 7, 12},
            {0, 4, 7, 12},
            {0, 3, 7, 10},
            {0, 4, 7, 11},
        };
        const int ct = chordType_.load(std::memory_order_relaxed);
        const float lvl = level_.load(std::memory_order_relaxed) * 0.25f;
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        for (size_t i = 0; i < n; ++i) {
            float sum = 0.0f;
            for (size_t v = 0; v < 4; ++v) {
                const float f = dsp::pitchCvToHz(dsp::kC4Hz, inputs[0].audioOrCv[i] + kIntervals[ct][v] / 12.0f);
                sum += oscs_[v].process(dsp::BasicWaveform::Saw, f);
            }
            outputs[0].audioOrCv[i] = sum * lvl;
        }
    }

private:
    std::array<dsp::PolyBlepOsc, 4> oscs_;
    std::atomic<int> chordType_{0};
    std::atomic<float> level_{0.7f};
};

// 39. osc.pwm_dual
class DualPwmOscNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "osc.pwm_dual"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"pitchCv", SignalType::CV, false},
            {"pwCv", SignalType::CV, false},
            {"out", SignalType::Audio, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"detuneCents", "Detune", -50.0f, 50.0f, 12.0f, 1.0f, "ct"},
            {"pw", "Pulse Width", 0.1f, 0.9f, 0.5f, 1.0f, ""},
            {"level", "Level", 0.0f, 1.0f, 0.8f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double sampleRate, size_t) override { oscA_.prepare(sampleRate); oscB_.prepare(sampleRate); }
    void reset() noexcept override { oscA_.reset(); oscB_.reset(); }
    void setParameter(uint32_t idx, float value) noexcept override
    {
        if (idx == 0) detuneCents_.store(std::clamp(value, -100.0f, 100.0f), std::memory_order_relaxed);
        if (idx == 1) pw_.store(std::clamp(value, 0.1f, 0.9f), std::memory_order_relaxed);
        if (idx == 2) level_.store(std::clamp(value, 0.0f, 2.0f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const float octDet = detuneCents_.load(std::memory_order_relaxed) / 1200.0f;
        const float pwBase = pw_.load(std::memory_order_relaxed);
        const float lvl = level_.load(std::memory_order_relaxed) * 0.5f;
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        for (size_t i = 0; i < n; ++i) {
            const float fA = dsp::pitchCvToHz(dsp::kC4Hz, inputs[0].audioOrCv[i]);
            const float fB = dsp::pitchCvToHz(dsp::kC4Hz, inputs[0].audioOrCv[i] + octDet);
            const float pw = std::clamp(pwBase + inputs[1].audioOrCv[i] * 0.4f, 0.05f, 0.95f);
            outputs[0].audioOrCv[i] = (oscA_.process(dsp::BasicWaveform::Pulse, fA, pw)
                                    + oscB_.process(dsp::BasicWaveform::Pulse, fB, 1.0f - pw)) * lvl;
        }
    }

private:
    dsp::PolyBlepOsc oscA_, oscB_;
    std::atomic<float> detuneCents_{12.0f}, pw_{0.5f}, level_{0.8f};
};

// 40. osc.karplus (Plucked string physical model)
class KarplusOscNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "osc.karplus"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"pitchCv", SignalType::CV, false},
            {"trigCv", SignalType::CV, false},
            {"out", SignalType::Audio, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"decay", "String Decay", 0.85f, 0.999f, 0.992f, 1.0f, ""},
            {"damp", "Damping", 0.0f, 0.85f, 0.25f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double sampleRate, size_t) override
    {
        sampleRate_ = std::max(1.0, sampleRate);
        line_.prepare(static_cast<size_t>(sampleRate_ / 15.0));
        reset();
    }
    void reset() noexcept override { line_.reset(); lp_ = 0.0f; prevTrig_ = false; exciteLeft_ = 0; }
    void setParameter(uint32_t idx, float value) noexcept override
    {
        if (idx == 0) decay_.store(std::clamp(value, 0.8f, 0.9995f), std::memory_order_relaxed);
        if (idx == 1) damp_.store(std::clamp(value, 0.0f, 0.9f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const float dec = decay_.load(std::memory_order_relaxed);
        const float dmp = damp_.load(std::memory_order_relaxed);
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);

        for (size_t i = 0; i < n; ++i) {
            const float freq = dsp::pitchCvToHz(dsp::kC4Hz, inputs[0].audioOrCv[i]);
            const float delaySamp = std::clamp(static_cast<float>(sampleRate_) / freq, 2.0f, static_cast<float>(sampleRate_ / 18.0));
            const bool trig = inputs[1].audioOrCv[i] >= 0.5f;
            if (trig && !prevTrig_)
                exciteLeft_ = static_cast<int>(std::min(delaySamp, 512.0f));
            prevTrig_ = trig;

            float excite = 0.0f;
            if (exciteLeft_ > 0) {
                excite = rng_.nextBipolar() * 0.7f;
                --exciteLeft_;
            }

            const float delayed = line_.readLinear(delaySamp);
            lp_ = delayed * (1.0f - dmp) + lp_ * dmp;
            const float nextS = dsp::sanitizeSample(excite + lp_ * dec);
            line_.push(nextS);
            outputs[0].audioOrCv[i] = delayed;
        }
    }

private:
    double sampleRate_ = 48000.0;
    dsp::DelayLine line_;
    dsp::FastRng rng_;
    float lp_ = 0.0f;
    bool prevTrig_ = false;
    int exciteLeft_ = 0;
    std::atomic<float> decay_{0.992f}, damp_{0.25f};
};

// 41. osc.phase_dist (Casio CZ-style phase distortion)
class PhaseDistOscNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "osc.phase_dist"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"pitchCv", SignalType::CV, false},
            {"distCv", SignalType::CV, false},
            {"out", SignalType::Audio, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"distortion", "Distortion", 0.0f, 0.95f, 0.45f, 1.0f, ""},
            {"level", "Level", 0.0f, 1.0f, 0.8f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double sampleRate, size_t) override { invSr_ = 1.0 / std::max(1.0, sampleRate); }
    void reset() noexcept override { phase_ = 0.0; }
    void setParameter(uint32_t idx, float value) noexcept override
    {
        if (idx == 0) dist_.store(std::clamp(value, 0.0f, 0.96f), std::memory_order_relaxed);
        if (idx == 1) level_.store(std::clamp(value, 0.0f, 2.0f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const float dBase = dist_.load(std::memory_order_relaxed);
        const float lvl = level_.load(std::memory_order_relaxed);
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        for (size_t i = 0; i < n; ++i) {
            const float f = dsp::pitchCvToHz(dsp::kC4Hz, inputs[0].audioOrCv[i]);
            const float d = std::clamp(dBase + inputs[1].audioOrCv[i] * 0.5f, 0.0f, 0.96f);
            const float pivot = 0.5f * (1.0f - d);
            const float p = static_cast<float>(phase_);
            const float warped = (p < pivot)
                ? (0.5f * p / std::max(0.01f, pivot))
                : (0.5f + 0.5f * (p - pivot) / std::max(0.01f, 1.0f - pivot));
            outputs[0].audioOrCv[i] = -std::cos(dsp::kTwoPi * warped) * lvl;
            phase_ += static_cast<double>(f) * invSr_;
            if (phase_ >= 1.0) phase_ -= 1.0;
        }
    }

private:
    double invSr_ = 1.0 / 48000.0;
    double phase_ = 0.0;
    std::atomic<float> dist_{0.45f}, level_{0.8f};
};

} // namespace

void register_osc_fm2(NodeRegistry& r) { r.registerType<Fm2OscNode>("2-Op FM Osc", "Oscillators"); }
void register_osc_supersaw(NodeRegistry& r) { r.registerType<SupersawOscNode>("Supersaw Osc", "Oscillators"); }
void register_osc_chord(NodeRegistry& r) { r.registerType<ChordOscNode>("Chord Osc", "Oscillators"); }
void register_osc_pwm_dual(NodeRegistry& r) { r.registerType<DualPwmOscNode>("Dual PWM Osc", "Oscillators"); }
void register_osc_karplus(NodeRegistry& r) { r.registerType<KarplusOscNode>("Karplus Plucked", "Oscillators"); }
void register_osc_phase_dist(NodeRegistry& r) { r.registerType<PhaseDistOscNode>("Phase Distortion Osc", "Oscillators"); }

void registerOscillatorNodes2(NodeRegistry& registry)
{
    register_osc_fm2(registry);
    register_osc_supersaw(registry);
    register_osc_chord(registry);
    register_osc_pwm_dual(registry);
    register_osc_karplus(registry);
    register_osc_phase_dist(registry);
}

} // namespace plugit::nodes
