#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/SelectiveNodes.h"
#include "plugit/core/dsp/DspMath.h"
#include "plugit/core/dsp/GranularEngine.h"
#include "plugit/core/dsp/MultibandOtt.h"
#include "plugit/core/dsp/SpectralFft.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <complex>

namespace plugit::nodes {
namespace {

using namespace plugit::core;

// 97. fx.spectral_freeze
class SpectralFreezeNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "fx.spectral_freeze"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"inL", SignalType::Audio, false},
            {"inR", SignalType::Audio, false},
            {"freezeCv", SignalType::CV, false},
            {"outL", SignalType::Audio, true},
            {"outR", SignalType::Audio, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"freeze", "Freeze", 0.0f, 1.0f, 0.0f, 1.0f, ""},
            {"blur", "Spectral Blur", 0.0f, 0.99f, 0.7f, 1.0f, ""},
            {"mix", "Mix", 0.0f, 1.0f, 1.0f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double sr, size_t) override { fftL_.prepare(sr, 512); fftR_.prepare(sr, 512); }
    void reset() noexcept override { fftL_.reset(); fftR_.reset(); }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) freeze_.store(v >= 0.5f ? 1 : 0, std::memory_order_relaxed);
        if (idx == 1) blur_.store(std::clamp(v, 0.0f, 0.99f), std::memory_order_relaxed);
        if (idx == 2) mix_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const bool frParam = freeze_.load(std::memory_order_relaxed) != 0;
        const float blur = blur_.load(std::memory_order_relaxed);
        const float mix = mix_.load(std::memory_order_relaxed);
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);

        auto runCh = [&](dsp::SpectralFftEngine& eng, float inS, bool fr) -> float {
            return eng.processSample(inS, 0.0f, [&](auto& binsA, auto&, size_t numBins, double) {
                if (fr) {
                    if (!eng.hasFrozenFrame_) {
                        for (size_t k = 0; k < numBins; ++k) {
                            eng.freezeMags_[k] = std::abs(binsA[k]);
                            eng.freezePhases_[k] = std::arg(binsA[k]);
                        }
                        eng.hasFrozenFrame_ = true;
                    } else {
                        for (size_t k = 0; k < numBins; ++k) {
                            eng.freezePhases_[k] += 0.25f * static_cast<float>(k);
                            binsA[k] = std::polar(eng.freezeMags_[k], eng.freezePhases_[k]);
                        }
                    }
                } else {
                    for (size_t k = 0; k < numBins; ++k) {
                        const float m = std::abs(binsA[k]);
                        eng.freezeMags_[k] = eng.freezeMags_[k] * blur + m * (1.0f - blur);
                        if (blur > 0.05f)
                            binsA[k] = std::polar(eng.freezeMags_[k], std::arg(binsA[k]));
                    }
                    eng.hasFrozenFrame_ = false;
                }
            });
        };

        for (size_t i = 0; i < n; ++i) {
            const float xL = inputs[0].audioOrCv[i];
            const float xR = inputs[1].audioOrCv[i];
            const bool fr = frParam || (inputs[2].audioOrCv[i] > 0.5f);
            const float yL = runCh(fftL_, xL, fr);
            const float yR = runCh(fftR_, xR, fr);
            outputs[0].audioOrCv[i] = xL * (1.0f - mix) + yL * mix;
            outputs[1].audioOrCv[i] = xR * (1.0f - mix) + yR * mix;
        }
    }
private:
    dsp::SpectralFftEngine fftL_, fftR_;
    std::atomic<int> freeze_{0};
    std::atomic<float> blur_{0.7f}, mix_{1.0f};
};

// 98. fx.spectral_filter
class SpectralFilterNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "fx.spectral_filter"; }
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
            {"cutoffHz", "Cutoff", 60.0f, 18000.0f, 2400.0f, 0.35f, "Hz"},
            {"tilt", "Spectral Tilt", -1.0f, 1.0f, 0.0f, 1.0f, ""},
            {"comb", "Bin Comb", 0.0f, 1.0f, 0.0f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double sr, size_t) override { fftL_.prepare(sr, 512); fftR_.prepare(sr, 512); }
    void reset() noexcept override { fftL_.reset(); fftR_.reset(); }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) cutoff_.store(std::clamp(v, 60.0f, 18000.0f), std::memory_order_relaxed);
        if (idx == 1) tilt_.store(std::clamp(v, -1.0f, 1.0f), std::memory_order_relaxed);
        if (idx == 2) comb_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const float fc = cutoff_.load(std::memory_order_relaxed);
        const float tilt = tilt_.load(std::memory_order_relaxed);
        const float comb = comb_.load(std::memory_order_relaxed);
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);

        auto xform = [&](auto& binsA, auto&, size_t numBins, double sr) {
            const float binHz = static_cast<float>(sr) / static_cast<float>(fftL_.fftSize());
            for (size_t k = 0; k < numBins; ++k) {
                const float f = static_cast<float>(k) * binHz;
                float gain = (f <= fc) ? 1.0f : std::max(0.0f, 1.0f - (f - fc) / std::max(200.0f, fc));
                const float normK = static_cast<float>(k) / static_cast<float>(std::max<size_t>(1, numBins - 1));
                gain *= std::pow(std::max(0.05f, normK + 0.05f), tilt);
                if (comb > 0.01f && ((k & 3u) >= 2u)) gain *= (1.0f - comb);
                binsA[k] *= gain;
            }
        };
        for (size_t i = 0; i < n; ++i) {
            outputs[0].audioOrCv[i] = fftL_.processSample(inputs[0].audioOrCv[i], 0.0f, xform);
            outputs[1].audioOrCv[i] = fftR_.processSample(inputs[1].audioOrCv[i], 0.0f, xform);
        }
    }
private:
    dsp::SpectralFftEngine fftL_, fftR_;
    std::atomic<float> cutoff_{2400.0f}, tilt_{0.0f}, comb_{0.0f};
};

// 99. fx.spectral_morph
class SpectralMorphNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "fx.spectral_morph"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"inA", SignalType::Audio, false}, {"inB", SignalType::Audio, false},
            {"out", SignalType::Audio, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"morph", "Morph A/B", 0.0f, 1.0f, 0.5f, 1.0f, ""},
            {"crossSynth", "Cross Synth", 0.0f, 1.0f, 0.0f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double sr, size_t) override { fft_.prepare(sr, 512); }
    void reset() noexcept override { fft_.reset(); }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) morph_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
        if (idx == 1) cross_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const float m = morph_.load(std::memory_order_relaxed);
        const float cr = cross_.load(std::memory_order_relaxed);
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        for (size_t i = 0; i < n; ++i) {
            outputs[0].audioOrCv[i] = fft_.processSample(inputs[0].audioOrCv[i], inputs[1].audioOrCv[i],
                [m, cr](auto& binsA, const auto& binsB, size_t numBins, double) {
                    for (size_t k = 0; k < numBins; ++k) {
                        const float magA = std::abs(binsA[k]);
                        const float magB = std::abs(binsB[k]);
                        const float interpMag = magA * (1.0f - m) + magB * m;
                        const float crossMag = std::sqrt(magA * magB) * 0.7f;
                        const float mag = interpMag * (1.0f - cr) + crossMag * cr;
                        binsA[k] = std::polar(mag, std::arg(binsA[k]));
                    }
                });
        }
    }
private:
    dsp::SpectralFftEngine fft_;
    std::atomic<float> morph_{0.5f}, cross_{0.0f};
};

// 100. fx.vocoder
class VocoderNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "fx.vocoder"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"carrier", SignalType::Audio, false}, {"modulator", SignalType::Audio, false},
            {"out", SignalType::Audio, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"release", "Release", 0.05f, 0.96f, 0.65f, 1.0f, ""},
            {"shift", "Formant Shift", 0.5f, 2.0f, 1.0f, 1.0f, ""},
            {"mix", "Mix", 0.0f, 1.0f, 1.0f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double sr, size_t) override { fft_.prepare(sr, 512); envBins_.assign(fft_.numBins(), 0.0f); }
    void reset() noexcept override { fft_.reset(); std::fill(envBins_.begin(), envBins_.end(), 0.0f); }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) release_.store(std::clamp(v, 0.05f, 0.96f), std::memory_order_relaxed);
        if (idx == 1) shift_.store(std::clamp(v, 0.5f, 2.0f), std::memory_order_relaxed);
        if (idx == 2) mix_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const float rel = release_.load(std::memory_order_relaxed);
        const float sh = shift_.load(std::memory_order_relaxed);
        const float mix = mix_.load(std::memory_order_relaxed);
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        for (size_t i = 0; i < n; ++i) {
            const float car = inputs[0].audioOrCv[i];
            const float mod = inputs[1].audioOrCv[i];
            const float y = fft_.processSample(car, mod, [&](auto& binsA, const auto& binsB, size_t numBins, double) {
                for (size_t k = 0; k < numBins; ++k) {
                    const float m = std::abs(binsB[k]) * 0.25f;
                    envBins_[k] = (m > envBins_[k]) ? m : (envBins_[k] * rel + m * (1.0f - rel));
                }
                for (size_t k = 0; k < numBins; ++k) {
                    const size_t srcK = std::min<size_t>(numBins - 1, static_cast<size_t>(static_cast<float>(k) / sh));
                    binsA[k] *= std::clamp(envBins_[srcK], 0.0f, 4.0f);
                }
            });
            outputs[0].audioOrCv[i] = car * (1.0f - mix) + y * mix;
        }
    }
private:
    dsp::SpectralFftEngine fft_;
    std::vector<float> envBins_;
    std::atomic<float> release_{0.65f}, shift_{1.0f}, mix_{1.0f};
};

// 101. fx.ott_multiband
class OttMultibandNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "fx.ott_multiband"; }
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
            {"depth", "Depth", 0.0f, 1.0f, 0.75f, 1.0f, ""},
            {"time", "Time", 0.2f, 3.0f, 1.0f, 1.0f, ""},
            {"low", "Low Gain", 0.25f, 2.5f, 1.0f, 1.0f, ""},
            {"mid", "Mid Gain", 0.25f, 2.5f, 1.0f, 1.0f, ""},
            {"high", "High Gain", 0.25f, 2.5f, 1.0f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double sr, size_t) override { ott_.prepare(sr); }
    void reset() noexcept override { ott_.reset(); }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) depth_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
        if (idx == 1) time_.store(std::clamp(v, 0.2f, 3.0f), std::memory_order_relaxed);
        if (idx == 2) low_.store(std::clamp(v, 0.25f, 2.5f), std::memory_order_relaxed);
        if (idx == 3) mid_.store(std::clamp(v, 0.25f, 2.5f), std::memory_order_relaxed);
        if (idx == 4) high_.store(std::clamp(v, 0.25f, 2.5f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const float d = depth_.load(std::memory_order_relaxed);
        const float t = time_.load(std::memory_order_relaxed);
        const float lg = low_.load(std::memory_order_relaxed);
        const float mg = mid_.load(std::memory_order_relaxed);
        const float hg = high_.load(std::memory_order_relaxed);
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        for (size_t i = 0; i < n; ++i) {
            float yL = 0.0f, yR = 0.0f;
            ott_.processSample(inputs[0].audioOrCv[i], inputs[1].audioOrCv[i], d, t, lg, mg, hg, yL, yR);
            outputs[0].audioOrCv[i] = yL;
            outputs[1].audioOrCv[i] = yR;
        }
    }
private:
    dsp::MultibandOttEngine ott_;
    std::atomic<float> depth_{0.75f}, time_{1.0f}, low_{1.0f}, mid_{1.0f}, high_{1.0f};
};

// 102. fx.granular_clouds
class GranularCloudsNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "fx.granular_clouds"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"inL", SignalType::Audio, false}, {"inR", SignalType::Audio, false},
            {"posCv", SignalType::CV, false},
            {"outL", SignalType::Audio, true}, {"outR", SignalType::Audio, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"position", "Position", 0.02f, 0.98f, 0.35f, 1.0f, ""},
            {"sizeSec", "Grain Size", 0.015f, 0.45f, 0.12f, 0.5f, "s"},
            {"density", "Density", 2.0f, 65.0f, 24.0f, 0.6f, "Hz"},
            {"pitch", "Pitch", -24.0f, 24.0f, 0.0f, 1.0f, "st"},
            {"spread", "Spread", 0.0f, 1.0f, 0.6f, 1.0f, ""},
            {"freeze", "Freeze", 0.0f, 1.0f, 0.0f, 1.0f, ""},
            {"mix", "Mix", 0.0f, 1.0f, 0.55f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double sr, size_t) override { engine_.prepare(sr, 2.0, false); }
    void reset() noexcept override { engine_.reset(); }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) pos_.store(std::clamp(v, 0.02f, 0.98f), std::memory_order_relaxed);
        if (idx == 1) size_.store(std::clamp(v, 0.015f, 0.45f), std::memory_order_relaxed);
        if (idx == 2) density_.store(std::clamp(v, 2.0f, 65.0f), std::memory_order_relaxed);
        if (idx == 3) pitch_.store(std::clamp(v, -24.0f, 24.0f), std::memory_order_relaxed);
        if (idx == 4) spread_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
        if (idx == 5) freeze_.store(v >= 0.5f ? 1 : 0, std::memory_order_relaxed);
        if (idx == 6) mix_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const float p = pos_.load(std::memory_order_relaxed);
        const float sz = size_.load(std::memory_order_relaxed);
        const float dn = density_.load(std::memory_order_relaxed);
        const float pt = pitch_.load(std::memory_order_relaxed);
        const float sp = spread_.load(std::memory_order_relaxed);
        const bool fr = freeze_.load(std::memory_order_relaxed) != 0;
        const float mix = mix_.load(std::memory_order_relaxed);
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        for (size_t i = 0; i < n; ++i) {
            const float xL = inputs[0].audioOrCv[i];
            const float xR = inputs[1].audioOrCv[i];
            const float posMod = std::clamp(p + inputs[2].audioOrCv[i] * 0.4f, 0.02f, 0.98f);
            float wL = 0.0f, wR = 0.0f;
            engine_.processSample(xL, xR, posMod, sz, dn, pt, sp, fr, wL, wR);
            outputs[0].audioOrCv[i] = xL * (1.0f - mix) + wL * mix;
            outputs[1].audioOrCv[i] = xR * (1.0f - mix) + wR * mix;
        }
    }
private:
    dsp::GranularCloudEngine engine_;
    std::atomic<float> pos_{0.35f}, size_{0.12f}, density_{24.0f}, pitch_{0.0f}, spread_{0.6f}, mix_{0.55f};
    std::atomic<int> freeze_{0};
};

// 103. osc.granular
class GranularOscNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "osc.granular"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"pitchCv", SignalType::CV, false}, {"posCv", SignalType::CV, false},
            {"outL", SignalType::Audio, true}, {"outR", SignalType::Audio, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"position", "Scan Pos", 0.05f, 0.95f, 0.4f, 1.0f, ""},
            {"sizeSec", "Grain Size", 0.02f, 0.35f, 0.14f, 0.5f, "s"},
            {"density", "Density", 4.0f, 60.0f, 22.0f, 1.0f, "Hz"},
            {"spread", "Stereo", 0.0f, 1.0f, 0.7f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double sr, size_t) override { engine_.prepare(sr, 2.0, true); }
    void reset() noexcept override { engine_.reset(); }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) pos_.store(std::clamp(v, 0.05f, 0.95f), std::memory_order_relaxed);
        if (idx == 1) size_.store(std::clamp(v, 0.02f, 0.35f), std::memory_order_relaxed);
        if (idx == 2) density_.store(std::clamp(v, 4.0f, 60.0f), std::memory_order_relaxed);
        if (idx == 3) spread_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const float p = pos_.load(std::memory_order_relaxed);
        const float sz = size_.load(std::memory_order_relaxed);
        const float dn = density_.load(std::memory_order_relaxed);
        const float sp = spread_.load(std::memory_order_relaxed);
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        for (size_t i = 0; i < n; ++i) {
            const float st = std::clamp(inputs[0].audioOrCv[i] * 12.0f, -24.0f, 24.0f);
            const float posM = std::clamp(p + inputs[1].audioOrCv[i] * 0.4f, 0.05f, 0.95f);
            float oL = 0.0f, oR = 0.0f;
            engine_.processSample(0.0f, 0.0f, posM, sz, dn, st, sp, true, oL, oR);
            outputs[0].audioOrCv[i] = oL;
            outputs[1].audioOrCv[i] = oR;
        }
    }
private:
    dsp::GranularCloudEngine engine_;
    std::atomic<float> pos_{0.4f}, size_{0.14f}, density_{22.0f}, spread_{0.7f};
};

} // namespace

void register_fx_spectral_freeze(NodeRegistry& r) { r.registerType<SpectralFreezeNode>("Spectral Freeze", "Spectral"); }
void register_fx_spectral_filter(NodeRegistry& r) { r.registerType<SpectralFilterNode>("Spectral Filter", "Spectral"); }
void register_fx_spectral_morph(NodeRegistry& r)  { r.registerType<SpectralMorphNode>("Spectral Morph", "Spectral"); }
void register_fx_vocoder(NodeRegistry& r)         { r.registerType<VocoderNode>("Spectral Vocoder", "Spectral"); }
void register_fx_ott_multiband(NodeRegistry& r)   { r.registerType<OttMultibandNode>("OTT Multiband Comp", "Dynamics"); }
void register_fx_granular_clouds(NodeRegistry& r) { r.registerType<GranularCloudsNode>("Granular Clouds FX", "Granular"); }
void register_osc_granular(NodeRegistry& r)       { r.registerType<GranularOscNode>("Granular Cloud Osc", "Oscillators"); }

void registerAdvancedDspNodes(NodeRegistry& r)
{
    register_fx_spectral_freeze(r);
    register_fx_spectral_filter(r);
    register_fx_spectral_morph(r);
    register_fx_vocoder(r);
    register_fx_ott_multiband(r);
    register_fx_granular_clouds(r);
    register_osc_granular(r);
}

} // namespace plugit::nodes
