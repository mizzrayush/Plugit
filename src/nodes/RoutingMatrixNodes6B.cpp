#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/SelectiveNodes.h"
#include "plugit/core/dsp/DspMath.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>

namespace plugit::nodes {

using namespace plugit::core;
using namespace plugit::core::dsp;

void registerRoutingMatrixNodes6BPart2(NodeRegistry&);

namespace {

// 1-2. Smoothed 4x4 & 8x8 Crosspoint Matrix Mixers w/ Addressable Crosspoints, Rotation & Polarity Control
class MatrixMixerNode final : public NodeProcessor {
public:
    MatrixMixerNode(const char* id, size_t ch) : typeId_(id), ch_(ch)
    {
        for (size_t r = 0; r < 8; ++r)
            for (size_t c = 0; c < 8; ++c)
                cellGains_[r * 8 + c].store((r == c) ? 1.0f : 0.0f, std::memory_order_relaxed);
    }
    const char* getTypeId() const noexcept override { return typeId_; }

    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts4[] = {
            {"in0", SignalType::Audio, false}, {"in1", SignalType::Audio, false},
            {"in2", SignalType::Audio, false}, {"in3", SignalType::Audio, false},
            {"out0", SignalType::Audio, true}, {"out1", SignalType::Audio, true},
            {"out2", SignalType::Audio, true}, {"out3", SignalType::Audio, true},
        };
        static constexpr PortDescriptor kPorts8[] = {
            {"in0", SignalType::Audio, false}, {"in1", SignalType::Audio, false}, {"in2", SignalType::Audio, false}, {"in3", SignalType::Audio, false},
            {"in4", SignalType::Audio, false}, {"in5", SignalType::Audio, false}, {"in6", SignalType::Audio, false}, {"in7", SignalType::Audio, false},
            {"out0", SignalType::Audio, true}, {"out1", SignalType::Audio, true}, {"out2", SignalType::Audio, true}, {"out3", SignalType::Audio, true},
            {"out4", SignalType::Audio, true}, {"out5", SignalType::Audio, true}, {"out6", SignalType::Audio, true}, {"out7", SignalType::Audio, true},
        };
        return (ch_ == 8) ? std::span<const PortDescriptor>(kPorts8) : std::span<const PortDescriptor>(kPorts4);
    }

    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"diagGain", "Main Thru Gain", 0.0f, 2.0f, 1.0f, 1.0f, ""},
            {"crossGain", "Cross Bleed", 0.0f, 1.0f, 0.15f, 1.0f, ""},
            {"rotate", "Channel Rotate", 0.0f, 7.0f, 0.0f, 1.0f, "", "", 1.0f},
            {"invertAlt", "Alternate Polarity", 0.0f, 1.0f, 0.0f, 1.0f, "", "Normal|FlipAlt", 1.0f},
        };
        return kParams;
    }

    void prepare(double sr, size_t) override { sr_ = std::max(8000.0, sr); reset(); }
    void reset() noexcept override { diagSm_ = diag_.load(std::memory_order_relaxed); crossSm_ = cross_.load(std::memory_order_relaxed); }

    bool setProgramSource(std::string_view src, std::string* = nullptr) override
    {
        src_ = std::string(src);
        customMatrix_.store(!src_.empty(), std::memory_order_relaxed);
        const size_t total = ch_ * ch_;
        size_t pos = 0, idx = 0;
        while (pos < src.size() && idx < total) {
            while (pos < src.size() && (src[pos] == ' ' || src[pos] == ',' || src[pos] == '\n' || src[pos] == '[' || src[pos] == ']')) ++pos;
            if (pos >= src.size()) break;
            size_t end = pos;
            while (end < src.size() && src[end] != ' ' && src[end] != ',' && src[end] != '\n' && src[end] != ']') ++end;
            const float val = std::strtof(std::string(src.substr(pos, end - pos)).c_str(), nullptr);
            if (std::isfinite(val))
                cellGains_[idx++].store(std::clamp(val, -2.0f, 2.0f), std::memory_order_relaxed);
            pos = end;
        }
        return true;
    }
    std::string_view getProgramSource() const noexcept override { return src_; }

    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) diag_.store(std::clamp(v, 0.0f, 2.0f), std::memory_order_relaxed);
        else if (idx == 1) cross_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
        else if (idx == 2) rot_.store(static_cast<size_t>(std::clamp(std::round(v), 0.0f, 7.0f)), std::memory_order_relaxed);
        else if (idx == 3) flipAlt_.store(v >= 0.5f, std::memory_order_relaxed);
    }

    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        const float sm = std::min(1.0f, 400.0f / static_cast<float>(sr_));
        const float diag = diag_.load(std::memory_order_relaxed);
        const float cross = cross_.load(std::memory_order_relaxed);
        const size_t rot = rot_.load(std::memory_order_relaxed);
        const bool flipAlt = flipAlt_.load(std::memory_order_relaxed);
        const bool useCustom = customMatrix_.load(std::memory_order_relaxed);
        for (size_t s = 0; s < n; ++s) {
            diagSm_ += (diag - diagSm_) * sm;
            crossSm_ += (cross - crossSm_) * sm;

            if (useCustom) {
                for (size_t o = 0; o < ch_; ++o) {
                    float acc = 0.0f;
                    for (size_t i = 0; i < ch_; ++i) {
                        const size_t src = (i + rot) % ch_;
                        acc += inputs[src].audioOrCv[s] * cellGains_[o * ch_ + i].load(std::memory_order_relaxed);
                    }
                    const float pol = (flipAlt && (o & 1u)) ? -1.0f : 1.0f;
                    outputs[o].audioOrCv[s] = sanitizeAudio(acc * diagSm_ * pol);
                }
            } else {
                float sum = 0.0f;
                for (size_t i = 0; i < ch_; ++i) sum += inputs[i].audioOrCv[s];
                for (size_t o = 0; o < ch_; ++o) {
                    const size_t src = (o + rot) % ch_;
                    const float xIn = inputs[src].audioOrCv[s];
                    const float bleed = (sum - xIn) * (crossSm_ / static_cast<float>(std::max<size_t>(1, ch_ - 1)));
                    const float pol = (flipAlt && (o & 1u)) ? -1.0f : 1.0f;
                    outputs[o].audioOrCv[s] = sanitizeAudio((xIn * diagSm_ + bleed) * pol);
                }
            }
        }
    }

private:
    const char* typeId_;
    size_t ch_;
    double sr_ = 48000.0;
    std::atomic<float> diag_{1.0f}, cross_{0.15f};
    float diagSm_ = 1.0f, crossSm_ = 0.15f;
    std::atomic<size_t> rot_{0};
    std::atomic<bool> flipAlt_{false}, customMatrix_{false};
    std::array<std::atomic<float>, 64> cellGains_{};
    std::string src_;
};

// 3-5. Click-Free Equal-Power Crossfader, Interpolated 8-to-1 Switch & Slewed 1-to-8 Demux
class RouteSelectorNode final : public NodeProcessor {
public:
    enum class Kind { CrossfaderEq, Switch8To1, Demux1To8 };
    RouteSelectorNode(const char* id, Kind k) : typeId_(id), kind_(k) {}
    const char* getTypeId() const noexcept override { return typeId_; }

    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kXf[] = {
            {"aL", SignalType::Audio, false}, {"aR", SignalType::Audio, false},
            {"bL", SignalType::Audio, false}, {"bR", SignalType::Audio, false},
            {"posCv", SignalType::CV, false}, {"outL", SignalType::Audio, true}, {"outR", SignalType::Audio, true},
        };
        static constexpr PortDescriptor kSw[] = {
            {"in0", SignalType::Audio, false}, {"in1", SignalType::Audio, false}, {"in2", SignalType::Audio, false}, {"in3", SignalType::Audio, false},
            {"in4", SignalType::Audio, false}, {"in5", SignalType::Audio, false}, {"in6", SignalType::Audio, false}, {"in7", SignalType::Audio, false},
            {"selCv", SignalType::CV, false}, {"out", SignalType::Audio, true},
        };
        static constexpr PortDescriptor kDm[] = {
            {"in", SignalType::Audio, false}, {"selCv", SignalType::CV, false},
            {"out0", SignalType::Audio, true}, {"out1", SignalType::Audio, true}, {"out2", SignalType::Audio, true}, {"out3", SignalType::Audio, true},
            {"out4", SignalType::Audio, true}, {"out5", SignalType::Audio, true}, {"out6", SignalType::Audio, true}, {"out7", SignalType::Audio, true},
        };
        if (kind_ == Kind::CrossfaderEq) return kXf;
        if (kind_ == Kind::Switch8To1) return kSw;
        return kDm;
    }

    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"select", "Select / Crossfade", 0.0f, 1.0f, 0.5f, 1.0f, ""},
            {"smoothMs", "De-Click Slew", 0.0f, 50.0f, 4.0f, 1.0f, "ms"},
        };
        return kParams;
    }

    void prepare(double sr, size_t) override { sr_ = std::max(8000.0, sr); reset(); }
    void reset() noexcept override { selSm_ = sel_.load(std::memory_order_relaxed); }

    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) sel_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
        else if (idx == 1) smoothMs_.store(std::clamp(v, 0.0f, 50.0f), std::memory_order_relaxed);
    }

    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        const float sel = sel_.load(std::memory_order_relaxed);
        const float smoothMs = smoothMs_.load(std::memory_order_relaxed);
        const float sm = 1.0f / std::max(1.0f, static_cast<float>(sr_) * smoothMs * 0.001f);
        for (size_t s = 0; s < n; ++s) {
            if (kind_ == Kind::CrossfaderEq) {
                const float target = std::clamp(sel + inputs[4].audioOrCv[s] * 0.5f, 0.0f, 1.0f);
                selSm_ += (target - selSm_) * sm;
                const float gA = std::cos(selSm_ * kHalfPi);
                const float gB = std::sin(selSm_ * kHalfPi);
                outputs[0].audioOrCv[s] = sanitizeAudio(inputs[0].audioOrCv[s] * gA + inputs[2].audioOrCv[s] * gB);
                outputs[1].audioOrCv[s] = sanitizeAudio(inputs[1].audioOrCv[s] * gA + inputs[3].audioOrCv[s] * gB);
            } else if (kind_ == Kind::Switch8To1) {
                const float target = std::clamp(sel + inputs[8].audioOrCv[s], 0.0f, 1.0f);
                selSm_ += (target - selSm_) * sm;
                const float fIdx = selSm_ * 7.0f;
                const size_t i0 = std::min<size_t>(7, static_cast<size_t>(fIdx));
                const size_t i1 = std::min<size_t>(7, i0 + 1);
                const float frac = fIdx - static_cast<float>(i0);
                outputs[0].audioOrCv[s] = sanitizeAudio(inputs[i0].audioOrCv[s] * (1.0f - frac) + inputs[i1].audioOrCv[s] * frac);
            } else {
                const float target = std::clamp(sel + inputs[1].audioOrCv[s], 0.0f, 1.0f);
                selSm_ += (target - selSm_) * sm;
                const float fIdx = selSm_ * 7.0f;
                const size_t i0 = std::min<size_t>(7, static_cast<size_t>(fIdx));
                const size_t i1 = std::min<size_t>(7, i0 + 1);
                const float frac = fIdx - static_cast<float>(i0);
                const float x = inputs[0].audioOrCv[s];
                for (size_t o = 0; o < 8; ++o) {
                    float w = 0.0f;
                    if (o == i0 && o == i1) w = 1.0f;
                    else if (o == i0) w = 1.0f - frac;
                    else if (o == i1) w = frac;
                    outputs[o].audioOrCv[s] = sanitizeAudio(x * w);
                }
            }
        }
    }

private:
    const char* typeId_;
    Kind kind_;
    double sr_ = 48000.0;
    std::atomic<float> sel_{0.5f}, smoothMs_{4.0f};
    float selSm_ = 0.5f;
};

} // namespace

template <typename NodeT, typename... Args>
void regRoute6B1(NodeRegistry& reg, const char* id, const char* name, Args... args)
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

void register_route_matrix_4x4(NodeRegistry& reg)    { regRoute6B1<MatrixMixerNode>(reg, "route.matrix_4x4", "4x4 Matrix Mixer", size_t{4}); }
void register_route_matrix_8x8(NodeRegistry& reg)    { regRoute6B1<MatrixMixerNode>(reg, "route.matrix_8x8", "8x8 Matrix Mixer", size_t{8}); }
void register_route_crossfader_eq(NodeRegistry& reg) { regRoute6B1<RouteSelectorNode>(reg, "route.crossfader_eq", "Equal-Power Crossfader", RouteSelectorNode::Kind::CrossfaderEq); }
void register_route_switch_8to1(NodeRegistry& reg)   { regRoute6B1<RouteSelectorNode>(reg, "route.switch_8to1", "8-to-1 Signal Switch", RouteSelectorNode::Kind::Switch8To1); }
void register_route_demux_1to8(NodeRegistry& reg)    { regRoute6B1<RouteSelectorNode>(reg, "route.demux_1to8", "1-to-8 Demultiplexer", RouteSelectorNode::Kind::Demux1To8); }

void registerRoutingMatrixNodes6B(NodeRegistry& reg)
{
    register_route_matrix_4x4(reg);
    register_route_matrix_8x8(reg);
    register_route_crossfader_eq(reg);
    register_route_switch_8to1(reg);
    register_route_demux_1to8(reg);
    registerRoutingMatrixNodes6BPart2(reg);
}

} // namespace plugit::nodes
