#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/SelectiveNodes.h"
#include "plugit/core/dsp/DspMath.h"
#include "plugit/core/dsp/PhysicalModelingKernels.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <memory>

namespace plugit::nodes {

using namespace plugit::core;
using namespace plugit::core::dsp;

namespace {

// 1. inst.additive — 100-Partial Harmonic Additive Synthesizer
//    Features zero-level partial skipping + clickless 5ms Enable crossfade + live harmonic bars
class Additive100SynthNode final : public NodeProcessor {
public:
    static constexpr size_t kNumPartials = 100;
    Additive100SynthNode() { rebuildSpectrum(); }

    const char* getTypeId() const noexcept override { return "inst.additive"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"pitchCv", SignalType::CV, false}, {"gateCv", SignalType::CV, false},
            {"morphCv", SignalType::CV, false}, {"outL", SignalType::Audio, true}, {"outR", SignalType::Audio, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"partials", "Active Partials", 1.0f, 100.0f, 48.0f, 1.0f, "", "", 1.0f},
            {"rolloff", "Spectral Slope", 0.3f, 3.0f, 1.15f, 1.0f, ""},
            {"inharmonic", "Inharmonicity", 0.0f, 1.0f, 0.04f, 1.0f, ""},
            {"oddEven", "Odd/Even Tilt", -1.0f, 1.0f, 0.0f, 1.0f, ""},
            {"enable", "Enable", 0.0f, 1.0f, 1.0f, 1.0f, "", "Off|On", 1.0f},
            {"level", "Gain", 0.0f, 1.0f, 0.55f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double sr, size_t) override { sr_ = std::max(8000.0, sr); rebuildSpectrum(); reset(); }
    void reset() noexcept override { phases_.fill(0.0); smoothEnable_ = enable_.load(std::memory_order_relaxed); env_ = 0.0f; }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) { activePartials_.store(static_cast<int>(std::clamp(std::round(v), 1.0f, 100.0f)), std::memory_order_relaxed); spectrumDirty_.store(true, std::memory_order_release); }
        else if (idx == 1) { slope_.store(std::clamp(v, 0.3f, 3.0f), std::memory_order_relaxed); spectrumDirty_.store(true, std::memory_order_release); }
        else if (idx == 2) inharm_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
        else if (idx == 3) { oddEven_.store(std::clamp(v, -1.0f, 1.0f), std::memory_order_relaxed); spectrumDirty_.store(true, std::memory_order_release); }
        else if (idx == 4) enable_.store(v >= 0.5f ? 1.0f : 0.0f, std::memory_order_relaxed);
        else if (idx == 5) level_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        if (spectrumDirty_.exchange(false, std::memory_order_acq_rel))
            rebuildSpectrum();
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        const float srF = static_cast<float>(sr_);
        const int maxP = activePartials_.load(std::memory_order_relaxed);
        const float inh = inharm_.load(std::memory_order_relaxed) * 0.004f;
        const float lvl = level_.load(std::memory_order_relaxed);
        const float tgtEn = enable_.load(std::memory_order_relaxed);
        const float enCoeff = std::exp(-1.0f / std::max(1.0f, srF * 0.005f));

        for (size_t i = 0; i < n; ++i) {
            smoothEnable_ = tgtEn + enCoeff * (smoothEnable_ - tgtEn);
            const float gate = inputs[1].audioOrCv[i] > 0.5f ? 1.0f : 0.0f;
            env_ = gate * 0.015f + env_ * 0.985f;
            if (smoothEnable_ <= 1.0e-5f || (gate <= 0.5f && env_ <= 1.0e-5f)) {
                outputs[0].audioOrCv[i] = 0.0f;
                outputs[1].audioOrCv[i] = 0.0f;
                continue;
            }
            const float f0 = 261.625565f * std::exp2(std::clamp(inputs[0].audioOrCv[i], -4.0f, 5.0f));
            const float morph = std::clamp(1.0f + inputs[2].audioOrCv[i], 0.25f, 2.0f);

            float sumL = 0.0f, sumR = 0.0f;
            const double invSr = 1.0 / sr_;
            const float nyqLim = srF * 0.45f;
            for (int p = 1; p <= maxP; ++p) {
                const float amp = partialAmps_[static_cast<size_t>(p - 1)];
                if (amp <= 1.0e-5f) continue;
                const float pf = static_cast<float>(p);
                const float freq = f0 * pf * std::sqrt(1.0f + inh * pf * pf) * (1.0f + (morph - 1.0f) * 0.1f * (pf * 0.01f));
                if (freq >= nyqLim) break;
                double ph = phases_[static_cast<size_t>(p - 1)] + static_cast<double>(freq) * invSr;
                ph -= std::floor(ph);
                phases_[static_cast<size_t>(p - 1)] = ph;
                // Parabolic fast sine approximation (~0.001 THD, 10x faster than std::sin inside 100-partial inner loop)
                const float u = static_cast<float>(ph) * 2.0f - 1.0f;
                float y = 4.0f * u * (1.0f - std::abs(u));
                y = 0.225f * (y * std::abs(y) - y) + y;
                const float s = -y * amp;
                if (p & 1) sumL += s; else sumR += s;
            }
            outputs[0].audioOrCv[i] = sanitizeAudio((sumL * 0.8f + sumR * 0.4f) * lvl * env_ * smoothEnable_);
            outputs[1].audioOrCv[i] = sanitizeAudio((sumR * 0.8f + sumL * 0.4f) * lvl * env_ * smoothEnable_);
        }
    }
    size_t readWaveformThumb(std::span<float> dst) const noexcept override
    {
        const size_t cnt = std::min<size_t>(dst.size(), 64);
        for (size_t i = 0; i < cnt; ++i)
            dst[i] = std::clamp(partialAmps_[std::min<size_t>(i, kNumPartials - 1)] * 2.5f, 0.0f, 1.0f);
        return cnt;
    }

private:
    void rebuildSpectrum() noexcept
    {
        const int maxP = activePartials_.load(std::memory_order_relaxed);
        const float sl = slope_.load(std::memory_order_relaxed);
        const float oe = oddEven_.load(std::memory_order_relaxed);
        for (size_t i = 0; i < kNumPartials; ++i) {
            if (static_cast<int>(i) >= maxP) { partialAmps_[i] = 0.0f; continue; }
            const float p = static_cast<float>(i + 1);
            const bool isOdd = ((i + 1) & 1u) != 0;
            const float tilt = isOdd ? std::clamp(1.0f - oe, 0.0f, 2.0f) : std::clamp(1.0f + oe, 0.0f, 2.0f);
            partialAmps_[i] = std::pow(p, -sl) * tilt * 0.35f;
        }
    }
    double sr_ = 48000.0;
    std::array<double, kNumPartials> phases_{};
    std::array<float, kNumPartials> partialAmps_{};
    std::atomic<int> activePartials_{48};
    std::atomic<float> slope_{1.15f}, inharm_{0.04f}, oddEven_{0.0f}, enable_{1.0f}, level_{0.55f};
    std::atomic<bool> spectrumDirty_{true};
    float smoothEnable_ = 1.0f, env_ = 0.0f;
};

// 2. inst.fm4_dx — 4-Op DX FM Engine w/ 8 Classic Algorithms & Per-Operator Envelopes
class Fm4DxNode final : public NodeProcessor {
public:
    Fm4DxNode() { dx_.prepare(48000.0); }
    const char* getTypeId() const noexcept override { return "inst.fm4_dx"; }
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
            {"algo", "DX Algorithm (1-8)", 0.0f, 7.0f, 0.0f, 1.0f, "", "Stack4|3+4->2|Split3|2x2|Fan4|3->2+1|2+2+1|AllPar", 1.0f},
            {"index", "FM Index", 0.0f, 12.0f, 2.6f, 1.0f, ""},
            {"feedback", "Op4 Feedback", 0.0f, 1.8f, 0.3f, 1.0f, ""},
            {"ratio2", "Op2 Ratio", 0.5f, 8.0f, 2.0f, 1.0f, "x"},
            {"ratio3", "Op3 Ratio", 0.5f, 12.0f, 3.0f, 1.0f, "x"},
            {"ratio4", "Op4 Ratio", 0.5f, 16.0f, 4.0f, 1.0f, "x"},
            {"decayMs", "Mod Decay", 20.0f, 2000.0f, 450.0f, 1.0f, "ms"},
        };
        return kParams;
    }
    void prepare(double sr, size_t) override { dx_.prepare(sr); }
    void reset() noexcept override { dx_.reset(); }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) algo_.store(static_cast<int>(std::clamp(std::round(v), 0.0f, 7.0f)), std::memory_order_relaxed);
        else if (idx == 1) index_.store(std::clamp(v, 0.0f, 12.0f), std::memory_order_relaxed);
        else if (idx == 2) fb_.store(std::clamp(v, 0.0f, 1.8f), std::memory_order_relaxed);
        else if (idx == 3) r2_.store(std::clamp(v, 0.5f, 8.0f), std::memory_order_relaxed);
        else if (idx == 4) r3_.store(std::clamp(v, 0.5f, 12.0f), std::memory_order_relaxed);
        else if (idx == 5) r4_.store(std::clamp(v, 0.5f, 16.0f), std::memory_order_relaxed);
        else if (idx == 6) decMs_.store(std::clamp(v, 20.0f, 2000.0f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        const int algo = algo_.load(std::memory_order_relaxed);
        const float index = index_.load(std::memory_order_relaxed);
        const float fb = fb_.load(std::memory_order_relaxed);
        const float r2 = r2_.load(std::memory_order_relaxed);
        const float r3 = r3_.load(std::memory_order_relaxed);
        const float r4 = r4_.load(std::memory_order_relaxed);
        const float decMs = decMs_.load(std::memory_order_relaxed);
        for (size_t i = 0; i < n; ++i) {
            const float f0 = 261.625565f * std::pow(2.0f, std::clamp(inputs[0].audioOrCv[i], -4.0f, 5.0f));
            const float s = dx_.processSample(f0, inputs[1].audioOrCv[i], algo, index, fb, r2, r3, r4, decMs);
            outputs[0].audioOrCv[i] = s;
            outputs[1].audioOrCv[i] = s;
        }
    }

private:
    Dx4OpEngine dx_;
    std::atomic<int> algo_{0};
    std::atomic<float> index_{2.6f}, fb_{0.3f}, r2_{2.0f}, r3_{3.0f}, r4_{4.0f}, decMs_{450.0f};
};

// 3. inst.karplus_pro — Waveguide String w/ Thiran Allpass & Sympathetic Coupling
class KarplusProNode final : public NodeProcessor {
public:
    KarplusProNode() { wg_ = std::make_unique<WaveguideStringKernel>(); wg_->prepare(48000.0); }
    const char* getTypeId() const noexcept override { return "inst.karplus_pro"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {{"pitchCv", SignalType::CV, false}, {"trigCv", SignalType::CV, false}, {"out", SignalType::Audio, true}};
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"damp", "Bridge Damp", 0.05f, 0.94f, 0.32f, 1.0f, ""},
            {"decay", "String Decay", 0.90f, 0.9996f, 0.995f, 1.0f, ""},
            {"pickPos", "Pick Position", 0.05f, 0.5f, 0.22f, 1.0f, ""},
            {"sympathetic", "Sympathetic Octave", 0.0f, 0.6f, 0.18f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double sr, size_t) override { if (wg_) wg_->prepare(sr); }
    void reset() noexcept override { if (wg_) wg_->reset(); prevTrig_ = 0.0f; }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) damp_.store(std::clamp(v, 0.05f, 0.94f), std::memory_order_relaxed);
        else if (idx == 1) decay_.store(std::clamp(v, 0.90f, 0.9996f), std::memory_order_relaxed);
        else if (idx == 2) pick_.store(std::clamp(v, 0.05f, 0.5f), std::memory_order_relaxed);
        else if (idx == 3) symp_.store(std::clamp(v, 0.0f, 0.6f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        if (!wg_) return;
        const float damp = damp_.load(std::memory_order_relaxed);
        const float decay = decay_.load(std::memory_order_relaxed);
        const float pick = pick_.load(std::memory_order_relaxed);
        const float symp = symp_.load(std::memory_order_relaxed);
        for (size_t i = 0; i < n; ++i) {
            const float tr = inputs[1].audioOrCv[i];
            if (tr > 0.5f && prevTrig_ <= 0.5f) wg_->pluck(0.85f);
            prevTrig_ = tr;
            const float f0 = 261.625565f * std::pow(2.0f, std::clamp(inputs[0].audioOrCv[i], -4.0f, 4.0f));
            outputs[0].audioOrCv[i] = wg_->processSample(f0, damp, decay, pick, symp);
        }
    }

private:
    std::unique_ptr<WaveguideStringKernel> wg_;
    std::atomic<float> damp_{0.32f}, decay_{0.995f}, pick_{0.22f}, symp_{0.18f};
    float prevTrig_ = 0.0f;
};

// 4. inst.modal_perc — 12-Mode Coupled Resonator Bank
class ModalPercNode final : public NodeProcessor {
public:
    ModalPercNode() { bank_.prepare(48000.0); }
    const char* getTypeId() const noexcept override { return "inst.modal_perc"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {{"pitchCv", SignalType::CV, false}, {"trigCv", SignalType::CV, false}, {"out", SignalType::Audio, true}};
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"geometry", "Acoustic Body", 0.0f, 3.0f, 0.0f, 1.0f, "", "Marimba|Vibe|Bell|Membrane", 1.0f},
            {"decay", "Ring Time", 0.05f, 4.0f, 0.95f, 1.0f, "s"},
            {"ratio", "Inharmonicity", 0.0f, 1.5f, 0.85f, 1.0f, ""},
            {"strikePos", "Mallet Position", 0.05f, 0.95f, 0.28f, 1.0f, ""},
            {"hardness", "Mallet Hardness", 0.05f, 1.0f, 0.7f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double sr, size_t) override { bank_.prepare(sr); }
    void reset() noexcept override { bank_.reset(); prevTr_ = 0.0f; }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) geom_.store(static_cast<ModalResonatorBank12::Geometry>(std::clamp(static_cast<int>(std::round(v)), 0, 3)), std::memory_order_relaxed);
        else if (idx == 1) decay_.store(std::clamp(v, 0.05f, 4.0f), std::memory_order_relaxed);
        else if (idx == 2) inharm_.store(std::clamp(v, 0.0f, 1.5f), std::memory_order_relaxed);
        else if (idx == 3) strikePos_.store(std::clamp(v, 0.05f, 0.95f), std::memory_order_relaxed);
        else if (idx == 4) hard_.store(std::clamp(v, 0.05f, 1.0f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        const auto geom = geom_.load(std::memory_order_relaxed);
        const float decay = decay_.load(std::memory_order_relaxed);
        const float inharm = inharm_.load(std::memory_order_relaxed);
        const float strikePos = strikePos_.load(std::memory_order_relaxed);
        const float hard = hard_.load(std::memory_order_relaxed);
        for (size_t i = 0; i < n; ++i) {
            const float tr = inputs[1].audioOrCv[i];
            if (tr > 0.5f && prevTr_ <= 0.5f) bank_.excite(strikePos, hard);
            prevTr_ = tr;
            const float f0 = 220.0f * std::pow(2.0f, std::clamp(inputs[0].audioOrCv[i], -3.0f, 4.0f));
            outputs[0].audioOrCv[i] = bank_.processSample(f0, decay, inharm, geom);
        }
    }

private:
    ModalResonatorBank12 bank_;
    std::atomic<ModalResonatorBank12::Geometry> geom_{ModalResonatorBank12::Geometry::Marimba};
    std::atomic<float> decay_{0.95f}, inharm_{0.85f}, strikePos_{0.28f}, hard_{0.7f};
    float prevTr_ = 0.0f;
};

} // namespace

void register_inst_additive(NodeRegistry& reg)    { reg.registerType<Additive100SynthNode>("Additive 100-Partial Synth", "Instruments"); }
void register_inst_fm4_dx(NodeRegistry& reg)      { reg.registerType<Fm4DxNode>("4-Op DX FM Synth (8 Algo)", "Instruments"); }
void register_inst_karplus_pro(NodeRegistry& reg) { reg.registerType<KarplusProNode>("Karplus-Strong Pro (Thiran)", "Instruments"); }
void register_inst_modal_perc(NodeRegistry& reg)  { reg.registerType<ModalPercNode>("Modal Percussion (12m)", "Instruments"); }

void registerInstrumentMacroNodes6BPart2(NodeRegistry& reg);

void registerInstrumentMacroNodes6B(NodeRegistry& reg)
{
    register_inst_additive(reg);
    register_inst_fm4_dx(reg);
    register_inst_karplus_pro(reg);
    register_inst_modal_perc(reg);
    registerInstrumentMacroNodes6BPart2(reg);
}

} // namespace plugit::nodes
