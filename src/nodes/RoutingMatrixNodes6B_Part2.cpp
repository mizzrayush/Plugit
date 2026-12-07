#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/SelectiveNodes.h"
#include "plugit/core/dsp/DynamicsAndTapeKernels.h"
#include "plugit/core/dsp/DspMath.h"
#include <algorithm>
#include <atomic>
#include <cmath>

namespace plugit::nodes {

using namespace plugit::core;
using namespace plugit::core::dsp;

namespace {

// 6-16. Mid/Side Codec (w/ Bass-Mono), Multi-Law Panning, Width, Channel Swap, LR4 3-Band Split/Merge,
//       Dry/Wet Mixer, Auto-Panner, 4-Aux Send & Bus Balance Mixer w/ Peak Telemetry
class StereoUtilityRouteNode final : public NodeProcessor {
public:
    enum class Kind {
        MidSideEnc, MidSideDec, PanLaw, StereoWidth, ChannelSwap,
        BandSplit3, BandMerge3, DryWetPro, AutoPanner, AuxSend4, BusMixer8
    };

    StereoUtilityRouteNode(const char* id, Kind k) : typeId_(id), kind_(k) {}
    const char* getTypeId() const noexcept override { return typeId_; }

    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kSplit[] = {
            {"in", SignalType::Audio, false}, {"lowOut", SignalType::Audio, true},
            {"midOut", SignalType::Audio, true}, {"highOut", SignalType::Audio, true},
        };
        static constexpr PortDescriptor kMerge[] = {
            {"lowIn", SignalType::Audio, false}, {"midIn", SignalType::Audio, false},
            {"highIn", SignalType::Audio, false}, {"out", SignalType::Audio, true},
        };
        static constexpr PortDescriptor kWet[] = {
            {"dryL", SignalType::Audio, false}, {"dryR", SignalType::Audio, false},
            {"wetL", SignalType::Audio, false}, {"wetR", SignalType::Audio, false},
            {"outL", SignalType::Audio, true}, {"outR", SignalType::Audio, true},
        };
        static constexpr PortDescriptor kStd[] = {
            {"inL", SignalType::Audio, false}, {"inR", SignalType::Audio, false},
            {"modCv", SignalType::CV, false},
            {"outL", SignalType::Audio, true}, {"outR", SignalType::Audio, true},
        };
        static constexpr PortDescriptor kAux4[] = {
            {"inL", SignalType::Audio, false}, {"inR", SignalType::Audio, false}, {"modCv", SignalType::CV, false},
            {"outL", SignalType::Audio, true}, {"outR", SignalType::Audio, true},
            {"aux1L", SignalType::Audio, true}, {"aux1R", SignalType::Audio, true},
            {"aux2L", SignalType::Audio, true}, {"aux2R", SignalType::Audio, true},
            {"aux3L", SignalType::Audio, true}, {"aux3R", SignalType::Audio, true},
            {"aux4L", SignalType::Audio, true}, {"aux4R", SignalType::Audio, true},
        };
        static constexpr PortDescriptor kBus8[] = {
            {"in1", SignalType::Audio, false}, {"in2", SignalType::Audio, false}, {"modCv", SignalType::CV, false},
            {"in3", SignalType::Audio, false}, {"in4", SignalType::Audio, false},
            {"in5", SignalType::Audio, false}, {"in6", SignalType::Audio, false},
            {"in7", SignalType::Audio, false}, {"in8", SignalType::Audio, false},
            {"outL", SignalType::Audio, true}, {"outR", SignalType::Audio, true},
        };
        if (kind_ == Kind::BandSplit3) return kSplit;
        if (kind_ == Kind::BandMerge3) return kMerge;
        if (kind_ == Kind::DryWetPro) return kWet;
        if (kind_ == Kind::AuxSend4) return kAux4;
        if (kind_ == Kind::BusMixer8) return kBus8;
        return kStd;
    }

    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kAuxParams[] = {
            {"send1", "Aux 1 Send", 0.0f, 1.5f, 0.5f, 1.0f, ""},
            {"send2", "Aux 2 Send", 0.0f, 1.5f, 0.35f, 1.0f, ""},
            {"send34", "Aux 3/4 Send", 0.0f, 1.5f, 0.25f, 1.0f, ""},
        };
        static constexpr ParameterDescriptor kBusParams[] = {
            {"masterGain", "Master Gain", 0.0f, 2.0f, 0.85f, 1.0f, ""},
            {"oddLevel", "Odd Buses (1,3,5,7)", 0.0f, 1.5f, 1.0f, 1.0f, ""},
            {"evenLevel", "Even Buses (2,4,6,8)", 0.0f, 1.5f, 1.0f, 1.0f, ""},
        };
        static constexpr ParameterDescriptor kParams[] = {
            {"amount", "Width / Pan / Mix", -1.0f, 2.0f, 0.5f, 1.0f, ""},
            {"rateOrSplit", "Rate / LowSplit Hz", 0.05f, 1500.0f, 220.0f, 0.5f, ""},
            {"lawOrHighSplit", "Pan Law / High Hz", 0.0f, 12000.0f, 3200.0f, 0.5f, ""},
        };
        if (kind_ == Kind::AuxSend4) return kAuxParams;
        if (kind_ == Kind::BusMixer8) return kBusParams;
        return kParams;
    }

    void prepare(double sr, size_t) override
    {
        sr_ = std::max(8000.0, sr);
        appliedP2_ = p2_.load(std::memory_order_relaxed);
        appliedP3_ = p3_.load(std::memory_order_relaxed);
        lr3_.prepare(sr_, std::clamp(appliedP2_, 50.0f, 1500.0f), std::clamp(appliedP3_, 1200.0f, 12000.0f));
        monoSubHp_.setHighpass(sr_, 110.0f, 0.707f);
        reset();
    }

    void reset() noexcept override
    {
        lr3_.reset();
        monoSubHp_.reset();
        lfo_ = 0.0f;
        peakTele_.store(0.0f, std::memory_order_relaxed);
    }

    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) amt_.store(std::clamp(v, -1.0f, 2.0f), std::memory_order_relaxed);
        else if (idx == 1) p2_.store(std::clamp(v, 0.05f, 1500.0f), std::memory_order_relaxed);
        else if (idx == 2) p3_.store(std::clamp(v, 0.0f, 12000.0f), std::memory_order_relaxed);
    }

    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        const float srF = static_cast<float>(sr_);
        const float amt = amt_.load(std::memory_order_relaxed);
        const float p2 = p2_.load(std::memory_order_relaxed);
        const float p3 = p3_.load(std::memory_order_relaxed);
        if (p2 != appliedP2_ || p3 != appliedP3_) {
            appliedP2_ = p2;
            appliedP3_ = p3;
            lr3_.setSplits(std::clamp(p2, 50.0f, 1500.0f), std::clamp(p3, 1200.0f, 12000.0f));
        }
        float blockPeak = 0.0f;

        for (size_t i = 0; i < n; ++i) {
            if (kind_ == Kind::BandSplit3) {
                float lo = 0.0f, md = 0.0f, hi = 0.0f;
                lr3_.process(inputs[0].audioOrCv[i], lo, md, hi);
                outputs[0].audioOrCv[i] = sanitizeAudio(lo);
                outputs[1].audioOrCv[i] = sanitizeAudio(md);
                outputs[2].audioOrCv[i] = sanitizeAudio(hi);
                blockPeak = std::max(blockPeak, std::abs(lo) + std::abs(md) + std::abs(hi));
            } else if (kind_ == Kind::BandMerge3) {
                const float trim = std::clamp(amt * 2.0f, 0.0f, 2.5f);
                const float y = sanitizeAudio((inputs[0].audioOrCv[i] + inputs[1].audioOrCv[i] + inputs[2].audioOrCv[i]) * trim);
                outputs[0].audioOrCv[i] = y;
                blockPeak = std::max(blockPeak, std::abs(y));
            } else if (kind_ == Kind::DryWetPro) {
                const float mx = std::clamp(amt, 0.0f, 1.0f);
                const float oL = sanitizeAudio(inputs[0].audioOrCv[i] * (1.0f - mx) + inputs[2].audioOrCv[i] * mx);
                const float oR = sanitizeAudio(inputs[1].audioOrCv[i] * (1.0f - mx) + inputs[3].audioOrCv[i] * mx);
                outputs[0].audioOrCv[i] = oL;
                outputs[1].audioOrCv[i] = oR;
                blockPeak = std::max(blockPeak, std::max(std::abs(oL), std::abs(oR)));
            } else {
                const float l = inputs[0].audioOrCv[i];
                const float r = inputs[1].audioOrCv[i];
                float oL = l, oR = r;

                if (kind_ == Kind::MidSideEnc) {
                    oL = (l + r) * 0.70710678f;
                    oR = (l - r) * 0.70710678f;
                } else if (kind_ == Kind::MidSideDec) {
                    oL = (l + r) * 0.70710678f;
                    oR = (l - r) * 0.70710678f;
                } else if (kind_ == Kind::ChannelSwap) {
                    oL = r;
                    oR = l;
                } else if (kind_ == Kind::StereoWidth) {
                    const float m = 0.5f * (l + r);
                    const float rawS = 0.5f * (l - r) * std::clamp(amt, 0.0f, 2.0f);
                    // Preserve sub-bass mono correlation (<110 Hz) when p3 > 0.5
                    const float s = (p3 > 0.5f) ? monoSubHp_.process(rawS) : rawS;
                    oL = m + s;
                    oR = m - s;
                } else if (kind_ == Kind::AutoPanner) {
                    lfo_ += kTwoPi * std::clamp(p2, 0.05f, 20.0f) / srF;
                    if (lfo_ > kTwoPi) lfo_ -= kTwoPi;
                    const float pan = std::clamp(std::sin(lfo_) * amt, -1.0f, 1.0f) * 0.5f + 0.5f;
                    oL = l * std::cos(pan * kHalfPi);
                    oR = r * std::sin(pan * kHalfPi);
                } else if (kind_ == Kind::PanLaw) {
                    const float pan = std::clamp(amt + inputs[2].audioOrCv[i], -1.0f, 1.0f) * 0.5f + 0.5f;
                    // Law 0: Equal Power -3dB (cos/sin); Law 1: -4.5dB compromise; Law 2: Linear -6dB
                    const int law = static_cast<int>(std::round(std::clamp(p3, 0.0f, 2.0f)));
                    if (law == 2) {
                        oL = l * (1.0f - pan);
                        oR = r * pan;
                    } else if (law == 1) {
                        oL = l * std::pow(std::cos(pan * kHalfPi), 1.5f);
                        oR = r * std::pow(std::sin(pan * kHalfPi), 1.5f);
                    } else {
                        oL = l * std::cos(pan * kHalfPi);
                        oR = r * std::sin(pan * kHalfPi);
                    }
                } else if (kind_ == Kind::AuxSend4) {
                    const float mod = std::clamp(1.0f + inputs[2].audioOrCv[i] * 0.5f, 0.0f, 2.0f);
                    const float s1 = std::clamp(amt, 0.0f, 1.5f) * mod;
                    const float s2 = std::clamp(p2, 0.0f, 1.5f) * mod;
                    const float s3 = std::clamp(p3, 0.0f, 1.5f);
                    const float s4 = s3 * 0.75f;
                    oL = l;
                    oR = r;
                    if (outputs.size() >= 10) {
                        outputs[2].audioOrCv[i] = sanitizeAudio(l * s1); outputs[3].audioOrCv[i] = sanitizeAudio(r * s1);
                        outputs[4].audioOrCv[i] = sanitizeAudio(l * s2); outputs[5].audioOrCv[i] = sanitizeAudio(r * s2);
                        outputs[6].audioOrCv[i] = sanitizeAudio(l * s3); outputs[7].audioOrCv[i] = sanitizeAudio(r * s3);
                        outputs[8].audioOrCv[i] = sanitizeAudio(l * s4); outputs[9].audioOrCv[i] = sanitizeAudio(r * s4);
                    }
                } else { // BusMixer8: 8-channel equal-power summed bus with odd/even trim & soft-clip
                    const float mGain = std::clamp(amt, 0.0f, 2.0f);
                    const float oddG = std::clamp(p2, 0.0f, 1.5f);
                    const float evenG = std::clamp(p3, 0.0f, 1.5f);
                    const float c1 = inputs[0].audioOrCv[i] * oddG;
                    const float c2 = inputs[1].audioOrCv[i] * evenG;
                    const float c3 = (inputs.size() > 3 ? inputs[3].audioOrCv[i] : 0.0f) * oddG;
                    const float c4 = (inputs.size() > 4 ? inputs[4].audioOrCv[i] : 0.0f) * evenG;
                    const float c5 = (inputs.size() > 5 ? inputs[5].audioOrCv[i] : 0.0f) * oddG;
                    const float c6 = (inputs.size() > 6 ? inputs[6].audioOrCv[i] : 0.0f) * evenG;
                    const float c7 = (inputs.size() > 7 ? inputs[7].audioOrCv[i] : 0.0f) * oddG;
                    const float c8 = (inputs.size() > 8 ? inputs[8].audioOrCv[i] : 0.0f) * evenG;
                    const float panMod = std::clamp(inputs[2].audioOrCv[i], -1.0f, 1.0f) * 0.5f + 0.5f;
                    const float sumOdd = (c1 + c3 + c5 + c7) * 0.5f;
                    const float sumEven = (c2 + c4 + c6 + c8) * 0.5f;
                    oL = std::tanh((sumOdd * (1.25f - 0.5f * panMod) + sumEven * 0.45f) * mGain);
                    oR = std::tanh((sumEven * (0.75f + 0.5f * panMod) + sumOdd * 0.45f) * mGain);
                }
                outputs[0].audioOrCv[i] = sanitizeAudio(oL);
                outputs[1].audioOrCv[i] = sanitizeAudio(oR);
                blockPeak = std::max(blockPeak, std::max(std::abs(oL), std::abs(oR)));
            }
        }
        peakTele_.store(std::clamp(blockPeak, 0.0f, 1.0f), std::memory_order_relaxed);
    }

    bool readVisualTelemetry(NodeVisualTelemetry& out) const noexcept override
    {
        out.primaryValue = peakTele_.load(std::memory_order_relaxed);
        out.secondaryValue = out.primaryValue;
        return true;
    }

private:
    const char* typeId_;
    Kind kind_;
    double sr_ = 48000.0;
    std::atomic<float> amt_{0.5f}, p2_{220.0f}, p3_{3200.0f};
    float appliedP2_ = 220.0f, appliedP3_ = 3200.0f, lfo_ = 0.0f;
    LinkwitzRiley3Band lr3_;
    BiquadCore monoSubHp_;
    std::atomic<float> peakTele_{0.0f};
};

} // namespace

template <typename NodeT, typename... Args>
void regRoute6B2(NodeRegistry& reg, const char* id, const char* name, Args... args)
{
    NodeT proto(id, args...);
    auto ports = proto.getPorts();
    auto params = proto.getParameters();
    NodeMetadata meta{
        .typeId = id, .displayName = name, .category = "Routing & Mixing",
        .ports = std::vector<PortDescriptor>(ports.begin(), ports.end()),
        .parameters = std::vector<ParameterDescriptor>(params.begin(), params.end()),
    };
    reg.registerNode(std::move(meta), [id, args...]() { return std::make_unique<NodeT>(id, args...); });
}

void register_route_mid_side_enc(NodeRegistry& reg)   { regRoute6B2<StereoUtilityRouteNode>(reg, "route.mid_side_enc", "Mid/Side Encoder", StereoUtilityRouteNode::Kind::MidSideEnc); }
void register_route_mid_side_dec(NodeRegistry& reg)   { regRoute6B2<StereoUtilityRouteNode>(reg, "route.mid_side_dec", "Mid/Side Decoder", StereoUtilityRouteNode::Kind::MidSideDec); }
void register_route_stereo_pan_law(NodeRegistry& reg) { regRoute6B2<StereoUtilityRouteNode>(reg, "route.stereo_pan_law", "Equal-Power Pan Law", StereoUtilityRouteNode::Kind::PanLaw); }
void register_route_stereo_width(NodeRegistry& reg)   { regRoute6B2<StereoUtilityRouteNode>(reg, "route.stereo_width", "Stereo M/S Width", StereoUtilityRouteNode::Kind::StereoWidth); }
void register_route_channel_swap(NodeRegistry& reg)   { regRoute6B2<StereoUtilityRouteNode>(reg, "route.channel_swap", "L/R Channel Swap", StereoUtilityRouteNode::Kind::ChannelSwap); }
void register_route_band_split3(NodeRegistry& reg)    { regRoute6B2<StereoUtilityRouteNode>(reg, "route.band_split3", "3-Band LR Crossover Split", StereoUtilityRouteNode::Kind::BandSplit3); }
void register_route_band_merge3(NodeRegistry& reg)    { regRoute6B2<StereoUtilityRouteNode>(reg, "route.band_merge3", "3-Band Crossover Merge", StereoUtilityRouteNode::Kind::BandMerge3); }
void register_route_dry_wet_pro(NodeRegistry& reg)    { regRoute6B2<StereoUtilityRouteNode>(reg, "route.dry_wet_pro", "Stereo Dry/Wet Mixer", StereoUtilityRouteNode::Kind::DryWetPro); }
void register_route_auto_panner(NodeRegistry& reg)    { regRoute6B2<StereoUtilityRouteNode>(reg, "route.auto_panner", "Auto-Panner LFO", StereoUtilityRouteNode::Kind::AutoPanner); }
void register_route_aux_send4(NodeRegistry& reg)      { regRoute6B2<StereoUtilityRouteNode>(reg, "route.aux_send4", "Aux Send Router", StereoUtilityRouteNode::Kind::AuxSend4); }
void register_route_bus_mixer8(NodeRegistry& reg)     { regRoute6B2<StereoUtilityRouteNode>(reg, "route.bus_mixer8", "Bus Balance Mixer", StereoUtilityRouteNode::Kind::BusMixer8); }

void registerRoutingMatrixNodes6BPart2(NodeRegistry& reg)
{
    register_route_mid_side_enc(reg);
    register_route_mid_side_dec(reg);
    register_route_stereo_pan_law(reg);
    register_route_stereo_width(reg);
    register_route_channel_swap(reg);
    register_route_band_split3(reg);
    register_route_band_merge3(reg);
    register_route_dry_wet_pro(reg);
    register_route_auto_panner(reg);
    register_route_aux_send4(reg);
    register_route_bus_mixer8(reg);
}

} // namespace plugit::nodes
