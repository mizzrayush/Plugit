#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/SelectiveNodes.h"
#include "plugit/core/dsp/DelayLine.h"
#include "plugit/core/dsp/DspMath.h"
#include "plugit/core/dsp/DynamicsAndTapeKernels.h"
#include "plugit/core/dsp/SpectralAndSpatialKernels6B.h"
#include "plugit/core/dsp/SpectralDspKernels.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <memory>

namespace plugit::nodes {

using namespace plugit::core;
using namespace plugit::core::dsp;

void registerFlagshipParityNodes6BPart2(NodeRegistry&);

namespace {

// 1. fx.freq_shifter — 12th-Order Hilbert Quadrature SSB Up/Down Frequency Shifter
class FreqShifterNode final : public NodeProcessor {
public:
    FreqShifterNode() : hilbert_(std::make_unique<HilbertFrequencyShifter>()) {}
    const char* getTypeId() const noexcept override { return "fx.freq_shifter"; }

    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"inL", SignalType::Audio, false}, {"inR", SignalType::Audio, false}, {"shiftCv", SignalType::CV, false},
            {"upOut", SignalType::Audio, true}, {"downOut", SignalType::Audio, true},
        };
        return kPorts;
    }

    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"shiftHz", "Shift Hz", -1200.0f, 1200.0f, 24.0f, 1.0f, "Hz"},
            {"feedback", "Barberpole FB", -0.85f, 0.85f, 0.15f, 1.0f, ""},
            {"mix", "Dry/Wet", 0.0f, 1.0f, 0.65f, 1.0f, ""},
        };
        return kParams;
    }

    void prepare(double sr, size_t) override { if (hilbert_) hilbert_->prepare(sr); }
    void reset() noexcept override { if (hilbert_) hilbert_->reset(); }

    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) shiftHz_.store(std::clamp(v, -1200.0f, 1200.0f), std::memory_order_relaxed);
        else if (idx == 1) fb_.store(std::clamp(v, -0.85f, 0.85f), std::memory_order_relaxed);
        else if (idx == 2) mix_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
    }

    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        if (!hilbert_) return;
        const float sh = shiftHz_.load(std::memory_order_relaxed);
        const float fb = fb_.load(std::memory_order_relaxed);
        const float mx = mix_.load(std::memory_order_relaxed);
        for (size_t i = 0; i < n; ++i) {
            const float inL = inputs[0].audioOrCv[i];
            const float inR = inputs[1].audioOrCv[i];
            const float mono = 0.5f * (inL + inR);
            float up = 0.0f, dn = 0.0f;
            hilbert_->processSample(mono, sh + inputs[2].audioOrCv[i] * 400.0f, fb, up, dn);
            outputs[0].audioOrCv[i] = sanitizeAudio(inL * (1.0f - mx) + up * mx);
            outputs[1].audioOrCv[i] = sanitizeAudio(inR * (1.0f - mx) + dn * mx);
        }
    }

private:
    std::unique_ptr<HilbertFrequencyShifter> hilbert_;
    std::atomic<float> shiftHz_{24.0f}, fb_{0.15f}, mix_{0.65f};
};

// 2. fx.paul_stretch — Zero-Alloc Extreme Spectral Time-Stretcher & Freeze Cloud (1x..64x)
class PaulStretchNode final : public NodeProcessor {
public:
    PaulStretchNode() : stretch_(std::make_unique<PaulStretchEngine>()) {}
    const char* getTypeId() const noexcept override { return "fx.paul_stretch"; }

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
            {"stretch", "Stretch Factor", 1.0f, 64.0f, 8.0f, 0.5f, "x"},
            {"freeze", "Freeze", 0.0f, 1.0f, 0.0f, 1.0f, "", "Run|Freeze", 1.0f},
            {"mix", "Dry/Wet", 0.0f, 1.0f, 0.65f, 1.0f, ""},
        };
        return kParams;
    }

    void prepare(double, size_t) override { reset(); }
    void reset() noexcept override { if (stretch_) stretch_->reset(); }

    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) factor_.store(std::clamp(v, 1.0f, 64.0f), std::memory_order_relaxed);
        else if (idx == 1) freeze_.store(v >= 0.5f, std::memory_order_relaxed);
        else if (idx == 2) mix_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
    }

    uint32_t getLatencySamples() const noexcept override { return static_cast<uint32_t>(PaulStretchEngine::kHop); }

    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        if (!stretch_) return;
        const float fac = factor_.load(std::memory_order_relaxed);
        const bool frz = freeze_.load(std::memory_order_relaxed);
        const float mx = mix_.load(std::memory_order_relaxed);
        for (size_t i = 0; i < n; ++i) {
            const float l = inputs[0].audioOrCv[i], r = inputs[1].audioOrCv[i];
            float wL = 0.0f, wR = 0.0f;
            stretch_->processSample(l, r, fac, frz, wL, wR);
            outputs[0].audioOrCv[i] = sanitizeAudio(l * (1.0f - mx) + wL * mx);
            outputs[1].audioOrCv[i] = sanitizeAudio(r * (1.0f - mx) + wR * mx);
        }
    }

private:
    std::unique_ptr<PaulStretchEngine> stretch_;
    std::atomic<float> factor_{8.0f}, mix_{0.65f};
    std::atomic<bool> freeze_{false};
};

// 3. fx.tape_damage — Splice Dropouts + Hiss + Crackle + Capstan Wow
class TapeDamageNode final : public NodeProcessor {
public:
    TapeDamageNode() : tape_(std::make_unique<TapeDamageEngine>()) {}
    const char* getTypeId() const noexcept override { return "fx.tape_damage"; }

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
            {"damage", "Splice/Crackle", 0.0f, 1.0f, 0.35f, 1.0f, ""},
            {"hiss", "Tape Hiss", 0.0f, 1.0f, 0.18f, 1.0f, ""},
            {"wow", "Wow Depth", 0.0f, 1.0f, 0.32f, 1.0f, ""},
        };
        return kParams;
    }

    void prepare(double sr, size_t) override { if (tape_) tape_->prepare(sr); }
    void reset() noexcept override { if (tape_) tape_->reset(); }

    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) dmg_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
        else if (idx == 1) hiss_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
        else if (idx == 2) wow_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
    }

    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        if (!tape_) return;
        const float dmg = dmg_.load(std::memory_order_relaxed);
        const float hiss = hiss_.load(std::memory_order_relaxed);
        const float wow = wow_.load(std::memory_order_relaxed);
        for (size_t i = 0; i < n; ++i)
            tape_->processSample(inputs[0].audioOrCv[i], inputs[1].audioOrCv[i], dmg, hiss, wow,
                                 outputs[0].audioOrCv[i], outputs[1].audioOrCv[i]);
    }

private:
    std::unique_ptr<TapeDamageEngine> tape_;
    std::atomic<float> dmg_{0.35f}, hiss_{0.18f}, wow_{0.32f};
};

// 4-5. fx.spectral_resonator & fx.spectral_morph_xy — STFT Chord Resonator & Dual-Input Spectral Morph XY
class SpectralResonatorMorphNode final : public NodeProcessor {
public:
    SpectralResonatorMorphNode(const char* id, bool morphMode)
        : typeId_(id), morphMode_(morphMode), stft_(std::make_unique<StftSpectralEngine>()) {}
    const char* getTypeId() const noexcept override { return typeId_; }

    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kRes[] = {
            {"in", SignalType::Audio, false}, {"midiIn", SignalType::Midi, false}, {"out", SignalType::Audio, true},
        };
        static constexpr PortDescriptor kMorph[] = {
            {"inA", SignalType::Audio, false}, {"inB", SignalType::Audio, false},
            {"shapeCv", SignalType::CV, false}, {"out", SignalType::Audio, true},
        };
        return morphMode_ ? std::span<const PortDescriptor>(kMorph) : std::span<const PortDescriptor>(kRes);
    }

    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"shapeOrRoot", "Shape / Root Note", 0.0f, 1.0f, 0.45f, 1.0f, ""},
            {"detailOrDecay", "Detail / Resonance", 0.0f, 1.0f, 0.65f, 1.0f, ""},
            {"mix", "Dry/Wet", 0.0f, 1.0f, 0.75f, 1.0f, ""},
        };
        return kParams;
    }

    void prepare(double sr, size_t) override { sr_ = std::max(8000.0, sr); reset(); }
    void reset() noexcept override { if (stft_) stft_->reset(); lastMidi_ = 60; }
    uint32_t getLatencySamples() const noexcept override { return static_cast<uint32_t>(StftSpectralEngine::kN); }

    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) pA_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
        else if (idx == 1) pB_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
        else if (idx == 2) mix_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
    }

    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        if (!stft_) return;

        if (!morphMode_ && inputs[1].midiCount) {
            for (size_t e = 0; e < *inputs[1].midiCount; ++e) {
                const auto& ev = inputs[1].midiEvents[e];
                if ((ev.status & 0xF0u) == 0x90u && ev.data2 > 0) lastMidi_ = ev.data1;
            }
        }

        const float aVal = pA_.load(std::memory_order_relaxed);
        const float bVal = pB_.load(std::memory_order_relaxed);
        const float mx = mix_.load(std::memory_order_relaxed);
        const float activeNote = std::clamp(static_cast<float>(lastMidi_) + (aVal - 0.5f) * 24.0f, 12.0f, 108.0f);
        for (size_t i = 0; i < n; ++i) {
            const float a = inputs[0].audioOrCv[i];
            if (morphMode_) {
                const float b = inputs[1].audioOrCv[i];
                const float sh = std::clamp(aVal + inputs[2].audioOrCv[i] * 0.5f, 0.0f, 1.0f);
                const float y = stft_->processDualMorphSample(a, b, sh, bVal);
                outputs[0].audioOrCv[i] = sanitizeAudio(a * (1.0f - mx) + y * mx);
            } else {
                const float res = stft_->processResonatorSample(a, activeNote, bVal, sr_);
                outputs[0].audioOrCv[i] = sanitizeAudio(a * (1.0f - mx) + res * mx);
            }
        }
    }

private:
    const char* typeId_;
    bool morphMode_;
    std::unique_ptr<StftSpectralEngine> stft_;
    double sr_ = 48000.0;
    std::atomic<float> pA_{0.45f}, pB_{0.65f}, mix_{0.75f};
    int lastMidi_ = 60;
};

// 6. fx.delay_line_stereo60 — Multi-Second Stereo Ping-Pong Delay Line w/ Feedback Tone & Clear
class DelayLineStereo60Node final : public NodeProcessor {
public:
    DelayLineStereo60Node() : dL_(std::make_unique<DelayLine>()), dR_(std::make_unique<DelayLine>())
    {
        dL_->prepare(4096);
        dR_->prepare(4096);
    }
    const char* getTypeId() const noexcept override { return "fx.delay_line_stereo60"; }

    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"inL", SignalType::Audio, false}, {"inR", SignalType::Audio, false}, {"clearCv", SignalType::CV, false},
            {"outL", SignalType::Audio, true}, {"outR", SignalType::Audio, true},
        };
        return kPorts;
    }

    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"timeMs", "Delay Time", 1.0f, 60000.0f, 360.0f, 0.35f, "ms"},
            {"feedback", "Feedback", 0.0f, 0.96f, 0.48f, 1.0f, ""},
            {"tone", "HF Damping", 0.0f, 0.9f, 0.25f, 1.0f, ""},
            {"mix", "Dry/Wet", 0.0f, 1.0f, 0.38f, 1.0f, ""},
        };
        return kParams;
    }

    void prepare(double sr, size_t) override
    {
        sr_ = std::max(8000.0, sr);
        // Up to 60 seconds @ 48 kHz (capped at 2.88M samples so high sample rates stay bounded in RAM)
        const size_t cap = std::min<size_t>(2880000u, static_cast<size_t>(sr_ * 60.0));
        if (dL_) dL_->prepare(cap);
        if (dR_) dR_->prepare(cap);
        maxCap_ = cap;
        reset();
    }

    void reset() noexcept override
    {
        if (dL_) dL_->reset();
        if (dR_) dR_->reset();
        lpL_ = 0.0f; lpR_ = 0.0f; prevClr_ = 0.0f;
    }

    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) timeMs_.store(std::clamp(v, 1.0f, 60000.0f), std::memory_order_relaxed);
        else if (idx == 1) fb_.store(std::clamp(v, 0.0f, 0.96f), std::memory_order_relaxed);
        else if (idx == 2) damp_.store(std::clamp(v, 0.0f, 0.9f), std::memory_order_relaxed);
        else if (idx == 3) mix_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
    }

    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        if (!dL_ || !dR_) return;
        const float timeMs = timeMs_.load(std::memory_order_relaxed);
        const float fb = fb_.load(std::memory_order_relaxed);
        const float damp = damp_.load(std::memory_order_relaxed);
        const float mix = mix_.load(std::memory_order_relaxed);
        const float maxDel = static_cast<float>(std::max<size_t>(64, maxCap_ - 8));
        const float delL = std::clamp(timeMs * 0.001f * static_cast<float>(sr_), 1.0f, maxDel);
        const float delR = std::clamp(delL * 1.125f, 1.0f, maxDel);

        for (size_t i = 0; i < n; ++i) {
            const float clr = inputs[2].audioOrCv[i];
            if (clr > 0.5f && prevClr_ <= 0.5f) { lpL_ = 0.0f; lpR_ = 0.0f; }
            prevClr_ = clr;

            const float l = inputs[0].audioOrCv[i], r = inputs[1].audioOrCv[i];
            const float rL = dL_->readLinear(delL);
            const float rR = dR_->readLinear(delR);
            lpL_ = rL * (1.0f - damp) + lpL_ * damp;
            lpR_ = rR * (1.0f - damp) + lpR_ * damp;

            dL_->push(sanitizeAudio(l + lpR_ * fb));
            dR_->push(sanitizeAudio(r + lpL_ * fb));
            outputs[0].audioOrCv[i] = sanitizeAudio(l * (1.0f - mix) + lpL_ * mix);
            outputs[1].audioOrCv[i] = sanitizeAudio(r * (1.0f - mix) + lpR_ * mix);
        }
    }

private:
    std::unique_ptr<DelayLine> dL_, dR_;
    double sr_ = 48000.0;
    size_t maxCap_ = 4096;
    std::atomic<float> timeMs_{360.0f}, fb_{0.48f}, damp_{0.25f}, mix_{0.38f};
    float lpL_ = 0.0f, lpR_ = 0.0f, prevClr_ = 0.0f;
};

// 7. flt.spatial_pan — Psychoacoustic 3D Angle/Distance ITD+ILD Spatial Panner
class SpatialPanNode final : public NodeProcessor {
public:
    SpatialPanNode() : pan3d_(std::make_unique<SpatialPan3DKernel>()) {}
    const char* getTypeId() const noexcept override { return "flt.spatial_pan"; }

    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"inL", SignalType::Audio, false}, {"inR", SignalType::Audio, false}, {"angleCv", SignalType::CV, false},
            {"outL", SignalType::Audio, true}, {"outR", SignalType::Audio, true},
        };
        return kPorts;
    }

    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"angleDeg", "Azimuth Angle", -180.0f, 180.0f, 0.0f, 1.0f, "deg"},
            {"distance", "Distance", 0.5f, 30.0f, 1.5f, 0.5f, "m"},
        };
        return kParams;
    }

    void prepare(double sr, size_t) override { if (pan3d_) pan3d_->prepare(sr); }
    void reset() noexcept override { if (pan3d_) pan3d_->reset(); }

    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) angle_.store(std::clamp(v, -180.0f, 180.0f), std::memory_order_relaxed);
        else if (idx == 1) dist_.store(std::clamp(v, 0.5f, 30.0f), std::memory_order_relaxed);
    }

    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        if (!pan3d_) return;
        const float angle = angle_.load(std::memory_order_relaxed);
        const float dist = dist_.load(std::memory_order_relaxed);
        for (size_t i = 0; i < n; ++i)
            pan3d_->processSample(inputs[0].audioOrCv[i], inputs[1].audioOrCv[i],
                                  angle + inputs[2].audioOrCv[i] * 180.0f, dist,
                                  outputs[0].audioOrCv[i], outputs[1].audioOrCv[i]);
    }

private:
    std::unique_ptr<SpatialPan3DKernel> pan3d_;
    std::atomic<float> angle_{0.0f}, dist_{1.5f};
};

// 8-10. flt.lpg_vactrol, flt.tuned_comb_res, flt.dirty_drive
class BuchlaAndSpecialtyFilterNode final : public NodeProcessor {
public:
    enum class Kind { LpgVactrol, TunedCombRes, DirtyDrive };
    BuchlaAndSpecialtyFilterNode(const char* id, Kind k) : typeId_(id), kind_(k)
    {
        comb_.prepare(4096);
    }
    const char* getTypeId() const noexcept override { return typeId_; }

    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"in", SignalType::Audio, false}, {"cvMod", SignalType::CV, false}, {"out", SignalType::Audio, true},
        };
        return kPorts;
    }

    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"cutoffOrPitch", "Cutoff / Pitch", 20.0f, 16000.0f, 950.0f, 0.35f, "Hz"},
            {"resOrRing", "Resonance / Decay", 0.0f, 0.98f, 0.55f, 1.0f, ""},
            {"drive", "Vactrol Strike / Drive", 0.5f, 6.0f, 1.6f, 1.0f, ""},
        };
        return kParams;
    }

    void prepare(double sr, size_t) override { sr_ = std::max(8000.0, sr); reset(); }
    void reset() noexcept override { comb_.reset(); z1_ = 0.0f; z2_ = 0.0f; vactrolEnv_ = 0.0f; }

    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) freq_.store(std::clamp(v, 20.0f, 16000.0f), std::memory_order_relaxed);
        else if (idx == 1) res_.store(std::clamp(v, 0.0f, 0.98f), std::memory_order_relaxed);
        else if (idx == 2) drive_.store(std::clamp(v, 0.5f, 6.0f), std::memory_order_relaxed);
    }

    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        const float srF = static_cast<float>(sr_);
        const float freq = freq_.load(std::memory_order_relaxed);
        const float res = res_.load(std::memory_order_relaxed);
        const float drive = drive_.load(std::memory_order_relaxed);
        const float vacRel = std::exp(-1.0f / std::max(32.0f, srF * (0.04f + res * 0.45f)));

        for (size_t i = 0; i < n; ++i) {
            const float x = inputs[0].audioOrCv[i];
            const float cv = inputs[1].audioOrCv[i];
            if (kind_ == Kind::TunedCombRes) {
                const float f = std::clamp(freq * std::pow(2.0f, cv * 2.0f), 30.0f, srF * 0.25f);
                const float del = std::clamp(srF / f, 2.0f, 4000.0f);
                const float r = comb_.readLinear(del);
                z1_ = r * 0.72f + z1_ * 0.28f;
                const float y = sanitizeAudio(x + z1_ * res);
                comb_.push(y);
                outputs[0].audioOrCv[i] = y;
            } else if (kind_ == Kind::LpgVactrol) {
                const float targetEnv = std::clamp(std::max(0.0f, cv) * 1.4f, 0.0f, 1.0f);
                vactrolEnv_ = (targetEnv > vactrolEnv_) ? (vactrolEnv_ + (targetEnv - vactrolEnv_) * 0.03f) : (vactrolEnv_ * vacRel);
                const float fc = std::clamp(60.0f + freq * vactrolEnv_ * 1.2f, 40.0f, srF * 0.42f);
                const float c = 1.0f - std::exp(-kTwoPi * fc / srF);
                z1_ += (x - z1_) * c;
                z2_ += (z1_ - z2_) * c;
                outputs[0].audioOrCv[i] = sanitizeAudio(z2_ * vactrolEnv_ * std::min(2.0f, drive));
            } else {
                const float fc = std::clamp(freq * std::pow(2.0f, cv * 2.0f), 30.0f, srF * 0.42f);
                const float g = std::tan(kPi * fc / srF);
                const float G = g / (1.0f + g);
                const float driven = std::tanh(x * drive + 0.12f) - std::tanh(0.12f);
                const float v1 = (driven - (2.0f - res * 1.9f) * z1_ - z2_) * G;
                const float lp1 = v1 + z1_;
                z1_ = sanitizeAudio(lp1 + v1);
                const float v2 = (lp1 - z2_) * G;
                const float lp2 = v2 + z2_;
                z2_ = sanitizeAudio(lp2 + v2);
                outputs[0].audioOrCv[i] = sanitizeAudio(lp2);
            }
        }
    }

private:
    const char* typeId_;
    Kind kind_;
    double sr_ = 48000.0;
    DelayLine comb_;
    std::atomic<float> freq_{950.0f}, res_{0.55f}, drive_{1.6f};
    float z1_ = 0.0f, z2_ = 0.0f, vactrolEnv_ = 0.25f;
};

// 11-12. ana.cv_scope & ana.print_console (CV Waveform Probe & 256-msg Lock-Free Event Console)
class ScopeAndConsoleAnaNode final : public NodeProcessor {
public:
    ScopeAndConsoleAnaNode(const char* id, bool consoleMode)
        : typeId_(id), consoleMode_(consoleMode)
    {
        hist_ = std::make_unique<std::array<float, 256>>();
        hist_->fill(0.0f);
    }
    const char* getTypeId() const noexcept override { return typeId_; }

    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"inCv", SignalType::CV, false}, {"dataIn", SignalType::Data, false},
            {"thruCv", SignalType::CV, true}, {"countOut", SignalType::Data, true},
        };
        return kPorts;
    }

    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"scale", "Zoom / Gain", 0.1f, 4.0f, 1.0f, 1.0f, "x"},
        };
        return kParams;
    }

    void prepare(double, size_t) override { reset(); }
    void reset() noexcept override
    {
        wr_ = 0;
        msgCount_.store(0, std::memory_order_relaxed);
        lastVal_.store(0.0f, std::memory_order_relaxed);
    }

    void setParameter(uint32_t idx, float v) noexcept override { if (idx == 0) scale_ = std::clamp(v, 0.1f, 4.0f); }

    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        for (size_t i = 0; i < n; ++i) {
            const float x = sanitizeAudio(inputs[0].audioOrCv[i]);
            outputs[0].audioOrCv[i] = x;
            if (!consoleMode_ && hist_ && (i % 4 == 0)) {
                (*hist_)[wr_ % 48] = std::clamp(x * scale_, -1.0f, 1.0f);
                wr_ = (wr_ + 1) % 48;
                lastVal_.store(x, std::memory_order_relaxed);
            }
        }
        const size_t dc = inputs[1].dataCount ? *inputs[1].dataCount : 0;
        if (consoleMode_ && hist_ && dc > 0) {
            uint32_t mc = msgCount_.load(std::memory_order_relaxed);
            for (size_t e = 0; e < dc; ++e) {
                (*hist_)[wr_ % 256] = static_cast<float>(inputs[1].dataEvents[e].numericValue);
                wr_ = (wr_ + 1) % 256;
                ++mc;
                lastVal_.store(static_cast<float>(inputs[1].dataEvents[e].numericValue), std::memory_order_relaxed);
            }
            msgCount_.store(mc, std::memory_order_relaxed);
        }
        if (outputs[1].dataCount) {
            *outputs[1].dataCount = 1;
            outputs[1].dataEvents[0] = DataAtom{DataAtom::Kind::Float, static_cast<double>(lastVal_.load(std::memory_order_relaxed)), 0u};
        }
    }

    size_t readWaveformThumb(std::span<float> dst) const noexcept override
    {
        if (!hist_) return 0;
        const size_t m = std::min<size_t>(dst.size(), 48);
        for (size_t i = 0; i < m; ++i) dst[i] = (*hist_)[i];
        return m;
    }

    bool readVisualTelemetry(NodeVisualTelemetry& out) const noexcept override
    {
        out.primaryValue = lastVal_.load(std::memory_order_relaxed);
        out.secondaryValue = scale_;
        out.stage = static_cast<int32_t>(msgCount_.load(std::memory_order_relaxed));
        return true;
    }

private:
    const char* typeId_;
    bool consoleMode_;
    std::unique_ptr<std::array<float, 256>> hist_;
    size_t wr_ = 0;
    float scale_ = 1.0f;
    std::atomic<uint32_t> msgCount_{0};
    std::atomic<float> lastVal_{0.0f};
};

} // namespace

template <typename NodeT, typename... Args>
void regFlag6B1(NodeRegistry& reg, const char* id, const char* name, const char* cat, Args... args)
{
    NodeT proto(id, args...);
    auto ports = proto.getPorts();
    auto params = proto.getParameters();
    NodeMetadata meta{
        .typeId = id, .displayName = name, .category = cat,
        .ports = std::vector<PortDescriptor>(ports.begin(), ports.end()),
        .parameters = std::vector<ParameterDescriptor>(params.begin(), params.end()),
    };
    reg.registerNode(std::move(meta), [id, args...]() { return std::make_unique<NodeT>(id, args...); });
}

void register_fx_freq_shifter(NodeRegistry& reg)      { reg.registerType<FreqShifterNode>("Hilbert Freq Shifter", "Spectral & Time FX"); }
void register_fx_paul_stretch(NodeRegistry& reg)      { reg.registerType<PaulStretchNode>("PaulStretch Time Cloud", "Spectral & Time FX"); }
void register_fx_tape_damage(NodeRegistry& reg)       { reg.registerType<TapeDamageNode>("Tape Damage & Flutter", "Spectral & Time FX"); }
void register_fx_spectral_resonator(NodeRegistry& reg){ regFlag6B1<SpectralResonatorMorphNode>(reg, "fx.spectral_resonator", "Spectral Chord Resonator", "Spectral & Time FX", false); }
void register_fx_spectral_morph_xy(NodeRegistry& reg) { regFlag6B1<SpectralResonatorMorphNode>(reg, "fx.spectral_morph_xy", "Spectral Morph XY", "Spectral & Time FX", true); }
void register_fx_delay_line_stereo60(NodeRegistry& reg){ reg.registerType<DelayLineStereo60Node>("Stereo Delay Line Pro", "Spectral & Time FX"); }
void register_flt_spatial_pan(NodeRegistry& reg)      { reg.registerType<SpatialPanNode>("3D Spatial Panner", "Filters"); }
void register_flt_lpg_vactrol(NodeRegistry& reg)      { regFlag6B1<BuchlaAndSpecialtyFilterNode>(reg, "flt.lpg_vactrol", "Vactrol Lowpass Gate", "Filters", BuchlaAndSpecialtyFilterNode::Kind::LpgVactrol); }
void register_flt_tuned_comb_res(NodeRegistry& reg)   { regFlag6B1<BuchlaAndSpecialtyFilterNode>(reg, "flt.tuned_comb_res", "Tuned Comb Resonator", "Filters", BuchlaAndSpecialtyFilterNode::Kind::TunedCombRes); }
void register_flt_dirty_drive(NodeRegistry& reg)      { regFlag6B1<BuchlaAndSpecialtyFilterNode>(reg, "flt.dirty_drive", "Dirty Overdrive Filter", "Filters", BuchlaAndSpecialtyFilterNode::Kind::DirtyDrive); }
void register_ana_cv_scope(NodeRegistry& reg)         { regFlag6B1<ScopeAndConsoleAnaNode>(reg, "ana.cv_scope", "CV Waveform Scope", "Analysis & Metering", false); }
void register_ana_print_console(NodeRegistry& reg)    { regFlag6B1<ScopeAndConsoleAnaNode>(reg, "ana.print_console", "Data/MIDI Print Console", "Analysis & Metering", true); }

void registerFlagshipParityNodes6B(NodeRegistry& reg)
{
    register_fx_freq_shifter(reg);
    register_fx_paul_stretch(reg);
    register_fx_tape_damage(reg);
    register_fx_spectral_resonator(reg);
    register_fx_spectral_morph_xy(reg);
    register_fx_delay_line_stereo60(reg);
    register_flt_spatial_pan(reg);
    register_flt_lpg_vactrol(reg);
    register_flt_tuned_comb_res(reg);
    register_flt_dirty_drive(reg);
    register_ana_cv_scope(reg);
    register_ana_print_console(reg);
    registerFlagshipParityNodes6BPart2(reg);
}

} // namespace plugit::nodes
