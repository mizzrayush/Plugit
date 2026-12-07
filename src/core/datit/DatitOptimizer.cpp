#include "DatitOptimizerInternal.h"
#include <algorithm>
#include <cmath>

namespace plugit::core::datit {

namespace opt_detail {

uint32_t internFloatConstOpt(DatitBytecodeProgram& prog, double val)
{
    for (uint32_t i = 0; i < static_cast<uint32_t>(prog.constFloatPool.size()); ++i) {
        if (prog.constFloatPool[i] == val && std::signbit(prog.constFloatPool[i]) == std::signbit(val))
            return i;
    }
    const uint32_t idx = static_cast<uint32_t>(prog.constFloatPool.size());
    prog.constFloatPool.push_back(val);
    return idx;
}

uint32_t internIntConstOpt(DatitBytecodeProgram& prog, int64_t val)
{
    for (uint32_t i = 0; i < static_cast<uint32_t>(prog.constIntPool.size()); ++i) {
        if (prog.constIntPool[i] == val)
            return i;
    }
    const uint32_t idx = static_cast<uint32_t>(prog.constIntPool.size());
    prog.constIntPool.push_back(val);
    return idx;
}

OpEffectInfo describeInstruction(const Instruction& ins, const DatitBytecodeProgram& prog) noexcept
{
    OpEffectInfo info{};
    switch (ins.op) {
    case OpCode::Nop:
        break;
    case OpCode::LoadConstF:
    case OpCode::LoadParam:
    case OpCode::LoadPortIn:
    case OpCode::LoadLocal:
    case OpCode::LoadState:
    case OpCode::LoadHistoryPrev:
    case OpCode::LoadSysVarF:
    case OpCode::LoadRetSlot:
        info.writesDst = true;
        info.dstIsInt = false;
        break;
    case OpCode::LoadConstI:
    case OpCode::LoadConstB:
    case OpCode::LoadLocalI:
    case OpCode::LoadStateI:
    case OpCode::LoadSysVarI:
        info.writesDst = true;
        info.dstIsInt = true;
        break;
    case OpCode::LoadSpectralVar:
        info.writesDst = true;
        info.dstIsInt = (ins.imm == 0 || ins.imm == 1);
        break;
    case OpCode::Move:
        info.writesDst = true;
        info.dstIsInt = false;
        info.isPure = true;
        info.addRead(false, ins.a);
        info.canRewriteA = true;
        break;
    case OpCode::MoveI:
        info.writesDst = true;
        info.dstIsInt = true;
        info.isPure = true;
        info.addRead(true, ins.a);
        info.canRewriteA = true;
        break;
    case OpCode::StorePortOut:
    case OpCode::StoreLocal:
    case OpCode::StoreState:
    case OpCode::StoreHistory:
    case OpCode::StoreRetSlot:
    case OpCode::StoreSpectralVar:
        info.hasSideEffect = true;
        info.addRead(false, ins.a);
        info.canRewriteA = true;
        break;
    case OpCode::StoreLocalI:
    case OpCode::StoreStateI:
        info.hasSideEffect = true;
        info.addRead(true, ins.a);
        info.canRewriteA = true;
        break;
    case OpCode::LoadStructField:
        info.writesDst = true;
        info.dstIsInt = false;
        info.addRead(true, ins.b);
        break;
    case OpCode::StoreStructField:
        info.hasSideEffect = true;
        info.addRead(false, ins.a);
        info.canRewriteA = true;
        break;
    case OpCode::AddF:
    case OpCode::SubF:
    case OpCode::MulF:
    case OpCode::DivF:
    case OpCode::ModF:
    case OpCode::Atan2:
    case OpCode::Pow:
    case OpCode::Hypot:
    case OpCode::MinF:
    case OpCode::MaxF:
        info.writesDst = true;
        info.dstIsInt = false;
        info.isPure = true;
        info.addRead(false, ins.a);
        info.addRead(false, ins.b);
        info.canRewriteA = true;
        info.canRewriteB = true;
        break;
    case OpCode::NegF:
    case OpCode::Sin:
    case OpCode::Cos:
    case OpCode::Tan:
    case OpCode::Asin:
    case OpCode::Acos:
    case OpCode::Atan:
    case OpCode::Sinh:
    case OpCode::Cosh:
    case OpCode::Tanh:
    case OpCode::Exp:
    case OpCode::Exp2:
    case OpCode::Log:
    case OpCode::Log2:
    case OpCode::Log10:
    case OpCode::Sqrt:
    case OpCode::Abs:
    case OpCode::Floor:
    case OpCode::Ceil:
    case OpCode::Round:
    case OpCode::Trunc:
    case OpCode::Fract:
    case OpCode::Sign:
    case OpCode::Mtof:
    case OpCode::Ftom:
    case OpCode::Dbtoa:
    case OpCode::Atodb:
        info.writesDst = true;
        info.dstIsInt = false;
        info.isPure = true;
        info.addRead(false, ins.a);
        info.canRewriteA = true;
        break;
    case OpCode::AddI:
    case OpCode::SubI:
    case OpCode::MulI:
    case OpCode::DivI:
    case OpCode::ModI:
    case OpCode::BitAnd:
    case OpCode::BitOr:
    case OpCode::BitXor:
    case OpCode::Shl:
    case OpCode::Shr:
    case OpCode::MinI:
    case OpCode::MaxI:
        info.writesDst = true;
        info.dstIsInt = true;
        info.isPure = true;
        info.addRead(true, ins.a);
        info.addRead(true, ins.b);
        info.canRewriteA = true;
        info.canRewriteB = true;
        break;
    case OpCode::NegI:
    case OpCode::BitNot:
    case OpCode::LogicalNot:
        info.writesDst = true;
        info.dstIsInt = true;
        info.isPure = true;
        info.addRead(true, ins.a);
        info.canRewriteA = true;
        break;
    case OpCode::IntToFloat:
        info.writesDst = true;
        info.dstIsInt = false;
        info.isPure = true;
        info.addRead(true, ins.a);
        info.canRewriteA = true;
        break;
    case OpCode::FloatToInt:
        info.writesDst = true;
        info.dstIsInt = true;
        info.isPure = true;
        info.addRead(false, ins.a);
        info.canRewriteA = true;
        break;
    case OpCode::ToBool:
        info.writesDst = true;
        info.dstIsInt = true;
        info.isPure = true;
        info.addRead(ins.flags != 0, ins.a);
        info.canRewriteA = true;
        break;
    case OpCode::EqF:
    case OpCode::NeqF:
    case OpCode::LtF:
    case OpCode::LeF:
    case OpCode::GtF:
    case OpCode::GeF:
        info.writesDst = true;
        info.dstIsInt = true;
        info.isPure = true;
        info.addRead(false, ins.a);
        info.addRead(false, ins.b);
        info.canRewriteA = true;
        info.canRewriteB = true;
        break;
    case OpCode::EqI:
    case OpCode::NeqI:
    case OpCode::LtI:
    case OpCode::LeI:
    case OpCode::GtI:
    case OpCode::GeI:
        info.writesDst = true;
        info.dstIsInt = true;
        info.isPure = true;
        info.addRead(true, ins.a);
        info.addRead(true, ins.b);
        info.canRewriteA = true;
        info.canRewriteB = true;
        break;
    case OpCode::SelectF:
        info.writesDst = true;
        info.dstIsInt = false;
        info.isPure = true;
        info.addRead(false, ins.a);
        info.addRead(false, ins.b);
        info.addRead(true, static_cast<uint16_t>(ins.imm));
        info.canRewriteA = true;
        info.canRewriteB = true;
        info.canRewriteImmReg = true;
        break;
    case OpCode::SelectI:
        info.writesDst = true;
        info.dstIsInt = true;
        info.isPure = true;
        info.addRead(true, ins.a);
        info.addRead(true, ins.b);
        info.addRead(true, static_cast<uint16_t>(ins.imm));
        info.canRewriteA = true;
        info.canRewriteB = true;
        info.canRewriteImmReg = true;
        break;
    case OpCode::ClampF:
    case OpCode::MixF:
    case OpCode::SmoothstepF:
    case OpCode::WrapF:
    case OpCode::FoldF:
        info.writesDst = true;
        info.dstIsInt = false;
        info.isPure = true;
        info.usesPackedArgs = true;
        info.addRead(false, ins.a);
        info.addRead(false, static_cast<uint16_t>(ins.a + 1));
        info.addRead(false, static_cast<uint16_t>(ins.a + 2));
        break;
    case OpCode::Jump:
        info.isTerminator = true;
        info.hasSideEffect = true;
        break;
    case OpCode::JumpIfFalse:
    case OpCode::JumpIfTrue:
        info.isTerminator = true;
        info.hasSideEffect = true;
        info.addRead(true, ins.a);
        info.canRewriteA = true;
        break;
    case OpCode::LoopGuardInit:
        info.hasSideEffect = true;
        break;
    case OpCode::LoopGuardStep:
    case OpCode::SharedLoopTick:
        info.isTerminator = true;
        info.hasSideEffect = true;
        break;
    case OpCode::RetVal:
        info.isTerminator = true;
        info.hasSideEffect = true;
        info.addRead(false, ins.a);
        info.canRewriteA = true;
        break;
    case OpCode::RetValI:
        info.isTerminator = true;
        info.hasSideEffect = true;
        info.addRead(true, ins.a);
        info.canRewriteA = true;
        break;
    case OpCode::RetVoid:
    case OpCode::Trap:
        info.isTerminator = true;
        info.hasSideEffect = true;
        break;
    case OpCode::CallFn: {
        info.writesDst = true;
        info.dstIsInt = (ins.flags != 0);
        info.hasSideEffect = true;
        info.usesPackedArgs = true;
        if (ins.imm < prog.functions.size()) {
            uint16_t fOff = 0, iOff = 0;
            for (bool isInt : prog.functions[ins.imm].paramIsInt) {
                if (isInt) info.addRead(true, static_cast<uint16_t>(ins.b + iOff++));
                else       info.addRead(false, static_cast<uint16_t>(ins.a + fOff++));
            }
        }
        break;
    }
    case OpCode::Z1Step:
        info.writesDst = true;
        info.dstIsInt = false;
        info.hasSideEffect = true;
        info.addRead(false, ins.a);
        info.canRewriteA = true;
        if (ins.b != 0xFFFFu) {
            info.addRead(false, ins.b);
            info.canRewriteB = true;
        }
        break;
    case OpCode::Z1SetInit:
    case OpCode::DelayWrite:
        info.hasSideEffect = true;
        info.addRead(false, ins.a);
        info.canRewriteA = true;
        break;
    case OpCode::BufReadIdx:
    case OpCode::TableReadIdx:
    case OpCode::BufReadWrap:
    case OpCode::SharedBufRead:
        info.writesDst = true;
        info.dstIsInt = false;
        info.hasSideEffect = true;
        info.addRead(true, ins.a);
        info.canRewriteA = true;
        break;
    case OpCode::BufWriteIdx:
    case OpCode::SharedBufWrite:
        info.hasSideEffect = true;
        info.addRead(true, ins.a);
        info.addRead(false, ins.b);
        info.canRewriteA = true;
        info.canRewriteB = true;
        break;
    case OpCode::BufLookup:
    case OpCode::SharedBufLookup:
    case OpCode::DelayReadLin:
    case OpCode::DelayReadClamped:
    case OpCode::DelayReadCubic:
    case OpCode::DcBlockStep:
    case OpCode::DeltaStep:
    case OpCode::CycleStep:
    case OpCode::SpectralStep:
        info.writesDst = true;
        info.dstIsInt = false;
        info.hasSideEffect = true;
        info.addRead(false, ins.a);
        info.canRewriteA = true;
        break;
    case OpCode::OnePoleStep:
    case OpCode::LowpassStep:
    case OpCode::HighpassStep:
        info.writesDst = true;
        info.dstIsInt = false;
        info.hasSideEffect = true;
        info.addRead(false, ins.a);
        info.addRead(false, ins.b);
        info.canRewriteA = true;
        info.canRewriteB = true;
        break;
    case OpCode::PhasorStep:
    case OpCode::SahStep:
        info.writesDst = true;
        info.dstIsInt = false;
        info.hasSideEffect = true;
        info.addRead(false, ins.a);
        info.canRewriteA = true;
        if (ins.b != 0xFFFFu) {
            info.addRead(true, ins.b);
            info.canRewriteB = true;
        }
        break;
    case OpCode::NoiseStep:
        info.writesDst = true;
        info.dstIsInt = false;
        info.hasSideEffect = true;
        break;
    case OpCode::DelayTap:
    case OpCode::SlewStep:
        info.writesDst = true;
        info.dstIsInt = false;
        info.hasSideEffect = true;
        info.usesPackedArgs = true;
        info.addRead(false, ins.a);
        info.addRead(false, static_cast<uint16_t>(ins.a + 1));
        info.addRead(false, static_cast<uint16_t>(ins.a + 2));
        break;
    case OpCode::SvfStep:
        info.writesDst = true;
        info.dstIsInt = false;
        info.hasSideEffect = true;
        info.usesPackedArgs = true;
        info.addRead(false, ins.a);
        info.addRead(false, static_cast<uint16_t>(ins.a + 1));
        info.addRead(false, static_cast<uint16_t>(ins.a + 2));
        info.addRead(true, ins.b);
        break;
    case OpCode::BiquadStep:
        info.writesDst = true;
        info.dstIsInt = false;
        info.hasSideEffect = true;
        info.usesPackedArgs = true;
        info.addRead(false, ins.a);
        info.addRead(false, static_cast<uint16_t>(ins.a + 1));
        info.addRead(false, static_cast<uint16_t>(ins.a + 2));
        info.addRead(false, static_cast<uint16_t>(ins.a + 3));
        info.addRead(true, ins.b);
        break;
    }
    return info;
}

std::vector<uint8_t> computeBlockLeaders(const DatitBytecodeProgram& prog)
{
    const size_t n = prog.code.size();
    std::vector<uint8_t> leaders(n + 1, 0);
    if (n == 0)
        return leaders;

    auto mark = [&](uint32_t pc) {
        if (pc <= n)
            leaders[pc] = 1;
    };
    auto markRange = [&](const CodeRange& r) {
        if (r.endPc > r.beginPc) {
            mark(r.beginPc);
            mark(r.endPc);
        }
    };

    mark(0);
    mark(static_cast<uint32_t>(n));
    markRange(prog.initRange);
    markRange(prog.controlRange);
    markRange(prog.sampleRange);
    markRange(prog.latencyRange);
    for (const auto& f : prog.functions) markRange(f.code);
    for (const auto& s : prog.spectralDecls) markRange(s.bodyRange);
    for (const auto& fd : prog.feeds) markRange(fd.bodyRange);

    for (uint32_t i = 0; i < static_cast<uint32_t>(n); ++i) {
        const auto& ins = prog.code[i];
        switch (ins.op) {
        case OpCode::Jump:
        case OpCode::JumpIfFalse:
        case OpCode::JumpIfTrue:
        case OpCode::LoopGuardStep:
        case OpCode::SharedLoopTick:
            mark(ins.imm);
            mark(i + 1);
            break;
        case OpCode::RetVal:
        case OpCode::RetValI:
        case OpCode::RetVoid:
        case OpCode::Trap:
            mark(i + 1);
            break;
        default:
            break;
        }
    }
    return leaders;
}

} // namespace opt_detail

void DatitBytecodeOptimizer::optimize(DatitBytecodeProgram& program)
{
    program.optStats.originalOpCount = static_cast<uint32_t>(program.code.size());
    if (program.code.empty()) {
        program.optStats.finalOpCount = 0;
        return;
    }

    for (int round = 0; round < 3; ++round) {
        const auto leaders = opt_detail::computeBlockLeaders(program);
        bool changed = false;
        changed |= opt_detail::passConstFoldAndStrengthReduce(program, leaders);
        changed |= opt_detail::passCopyPropAndLocalCse(program, leaders);
        changed |= opt_detail::passControlFlowSimplify(program);
        changed |= opt_detail::passIntraBlockDce(program, leaders);
        if (!changed)
            break;
    }

    program.optStats.nopsCompacted += opt_detail::compactNopsAndRemapPcs(program);
    opt_detail::passControlFlowSimplify(program);
    program.optStats.nopsCompacted += opt_detail::compactNopsAndRemapPcs(program);
    program.optStats.finalOpCount = static_cast<uint32_t>(program.code.size());
}

} // namespace plugit::core::datit
