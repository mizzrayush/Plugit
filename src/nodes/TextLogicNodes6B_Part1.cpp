#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/SelectiveNodes.h"
#include "plugit/core/dsp/DspMath.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>

namespace plugit::nodes {

using namespace plugit::core;

namespace {

// 1-6 & 10 & 12-14. Boolean Logic Gates, Window Comparator, Edge Detector, Latch Hold, CV Multiplexer
class CvLogicGateNode final : public NodeProcessor {
public:
    enum class Op { And, Or, Xor, Nand, Nor, Not, ComparatorWin, EdgeDetect, LatchHold, MultiplexCv };
    CvLogicGateNode(const char* id, Op op) : typeId_(id), op_(op) {}

    const char* getTypeId() const noexcept override { return typeId_; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"inA", SignalType::CV, false}, {"inB", SignalType::CV, false}, {"selCv", SignalType::CV, false},
            {"out", SignalType::CV, true}, {"bangOut", SignalType::Data, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"thresh", "Threshold / Low", -1.0f, 1.0f, 0.5f, 1.0f, ""},
            {"high", "Window High", -1.0f, 1.0f, 0.85f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double, size_t) override { reset(); }
    void reset() noexcept override { prevA_ = false; latch_ = 0.0f; }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) th_.store(std::clamp(v, -1.0f, 1.0f), std::memory_order_relaxed);
        else if (idx == 1) hi_.store(std::clamp(v, -1.0f, 1.0f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        const float th = th_.load(std::memory_order_relaxed);
        const float hi = hi_.load(std::memory_order_relaxed);
        size_t dc = 0;
        for (size_t i = 0; i < n; ++i) {
            const float a = inputs[0].audioOrCv[i];
            const float b = inputs[1].audioOrCv[i];
            const float c = inputs[2].audioOrCv[i];
            const bool ba = (a >= th);
            const bool bb = (b >= th);
            float y = 0.0f;

            switch (op_) {
            case Op::And:  y = (ba && bb) ? 1.0f : 0.0f; break;
            case Op::Or:   y = (ba || bb) ? 1.0f : 0.0f; break;
            case Op::Xor:  y = (ba != bb) ? 1.0f : 0.0f; break;
            case Op::Nand: y = !(ba && bb) ? 1.0f : 0.0f; break;
            case Op::Nor:  y = !(ba || bb) ? 1.0f : 0.0f; break;
            case Op::Not:  y = (!ba) ? 1.0f : 0.0f; break;
            case Op::ComparatorWin: y = (a >= th && a <= std::max(th, hi)) ? 1.0f : 0.0f; break;
            case Op::EdgeDetect: {
                const bool rising = (ba && !prevA_);
                y = rising ? 1.0f : 0.0f;
                break;
            }
            case Op::LatchHold:
                if (bb) latch_ = a;
                y = latch_;
                break;
            case Op::MultiplexCv:
                y = (c >= 0.5f) ? b : a;
                break;
            }

            const bool outHigh = (y >= 0.5f);
            if (outHigh && !prevOut_ && dc < outputs[1].dataEvents.size())
                outputs[1].dataEvents[dc++] = DataAtom{DataAtom::Kind::Bang, 1.0, static_cast<uint32_t>(i)};
            prevA_ = ba;
            prevOut_ = outHigh;
            outputs[0].audioOrCv[i] = y;
        }
        *outputs[1].dataCount = dc;
    }

private:
    const char* typeId_;
    Op op_;
    std::atomic<float> th_{0.5f}, hi_{0.85f};
    float latch_ = 0.0f;
    bool prevA_ = false, prevOut_ = false;
};

// 7-9 & 11. SR Flip-Flop, JK Flip-Flop, 8-bit Shift Register, Modulo Counter
class SequentialLogicNode final : public NodeProcessor {
public:
    enum class Kind { FlipFlopSr, FlipFlopJk, ShiftReg8, CounterMod };
    SequentialLogicNode(const char* id, Kind k) : typeId_(id), kind_(k) {}

    const char* getTypeId() const noexcept override { return typeId_; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"inA", SignalType::CV, false}, {"inB", SignalType::CV, false}, {"clockCv", SignalType::CV, false},
            {"qOut", SignalType::CV, true}, {"invQOut", SignalType::CV, true}, {"valData", SignalType::Data, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"modulo", "Counter Modulo", 2.0f, 64.0f, 8.0f, 1.0f, "", "", 1.0f},
        };
        return kParams;
    }
    void prepare(double, size_t) override { reset(); }
    void reset() noexcept override { q_ = false; reg_ = 0x1u; cnt_ = 0; prevClk_ = false; }
    void setParameter(uint32_t idx, float v) noexcept override { if (idx == 0) mod_.store(static_cast<int>(std::clamp(std::round(v), 2.0f, 64.0f)), std::memory_order_relaxed); }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        const int mod = std::max(2, mod_.load(std::memory_order_relaxed));
        size_t dc = 0;
        for (size_t i = 0; i < n; ++i) {
            const bool a = inputs[0].audioOrCv[i] >= 0.5f;
            const bool b = inputs[1].audioOrCv[i] >= 0.5f;
            const bool clk = inputs[2].audioOrCv[i] >= 0.5f;
            const bool edge = (clk && !prevClk_);
            prevClk_ = clk;

            if (kind_ == Kind::FlipFlopSr) {
                if (a && !b) q_ = true;
                else if (b && !a) q_ = false;
                outputs[0].audioOrCv[i] = q_ ? 1.0f : 0.0f;
                outputs[1].audioOrCv[i] = q_ ? 0.0f : 1.0f;
            } else if (kind_ == Kind::FlipFlopJk) {
                if (edge) {
                    if (a && b) q_ = !q_;
                    else if (a) q_ = true;
                    else if (b) q_ = false;
                }
                outputs[0].audioOrCv[i] = q_ ? 1.0f : 0.0f;
                outputs[1].audioOrCv[i] = q_ ? 0.0f : 1.0f;
            } else if (kind_ == Kind::ShiftReg8) {
                if (edge) {
                    reg_ = static_cast<uint8_t>(((reg_ << 1) | (a ? 1u : 0u)) & 0xFFu);
                    if (dc < outputs[2].dataEvents.size())
                        outputs[2].dataEvents[dc++] = DataAtom{DataAtom::Kind::Int, static_cast<double>(reg_), static_cast<uint32_t>(i)};
                }
                outputs[0].audioOrCv[i] = static_cast<float>(reg_) / 255.0f;
                outputs[1].audioOrCv[i] = ((reg_ & 0x80u) != 0) ? 1.0f : 0.0f;
            } else {
                if (b) cnt_ = 0;
                else if (edge) {
                    cnt_ = (cnt_ + 1) % mod;
                    if (dc < outputs[2].dataEvents.size())
                        outputs[2].dataEvents[dc++] = DataAtom{DataAtom::Kind::Int, static_cast<double>(cnt_), static_cast<uint32_t>(i)};
                }
                outputs[0].audioOrCv[i] = static_cast<float>(cnt_) / static_cast<float>(std::max(1, mod - 1));
                outputs[1].audioOrCv[i] = (cnt_ == 0) ? 1.0f : 0.0f;
            }
        }
        *outputs[2].dataCount = dc;
    }

private:
    const char* typeId_;
    Kind kind_;
    std::atomic<int> mod_{8};
    int cnt_ = 0;
    uint8_t reg_ = 1u;
    bool q_ = false, prevClk_ = false;
};

} // namespace

template <typename NodeT, typename... Args>
void regLogic6B1(NodeRegistry& reg, const char* id, const char* name, Args... args)
{
    NodeT proto(id, args...);
    auto ports = proto.getPorts();
    auto params = proto.getParameters();
    NodeMetadata meta{
        .typeId = id, .displayName = name, .category = "Logic & Gates",
        .ports = std::vector<PortDescriptor>(ports.begin(), ports.end()),
        .parameters = std::vector<ParameterDescriptor>(params.begin(), params.end()),
    };
    reg.registerNode(std::move(meta), [id, args...]() { return std::make_unique<NodeT>(id, args...); });
}

void register_logic_and_gate(NodeRegistry& reg)       { regLogic6B1<CvLogicGateNode>(reg, "logic.and_gate", "Logic AND Gate", CvLogicGateNode::Op::And); }
void register_logic_or_gate(NodeRegistry& reg)        { regLogic6B1<CvLogicGateNode>(reg, "logic.or_gate", "Logic OR Gate", CvLogicGateNode::Op::Or); }
void register_logic_xor_gate(NodeRegistry& reg)       { regLogic6B1<CvLogicGateNode>(reg, "logic.xor_gate", "Logic XOR Gate", CvLogicGateNode::Op::Xor); }
void register_logic_nand_gate(NodeRegistry& reg)      { regLogic6B1<CvLogicGateNode>(reg, "logic.nand_gate", "Logic NAND Gate", CvLogicGateNode::Op::Nand); }
void register_logic_nor_gate(NodeRegistry& reg)       { regLogic6B1<CvLogicGateNode>(reg, "logic.nor_gate", "Logic NOR Gate", CvLogicGateNode::Op::Nor); }
void register_logic_not_gate(NodeRegistry& reg)       { regLogic6B1<CvLogicGateNode>(reg, "logic.not_gate", "Logic NOT Inverter", CvLogicGateNode::Op::Not); }
void register_logic_comparator_win(NodeRegistry& reg){ regLogic6B1<CvLogicGateNode>(reg, "logic.comparator_win", "Window Comparator", CvLogicGateNode::Op::ComparatorWin); }
void register_logic_edge_detect(NodeRegistry& reg)   { regLogic6B1<CvLogicGateNode>(reg, "logic.edge_detect", "Rising Edge Detector", CvLogicGateNode::Op::EdgeDetect); }
void register_logic_latch_hold(NodeRegistry& reg)    { regLogic6B1<CvLogicGateNode>(reg, "logic.latch_hold", "CV Track & Latch", CvLogicGateNode::Op::LatchHold); }
void register_logic_multiplex_cv(NodeRegistry& reg)  { regLogic6B1<CvLogicGateNode>(reg, "logic.multiplex_cv", "2-to-1 CV Multiplexer", CvLogicGateNode::Op::MultiplexCv); }
void register_logic_flip_flop_sr(NodeRegistry& reg)  { regLogic6B1<SequentialLogicNode>(reg, "logic.flip_flop_sr", "SR Flip-Flop", SequentialLogicNode::Kind::FlipFlopSr); }
void register_logic_flip_flop_jk(NodeRegistry& reg)  { regLogic6B1<SequentialLogicNode>(reg, "logic.flip_flop_jk", "JK Flip-Flop", SequentialLogicNode::Kind::FlipFlopJk); }
void register_logic_shift_reg8(NodeRegistry& reg)    { regLogic6B1<SequentialLogicNode>(reg, "logic.shift_reg8", "8-Bit Shift Register", SequentialLogicNode::Kind::ShiftReg8); }
void register_logic_counter_mod(NodeRegistry& reg)   { regLogic6B1<SequentialLogicNode>(reg, "logic.counter_mod", "Modulo Counter", SequentialLogicNode::Kind::CounterMod); }

void registerTextLogicNodes6BPart1(NodeRegistry& reg)
{
    register_logic_and_gate(reg); register_logic_or_gate(reg); register_logic_xor_gate(reg);
    register_logic_nand_gate(reg); register_logic_nor_gate(reg); register_logic_not_gate(reg);
    register_logic_comparator_win(reg); register_logic_edge_detect(reg);
    register_logic_latch_hold(reg); register_logic_multiplex_cv(reg);
    register_logic_flip_flop_sr(reg); register_logic_flip_flop_jk(reg);
    register_logic_shift_reg8(reg); register_logic_counter_mod(reg);
}

} // namespace plugit::nodes
