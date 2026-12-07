#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/SelectiveNodes.h"
#include "plugit/core/dsp/DspMath.h"
#include "plugit/core/dsp/PartitionedConvolver.h"
#include "plugit/core/dsp/ReverbTopologies6B.h"
#include "plugit/core/dsp/WavLoader.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <memory>

namespace plugit::nodes {

using namespace plugit::core;
using namespace plugit::core::dsp;

void registerConvolverAndReverbNodes6BPart2(NodeRegistry&);

namespace {

// 1-3 & 5-6. Partitioned Stereo Convolver Family (Hall Convolver, IR Loader, Reverse Reverb, Guitar Cabinet IR)
class PartitionedConvolverNode final : public NodeProcessor {
public:
    PartitionedConvolverNode(const char* typeId, int defaultPreset, float defaultDecay, float defaultMix)
        : typeId_(typeId), preset_(defaultPreset), decay_(defaultDecay), mix_(defaultMix)
    {
        conv_ = std::make_unique<PartitionedStereoConvolver>();
    }

    const char* getTypeId() const noexcept override { return typeId_; }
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
            {"irPreset", "IR Preset", 0.0f, 5.0f, 0.0f, 1.0f, "", "Hall|Cabinet|EarlyRef|Spring|Reverse|CustomWAV", 1.0f},
            {"preDelayMs", "Pre-Delay", 0.0f, 80.0f, 8.0f, 1.0f, "ms"},
            {"damp", "HF Damp", 0.0f, 0.9f, 0.25f, 1.0f, ""},
            {"width", "Stereo Width", 0.0f, 1.5f, 1.0f, 1.0f, ""},
            {"mix", "Dry/Wet", 0.0f, 1.0f, 0.38f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double sr, size_t) override
    {
        sr_ = std::max(8000.0, sr);
        if (conv_) {
            conv_->prebakeAllPresets(decay_.load(std::memory_order_relaxed), width_.load(std::memory_order_relaxed), sr_);
            if (!wavPath_.empty()) {
                const auto wav = WavLoader::loadFromFile(wavPath_);
                if (wav.valid && !wav.left.empty())
                    conv_->loadCustomWavIr(wav.left, wav.right.empty() ? wav.left : wav.right, width_.load(std::memory_order_relaxed));
            }
            conv_->reset();
        }
    }
    void reset() noexcept override { if (conv_) conv_->reset(); }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) preset_.store(static_cast<int>(std::clamp(std::round(v), 0.0f, 5.0f)), std::memory_order_relaxed);
        else if (idx == 1) preDelayMs_.store(std::clamp(v, 0.0f, 80.0f), std::memory_order_relaxed);
        else if (idx == 2) damp_.store(std::clamp(v, 0.0f, 0.9f), std::memory_order_relaxed);
        else if (idx == 3) width_.store(std::clamp(v, 0.0f, 1.5f), std::memory_order_relaxed);
        else if (idx == 4) mix_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
    }
    bool setProgramSource(std::string_view s, std::string* errOut = nullptr) override
    {
        wavPath_ = std::string(s);
        if (wavPath_.empty())
            return true;
        const auto wav = WavLoader::loadFromFile(wavPath_);
        if (!wav.valid || wav.left.empty()) {
            if (errOut) *errOut = "Failed to load WAV impulse response: " + wavPath_;
            return false;
        }
        if (conv_) {
            conv_->loadCustomWavIr(wav.left, wav.right.empty() ? wav.left : wav.right, width_.load(std::memory_order_relaxed));
            preset_.store(5, std::memory_order_relaxed);
        }
        return true;
    }
    std::string_view getProgramSource() const noexcept override { return wavPath_; }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        if (!conv_) return;
        const size_t pdSamples = static_cast<size_t>(std::max(0.0f, preDelayMs_.load(std::memory_order_relaxed)) * 0.001f * static_cast<float>(sr_));
        const float mx = mix_.load(std::memory_order_relaxed);
        conv_->processStereoSubBlock(n, inputs[0].audioOrCv.data(), inputs[1].audioOrCv.data(),
                                     outputs[0].audioOrCv.data(), outputs[1].audioOrCv.data(),
                                     pdSamples, damp_.load(std::memory_order_relaxed), mx, 1.0f - mx,
                                     preset_.load(std::memory_order_relaxed));
    }

private:
    const char* typeId_;
    std::unique_ptr<PartitionedStereoConvolver> conv_;
    double sr_ = 48000.0;
    std::atomic<int> preset_{0};
    std::atomic<float> decay_{1.6f};
    std::atomic<float> preDelayMs_{8.0f};
    std::atomic<float> damp_{0.25f};
    std::atomic<float> width_{1.0f};
    std::atomic<float> mix_{0.38f};
    std::string wavPath_;
};

// 3. fx.early_reflections — Dedicated 16-Tap Image-Source Room Reflection Matrix
class EarlyReflectionsRoomNode final : public NodeProcessor {
public:
    EarlyReflectionsRoomNode() : room_(std::make_unique<EarlyReflectionRoom16>()) {}
    const char* getTypeId() const noexcept override { return "fx.early_reflections"; }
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
            {"roomSize", "Room Scale", 0.2f, 2.0f, 0.85f, 1.0f, ""},
            {"width", "Stereo Spread", 0.0f, 1.5f, 1.0f, 1.0f, ""},
            {"damp", "Air Absorption", 0.0f, 0.9f, 0.32f, 1.0f, ""},
            {"mix", "Dry/Wet", 0.0f, 1.0f, 0.45f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double sr, size_t) override { if (room_) room_->prepare(sr); }
    void reset() noexcept override { if (room_) room_->reset(); }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) size_.store(std::clamp(v, 0.2f, 2.0f), std::memory_order_relaxed);
        else if (idx == 1) width_.store(std::clamp(v, 0.0f, 1.5f), std::memory_order_relaxed);
        else if (idx == 2) damp_.store(std::clamp(v, 0.0f, 0.9f), std::memory_order_relaxed);
        else if (idx == 3) mix_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        if (!room_) return;
        const float sz = size_.load(std::memory_order_relaxed);
        const float wd = width_.load(std::memory_order_relaxed);
        const float dp = damp_.load(std::memory_order_relaxed);
        const float mx = mix_.load(std::memory_order_relaxed);
        for (size_t i = 0; i < n; ++i) {
            const float l = inputs[0].audioOrCv[i], r = inputs[1].audioOrCv[i];
            float wL = 0.0f, wR = 0.0f;
            room_->processSample(l, r, sz, wd, dp, wL, wR);
            outputs[0].audioOrCv[i] = sanitizeAudio(l * (1.0f - mx) + wL * mx);
            outputs[1].audioOrCv[i] = sanitizeAudio(r * (1.0f - mx) + wR * mx);
        }
    }

private:
    std::unique_ptr<EarlyReflectionRoom16> room_;
    std::atomic<float> size_{0.85f}, width_{1.0f}, damp_{0.32f}, mix_{0.45f};
};

// 4. fx.spring_reverb — 12-Stage Allpass Chirp Dispersion + Metallic Tank Reverb
class SpringReverbNode final : public NodeProcessor {
public:
    SpringReverbNode() : spring_(std::make_unique<SpringDispersionBank>()) {}
    const char* getTypeId() const noexcept override { return "fx.spring_reverb"; }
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
            {"tension", "Spring Tension", 0.0f, 1.0f, 0.45f, 1.0f, ""},
            {"decay", "Tank Decay", 0.1f, 0.92f, 0.68f, 1.0f, ""},
            {"damp", "Tone Damp", 0.0f, 0.9f, 0.35f, 1.0f, ""},
            {"mix", "Dry/Wet", 0.0f, 1.0f, 0.38f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double sr, size_t) override { if (spring_) spring_->prepare(sr); }
    void reset() noexcept override { if (spring_) spring_->reset(); }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) tension_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
        else if (idx == 1) decay_.store(std::clamp(v, 0.1f, 0.92f), std::memory_order_relaxed);
        else if (idx == 2) damp_.store(std::clamp(v, 0.0f, 0.9f), std::memory_order_relaxed);
        else if (idx == 3) mix_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        if (!spring_) return;
        const float tn = tension_.load(std::memory_order_relaxed);
        const float dc = decay_.load(std::memory_order_relaxed);
        const float dp = damp_.load(std::memory_order_relaxed);
        const float mx = mix_.load(std::memory_order_relaxed);
        for (size_t i = 0; i < n; ++i) {
            const float l = inputs[0].audioOrCv[i], r = inputs[1].audioOrCv[i];
            float wL = 0.0f, wR = 0.0f;
            spring_->processSample(l, r, tn, dc, dp, wL, wR);
            outputs[0].audioOrCv[i] = sanitizeAudio(l * (1.0f - mx) + wL * mx);
            outputs[1].audioOrCv[i] = sanitizeAudio(r * (1.0f - mx) + wR * mx);
        }
    }

private:
    std::unique_ptr<SpringDispersionBank> spring_;
    std::atomic<float> tension_{0.45f}, decay_{0.68f}, damp_{0.35f}, mix_{0.38f};
};

} // namespace

template <typename NodeT, typename... Args>
void regConv6B1(NodeRegistry& reg, const char* id, const char* name, Args... args)
{
    NodeT proto(id, args...);
    auto ports = proto.getPorts();
    auto params = proto.getParameters();
    NodeMetadata meta{
        .typeId = id, .displayName = name, .category = "Reverb & Convolver",
        .ports = std::vector<PortDescriptor>(ports.begin(), ports.end()),
        .parameters = std::vector<ParameterDescriptor>(params.begin(), params.end()),
    };
    reg.registerNode(std::move(meta), [id, args...]() { return std::make_unique<NodeT>(id, args...); });
}

void register_fx_convolver(NodeRegistry& reg)         { regConv6B1<PartitionedConvolverNode>(reg, "fx.convolver", "Partitioned Convolver", 0, 1.8f, 0.42f); }
void register_fx_ir_loader(NodeRegistry& reg)         { regConv6B1<PartitionedConvolverNode>(reg, "fx.ir_loader", "IR Loader Convolver", 0, 2.1f, 0.50f); }
void register_fx_early_reflections(NodeRegistry& reg) { reg.registerType<EarlyReflectionsRoomNode>("Early Reflections", "Reverb & Convolver"); }
void register_fx_spring_reverb(NodeRegistry& reg)     { reg.registerType<SpringReverbNode>("Spring Reverb", "Reverb & Convolver"); }
void register_fx_reverse_reverb(NodeRegistry& reg)    { regConv6B1<PartitionedConvolverNode>(reg, "fx.reverse_reverb", "Reverse Reverb", 4, 1.5f, 0.55f); }
void register_fx_cabinet_sim(NodeRegistry& reg)       { regConv6B1<PartitionedConvolverNode>(reg, "fx.cabinet_sim", "Guitar Cabinet IR", 1, 0.3f, 1.0f); }

void registerConvolverAndReverbNodes6B(NodeRegistry& reg)
{
    register_fx_convolver(reg);
    register_fx_ir_loader(reg);
    register_fx_early_reflections(reg);
    register_fx_spring_reverb(reg);
    register_fx_reverse_reverb(reg);
    register_fx_cabinet_sim(reg);
    registerConvolverAndReverbNodes6BPart2(reg);
}

} // namespace plugit::nodes
