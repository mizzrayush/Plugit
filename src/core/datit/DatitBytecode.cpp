#include "plugit/core/datit/DatitBytecode.h"
#include <iomanip>
#include <sstream>

namespace plugit::core::datit {

std::string_view opcodeName(OpCode op) noexcept
{
    switch (op) {
    case OpCode::Nop:             return "NOP";
    case OpCode::LoadConstF:      return "LOAD_CF";
    case OpCode::LoadConstI:      return "LOAD_CI";
    case OpCode::LoadConstB:      return "LOAD_CB";
    case OpCode::Move:            return "MOV_F";
    case OpCode::MoveI:           return "MOV_I";
    case OpCode::LoadParam:       return "LD_PARAM";
    case OpCode::LoadPortIn:      return "LD_IN";
    case OpCode::StorePortOut:    return "ST_OUT";
    case OpCode::LoadLocal:       return "LD_LOC_F";
    case OpCode::StoreLocal:      return "ST_LOC_F";
    case OpCode::LoadLocalI:      return "LD_LOC_I";
    case OpCode::StoreLocalI:     return "ST_LOC_I";
    case OpCode::LoadState:       return "LD_STATE_F";
    case OpCode::StoreState:      return "ST_STATE_F";
    case OpCode::LoadStateI:      return "LD_STATE_I";
    case OpCode::StoreStateI:     return "ST_STATE_I";
    case OpCode::LoadHistoryPrev: return "LD_PREV";
    case OpCode::StoreHistory:    return "ST_HIST";
    case OpCode::LoadSysVarF:     return "LD_SYS_F";
    case OpCode::LoadSysVarI:     return "LD_SYS_I";
    case OpCode::LoadStructField: return "LD_FIELD";
    case OpCode::StoreStructField:return "ST_FIELD";
    case OpCode::AddF:            return "ADD_F";
    case OpCode::SubF:            return "SUB_F";
    case OpCode::MulF:            return "MUL_F";
    case OpCode::DivF:            return "DIV_F";
    case OpCode::ModF:            return "MOD_F";
    case OpCode::NegF:            return "NEG_F";
    case OpCode::AddI:            return "ADD_I";
    case OpCode::SubI:            return "SUB_I";
    case OpCode::MulI:            return "MUL_I";
    case OpCode::DivI:            return "DIV_I";
    case OpCode::ModI:            return "MOD_I";
    case OpCode::NegI:            return "NEG_I";
    case OpCode::BitAnd:          return "BIT_AND";
    case OpCode::BitOr:           return "BIT_OR";
    case OpCode::BitXor:          return "BIT_XOR";
    case OpCode::Shl:             return "SHL";
    case OpCode::Shr:             return "SHR";
    case OpCode::BitNot:          return "BIT_NOT";
    case OpCode::IntToFloat:      return "I2F";
    case OpCode::FloatToInt:      return "F2I";
    case OpCode::ToBool:          return "TO_BOOL";
    case OpCode::LogicalNot:      return "NOT";
    case OpCode::EqF:             return "EQ_F";
    case OpCode::NeqF:            return "NEQ_F";
    case OpCode::LtF:             return "LT_F";
    case OpCode::LeF:             return "LE_F";
    case OpCode::GtF:             return "GT_F";
    case OpCode::GeF:             return "GE_F";
    case OpCode::EqI:             return "EQ_I";
    case OpCode::NeqI:            return "NEQ_I";
    case OpCode::LtI:             return "LT_I";
    case OpCode::LeI:             return "LE_I";
    case OpCode::GtI:             return "GT_I";
    case OpCode::GeI:             return "GE_I";
    case OpCode::SelectF:         return "SEL_F";
    case OpCode::SelectI:         return "SEL_I";
    case OpCode::Jump:            return "JMP";
    case OpCode::JumpIfFalse:     return "JMP_F";
    case OpCode::JumpIfTrue:      return "JMP_T";
    case OpCode::LoopGuardInit:   return "LOOP_INIT";
    case OpCode::LoopGuardStep:   return "LOOP_STEP";
    case OpCode::CallFn:          return "CALL";
    case OpCode::RetVal:          return "RET_F";
    case OpCode::RetValI:         return "RET_I";
    case OpCode::RetVoid:         return "RET_VOID";
    case OpCode::Trap:            return "TRAP";
    case OpCode::Sin:             return "SIN";
    case OpCode::Cos:             return "COS";
    case OpCode::Tan:             return "TAN";
    case OpCode::Asin:            return "ASIN";
    case OpCode::Acos:            return "ACOS";
    case OpCode::Atan:            return "ATAN";
    case OpCode::Atan2:           return "ATAN2";
    case OpCode::Sinh:            return "SINH";
    case OpCode::Cosh:            return "COSH";
    case OpCode::Tanh:            return "TANH";
    case OpCode::Exp:             return "EXP";
    case OpCode::Exp2:            return "EXP2";
    case OpCode::Log:             return "LOG";
    case OpCode::Log2:            return "LOG2";
    case OpCode::Log10:           return "LOG10";
    case OpCode::Pow:             return "POW";
    case OpCode::Sqrt:            return "SQRT";
    case OpCode::Abs:             return "ABS";
    case OpCode::Floor:           return "FLOOR";
    case OpCode::Ceil:            return "CEIL";
    case OpCode::Round:           return "ROUND";
    case OpCode::Trunc:           return "TRUNC";
    case OpCode::Fract:           return "FRACT";
    case OpCode::Sign:            return "SIGN";
    case OpCode::MinF:            return "MIN_F";
    case OpCode::MaxF:            return "MAX_F";
    case OpCode::ClampF:          return "CLAMP_F";
    case OpCode::MixF:            return "MIX_F";
    case OpCode::SmoothstepF:     return "SMOOTHSTEP";
    case OpCode::WrapF:           return "WRAP_F";
    case OpCode::FoldF:           return "FOLD_F";
    case OpCode::Mtof:            return "MTOF";
    case OpCode::Ftom:            return "FTOM";
    case OpCode::Dbtoa:           return "DBTOA";
    case OpCode::Atodb:           return "ATODB";
    case OpCode::Hypot:           return "HYPOT";
    case OpCode::MinI:            return "MIN_I";
    case OpCode::MaxI:            return "MAX_I";
    case OpCode::Z1Step:          return "Z1_STEP";
    case OpCode::Z1SetInit:       return "Z1_INIT";
    case OpCode::BufReadIdx:      return "BUF_RD_IDX";
    case OpCode::BufWriteIdx:     return "BUF_WR_IDX";
    case OpCode::TableReadIdx:    return "TBL_RD_IDX";
    case OpCode::BufReadWrap:     return "BUF_RD_WRAP";
    case OpCode::BufLookup:       return "BUF_LOOKUP";
    case OpCode::SharedBufRead:   return "SHD_RD_WRAP";
    case OpCode::SharedBufWrite:  return "SHD_WR_IDX";
    case OpCode::SharedBufLookup: return "SHD_LOOKUP";
    case OpCode::DelayWrite:      return "DLY_WRITE";
    case OpCode::DelayReadLin:    return "DLY_RD_LIN";
    case OpCode::DelayReadClamped:return "DLY_RD_CLAMP";
    case OpCode::DelayReadCubic:  return "DLY_RD_CUBIC";
    case OpCode::DelayTap:        return "DLY_TAP";
    case OpCode::SvfStep:         return "SVF_STEP";
    case OpCode::BiquadStep:      return "BIQUAD_STEP";
    case OpCode::OnePoleStep:     return "ONEPOLE_STEP";
    case OpCode::PhasorStep:      return "PHASOR_STEP";
    case OpCode::SlewStep:        return "SLEW_STEP";
    case OpCode::NoiseStep:       return "NOISE_STEP";
    case OpCode::SahStep:         return "SAH_STEP";
    case OpCode::DcBlockStep:     return "DCBLOCK_STEP";
    case OpCode::DeltaStep:       return "DELTA_STEP";
    case OpCode::CycleStep:       return "CYCLE_STEP";
    case OpCode::LowpassStep:     return "LOWPASS_STEP";
    case OpCode::HighpassStep:    return "HIGHPASS_STEP";
    case OpCode::SpectralStep:    return "SPECTRAL_STEP";
    case OpCode::LoadSpectralVar: return "LD_SPEC_VAR";
    case OpCode::StoreSpectralVar:return "ST_SPEC_VAR";
    case OpCode::StoreRetSlot:    return "ST_RET";
    case OpCode::LoadRetSlot:     return "LD_RET";
    case OpCode::SharedLoopTick:  return "LOOP_TICK";
    }
    return "UNKNOWN";
}

std::string DatitBytecodeProgram::disassemble() const
{
    std::ostringstream os;
    os << "; Datit Bytecode Program: \"" << meta.name << "\" (OS=" << meta.oversampleFactor << "x)\n";
    os << "; Ports: in=" << numInputPorts << " out=" << numOutputPorts
       << " Params=" << params.size() << " States=" << numScalarStateSlots
       << " Hist=" << numHistorySlots << " Z1=" << numZ1Slots
       << " Stateful=" << statefulSlots.size() << "\n";
    os << "; Stage init=[" << initRange.beginPc << ".." << initRange.endPc << ")"
       << " control=[" << controlRange.beginPc << ".." << controlRange.endPc << ")"
       << " sample=[" << sampleRange.beginPc << ".." << sampleRange.endPc << ")\n\n";

    for (uint32_t pc = 0; pc < static_cast<uint32_t>(code.size()); ++pc) {
        const auto& ins = code[pc];
        os << "  " << std::setw(4) << std::setfill('0') << pc << "  "
           << std::left << std::setw(14) << std::setfill(' ') << opcodeName(ins.op)
           << " dst=" << ins.dst << " a=" << ins.a << " b=" << ins.b << " imm=" << ins.imm;
        if (ins.op == OpCode::LoadConstF && ins.imm < constFloatPool.size())
            os << "  ; " << constFloatPool[ins.imm];
        else if (ins.op == OpCode::LoadConstI && ins.imm < constIntPool.size())
            os << "  ; " << constIntPool[ins.imm];
        os << "\n";
    }
    return os.str();
}

} // namespace plugit::core::datit
