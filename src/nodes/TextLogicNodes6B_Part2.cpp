#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/SelectiveNodes.h"
#include "plugit/core/dsp/DspMath.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <string>

namespace plugit::nodes {

using namespace plugit::core;
using namespace plugit::core::dsp;

namespace {

// Zero-alloc RPN Math Expression Bytecode Evaluator (pre-compiled inside setProgramSource on Message Thread)
class FixedRpnExprVm {
public:
    enum class OpCode : uint8_t { PushA, PushB, PushConst, Add, Sub, Mul, Div, Sin, Cos, Tanh, Abs };
    struct Instr {
        OpCode op = OpCode::PushA;
        float val = 0.0f;
    };

    void compile(std::string_view src) noexcept
    {
        count_ = 0;
        size_t i = 0;
        while (i < src.size() && count_ < ops_.size()) {
            while (i < src.size() && (src[i] == ' ' || src[i] == '\t' || src[i] == ',')) ++i;
            if (i >= src.size()) break;
            size_t j = i;
            while (j < src.size() && src[j] != ' ' && src[j] != '\t' && src[j] != ',') ++j;
            const auto tok = src.substr(i, j - i);
            i = j;

            if (tok == "a" || tok == "A" || tok == "x") ops_[count_++] = {OpCode::PushA, 0.0f};
            else if (tok == "b" || tok == "B" || tok == "y") ops_[count_++] = {OpCode::PushB, 0.0f};
            else if (tok == "+") ops_[count_++] = {OpCode::Add, 0.0f};
            else if (tok == "-") ops_[count_++] = {OpCode::Sub, 0.0f};
            else if (tok == "*") ops_[count_++] = {OpCode::Mul, 0.0f};
            else if (tok == "/") ops_[count_++] = {OpCode::Div, 0.0f};
            else if (tok == "sin") ops_[count_++] = {OpCode::Sin, 0.0f};
            else if (tok == "cos") ops_[count_++] = {OpCode::Cos, 0.0f};
            else if (tok == "tanh") ops_[count_++] = {OpCode::Tanh, 0.0f};
            else if (tok == "abs") ops_[count_++] = {OpCode::Abs, 0.0f};
            else {
                std::string numStr(tok);
                const float v = std::strtof(numStr.c_str(), nullptr);
                if (std::isfinite(v)) ops_[count_++] = {OpCode::PushConst, v};
            }
        }
    }

    [[nodiscard]] bool hasProgram() const noexcept { return count_ > 0; }

    [[nodiscard]] inline float eval(float a, float b) const noexcept
    {
        std::array<float, 16> st{};
        size_t sp = 0;
        for (size_t k = 0; k < count_; ++k) {
            const auto& ins = ops_[k];
            switch (ins.op) {
            case OpCode::PushA: if (sp < 16) st[sp++] = a; break;
            case OpCode::PushB: if (sp < 16) st[sp++] = b; break;
            case OpCode::PushConst: if (sp < 16) st[sp++] = ins.val; break;
            case OpCode::Add: if (sp >= 2) { st[sp - 2] += st[sp - 1]; --sp; } break;
            case OpCode::Sub: if (sp >= 2) { st[sp - 2] -= st[sp - 1]; --sp; } break;
            case OpCode::Mul: if (sp >= 2) { st[sp - 2] *= st[sp - 1]; --sp; } break;
            case OpCode::Div: if (sp >= 2) { st[sp - 2] = (std::abs(st[sp - 1]) > 1e-6f) ? (st[sp - 2] / st[sp - 1]) : 0.0f; --sp; } break;
            case OpCode::Sin: if (sp >= 1) st[sp - 1] = std::sin(st[sp - 1]); break;
            case OpCode::Cos: if (sp >= 1) st[sp - 1] = std::cos(st[sp - 1]); break;
            case OpCode::Tanh: if (sp >= 1) st[sp - 1] = std::tanh(st[sp - 1]); break;
            case OpCode::Abs: if (sp >= 1) st[sp - 1] = std::abs(st[sp - 1]); break;
            }
        }
        return (sp > 0) ? sanitizeSample(st[sp - 1]) : 0.0f;
    }

private:
    std::array<Instr, 32> ops_{};
    size_t count_ = 0;
};

// 1-14. Data & CV Signal Math / Filtering / Vector / Text Hash / Expression VM Operators
class DataMathAndStreamNode final : public NodeProcessor {
public:
    enum class Kind {
        ExprEval, LutInterp, SmoothRamp, Hysteresis, MinMaxTrack, MovingAvg, MedianFilter,
        ChangeDetect, RouteSwitch, PackVec4, UnpackVec4, TextHash, JsonField, ScriptMacro
    };
    DataMathAndStreamNode(const char* id, Kind k) : typeId_(id), kind_(k) {}

    const char* getTypeId() const noexcept override { return typeId_; }

    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"inA", SignalType::CV, false}, {"inB", SignalType::CV, false},
            {"dataIn", SignalType::Data, false},
            {"outA", SignalType::CV, true}, {"outB", SignalType::CV, true}, {"dataOut", SignalType::Data, true},
        };
        return kPorts;
    }

    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"gain", "Scale / Smooth / Mode", 0.0f, 8.0f, 1.0f, 1.0f, ""},
            {"offset", "Bias / Hysteresis", -2.0f, 2.0f, 0.0f, 1.0f, ""},
        };
        return kParams;
    }

    void prepare(double, size_t) override { reset(); }
    void reset() noexcept override
    {
        ring_.fill(0.0f); wr_ = 0; minV_ = 0.0f; maxV_ = 0.0f; smooth_ = 0.0f; hystOut_ = false; lastVal_ = 0.0;
    }

    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) pA_.store(std::clamp(v, 0.0f, 8.0f), std::memory_order_relaxed);
        else if (idx == 1) pB_.store(std::clamp(v, -2.0f, 2.0f), std::memory_order_relaxed);
    }

    static double lookupJsonNumericField(std::string_view json, std::string_view keyPath) noexcept
    {
        if (json.empty() || keyPath.empty())
            return 0.0;
        // Support comma/newline separated `key=val` or JSON object `{"a": 0.5, "b": {"c": 1.25}}`
        const size_t dotPos = keyPath.rfind('.');
        const std::string_view leaf = (dotPos == std::string_view::npos) ? keyPath : keyPath.substr(dotPos + 1);
        for (size_t pos = 0; pos < json.size(); ++pos) {
            if (json[pos] == '"') {
                const size_t qEnd = json.find('"', pos + 1);
                if (qEnd == std::string_view::npos) break;
                const std::string_view tok = json.substr(pos + 1, qEnd - (pos + 1));
                size_t p = qEnd + 1;
                while (p < json.size() && (json[p] == ' ' || json[p] == '\t' || json[p] == '\r' || json[p] == '\n')) ++p;
                if (p < json.size() && json[p] == ':' && tok == leaf) {
                    ++p;
                    while (p < json.size() && (json[p] == ' ' || json[p] == '\t')) ++p;
                    if (p < json.size() && json.substr(p, 4) == "true") return 1.0;
                    if (p < json.size() && json.substr(p, 5) == "false") return 0.0;
                    if (p < json.size() && json[p] == '"') ++p;
                    char buf[48]{};
                    size_t bi = 0;
                    while (p + bi < json.size() && bi + 1 < sizeof(buf)) {
                        const char c = json[p + bi];
                        if ((c >= '0' && c <= '9') || c == '-' || c == '+' || c == '.' || c == 'e' || c == 'E')
                            buf[bi++] = c;
                        else
                            break;
                    }
                    if (bi > 0) {
                        const double val = std::strtod(buf, nullptr);
                        if (std::isfinite(val)) return val;
                    }
                }
                pos = qEnd;
            }
        }
        return 0.0;
    }

    bool setProgramSource(std::string_view s, std::string* = nullptr) override
    {
        textSrc_ = std::string(s);
        rpnVm_.compile(s);
        uint32_t h = 2166136261u;
        for (unsigned char c : textSrc_) { h ^= c; h *= 16777619u; }
        textHashVal_.store(static_cast<double>(h & 0xFFFFu) / 65535.0, std::memory_order_relaxed);
        jsonFieldVal_.store(lookupJsonNumericField(textSrc_, "value"), std::memory_order_relaxed);
        return true;
    }
    std::string_view getProgramSource() const noexcept override { return textSrc_; }

    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        static constexpr std::array<float, 16> kLutPts = {
            -1.0f, -0.82f, -0.58f, -0.35f, -0.15f, -0.02f, 0.05f, 0.18f,
             0.35f, 0.52f, 0.68f, 0.80f, 0.90f, 0.96f, 0.99f, 1.0f
        };
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        const float pA = pA_.load(std::memory_order_relaxed);
        const float pB = pB_.load(std::memory_order_relaxed);
        const double hashV = textHashVal_.load(std::memory_order_relaxed);
        const double jsonV = jsonFieldVal_.load(std::memory_order_relaxed);
        const size_t dc = inputs[2].dataCount ? *inputs[2].dataCount : 0;
        size_t outDc = 0;
        for (size_t e = 0; e < dc; ++e) {
            const auto& atom = inputs[2].dataEvents[e];
            if (kind_ == Kind::ChangeDetect) {
                if (std::abs(atom.numericValue - lastVal_) > 1.0e-5) {
                    lastVal_ = atom.numericValue;
                    if (outDc < outputs[2].dataEvents.size()) outputs[2].dataEvents[outDc++] = atom;
                }
            } else if (kind_ == Kind::TextHash) {
                if (outDc < outputs[2].dataEvents.size())
                    outputs[2].dataEvents[outDc++] = DataAtom{DataAtom::Kind::Float, hashV * pA_ + pB, atom.sampleOffset};
            } else if (kind_ == Kind::JsonField) {
                if (outDc < outputs[2].dataEvents.size())
                    outputs[2].dataEvents[outDc++] = DataAtom{DataAtom::Kind::Float, jsonV * pA_ + pB, atom.sampleOffset};
            } else if (kind_ == Kind::PackVec4) {
                if (outDc + 3 < outputs[2].dataEvents.size()) {
                    outputs[2].dataEvents[outDc++] = DataAtom{DataAtom::Kind::Float, inputs[0].audioOrCv[0] * pA_, atom.sampleOffset};
                    outputs[2].dataEvents[outDc++] = DataAtom{DataAtom::Kind::Float, inputs[1].audioOrCv[0] * pA_, atom.sampleOffset};
                    outputs[2].dataEvents[outDc++] = DataAtom{DataAtom::Kind::Float, static_cast<double>(pB_), atom.sampleOffset};
                    outputs[2].dataEvents[outDc++] = DataAtom{DataAtom::Kind::Float, atom.numericValue, atom.sampleOffset};
                }
            } else if (kind_ == Kind::UnpackVec4) {
                if (e < 4) vecUnpack_[e] = static_cast<float>(atom.numericValue);
                if (e >= 2 && outDc < outputs[2].dataEvents.size())
                    outputs[2].dataEvents[outDc++] = atom;
                const double aIn = atom.numericValue * pA_;
                const double bIn = inputs[1].audioOrCv[std::min<size_t>(atom.sampleOffset, n > 0 ? n - 1 : 0)] + pB;
                const double y = rpnVm_.hasProgram() ? static_cast<double>(rpnVm_.eval(static_cast<float>(aIn), static_cast<float>(bIn)))
                                                     : (aIn + bIn);
                if (outDc < outputs[2].dataEvents.size())
                    outputs[2].dataEvents[outDc++] = DataAtom{DataAtom::Kind::Float, y, atom.sampleOffset};
            } else if (outDc < outputs[2].dataEvents.size()) {
                outputs[2].dataEvents[outDc++] = atom;
            }
        }

        for (size_t i = 0; i < n; ++i) {
            const float a = inputs[0].audioOrCv[i];
            const float b = inputs[1].audioOrCv[i];
            float yA = a, yB = b;
            const float pA_ = pA;
            const float pB_ = pB;

            switch (kind_) {
            case Kind::ExprEval:
            case Kind::ScriptMacro:
                yA = rpnVm_.hasProgram() ? rpnVm_.eval(a * pA_, b + pB_) : sanitizeAudio(a * pA_ + b * pB_);
                yB = sanitizeAudio(std::tanh(yA));
                break;
            case Kind::LutInterp: {
                const float x = std::clamp(a * 0.5f + 0.5f, 0.0f, 1.0f) * 15.0f;
                const size_t i1 = std::min<size_t>(14, static_cast<size_t>(x));
                const size_t i0 = (i1 > 0) ? (i1 - 1) : 0;
                const size_t i2 = std::min<size_t>(15, i1 + 1);
                const size_t i3 = std::min<size_t>(15, i1 + 2);
                const float t = x - static_cast<float>(i1);
                const float p0 = kLutPts[i0], p1 = kLutPts[i1], p2 = kLutPts[i2], p3 = kLutPts[i3];
                const float t2 = t * t, t3 = t2 * t;
                yA = sanitizeAudio(0.5f * ((2.0f * p1) + (-p0 + p2) * t + (2.0f * p0 - 5.0f * p1 + 4.0f * p2 - p3) * t2
                                         + (-p0 + 3.0f * p1 - 3.0f * p2 + p3) * t3));
                break;
            }
            case Kind::SmoothRamp: {
                const float c = std::clamp(1.0f / std::max(1.0f, pA_ * 64.0f), 0.002f, 1.0f);
                smooth_ = a * c + smooth_ * (1.0f - c);
                yA = sanitizeAudio(smooth_);
                break;
            }
            case Kind::Hysteresis: {
                const float lo = pB_ - 0.15f;
                const float hi = pB_ + 0.15f;
                if (a >= hi) hystOut_ = true;
                else if (a <= lo) hystOut_ = false;
                yA = hystOut_ ? 1.0f : 0.0f;
                break;
            }
            case Kind::MinMaxTrack:
                minV_ = (a < minV_) ? a : (minV_ * 0.999f + a * 0.001f);
                maxV_ = (a > maxV_) ? a : (maxV_ * 0.999f + a * 0.001f);
                yA = minV_;
                yB = maxV_;
                break;
            case Kind::MovingAvg: {
                ring_[wr_] = a;
                wr_ = (wr_ + 1) % 8;
                float sum = 0.0f;
                for (float v : ring_) sum += v;
                yA = sum * 0.125f;
                break;
            }
            case Kind::MedianFilter: {
                ring_[wr_] = a;
                wr_ = (wr_ + 1) % 7;
                std::array<float, 7> tmp{ring_[0], ring_[1], ring_[2], ring_[3], ring_[4], ring_[5], ring_[6]};
                std::sort(tmp.begin(), tmp.end());
                yA = tmp[3];
                break;
            }
            case Kind::RouteSwitch:
                if (pA_ >= 0.5f) { yA = b; yB = a; }
                break;
            case Kind::PackVec4: {
                const float x = a * pA_, y = b * pA_, z = pB_, w = static_cast<float>(lastVal_);
                yA = sanitizeAudio(std::sqrt(x * x + y * y + z * z + w * w) * 0.5f);
                yB = sanitizeAudio(0.25f * (x + y + z + w));
                break;
            }
            case Kind::UnpackVec4:
                yA = sanitizeAudio(vecUnpack_[0] + a * 0.0f);
                yB = sanitizeAudio(vecUnpack_[1] + b * 0.0f);
                break;
            case Kind::ChangeDetect:
                yA = (std::abs(a - smooth_) > 0.02f) ? 1.0f : 0.0f;
                smooth_ = a;
                break;
            case Kind::TextHash:
                yA = static_cast<float>(hashV);
                yB = sanitizeAudio(a * pA + static_cast<float>(hashV));
                break;
            case Kind::JsonField:
                yA = static_cast<float>(jsonV);
                yB = sanitizeAudio(a * pA + static_cast<float>(jsonV) + pB);
                break;
            }
            outputs[0].audioOrCv[i] = sanitizeAudio(yA);
            outputs[1].audioOrCv[i] = sanitizeAudio(yB);
        }
        if (kind_ == Kind::PackVec4 && dc == 0 && outDc + 3 < outputs[2].dataEvents.size() && n > 0) {
            outputs[2].dataEvents[outDc++] = DataAtom{DataAtom::Kind::Float, inputs[0].audioOrCv[0] * pA, 0u};
            outputs[2].dataEvents[outDc++] = DataAtom{DataAtom::Kind::Float, inputs[1].audioOrCv[0] * pA, 0u};
            outputs[2].dataEvents[outDc++] = DataAtom{DataAtom::Kind::Float, pB, 0u};
            outputs[2].dataEvents[outDc++] = DataAtom{DataAtom::Kind::Float, 1.0, 0u};
        }
        *outputs[2].dataCount = outDc;
    }

private:
    const char* typeId_;
    Kind kind_;
    std::atomic<float> pA_{1.0f}, pB_{0.0f};
    std::array<float, 4> vecUnpack_{};
    float smooth_ = 0.0f, minV_ = 0.0f, maxV_ = 0.0f;
    bool hystOut_ = false;
    double lastVal_ = 0.0;
    std::atomic<double> textHashVal_{0.5}, jsonFieldVal_{0.0};
    std::array<float, 8> ring_{};
    size_t wr_ = 0;
    std::string textSrc_;
    FixedRpnExprVm rpnVm_;
};

} // namespace

template <typename NodeT, typename... Args>
void regData6B2(NodeRegistry& reg, const char* id, const char* name, Args... args)
{
    NodeT proto(id, args...);
    auto ports = proto.getPorts();
    auto params = proto.getParameters();
    NodeMetadata meta{
        .typeId = id, .displayName = name, .category = "Data & Math",
        .ports = std::vector<PortDescriptor>(ports.begin(), ports.end()),
        .parameters = std::vector<ParameterDescriptor>(params.begin(), params.end()),
    };
    reg.registerNode(std::move(meta), [id, args...]() { return std::make_unique<NodeT>(id, args...); });
}

void register_data_expr_eval(NodeRegistry& reg)    { regData6B2<DataMathAndStreamNode>(reg, "data.expr_eval", "Math Expression Eval", DataMathAndStreamNode::Kind::ExprEval); }
void register_data_lut_interp(NodeRegistry& reg)   { regData6B2<DataMathAndStreamNode>(reg, "data.lut_interp", "Cubic Spline LUT Interp", DataMathAndStreamNode::Kind::LutInterp); }
void register_data_smooth_ramp(NodeRegistry& reg)  { regData6B2<DataMathAndStreamNode>(reg, "data.smooth_ramp", "Data Smooth Ramp", DataMathAndStreamNode::Kind::SmoothRamp); }
void register_data_hysteresis(NodeRegistry& reg)   { regData6B2<DataMathAndStreamNode>(reg, "data.hysteresis", "Schmitt Hysteresis", DataMathAndStreamNode::Kind::Hysteresis); }
void register_data_min_max_track(NodeRegistry& reg){ regData6B2<DataMathAndStreamNode>(reg, "data.min_max_track", "Min/Max Tracker", DataMathAndStreamNode::Kind::MinMaxTrack); }
void register_data_moving_avg(NodeRegistry& reg)   { regData6B2<DataMathAndStreamNode>(reg, "data.moving_avg", "Moving Average (8x)", DataMathAndStreamNode::Kind::MovingAvg); }
void register_data_median_filter(NodeRegistry& reg){ regData6B2<DataMathAndStreamNode>(reg, "data.median_filter", "Median 7-Tap Filter", DataMathAndStreamNode::Kind::MedianFilter); }
void register_data_change_detect(NodeRegistry& reg){ regData6B2<DataMathAndStreamNode>(reg, "data.change_detect", "Change Detector", DataMathAndStreamNode::Kind::ChangeDetect); }
void register_data_route_switch(NodeRegistry& reg) { regData6B2<DataMathAndStreamNode>(reg, "data.route_switch", "Data Route Switch", DataMathAndStreamNode::Kind::RouteSwitch); }
void register_data_pack_vec4(NodeRegistry& reg)    { regData6B2<DataMathAndStreamNode>(reg, "data.pack_vec4", "Vec Sum/Diff Pack", DataMathAndStreamNode::Kind::PackVec4); }
void register_data_unpack_vec4(NodeRegistry& reg)  { regData6B2<DataMathAndStreamNode>(reg, "data.unpack_vec4", "Vec Unpack", DataMathAndStreamNode::Kind::UnpackVec4); }
void register_data_text_hash(NodeRegistry& reg)    { regData6B2<DataMathAndStreamNode>(reg, "data.text_hash", "Text Hash -> Seed CV", DataMathAndStreamNode::Kind::TextHash); }
void register_data_json_field(NodeRegistry& reg)   { regData6B2<DataMathAndStreamNode>(reg, "data.json_field", "JSON Field Reader", DataMathAndStreamNode::Kind::JsonField); }
void register_data_script_macro(NodeRegistry& reg) { regData6B2<DataMathAndStreamNode>(reg, "data.script_macro", "Script Macro Atom", DataMathAndStreamNode::Kind::ScriptMacro); }

void registerTextLogicNodes6BPart2(NodeRegistry& reg)
{
    register_data_expr_eval(reg); register_data_lut_interp(reg); register_data_smooth_ramp(reg);
    register_data_hysteresis(reg); register_data_min_max_track(reg); register_data_moving_avg(reg);
    register_data_median_filter(reg); register_data_change_detect(reg); register_data_route_switch(reg);
    register_data_pack_vec4(reg); register_data_unpack_vec4(reg); register_data_text_hash(reg);
    register_data_json_field(reg); register_data_script_macro(reg);
}

} // namespace plugit::nodes
