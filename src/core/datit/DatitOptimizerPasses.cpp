#include "DatitOptimizerInternal.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <unordered_map>

namespace plugit::core::datit::opt_detail {

namespace {

constexpr double kPi = 3.14159265358979323846;

double wrapRangeOpt(double v, double lo, double hi) noexcept
{
    if (hi <= lo) return lo;
    const double span = hi - lo;
    const double m = std::fmod(v - lo, span);
    return (m < 0.0) ? (m + hi) : (m + lo);
}

double foldRangeOpt(double v, double lo, double hi) noexcept
{
    if (hi <= lo) return lo;
    const double span = hi - lo;
    const double twoSpan = 2.0 * span;
    double t = std::fmod(v - lo, twoSpan);
    if (t < 0.0) t += twoSpan;
    return (t <= span) ? (lo + t) : (hi - (t - span));
}

template <typename Fn>
void forEachBasicBlock(const std::vector<uint8_t>& leaders, size_t codeSize, Fn&& fn)
{
    size_t start = 0;
    while (start < codeSize) {
        size_t end = start + 1;
        while (end < codeSize && leaders[end] == 0)
            ++end;
        fn(start, end);
        start = end;
    }
}

bool tryEvalPureUnaryF(OpCode op, double x, double& out) noexcept
{
    switch (op) {
    case OpCode::NegF:  out = -x; break;
    case OpCode::Sin:   out = std::sin(x); break;
    case OpCode::Cos:   out = std::cos(x); break;
    case OpCode::Tan:   out = std::tan(x); break;
    case OpCode::Asin:  out = std::asin(std::clamp(x, -1.0, 1.0)); break;
    case OpCode::Acos:  out = std::acos(std::clamp(x, -1.0, 1.0)); break;
    case OpCode::Atan:  out = std::atan(x); break;
    case OpCode::Sinh:  out = std::sinh(std::clamp(x, -20.0, 20.0)); break;
    case OpCode::Cosh:  out = std::cosh(std::clamp(x, -20.0, 20.0)); break;
    case OpCode::Tanh:  out = std::tanh(x); break;
    case OpCode::Exp:   out = std::exp(std::clamp(x, -40.0, 40.0)); break;
    case OpCode::Exp2:  out = std::exp2(std::clamp(x, -40.0, 40.0)); break;
    case OpCode::Log:   out = std::log(std::max(1.0e-12, x)); break;
    case OpCode::Log2:  out = std::log2(std::max(1.0e-12, x)); break;
    case OpCode::Log10: out = std::log10(std::max(1.0e-12, x)); break;
    case OpCode::Sqrt:  out = std::sqrt(std::max(0.0, x)); break;
    case OpCode::Abs:   out = std::abs(x); break;
    case OpCode::Floor: out = std::floor(x); break;
    case OpCode::Ceil:  out = std::ceil(x); break;
    case OpCode::Round: out = std::round(x); break;
    case OpCode::Trunc: out = std::trunc(x); break;
    case OpCode::Fract: out = x - std::floor(x); break;
    case OpCode::Sign:  out = (x > 0.0) ? 1.0 : ((x < 0.0) ? -1.0 : 0.0); break;
    case OpCode::Mtof:  out = 440.0 * std::pow(2.0, (x - 69.0) / 12.0); break;
    case OpCode::Ftom:  out = 69.0 + 12.0 * std::log2(std::max(1.0e-6, x) / 440.0); break;
    case OpCode::Dbtoa: out = std::pow(10.0, x / 20.0); break;
    case OpCode::Atodb: out = 20.0 * std::log10(std::max(1.0e-7, x)); break;
    default: return false;
    }
    return std::isfinite(out);
}

bool tryEvalPureBinaryF(OpCode op, double a, double b, double& out) noexcept
{
    switch (op) {
    case OpCode::AddF:  out = a + b; break;
    case OpCode::SubF:  out = a - b; break;
    case OpCode::MulF:  out = a * b; break;
    case OpCode::DivF:  out = (b != 0.0) ? (a / b) : 0.0; break;
    case OpCode::ModF:  out = (b != 0.0) ? std::fmod(a, b) : 0.0; break;
    case OpCode::Atan2: out = std::atan2(a, b); break;
    case OpCode::Pow:   out = std::pow(std::max(0.0, a), b); break;
    case OpCode::Hypot: out = std::hypot(a, b); break;
    case OpCode::MinF:  out = std::min(a, b); break;
    case OpCode::MaxF:  out = std::max(a, b); break;
    default: return false;
    }
    return std::isfinite(out);
}

bool tryEvalPureBinaryI(OpCode op, int64_t a, int64_t b, int64_t& out) noexcept
{
    switch (op) {
    case OpCode::AddI:   out = a + b; return true;
    case OpCode::SubI:   out = a - b; return true;
    case OpCode::MulI:   out = a * b; return true;
    case OpCode::DivI:   out = (b != 0) ? (a / b) : 0; return true;
    case OpCode::ModI:   out = (b != 0) ? (a % b) : 0; return true;
    case OpCode::BitAnd: out = a & b; return true;
    case OpCode::BitOr:  out = a | b; return true;
    case OpCode::BitXor: out = a ^ b; return true;
    case OpCode::Shl:    out = a << (b & 31); return true;
    case OpCode::Shr:    out = a >> (b & 31); return true;
    case OpCode::MinI:   out = std::min(a, b); return true;
    case OpCode::MaxI:   out = std::max(a, b); return true;
    case OpCode::EqI:    out = (a == b) ? 1 : 0; return true;
    case OpCode::NeqI:   out = (a != b) ? 1 : 0; return true;
    case OpCode::LtI:    out = (a < b)  ? 1 : 0; return true;
    case OpCode::LeI:    out = (a <= b) ? 1 : 0; return true;
    case OpCode::GtI:    out = (a > b)  ? 1 : 0; return true;
    case OpCode::GeI:    out = (a >= b) ? 1 : 0; return true;
    default: return false;
    }
}

struct ConstSlotF { bool known = false; double value = 0.0; };
struct ConstSlotI { bool known = false; int64_t value = 0; };

struct ExprKey {
    uint8_t op = 0;
    uint8_t flags = 0;
    uint16_t a = 0;
    uint16_t b = 0;
    uint32_t imm = 0;

    bool operator==(const ExprKey& o) const noexcept
    {
        return op == o.op && flags == o.flags && a == o.a && b == o.b && imm == o.imm;
    }
};

struct ExprKeyHash {
    size_t operator()(const ExprKey& k) const noexcept
    {
        uint64_t h = (static_cast<uint64_t>(k.op) << 56) ^ (static_cast<uint64_t>(k.flags) << 48)
                   ^ (static_cast<uint64_t>(k.a) << 32) ^ (static_cast<uint64_t>(k.b) << 16) ^ k.imm;
        h ^= h >> 33;
        h *= 0xff51afd7ed558ccdULL;
        h ^= h >> 33;
        return static_cast<size_t>(h);
    }
};

bool isCseEligibleOp(OpCode op) noexcept
{
    switch (op) {
    case OpCode::AddF: case OpCode::SubF: case OpCode::MulF: case OpCode::DivF:
    case OpCode::ModF: case OpCode::NegF:
    case OpCode::AddI: case OpCode::SubI: case OpCode::MulI: case OpCode::DivI:
    case OpCode::ModI: case OpCode::NegI:
    case OpCode::BitAnd: case OpCode::BitOr: case OpCode::BitXor: case OpCode::Shl: case OpCode::Shr: case OpCode::BitNot:
    case OpCode::IntToFloat: case OpCode::FloatToInt: case OpCode::ToBool: case OpCode::LogicalNot:
    case OpCode::EqF: case OpCode::NeqF: case OpCode::LtF: case OpCode::LeF: case OpCode::GtF: case OpCode::GeF:
    case OpCode::EqI: case OpCode::NeqI: case OpCode::LtI: case OpCode::LeI: case OpCode::GtI: case OpCode::GeI:
    case OpCode::Sin: case OpCode::Cos: case OpCode::Tan: case OpCode::Asin: case OpCode::Acos: case OpCode::Atan: case OpCode::Atan2:
    case OpCode::Sinh: case OpCode::Cosh: case OpCode::Tanh: case OpCode::Exp: case OpCode::Exp2:
    case OpCode::Log: case OpCode::Log2: case OpCode::Log10: case OpCode::Pow: case OpCode::Sqrt:
    case OpCode::Abs: case OpCode::Floor: case OpCode::Ceil: case OpCode::Round: case OpCode::Trunc:
    case OpCode::Fract: case OpCode::Sign: case OpCode::MinF: case OpCode::MaxF:
    case OpCode::Mtof: case OpCode::Ftom: case OpCode::Dbtoa: case OpCode::Atodb: case OpCode::Hypot:
    case OpCode::MinI: case OpCode::MaxI:
        return true;
    default:
        return false;
    }
}

bool isLoadCseOp(OpCode op) noexcept
{
    switch (op) {
    case OpCode::LoadParam:
    case OpCode::LoadPortIn:
    case OpCode::LoadSysVarF:
    case OpCode::LoadSysVarI:
    case OpCode::LoadLocal:
    case OpCode::LoadLocalI:
    case OpCode::LoadSpectralVar:
        return true;
    default:
        return false;
    }
}

void normalizeCommutativeKey(ExprKey& k) noexcept
{
    switch (static_cast<OpCode>(k.op)) {
    case OpCode::AddF: case OpCode::MulF: case OpCode::MinF: case OpCode::MaxF:
    case OpCode::AddI: case OpCode::MulI: case OpCode::BitAnd: case OpCode::BitOr: case OpCode::BitXor:
    case OpCode::MinI: case OpCode::MaxI: case OpCode::EqF: case OpCode::NeqF: case OpCode::EqI: case OpCode::NeqI:
        if (k.a > k.b) std::swap(k.a, k.b);
        break;
    default:
        break;
    }
}

} // namespace

bool passConstFoldAndStrengthReduce(DatitBytecodeProgram& prog, const std::vector<uint8_t>& leaders)
{
    bool changed = false;
    auto& code = prog.code;
    const size_t numF = std::max<size_t>(64, prog.maxFloatRegisters);
    const size_t numI = std::max<size_t>(64, prog.maxIntRegisters);

    std::vector<ConstSlotF> cf(numF);
    std::vector<ConstSlotI> ci(numI);

    auto foldToF = [&](Instruction& ins, uint16_t dst, double val, bool isFold) {
        ins.op = OpCode::LoadConstF;
        ins.flags = 0;
        ins.dst = dst;
        ins.a = 0;
        ins.b = 0;
        ins.imm = internFloatConstOpt(prog, val);
        if (dst < cf.size()) cf[dst] = {true, val};
        if (isFold) ++prog.optStats.constantsFolded;
        else ++prog.optStats.strengthReduced;
        changed = true;
    };
    auto foldToI = [&](Instruction& ins, uint16_t dst, int64_t val, bool isFold) {
        ins.op = OpCode::LoadConstI;
        ins.flags = 0;
        ins.dst = dst;
        ins.a = 0;
        ins.b = 0;
        ins.imm = internIntConstOpt(prog, val);
        if (dst < ci.size()) ci[dst] = {true, val};
        if (isFold) ++prog.optStats.constantsFolded;
        else ++prog.optStats.strengthReduced;
        changed = true;
    };

    forEachBasicBlock(leaders, code.size(), [&](size_t start, size_t end) {
        std::fill(cf.begin(), cf.end(), ConstSlotF{});
        std::fill(ci.begin(), ci.end(), ConstSlotI{});
        std::unordered_map<uint16_t, double> locConstF;
        std::unordered_map<uint16_t, int64_t> locConstI;

        for (size_t pc = start; pc < end; ++pc) {
            Instruction& ins = code[pc];
            if (ins.op == OpCode::Nop) continue;

            const auto eff = describeInstruction(ins, prog);
            if (ins.op == OpCode::LoadConstF && ins.imm < prog.constFloatPool.size()) {
                if (ins.dst < cf.size()) cf[ins.dst] = {true, prog.constFloatPool[ins.imm]};
                continue;
            }
            if (ins.op == OpCode::LoadConstI && ins.imm < prog.constIntPool.size()) {
                if (ins.dst < ci.size()) ci[ins.dst] = {true, prog.constIntPool[ins.imm]};
                continue;
            }
            if (ins.op == OpCode::LoadConstB) {
                if (ins.dst < ci.size()) ci[ins.dst] = {true, ins.imm != 0 ? 1 : 0};
                continue;
            }
            if (ins.op == OpCode::StoreLocal) {
                if (ins.a < cf.size() && cf[ins.a].known) locConstF[ins.dst] = cf[ins.a].value;
                else locConstF.erase(ins.dst);
                continue;
            }
            if (ins.op == OpCode::StoreLocalI) {
                if (ins.a < ci.size() && ci[ins.a].known) locConstI[ins.dst] = ci[ins.a].value;
                else locConstI.erase(ins.dst);
                continue;
            }
            if (ins.op == OpCode::LoadLocal) {
                if (const auto lit = locConstF.find(static_cast<uint16_t>(ins.imm)); lit != locConstF.end()) {
                    foldToF(ins, ins.dst, lit->second, true);
                    continue;
                }
            }
            if (ins.op == OpCode::LoadLocalI) {
                if (const auto lit = locConstI.find(static_cast<uint16_t>(ins.imm)); lit != locConstI.end()) {
                    foldToI(ins, ins.dst, lit->second, true);
                    continue;
                }
            }
            if (ins.op == OpCode::LoadSysVarF && (ins.imm == 4 || ins.imm == 5 || ins.imm == 8 || ins.imm == 9)) {
                double sv = 2.71828182845904523536;
                if (ins.imm == 4) sv = kPi;
                else if (ins.imm == 5) sv = 2.0 * kPi;
                else if (ins.imm == 8) sv = 0.5 * kPi;
                if (ins.dst < cf.size()) cf[ins.dst] = {true, sv};
                continue;
            }

            if (ins.op == OpCode::Move && ins.a < cf.size() && cf[ins.a].known) {
                foldToF(ins, ins.dst, cf[ins.a].value, true);
                continue;
            }
            if (ins.op == OpCode::MoveI && ins.a < ci.size() && ci[ins.a].known) {
                foldToI(ins, ins.dst, ci[ins.a].value, true);
                continue;
            }

            // Unary float fold
            if (ins.a < cf.size() && cf[ins.a].known) {
                double out = 0.0;
                if (tryEvalPureUnaryF(ins.op, cf[ins.a].value, out)) {
                    foldToF(ins, ins.dst, out, true);
                    continue;
                }
                if (ins.op == OpCode::FloatToInt && std::isfinite(cf[ins.a].value)) {
                    foldToI(ins, ins.dst, static_cast<int64_t>(cf[ins.a].value), true);
                    continue;
                }
            }

            // Conversion / Unary int fold
            if (ins.a < ci.size() && ci[ins.a].known) {
                if (ins.op == OpCode::IntToFloat) {
                    foldToF(ins, ins.dst, static_cast<double>(ci[ins.a].value), true);
                    continue;
                }
                if (ins.op == OpCode::NegI) {
                    foldToI(ins, ins.dst, -ci[ins.a].value, true);
                    continue;
                }
                if (ins.op == OpCode::BitNot) {
                    foldToI(ins, ins.dst, ~ci[ins.a].value, true);
                    continue;
                }
                if (ins.op == OpCode::LogicalNot) {
                    foldToI(ins, ins.dst, ci[ins.a].value == 0 ? 1 : 0, true);
                    continue;
                }
            }
            if (ins.op == OpCode::ToBool) {
                if (ins.flags != 0 && ins.a < ci.size() && ci[ins.a].known) {
                    foldToI(ins, ins.dst, ci[ins.a].value != 0 ? 1 : 0, true);
                    continue;
                }
                if (ins.flags == 0 && ins.a < cf.size() && cf[ins.a].known) {
                    foldToI(ins, ins.dst, cf[ins.a].value != 0.0 ? 1 : 0, true);
                    continue;
                }
            }

            // Binary float constant folding + strength reduction
            const bool aFK = (ins.a < cf.size() && cf[ins.a].known);
            const bool bFK = (ins.b < cf.size() && cf[ins.b].known);
            if (aFK && bFK) {
                double out = 0.0;
                if (tryEvalPureBinaryF(ins.op, cf[ins.a].value, cf[ins.b].value, out)) {
                    foldToF(ins, ins.dst, out, true);
                    continue;
                }
                if (ins.op >= OpCode::EqF && ins.op <= OpCode::GeF) {
                    const double av = cf[ins.a].value, bv = cf[ins.b].value;
                    int64_t cmp = 0;
                    if (ins.op == OpCode::EqF) cmp = (av == bv) ? 1 : 0;
                    else if (ins.op == OpCode::NeqF) cmp = (av != bv) ? 1 : 0;
                    else if (ins.op == OpCode::LtF) cmp = (av < bv) ? 1 : 0;
                    else if (ins.op == OpCode::LeF) cmp = (av <= bv) ? 1 : 0;
                    else if (ins.op == OpCode::GtF) cmp = (av > bv) ? 1 : 0;
                    else if (ins.op == OpCode::GeF) cmp = (av >= bv) ? 1 : 0;
                    foldToI(ins, ins.dst, cmp, true);
                    continue;
                }
            } else {
                // Algebraic identities & strength reductions (float)
                if (ins.op == OpCode::AddF) {
                    if (bFK && cf[ins.b].value == 0.0) {
                        ins.op = OpCode::Move; ins.b = 0; ++prog.optStats.strengthReduced; changed = true;
                        if (ins.dst < cf.size()) cf[ins.dst].known = false;
                        continue;
                    }
                    if (aFK && cf[ins.a].value == 0.0) {
                        ins.op = OpCode::Move; ins.a = ins.b; ins.b = 0; ++prog.optStats.strengthReduced; changed = true;
                        if (ins.dst < cf.size()) cf[ins.dst].known = false;
                        continue;
                    }
                } else if (ins.op == OpCode::SubF) {
                    if (bFK && cf[ins.b].value == 0.0) {
                        ins.op = OpCode::Move; ins.b = 0; ++prog.optStats.strengthReduced; changed = true;
                        if (ins.dst < cf.size()) cf[ins.dst].known = false;
                        continue;
                    }
                    if (ins.a == ins.b) {
                        foldToF(ins, ins.dst, 0.0, false);
                        continue;
                    }
                } else if (ins.op == OpCode::MulF) {
                    if ((bFK && cf[ins.b].value == 0.0) || (aFK && cf[ins.a].value == 0.0)) {
                        foldToF(ins, ins.dst, 0.0, false);
                        continue;
                    }
                    if (bFK && cf[ins.b].value == 1.0) {
                        ins.op = OpCode::Move; ins.b = 0; ++prog.optStats.strengthReduced; changed = true;
                        if (ins.dst < cf.size()) cf[ins.dst].known = false;
                        continue;
                    }
                    if (aFK && cf[ins.a].value == 1.0) {
                        ins.op = OpCode::Move; ins.a = ins.b; ins.b = 0; ++prog.optStats.strengthReduced; changed = true;
                        if (ins.dst < cf.size()) cf[ins.dst].known = false;
                        continue;
                    }
                    if (bFK && cf[ins.b].value == -1.0) {
                        ins.op = OpCode::NegF; ins.b = 0; ++prog.optStats.strengthReduced; changed = true;
                        if (ins.dst < cf.size()) cf[ins.dst].known = false;
                        continue;
                    }
                    if (aFK && cf[ins.a].value == -1.0) {
                        ins.op = OpCode::NegF; ins.a = ins.b; ins.b = 0; ++prog.optStats.strengthReduced; changed = true;
                        if (ins.dst < cf.size()) cf[ins.dst].known = false;
                        continue;
                    }
                } else if (ins.op == OpCode::DivF && bFK) {
                    if (cf[ins.b].value == 1.0) {
                        ins.op = OpCode::Move; ins.b = 0; ++prog.optStats.strengthReduced; changed = true;
                        if (ins.dst < cf.size()) cf[ins.dst].known = false;
                        continue;
                    }
                    if (std::abs(cf[ins.b].value) > 1.0e-12 && std::isfinite(1.0 / cf[ins.b].value)) {
                        // Emit reciprocal as constant in ins.b's register? We cannot inject extra instruction in-place safely without breaking PCs,
                        // UNLESS the preceding op is the sole LoadConstF defining ins.b! Wait — updating constFloatPool ONLY if that const is NOT shared!
                        // Wait: only convert if ins.b is defined by immediate predecessor LoadConstF and not reused, OR skip in-place rewrite if shared.
                    }
                } else if (ins.op == OpCode::Pow && bFK) {
                    if (cf[ins.b].value == 0.0) {
                        foldToF(ins, ins.dst, 1.0, false);
                        continue;
                    }
                    if (cf[ins.b].value == 0.5) {
                        ins.op = OpCode::Sqrt; ins.b = 0; ++prog.optStats.strengthReduced; changed = true;
                        if (ins.dst < cf.size()) cf[ins.dst].known = false;
                        continue;
                    }
                }
            }

            // Binary int fold & strength reduce
            const bool aIK = (ins.a < ci.size() && ci[ins.a].known);
            const bool bIK = (ins.b < ci.size() && ci[ins.b].known);
            if (aIK && bIK) {
                int64_t out = 0;
                if (tryEvalPureBinaryI(ins.op, ci[ins.a].value, ci[ins.b].value, out)) {
                    foldToI(ins, ins.dst, out, true);
                    continue;
                }
            } else {
                if (ins.op == OpCode::AddI) {
                    if (bIK && ci[ins.b].value == 0) {
                        ins.op = OpCode::MoveI; ins.b = 0; ++prog.optStats.strengthReduced; changed = true;
                        if (ins.dst < ci.size()) ci[ins.dst].known = false;
                        continue;
                    }
                    if (aIK && ci[ins.a].value == 0) {
                        ins.op = OpCode::MoveI; ins.a = ins.b; ins.b = 0; ++prog.optStats.strengthReduced; changed = true;
                        if (ins.dst < ci.size()) ci[ins.dst].known = false;
                        continue;
                    }
                } else if (ins.op == OpCode::SubI && bIK && ci[ins.b].value == 0) {
                    ins.op = OpCode::MoveI; ins.b = 0; ++prog.optStats.strengthReduced; changed = true;
                    if (ins.dst < ci.size()) ci[ins.dst].known = false;
                    continue;
                } else if (ins.op == OpCode::MulI) {
                    if ((bIK && ci[ins.b].value == 0) || (aIK && ci[ins.a].value == 0)) {
                        foldToI(ins, ins.dst, 0, false);
                        continue;
                    }
                    if (bIK && ci[ins.b].value == 1) {
                        ins.op = OpCode::MoveI; ins.b = 0; ++prog.optStats.strengthReduced; changed = true;
                        if (ins.dst < ci.size()) ci[ins.dst].known = false;
                        continue;
                    }
                }
            }

            // Packed 3-arg constant folding (ClampF/MixF/SmoothstepF/WrapF/FoldF)
            if ((ins.op == OpCode::ClampF || ins.op == OpCode::MixF || ins.op == OpCode::SmoothstepF
                 || ins.op == OpCode::WrapF || ins.op == OpCode::FoldF)
                && static_cast<size_t>(ins.a + 2) < cf.size()
                && cf[ins.a].known && cf[ins.a + 1].known && cf[ins.a + 2].known)
            {
                const double x0 = cf[ins.a].value;
                const double x1 = cf[ins.a + 1].value;
                const double x2 = cf[ins.a + 2].value;
                double out = 0.0;
                if (ins.op == OpCode::ClampF) {
                    out = std::clamp(x0, std::min(x1, x2), std::max(x1, x2));
                } else if (ins.op == OpCode::MixF) {
                    out = x0 + (x1 - x0) * x2;
                } else if (ins.op == OpCode::SmoothstepF) {
                    const double t = std::clamp((x2 - x0) / std::max(1.0e-12, x1 - x0), 0.0, 1.0);
                    out = t * t * (3.0 - 2.0 * t);
                } else if (ins.op == OpCode::WrapF) {
                    out = wrapRangeOpt(x0, x1, x2);
                } else {
                    out = foldRangeOpt(x0, x1, x2);
                }
                if (std::isfinite(out)) {
                    foldToF(ins, ins.dst, out, true);
                    continue;
                }
            }

            // SelectF / SelectI constant condition folding
            if (ins.op == OpCode::SelectF && ins.imm < ci.size() && ci[ins.imm].known) {
                ins.op = OpCode::Move;
                ins.a = (ci[ins.imm].value != 0) ? ins.a : ins.b;
                ins.b = 0;
                ins.imm = 0;
                ++prog.optStats.strengthReduced;
                changed = true;
                if (ins.a < cf.size() && cf[ins.a].known) {
                    foldToF(ins, ins.dst, cf[ins.a].value, true);
                    continue;
                }
            }
            if (ins.op == OpCode::SelectI && ins.imm < ci.size() && ci[ins.imm].known) {
                ins.op = OpCode::MoveI;
                ins.a = (ci[ins.imm].value != 0) ? ins.a : ins.b;
                ins.b = 0;
                ins.imm = 0;
                ++prog.optStats.strengthReduced;
                changed = true;
                if (ins.a < ci.size() && ci[ins.a].known) {
                    foldToI(ins, ins.dst, ci[ins.a].value, true);
                    continue;
                }
            }

            // Constant branch folding
            if ((ins.op == OpCode::JumpIfFalse || ins.op == OpCode::JumpIfTrue) && ins.a < ci.size() && ci[ins.a].known) {
                const bool cond = (ci[ins.a].value != 0);
                const bool takeJump = (ins.op == OpCode::JumpIfFalse) ? !cond : cond;
                if (takeJump) {
                    ins.op = OpCode::Jump;
                    ins.a = 0;
                    ins.b = 0;
                } else {
                    ins = Instruction{};
                }
                ++prog.optStats.branchesFolded;
                changed = true;
                continue;
            }

            if (eff.writesDst) {
                if (eff.dstIsInt && ins.dst < ci.size()) ci[ins.dst].known = false;
                if (!eff.dstIsInt && ins.dst < cf.size()) cf[ins.dst].known = false;
            }
        }
    });

    // Safe DivF -> MulF reciprocal when divisor LoadConstF immediately precedes DivF or is uniquely known:
    // Actually we CAN optimize `DivF` cleanly when predecessor instruction `pc-1` is `LoadConstF` into `ins.b` (with constant c != 0)
    // and we rewrite that `LoadConstF` if nothing reads `ins.b` later? Better: keep a simple peephole:
    // If `code[pc-1]` is `LoadConstF dst=R, imm=K` and `code[pc]` is `DivF dst=D, a=X, b=R` (with `X != R`, not a leader at `pc`),
    // we can duplicate-rewrite `code[pc-1].imm = internFloatConstOpt(prog, 1.0 / c)` ONLY if `R == D` OR `R` is overwritten right after.
    // Checking `R == D` or dead in same block is 100% sound! Let's do that exact case!
    for (size_t pc = 1; pc < code.size(); ++pc) {
        if (leaders[pc] != 0) continue;
        auto& prev = code[pc - 1];
        auto& cur = code[pc];
        if (prev.op == OpCode::LoadConstF && cur.op == OpCode::DivF
            && cur.b == prev.dst && cur.a != prev.dst && cur.dst == prev.dst
            && prev.imm < prog.constFloatPool.size())
        {
            const double c = prog.constFloatPool[prev.imm];
            if (std::abs(c) > 1.0e-12 && c != 1.0 && std::isfinite(1.0 / c)) {
                prev.imm = internFloatConstOpt(prog, 1.0 / c);
                cur.op = OpCode::MulF;
                ++prog.optStats.strengthReduced;
                changed = true;
            }
        }
    }

    return changed;
}

bool passCopyPropAndLocalCse(DatitBytecodeProgram& prog, const std::vector<uint8_t>& leaders)
{
    bool changed = false;
    auto& code = prog.code;
    const size_t numF = std::max<size_t>(64, prog.maxFloatRegisters);
    const size_t numI = std::max<size_t>(64, prog.maxIntRegisters);

    std::vector<uint16_t> aliasF(numF);
    std::vector<uint16_t> aliasI(numI);
    std::vector<uint32_t> verF(numF, 0);
    std::vector<uint32_t> verI(numI, 0);

    forEachBasicBlock(leaders, code.size(), [&](size_t start, size_t end) {
        for (size_t r = 0; r < numF; ++r) { aliasF[r] = static_cast<uint16_t>(r); verF[r] = 1; }
        for (size_t r = 0; r < numI; ++r) { aliasI[r] = static_cast<uint16_t>(r); verI[r] = 1; }
        uint32_t nextVer = 2;

        struct CseVal { uint16_t dst; uint32_t dstVer; uint32_t verA; uint32_t verB; bool aInt; bool bInt; };
        std::unordered_map<ExprKey, CseVal, ExprKeyHash> cseMap;

        for (size_t pc = start; pc < end; ++pc) {
            Instruction& ins = code[pc];
            if (ins.op == OpCode::Nop) continue;

            const auto eff = describeInstruction(ins, prog);

            // Rewrite scalar source operands using active copy aliases
            if (!eff.usesPackedArgs) {
                if (eff.canRewriteA && eff.numReads >= 1) {
                    const RegRef r = eff.reads[0];
                    if (r.isInt && r.reg < aliasI.size() && aliasI[r.reg] != ins.a) {
                        ins.a = aliasI[r.reg];
                        ++prog.optStats.copiesPropagated;
                        changed = true;
                    } else if (!r.isInt && r.reg < aliasF.size() && aliasF[r.reg] != ins.a) {
                        ins.a = aliasF[r.reg];
                        ++prog.optStats.copiesPropagated;
                        changed = true;
                    }
                }
                if (eff.canRewriteB && eff.numReads >= 2) {
                    const RegRef r = eff.reads[1];
                    if (r.isInt && r.reg < aliasI.size() && aliasI[r.reg] != ins.b) {
                        ins.b = aliasI[r.reg];
                        ++prog.optStats.copiesPropagated;
                        changed = true;
                    } else if (!r.isInt && r.reg < aliasF.size() && aliasF[r.reg] != ins.b) {
                        ins.b = aliasF[r.reg];
                        ++prog.optStats.copiesPropagated;
                        changed = true;
                    }
                }
                if (eff.canRewriteImmReg && ins.imm < aliasI.size() && aliasI[ins.imm] != ins.imm) {
                    ins.imm = aliasI[ins.imm];
                    ++prog.optStats.copiesPropagated;
                    changed = true;
                }
            }

            // Snapshot pre-write operand versions BEFORE invalidating ins.dst!
            uint32_t preVA = 0, preVB = 0;
            bool preEligible = false;
            bool preLoadEligible = false;
            ExprKey cseKey{};
            if (isLoadCseOp(ins.op)) {
                preLoadEligible = true;
                cseKey = ExprKey{static_cast<uint8_t>(ins.op), ins.flags, 0u, 0u, ins.imm};
                if (const auto cit = cseMap.find(cseKey); cit != cseMap.end()) {
                    const CseVal& cv = cit->second;
                    const uint32_t curDstV = eff.dstIsInt
                        ? (cv.dst < verI.size() ? verI[cv.dst] : 0)
                        : (cv.dst < verF.size() ? verF[cv.dst] : 0);
                    if (cv.dstVer == curDstV) {
                        ins.op = eff.dstIsInt ? OpCode::MoveI : OpCode::Move;
                        ins.flags = 0;
                        ins.a = cv.dst;
                        ins.b = 0;
                        ins.imm = 0;
                        preLoadEligible = false;
                        ++prog.optStats.cseEliminated;
                        changed = true;
                    }
                }
            } else if (isCseEligibleOp(ins.op)) {
                preEligible = true;
                cseKey = ExprKey{static_cast<uint8_t>(ins.op), ins.flags, ins.a, ins.b, 0u};
                normalizeCommutativeKey(cseKey);
                const bool aInt = (eff.numReads >= 1) ? eff.reads[0].isInt : false;
                const bool bInt = (eff.numReads >= 2) ? eff.reads[1].isInt : false;
                preVA = (eff.numReads >= 1)
                    ? (aInt ? (cseKey.a < verI.size() ? verI[cseKey.a] : 0) : (cseKey.a < verF.size() ? verF[cseKey.a] : 0))
                    : 0;
                preVB = (eff.numReads >= 2)
                    ? (bInt ? (cseKey.b < verI.size() ? verI[cseKey.b] : 0) : (cseKey.b < verF.size() ? verF[cseKey.b] : 0))
                    : 0;

                if (const auto cit = cseMap.find(cseKey); cit != cseMap.end()) {
                    const CseVal& cv = cit->second;
                    const uint32_t curDstV = eff.dstIsInt
                        ? (cv.dst < verI.size() ? verI[cv.dst] : 0)
                        : (cv.dst < verF.size() ? verF[cv.dst] : 0);
                    if (cv.dstVer == curDstV && cv.verA == preVA && cv.verB == preVB) {
                        ins.op = eff.dstIsInt ? OpCode::MoveI : OpCode::Move;
                        ins.flags = 0;
                        ins.a = cv.dst;
                        ins.b = 0;
                        ins.imm = 0;
                        preEligible = false;
                        ++prog.optStats.cseEliminated;
                        changed = true;
                    }
                }
            }

            if (ins.op == OpCode::StoreLocal)
                cseMap.erase(ExprKey{static_cast<uint8_t>(OpCode::LoadLocal), 0, 0u, 0u, ins.dst});
            else if (ins.op == OpCode::StoreLocalI)
                cseMap.erase(ExprKey{static_cast<uint8_t>(OpCode::LoadLocalI), 0, 0u, 0u, ins.dst});
            else if (ins.op == OpCode::StoreSpectralVar)
                cseMap.erase(ExprKey{static_cast<uint8_t>(OpCode::LoadSpectralVar), 0, 0u, 0u, ins.dst});
            else if (ins.op == OpCode::CallFn) {
                cseMap.erase(ExprKey{static_cast<uint8_t>(OpCode::LoadSpectralVar), 0, 0u, 0u, 3u});
                cseMap.erase(ExprKey{static_cast<uint8_t>(OpCode::LoadSpectralVar), 0, 0u, 0u, 4u});
            }

            // Invalidate aliases pointing TO overwritten dst & update dst version
            if (eff.writesDst) {
                if (eff.dstIsInt && ins.dst < aliasI.size()) {
                    for (size_t r = 0; r < numI; ++r) {
                        if (aliasI[r] == ins.dst) aliasI[r] = static_cast<uint16_t>(r);
                    }
                    verI[ins.dst] = nextVer++;
                    if (ins.op == OpCode::MoveI && ins.a < aliasI.size()) {
                        aliasI[ins.dst] = aliasI[ins.a];
                        if (ins.dst == ins.a) {
                            ins = Instruction{};
                            changed = true;
                            continue;
                        }
                    } else {
                        aliasI[ins.dst] = ins.dst;
                    }
                } else if (!eff.dstIsInt && ins.dst < aliasF.size()) {
                    for (size_t r = 0; r < numF; ++r) {
                        if (aliasF[r] == ins.dst) aliasF[r] = static_cast<uint16_t>(r);
                    }
                    verF[ins.dst] = nextVer++;
                    if (ins.op == OpCode::Move && ins.a < aliasF.size()) {
                        aliasF[ins.dst] = aliasF[ins.a];
                        if (ins.dst == ins.a) {
                            ins = Instruction{};
                            changed = true;
                            continue;
                        }
                    } else {
                        aliasF[ins.dst] = ins.dst;
                    }
                }
            }

            if (preEligible || preLoadEligible) {
                const uint32_t curDstV = eff.dstIsInt
                    ? (ins.dst < verI.size() ? verI[ins.dst] : 0)
                    : (ins.dst < verF.size() ? verF[ins.dst] : 0);
                cseMap[cseKey] = CseVal{ins.dst, curDstV, preVA, preVB, false, false};
            }
        }
    });

    return changed;
}

bool passControlFlowSimplify(DatitBytecodeProgram& prog)
{
    bool changed = false;
    auto& code = prog.code;
    const uint32_t n = static_cast<uint32_t>(code.size());
    if (n == 0) return false;

    for (uint32_t i = 0; i < n; ++i) {
        auto& ins = code[i];
        if ((ins.op == OpCode::Move || ins.op == OpCode::MoveI) && ins.dst == ins.a) {
            ins = Instruction{};
            changed = true;
            continue;
        }
        if (ins.op == OpCode::Jump || ins.op == OpCode::JumpIfFalse || ins.op == OpCode::JumpIfTrue) {
            uint32_t target = ins.imm;
            for (int hop = 0; hop < 16 && target < n; ++hop) {
                if (code[target].op == OpCode::Nop && target + 1 < n) {
                    ++target;
                } else if (code[target].op == OpCode::Jump && code[target].imm != target) {
                    target = code[target].imm;
                } else {
                    break;
                }
            }
            if (target != ins.imm) {
                ins.imm = target;
                changed = true;
            }
            if (ins.op == OpCode::Jump && ins.imm == i + 1) {
                ins = Instruction{};
                ++prog.optStats.branchesFolded;
                changed = true;
            }
        }
    }

    // Reachability walk across all program stage/function/spectral/feed entries
    std::vector<uint8_t> reachable(n, 0);
    std::vector<uint32_t> work;
    auto seedRange = [&](const CodeRange& r) {
        if (r.endPc > r.beginPc && r.beginPc < n)
            work.push_back(r.beginPc);
    };
    seedRange(prog.initRange);
    seedRange(prog.controlRange);
    seedRange(prog.sampleRange);
    seedRange(prog.latencyRange);
    for (const auto& f : prog.functions) seedRange(f.code);
    for (const auto& s : prog.spectralDecls) seedRange(s.bodyRange);
    for (const auto& fd : prog.feeds) seedRange(fd.bodyRange);

    auto findContainingEnd = [&](uint32_t pc) -> uint32_t {
        auto check = [&](const CodeRange& r, uint32_t& best) {
            if (pc >= r.beginPc && pc < r.endPc) best = std::max(best, r.endPc);
        };
        uint32_t best = 0;
        check(prog.initRange, best);
        check(prog.controlRange, best);
        check(prog.sampleRange, best);
        check(prog.latencyRange, best);
        for (const auto& f : prog.functions) check(f.code, best);
        for (const auto& s : prog.spectralDecls) check(s.bodyRange, best);
        for (const auto& fd : prog.feeds) check(fd.bodyRange, best);
        return std::min(best, n);
    };

    while (!work.empty()) {
        uint32_t pc = work.back();
        work.pop_back();
        const uint32_t endPc = findContainingEnd(pc);
        while (pc < endPc && !reachable[pc]) {
            reachable[pc] = 1;
            const auto& ins = code[pc];
            if (ins.op == OpCode::Jump) {
                if (ins.imm < n && !reachable[ins.imm]) work.push_back(ins.imm);
                break;
            }
            if (ins.op == OpCode::JumpIfFalse || ins.op == OpCode::JumpIfTrue
                || ins.op == OpCode::LoopGuardStep || ins.op == OpCode::SharedLoopTick)
            {
                if (ins.imm < n && !reachable[ins.imm]) work.push_back(ins.imm);
            }
            if (ins.op == OpCode::RetVal || ins.op == OpCode::RetValI || ins.op == OpCode::RetVoid || ins.op == OpCode::Trap)
                break;
            ++pc;
        }
    }

    for (uint32_t i = 0; i < n; ++i) {
        if (!reachable[i] && code[i].op != OpCode::Nop) {
            code[i] = Instruction{};
            ++prog.optStats.dceEliminated;
            changed = true;
        }
    }

    return changed;
}

bool passIntraBlockDce(DatitBytecodeProgram& prog, const std::vector<uint8_t>& leaders)
{
    bool changed = false;
    auto& code = prog.code;
    const size_t numF = std::max<size_t>(64, prog.maxFloatRegisters);
    const size_t numI = std::max<size_t>(64, prog.maxIntRegisters);

    std::vector<uint8_t> liveF(numF, 1);
    std::vector<uint8_t> liveI(numI, 1);

    forEachBasicBlock(leaders, code.size(), [&](size_t start, size_t end) {
        // Conservatively treat all registers as potentially live at block exit
        std::fill(liveF.begin(), liveF.end(), 1);
        std::fill(liveI.begin(), liveI.end(), 1);

        for (size_t rev = end; rev > start; --rev) {
            const size_t pc = rev - 1;
            Instruction& ins = code[pc];
            if (ins.op == OpCode::Nop) continue;

            const auto eff = describeInstruction(ins, prog);
            if (!eff.hasSideEffect && eff.writesDst) {
                const bool isLive = eff.dstIsInt
                    ? (ins.dst < liveI.size() ? liveI[ins.dst] != 0 : true)
                    : (ins.dst < liveF.size() ? liveF[ins.dst] != 0 : true);
                if (!isLive) {
                    ins = Instruction{};
                    ++prog.optStats.dceEliminated;
                    changed = true;
                    continue;
                }
            }

            if (eff.writesDst) {
                if (eff.dstIsInt && ins.dst < liveI.size()) liveI[ins.dst] = 0;
                if (!eff.dstIsInt && ins.dst < liveF.size()) liveF[ins.dst] = 0;
            }
            for (uint8_t ri = 0; ri < eff.numReads; ++ri) {
                const RegRef r = eff.reads[ri];
                if (r.isInt && r.reg < liveI.size()) liveI[r.reg] = 1;
                if (!r.isInt && r.reg < liveF.size()) liveF[r.reg] = 1;
            }
        }
    });

    return changed;
}

uint32_t compactNopsAndRemapPcs(DatitBytecodeProgram& prog)
{
    const size_t n = prog.code.size();
    if (n == 0) return 0;

    std::vector<uint32_t> oldToNew(n + 1, 0);
    std::vector<Instruction> newCode;
    std::vector<SourceSpan> newSpans;
    newCode.reserve(n);
    newSpans.reserve(n);

    uint32_t removed = 0;
    for (size_t i = 0; i < n; ++i) {
        oldToNew[i] = static_cast<uint32_t>(newCode.size());
        if (prog.code[i].op == OpCode::Nop) {
            ++removed;
            continue;
        }
        newCode.push_back(prog.code[i]);
        newSpans.push_back(i < prog.pcToSpan.size() ? prog.pcToSpan[i] : SourceSpan{});
    }
    oldToNew[n] = static_cast<uint32_t>(newCode.size());

    if (removed == 0)
        return 0;

    auto remapPc = [&](uint32_t pc) -> uint32_t {
        return oldToNew[std::min<size_t>(pc, n)];
    };
    auto remapRange = [&](CodeRange& r) {
        r.beginPc = remapPc(r.beginPc);
        r.endPc = remapPc(r.endPc);
    };

    remapRange(prog.initRange);
    remapRange(prog.controlRange);
    remapRange(prog.sampleRange);
    remapRange(prog.latencyRange);
    for (auto& f : prog.functions) remapRange(f.code);
    for (auto& s : prog.spectralDecls) remapRange(s.bodyRange);
    for (auto& fd : prog.feeds) remapRange(fd.bodyRange);

    for (auto& ins : newCode) {
        if (ins.op == OpCode::Jump || ins.op == OpCode::JumpIfFalse || ins.op == OpCode::JumpIfTrue
            || ins.op == OpCode::LoopGuardStep || ins.op == OpCode::SharedLoopTick)
        {
            ins.imm = remapPc(ins.imm);
        }
    }

    prog.code = std::move(newCode);
    prog.pcToSpan = std::move(newSpans);
    return removed;
}

} // namespace plugit::core::datit::opt_detail
