#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/SelectiveNodes.h"
#include "plugit/core/dsp/DelayLine.h"
#include "plugit/core/dsp/DspMath.h"
#include "plugit/core/dsp/DynamicsAndTapeKernels.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>

namespace plugit::nodes {

using namespace plugit::core;
using namespace plugit::core::dsp;

namespace {

// 5. inst.organ_drawbar — 9-Drawbar B3 Tonewheel Organ w/ Key-Click & Scanner Percussion
class TonewheelOrganNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "inst.organ_drawbar"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"pitchCv", SignalType::CV, false}, {"gateCv", SignalType::CV, false},
            {"outL", SignalType::Audio, true}, {"outR", SignalType::Audio, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"draw16", "16' Sub", 0.0f, 1.0f, 0.8f, 1.0f, ""},
            {"draw8",  "8' Principal", 0.0f, 1.0f, 0.9f, 1.0f, ""},
            {"draw4",  "4' Octave", 0.0f, 1.0f, 0.65f, 1.0f, ""},
            {"percussion", "2nd/3rd Perc", 0.0f, 1.0f, 0.45f, 1.0f, ""},
            {"vibrato", "Scanner Vib", 0.0f, 1.0f, 0.25f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double sr, size_t) override { sr_ = std::max(8000.0, sr); reset(); }
    void reset() noexcept override { phases_.fill(0.0); env_ = 0.0f; percEnv_ = 0.0f; prevGate_ = 0.0f; vibPh_ = 0.0f; }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) d16_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
        else if (idx == 1) d8_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
        else if (idx == 2) d4_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
        else if (idx == 3) perc_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
        else if (idx == 4) vib_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        static constexpr float kDrawMult[9] = {0.5f, 1.5f, 1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 8.0f};
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        const float srF = static_cast<float>(sr_);
        const float d16 = d16_.load(std::memory_order_relaxed);
        const float d8 = d8_.load(std::memory_order_relaxed);
        const float d4 = d4_.load(std::memory_order_relaxed);
        const float perc = perc_.load(std::memory_order_relaxed);
        const float vib = vib_.load(std::memory_order_relaxed);
        const float weights[9] = {d16, d16 * 0.7f, d8, d4, d4 * 0.6f, d4 * 0.5f, d4 * 0.35f, d4 * 0.25f, d4 * 0.2f};
        for (size_t i = 0; i < n; ++i) {
            const float g = inputs[1].audioOrCv[i];
            if (g > 0.5f && prevGate_ <= 0.5f) percEnv_ = 1.0f;
            prevGate_ = g;
            env_ = (g > 0.5f) ? (1.0f * 0.12f + env_ * 0.88f) : (env_ * 0.992f);
            percEnv_ *= 0.9975f;
            vibPh_ += kTwoPi * 6.4f / srF;
            if (vibPh_ > kTwoPi) vibPh_ -= kTwoPi;

            const float f0 = 261.625565f * std::pow(2.0f, std::clamp(inputs[0].audioOrCv[i], -4.0f, 4.0f))
                           * (1.0f + std::sin(vibPh_) * vib * 0.006f);
            float sum = 0.0f;
            for (size_t d = 0; d < 9; ++d) {
                float wheelHz = f0 * kDrawMult[d];
                while (wheelHz > 5900.0f) wheelHz *= 0.5f; // Tonewheel foldback
                phases_[d] += static_cast<double>(wheelHz) / sr_;
                if (phases_[d] >= 1.0) phases_[d] -= std::floor(phases_[d]);
                sum += std::sin(static_cast<float>(phases_[d]) * kTwoPi) * weights[d];
            }
            sum += std::sin(static_cast<float>(phases_[3]) * kTwoPi) * percEnv_ * perc * 1.4f;
            const float out = sanitizeSample(std::tanh(sum * 0.25f) * env_ * 0.8f);
            outputs[0].audioOrCv[i] = out;
            outputs[1].audioOrCv[i] = out;
        }
    }

private:
    double sr_ = 48000.0;
    std::array<double, 9> phases_{};
    std::atomic<float> d16_{0.8f}, d8_{0.9f}, d4_{0.65f}, perc_{0.45f}, vib_{0.25f};
    float env_ = 0.0f, percEnv_ = 0.0f, prevGate_ = 0.0f, vibPh_ = 0.0f;
};

// 6. inst.analog_brass — Dual Detuned Saw + 4-Pole Brass Filter Swell
class AnalogBrassNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "inst.analog_brass"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"pitchCv", SignalType::CV, false}, {"gateCv", SignalType::CV, false},
            {"outL", SignalType::Audio, true}, {"outR", SignalType::Audio, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"detune", "Saw Detune", 0.0f, 0.5f, 0.14f, 1.0f, ""},
            {"swellMs", "Filter Swell", 10.0f, 600.0f, 95.0f, 1.0f, "ms"},
            {"brightness", "Brass Bite", 0.1f, 1.0f, 0.72f, 1.0f, ""},
            {"res", "Filter Peak", 0.0f, 0.85f, 0.35f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double sr, size_t) override { sr_ = std::max(8000.0, sr); reset(); }
    void reset() noexcept override { p1_ = 0.0f; p2_ = 0.0f; ampEnv_ = 0.0f; fltEnv_ = 0.0f; fltL_.reset(); fltR_.reset(); }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) det_.store(std::clamp(v, 0.0f, 0.5f), std::memory_order_relaxed);
        else if (idx == 1) swellMs_.store(std::clamp(v, 10.0f, 600.0f), std::memory_order_relaxed);
        else if (idx == 2) bright_.store(std::clamp(v, 0.1f, 1.0f), std::memory_order_relaxed);
        else if (idx == 3) res_.store(std::clamp(v, 0.0f, 0.85f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        const float srF = static_cast<float>(sr_);
        const float det = det_.load(std::memory_order_relaxed);
        const float swellMs = swellMs_.load(std::memory_order_relaxed);
        const float bright = bright_.load(std::memory_order_relaxed);
        const float res = res_.load(std::memory_order_relaxed);
        const float swC = std::exp(-1.0f / std::max(1.0f, srF * swellMs * 0.001f));
        for (size_t i = 0; i < n; ++i) {
            const bool g = inputs[1].audioOrCv[i] > 0.5f;
            ampEnv_ = g ? (1.0f * 0.03f + ampEnv_ * 0.97f) : (ampEnv_ * 0.996f);
            fltEnv_ = g ? (1.0f + swC * (fltEnv_ - 1.0f)) : (fltEnv_ * 0.997f);
            const float f0 = 261.625565f * std::pow(2.0f, std::clamp(inputs[0].audioOrCv[i], -4.0f, 4.0f));
            p1_ += (f0 * (1.0f - det * 0.015f)) / srF; if (p1_ >= 1.0f) p1_ -= 1.0f;
            p2_ += (f0 * (1.0f + det * 0.015f)) / srF; if (p2_ >= 1.0f) p2_ -= 1.0f;
            const float s1 = p1_ * 2.0f - 1.0f;
            const float s2 = p2_ * 2.0f - 1.0f;
            if ((i & 7u) == 0u) {
                const float fc = 180.0f + (fltEnv_ * bright * 5200.0f);
                const float q = 0.75f + res * 4.0f;
                fltL_.setLowpass(sr_, fc, q);
                fltR_.setLowpass(sr_, fc, q);
            }
            outputs[0].audioOrCv[i] = sanitizeSample(fltL_.process((s1 * 0.6f + s2 * 0.4f) * ampEnv_ * 0.55f));
            outputs[1].audioOrCv[i] = sanitizeSample(fltR_.process((s2 * 0.6f + s1 * 0.4f) * ampEnv_ * 0.55f));
        }
    }

private:
    double sr_ = 48000.0;
    float p1_ = 0.0f, p2_ = 0.0f, ampEnv_ = 0.0f, fltEnv_ = 0.0f;
    std::atomic<float> det_{0.14f}, swellMs_{95.0f}, bright_{0.72f}, res_{0.35f};
    BiquadCore fltL_, fltR_;
};

// 7. inst.string_ensemble — 6-Oscillator Ensemble Saw + Triple BBD Phase Chorus
class StringEnsembleNode final : public NodeProcessor {
public:
    StringEnsembleNode() { chL_.prepare(2048); chR_.prepare(2048); }
    const char* getTypeId() const noexcept override { return "inst.string_ensemble"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"pitchCv", SignalType::CV, false}, {"gateCv", SignalType::CV, false},
            {"outL", SignalType::Audio, true}, {"outR", SignalType::Audio, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"detune", "Ensemble Spread", 0.0f, 1.0f, 0.45f, 1.0f, ""},
            {"attackMs", "Bow Attack", 20.0f, 1200.0f, 180.0f, 1.0f, "ms"},
            {"releaseMs", "Release", 40.0f, 2000.0f, 480.0f, 1.0f, "ms"},
            {"chorusDepth", "BBD Chorus", 0.0f, 1.0f, 0.75f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double sr, size_t) override { sr_ = std::max(8000.0, sr); reset(); }
    void reset() noexcept override { ph_.fill(0.0f); env_ = 0.0f; lfo_ = 0.0f; chL_.reset(); chR_.reset(); }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) det_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
        else if (idx == 1) attMs_.store(std::clamp(v, 20.0f, 1200.0f), std::memory_order_relaxed);
        else if (idx == 2) relMs_.store(std::clamp(v, 40.0f, 2000.0f), std::memory_order_relaxed);
        else if (idx == 3) chorus_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        const float srF = static_cast<float>(sr_);
        const float det = det_.load(std::memory_order_relaxed);
        const float attMs = attMs_.load(std::memory_order_relaxed);
        const float relMs = relMs_.load(std::memory_order_relaxed);
        const float chorus = chorus_.load(std::memory_order_relaxed);
        const float attC = std::exp(-1.0f / std::max(1.0f, srF * attMs * 0.001f));
        const float relC = std::exp(-1.0f / std::max(1.0f, srF * relMs * 0.001f));
        for (size_t i = 0; i < n; ++i) {
            const bool g = inputs[1].audioOrCv[i] > 0.5f;
            env_ = g ? (1.0f + attC * (env_ - 1.0f)) : (env_ * relC);
            const float f0 = 261.625565f * std::pow(2.0f, std::clamp(inputs[0].audioOrCv[i], -4.0f, 4.0f));
            float rawL = 0.0f, rawR = 0.0f;
            for (int v = 0; v < 6; ++v) {
                const float off = (static_cast<float>(v) - 2.5f) * det * 0.011f;
                ph_[static_cast<size_t>(v)] += (f0 * (1.0f + off)) / srF;
                if (ph_[static_cast<size_t>(v)] >= 1.0f) ph_[static_cast<size_t>(v)] -= 1.0f;
                const float saw = ph_[static_cast<size_t>(v)] * 2.0f - 1.0f;
                if (v & 1) rawR += saw; else rawL += saw;
            }
            rawL *= (0.28f * env_);
            rawR *= (0.28f * env_);
            lfo_ += kTwoPi * 0.85f / srF; if (lfo_ > kTwoPi) lfo_ -= kTwoPi;
            chL_.push(rawL); chR_.push(rawR);
            const float wL = chL_.readLinear(180.0f + std::sin(lfo_) * 65.0f * chorus);
            const float wR = chR_.readLinear(180.0f + std::cos(lfo_) * 65.0f * chorus);
            outputs[0].audioOrCv[i] = sanitizeSample(rawL * 0.6f + wL * 0.55f);
            outputs[1].audioOrCv[i] = sanitizeSample(rawR * 0.6f + wR * 0.55f);
        }
    }

private:
    double sr_ = 48000.0;
    std::array<float, 6> ph_{};
    float env_ = 0.0f, lfo_ = 0.0f;
    std::atomic<float> det_{0.45f}, attMs_{180.0f}, relMs_{480.0f}, chorus_{0.75f};
    DelayLine chL_, chR_;
};

// 8-10. Analog Drum Synthesizers (Kick, Snare, HiHat)
class AnalogDrumNode final : public NodeProcessor {
public:
    enum class DrumType { Kick, Snare, HiHat };
    AnalogDrumNode(const char* id, DrumType t) : typeId_(id), type_(t) {}
    const char* getTypeId() const noexcept override { return typeId_; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {{"trigCv", SignalType::CV, false}, {"out", SignalType::Audio, true}};
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"tuneHz", "Tune / Pitch", 35.0f, 900.0f, 55.0f, 1.0f, "Hz"},
            {"decayMs", "Decay", 20.0f, 1200.0f, 260.0f, 1.0f, "ms"},
            {"tone", "Punch / Drive", 0.0f, 1.0f, 0.55f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double sr, size_t) override { sr_ = std::max(8000.0, sr); reset(); }
    void reset() noexcept override { ampEnv_ = 0.0f; pitchEnv_ = 0.0f; ph_ = 0.0f; prevTrig_ = 0.0f; hatPrev_ = 0.0f; }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) tune_.store(std::clamp(v, 35.0f, 900.0f), std::memory_order_relaxed);
        else if (idx == 1) decayMs_.store(std::clamp(v, 20.0f, 1200.0f), std::memory_order_relaxed);
        else if (idx == 2) tone_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        const float srF = static_cast<float>(sr_);
        const float tune = tune_.load(std::memory_order_relaxed);
        const float decayMs = decayMs_.load(std::memory_order_relaxed);
        const float tone = tone_.load(std::memory_order_relaxed);
        const float decC = std::exp(-1.0f / std::max(1.0f, srF * decayMs * 0.001f));
        const float pDec = std::exp(-1.0f / std::max(1.0f, srF * 0.025f));
        for (size_t i = 0; i < n; ++i) {
            const float tr = inputs[0].audioOrCv[i];
            if (tr > 0.5f && prevTrig_ <= 0.5f) { ampEnv_ = 1.0f; pitchEnv_ = 1.0f; ph_ = 0.0f; }
            prevTrig_ = tr;
            ampEnv_ *= decC;
            pitchEnv_ *= pDec;
            rng_ = rng_ * 1664525u + 1013904223u;
            const float noise = (static_cast<float>(rng_ >> 9) / 8388608.0f) - 1.0f;
            float s = 0.0f;
            if (type_ == DrumType::Kick) {
                ph_ += (tune + pitchEnv_ * (140.0f + tone * 220.0f)) / srF;
                if (ph_ >= 1.0f) ph_ -= 1.0f;
                s = std::tanh(std::sin(ph_ * kTwoPi) * (1.2f + tone * 0.9f)) * ampEnv_;
            } else if (type_ == DrumType::Snare) {
                ph_ += (160.0f + tone * 60.0f + pitchEnv_ * 90.0f) / srF;
                if (ph_ >= 1.0f) ph_ -= 1.0f;
                const float body = std::sin(ph_ * kTwoPi) * pitchEnv_ * 0.6f;
                s = (body + noise * (0.4f + tone * 0.6f)) * ampEnv_;
            } else {
                float sq = 0.0f;
                static constexpr float kRatios[6] = {1.0f, 1.483f, 1.93f, 2.54f, 3.12f, 4.17f};
                for (int o = 0; o < 6; ++o) {
                    hatPh_[static_cast<size_t>(o)] += ((280.0f + tune) * kRatios[o]) / srF;
                    if (hatPh_[static_cast<size_t>(o)] >= 1.0f) hatPh_[static_cast<size_t>(o)] -= 1.0f;
                    sq += (hatPh_[static_cast<size_t>(o)] < 0.5f ? 1.0f : -1.0f) * 0.16f;
                }
                const float hp = (sq + noise * 0.45f) - hatPrev_;
                hatPrev_ = sq + noise * 0.45f;
                s = hp * ampEnv_ * 0.7f;
            }
            outputs[0].audioOrCv[i] = sanitizeSample(s);
        }
    }

private:
    const char* typeId_;
    DrumType type_;
    double sr_ = 48000.0;
    std::atomic<float> tune_{55.0f}, decayMs_{260.0f}, tone_{0.55f};
    float ampEnv_ = 0.0f, pitchEnv_ = 0.0f, ph_ = 0.0f, prevTrig_ = 0.0f, hatPrev_ = 0.0f;
    std::array<float, 6> hatPh_{};
    uint32_t rng_ = 778899u;
};

} // namespace

template <typename NodeT, typename... Args>
void regInst6BP2(NodeRegistry& reg, const char* id, const char* name, Args... args)
{
    NodeT proto(id, args...);
    auto ports = proto.getPorts();
    auto params = proto.getParameters();
    NodeMetadata meta{
        .typeId = id, .displayName = name, .category = "Instruments",
        .ports = std::vector<PortDescriptor>(ports.begin(), ports.end()),
        .parameters = std::vector<ParameterDescriptor>(params.begin(), params.end()),
    };
    reg.registerNode(std::move(meta), [id, args...]() { return std::make_unique<NodeT>(id, args...); });
}

void register_inst_organ_drawbar(NodeRegistry& reg)   { reg.registerType<TonewheelOrganNode>("9-Drawbar B3 Organ", "Instruments"); }
void register_inst_analog_brass(NodeRegistry& reg)    { reg.registerType<AnalogBrassNode>("Analog Brass Synth", "Instruments"); }
void register_inst_string_ensemble(NodeRegistry& reg) { reg.registerType<StringEnsembleNode>("String Ensemble + BBD", "Instruments"); }
void register_inst_drum_kick(NodeRegistry& reg)       { regInst6BP2<AnalogDrumNode>(reg, "inst.drum_kick", "Analog Kick Drum", AnalogDrumNode::DrumType::Kick); }
void register_inst_drum_snare(NodeRegistry& reg)      { regInst6BP2<AnalogDrumNode>(reg, "inst.drum_snare", "Analog Snare Drum", AnalogDrumNode::DrumType::Snare); }
void register_inst_drum_hihat(NodeRegistry& reg)      { regInst6BP2<AnalogDrumNode>(reg, "inst.drum_hihat", "Metallic Hi-Hat", AnalogDrumNode::DrumType::HiHat); }

void registerInstrumentMacroNodes6BPart2(NodeRegistry& reg)
{
    register_inst_organ_drawbar(reg);
    register_inst_analog_brass(reg);
    register_inst_string_ensemble(reg);
    register_inst_drum_kick(reg);
    register_inst_drum_snare(reg);
    register_inst_drum_hihat(reg);
}

} // namespace plugit::nodes
