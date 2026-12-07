#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/SelectiveNodes.h"
#include "plugit/core/dsp/DspMath.h"
#include "plugit/core/dsp/SamplerEngines6B.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <memory>

namespace plugit::nodes {

using namespace plugit::core;
using namespace plugit::core::dsp;

namespace {

// 6. sampler.granular_cloud — 6-Grain Windowed Cloud Sampler over Stereo Ring
class GranularCloudSamplerNode final : public NodeProcessor {
public:
    static constexpr size_t kCap = 8192;
    GranularCloudSamplerNode() { bufL_ = std::make_unique<std::array<float, kCap>>(); bufR_ = std::make_unique<std::array<float, kCap>>(); reset(); }
    const char* getTypeId() const noexcept override { return "sampler.granular_cloud"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"inL", SignalType::Audio, false}, {"inR", SignalType::Audio, false}, {"modCv", SignalType::CV, false},
            {"outL", SignalType::Audio, true}, {"outR", SignalType::Audio, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"position", "Cloud Center", 0.02f, 0.98f, 0.25f, 1.0f, ""},
            {"grainMs", "Grain Size", 12.0f, 320.0f, 85.0f, 1.0f, "ms"},
            {"pitch", "Grain Pitch", 0.25f, 2.5f, 1.0f, 1.0f, "x"},
            {"spray", "Random Spray", 0.0f, 1.0f, 0.35f, 1.0f, ""},
            {"mix", "Dry/Wet", 0.0f, 1.0f, 0.75f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double sr, size_t) override { sr_ = std::max(8000.0, sr); reset(); }
    void reset() noexcept override
    {
        if (bufL_) bufL_->fill(0.0f);
        if (bufR_) bufR_->fill(0.0f);
        wr_ = 0;
        for (size_t g = 0; g < 6; ++g) { gPh_[g] = static_cast<float>(g) / 6.0f; gPos_[g] = 400.0 * static_cast<double>(g + 1); }
    }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) pos_.store(std::clamp(v, 0.02f, 0.98f), std::memory_order_relaxed);
        else if (idx == 1) grainMs_.store(std::clamp(v, 12.0f, 320.0f), std::memory_order_relaxed);
        else if (idx == 2) pitch_.store(std::clamp(v, 0.25f, 2.5f), std::memory_order_relaxed);
        else if (idx == 3) spray_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
        else if (idx == 4) mix_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        if (!bufL_ || !bufR_) return;
        const float srF = static_cast<float>(sr_);
        const float pos = pos_.load(std::memory_order_relaxed);
        const float grainMs = grainMs_.load(std::memory_order_relaxed);
        const float pitch = pitch_.load(std::memory_order_relaxed);
        const float spray = spray_.load(std::memory_order_relaxed);
        const float mix = mix_.load(std::memory_order_relaxed);
        const float inc = 1.0f / std::max(64.0f, grainMs * 0.001f * srF);
        for (size_t i = 0; i < n; ++i) {
            (*bufL_)[wr_] = inputs[0].audioOrCv[i];
            (*bufR_)[wr_] = inputs[1].audioOrCv[i];
            wr_ = (wr_ + 1) % kCap;

            float sumL = 0.0f, sumR = 0.0f;
            for (size_t g = 0; g < 6; ++g) {
                gPh_[g] += inc;
                if (gPh_[g] >= 1.0f) {
                    gPh_[g] -= 1.0f;
                    rng_ = rng_ * 1664525u + 1013904223u;
                    const float jitter = ((static_cast<float>(rng_ >> 8) / 16777216.0f) - 0.5f) * spray * 1800.0f;
                    const float target = std::clamp(pos + inputs[2].audioOrCv[i] * 0.25f, 0.05f, 0.95f) * static_cast<float>(kCap - 64);
                    gPos_[g] = std::fmod(static_cast<double>(std::max(16.0f, target + jitter)), static_cast<double>(kCap));
                }
                const float win = 0.5f * (1.0f - std::cos(kTwoPi * gPh_[g]));
                sumL += hermiteSampleAt(bufL_->data(), kCap, gPos_[g], true) * win * 0.34f;
                sumR += hermiteSampleAt(bufR_->data(), kCap, gPos_[g], true) * win * 0.34f;
                gPos_[g] += static_cast<double>(pitch);
                if (gPos_[g] >= static_cast<double>(kCap)) gPos_[g] -= static_cast<double>(kCap);
            }
            outputs[0].audioOrCv[i] = sanitizeSample(inputs[0].audioOrCv[i] * (1.0f - mix) + sumL * mix);
            outputs[1].audioOrCv[i] = sanitizeSample(inputs[1].audioOrCv[i] * (1.0f - mix) + sumR * mix);
        }
    }

private:
    double sr_ = 48000.0;
    std::unique_ptr<std::array<float, kCap>> bufL_, bufR_;
    size_t wr_ = 0;
    std::array<float, 6> gPh_{};
    std::array<double, 6> gPos_{};
    std::atomic<float> pos_{0.25f}, grainMs_{85.0f}, pitch_{1.0f}, spray_{0.35f}, mix_{0.75f};
    uint32_t rng_ = 2468135u;
};

// 7. sampler.wavetable_morph — 4-Frame 256-Sample 3D Wavetable Scanner w/ Spectral Warp
class WavetableMorphSamplerNode final : public NodeProcessor {
public:
    WavetableMorphSamplerNode() { buildTables(); }
    const char* getTypeId() const noexcept override { return "sampler.wavetable_morph"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"pitchCv", SignalType::CV, false}, {"morphCv", SignalType::CV, false},
            {"outL", SignalType::Audio, true}, {"outR", SignalType::Audio, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"morph", "Table Morph", 0.0f, 1.0f, 0.35f, 1.0f, ""},
            {"warp", "Phase Warp", -0.8f, 0.8f, 0.0f, 1.0f, ""},
            {"detune", "Stereo Detune", 0.0f, 0.04f, 0.008f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double sr, size_t) override { sr_ = std::max(8000.0, sr); reset(); }
    void reset() noexcept override { phL_ = 0.0; phR_ = 0.0; }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) morph_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
        else if (idx == 1) warp_.store(std::clamp(v, -0.8f, 0.8f), std::memory_order_relaxed);
        else if (idx == 2) detune_.store(std::clamp(v, 0.0f, 0.04f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        const float morph = morph_.load(std::memory_order_relaxed);
        const float warp = warp_.load(std::memory_order_relaxed);
        const float detune = detune_.load(std::memory_order_relaxed);
        for (size_t i = 0; i < n; ++i) {
            const float f0 = 220.0f * std::pow(2.0f, std::clamp(inputs[0].audioOrCv[i], -4.0f, 4.0f));
            const float m = std::clamp(morph + inputs[1].audioOrCv[i] * 0.5f, 0.0f, 1.0f) * 3.0f;
            const size_t t0 = std::min<size_t>(2, static_cast<size_t>(m));
            const float frac = m - static_cast<float>(t0);

            phL_ += static_cast<double>(f0 * (1.0f - detune)) / sr_;
            phR_ += static_cast<double>(f0 * (1.0f + detune)) / sr_;
            phL_ -= std::floor(phL_);
            phR_ -= std::floor(phR_);

            auto sampleTable = [&](double ph) noexcept {
                const float warped = std::clamp(static_cast<float>(ph) + warp * 0.25f * std::sin(static_cast<float>(ph) * kTwoPi), 0.0f, 0.9999f);
                const float a = hermiteSampleAt(tables_[t0].data(), 256, static_cast<double>(warped) * 256.0, true);
                const float b = hermiteSampleAt(tables_[t0 + 1].data(), 256, static_cast<double>(warped) * 256.0, true);
                return sanitizeSample(a * (1.0f - frac) + b * frac);
            };
            outputs[0].audioOrCv[i] = sampleTable(phL_);
            outputs[1].audioOrCv[i] = sampleTable(phR_);
        }
    }

private:
    void buildTables() noexcept
    {
        for (size_t t = 0; t < 4; ++t) {
            for (size_t i = 0; i < 256; ++i) {
                const float w = kTwoPi * static_cast<float>(i) / 256.0f;
                float y = 0.0f;
                const size_t maxH = 1 + t * 5;
                for (size_t h = 1; h <= maxH; ++h)
                    y += std::sin(w * static_cast<float>(h)) / std::pow(static_cast<float>(h), 0.9f);
                tables_[t][i] = y * 0.45f;
            }
        }
    }
    double sr_ = 48000.0, phL_ = 0.0, phR_ = 0.0;
    std::atomic<float> morph_{0.35f}, warp_{0.0f}, detune_{0.008f};
    std::array<std::array<float, 256>, 4> tables_{};
};

// 8-10. LoopStretch (Dual-Head Crossfade Time Stretch), OneshotTrig, TapeLooper (Varispeed SOS)
class LooperVariantNode final : public NodeProcessor {
public:
    enum class Kind { LoopStretch, OneshotTrig, TapeLooper };
    static constexpr size_t kCap = 96000;
    LooperVariantNode(const char* id, Kind k) : typeId_(id), kind_(k)
    {
        bufL_ = std::make_unique<std::array<float, kCap>>();
        bufR_ = std::make_unique<std::array<float, kCap>>();
        reset();
    }
    const char* getTypeId() const noexcept override { return typeId_; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"inL", SignalType::Audio, false}, {"inR", SignalType::Audio, false}, {"trigCv", SignalType::CV, false},
            {"outL", SignalType::Audio, true}, {"outR", SignalType::Audio, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"speed", "Speed / Stretch", -2.0f, 2.0f, 1.0f, 1.0f, "x"},
            {"feedback", "SOS Feedback", 0.0f, 0.95f, 0.72f, 1.0f, ""},
            {"mix", "Dry/Wet", 0.0f, 1.0f, 0.85f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double sr, size_t) override { sr_ = std::max(8000.0, sr); reset(); }
    void reset() noexcept override
    {
        if (bufL_) bufL_->fill(0.0f);
        if (bufR_) bufR_->fill(0.0f);
        wr_ = 0; rdA_ = 0.0; rdB_ = 2048.0; xfPhase_ = 0.0; env_ = 0.0f; prevTr_ = 0.0f;
    }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) speed_.store(std::clamp(v, -2.0f, 2.0f), std::memory_order_relaxed);
        else if (idx == 1) fb_.store(std::clamp(v, 0.0f, 0.95f), std::memory_order_relaxed);
        else if (idx == 2) mix_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        if (!bufL_ || !bufR_) return;
        const float speed = speed_.load(std::memory_order_relaxed);
        const float fb = fb_.load(std::memory_order_relaxed);
        const float mix = mix_.load(std::memory_order_relaxed);
        for (size_t i = 0; i < n; ++i) {
            const float inL = inputs[0].audioOrCv[i], inR = inputs[1].audioOrCv[i];
            const float tr = inputs[2].audioOrCv[i];
            if (tr > 0.5f && prevTr_ <= 0.5f) { env_ = 1.0f; if (kind_ == Kind::OneshotTrig) rdA_ = 0.0; }
            prevTr_ = tr;

            if (kind_ == Kind::LoopStretch) {
                // Dual-head Hann-windowed crossfade pitch/time stretch engine
                static constexpr double kGrainLen = 4096.0;
                const double halfG = kGrainLen * 0.5;
                const float wA = 0.5f * (1.0f - std::cos(kTwoPi * static_cast<float>(xfPhase_)));
                const float wB = 1.0f - wA;
                const float aL = hermiteSampleAt(bufL_->data(), kCap, rdA_, true);
                const float aR = hermiteSampleAt(bufR_->data(), kCap, rdA_, true);
                const float bL = hermiteSampleAt(bufL_->data(), kCap, rdB_, true);
                const float bR = hermiteSampleAt(bufR_->data(), kCap, rdB_, true);
                (*bufL_)[wr_] = inL;
                (*bufR_)[wr_] = inR;
                const float yL = aL * wA + bL * wB;
                const float yR = aR * wA + bR * wB;
                outputs[0].audioOrCv[i] = sanitizeSample(inL * (1.0f - mix) + yL * mix);
                outputs[1].audioOrCv[i] = sanitizeSample(inR * (1.0f - mix) + yR * mix);
                wr_ = (wr_ + 1) % kCap;
                const double spd = static_cast<double>(speed);
                rdA_ = std::fmod(rdA_ + spd + static_cast<double>(kCap), static_cast<double>(kCap));
                rdB_ = std::fmod(rdB_ + spd + static_cast<double>(kCap), static_cast<double>(kCap));
                const double prevPh = xfPhase_;
                xfPhase_ += 1.0 / kGrainLen;
                if (prevPh < 0.5 && xfPhase_ >= 0.5)
                    rdA_ = std::fmod(static_cast<double>(wr_) - halfG + static_cast<double>(kCap), static_cast<double>(kCap));
                if (xfPhase_ >= 1.0) {
                    xfPhase_ -= 1.0;
                    rdB_ = std::fmod(static_cast<double>(wr_) - halfG + static_cast<double>(kCap), static_cast<double>(kCap));
                }
                continue;
            }

            const float sL = hermiteSampleAt(bufL_->data(), kCap, rdA_, true);
            const float sR = hermiteSampleAt(bufR_->data(), kCap, rdA_, true);
            if (kind_ == Kind::TapeLooper) {
                (*bufL_)[wr_] = sanitizeSample(inL + sL * fb);
                (*bufR_)[wr_] = sanitizeSample(inR + sR * fb);
            } else {
                (*bufL_)[wr_] = inL;
                (*bufR_)[wr_] = inR;
            }
            wr_ = (wr_ + 1) % kCap;

            const double spd = (std::abs(speed) < 0.05f) ? 1.0 : static_cast<double>(speed);
            rdA_ = std::fmod(rdA_ + spd + static_cast<double>(kCap), static_cast<double>(kCap));
            env_ *= 0.9992f;
            const float gain = (kind_ == Kind::OneshotTrig) ? env_ : 1.0f;
            outputs[0].audioOrCv[i] = sanitizeSample(inL * (1.0f - mix) + sL * gain * mix);
            outputs[1].audioOrCv[i] = sanitizeSample(inR * (1.0f - mix) + sR * gain * mix);
        }
    }

private:
    const char* typeId_;
    Kind kind_;
    double sr_ = 48000.0, rdA_ = 0.0, rdB_ = 2048.0, xfPhase_ = 0.0;
    std::unique_ptr<std::array<float, kCap>> bufL_, bufR_;
    size_t wr_ = 0;
    std::atomic<float> speed_{1.0f}, fb_{0.72f}, mix_{0.85f};
    float env_ = 0.0f, prevTr_ = 0.0f;
};

} // namespace

template <typename NodeT, typename... Args>
void regSamplerP2(NodeRegistry& reg, const char* id, const char* name, Args... args)
{
    NodeT proto(id, args...);
    auto ports = proto.getPorts();
    auto params = proto.getParameters();
    NodeMetadata meta{
        .typeId = id, .displayName = name, .category = "Samplers & Clips",
        .ports = std::vector<PortDescriptor>(ports.begin(), ports.end()),
        .parameters = std::vector<ParameterDescriptor>(params.begin(), params.end()),
    };
    reg.registerNode(std::move(meta), [id, args...]() { return std::make_unique<NodeT>(id, args...); });
}

void register_sampler_granular_cloud(NodeRegistry& reg)  { reg.registerType<GranularCloudSamplerNode>("Granular Cloud Sampler (6g)", "Samplers & Clips"); }
void register_sampler_wavetable_morph(NodeRegistry& reg) { reg.registerType<WavetableMorphSamplerNode>("3D Wavetable Morph Synth", "Samplers & Clips"); }
void register_sampler_loop_stretch(NodeRegistry& reg)    { regSamplerP2<LooperVariantNode>(reg, "sampler.loop_stretch", "Time-Stretch Looper", LooperVariantNode::Kind::LoopStretch); }
void register_sampler_oneshot_trig(NodeRegistry& reg)    { regSamplerP2<LooperVariantNode>(reg, "sampler.oneshot_trig", "One-Shot Trigger", LooperVariantNode::Kind::OneshotTrig); }
void register_sampler_tape_looper(NodeRegistry& reg)     { regSamplerP2<LooperVariantNode>(reg, "sampler.tape_looper", "SOS Varispeed Tape Looper", LooperVariantNode::Kind::TapeLooper); }

void registerSamplerClipPartialsNodes6BPart2(NodeRegistry& reg)
{
    register_sampler_granular_cloud(reg);
    register_sampler_wavetable_morph(reg);
    register_sampler_loop_stretch(reg);
    register_sampler_oneshot_trig(reg);
    register_sampler_tape_looper(reg);
}

} // namespace plugit::nodes
