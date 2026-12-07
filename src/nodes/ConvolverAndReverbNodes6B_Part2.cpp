#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/SelectiveNodes.h"
#include "plugit/core/dsp/DspMath.h"
#include "plugit/core/dsp/ReverbTopologies6B.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <memory>

namespace plugit::nodes {

using namespace plugit::core;
using namespace plugit::core::dsp;

namespace {

// 7-10. 8-Line Hadamard FDN Concert, EMT Plate, Pitch-Shifted Shimmer FDN & 80s Gated Reverb
class FdnAlgorithmicTankNode final : public NodeProcessor {
public:
    enum class Variant { Fdn = 0, Plate = 1, Shimmer = 2, Gated = 3 };

    FdnAlgorithmicTankNode(const char* typeId, Variant var)
        : typeId_(typeId), variant_(var), tank_(std::make_unique<HadamardFdn8Tank>())
    {}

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
            {"size", "Room / Plate Size", 0.1f, 1.0f, 0.72f, 1.0f, ""},
            {"decay", "Decay Feedback", 0.1f, 0.96f, 0.82f, 1.0f, ""},
            {"damp", "HF Damping", 0.0f, 0.9f, 0.35f, 1.0f, ""},
            {"modDepth", "Tank Modulation", 0.0f, 1.0f, 0.28f, 1.0f, ""},
            {"mix", "Dry/Wet", 0.0f, 1.0f, 0.35f, 1.0f, ""},
        };
        return kParams;
    }

    void prepare(double sr, size_t) override
    {
        sr_ = std::max(8000.0, sr);
        if (tank_) tank_->prepare(sr_);
        gateEnv_ = 0.0f;
    }

    void reset() noexcept override
    {
        if (tank_) tank_->reset();
        gateEnv_ = 0.0f;
    }

    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) size_.store(std::clamp(v, 0.1f, 1.0f), std::memory_order_relaxed);
        else if (idx == 1) decay_.store(std::clamp(v, 0.1f, 0.96f), std::memory_order_relaxed);
        else if (idx == 2) damp_.store(std::clamp(v, 0.0f, 0.9f), std::memory_order_relaxed);
        else if (idx == 3) modDepth_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
        else if (idx == 4) mix_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
    }

    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        if (!tank_) return;

        const float srF = static_cast<float>(sr_);
        const bool isPlate = (variant_ == Variant::Plate);
        const float shimmerAmt = (variant_ == Variant::Shimmer) ? 0.75f : 0.0f;
        const float sz = size_.load(std::memory_order_relaxed);
        const float dc = decay_.load(std::memory_order_relaxed);
        const float dp = damp_.load(std::memory_order_relaxed);
        const float md = modDepth_.load(std::memory_order_relaxed);
        const float mx = mix_.load(std::memory_order_relaxed);

        for (size_t i = 0; i < n; ++i) {
            const float inL = inputs[0].audioOrCv[i];
            const float inR = inputs[1].audioOrCv[i];
            float wetL = 0.0f, wetR = 0.0f;
            tank_->processSample(inL, inR, sz, dc, dp, md, shimmerAmt, isPlate, wetL, wetR);

            if (variant_ == Variant::Gated) {
                const float absIn = std::max(std::abs(inL), std::abs(inR));
                const float releaseRate = 1.0f / std::max(32.0f, srF * (0.06f + sz * 0.34f));
                gateEnv_ = (absIn > 0.015f) ? 1.0f : std::max(0.0f, gateEnv_ - releaseRate);
                wetL *= gateEnv_;
                wetR *= gateEnv_;
            }

            outputs[0].audioOrCv[i] = sanitizeAudio(inL * (1.0f - mx) + wetL * mx);
            outputs[1].audioOrCv[i] = sanitizeAudio(inR * (1.0f - mx) + wetR * mx);
        }
    }

private:
    const char* typeId_;
    Variant variant_;
    std::unique_ptr<HadamardFdn8Tank> tank_;
    double sr_ = 48000.0;
    std::atomic<float> size_{0.72f}, decay_{0.82f}, damp_{0.35f}, modDepth_{0.28f}, mix_{0.35f};
    float gateEnv_ = 0.0f;
};

} // namespace

template <typename NodeT, typename... Args>
void regConv6B2(NodeRegistry& reg, const char* id, const char* name, Args... args)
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

void register_fx_fdn_reverb(NodeRegistry& reg)   { regConv6B2<FdnAlgorithmicTankNode>(reg, "fx.fdn_reverb", "FDN Concert Reverb", FdnAlgorithmicTankNode::Variant::Fdn); }
void register_fx_plate_reverb(NodeRegistry& reg) { regConv6B2<FdnAlgorithmicTankNode>(reg, "fx.plate_reverb", "Studio Plate Reverb", FdnAlgorithmicTankNode::Variant::Plate); }
void register_fx_shimmer_fdn(NodeRegistry& reg)  { regConv6B2<FdnAlgorithmicTankNode>(reg, "fx.shimmer_fdn", "FDN Shimmer Reverb", FdnAlgorithmicTankNode::Variant::Shimmer); }
void register_fx_gated_reverb(NodeRegistry& reg) { regConv6B2<FdnAlgorithmicTankNode>(reg, "fx.gated_reverb", "Gated 80s Reverb", FdnAlgorithmicTankNode::Variant::Gated); }

void registerConvolverAndReverbNodes6BPart2(NodeRegistry& reg)
{
    register_fx_fdn_reverb(reg);
    register_fx_plate_reverb(reg);
    register_fx_shimmer_fdn(reg);
    register_fx_gated_reverb(reg);
}

} // namespace plugit::nodes
