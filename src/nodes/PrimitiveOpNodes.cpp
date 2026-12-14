#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/SelectiveNodes.h"
#include "plugit/core/dsp/DspMath.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>

namespace plugit::nodes {
namespace {

using namespace plugit::core;

enum class BinMathOp { Add, Sub, Mul, Div, Min, Max };
enum class UnMathOp { Abs, Neg, Sin, Cos, Tanh, Pow2, Sqrt, Log2, Mtof, Ftom, Dbtoa };
enum class CvUtilOp { Clamp, Wrap, Fold, Deadzone, BiToUni, UniToBi };
enum class LogicOp { And, Or, Xor, Nand };

template <BinMathOp Op>
class BinaryOpNode final : public NodeProcessor {
public:
    explicit BinaryOpNode(const char* id) : id_(id) {}
    const char* getTypeId() const noexcept override { return id_; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kP[] = {
            {"a", SignalType::CV, false}, {"b", SignalType::CV, false}, {"out", SignalType::CV, true},
        };
        return kP;
    }
    void prepare(double, size_t) override {}
    void reset() noexcept override {}
    void setParameter(uint32_t, float) noexcept override {}
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        for (size_t i = 0; i < n; ++i) {
            const float a = inputs[0].audioOrCv[i], b = inputs[1].audioOrCv[i];
            float y = 0.0f;
            if constexpr (Op == BinMathOp::Add) y = a + b;
            else if constexpr (Op == BinMathOp::Sub) y = a - b;
            else if constexpr (Op == BinMathOp::Mul) y = a * b;
            else if constexpr (Op == BinMathOp::Div) y = (std::abs(b) > 1.0e-5f) ? (a / b) : 0.0f;
            else if constexpr (Op == BinMathOp::Min) y = std::min(a, b);
            else if constexpr (Op == BinMathOp::Max) y = std::max(a, b);
            outputs[0].audioOrCv[i] = dsp::sanitizeSample(y);
        }
    }
private:
    const char* id_;
};

template <UnMathOp Op>
class UnaryOpNode final : public NodeProcessor {
public:
    explicit UnaryOpNode(const char* id) : id_(id) {}
    const char* getTypeId() const noexcept override { return id_; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kP[] = {{"in", SignalType::CV, false}, {"out", SignalType::CV, true}};
        return kP;
    }
    void prepare(double, size_t) override {}
    void reset() noexcept override {}
    void setParameter(uint32_t, float) noexcept override {}
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        for (size_t i = 0; i < n; ++i) {
            const float x = inputs[0].audioOrCv[i];
            float y = x;
            if constexpr (Op == UnMathOp::Abs)       y = std::abs(x);
            else if constexpr (Op == UnMathOp::Neg)  y = -x;
            else if constexpr (Op == UnMathOp::Sin)  y = std::sin(x * dsp::kPi);
            else if constexpr (Op == UnMathOp::Cos)  y = std::cos(x * dsp::kPi);
            else if constexpr (Op == UnMathOp::Tanh) y = dsp::fastTanh(x);
            else if constexpr (Op == UnMathOp::Pow2) y = std::pow(2.0f, std::clamp(x, -10.0f, 10.0f));
            else if constexpr (Op == UnMathOp::Sqrt) y = std::sqrt(std::max(0.0f, x));
            else if constexpr (Op == UnMathOp::Log2) y = std::log2(std::max(1.0e-5f, std::abs(x)));
            else if constexpr (Op == UnMathOp::Mtof) y = dsp::midiNoteToHz(60.0f + x * 12.0f);
            else if constexpr (Op == UnMathOp::Ftom) y = (69.0f + 12.0f * std::log2(std::max(1.0f, x) / 440.0f)) / 12.0f;
            else if constexpr (Op == UnMathOp::Dbtoa)y = std::pow(10.0f, std::clamp(x, -96.0f, 24.0f) / 20.0f);
            outputs[0].audioOrCv[i] = dsp::sanitizeSample(y);
        }
    }
private:
    const char* id_;
};

template <CvUtilOp Op>
class CvConditionNode final : public NodeProcessor {
public:
    explicit CvConditionNode(const char* id) : id_(id) {}
    const char* getTypeId() const noexcept override { return id_; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kP[] = {{"in", SignalType::CV, false}, {"out", SignalType::CV, true}};
        return kP;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kPar[] = {{"amount", "Param", -2.0f, 2.0f, 1.0f, 1.0f, ""}};
        return kPar;
    }
    void prepare(double, size_t) override {}
    void reset() noexcept override {}
    void setParameter(uint32_t idx, float v) noexcept override { if (idx == 0) param_.store(v, std::memory_order_relaxed); }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const float p = param_.load(std::memory_order_relaxed);
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        for (size_t i = 0; i < n; ++i) {
            const float x = inputs[0].audioOrCv[i];
            float y = x;
            if constexpr (Op == CvUtilOp::Clamp) {
                const float lim = std::max(0.05f, std::abs(p));
                y = std::clamp(x, -lim, lim);
            } else if constexpr (Op == CvUtilOp::Wrap) {
                y = x - std::floor((x + 1.0f) * 0.5f) * 2.0f;
            } else if constexpr (Op == CvUtilOp::Fold) {
                y = std::sin(x * std::max(0.5f, std::abs(p)) * 1.5707963f);
            } else if constexpr (Op == CvUtilOp::Deadzone) {
                const float th = std::clamp(std::abs(p) * 0.25f, 0.0f, 0.5f);
                y = (std::abs(x) < th) ? 0.0f : x;
            } else if constexpr (Op == CvUtilOp::BiToUni) {
                y = std::clamp(x * 0.5f + 0.5f, 0.0f, 1.0f);
            } else if constexpr (Op == CvUtilOp::UniToBi) {
                y = std::clamp(x * 2.0f - 1.0f, -1.0f, 1.0f);
            }
            outputs[0].audioOrCv[i] = y;
        }
    }
private:
    const char* id_;
    std::atomic<float> param_{1.0f};
};

class SignalBridgeNode final : public NodeProcessor {
public:
    explicit SignalBridgeNode(bool cvToAudio) : cvToAudio_(cvToAudio) {}
    const char* getTypeId() const noexcept override { return cvToAudio_ ? "cv.to_audio" : "audio.to_cv"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kC2A[] = {{"cvIn", SignalType::CV, false}, {"audioOut", SignalType::Audio, true}};
        static constexpr PortDescriptor kA2C[] = {{"audioIn", SignalType::Audio, false}, {"cvOut", SignalType::CV, true}};
        return cvToAudio_ ? kC2A : kA2C;
    }
    void prepare(double, size_t) override {}
    void reset() noexcept override {}
    void setParameter(uint32_t, float) noexcept override {}
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        for (size_t i = 0; i < n; ++i) outputs[0].audioOrCv[i] = inputs[0].audioOrCv[i];
    }
private:
    bool cvToAudio_;
};

class CvSmoothNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "cv.smooth"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kP[] = {{"in", SignalType::CV, false}, {"out", SignalType::CV, true}};
        return kP;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kPar[] = {{"ms", "Time Ms", 0.5f, 500.0f, 15.0f, 0.5f, "ms"}};
        return kPar;
    }
    void prepare(double sr, size_t) override { sr_ = sr; sm_.prepare(sr, timeMs_.load(std::memory_order_relaxed)); }
    void reset() noexcept override { sm_.reset(0.0f); }
    void setParameter(uint32_t idx, float v) noexcept override { if (idx == 0) timeMs_.store(std::clamp(v, 0.5f, 500.0f), std::memory_order_relaxed); }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        sm_.prepare(sr_, timeMs_.load(std::memory_order_relaxed));
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        for (size_t i = 0; i < n; ++i) { sm_.setTarget(inputs[0].audioOrCv[i]); outputs[0].audioOrCv[i] = sm_.next(); }
    }
private:
    double sr_ = 48000.0;
    dsp::OnePoleSmoother sm_;
    std::atomic<float> timeMs_{15.0f};
};

template <LogicOp Op>
class LogicGateNode final : public NodeProcessor {
public:
    explicit LogicGateNode(const char* id) : id_(id) {}
    const char* getTypeId() const noexcept override { return id_; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kP[] = {{"a", SignalType::CV, false}, {"b", SignalType::CV, false}, {"out", SignalType::CV, true}};
        return kP;
    }
    void prepare(double, size_t) override {}
    void reset() noexcept override {}
    void setParameter(uint32_t, float) noexcept override {}
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        for (size_t i = 0; i < n; ++i) {
            const bool a = inputs[0].audioOrCv[i] > 0.5f;
            const bool b = inputs[1].audioOrCv[i] > 0.5f;
            bool r = false;
            if constexpr (Op == LogicOp::And)       r = a && b;
            else if constexpr (Op == LogicOp::Or)   r = a || b;
            else if constexpr (Op == LogicOp::Xor)  r = (a != b);
            else if constexpr (Op == LogicOp::Nand) r = !(a && b);
            outputs[0].audioOrCv[i] = r ? 1.0f : 0.0f;
        }
    }
private:
    const char* id_;
};

class LogicNotNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "logic.not"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kP[] = {{"in", SignalType::CV, false}, {"out", SignalType::CV, true}};
        return kP;
    }
    void prepare(double, size_t) override {}
    void reset() noexcept override {}
    void setParameter(uint32_t, float) noexcept override {}
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        for (size_t i = 0; i < n; ++i) outputs[0].audioOrCv[i] = (inputs[0].audioOrCv[i] <= 0.5f) ? 1.0f : 0.0f;
    }
};

class DataGateNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "data.gate"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kP[] = {{"in", SignalType::Data, false}, {"openCv", SignalType::CV, false}, {"out", SignalType::Data, true}};
        return kP;
    }
    void prepare(double, size_t) override {}
    void reset() noexcept override {}
    void setParameter(uint32_t, float) noexcept override {}
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const bool open = (inputs[1].audioOrCv[0] > 0.5f);
        size_t cnt = 0;
        const size_t inCnt = inputs[0].dataCount ? *inputs[0].dataCount : 0;
        if (open) {
            for (size_t i = 0; i < inCnt && cnt < outputs[0].dataEvents.size(); ++i)
                outputs[0].dataEvents[cnt++] = inputs[0].dataEvents[i];
        }
        if (outputs[0].dataCount) *outputs[0].dataCount = cnt;
        (void)ctx;
    }
};

class DataTriggerOnChangeNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "data.trigger_on_change"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kP[] = {{"cvIn", SignalType::CV, false}, {"bang", SignalType::Data, true}};
        return kP;
    }
    void prepare(double, size_t) override { prev_ = 0.0f; }
    void reset() noexcept override { prev_ = 0.0f; }
    void setParameter(uint32_t, float) noexcept override {}
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        size_t cnt = 0;
        for (size_t i = 0; i < n; ++i) {
            const float x = inputs[0].audioOrCv[i];
            if (std::abs(x - prev_) > 0.01f && cnt < outputs[0].dataEvents.size()) {
                outputs[0].dataEvents[cnt++] = DataAtom{DataAtom::Kind::Bang, x, static_cast<uint32_t>(i)};
                prev_ = x;
            }
        }
        if (outputs[0].dataCount) *outputs[0].dataCount = cnt;
    }
private:
    float prev_ = 0.0f;
};

class DataSelect4Node final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "data.select4"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kP[] = {
            {"in0", SignalType::CV, false}, {"in1", SignalType::CV, false},
            {"in2", SignalType::CV, false}, {"in3", SignalType::CV, false},
            {"out", SignalType::CV, true},
        };
        return kP;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kPar[] = {{"sel", "Select", 0.0f, 3.0f, 0.0f, 1.0f, ""}};
        return kPar;
    }
    void prepare(double, size_t) override {}
    void reset() noexcept override {}
    void setParameter(uint32_t idx, float v) noexcept override { if (idx == 0) sel_.store(static_cast<int>(std::clamp(v, 0.0f, 3.0f)), std::memory_order_relaxed); }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const int s = sel_.load(std::memory_order_relaxed);
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        for (size_t i = 0; i < n; ++i) outputs[0].audioOrCv[i] = inputs[static_cast<size_t>(s)].audioOrCv[i];
    }
private:
    std::atomic<int> sel_{0};
};

class DataLatchNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "data.latch"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kP[] = {{"in", SignalType::CV, false}, {"trig", SignalType::Data, false}, {"out", SignalType::CV, true}};
        return kP;
    }
    void prepare(double, size_t) override { held_ = 0.0f; }
    void reset() noexcept override { held_ = 0.0f; }
    void setParameter(uint32_t, float) noexcept override {}
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        if (inputs[1].dataCount && *inputs[1].dataCount > 0) held_ = inputs[0].audioOrCv[0];
        std::fill_n(outputs[0].audioOrCv.data(), n, held_);
    }
private:
    float held_ = 0.0f;
};

class DataRandomRangeNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "data.random_range"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kP[] = {{"trig", SignalType::Data, false}, {"cvOut", SignalType::CV, true}};
        return kP;
    }
    void prepare(double, size_t) override { val_ = 0.0f; rng_ = 0x51A7u; appliedSeed_ = 0; }
    void reset() noexcept override { val_ = 0.0f; appliedSeed_ = 0; }
    void setParameter(uint32_t, float) noexcept override {}
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        if (ctx.deterministicSeed != 0 && ctx.deterministicSeed != appliedSeed_) {
            appliedSeed_ = ctx.deterministicSeed;
            rng_ = (ctx.deterministicSeed ^ 0xA5A55A5Au) | 1u;
        }
        if (inputs[0].dataCount && *inputs[0].dataCount > 0) {
            rng_ ^= rng_ << 13; rng_ ^= rng_ >> 17; rng_ ^= rng_ << 5;
            val_ = static_cast<float>(rng_ & 0xFFFFu) / 65535.0f;
        }
        std::fill_n(outputs[0].audioOrCv.data(), std::min(ctx.numSamples, kSubBlockSize), val_);
    }
private:
    float val_ = 0.0f;
    uint32_t rng_ = 0x51A7u;
    uint32_t appliedSeed_ = 0;
};

class DataBangDelayNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "data.bang_delay"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kP[] = {{"in", SignalType::Data, false}, {"out", SignalType::Data, true}};
        return kP;
    }
    void prepare(double, size_t) override { prevCount_ = 0; }
    void reset() noexcept override { prevCount_ = 0; }
    void setParameter(uint32_t, float) noexcept override {}
    void processSubBlock(const ProcessContext&, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        size_t outN = std::min(prevCount_, outputs[0].dataEvents.size());
        for (size_t i = 0; i < outN; ++i) outputs[0].dataEvents[i] = prev_[i];
        if (outputs[0].dataCount) *outputs[0].dataCount = outN;
        const size_t inN = inputs[0].dataCount ? std::min(*inputs[0].dataCount, prev_.size()) : 0;
        for (size_t i = 0; i < inN; ++i) prev_[i] = inputs[0].dataEvents[i];
        prevCount_ = inN;
    }
private:
    std::array<DataAtom, 16> prev_{};
    size_t prevCount_ = 0;
};

template <typename T, typename... Args>
void regSimple(NodeRegistry& r, const char* id, const char* name, const char* cat, Args&&... args)
{
    T proto(args...);
    auto ports = proto.getPorts();
    auto params = proto.getParameters();
    r.registerNode(NodeMetadata{
        id, name, cat,
        std::vector<PortDescriptor>(ports.begin(), ports.end()),
        std::vector<ParameterDescriptor>(params.begin(), params.end())
    }, [args...]() { return std::make_unique<T>(args...); });
}

} // namespace

void register_math_add(NodeRegistry& r)   { regSimple<BinaryOpNode<BinMathOp::Add>>(r, "math.add", "Math Add", "Math", "math.add"); }
void register_math_sub(NodeRegistry& r)   { regSimple<BinaryOpNode<BinMathOp::Sub>>(r, "math.sub", "Math Sub", "Math", "math.sub"); }
void register_math_mul(NodeRegistry& r)   { regSimple<BinaryOpNode<BinMathOp::Mul>>(r, "math.mul", "Math Mul", "Math", "math.mul"); }
void register_math_div(NodeRegistry& r)   { regSimple<BinaryOpNode<BinMathOp::Div>>(r, "math.div", "Math Div", "Math", "math.div"); }
void register_math_min(NodeRegistry& r)   { regSimple<BinaryOpNode<BinMathOp::Min>>(r, "math.min", "Math Min", "Math", "math.min"); }
void register_math_max(NodeRegistry& r)   { regSimple<BinaryOpNode<BinMathOp::Max>>(r, "math.max", "Math Max", "Math", "math.max"); }
void register_math_abs(NodeRegistry& r)   { regSimple<UnaryOpNode<UnMathOp::Abs>>(r, "math.abs", "Math Abs", "Math", "math.abs"); }
void register_math_neg(NodeRegistry& r)   { regSimple<UnaryOpNode<UnMathOp::Neg>>(r, "math.neg", "Math Negate", "Math", "math.neg"); }
void register_math_sin(NodeRegistry& r)   { regSimple<UnaryOpNode<UnMathOp::Sin>>(r, "math.sin", "Math Sin", "Math", "math.sin"); }
void register_math_cos(NodeRegistry& r)   { regSimple<UnaryOpNode<UnMathOp::Cos>>(r, "math.cos", "Math Cos", "Math", "math.cos"); }
void register_math_tanh(NodeRegistry& r)  { regSimple<UnaryOpNode<UnMathOp::Tanh>>(r, "math.tanh", "Math Tanh", "Math", "math.tanh"); }
void register_math_pow(NodeRegistry& r)   { regSimple<UnaryOpNode<UnMathOp::Pow2>>(r, "math.pow", "Math Pow2", "Math", "math.pow"); }
void register_math_sqrt(NodeRegistry& r)  { regSimple<UnaryOpNode<UnMathOp::Sqrt>>(r, "math.sqrt", "Math Sqrt", "Math", "math.sqrt"); }
void register_math_log2(NodeRegistry& r)  { regSimple<UnaryOpNode<UnMathOp::Log2>>(r, "math.log2", "Math Log2", "Math", "math.log2"); }
void register_math_mtof(NodeRegistry& r)  { regSimple<UnaryOpNode<UnMathOp::Mtof>>(r, "math.mtof", "MIDI To Hz", "Math", "math.mtof"); }
void register_math_ftom(NodeRegistry& r)  { regSimple<UnaryOpNode<UnMathOp::Ftom>>(r, "math.ftom", "Hz To 1V/Oct", "Math", "math.ftom"); }
void register_math_dbtoa(NodeRegistry& r) { regSimple<UnaryOpNode<UnMathOp::Dbtoa>>(r, "math.dbtoa", "dB To Gain", "Math", "math.dbtoa"); }
void register_cv_clamp(NodeRegistry& r)   { regSimple<CvConditionNode<CvUtilOp::Clamp>>(r, "cv.clamp", "CV Clamp", "CV", "cv.clamp"); }
void register_cv_wrap(NodeRegistry& r)    { regSimple<CvConditionNode<CvUtilOp::Wrap>>(r, "cv.wrap", "CV Wrap", "CV", "cv.wrap"); }
void register_cv_fold(NodeRegistry& r)    { regSimple<CvConditionNode<CvUtilOp::Fold>>(r, "cv.fold", "CV Fold", "CV", "cv.fold"); }
void register_cv_deadzone(NodeRegistry& r){ regSimple<CvConditionNode<CvUtilOp::Deadzone>>(r, "cv.deadzone", "CV Deadzone", "CV", "cv.deadzone"); }
void register_cv_bipolar_to_unipolar(NodeRegistry& r) { regSimple<CvConditionNode<CvUtilOp::BiToUni>>(r, "cv.bipolar_to_unipolar", "Bi -> Uni CV", "CV", "cv.bipolar_to_unipolar"); }
void register_cv_unipolar_to_bipolar(NodeRegistry& r) { regSimple<CvConditionNode<CvUtilOp::UniToBi>>(r, "cv.unipolar_to_bipolar", "Uni -> Bi CV", "CV", "cv.unipolar_to_bipolar"); }
void register_cv_to_audio(NodeRegistry& r){ regSimple<SignalBridgeNode>(r, "cv.to_audio", "CV To Audio", "Utility", true); }
void register_audio_to_cv(NodeRegistry& r){ regSimple<SignalBridgeNode>(r, "audio.to_cv", "Audio To CV", "Utility", false); }
void register_cv_smooth(NodeRegistry& r)  { r.registerType<CvSmoothNode>("CV Smoother", "CV"); }
void register_logic_and(NodeRegistry& r)  { regSimple<LogicGateNode<LogicOp::And>>(r, "logic.and", "Logic AND", "Logic", "logic.and"); }
void register_logic_or(NodeRegistry& r)   { regSimple<LogicGateNode<LogicOp::Or>>(r, "logic.or", "Logic OR", "Logic", "logic.or"); }
void register_logic_xor(NodeRegistry& r)  { regSimple<LogicGateNode<LogicOp::Xor>>(r, "logic.xor", "Logic XOR", "Logic", "logic.xor"); }
void register_logic_nand(NodeRegistry& r) { regSimple<LogicGateNode<LogicOp::Nand>>(r, "logic.nand", "Logic NAND", "Logic", "logic.nand"); }
void register_logic_not(NodeRegistry& r)  { r.registerType<LogicNotNode>("Logic NOT", "Logic"); }
void register_data_gate(NodeRegistry& r)  { r.registerType<DataGateNode>("Data Gate", "Data"); }
void register_data_latch(NodeRegistry& r) { r.registerType<DataLatchNode>("Data Latch", "Data"); }
void register_data_trigger_on_change(NodeRegistry& r) { r.registerType<DataTriggerOnChangeNode>("Trigger On Change", "Data"); }
void register_data_select4(NodeRegistry& r) { r.registerType<DataSelect4Node>("CV Select 4", "Utility"); }
void register_data_smooth(NodeRegistry& r){ regSimple<BinaryOpNode<BinMathOp::Add>>(r, "data.smooth", "Data Mixer", "Data", "data.smooth"); }
void register_data_random_range(NodeRegistry& r) { r.registerType<DataRandomRangeNode>("Random on Bang", "Data"); }
void register_data_bang_delay(NodeRegistry& r) { r.registerType<DataBangDelayNode>("Bang 1-Block Delay", "Data"); }

void registerPrimitiveOpNodes(NodeRegistry& r)
{
    register_math_add(r); register_math_sub(r); register_math_mul(r); register_math_div(r);
    register_math_min(r); register_math_max(r); register_math_abs(r); register_math_neg(r);
    register_math_sin(r); register_math_cos(r); register_math_tanh(r); register_math_pow(r);
    register_math_sqrt(r); register_math_log2(r); register_math_mtof(r); register_math_ftom(r);
    register_math_dbtoa(r); register_cv_clamp(r); register_cv_wrap(r); register_cv_fold(r);
    register_cv_deadzone(r); register_cv_bipolar_to_unipolar(r); register_cv_unipolar_to_bipolar(r);
    register_cv_to_audio(r); register_audio_to_cv(r); register_cv_smooth(r);
    register_logic_and(r); register_logic_or(r); register_logic_xor(r); register_logic_nand(r);
    register_logic_not(r); register_data_gate(r); register_data_latch(r);
    register_data_trigger_on_change(r); register_data_select4(r); register_data_smooth(r);
    register_data_random_range(r); register_data_bang_delay(r);
}

} // namespace plugit::nodes
