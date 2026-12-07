#include "plugit/core/datit/DatitCodegen.h"

namespace plugit::core::datit {

DatitCodegen::ValueLoc DatitCodegen::emitExpr(const Expr& expr)
{
    // Compile-time folded constants emit directly as single constant load
    if (expr.foldedConst) {
        if (expr.type.kind == TypeKind::Bool) {
            const uint16_t r = allocIntReg();
            emit(Instruction{OpCode::LoadConstB, 0, r, 0, 0, expr.foldedConst->asBool() ? 1u : 0u}, expr.span);
            return {true, r};
        }
        if (expr.type.kind == TypeKind::Int) {
            const uint16_t r = allocIntReg();
            emit(Instruction{OpCode::LoadConstI, 0, r, 0, 0, internIntConst(expr.foldedConst->asInt())}, expr.span);
            return {true, r};
        }
        if (expr.type.kind == TypeKind::Float) {
            const uint16_t r = allocFloatReg();
            emit(Instruction{OpCode::LoadConstF, 0, r, 0, 0, internFloatConst(expr.foldedConst->asFloat())}, expr.span);
            return {false, r};
        }
    }

    return std::visit([&](const auto& n) -> ValueLoc {
        using T = std::decay_t<decltype(n)>;
        if constexpr (std::is_same_v<T, LiteralExpr>) {
            if (n.value.kind == ConstValue::Kind::Bool) {
                const uint16_t r = allocIntReg();
                emit(Instruction{OpCode::LoadConstB, 0, r, 0, 0, n.value.boolVal ? 1u : 0u}, expr.span);
                return {true, r};
            }
            if (n.value.kind == ConstValue::Kind::Int) {
                const uint16_t r = allocIntReg();
                emit(Instruction{OpCode::LoadConstI, 0, r, 0, 0, internIntConst(n.value.intVal)}, expr.span);
                return {true, r};
            }
            const uint16_t r = allocFloatReg();
            emit(Instruction{OpCode::LoadConstF, 0, r, 0, 0, internFloatConst(n.value.floatVal)}, expr.span);
            return {false, r};
        } else if constexpr (std::is_same_v<T, IdentExpr>) {
            const bool isI = (expr.type.kind == TypeKind::Int || expr.type.kind == TypeKind::Bool);
            switch (n.resolvedKind) {
            case SymbolKind::Param: {
                const uint16_t r = allocFloatReg();
                emit(Instruction{OpCode::LoadParam, 0, r, 0, 0, n.resolvedSlot}, expr.span);
                return {false, r};
            }
            case SymbolKind::PortIn: {
                const uint16_t r = allocFloatReg();
                emit(Instruction{OpCode::LoadPortIn, 0, r, 0, 0, n.resolvedSlot}, expr.span);
                return {false, r};
            }
            case SymbolKind::Local: {
                if (const auto hIt = hoistedLocalToStateSlot_.find(n.resolvedSlot); hIt != hoistedLocalToStateSlot_.end()) {
                    const uint16_t r = isI ? allocIntReg() : allocFloatReg();
                    emit(Instruction{isI ? OpCode::LoadStateI : OpCode::LoadState, 0, r, 0, 0, hIt->second}, expr.span);
                    return {isI, r};
                }
                const uint16_t fSlot = static_cast<uint16_t>(localSlotToFlat_[n.resolvedSlot]);
                const uint16_t r = isI ? allocIntReg() : allocFloatReg();
                emit(Instruction{isI ? OpCode::LoadLocalI : OpCode::LoadLocal, 0, r, 0, 0, fSlot}, expr.span);
                return {isI, r};
            }
            case SymbolKind::SpectralVar: {
                const uint16_t r = isI ? allocIntReg() : allocFloatReg();
                emit(Instruction{OpCode::LoadSpectralVar, isI ? uint8_t{1} : uint8_t{0}, r, 0, 0, n.resolvedSlot}, expr.span);
                return {isI, r};
            }
            case SymbolKind::State: {
                const uint16_t fSlot = static_cast<uint16_t>(stateSlotToFlatOffset_[n.resolvedSlot]);
                const uint16_t r = isI ? allocIntReg() : allocFloatReg();
                emit(Instruction{isI ? OpCode::LoadStateI : OpCode::LoadState, 0, r, 0, 0, fSlot}, expr.span);
                return {isI, r};
            }
            case SymbolKind::History: {
                const uint16_t hSlot = static_cast<uint16_t>(historySlotToFlat_[n.resolvedSlot]);
                const uint16_t r = allocFloatReg();
                emit(Instruction{OpCode::LoadHistoryPrev, 0, r, 0, 0, hSlot}, expr.span);
                return {false, r};
            }
            case SymbolKind::BuiltinConst: {
                const uint16_t r = isI ? allocIntReg() : allocFloatReg();
                emit(Instruction{isI ? OpCode::LoadSysVarI : OpCode::LoadSysVarF, 0, r, 0, 0, n.resolvedSlot}, expr.span);
                return {isI, r};
            }
            default: {
                const uint16_t r = allocFloatReg();
                emit(Instruction{OpCode::LoadConstF, 0, r, 0, 0, internFloatConst(0.0)}, expr.span);
                return {false, r};
            }
            }
        } else if constexpr (std::is_same_v<T, UnaryExpr>) {
            if (n.op == UnaryOp::LogicalNot) {
                const auto op = emitToIntReg(*n.operand);
                const uint16_t dst = allocIntReg();
                emit(Instruction{OpCode::LogicalNot, 0, dst, op.reg, 0, 0}, expr.span);
                return {true, dst};
            }
            if (n.op == UnaryOp::BitNot) {
                const auto op = emitToIntReg(*n.operand);
                const uint16_t dst = allocIntReg();
                emit(Instruction{OpCode::BitNot, 0, dst, op.reg, 0, 0}, expr.span);
                return {true, dst};
            }
            if (expr.type.kind == TypeKind::Int) {
                const auto op = emitToIntReg(*n.operand);
                const uint16_t dst = allocIntReg();
                emit(Instruction{OpCode::NegI, 0, dst, op.reg, 0, 0}, expr.span);
                return {true, dst};
            }
            const auto op = emitToFloatReg(*n.operand);
            const uint16_t dst = allocFloatReg();
            emit(Instruction{OpCode::NegF, 0, dst, op.reg, 0, 0}, expr.span);
            return {false, dst};
        } else if constexpr (std::is_same_v<T, BinaryExpr>) {
            return emitBinary(n, expr);
        } else if constexpr (std::is_same_v<T, UpdateExpr>) {
            return emitUpdate(n, expr);
        } else if constexpr (std::is_same_v<T, TernaryExpr>) {
            const auto c = emitToBoolReg(*n.cond);
            const bool isI = (expr.type.kind == TypeKind::Int || expr.type.kind == TypeKind::Bool);
            const uint16_t dst = isI ? allocIntReg() : allocFloatReg();
            if (n.isEager) {
                const auto tv = isI ? emitToIntReg(*n.thenExpr) : emitToFloatReg(*n.thenExpr);
                const auto ev = isI ? emitToIntReg(*n.elseExpr) : emitToFloatReg(*n.elseExpr);
                emit(Instruction{isI ? OpCode::SelectI : OpCode::SelectF, 0, dst, tv.reg, ev.reg, c.reg}, expr.span);
                return {isI, dst};
            }
            const uint32_t jElse = emit(Instruction{OpCode::JumpIfFalse, 0, 0, c.reg, 0, 0}, expr.span);
            const auto tv = isI ? emitToIntReg(*n.thenExpr) : emitToFloatReg(*n.thenExpr);
            emit(Instruction{isI ? OpCode::MoveI : OpCode::Move, 0, dst, tv.reg, 0, 0}, expr.span);
            const uint32_t jEnd = emit(Instruction{OpCode::Jump}, expr.span);
            patchJump(jElse, static_cast<uint32_t>(out_.code.size()));
            const auto ev = isI ? emitToIntReg(*n.elseExpr) : emitToFloatReg(*n.elseExpr);
            emit(Instruction{isI ? OpCode::MoveI : OpCode::Move, 0, dst, ev.reg, 0, 0}, expr.span);
            patchJump(jEnd, static_cast<uint32_t>(out_.code.size()));
            return {isI, dst};
        } else if constexpr (std::is_same_v<T, CastExpr>) {
            if (n.targetType.kind == TypeKind::Float) return emitToFloatReg(*n.expr);
            if (n.targetType.kind == TypeKind::Int)   return emitToIntReg(*n.expr);
            const auto v = emitExpr(*n.expr);
            const uint16_t dst = allocIntReg();
            emit(Instruction{OpCode::ToBool, v.isIntBank ? uint8_t{1} : uint8_t{0}, dst, v.reg, 0, 0}, expr.span);
            return {true, dst};
        } else if constexpr (std::is_same_v<T, CallExpr>) {
            return emitCall(n, expr);
        } else if constexpr (std::is_same_v<T, Z1Expr>) {
            const auto inV = emitToFloatReg(*n.input);
            const uint16_t dst = allocFloatReg();
            uint16_t initReg = 0xFFFFu;
            if (n.initialValue)
                initReg = emitToFloatReg(*n.initialValue).reg;
            emit(Instruction{OpCode::Z1Step, 0, dst, inV.reg, initReg, n.resolvedZ1Slot}, expr.span);
            return {false, dst};
        } else if constexpr (std::is_same_v<T, PrevExpr>) {
            const uint16_t dst = allocFloatReg();
            if (n.resolvedKind == SymbolKind::History) {
                const uint16_t hSlot = static_cast<uint16_t>(historySlotToFlat_[n.resolvedSlot]);
                emit(Instruction{OpCode::LoadHistoryPrev, 0, dst, 0, 0, hSlot}, expr.span);
            } else {
                const uint16_t sSlot = static_cast<uint16_t>(stateSlotToFlatOffset_[n.resolvedSlot]);
                emit(Instruction{OpCode::LoadState, 0, dst, 0, 0, sSlot}, expr.span);
            }
            return {false, dst};
        } else if constexpr (std::is_same_v<T, IndexExpr>) {
            const auto* id = n.target ? std::get_if<IdentExpr>(&n.target->node) : nullptr;
            const auto idxReg = emitToIntReg(*n.index);
            const uint16_t dst = allocFloatReg();
            if (id) {
                OpCode op = OpCode::BufReadIdx;
                if (id->resolvedKind == SymbolKind::Table) op = OpCode::TableReadIdx;
                else if (id->resolvedKind == SymbolKind::SharedData) op = OpCode::SharedBufRead;
                emit(Instruction{op, 0, dst, idxReg.reg, 0, id->resolvedSlot}, expr.span);
            }
            return {false, dst};
        } else if constexpr (std::is_same_v<T, MemberExpr>) {
            const uint16_t dst = allocFloatReg();
            uint32_t baseSlot = 0;
            bool isState = true;
            if (n.object && resolveStructStateOffset(*n.object, baseSlot, isState)) {
                const uint16_t targetSlot = static_cast<uint16_t>(baseSlot + n.resolvedFieldIndex);
                emit(Instruction{isState ? OpCode::LoadState : OpCode::LoadLocal, 0, dst, 0, 0, targetSlot}, expr.span);
            }
            return {false, dst};
        }
        return {false, allocFloatReg()};
    }, expr.node);
}

DatitCodegen::ValueLoc DatitCodegen::emitBinary(const BinaryExpr& bin, const Expr& owner)
{
    if (bin.op == BinaryOp::And || bin.op == BinaryOp::Or) {
        const uint16_t dst = allocIntReg();
        const auto l = emitToBoolReg(*bin.lhs);
        emit(Instruction{OpCode::MoveI, 0, dst, l.reg, 0, 0}, owner.span);
        const uint32_t shortJump = emit(Instruction{
            (bin.op == BinaryOp::And) ? OpCode::JumpIfFalse : OpCode::JumpIfTrue, 0, 0, dst, 0, 0}, owner.span);
        const auto r = emitToBoolReg(*bin.rhs);
        emit(Instruction{OpCode::MoveI, 0, dst, r.reg, 0, 0}, owner.span);
        patchJump(shortJump, static_cast<uint32_t>(out_.code.size()));
        return {true, dst};
    }

    const bool cmpOp = (bin.op == BinaryOp::Eq || bin.op == BinaryOp::Neq || bin.op == BinaryOp::Lt
                        || bin.op == BinaryOp::Le || bin.op == BinaryOp::Gt || bin.op == BinaryOp::Ge);
    const bool bitOp = (bin.op == BinaryOp::BitAnd || bin.op == BinaryOp::BitOr
                        || bin.op == BinaryOp::BitXor || bin.op == BinaryOp::Shl || bin.op == BinaryOp::Shr);
    const bool operandsInt = bitOp || (bin.lhs->type.kind == TypeKind::Int && bin.rhs->type.kind == TypeKind::Int);

    if (operandsInt) {
        const auto l = emitToIntReg(*bin.lhs);
        const auto r = emitToIntReg(*bin.rhs);
        const uint16_t dst = allocIntReg();
        OpCode op = OpCode::AddI;
        switch (bin.op) {
        case BinaryOp::Add:    op = OpCode::AddI; break;
        case BinaryOp::Sub:    op = OpCode::SubI; break;
        case BinaryOp::Mul:    op = OpCode::MulI; break;
        case BinaryOp::Div:    op = OpCode::DivI; break;
        case BinaryOp::Mod:    op = OpCode::ModI; break;
        case BinaryOp::BitAnd: op = OpCode::BitAnd; break;
        case BinaryOp::BitOr:  op = OpCode::BitOr; break;
        case BinaryOp::BitXor: op = OpCode::BitXor; break;
        case BinaryOp::Shl:    op = OpCode::Shl; break;
        case BinaryOp::Shr:    op = OpCode::Shr; break;
        case BinaryOp::Eq:     op = OpCode::EqI; break;
        case BinaryOp::Neq:    op = OpCode::NeqI; break;
        case BinaryOp::Lt:     op = OpCode::LtI; break;
        case BinaryOp::Le:     op = OpCode::LeI; break;
        case BinaryOp::Gt:     op = OpCode::GtI; break;
        case BinaryOp::Ge:     op = OpCode::GeI; break;
        default: break;
        }
        emit(Instruction{op, 0, dst, l.reg, r.reg, 0}, owner.span);
        return {true, dst};
    }

    const auto l = emitToFloatReg(*bin.lhs);
    const auto r = emitToFloatReg(*bin.rhs);
    if (cmpOp) {
        const uint16_t dst = allocIntReg();
        OpCode op = OpCode::EqF;
        switch (bin.op) {
        case BinaryOp::Eq:  op = OpCode::EqF; break;
        case BinaryOp::Neq: op = OpCode::NeqF; break;
        case BinaryOp::Lt:  op = OpCode::LtF; break;
        case BinaryOp::Le:  op = OpCode::LeF; break;
        case BinaryOp::Gt:  op = OpCode::GtF; break;
        case BinaryOp::Ge:  op = OpCode::GeF; break;
        default: break;
        }
        emit(Instruction{op, 0, dst, l.reg, r.reg, 0}, owner.span);
        return {true, dst};
    }

    const uint16_t dst = allocFloatReg();
    OpCode op = OpCode::AddF;
    switch (bin.op) {
    case BinaryOp::Add: op = OpCode::AddF; break;
    case BinaryOp::Sub: op = OpCode::SubF; break;
    case BinaryOp::Mul: op = OpCode::MulF; break;
    case BinaryOp::Div: op = OpCode::DivF; break;
    case BinaryOp::Mod: op = OpCode::ModF; break;
    case BinaryOp::Pow: op = OpCode::Pow; break;
    default: break;
    }
    emit(Instruction{op, 0, dst, l.reg, r.reg, 0}, owner.span);
    return {false, dst};
}

DatitCodegen::ValueLoc DatitCodegen::emitUpdate(const UpdateExpr& upd, const Expr& owner)
{
    if (!upd.target) return {false, allocFloatReg()};
    const bool isI = (owner.type.kind == TypeKind::Int);
    const ValueLoc oldVal = isI ? emitToIntReg(*upd.target) : emitToFloatReg(*upd.target);
    const uint16_t dst = isI ? allocIntReg() : allocFloatReg();
    if (!upd.isPrefix)
        emit(Instruction{isI ? OpCode::MoveI : OpCode::Move, 0, dst, oldVal.reg, 0, 0}, owner.span);

    const ValueLoc updated{isI, isI ? allocIntReg() : allocFloatReg()};
    if (isI) {
        const uint16_t one = allocIntReg();
        emit(Instruction{OpCode::LoadConstI, 0, one, 0, 0, internIntConst(1)}, owner.span);
        emit(Instruction{upd.isIncrement ? OpCode::AddI : OpCode::SubI, 0, updated.reg, oldVal.reg, one, 0}, owner.span);
    } else {
        const uint16_t one = allocFloatReg();
        emit(Instruction{OpCode::LoadConstF, 0, one, 0, 0, internFloatConst(1.0)}, owner.span);
        emit(Instruction{upd.isIncrement ? OpCode::AddF : OpCode::SubF, 0, updated.reg, oldVal.reg, one, 0}, owner.span);
    }
    storeToLValue(*upd.target, updated, isI, owner.span);
    if (upd.isPrefix)
        emit(Instruction{isI ? OpCode::MoveI : OpCode::Move, 0, dst, updated.reg, 0, 0}, owner.span);
    return {isI, dst};
}

DatitCodegen::ValueLoc DatitCodegen::emitMethodCall(const CallExpr& call, const Expr& owner)
{
    const uint32_t slot = call.resolvedReceiverSlot;
    if (call.resolvedReceiverKind == SymbolKind::Delay) {
        if (call.callee == "write") {
            const auto val = emitToFloatReg(*call.args[0]);
            emit(Instruction{OpCode::DelayWrite, 0, static_cast<uint16_t>(slot), val.reg, 0, 0}, owner.span);
            return {false, val.reg};
        }
        const auto del = emitToFloatReg(*call.args[0]);
        const uint16_t dst = allocFloatReg();
        const OpCode op = (call.callee == "cubic") ? OpCode::DelayReadCubic : OpCode::DelayReadClamped;
        emit(Instruction{op, 0, dst, del.reg, 0, slot}, owner.span);
        return {false, dst};
    }

    if (call.callee == "write") {
        const auto iReg = emitToIntReg(*call.args[0]);
        const auto vReg = emitToFloatReg(*call.args[1]);
        const OpCode op = call.isSharedTarget ? OpCode::SharedBufWrite : OpCode::BufWriteIdx;
        emit(Instruction{op, 0, static_cast<uint16_t>(slot), iReg.reg, vReg.reg, 0}, owner.span);
        return {false, vReg.reg};
    }
    if (call.callee == "read") {
        const auto iReg = emitToIntReg(*call.args[0]);
        const uint16_t dst = allocFloatReg();
        const OpCode op = call.isSharedTarget ? OpCode::SharedBufRead : OpCode::BufReadWrap;
        emit(Instruction{op, 0, dst, iReg.reg, 0, slot}, owner.span);
        return {false, dst};
    }
    if (call.callee == "lookup") {
        const auto phReg = emitToFloatReg(*call.args[0]);
        const uint16_t dst = allocFloatReg();
        const OpCode op = call.isSharedTarget ? OpCode::SharedBufLookup : OpCode::BufLookup;
        emit(Instruction{op, 0, dst, phReg.reg, 0, slot}, owner.span);
        return {false, dst};
    }
    return {false, allocFloatReg()};
}

DatitCodegen::ValueLoc DatitCodegen::emitCall(const CallExpr& call, const Expr& owner)
{
    if (call.isMethodCall)
        return emitMethodCall(call, owner);
    if (call.isSpectralCall) {
        const uint32_t instSlot = call.resolvedSlot;
        const uint32_t declIdx = call.resolvedReceiverSlot;
        if (out_.spectralInstances.size() <= instSlot)
            out_.spectralInstances.resize(instSlot + 1);
        const uint32_t fs = (declIdx < program_.spectrals.size()) ? program_.spectrals[declIdx].frameSize : 1024u;
        const uint32_t ov = (declIdx < program_.spectrals.size()) ? program_.spectrals[declIdx].overlap : 4u;
        out_.spectralInstances[instSlot] = CompiledSpectralInstance{declIdx, fs, ov};
        if (!emittingFeed_ && fs > audioSpectralMaxLatencySamples_)
            audioSpectralMaxLatencySamples_ = fs;
        const auto inV = emitToFloatReg(*call.args[0]);
        const uint16_t dst = allocFloatReg();
        emit(Instruction{OpCode::SpectralStep, 0, dst, inV.reg, 0, instSlot}, owner.span);
        return {false, dst};
    }
    if (call.isBuiltin)
        return emitBuiltinCall(call, owner);

    const uint32_t fnIdx = call.resolvedSlot;
    std::vector<ValueLoc> evalArgs;
    evalArgs.reserve(call.args.size());
    uint16_t nFloat = 0, nInt = 0;
    for (size_t i = 0; i < call.args.size(); ++i) {
        const bool wantI = (fnIdx < out_.functions.size() && i < out_.functions[fnIdx].paramIsInt.size())
            ? out_.functions[fnIdx].paramIsInt[i]
            : false;
        evalArgs.push_back(wantI ? emitToIntReg(*call.args[i]) : emitToFloatReg(*call.args[i]));
        if (wantI) ++nInt; else ++nFloat;
    }

    const uint16_t baseF = allocFloatBlock(std::max<uint16_t>(1, nFloat));
    const uint16_t baseI = allocIntBlock(std::max<uint16_t>(1, nInt));
    uint16_t fOff = 0, iOff = 0;
    for (const auto& a : evalArgs) {
        if (a.isIntBank) emit(Instruction{OpCode::MoveI, 0, static_cast<uint16_t>(baseI + iOff++), a.reg, 0, 0}, owner.span);
        else             emit(Instruction{OpCode::Move,  0, static_cast<uint16_t>(baseF + fOff++), a.reg, 0, 0}, owner.span);
    }

    const bool retI = (owner.type.kind == TypeKind::Int || owner.type.kind == TypeKind::Bool);
    const uint16_t dst = retI ? allocIntReg() : allocFloatReg();
    emit(Instruction{OpCode::CallFn, retI ? uint8_t{1} : uint8_t{0}, dst, baseF, baseI, fnIdx}, owner.span);
    return {retI, dst};
}

DatitCodegen::ValueLoc DatitCodegen::emitBuiltinCall(const CallExpr& call, const Expr& owner)
{
    const auto ensureStatefulSlot = [&](uint32_t slot, StatefulBuiltinKind kind, uint32_t cap = 4096) {
        if (out_.statefulSlots.size() <= slot)
            out_.statefulSlots.resize(slot + 1);
        out_.statefulSlots[slot] = CompiledStatefulSlot{kind, cap};
    };

    if (const OpCode unaryOp = simpleMathUnaryOp(call.callee); unaryOp != OpCode::Nop) {
        const auto a = emitToFloatReg(*call.args[0]);
        const uint16_t dst = allocFloatReg();
        emit(Instruction{unaryOp, 0, dst, a.reg, 0, 0}, owner.span);
        return {false, dst};
    }

    if (call.callee == "atan2" || call.callee == "pow" || call.callee == "min" || call.callee == "max" || call.callee == "hypot") {
        const auto a = emitToFloatReg(*call.args[0]);
        const auto b = emitToFloatReg(*call.args[1]);
        const uint16_t dst = allocFloatReg();
        OpCode op = OpCode::MinF;
        if (call.callee == "atan2") op = OpCode::Atan2;
        else if (call.callee == "pow") op = OpCode::Pow;
        else if (call.callee == "max") op = OpCode::MaxF;
        else if (call.callee == "hypot") op = OpCode::Hypot;
        emit(Instruction{op, 0, dst, a.reg, b.reg, 0}, owner.span);
        return {false, dst};
    }
    if (call.callee == "imin" || call.callee == "imax") {
        const auto a = emitToIntReg(*call.args[0]);
        const auto b = emitToIntReg(*call.args[1]);
        const uint16_t dst = allocIntReg();
        emit(Instruction{call.callee == "imin" ? OpCode::MinI : OpCode::MaxI, 0, dst, a.reg, b.reg, 0}, owner.span);
        return {true, dst};
    }
    if (call.callee == "clamp" || call.callee == "mix" || call.callee == "lerp"
        || call.callee == "smoothstep" || call.callee == "wrap" || call.callee == "fold"
        || call.callee == "select")
    {
        const auto a0 = emitToFloatReg(*call.args[0]);
        const auto a1 = emitToFloatReg(*call.args[1]);
        const auto a2 = emitToFloatReg(*call.args[2]);
        const uint16_t blk = allocFloatBlock(3);
        emit(Instruction{OpCode::Move, 0, blk, a0.reg, 0, 0}, owner.span);
        emit(Instruction{OpCode::Move, 0, static_cast<uint16_t>(blk + 1), a1.reg, 0, 0}, owner.span);
        emit(Instruction{OpCode::Move, 0, static_cast<uint16_t>(blk + 2), a2.reg, 0, 0}, owner.span);
        const uint16_t dst = allocFloatReg();
        OpCode op = OpCode::ClampF;
        if (call.callee == "mix" || call.callee == "lerp") op = OpCode::MixF;
        else if (call.callee == "smoothstep") op = OpCode::SmoothstepF;
        else if (call.callee == "wrap")       op = OpCode::WrapF;
        else if (call.callee == "fold")       op = OpCode::FoldF;
        else if (call.callee == "select")     op = OpCode::SelectF;
        if (op == OpCode::SelectF) {
            const uint16_t condI = emitToIntReg(*call.args[0]).reg;
            emit(Instruction{OpCode::SelectF, 0, dst, a1.reg, a2.reg, condI}, owner.span);
        } else {
            emit(Instruction{op, 0, dst, blk, 0, 0}, owner.span);
        }
        return {false, dst};
    }

    // Stateful Builtins
    if (call.callee == "delay_write") {
        const auto* id = std::get_if<IdentExpr>(&call.args[0]->node);
        const auto val = emitToFloatReg(*call.args[1]);
        const uint32_t bSlot = id ? id->resolvedSlot : 0u;
        ensureStatefulSlot(call.resolvedSlot, StatefulBuiltinKind::DelayWrite);
        emit(Instruction{OpCode::DelayWrite, 0, static_cast<uint16_t>(bSlot), val.reg, 0, 0}, owner.span);
        return {false, val.reg};
    }
    if (call.callee == "delay_read" || call.callee == "delay_read_cubic") {
        const auto* id = std::get_if<IdentExpr>(&call.args[0]->node);
        const auto del = emitToFloatReg(*call.args[1]);
        const uint32_t bSlot = id ? id->resolvedSlot : 0u;
        const bool cubic = (call.callee == "delay_read_cubic");
        ensureStatefulSlot(call.resolvedSlot, cubic ? StatefulBuiltinKind::DelayReadCubic : StatefulBuiltinKind::DelayReadLin);
        const uint16_t dst = allocFloatReg();
        emit(Instruction{cubic ? OpCode::DelayReadCubic : OpCode::DelayReadLin, 0, dst, del.reg, 0, bSlot}, owner.span);
        return {false, dst};
    }
    if (call.callee == "delay_tap" || call.callee == "slew") {
        const auto a0 = emitToFloatReg(*call.args[0]);
        const auto a1 = emitToFloatReg(*call.args[1]);
        const auto a2 = emitToFloatReg(*call.args[2]);
        const uint16_t blk = allocFloatBlock(3);
        emit(Instruction{OpCode::Move, 0, blk, a0.reg, 0, 0}, owner.span);
        emit(Instruction{OpCode::Move, 0, static_cast<uint16_t>(blk + 1), a1.reg, 0, 0}, owner.span);
        emit(Instruction{OpCode::Move, 0, static_cast<uint16_t>(blk + 2), a2.reg, 0, 0}, owner.span);
        uint32_t cap = 4096;
        if (call.callee == "delay_tap" && call.args[1]->foldedConst)
            cap = static_cast<uint32_t>(std::clamp<int64_t>(call.args[1]->foldedConst->asInt(), 4, 1 << 18));
        ensureStatefulSlot(call.resolvedSlot, call.callee == "slew" ? StatefulBuiltinKind::Slew : StatefulBuiltinKind::DelayTap, cap);
        const uint16_t dst = allocFloatReg();
        emit(Instruction{call.callee == "slew" ? OpCode::SlewStep : OpCode::DelayTap, 0, dst, blk, 0, call.resolvedSlot}, owner.span);
        return {false, dst};
    }
    if (call.callee == "svf" || call.callee == "biquad") {
        const bool isBq = (call.callee == "biquad");
        const size_t fCount = isBq ? 4u : 3u;
        std::vector<ValueLoc> flts;
        for (size_t i = 0; i < fCount; ++i)
            flts.push_back(emitToFloatReg(*call.args[i]));
        const auto modeR = emitToIntReg(*call.args[fCount]);
        const uint16_t blk = allocFloatBlock(static_cast<uint16_t>(fCount));
        for (size_t i = 0; i < fCount; ++i)
            emit(Instruction{OpCode::Move, 0, static_cast<uint16_t>(blk + i), flts[i].reg, 0, 0}, owner.span);
        ensureStatefulSlot(call.resolvedSlot, isBq ? StatefulBuiltinKind::Biquad : StatefulBuiltinKind::Svf);
        const uint16_t dst = allocFloatReg();
        emit(Instruction{isBq ? OpCode::BiquadStep : OpCode::SvfStep, 0, dst, blk, modeR.reg, call.resolvedSlot}, owner.span);
        return {false, dst};
    }
    if (call.callee == "onepole" || call.callee == "lowpass" || call.callee == "highpass") {
        const auto inV = emitToFloatReg(*call.args[0]);
        const auto fcV = emitToFloatReg(*call.args[1]);
        StatefulBuiltinKind k = StatefulBuiltinKind::OnePole;
        OpCode op = OpCode::OnePoleStep;
        if (call.callee == "lowpass")  { k = StatefulBuiltinKind::Lowpass;  op = OpCode::LowpassStep; }
        if (call.callee == "highpass") { k = StatefulBuiltinKind::Highpass; op = OpCode::HighpassStep; }
        ensureStatefulSlot(call.resolvedSlot, k);
        const uint16_t dst = allocFloatReg();
        emit(Instruction{op, 0, dst, inV.reg, fcV.reg, call.resolvedSlot}, owner.span);
        return {false, dst};
    }
    if (call.callee == "dcblock" || call.callee == "delta" || call.callee == "cycle") {
        const auto inV = emitToFloatReg(*call.args[0]);
        StatefulBuiltinKind k = StatefulBuiltinKind::DcBlock;
        OpCode op = OpCode::DcBlockStep;
        if (call.callee == "delta") { k = StatefulBuiltinKind::Delta; op = OpCode::DeltaStep; }
        if (call.callee == "cycle") { k = StatefulBuiltinKind::Cycle; op = OpCode::CycleStep; }
        ensureStatefulSlot(call.resolvedSlot, k);
        const uint16_t dst = allocFloatReg();
        emit(Instruction{op, 0, dst, inV.reg, 0, call.resolvedSlot}, owner.span);
        return {false, dst};
    }
    if (call.callee == "phasor") {
        const auto freq = emitToFloatReg(*call.args[0]);
        uint16_t rstR = 0xFFFFu;
        if (call.args.size() > 1)
            rstR = emitToBoolReg(*call.args[1]).reg;
        ensureStatefulSlot(call.resolvedSlot, StatefulBuiltinKind::Phasor);
        const uint16_t dst = allocFloatReg();
        emit(Instruction{OpCode::PhasorStep, 0, dst, freq.reg, rstR, call.resolvedSlot}, owner.span);
        return {false, dst};
    }
    if (call.callee == "noise") {
        ensureStatefulSlot(call.resolvedSlot, StatefulBuiltinKind::Noise);
        const uint16_t dst = allocFloatReg();
        emit(Instruction{OpCode::NoiseStep, 0, dst, 0, 0, call.resolvedSlot}, owner.span);
        return {false, dst};
    }
    if (call.callee == "sah") {
        const auto inV = emitToFloatReg(*call.args[0]);
        const auto trig = emitToBoolReg(*call.args[1]);
        ensureStatefulSlot(call.resolvedSlot, StatefulBuiltinKind::Sah);
        const uint16_t dst = allocFloatReg();
        emit(Instruction{OpCode::SahStep, 0, dst, inV.reg, trig.reg, call.resolvedSlot}, owner.span);
        return {false, dst};
    }

    const uint16_t fallback = allocFloatReg();
    emit(Instruction{OpCode::LoadConstF, 0, fallback, 0, 0, internFloatConst(0.0)}, owner.span);
    return {false, fallback};
}

} // namespace plugit::core::datit
