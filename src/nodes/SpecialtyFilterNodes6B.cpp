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

void registerSpecialtyFilterNodes6BPart2(NodeRegistry&);

namespace {

// 1-4. Analog Ladder & Diode/Korg-35 Nonlinear Resonant Topologies (Moog Ladder, Oberheim SEM, Korg-35 MS-20, Diode 303)
class AnalogLadderFamilyNode final : public NodeProcessor {
public:
    enum class Topology { MoogLadder, OberheimSem, Korg35, DiodeLadder };

    AnalogLadderFamilyNode(const char* id, Topology top) : typeId_(id), top_(top) {}
    const char* getTypeId() const noexcept override { return typeId_; }

    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"in", SignalType::Audio, false}, {"cutoffCv", SignalType::CV, false}, {"out", SignalType::Audio, true},
        };
        return kPorts;
    }

    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"cutoffHz", "Cutoff Hz", 20.0f, 18000.0f, 1400.0f, 0.35f, "Hz"},
            {"resonance", "Resonance", 0.0f, 1.0f, 0.45f, 1.0f, ""},
            {"drive", "Saturation", 0.5f, 8.0f, 1.5f, 1.0f, "x"},
            {"morph", "Mode / Morph", 0.0f, 1.0f, 0.0f, 1.0f, ""},
        };
        return kParams;
    }

    void prepare(double sr, size_t) override { sr_ = std::max(8000.0, sr); reset(); }
    void reset() noexcept override { s_.fill(0.0f); }

    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) cutoffHz_.store(std::clamp(v, 20.0f, 18000.0f), std::memory_order_relaxed);
        else if (idx == 1) res_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
        else if (idx == 2) drive_.store(std::clamp(v, 0.5f, 8.0f), std::memory_order_relaxed);
        else if (idx == 3) morph_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
    }

    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        const float srF = static_cast<float>(sr_);
        const float cutoffHz = cutoffHz_.load(std::memory_order_relaxed);
        const float res = res_.load(std::memory_order_relaxed);
        const float drive = drive_.load(std::memory_order_relaxed);
        const float morph = morph_.load(std::memory_order_relaxed);
        for (size_t i = 0; i < n; ++i) {
            const float fc = std::clamp(cutoffHz * std::pow(2.0f, inputs[1].audioOrCv[i] * 2.0f), 20.0f, srF * 0.42f);
            const float g = std::tan(kPi * fc / srF);
            const float G = g / (1.0f + g);
            const float in = inputs[0].audioOrCv[i] * drive;

            if (top_ == Topology::OberheimSem) {
                const float k = 2.0f - res * 1.92f;
                const float hp = (in - (k + g) * s_[0] - s_[1]) / (1.0f + k * g + g * g);
                const float bp = g * hp + s_[0];
                const float lp = g * bp + s_[1];
                s_[0] = sanitizeAudio(std::tanh(g * hp + bp));
                s_[1] = sanitizeAudio(std::tanh(g * bp + lp));
                const float notch = lp + hp;
                const float out = (morph < 0.5f)
                    ? (lp * (1.0f - morph * 2.0f) + notch * (morph * 2.0f))
                    : (notch * (1.0f - (morph - 0.5f) * 2.0f) + hp * ((morph - 0.5f) * 2.0f));
                outputs[0].audioOrCv[i] = sanitizeAudio(out / std::max(1.0f, drive * 0.5f));
            } else {
                const float k = res * (top_ == Topology::DiodeLadder ? 4.8f : (top_ == Topology::Korg35 ? 2.4f : 3.92f));
                const float fb = k * s_[3];
                float x = std::tanh(in - fb) + res * 0.25f * in;
                if (top_ == Topology::Korg35 && morph >= 0.5f)
                    x = in - std::tanh(x);
                for (size_t st = 0; st < 4; ++st) {
                    const float v = (std::tanh(x) - s_[st]) * G;
                    const float y = v + s_[st];
                    s_[st] = sanitizeAudio(y + v);
                    x = (top_ == Topology::DiodeLadder && st < 3) ? (y + 0.15f * s_[st + 1]) : y;
                }
                outputs[0].audioOrCv[i] = sanitizeAudio(x);
            }
        }
    }

private:
    const char* typeId_;
    Topology top_;
    double sr_ = 48000.0;
    std::atomic<float> cutoffHz_{1400.0f}, res_{0.45f}, drive_{1.5f}, morph_{0.0f};
    std::array<float, 4> s_{};
};

} // namespace

template <typename NodeT, typename... Args>
void regFlt6B1(NodeRegistry& reg, const char* id, const char* name, Args... args)
{
    NodeT proto(id, args...);
    auto ports = proto.getPorts();
    auto params = proto.getParameters();
    NodeMetadata meta{
        .typeId = id, .displayName = name, .category = "Filters",
        .ports = std::vector<PortDescriptor>(ports.begin(), ports.end()),
        .parameters = std::vector<ParameterDescriptor>(params.begin(), params.end()),
    };
    reg.registerNode(std::move(meta), [id, args...]() { return std::make_unique<NodeT>(id, args...); });
}

void register_flt_moog_ladder_nl(NodeRegistry& reg) { regFlt6B1<AnalogLadderFamilyNode>(reg, "flt.moog_ladder_nl", "Moog Ladder (NL)", AnalogLadderFamilyNode::Topology::MoogLadder); }
void register_flt_oberheim_sem(NodeRegistry& reg)   { regFlt6B1<AnalogLadderFamilyNode>(reg, "flt.oberheim_sem", "Oberheim SEM 12dB", AnalogLadderFamilyNode::Topology::OberheimSem); }
void register_flt_korg35_ms20(NodeRegistry& reg)    { regFlt6B1<AnalogLadderFamilyNode>(reg, "flt.korg35_ms20", "Korg-35 MS-20", AnalogLadderFamilyNode::Topology::Korg35); }
void register_flt_diode_ladder(NodeRegistry& reg)   { regFlt6B1<AnalogLadderFamilyNode>(reg, "flt.diode_ladder", "Acid Diode Ladder", AnalogLadderFamilyNode::Topology::DiodeLadder); }

void registerSpecialtyFilterNodes6B(NodeRegistry& reg)
{
    register_flt_moog_ladder_nl(reg);
    register_flt_oberheim_sem(reg);
    register_flt_korg35_ms20(reg);
    register_flt_diode_ladder(reg);
    registerSpecialtyFilterNodes6BPart2(reg);
}

} // namespace plugit::nodes
