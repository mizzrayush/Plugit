#include "plugit/core/datit/DatitCodegen.h"
#include <algorithm>
#include <cmath>

namespace plugit::core::datit {

namespace {

constexpr double kPi = 3.14159265358979323846;

void fillPresetTable(std::vector<float>& dst, std::string_view gen, uint32_t cap)
{
    dst.resize(cap, 0.0f);
    if (gen.empty() || cap == 0)
        return;

    for (uint32_t i = 0; i < cap; ++i) {
        const double phase = static_cast<double>(i) / static_cast<double>(cap);
        double v = 0.0;
        if (gen == "sine")          v = std::sin(2.0 * kPi * phase);
        else if (gen == "saw")      v = 2.0 * phase - 1.0;
        else if (gen == "tri")      v = 1.0 - 4.0 * std::abs(std::round(phase - 0.25) - (phase - 0.25));
        else if (gen == "square")   v = (phase < 0.5) ? 1.0 : -1.0;
        else if (gen == "hann")     v = 0.5 * (1.0 - std::cos(2.0 * kPi * phase));
        else if (gen == "blackman") v = 0.42 - 0.5 * std::cos(2.0 * kPi * phase) + 0.08 * std::cos(4.0 * kPi * phase);
        dst[i] = static_cast<float>(v);
    }
}

uint16_t countStructScalars(const ProgramNode& prog, const std::string& structName)
{
    for (const auto& sd : prog.structs) {
        if (sd.name == structName)
            return static_cast<uint16_t>(std::max<size_t>(1, sd.fields.size()));
    }
    return 1;
}

} // namespace

DatitCodegen::DatitCodegen(const ProgramNode& program, DiagnosticBag& diags)
    : program_(program)
    , diags_(diags)
{
}

uint16_t DatitCodegen::allocFloatReg() { return allocFloatBlock(1); }

uint16_t DatitCodegen::allocFloatBlock(uint16_t count)
{
    const uint16_t base = curFloatReg_;
    curFloatReg_ = static_cast<uint16_t>(curFloatReg_ + count);
    peakFloatReg_ = std::max<uint16_t>(peakFloatReg_, curFloatReg_);
    return base;
}

uint16_t DatitCodegen::allocIntReg() { return allocIntBlock(1); }

uint16_t DatitCodegen::allocIntBlock(uint16_t count)
{
    const uint16_t base = curIntReg_;
    curIntReg_ = static_cast<uint16_t>(curIntReg_ + count);
    peakIntReg_ = std::max<uint16_t>(peakIntReg_, curIntReg_);
    return base;
}

uint32_t DatitCodegen::internFloatConst(double v)
{
    if (const auto it = floatConstCache_.find(v); it != floatConstCache_.end())
        return it->second;
    const uint32_t idx = static_cast<uint32_t>(out_.constFloatPool.size());
    out_.constFloatPool.push_back(v);
    floatConstCache_.emplace(v, idx);
    return idx;
}

uint32_t DatitCodegen::internIntConst(int64_t v)
{
    if (const auto it = intConstCache_.find(v); it != intConstCache_.end())
        return it->second;
    const uint32_t idx = static_cast<uint32_t>(out_.constIntPool.size());
    out_.constIntPool.push_back(v);
    intConstCache_.emplace(v, idx);
    return idx;
}

uint32_t DatitCodegen::emit(Instruction ins, SourceSpan span)
{
    const uint32_t pc = static_cast<uint32_t>(out_.code.size());
    out_.code.push_back(ins);
    out_.pcToSpan.push_back(span);
    return pc;
}

void DatitCodegen::patchJump(uint32_t insPc, uint32_t targetPc)
{
    if (insPc < out_.code.size())
        out_.code[insPc].imm = targetPc;
}

uint16_t DatitCodegen::allocTypedSlot(const DatitType& t, uint16_t countNeeded)
{
    (void)t;
    const uint16_t base = static_cast<uint16_t>(nextFlatLocalSlot_);
    nextFlatLocalSlot_ += countNeeded;
    return base;
}

void DatitCodegen::prepareDescriptors(DatitBytecodeProgram& prog)
{
    prog.meta = program_.meta;
    prog.evaluatedConstantLatency = program_.evaluatedConstantLatency;
    prog.hasExplicitLatency = (program_.latencyExpr != nullptr);
    prog.usesDynamicIo = program_.usesDynamicIo;
    for (const auto& sd : program_.structs)
        structFieldCounts_.emplace(sd.name, static_cast<uint32_t>(std::max<size_t>(1, sd.fields.size())));

    for (const auto& p : program_.ports) {
        prog.ports.push_back(CompiledPortDesc{p.name, p.isOutput, p.domain, p.resolvedSlot});
        if (p.isOutput) ++prog.numOutputPorts;
        else            ++prog.numInputPorts;
    }
    for (const auto& p : program_.params) {
        prog.params.push_back(CompiledParamDesc{p.name, p.minVal, p.maxVal, p.defaultVal, p.skew, p.unit, p.resolvedSlot, p.step});
    }

    uint32_t flatStateOffset = 0;
    uint32_t flatHistOffset = 0;
    for (const auto& st : program_.states) {
        if (st.isHistory) {
            historySlotToFlat_[st.resolvedSlot] = flatHistOffset;
            prog.states.push_back(CompiledStateDesc{st.name, true, st.resolvedType, flatHistOffset, 1});
            ++flatHistOffset;
        } else {
            const uint32_t fields = (st.resolvedType.kind == TypeKind::Struct)
                ? countStructScalars(program_, st.resolvedType.structName)
                : 1u;
            stateSlotToFlatOffset_[st.resolvedSlot] = flatStateOffset;
            prog.states.push_back(CompiledStateDesc{st.name, false, st.resolvedType, flatStateOffset, fields});
            flatStateOffset += fields;
        }
    }

    uint32_t hoistedCount = 0;
    for (const auto& s : program_.sampleStmts) {
        if (!s) continue;
        if (const auto* vd = std::get_if<VarDeclStmt>(&s->node); vd && vd->isBlockRateHoistable) {
            hoistedLocalToStateSlot_[vd->resolvedSlot] = flatStateOffset++;
            ++hoistedCount;
        }
    }

    prog.numScalarStateSlots = flatStateOffset;
    prog.numHoistedStateSlots = hoistedCount;
    prog.numHistorySlots = flatHistOffset;
    prog.numZ1Slots = program_.totalZ1Slots;

    for (const auto& b : program_.buffers) {
        CompiledBufferDesc bd{b.name, b.isTable, b.capacity, b.presetGenerator, {}, b.resolvedSlot, b.isShared, b.isDelay, b.isData,
                              b.capacityPerHz, b.capacityBaseOffset, b.scalesWithSampleRate};
        if (!b.presetGenerator.empty()) {
            fillPresetTable(bd.initialData, b.presetGenerator, b.capacity);
        } else if (!b.initElements.empty()) {
            bd.initialData.resize(b.capacity, 0.0f);
            for (size_t i = 0; i < b.initElements.size() && i < b.capacity; ++i) {
                if (b.initElements[i] && b.initElements[i]->foldedConst)
                    bd.initialData[i] = static_cast<float>(b.initElements[i]->foldedConst->asFloat());
            }
        }
        prog.buffers.push_back(std::move(bd));
    }
}

void DatitCodegen::emitInitStage(DatitBytecodeProgram& prog)
{
    prog.initRange.beginPc = static_cast<uint32_t>(out_.code.size());
    curFloatReg_ = 0;
    curIntReg_ = 0;

    // Default-initialize scalar/struct state and history initializers
    for (const auto& st : program_.states) {
        if (st.isHistory) {
            const uint32_t hSlot = historySlotToFlat_[st.resolvedSlot];
            if (st.initializer) {
                const auto v = emitToFloatReg(*st.initializer);
                emit(Instruction{OpCode::StoreHistory, 0, static_cast<uint16_t>(hSlot), v.reg, 0, 0}, st.span);
            }
            continue;
        }

        const uint32_t baseSlot = stateSlotToFlatOffset_[st.resolvedSlot];
        if (st.resolvedType.kind == TypeKind::Struct) {
            for (const auto& sd : program_.structs) {
                if (sd.name != st.resolvedType.structName) continue;
                for (size_t fi = 0; fi < sd.fields.size(); ++fi) {
                    if (sd.fields[fi].defaultValue) {
                        const auto v = emitToFloatReg(*sd.fields[fi].defaultValue);
                        emit(Instruction{OpCode::StoreState, 0, static_cast<uint16_t>(baseSlot + fi), v.reg, 0, 0}, st.span);
                    }
                }
            }
        } else if (st.initializer) {
            if (st.resolvedType.kind == TypeKind::Int || st.resolvedType.kind == TypeKind::Bool) {
                const auto v = emitToIntReg(*st.initializer);
                emit(Instruction{OpCode::StoreStateI, 0, static_cast<uint16_t>(baseSlot), v.reg, 0, 0}, st.span);
            } else {
                const auto v = emitToFloatReg(*st.initializer);
                emit(Instruction{OpCode::StoreState, 0, static_cast<uint16_t>(baseSlot), v.reg, 0, 0}, st.span);
            }
        }
    }

    for (const auto& s : program_.initStmts) {
        curFloatReg_ = 0;
        curIntReg_ = 0;
        if (s) emitStmt(*s);
    }
    prog.initRange.endPc = static_cast<uint32_t>(out_.code.size());
}

void DatitCodegen::emitFunctions(DatitBytecodeProgram& prog)
{
    prog.functions.resize(program_.functions.size());
    for (size_t i = 0; i < program_.functions.size(); ++i) {
        const auto& fn = program_.functions[i];
        auto& fDesc = prog.functions[i];
        fDesc.name = fn.name;
        fDesc.paramCount = static_cast<uint16_t>(fn.params.size());
        fDesc.returnsIntOrBool = (fn.returnType.kind == TypeKind::Int || fn.returnType.kind == TypeKind::Bool);
        fDesc.returnArity = static_cast<uint16_t>(std::max<uint32_t>(1u, fn.returnArity));

        inFunction_ = true;
        currentFnReturnType_ = fn.returnType;
        const uint32_t savedFlatLocal = nextFlatLocalSlot_;
        nextFlatLocalSlot_ = 0;

        fDesc.code.beginPc = static_cast<uint32_t>(out_.code.size());
        curFloatReg_ = 0;
        curIntReg_ = 0;

        // Bind parameter local slots (caller places float args at regF[0..], int args at regI[0..])
        uint16_t argF = 0;
        uint16_t argI = 0;
        for (const auto& p : fn.params) {
            const bool isI = (p.type.kind == TypeKind::Int || p.type.kind == TypeKind::Bool);
            const uint16_t flatSlot = static_cast<uint16_t>(nextFlatLocalSlot_++);
            localSlotToFlat_[p.resolvedSlot] = flatSlot;
            fDesc.paramIsInt.push_back(isI);
            fDesc.paramRegSlots.push_back(flatSlot);
            if (isI) {
                emit(Instruction{OpCode::StoreLocalI, 0, flatSlot, argI++, 0, 0}, p.span);
            } else {
                emit(Instruction{OpCode::StoreLocal, 0, flatSlot, argF++, 0, 0}, p.span);
            }
        }

        if (fn.body) emitStmt(*fn.body);
        emit(Instruction{OpCode::RetVoid}, fn.span);
        fDesc.code.endPc = static_cast<uint32_t>(out_.code.size());
        fDesc.localCount = static_cast<uint16_t>(std::max<uint32_t>(1, nextFlatLocalSlot_));

        nextFlatLocalSlot_ = savedFlatLocal;
        inFunction_ = false;
    }
}

DatitCodegen::ValueLoc DatitCodegen::emitToFloatReg(const Expr& expr)
{
    const auto v = emitExpr(expr);
    if (!v.isIntBank)
        return v;
    const uint16_t dst = allocFloatReg();
    emit(Instruction{OpCode::IntToFloat, 0, dst, v.reg, 0, 0}, expr.span);
    return {false, dst};
}

DatitCodegen::ValueLoc DatitCodegen::emitToIntReg(const Expr& expr)
{
    const auto v = emitExpr(expr);
    if (v.isIntBank)
        return v;
    const uint16_t dst = allocIntReg();
    emit(Instruction{OpCode::FloatToInt, 0, dst, v.reg, 0, 0}, expr.span);
    return {true, dst};
}

DatitCodegen::ValueLoc DatitCodegen::emitToBoolReg(const Expr& expr)
{
    const auto v = emitExpr(expr);
    const uint16_t dst = allocIntReg();
    emit(Instruction{OpCode::ToBool, v.isIntBank ? uint8_t{1} : uint8_t{0}, dst, v.reg, 0, 0}, expr.span);
    return {true, dst};
}

bool DatitCodegen::resolveStructStateOffset(const Expr& expr, uint32_t& baseSlotOut, bool& isStateOut) const
{
    if (const auto* id = std::get_if<IdentExpr>(&expr.node)) {
        if (id->resolvedKind == SymbolKind::State) {
            if (const auto it = stateSlotToFlatOffset_.find(id->resolvedSlot); it != stateSlotToFlatOffset_.end()) {
                baseSlotOut = it->second;
                isStateOut = true;
                return true;
            }
        } else if (id->resolvedKind == SymbolKind::Local) {
            if (const auto it = localSlotToFlat_.find(id->resolvedSlot); it != localSlotToFlat_.end()) {
                baseSlotOut = it->second;
                isStateOut = false;
                return true;
            }
        }
    }
    return false;
}

OpCode DatitCodegen::simpleMathUnaryOp(std::string_view name) noexcept
{
    if (name == "sin")   return OpCode::Sin;
    if (name == "cos")   return OpCode::Cos;
    if (name == "tan")   return OpCode::Tan;
    if (name == "asin")  return OpCode::Asin;
    if (name == "acos")  return OpCode::Acos;
    if (name == "atan")  return OpCode::Atan;
    if (name == "sinh")  return OpCode::Sinh;
    if (name == "cosh")  return OpCode::Cosh;
    if (name == "tanh")  return OpCode::Tanh;
    if (name == "exp")   return OpCode::Exp;
    if (name == "exp2")  return OpCode::Exp2;
    if (name == "log")   return OpCode::Log;
    if (name == "log2")  return OpCode::Log2;
    if (name == "log10") return OpCode::Log10;
    if (name == "sqrt")  return OpCode::Sqrt;
    if (name == "abs")   return OpCode::Abs;
    if (name == "floor") return OpCode::Floor;
    if (name == "ceil")  return OpCode::Ceil;
    if (name == "round") return OpCode::Round;
    if (name == "trunc") return OpCode::Trunc;
    if (name == "fract") return OpCode::Fract;
    if (name == "sign")  return OpCode::Sign;
    if (name == "mtof")  return OpCode::Mtof;
    if (name == "ftom")  return OpCode::Ftom;
    if (name == "dbtoa") return OpCode::Dbtoa;
    if (name == "atodb") return OpCode::Atodb;
    return OpCode::Nop;
}

void DatitCodegen::emitVarDecl(const VarDeclStmt& decl, SourceSpan span)
{
    if (!emittingControlHoist_) {
        if (const auto hIt = hoistedLocalToStateSlot_.find(decl.resolvedSlot); hIt != hoistedLocalToStateSlot_.end())
            return; // Evaluated once per sub-block inside controlRange!
    }

    if (emittingControlHoist_) {
        const auto hIt = hoistedLocalToStateSlot_.find(decl.resolvedSlot);
        if (hIt != hoistedLocalToStateSlot_.end() && decl.initializer) {
            const DatitType t = decl.declaredType.value_or(decl.initializer->type);
            const bool isI = (t.kind == TypeKind::Int || t.kind == TypeKind::Bool);
            const auto v = isI ? emitToIntReg(*decl.initializer) : emitToFloatReg(*decl.initializer);
            emit(Instruction{isI ? OpCode::StoreStateI : OpCode::StoreState, 0, static_cast<uint16_t>(hIt->second), v.reg, 0, 0}, span);
            return;
        }
    }

    const uint16_t count = (decl.declaredType && decl.declaredType->kind == TypeKind::Struct)
        ? countStructScalars(program_, decl.declaredType->structName)
        : 1u;
    const uint16_t flatSlot = static_cast<uint16_t>(nextFlatLocalSlot_);
    nextFlatLocalSlot_ += count;
    localSlotToFlat_[decl.resolvedSlot] = flatSlot;

    if (!decl.initializer) {
        const uint16_t z = allocFloatReg();
        emit(Instruction{OpCode::LoadConstF, 0, z, 0, 0, internFloatConst(0.0)}, span);
        emit(Instruction{OpCode::StoreLocal, 0, flatSlot, z, 0, 0}, span);
        return;
    }

    if (const auto* sInit = std::get_if<StructInitExpr>(&decl.initializer->node)) {
        for (const auto& sd : program_.structs) {
            if (sd.name != sInit->typeName) continue;
            for (const auto& fi : sInit->fields) {
                for (size_t idx = 0; idx < sd.fields.size(); ++idx) {
                    if (sd.fields[idx].name == fi.fieldName && fi.value) {
                        const auto v = emitToFloatReg(*fi.value);
                        emit(Instruction{OpCode::StoreLocal, 0, static_cast<uint16_t>(flatSlot + idx), v.reg, 0, 0}, span);
                    }
                }
            }
        }
        return;
    }

    const DatitType t = decl.declaredType.value_or(decl.initializer->type);
    if (t.kind == TypeKind::Int || t.kind == TypeKind::Bool) {
        const auto v = emitToIntReg(*decl.initializer);
        emit(Instruction{OpCode::StoreLocalI, 0, flatSlot, v.reg, 0, 0}, span);
    } else {
        const auto v = emitToFloatReg(*decl.initializer);
        emit(Instruction{OpCode::StoreLocal, 0, flatSlot, v.reg, 0, 0}, span);
    }
}

void DatitCodegen::storeToLValue(const Expr& target, ValueLoc val, bool isIntVal, SourceSpan span)
{
    if (const auto* id = std::get_if<IdentExpr>(&target.node)) {
        switch (id->resolvedKind) {
        case SymbolKind::PortOut:
            emit(Instruction{OpCode::StorePortOut, 0, static_cast<uint16_t>(id->resolvedSlot), val.reg, 0, 0}, span);
            break;
        case SymbolKind::Local: {
            const uint16_t fSlot = static_cast<uint16_t>(localSlotToFlat_[id->resolvedSlot]);
            emit(Instruction{isIntVal ? OpCode::StoreLocalI : OpCode::StoreLocal, 0, fSlot, val.reg, 0, 0}, span);
            break;
        }
        case SymbolKind::State: {
            const uint16_t fSlot = static_cast<uint16_t>(stateSlotToFlatOffset_[id->resolvedSlot]);
            emit(Instruction{isIntVal ? OpCode::StoreStateI : OpCode::StoreState, 0, fSlot, val.reg, 0, 0}, span);
            break;
        }
        case SymbolKind::History: {
            const uint16_t hSlot = static_cast<uint16_t>(historySlotToFlat_[id->resolvedSlot]);
            emit(Instruction{OpCode::StoreHistory, 0, hSlot, val.reg, 0, 0}, span);
            break;
        }
        case SymbolKind::SpectralVar:
            emit(Instruction{OpCode::StoreSpectralVar, 0, static_cast<uint16_t>(id->resolvedSlot), val.reg, 0, 0}, span);
            break;
        default:
            break;
        }
    } else if (const auto* mem = std::get_if<MemberExpr>(&target.node)) {
        uint32_t baseSlot = 0;
        bool isState = true;
        if (mem->object && resolveStructStateOffset(*mem->object, baseSlot, isState)) {
            const uint16_t targetSlot = static_cast<uint16_t>(baseSlot + mem->resolvedFieldIndex);
            emit(Instruction{isState ? OpCode::StoreState : OpCode::StoreLocal, 0, targetSlot, val.reg, 0, 0}, span);
        }
    }
}

void DatitCodegen::emitAssign(const AssignStmt& assign, SourceSpan span)
{
    if (!assign.target || !assign.value)
        return;

    auto emitCompound = [&](ValueLoc curLhs, bool isIntTarget) -> ValueLoc {
        if (assign.op == AssignOp::Assign)
            return isIntTarget ? emitToIntReg(*assign.value) : emitToFloatReg(*assign.value);

        const auto rhs = isIntTarget ? emitToIntReg(*assign.value) : emitToFloatReg(*assign.value);
        OpCode op = OpCode::AddF;
        if (isIntTarget) {
            switch (assign.op) {
            case AssignOp::AddAssign: op = OpCode::AddI; break;
            case AssignOp::SubAssign: op = OpCode::SubI; break;
            case AssignOp::MulAssign: op = OpCode::MulI; break;
            case AssignOp::DivAssign: op = OpCode::DivI; break;
            default: break;
            }
            const uint16_t dst = allocIntReg();
            emit(Instruction{op, 0, dst, curLhs.reg, rhs.reg, 0}, span);
            return {true, dst};
        }
        switch (assign.op) {
        case AssignOp::AddAssign: op = OpCode::AddF; break;
        case AssignOp::SubAssign: op = OpCode::SubF; break;
        case AssignOp::MulAssign: op = OpCode::MulF; break;
        case AssignOp::DivAssign: op = OpCode::DivF; break;
        default: break;
        }
        const uint16_t dst = allocFloatReg();
        emit(Instruction{op, 0, dst, curLhs.reg, rhs.reg, 0}, span);
        return {false, dst};
    };

    if (const auto* idx = std::get_if<IndexExpr>(&assign.target->node)) {
        if (const auto* bufId = idx->target ? std::get_if<IdentExpr>(&idx->target->node) : nullptr) {
            const auto iReg = emitToIntReg(*idx->index);
            ValueLoc cur{false, 0};
            if (assign.op != AssignOp::Assign)
                cur = emitToFloatReg(*assign.target);
            const ValueLoc val = emitCompound(cur, false);
            const OpCode wrOp = (bufId->resolvedKind == SymbolKind::SharedData)
                ? OpCode::SharedBufWrite : OpCode::BufWriteIdx;
            emit(Instruction{wrOp, 0, static_cast<uint16_t>(bufId->resolvedSlot), iReg.reg, val.reg, 0}, span);
        }
        return;
    }

    const bool isI = (assign.target->type.kind == TypeKind::Int || assign.target->type.kind == TypeKind::Bool);
    ValueLoc cur{isI, 0};
    if (assign.op != AssignOp::Assign)
        cur = isI ? emitToIntReg(*assign.target) : emitToFloatReg(*assign.target);
    const ValueLoc val = emitCompound(cur, isI);
    storeToLValue(*assign.target, val, isI, span);
}

void DatitCodegen::emitIf(const IfStmt& ifStmt, SourceSpan span)
{
    if (ifStmt.cond && ifStmt.cond->foldedConst) {
        if (ifStmt.cond->foldedConst->asBool()) {
            if (ifStmt.thenBranch) emitStmt(*ifStmt.thenBranch);
        } else if (ifStmt.elseBranch) {
            emitStmt(*ifStmt.elseBranch);
        }
        return;
    }

    const auto condReg = emitToBoolReg(*ifStmt.cond);
    const uint32_t jFalsePc = emit(Instruction{OpCode::JumpIfFalse, 0, 0, condReg.reg, 0, 0}, span);
    if (ifStmt.thenBranch) emitStmt(*ifStmt.thenBranch);
    if (ifStmt.elseBranch) {
        const uint32_t jEndPc = emit(Instruction{OpCode::Jump, 0, 0, 0, 0, 0}, span);
        patchJump(jFalsePc, static_cast<uint32_t>(out_.code.size()));
        emitStmt(*ifStmt.elseBranch);
        patchJump(jEndPc, static_cast<uint32_t>(out_.code.size()));
    } else {
        patchJump(jFalsePc, static_cast<uint32_t>(out_.code.size()));
    }
}

void DatitCodegen::emitFor(const ForRangeStmt& loop, SourceSpan span)
{
    const uint16_t flatVar = static_cast<uint16_t>(nextFlatLocalSlot_++);
    localSlotToFlat_[loop.resolvedVarSlot] = flatVar;

    const auto startR = emitToIntReg(*loop.startExpr);
    emit(Instruction{OpCode::StoreLocalI, 0, flatVar, startR.reg, 0, 0}, span);
    const auto endR = emitToIntReg(*loop.endExpr);
    const uint16_t endLocal = static_cast<uint16_t>(nextFlatLocalSlot_++);
    emit(Instruction{OpCode::StoreLocalI, 0, endLocal, endR.reg, 0, 0}, span);

    const uint32_t maxGuard = static_cast<uint32_t>(std::clamp<int64_t>(loop.verifiedMaxIterations + 1, 1, 65536));
    emit(Instruction{OpCode::LoopGuardInit, 0, 0, 0, 0, maxGuard}, span);

    const uint32_t condPc = static_cast<uint32_t>(out_.code.size());
    const uint16_t vCur = allocIntReg();
    const uint16_t vEnd = allocIntReg();
    const uint16_t cmp = allocIntReg();
    emit(Instruction{OpCode::LoadLocalI, 0, vCur, 0, 0, flatVar}, span);
    emit(Instruction{OpCode::LoadLocalI, 0, vEnd, 0, 0, endLocal}, span);
    emit(Instruction{loop.inclusive ? OpCode::LeI : OpCode::LtI, 0, cmp, vCur, vEnd, 0}, span);
    const uint32_t jExitPc = emit(Instruction{OpCode::JumpIfFalse, 0, 0, cmp, 0, 0}, span);
    const uint32_t jGuardPc = emit(Instruction{OpCode::LoopGuardStep, 0, 0, 0, 0, 0}, span);
    const uint32_t jSharedTickPc = emit(Instruction{OpCode::SharedLoopTick, 0, static_cast<uint16_t>(span.begin.line), 0, 0, 0}, span);

    loopStack_.push_back(LoopContext{});
    breakScopeIsSwitch_.push_back(false);
    if (loop.body) emitStmt(*loop.body);

    const uint32_t stepPc = static_cast<uint32_t>(out_.code.size());
    for (uint32_t cp : loopStack_.back().continuePatches)
        patchJump(cp, stepPc);

    const uint16_t incCur = allocIntReg();
    const uint16_t one = allocIntReg();
    const uint16_t sum = allocIntReg();
    emit(Instruction{OpCode::LoadLocalI, 0, incCur, 0, 0, flatVar}, span);
    emit(Instruction{OpCode::LoadConstI, 0, one, 0, 0, internIntConst(1)}, span);
    emit(Instruction{OpCode::AddI, 0, sum, incCur, one, 0}, span);
    emit(Instruction{OpCode::StoreLocalI, 0, flatVar, sum, 0, 0}, span);
    emit(Instruction{OpCode::Jump, 0, 0, 0, 0, condPc}, span);

    const uint32_t afterPc = static_cast<uint32_t>(out_.code.size());
    patchJump(jExitPc, afterPc);
    patchJump(jGuardPc, afterPc);
    patchJump(jSharedTickPc, afterPc);
    for (uint32_t bp : loopStack_.back().breakPatches)
        patchJump(bp, afterPc);
    breakScopeIsSwitch_.pop_back();
    loopStack_.pop_back();
}

void DatitCodegen::emitTupleVarDecl(const TupleVarDeclStmt& decl, SourceSpan span)
{
    std::vector<uint16_t> flatSlots(decl.names.size(), 0);
    for (size_t i = 0; i < decl.names.size(); ++i) {
        const uint16_t slot = static_cast<uint16_t>(nextFlatLocalSlot_++);
        flatSlots[i] = slot;
        localSlotToFlat_[decl.resolvedSlots[i]] = slot;
    }

    if (!decl.initializer) {
        for (size_t i = 0; i < flatSlots.size(); ++i) {
            const uint16_t z = allocFloatReg();
            emit(Instruction{OpCode::LoadConstF, 0, z, 0, 0, internFloatConst(0.0)}, span);
            emit(Instruction{OpCode::StoreLocal, 0, flatSlots[i], z, 0, 0}, span);
        }
        return;
    }

    if (const auto* call = std::get_if<CallExpr>(&decl.initializer->node); call && call->returnTypes.size() == decl.names.size()) {
        const auto v0 = emitExpr(*decl.initializer);
        const bool isI0 = v0.isIntBank;
        emit(Instruction{isI0 ? OpCode::StoreLocalI : OpCode::StoreLocal, 0, flatSlots[0], v0.reg, 0, 0}, span);
        for (size_t i = 1; i < decl.names.size(); ++i) {
            const uint16_t r = allocFloatReg();
            emit(Instruction{OpCode::LoadRetSlot, 0, r, 0, 0, static_cast<uint32_t>(i)}, span);
            const bool wantI = (decl.resolvedTypes[i].kind == TypeKind::Int || decl.resolvedTypes[i].kind == TypeKind::Bool);
            if (wantI) {
                const uint16_t ri = allocIntReg();
                emit(Instruction{OpCode::FloatToInt, 0, ri, r, 0, 0}, span);
                emit(Instruction{OpCode::StoreLocalI, 0, flatSlots[i], ri, 0, 0}, span);
            } else {
                emit(Instruction{OpCode::StoreLocal, 0, flatSlots[i], r, 0, 0}, span);
            }
        }
        return;
    }

    // `let x, y = 0;` initializes prior vars to 0 and last var to RHS
    for (size_t i = 0; i + 1 < flatSlots.size(); ++i) {
        const uint16_t z = allocFloatReg();
        emit(Instruction{OpCode::LoadConstF, 0, z, 0, 0, internFloatConst(0.0)}, span);
        emit(Instruction{OpCode::StoreLocal, 0, flatSlots[i], z, 0, 0}, span);
    }
    if (!flatSlots.empty()) {
        const auto v = emitToFloatReg(*decl.initializer);
        emit(Instruction{OpCode::StoreLocal, 0, flatSlots.back(), v.reg, 0, 0}, span);
    }
}

void DatitCodegen::emitCFor(const CForStmt& loop, SourceSpan span)
{
    if (loop.init)
        emitStmt(*loop.init);

    emit(Instruction{OpCode::LoopGuardInit, 0, 0, 0, 0, std::max(1u, loop.maxIterations)}, span);
    const uint32_t condPc = static_cast<uint32_t>(out_.code.size());

    uint32_t jExitPc = 0;
    bool hasCond = false;
    if (loop.cond) {
        hasCond = true;
        const auto condR = emitToBoolReg(*loop.cond);
        jExitPc = emit(Instruction{OpCode::JumpIfFalse, 0, 0, condR.reg, 0, 0}, span);
    }
    const uint32_t jGuardPc = emit(Instruction{OpCode::LoopGuardStep, 0, 0, 0, 0, 0}, span);
    const uint32_t jSharedTickPc = emit(Instruction{OpCode::SharedLoopTick, 0, static_cast<uint16_t>(span.begin.line), 0, 0, 0}, span);

    loopStack_.push_back(LoopContext{});
    breakScopeIsSwitch_.push_back(false);
    if (loop.body) emitStmt(*loop.body);

    const uint32_t stepPc = static_cast<uint32_t>(out_.code.size());
    for (uint32_t cp : loopStack_.back().continuePatches)
        patchJump(cp, stepPc);

    if (loop.step) emitStmt(*loop.step);
    emit(Instruction{OpCode::Jump, 0, 0, 0, 0, condPc}, span);

    const uint32_t afterPc = static_cast<uint32_t>(out_.code.size());
    if (hasCond) patchJump(jExitPc, afterPc);
    patchJump(jGuardPc, afterPc);
    patchJump(jSharedTickPc, afterPc);
    for (uint32_t bp : loopStack_.back().breakPatches)
        patchJump(bp, afterPc);
    breakScopeIsSwitch_.pop_back();
    loopStack_.pop_back();
}

void DatitCodegen::emitSwitch(const SwitchStmt& sw, SourceSpan span)
{
    if (!sw.discriminant) return;
    const bool isI = (sw.discriminant->type.kind == TypeKind::Int || sw.discriminant->type.kind == TypeKind::Bool);
    const auto disc = isI ? emitToIntReg(*sw.discriminant) : emitToFloatReg(*sw.discriminant);

    std::vector<uint32_t> bodyJumpPcs;
    std::vector<std::vector<uint32_t>> caseJumpTable(sw.cases.size());
    int defaultCaseIdx = -1;

    for (size_t ci = 0; ci < sw.cases.size(); ++ci) {
        const auto& c = sw.cases[ci];
        if (c.isDefault) {
            defaultCaseIdx = static_cast<int>(ci);
            continue;
        }
        for (const auto& mv : c.matchValues) {
            if (!mv) continue;
            const auto rhs = isI ? emitToIntReg(*mv) : emitToFloatReg(*mv);
            const uint16_t cmp = allocIntReg();
            emit(Instruction{isI ? OpCode::EqI : OpCode::EqF, 0, cmp, disc.reg, rhs.reg, 0}, span);
            caseJumpTable[ci].push_back(emit(Instruction{OpCode::JumpIfTrue, 0, 0, cmp, 0, 0}, span));
        }
    }

    const uint32_t jumpDefaultOrEnd = emit(Instruction{OpCode::Jump, 0, 0, 0, 0, 0}, span);

    switchBreakStack_.emplace_back();
    breakScopeIsSwitch_.push_back(true);
    for (size_t ci = 0; ci < sw.cases.size(); ++ci) {
        const uint32_t bodyPc = static_cast<uint32_t>(out_.code.size());
        for (uint32_t jPc : caseJumpTable[ci])
            patchJump(jPc, bodyPc);
        if (static_cast<int>(ci) == defaultCaseIdx)
            patchJump(jumpDefaultOrEnd, bodyPc);
        for (const auto& bs : sw.cases[ci].body)
            if (bs) emitStmt(*bs);
    }
    const uint32_t endPc = static_cast<uint32_t>(out_.code.size());
    if (defaultCaseIdx < 0)
        patchJump(jumpDefaultOrEnd, endPc);
    for (uint32_t bp : switchBreakStack_.back())
        patchJump(bp, endPc);
    breakScopeIsSwitch_.pop_back();
    switchBreakStack_.pop_back();
}

void DatitCodegen::emitWhile(const WhileStmt& loop, SourceSpan span)
{
    emit(Instruction{OpCode::LoopGuardInit, 0, 0, 0, 0, std::max(1u, loop.maxIterations)}, span);
    const uint32_t condPc = static_cast<uint32_t>(out_.code.size());
    const auto condR = emitToBoolReg(*loop.cond);
    const uint32_t jExitPc = emit(Instruction{OpCode::JumpIfFalse, 0, 0, condR.reg, 0, 0}, span);
    const uint32_t jGuardPc = emit(Instruction{OpCode::LoopGuardStep, 0, 0, 0, 0, 0}, span);
    const uint32_t jSharedTickPc = emit(Instruction{OpCode::SharedLoopTick, 0, static_cast<uint16_t>(span.begin.line), 0, 0, 0}, span);

    loopStack_.push_back(LoopContext{condPc, {}, {}});
    breakScopeIsSwitch_.push_back(false);
    if (loop.body) emitStmt(*loop.body);
    for (uint32_t cp : loopStack_.back().continuePatches)
        patchJump(cp, condPc);
    emit(Instruction{OpCode::Jump, 0, 0, 0, 0, condPc}, span);

    const uint32_t afterPc = static_cast<uint32_t>(out_.code.size());
    patchJump(jExitPc, afterPc);
    patchJump(jGuardPc, afterPc);
    patchJump(jSharedTickPc, afterPc);
    for (uint32_t bp : loopStack_.back().breakPatches)
        patchJump(bp, afterPc);
    breakScopeIsSwitch_.pop_back();
    loopStack_.pop_back();
}

void DatitCodegen::emitStmt(const Stmt& stmt)
{
    curFloatReg_ = 0;
    curIntReg_ = 0;

    std::visit([&](const auto& s) {
        using T = std::decay_t<decltype(s)>;
        if constexpr (std::is_same_v<T, BlockStmt>) {
            for (const auto& sub : s.statements) {
                if (sub) emitStmt(*sub);
            }
        } else if constexpr (std::is_same_v<T, VarDeclStmt>) {
            emitVarDecl(s, stmt.span);
        } else if constexpr (std::is_same_v<T, TupleVarDeclStmt>) {
            emitTupleVarDecl(s, stmt.span);
        } else if constexpr (std::is_same_v<T, AssignStmt>) {
            emitAssign(s, stmt.span);
        } else if constexpr (std::is_same_v<T, ExprStmt>) {
            if (s.expr) emitExpr(*s.expr);
        } else if constexpr (std::is_same_v<T, IfStmt>) {
            emitIf(s, stmt.span);
        } else if constexpr (std::is_same_v<T, ForRangeStmt>) {
            emitFor(s, stmt.span);
        } else if constexpr (std::is_same_v<T, CForStmt>) {
            emitCFor(s, stmt.span);
        } else if constexpr (std::is_same_v<T, WhileStmt>) {
            emitWhile(s, stmt.span);
        } else if constexpr (std::is_same_v<T, SwitchStmt>) {
            emitSwitch(s, stmt.span);
        } else if constexpr (std::is_same_v<T, ReturnStmt>) {
            if (s.value) {
                for (size_t i = 0; i < s.extraValues.size(); ++i) {
                    if (s.extraValues[i]) {
                        const auto ev = emitToFloatReg(*s.extraValues[i]);
                        emit(Instruction{OpCode::StoreRetSlot, 0, static_cast<uint16_t>(i + 1), ev.reg, 0, 0}, stmt.span);
                    }
                }
                const bool retI = (currentFnReturnType_.kind == TypeKind::Int || currentFnReturnType_.kind == TypeKind::Bool);
                const auto v = retI ? emitToIntReg(*s.value) : emitToFloatReg(*s.value);
                emit(Instruction{retI ? OpCode::RetValI : OpCode::RetVal, 0, 0, v.reg, 0, 0}, stmt.span);
            } else {
                emit(Instruction{OpCode::RetVoid}, stmt.span);
            }
        } else if constexpr (std::is_same_v<T, BreakStmt>) {
            if (!breakScopeIsSwitch_.empty() && breakScopeIsSwitch_.back() && !switchBreakStack_.empty()) {
                switchBreakStack_.back().push_back(emit(Instruction{OpCode::Jump}, stmt.span));
            } else if (!loopStack_.empty()) {
                loopStack_.back().breakPatches.push_back(emit(Instruction{OpCode::Jump}, stmt.span));
            }
        } else if constexpr (std::is_same_v<T, ContinueStmt>) {
            if (!loopStack_.empty())
                loopStack_.back().continuePatches.push_back(emit(Instruction{OpCode::Jump}, stmt.span));
        }
    }, stmt.node);
}

void DatitCodegen::emitSpectrals(DatitBytecodeProgram& prog)
{
    prog.spectralDecls.resize(program_.spectrals.size());
    for (size_t i = 0; i < program_.spectrals.size(); ++i) {
        const auto& sp = program_.spectrals[i];
        auto& sd = prog.spectralDecls[i];
        sd.name = sp.name;
        sd.frameSize = sp.frameSize;
        sd.overlap = sp.overlap;
        sd.declIndex = static_cast<uint32_t>(i);
        sd.bodyRange.beginPc = static_cast<uint32_t>(out_.code.size());
        for (const auto& s : sp.body)
            if (s) emitStmt(*s);
        emit(Instruction{OpCode::RetVoid}, sp.span);
        sd.bodyRange.endPc = static_cast<uint32_t>(out_.code.size());
    }
}

void DatitCodegen::emitFeeds(DatitBytecodeProgram& prog)
{
    emittingFeed_ = true;
    prog.feeds.resize(program_.feeds.size());
    for (size_t i = 0; i < program_.feeds.size(); ++i) {
        const auto& fd = program_.feeds[i];
        auto& cd = prog.feeds[i];
        cd.name = fd.name;
        cd.feedIndex = static_cast<uint32_t>(i);
        cd.bodyRange.beginPc = static_cast<uint32_t>(out_.code.size());
        for (const auto& s : fd.body)
            if (s) emitStmt(*s);
        emit(Instruction{OpCode::RetVoid}, fd.span);
        cd.bodyRange.endPc = static_cast<uint32_t>(out_.code.size());
    }
    emittingFeed_ = false;
}

void DatitCodegen::emitLatencyStage(DatitBytecodeProgram& prog)
{
    if (!program_.latencyExpr)
        return;
    prog.latencyRange.beginPc = static_cast<uint32_t>(out_.code.size());
    curFloatReg_ = 0;
    curIntReg_ = 0;
    const auto v = emitToFloatReg(*program_.latencyExpr);
    emit(Instruction{OpCode::RetVal, 0, 0, v.reg, 0, 0}, program_.latencyExpr->span);
    prog.latencyRange.endPc = static_cast<uint32_t>(out_.code.size());
}

DatitBytecodeProgram DatitCodegen::generate(bool enableOptimizer)
{
    out_ = DatitBytecodeProgram{};
    floatConstCache_.clear();
    intConstCache_.clear();
    hoistedLocalToStateSlot_.clear();
    nextFlatLocalSlot_ = 0;

    audioSpectralMaxLatencySamples_ = 0;
    prepareDescriptors(out_);
    emitFunctions(out_);
    emitSpectrals(out_);
    emitFeeds(out_);
    emitLatencyStage(out_);
    emitInitStage(out_);

    out_.controlRange.beginPc = static_cast<uint32_t>(out_.code.size());
    for (const auto& s : program_.controlStmts) {
        if (s) emitStmt(*s);
    }
    emittingControlHoist_ = true;
    for (const auto& s : program_.sampleStmts) {
        if (!s) continue;
        if (const auto* vd = std::get_if<VarDeclStmt>(&s->node); vd && vd->isBlockRateHoistable) {
            curFloatReg_ = 0;
            curIntReg_ = 0;
            emitVarDecl(*vd, s->span);
        }
    }
    emittingControlHoist_ = false;
    out_.controlRange.endPc = static_cast<uint32_t>(out_.code.size());

    out_.sampleRange.beginPc = static_cast<uint32_t>(out_.code.size());
    for (const auto& s : program_.sampleStmts) {
        if (s) emitStmt(*s);
    }
    out_.sampleRange.endPc = static_cast<uint32_t>(out_.code.size());

    out_.spectralMaxLatencySamples = audioSpectralMaxLatencySamples_;

    out_.maxFloatRegisters = std::max<uint32_t>(16u, peakFloatReg_ + 8u);
    out_.maxIntRegisters = std::max<uint32_t>(16u, peakIntReg_ + 8u);
    out_.maxLocals = std::max<uint32_t>(16u, nextFlatLocalSlot_ + 8u);

    out_.optStats.originalOpCount = static_cast<uint32_t>(out_.code.size());
    out_.optStats.finalOpCount = out_.optStats.originalOpCount;
    if (enableOptimizer)
        DatitBytecodeOptimizer::optimize(out_);
    return std::move(out_);
}

} // namespace plugit::core::datit
