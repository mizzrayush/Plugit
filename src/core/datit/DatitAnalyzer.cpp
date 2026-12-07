#include "plugit/core/datit/DatitAnalyzer.h"
#include <algorithm>
#include <cmath>

namespace plugit::core::datit {

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kTau = 6.28318530717958647692;
constexpr double kHalfPi = 1.57079632679489661923;
constexpr double kEuler = 2.71828182845904523536;

bool isValidTableGenerator(std::string_view name) noexcept
{
    return name == "sine" || name == "saw" || name == "tri"
        || name == "square" || name == "hann" || name == "blackman";
}

} // namespace

DatitAnalyzer::DatitAnalyzer(DiagnosticBag& diags)
    : diags_(diags)
{
}

void DatitAnalyzer::pushScope()
{
    scopes_.emplace_back();
}

void DatitAnalyzer::popScope()
{
    if (!scopes_.empty())
        scopes_.pop_back();
}

bool DatitAnalyzer::declareSymbol(SymbolEntry entry, SourceSpan span)
{
    if (scopes_.empty())
        pushScope();
    auto& top = scopes_.back();
    if (top.find(entry.name) != top.end()) {
        diags_.error("DAT3001", "Duplicate declaration of symbol '" + entry.name + "' in same scope", span);
        return false;
    }
    top.emplace(entry.name, std::move(entry));
    return true;
}

const SymbolEntry* DatitAnalyzer::lookupSymbol(std::string_view name) const noexcept
{
    const std::string key(name);
    for (auto it = scopes_.rbegin(); it != scopes_.rend(); ++it) {
        if (const auto found = it->find(key); found != it->end())
            return &found->second;
    }
    return nullptr;
}

const StructDecl* DatitAnalyzer::findStruct(std::string_view name) const noexcept
{
    if (!currentProgram_) return nullptr;
    const auto it = structIndex_.find(std::string(name));
    if (it == structIndex_.end() || it->second >= currentProgram_->structs.size())
        return nullptr;
    return &currentProgram_->structs[it->second];
}

const FunctionDecl* DatitAnalyzer::findFunction(std::string_view name) const noexcept
{
    if (!currentProgram_) return nullptr;
    const auto it = functionIndex_.find(std::string(name));
    if (it == functionIndex_.end() || it->second >= currentProgram_->functions.size())
        return nullptr;
    return &currentProgram_->functions[it->second];
}

const SpectralDecl* DatitAnalyzer::findSpectral(std::string_view name) const noexcept
{
    if (!currentProgram_) return nullptr;
    const auto it = spectralIndex_.find(std::string(name));
    if (it == spectralIndex_.end() || it->second >= currentProgram_->spectrals.size())
        return nullptr;
    return &currentProgram_->spectrals[it->second];
}

void DatitAnalyzer::registerBuiltins()
{
    auto addConst = [this](const char* name, DatitType t, uint32_t slot, std::optional<ConstValue> val) {
        declareSymbol(SymbolEntry{name, SymbolKind::BuiltinConst, std::move(t), slot, false, val}, {});
    };
    addConst("SR",            DatitType::floatT(), 0, std::nullopt);
    addConst("sr",            DatitType::floatT(), 0, std::nullopt);
    addConst("samplerate",    DatitType::floatT(), 0, std::nullopt);
    addConst("INV_SR",        DatitType::floatT(), 1, std::nullopt);
    addConst("inv_sr",        DatitType::floatT(), 1, std::nullopt);
    addConst("NYQUIST",       DatitType::floatT(), 2, std::nullopt);
    addConst("nyquist",       DatitType::floatT(), 2, std::nullopt);
    addConst("SAMPLE_INDEX",  DatitType::intT(),   3, std::nullopt);
    addConst("sample_index",  DatitType::intT(),   3, std::nullopt);
    addConst("PI",            DatitType::floatT(), 4, ConstValue::fromFloat(kPi));
    addConst("pi",            DatitType::floatT(), 4, ConstValue::fromFloat(kPi));
    addConst("TAU",           DatitType::floatT(), 5, ConstValue::fromFloat(kTau));
    addConst("tau",           DatitType::floatT(), 5, ConstValue::fromFloat(kTau));
    addConst("twopi",         DatitType::floatT(), 5, ConstValue::fromFloat(kTau));
    addConst("E",             DatitType::floatT(), 6, ConstValue::fromFloat(kEuler));
    addConst("e",             DatitType::floatT(), 6, ConstValue::fromFloat(kEuler));
    addConst("SUBBLOCK_SIZE", DatitType::intT(),   7, ConstValue::fromInt(64));
    addConst("halfpi",        DatitType::floatT(), 8, ConstValue::fromFloat(kHalfPi));
}

void DatitAnalyzer::registerDeclarations(ProgramNode& program)
{
    // Reserve 'Math' namespace symbol so `Math.PI` and `Math.sin(...)` analyze cleanly
    declareSymbol(SymbolEntry{"Math", SymbolKind::BuiltinConst, DatitType::userStruct("__MathNS"), 99, false, std::nullopt}, {});

    // Struct definitions first so state/fn can reference them
    for (size_t i = 0; i < program.structs.size(); ++i) {
        auto& st = program.structs[i];
        if (!structIndex_.emplace(st.name, i).second) {
            diags_.error("DAT3001", "Duplicate struct definition '" + st.name + "'", st.span);
            continue;
        }
        declareSymbol(SymbolEntry{st.name, SymbolKind::StructType, DatitType::userStruct(st.name), static_cast<uint32_t>(i), false, std::nullopt}, st.span);
    }

    uint32_t inSlot = 0;
    uint32_t outSlot = 0;
    for (auto& port : program.ports) {
        port.resolvedSlot = port.isOutput ? outSlot++ : inSlot++;
        declareSymbol(SymbolEntry{
            port.name,
            port.isOutput ? SymbolKind::PortOut : SymbolKind::PortIn,
            DatitType::floatT(),
            port.resolvedSlot,
            port.isOutput,
            std::nullopt
        }, port.span);
    }

    if (program.params.size() > kMaxParams) {
        diags_.error("DAT3023", "Parameter count (" + std::to_string(program.params.size())
                     + ") exceeds maximum limit of " + std::to_string(kMaxParams), program.params[kMaxParams].span);
    }
    if (program.feeds.size() > kMaxFeeds) {
        diags_.error("DAT3024", "Feed block count (" + std::to_string(program.feeds.size())
                     + ") exceeds maximum limit of " + std::to_string(kMaxFeeds), program.feeds[kMaxFeeds].span);
    }

    uint32_t paramSlot = 0;
    for (auto& p : program.params) {
        if (p.maxVal <= p.minVal) {
            diags_.warn("DAT3003", "Parameter '" + p.name + "' has max <= min; adjusting max", p.span);
            p.maxVal = p.minVal + 1.0;
        }
        p.defaultVal = std::clamp(p.defaultVal, p.minVal, p.maxVal);
        p.resolvedSlot = paramSlot++;
        declareSymbol(SymbolEntry{
            p.name, SymbolKind::Param, DatitType::floatT(), p.resolvedSlot, false, std::nullopt
        }, p.span);
    }

    for (auto& c : program.consts) {
        const SourceSpan cSpan = c.initializer ? c.initializer->span : SourceSpan{};
        analyzeVarDecl(c, cSpan);
    }

    uint32_t stateSlot = 0;
    for (auto& st : program.states) {
        st.resolvedSlot = stateSlot++;
        DatitType t = st.declaredType.value_or(DatitType::floatT());
        if (st.initializer) {
            const DatitType initT = analyzeExpr(*st.initializer);
            if (!st.declaredType.has_value() && !initT.isError())
                t = initT;
            else if (!initT.isError() && !initT.canImplicitlyConvertTo(t))
                diags_.error("DAT3004", "State initializer type '" + initT.toString() + "' incompatible with '" + t.toString() + "'", st.span);
        }
        if (t.kind == TypeKind::Struct && !findStruct(t.structName)) {
            diags_.error("DAT3005", "Unknown struct type '" + t.structName + "' in state declaration", st.span);
        }
        st.resolvedType = t;
        declareSymbol(SymbolEntry{
            st.name,
            st.isHistory ? SymbolKind::History : SymbolKind::State,
            t,
            st.resolvedSlot,
            true,
            std::nullopt
        }, st.span);
    }

    uint32_t bufSlot = 0;
    uint64_t totalAllocatedSamples = 0;
    for (auto& b : program.buffers) {
        b.resolvedSlot = bufSlot++;
        if (b.capacityExpr) {
            inLatencyExpr_ = true;
            const DatitType capT = analyzeExpr(*b.capacityExpr);
            inLatencyExpr_ = false;
            if (!capT.isError() && !capT.isNumeric())
                diags_.error("DAT2017", "Delay/data capacity must evaluate to a numeric sample count", b.capacityExpr->span);
            const auto v48 = evalConstExprAtSampleRate(*b.capacityExpr, 48000.0, program);
            const auto v96 = evalConstExprAtSampleRate(*b.capacityExpr, 96000.0, program);
            if (!v48 || !v96 || !std::isfinite(*v48) || !std::isfinite(*v96) || *v48 <= 0.0) {
                diags_.error("DAT2017", "Delay/data '" + b.name + "' capacity must evaluate to a positive constant or samplerate expression", b.capacityExpr->span);
                b.capacity = 4096;
            } else {
                const double slope = (*v96 - *v48) / 48000.0;
                const double offset = *v48 - slope * 48000.0;
                b.scalesWithSampleRate = (std::abs(slope) > 1.0e-12);
                b.capacityPerHz = slope;
                b.capacityBaseOffset = offset;
                const int64_t c48 = static_cast<int64_t>(std::llround(*v48));
                if (c48 <= 0 || c48 > static_cast<int64_t>(kMaxBufferCapacity)) {
                    diags_.error("DAT3006", "Buffer/delay/table '" + b.name + "' capacity must be in [1, " + std::to_string(kMaxBufferCapacity) + "]", b.span);
                    b.capacity = static_cast<uint32_t>(std::clamp<int64_t>(c48, 1, kMaxBufferCapacity));
                } else {
                    b.capacity = static_cast<uint32_t>(c48);
                }
            }
        } else if (b.capacity == 0 || b.capacity > kMaxBufferCapacity) {
            diags_.error("DAT3006", "Buffer/delay/table '" + b.name + "' capacity must be in [1, " + std::to_string(kMaxBufferCapacity) + "]", b.span);
            b.capacity = std::clamp<uint32_t>(b.capacity, 1u, kMaxBufferCapacity);
        }
        totalAllocatedSamples += b.capacity;
        if (totalAllocatedSamples > kMaxBufferCapacity) {
            diags_.error("DAT3006", "Total buffer/delay/data RAM exceeds node limit of " + std::to_string(kMaxBufferCapacity) + " samples", b.span);
        }
        if (!b.presetGenerator.empty() && !isValidTableGenerator(b.presetGenerator)) {
            diags_.error("DAT3008", "Unknown table generator '" + b.presetGenerator + "' (expected sine, saw, tri, square, hann, blackman)", b.span);
        }
        for (auto& el : b.initElements) {
            if (el) {
                const DatitType et = analyzeExpr(*el);
                if (!et.isError() && !et.canImplicitlyConvertTo(DatitType::floatT()))
                    diags_.error("DAT3004", "Table initializer element must be numeric", el->span);
            }
        }
        DatitType bt = DatitType::buffer(b.capacity);
        SymbolKind sk = SymbolKind::Buffer;
        if (b.isDelay) {
            bt = DatitType::delay(b.capacity);
            sk = SymbolKind::Delay;
        } else if (b.isTable) {
            bt = DatitType::table(b.capacity);
            sk = SymbolKind::Table;
        } else if (b.isShared) {
            sk = SymbolKind::SharedData;
        }
        declareSymbol(SymbolEntry{b.name, sk, bt, b.resolvedSlot, !b.isTable, std::nullopt}, b.span);
    }

    for (size_t i = 0; i < program.spectrals.size(); ++i) {
        auto& sp = program.spectrals[i];
        sp.resolvedDeclIndex = static_cast<uint32_t>(i);
        spectralIndex_.emplace(sp.name, i);
        declareSymbol(SymbolEntry{sp.name, SymbolKind::Spectral, DatitType::floatT(), sp.resolvedDeclIndex, false, std::nullopt}, sp.span);
    }

    for (size_t i = 0; i < program.functions.size(); ++i) {
        auto& fn = program.functions[i];
        fn.resolvedFnIndex = static_cast<uint32_t>(i);
        if (!functionIndex_.emplace(fn.name, i).second) {
            diags_.error("DAT3001", "Duplicate function definition '" + fn.name + "'", fn.span);
            continue;
        }
        declareSymbol(SymbolEntry{fn.name, SymbolKind::Function, fn.returnType, fn.resolvedFnIndex, false, std::nullopt}, fn.span);
    }
}

void DatitAnalyzer::analyzeFunction(FunctionDecl& fn)
{
    pushScope();
    for (auto& p : fn.params) {
        if (p.type.kind == TypeKind::Struct && !findStruct(p.type.structName))
            diags_.error("DAT3005", "Unknown struct type '" + p.type.structName + "' in function parameter", p.span);
        p.resolvedSlot = nextLocalSlot_++;
        declareSymbol(SymbolEntry{p.name, SymbolKind::Local, p.type, p.resolvedSlot, true, std::nullopt}, p.span);
    }
    const auto prevRet = currentReturnType_;
    FunctionDecl* prevFn = currentFunction_;
    currentReturnType_ = fn.returnType;
    currentFunction_ = &fn;
    if (fn.body)
        analyzeStmt(*fn.body, false);
    currentFunction_ = prevFn;
    currentReturnType_ = prevRet;
    popScope();
}

void DatitAnalyzer::analyzeBlock(BlockStmt& blk, bool createNewScope, bool inSampleOrControlStage)
{
    if (createNewScope) pushScope();
    for (auto& st : blk.statements) {
        if (st) analyzeStmt(*st, inSampleOrControlStage);
    }
    if (createNewScope) popScope();
}

void DatitAnalyzer::analyzeVarDecl(VarDeclStmt& decl, SourceSpan span)
{
    DatitType type = decl.declaredType.value_or(DatitType::floatT());
    std::optional<ConstValue> constVal;

    if (decl.initializer) {
        const DatitType initT = analyzeExpr(*decl.initializer);
        if (!decl.declaredType.has_value() && !initT.isError())
            type = initT;
        else if (!initT.isError() && !initT.canImplicitlyConvertTo(type))
            diags_.error("DAT3004", "Cannot initialize '" + type.toString() + "' with '" + initT.toString() + "'", span);
        constVal = decl.initializer->foldedConst;
    }

    if (decl.isConst && !constVal.has_value()) {
        diags_.error("DAT3009", "Constant '" + decl.name + "' initializer is not a compile-time constant", span);
    }
    if (type.kind == TypeKind::Struct && !findStruct(type.structName)) {
        diags_.error("DAT3005", "Unknown struct type '" + type.structName + "'", span);
    }

    decl.resolvedSlot = nextLocalSlot_++;
    declareSymbol(SymbolEntry{
        decl.name,
        decl.isConst ? SymbolKind::Const : SymbolKind::Local,
        type,
        decl.resolvedSlot,
        !decl.isConst,
        decl.isConst ? constVal : std::nullopt
    }, span);
}

void DatitAnalyzer::assignLValueWritabilityCheck(const Expr& target, SourceSpan span)
{
    if (const auto* id = std::get_if<IdentExpr>(&target.node)) {
        if (inFeedScope_ && id->resolvedKind != SymbolKind::Local && id->resolvedKind != SymbolKind::SharedData) {
            diags_.error("DAT3007", "Inside 'feed' block, only local variables and 'shared data' buffers may be written (got '" + id->name + "')", span);
            return;
        }
        if (id->resolvedKind == SymbolKind::PortIn || id->resolvedKind == SymbolKind::Param
            || id->resolvedKind == SymbolKind::Const || id->resolvedKind == SymbolKind::BuiltinConst
            || id->resolvedKind == SymbolKind::Table
            || (id->resolvedKind == SymbolKind::SpectralVar && id->resolvedSlot < 3))
        {
            diags_.error("DAT3007", "Cannot assign to read-only symbol '" + id->name + "'", span);
        }
    } else if (const auto* idx = std::get_if<IndexExpr>(&target.node)) {
        if (inFeedScope_) {
            const auto* bid = idx->target ? std::get_if<IdentExpr>(&idx->target->node) : nullptr;
            if (!bid || bid->resolvedKind != SymbolKind::SharedData) {
                diags_.error("DAT3007", "Inside 'feed' block, only 'shared data' buffers may be indexed for writing", span);
                return;
            }
        }
        if (idx->target && idx->target->type.kind == TypeKind::Table)
            diags_.error("DAT3007", "Cannot write to immutable lookup table element", span);
    } else if (std::holds_alternative<MemberExpr>(target.node)) {
        // Assignability follows base object
        const auto& mem = std::get<MemberExpr>(target.node);
        if (mem.object) assignLValueWritabilityCheck(*mem.object, span);
    } else {
        diags_.error("DAT3010", "Left-hand side of assignment is not an assignable location", span);
    }
}

void DatitAnalyzer::analyzeAssign(AssignStmt& assign, SourceSpan span)
{
    if (!assign.target || !assign.value)
        return;
    const DatitType lhsT = analyzeExpr(*assign.target);
    const DatitType rhsT = analyzeExpr(*assign.value);
    assignLValueWritabilityCheck(*assign.target, span);

    if (!lhsT.isError() && !rhsT.isError()) {
        if (!rhsT.canImplicitlyConvertTo(lhsT)) {
            diags_.error("DAT3004", "Cannot assign '" + rhsT.toString() + "' to '" + lhsT.toString() + "'", span);
        }
        if (assign.op != AssignOp::Assign && (!lhsT.isNumeric() || !rhsT.isNumeric())) {
            diags_.error("DAT3011", "Compound assignment requires numeric operands", span);
        }
    }
}

void DatitAnalyzer::analyzeFor(ForRangeStmt& loop, SourceSpan span, bool inSampleOrControlStage)
{
    const DatitType startT = loop.startExpr ? analyzeExpr(*loop.startExpr) : DatitType::error();
    const DatitType endT = loop.endExpr ? analyzeExpr(*loop.endExpr) : DatitType::error();

    if (!startT.isError() && startT.kind != TypeKind::Int)
        diags_.error("DAT3004", "'for' range start must be 'int'", loop.startExpr->span);
    if (!endT.isError() && endT.kind != TypeKind::Int)
        diags_.error("DAT3004", "'for' range end must be 'int'", loop.endExpr->span);

    if (loop.startExpr && loop.endExpr && loop.startExpr->foldedConst && loop.endExpr->foldedConst) {
        const int64_t a = loop.startExpr->foldedConst->asInt();
        const int64_t b = loop.endExpr->foldedConst->asInt();
        const int64_t count = std::max<int64_t>(0, (b - a) + (loop.inclusive ? 1 : 0));
        if (count > kMaxStaticLoopIterations) {
            diags_.error("DAT3016", "Static loop bound (" + std::to_string(count) + ") exceeds real-time limit (" + std::to_string(kMaxStaticLoopIterations) + ")", span);
        }
        loop.verifiedMaxIterations = count;
    }

    pushScope();
    loop.resolvedVarSlot = nextLocalSlot_++;
    declareSymbol(SymbolEntry{loop.varName, SymbolKind::Local, DatitType::intT(), loop.resolvedVarSlot, false, std::nullopt}, span);
    ++loopDepth_;
    if (loop.body) analyzeStmt(*loop.body, inSampleOrControlStage);
    --loopDepth_;
    popScope();
}

void DatitAnalyzer::analyzeWhile(WhileStmt& loop, SourceSpan span, bool inSampleOrControlStage)
{
    if (loop.cond) {
        const DatitType ct = analyzeExpr(*loop.cond);
        if (!ct.isError() && !ct.isScalar())
            diags_.error("DAT3004", "'while' condition must evaluate to scalar/bool", loop.cond->span);
    }
    if (loop.maxIterations == 0 || loop.maxIterations > static_cast<uint32_t>(kMaxStaticLoopIterations)) {
        diags_.error("DAT3016", "'while' @max bound must be within [1, " + std::to_string(kMaxStaticLoopIterations) + "]", span);
    }
    ++loopDepth_;
    if (loop.body) analyzeStmt(*loop.body, inSampleOrControlStage);
    --loopDepth_;
}

void DatitAnalyzer::analyzeStmt(Stmt& stmt, bool inSampleOrControlStage)
{
    std::visit([&](auto& s) {
        using T = std::decay_t<decltype(s)>;
        if constexpr (std::is_same_v<T, BlockStmt>) {
            analyzeBlock(s, s.createsScope, inSampleOrControlStage);
        } else if constexpr (std::is_same_v<T, VarDeclStmt>) {
            analyzeVarDecl(s, stmt.span);
        } else if constexpr (std::is_same_v<T, TupleVarDeclStmt>) {
            analyzeTupleVarDecl(s, stmt.span);
        } else if constexpr (std::is_same_v<T, AssignStmt>) {
            analyzeAssign(s, stmt.span);
        } else if constexpr (std::is_same_v<T, ExprStmt>) {
            if (s.expr) analyzeExpr(*s.expr);
        } else if constexpr (std::is_same_v<T, IfStmt>) {
            if (s.cond) {
                const DatitType ct = analyzeExpr(*s.cond);
                if (!ct.isError() && !ct.isScalar())
                    diags_.error("DAT3004", "'if' condition must evaluate to scalar/bool", s.cond->span);
            }
            if (s.thenBranch) analyzeStmt(*s.thenBranch, inSampleOrControlStage);
            if (s.elseBranch) analyzeStmt(*s.elseBranch, inSampleOrControlStage);
        } else if constexpr (std::is_same_v<T, ForRangeStmt>) {
            analyzeFor(s, stmt.span, inSampleOrControlStage);
        } else if constexpr (std::is_same_v<T, CForStmt>) {
            analyzeCFor(s, stmt.span, inSampleOrControlStage);
        } else if constexpr (std::is_same_v<T, WhileStmt>) {
            analyzeWhile(s, stmt.span, inSampleOrControlStage);
        } else if constexpr (std::is_same_v<T, SwitchStmt>) {
            analyzeSwitch(s, stmt.span, inSampleOrControlStage);
        } else if constexpr (std::is_same_v<T, ReturnStmt>) {
            if (!currentReturnType_.has_value()) {
                diags_.error("DAT3013", "'return' is only valid inside a function", stmt.span);
                return;
            }
            if (s.value) {
                const DatitType rt = analyzeExpr(*s.value);
                if (!rt.isError() && !rt.canImplicitlyConvertTo(*currentReturnType_))
                    diags_.error("DAT3004", "Return type '" + rt.toString() + "' does not match function signature '" + currentReturnType_->toString() + "'", stmt.span);
                if (!s.extraValues.empty() && currentFunction_) {
                    currentFunction_->returnArity = static_cast<uint32_t>(1 + s.extraValues.size());
                    currentFunction_->extraReturnTypes.clear();
                    for (auto& ev : s.extraValues) {
                        const DatitType ert = ev ? analyzeExpr(*ev) : DatitType::error();
                        currentFunction_->extraReturnTypes.push_back(ert.isError() ? DatitType::floatT() : ert);
                    }
                }
            } else if (currentReturnType_->kind != TypeKind::Void) {
                diags_.error("DAT3014", "Non-void function must return a value of type '" + currentReturnType_->toString() + "'", stmt.span);
            }
        } else if constexpr (std::is_same_v<T, BreakStmt>) {
            if (loopDepth_ == 0 && switchDepth_ == 0)
                diags_.error("DAT3012", "Loop control statement outside loop or switch body", stmt.span);
        } else if constexpr (std::is_same_v<T, ContinueStmt>) {
            if (loopDepth_ == 0)
                diags_.error("DAT3012", "Loop control statement outside loop body", stmt.span);
        }
    }, stmt.node);
}

DatitType DatitAnalyzer::widenNumeric(const DatitType& a, const DatitType& b) noexcept
{
    if (a.isError() || b.isError()) return DatitType::error();
    if (a.kind == TypeKind::Float || b.kind == TypeKind::Float) return DatitType::floatT();
    if (a.kind == TypeKind::Int && b.kind == TypeKind::Int) return DatitType::intT();
    return DatitType::error();
}

std::optional<ConstValue> DatitAnalyzer::evalBinaryConst(
    BinaryOp op, const ConstValue& a, const ConstValue& b,
    const DatitType& resultType, DiagnosticBag& diags, SourceSpan span)
{
    if (resultType.kind == TypeKind::Int) {
        const int64_t x = a.asInt();
        const int64_t y = b.asInt();
        switch (op) {
        case BinaryOp::Add:    return ConstValue::fromInt(x + y);
        case BinaryOp::Sub:    return ConstValue::fromInt(x - y);
        case BinaryOp::Mul:    return ConstValue::fromInt(x * y);
        case BinaryOp::Div:
            if (y == 0) { diags.error("DAT3015", "Integer division by zero in constant expression", span); return std::nullopt; }
            return ConstValue::fromInt(x / y);
        case BinaryOp::Mod:
            if (y == 0) { diags.error("DAT3015", "Integer modulo by zero in constant expression", span); return std::nullopt; }
            return ConstValue::fromInt(x % y);
        case BinaryOp::BitAnd: return ConstValue::fromInt(x & y);
        case BinaryOp::BitOr:  return ConstValue::fromInt(x | y);
        case BinaryOp::BitXor: return ConstValue::fromInt(x ^ y);
        case BinaryOp::Shl:    return ConstValue::fromInt(x << (y & 31));
        case BinaryOp::Shr:    return ConstValue::fromInt(x >> (y & 31));
        case BinaryOp::Pow:
            return ConstValue::fromFloat(std::pow(std::max(0.0, a.asFloat()), b.asFloat()));
        default: break;
        }
    }
    if (resultType.kind == TypeKind::Float) {
        const double x = a.asFloat();
        const double y = b.asFloat();
        switch (op) {
        case BinaryOp::Add: return ConstValue::fromFloat(x + y);
        case BinaryOp::Sub: return ConstValue::fromFloat(x - y);
        case BinaryOp::Mul: return ConstValue::fromFloat(x * y);
        case BinaryOp::Div:
            if (y == 0.0) { diags.warn("DAT3015", "Float division by zero in constant expression", span); return std::nullopt; }
            return ConstValue::fromFloat(x / y);
        case BinaryOp::Mod: return (y != 0.0) ? std::optional(ConstValue::fromFloat(std::fmod(x, y))) : std::nullopt;
        case BinaryOp::Pow: return ConstValue::fromFloat(std::pow(std::max(0.0, x), y));
        default: break;
        }
    }
    if (resultType.kind == TypeKind::Bool) {
        switch (op) {
        case BinaryOp::And: return ConstValue::fromBool(a.asBool() && b.asBool());
        case BinaryOp::Or:  return ConstValue::fromBool(a.asBool() || b.asBool());
        case BinaryOp::Eq:  return ConstValue::fromBool(a.asFloat() == b.asFloat());
        case BinaryOp::Neq: return ConstValue::fromBool(a.asFloat() != b.asFloat());
        case BinaryOp::Lt:  return ConstValue::fromBool(a.asFloat() < b.asFloat());
        case BinaryOp::Le:  return ConstValue::fromBool(a.asFloat() <= b.asFloat());
        case BinaryOp::Gt:  return ConstValue::fromBool(a.asFloat() > b.asFloat());
        case BinaryOp::Ge:  return ConstValue::fromBool(a.asFloat() >= b.asFloat());
        default: break;
        }
    }
    return std::nullopt;
}

DatitType DatitAnalyzer::analyzeBinary(BinaryExpr& bin, Expr& owner)
{
    if (!bin.lhs || !bin.rhs)
        return DatitType::error();
    const DatitType lt = analyzeExpr(*bin.lhs);
    const DatitType rt = analyzeExpr(*bin.rhs);
    if (lt.isError() || rt.isError())
        return DatitType::error();

    DatitType res = DatitType::error();
    switch (bin.op) {
    case BinaryOp::Add:
    case BinaryOp::Sub:
    case BinaryOp::Mul:
    case BinaryOp::Div:
    case BinaryOp::Mod:
        if (!lt.isNumeric() || !rt.isNumeric())
            diags_.error("DAT3011", "Arithmetic operator requires numeric operands", owner.span);
        else
            res = widenNumeric(lt, rt);
        break;
    case BinaryOp::Pow:
        if (!lt.isNumeric() || !rt.isNumeric())
            diags_.error("DAT3011", "Exponentiation operator '**' requires numeric operands", owner.span);
        else
            res = DatitType::floatT();
        break;
    case BinaryOp::BitAnd:
    case BinaryOp::BitOr:
    case BinaryOp::BitXor:
    case BinaryOp::Shl:
    case BinaryOp::Shr:
        if (lt.kind != TypeKind::Int || rt.kind != TypeKind::Int)
            diags_.error("DAT3011", "Bitwise operator requires 'int' operands", owner.span);
        else
            res = DatitType::intT();
        break;
    case BinaryOp::Lt:
    case BinaryOp::Le:
    case BinaryOp::Gt:
    case BinaryOp::Ge:
        if (!lt.isNumeric() || !rt.isNumeric())
            diags_.error("DAT3011", "Comparison operator requires numeric operands", owner.span);
        else
            res = DatitType::boolT();
        break;
    case BinaryOp::Eq:
    case BinaryOp::Neq:
        if (!((lt.isNumeric() && rt.isNumeric()) || (lt == rt && lt.isScalar())))
            diags_.error("DAT3011", "Equality operator requires compatible scalar operands", owner.span);
        else
            res = DatitType::boolT();
        break;
    case BinaryOp::And:
    case BinaryOp::Or:
        if (!lt.isScalar() || !rt.isScalar())
            diags_.error("DAT3011", "Logical operator requires scalar operands", owner.span);
        else
            res = DatitType::boolT();
        break;
    }

    if (!res.isError() && bin.lhs->foldedConst && bin.rhs->foldedConst) {
        owner.foldedConst = evalBinaryConst(bin.op, *bin.lhs->foldedConst, *bin.rhs->foldedConst, res, diags_, owner.span);
    }
    return res;
}

void DatitAnalyzer::tryFoldBuiltinCall(CallExpr& call, Expr& owner)
{
    for (const auto& a : call.args) {
        if (!a || !a->foldedConst.has_value())
            return;
    }
    const auto f = [&](size_t idx) { return call.args[idx]->foldedConst->asFloat(); };
    double out = 0.0;
    bool folded = true;
    if (call.callee == "sin")            out = std::sin(f(0));
    else if (call.callee == "cos")       out = std::cos(f(0));
    else if (call.callee == "tan")       out = std::tan(f(0));
    else if (call.callee == "tanh")      out = std::tanh(f(0));
    else if (call.callee == "exp")       out = std::exp(f(0));
    else if (call.callee == "exp2")      out = std::exp2(f(0));
    else if (call.callee == "log")       out = (f(0) > 0.0) ? std::log(f(0)) : 0.0;
    else if (call.callee == "sqrt")      out = std::sqrt(std::max(0.0, f(0)));
    else if (call.callee == "abs")       out = std::abs(f(0));
    else if (call.callee == "floor")     out = std::floor(f(0));
    else if (call.callee == "ceil")      out = std::ceil(f(0));
    else if (call.callee == "round")     out = std::round(f(0));
    else if (call.callee == "pow")       out = std::pow(std::max(0.0, f(0)), f(1));
    else if (call.callee == "hypot")     out = std::hypot(f(0), f(1));
    else if (call.callee == "min")       out = std::min(f(0), f(1));
    else if (call.callee == "max")       out = std::max(f(0), f(1));
    else if (call.callee == "clamp")     out = std::clamp(f(0), f(1), f(2));
    else if (call.callee == "mix" || call.callee == "lerp") out = f(0) + (f(1) - f(0)) * f(2);
    else if (call.callee == "wrap")      out = (f(2) > f(1)) ? (f(1) + std::fmod(std::fmod(f(0) - f(1), f(2) - f(1)) + (f(2) - f(1)), f(2) - f(1))) : f(1);
    else if (call.callee == "mtof")      out = 440.0 * std::pow(2.0, (f(0) - 69.0) / 12.0);
    else if (call.callee == "ftom")      out = 69.0 + 12.0 * std::log2(std::max(1.0e-6, f(0)) / 440.0);
    else if (call.callee == "dbtoa")     out = std::pow(10.0, f(0) / 20.0);
    else if (call.callee == "atodb")     out = 20.0 * std::log10(std::max(1.0e-7, f(0)));
    else if (call.callee == "imin")      { owner.foldedConst = ConstValue::fromInt(std::min(call.args[0]->foldedConst->asInt(), call.args[1]->foldedConst->asInt())); return; }
    else if (call.callee == "imax")      { owner.foldedConst = ConstValue::fromInt(std::max(call.args[0]->foldedConst->asInt(), call.args[1]->foldedConst->asInt())); return; }
    else folded = false;

    if (folded && std::isfinite(out))
        owner.foldedConst = ConstValue::fromFloat(out);
}

DatitType DatitAnalyzer::analyzeCall(CallExpr& call, Expr& owner)
{
    if (call.isMethodCall)
        return analyzeMethodCall(call, owner);

    desugarMathAndVariadics(owner);
    if (!std::holds_alternative<CallExpr>(owner.node))
        return analyzeExpr(owner);

    std::vector<DatitType> argTypes;
    argTypes.reserve(call.args.size());
    for (auto& a : call.args) {
        argTypes.push_back(a ? analyzeExpr(*a) : DatitType::error());
    }

    if (const auto* sp = findSpectral(call.callee)) {
        if (inLatencyExpr_) {
            diags_.error("DAT3026", "Cannot call spectral block inside 'latency' expression", owner.span);
            return DatitType::error();
        }
        if (call.args.size() != 1) {
            diags_.error("DAT3018", "spectral '" + call.callee + "' expects 1 audio argument", owner.span);
            return DatitType::error();
        }
        call.isBuiltin = false;
        call.isSpectralCall = true;
        call.resolvedReceiverSlot = sp->resolvedDeclIndex;
        call.resolvedSlot = nextSpectralCallSlot_++;
        return DatitType::floatT();
    }

    if (const auto* builtin = BuiltinCatalog::find(call.callee)) {
        call.isBuiltin = true;
        call.isStatefulBuiltin = (builtin->kind == BuiltinKind::StatefulDsp);
        if (call.isStatefulBuiltin) {
            if (inLatencyExpr_) {
                diags_.error("DAT3026", "Cannot call stateful builtin '" + call.callee + "' inside 'latency' expression", owner.span);
                return DatitType::error();
            }
            call.resolvedSlot = nextStatefulSlot_++;
        }

        if (call.args.size() < builtin->minArgs || call.args.size() > builtin->maxArgs) {
            diags_.error("DAT3018", "Builtin '" + call.callee + "' expects " + std::to_string(builtin->minArgs)
                         + ".." + std::to_string(builtin->maxArgs) + " arguments, got " + std::to_string(call.args.size()), owner.span);
            return DatitType::error();
        }
        for (size_t i = 0; i < call.args.size(); ++i) {
            const DatitType expected{i < builtin->argTypes.size() ? builtin->argTypes[i] : TypeKind::Float};
            if (!argTypes[i].isError() && !argTypes[i].canImplicitlyConvertTo(expected)) {
                const bool bufOk = (expected.kind == TypeKind::Buffer && (argTypes[i].kind == TypeKind::Buffer || argTypes[i].kind == TypeKind::Delay));
                const bool trigOk = (expected.kind == TypeKind::Bool && argTypes[i].isScalar());
                if (!bufOk && !trigOk) {
                    diags_.error("DAT3004", "Argument " + std::to_string(i + 1) + " of '" + call.callee
                                 + "' expects '" + expected.toString() + "', got '" + argTypes[i].toString() + "'", call.args[i]->span);
                }
            }
        }
        if (builtin->kind == BuiltinKind::ConstantFoldable && !inLatencyExpr_)
            tryFoldBuiltinCall(call, owner);
        return DatitType{builtin->returnType};
    }

    if (const auto* fn = findFunction(call.callee)) {
        call.isBuiltin = false;
        call.resolvedSlot = fn->resolvedFnIndex;
        call.returnTypes.clear();
        call.returnTypes.push_back(fn->returnType);
        for (const auto& ert : fn->extraReturnTypes)
            call.returnTypes.push_back(ert);

        if (call.args.size() != fn->params.size()) {
            diags_.error("DAT3018", "Function '" + call.callee + "' expects " + std::to_string(fn->params.size())
                         + " arguments, got " + std::to_string(call.args.size()), owner.span);
            return fn->returnType;
        }
        for (size_t i = 0; i < call.args.size(); ++i) {
            if (!argTypes[i].isError() && !argTypes[i].canImplicitlyConvertTo(fn->params[i].type)) {
                diags_.error("DAT3004", "Argument " + std::to_string(i + 1) + " of '" + call.callee
                             + "' expects '" + fn->params[i].type.toString() + "', got '" + argTypes[i].toString() + "'", call.args[i]->span);
            }
        }
        return fn->returnType;
    }

    diags_.error("DAT3002", "Undefined function or intrinsic '" + call.callee + "'", owner.span);
    return DatitType::error();
}

DatitType DatitAnalyzer::analyzeExpr(Expr& expr)
{
    DatitType result = std::visit([&](auto& n) -> DatitType {
        using T = std::decay_t<decltype(n)>;
        if constexpr (std::is_same_v<T, LiteralExpr>) {
            expr.foldedConst = n.value;
            if (n.value.kind == ConstValue::Kind::Bool) return DatitType::boolT();
            if (n.value.kind == ConstValue::Kind::Int)  return DatitType::intT();
            return DatitType::floatT();
        } else if constexpr (std::is_same_v<T, IdentExpr>) {
            const auto* sym = lookupSymbol(n.name);
            if (!sym) {
                diags_.error("DAT3002", "Undeclared identifier '" + n.name + "'", expr.span);
                return DatitType::error();
            }
            if (inSpectralScope_ && (sym->kind == SymbolKind::PortIn || sym->kind == SymbolKind::PortOut
                || sym->kind == SymbolKind::History || sym->kind == SymbolKind::State || sym->kind == SymbolKind::Delay))
            {
                diags_.error("DAT3026", "Cannot reference '" + n.name + "' inside a spectral block", expr.span);
                return DatitType::error();
            }
            if (inLatencyExpr_ && !(sym->kind == SymbolKind::Const
                || (sym->kind == SymbolKind::BuiltinConst && sym->slot != 3)))
            {
                diags_.error("DAT3026", "'latency' expression can only reference numeric constants and 'samplerate' (got '" + n.name + "')", expr.span);
                return DatitType::error();
            }
            n.resolvedKind = sym->kind;
            n.resolvedSlot = sym->slot;
            if (sym->constValue.has_value())
                expr.foldedConst = sym->constValue;
            return sym->type;
        } else if constexpr (std::is_same_v<T, UnaryExpr>) {
            if (!n.operand) return DatitType::error();
            const DatitType ot = analyzeExpr(*n.operand);
            if (ot.isError()) return DatitType::error();
            if (n.op == UnaryOp::Neg) {
                if (!ot.isNumeric()) {
                    diags_.error("DAT3011", "Unary '-' requires numeric operand", expr.span);
                    return DatitType::error();
                }
                if (n.operand->foldedConst) {
                    expr.foldedConst = (ot.kind == TypeKind::Int)
                        ? ConstValue::fromInt(-n.operand->foldedConst->asInt())
                        : ConstValue::fromFloat(-n.operand->foldedConst->asFloat());
                }
                return ot;
            }
            if (n.op == UnaryOp::LogicalNot) {
                if (!ot.isScalar()) {
                    diags_.error("DAT3011", "Unary '!' requires scalar operand", expr.span);
                    return DatitType::error();
                }
                if (n.operand->foldedConst)
                    expr.foldedConst = ConstValue::fromBool(!n.operand->foldedConst->asBool());
                return DatitType::boolT();
            }
            if (ot.kind != TypeKind::Int) {
                diags_.error("DAT3011", "Unary '~' requires 'int' operand", expr.span);
                return DatitType::error();
            }
            if (n.operand->foldedConst)
                expr.foldedConst = ConstValue::fromInt(~n.operand->foldedConst->asInt());
            return DatitType::intT();
        } else if constexpr (std::is_same_v<T, BinaryExpr>) {
            return analyzeBinary(n, expr);
        } else if constexpr (std::is_same_v<T, UpdateExpr>) {
            if (!n.target) return DatitType::error();
            const DatitType tt = analyzeExpr(*n.target);
            assignLValueWritabilityCheck(*n.target, expr.span);
            if (!tt.isError() && !tt.isNumeric())
                diags_.error("DAT3011", "Increment/decrement requires numeric variable", expr.span);
            return tt;
        } else if constexpr (std::is_same_v<T, TernaryExpr>) {
            const DatitType ct = n.cond ? analyzeExpr(*n.cond) : DatitType::error();
            const DatitType tt = n.thenExpr ? analyzeExpr(*n.thenExpr) : DatitType::error();
            const DatitType et = n.elseExpr ? analyzeExpr(*n.elseExpr) : DatitType::error();
            if (!ct.isError() && !ct.isScalar())
                diags_.error("DAT3004", "Ternary condition must evaluate to scalar/bool", expr.span);
            if (tt.isError() || et.isError()) return DatitType::error();
            if (tt == et) {
                if (n.cond && n.cond->foldedConst)
                    expr.foldedConst = n.cond->foldedConst->asBool() ? n.thenExpr->foldedConst : n.elseExpr->foldedConst;
                return tt;
            }
            if (tt.isNumeric() && et.isNumeric())
                return widenNumeric(tt, et);
            diags_.error("DAT3004", "Ternary branches have incompatible types '" + tt.toString() + "' and '" + et.toString() + "'", expr.span);
            return DatitType::error();
        } else if constexpr (std::is_same_v<T, CastExpr>) {
            const DatitType innerT = n.expr ? analyzeExpr(*n.expr) : DatitType::error();
            if (!innerT.isError() && (!innerT.isScalar() || !n.targetType.isScalar())) {
                diags_.error("DAT3004", "Invalid cast from '" + innerT.toString() + "' to '" + n.targetType.toString() + "'", expr.span);
                return DatitType::error();
            }
            if (n.expr && n.expr->foldedConst) {
                if (n.targetType.kind == TypeKind::Float) expr.foldedConst = ConstValue::fromFloat(n.expr->foldedConst->asFloat());
                else if (n.targetType.kind == TypeKind::Int) expr.foldedConst = ConstValue::fromInt(n.expr->foldedConst->asInt());
                else if (n.targetType.kind == TypeKind::Bool) expr.foldedConst = ConstValue::fromBool(n.expr->foldedConst->asBool());
            }
            return n.targetType;
        } else if constexpr (std::is_same_v<T, CallExpr>) {
            return analyzeCall(n, expr);
        } else if constexpr (std::is_same_v<T, Z1Expr>) {
            const DatitType inT = n.input ? analyzeExpr(*n.input) : DatitType::error();
            if (!inT.isError() && !inT.canImplicitlyConvertTo(DatitType::floatT()))
                diags_.error("DAT3004", "z1(...) input must be numeric", expr.span);
            if (n.initialValue) {
                const DatitType initT = analyzeExpr(*n.initialValue);
                if (!initT.isError() && !initT.canImplicitlyConvertTo(DatitType::floatT()))
                    diags_.error("DAT3004", "z1(...) initial value must be numeric", n.initialValue->span);
            }
            n.resolvedZ1Slot = nextZ1Slot_++;
            return DatitType::floatT();
        } else if constexpr (std::is_same_v<T, PrevExpr>) {
            const auto* sym = lookupSymbol(n.targetName);
            if (!sym || (sym->kind != SymbolKind::History && sym->kind != SymbolKind::State)) {
                diags_.error("DAT3019", "prev(" + n.targetName + ") requires a declared 'history' or 'state' variable", expr.span);
                return DatitType::error();
            }
            n.resolvedKind = sym->kind;
            n.resolvedSlot = sym->slot;
            return sym->type;
        } else if constexpr (std::is_same_v<T, IndexExpr>) {
            const DatitType bt = n.target ? analyzeExpr(*n.target) : DatitType::error();
            const DatitType it = n.index ? analyzeExpr(*n.index) : DatitType::error();
            if (bt.isError()) return DatitType::error();
            if (bt.kind != TypeKind::Buffer && bt.kind != TypeKind::Table && bt.kind != TypeKind::Delay) {
                diags_.error("DAT3020", "Subscript operator '[...]' requires a buffer, data, delay, or table", expr.span);
                return DatitType::error();
            }
            if (!it.isError() && !it.isNumeric())
                diags_.error("DAT3004", "Buffer/table index must be numeric", n.index->span);
            n.resolvedCapacity = bt.length;
            if (n.index && n.index->foldedConst) {
                const int64_t idx = n.index->foldedConst->asInt();
                if (idx < 0 || idx >= static_cast<int64_t>(bt.length)) {
                    diags_.error("DAT3017", "Constant index " + std::to_string(idx) + " out of bounds for capacity " + std::to_string(bt.length), n.index->span);
                }
            }
            return DatitType::floatT();
        } else if constexpr (std::is_same_v<T, MemberExpr>) {
            const DatitType ot = n.object ? analyzeExpr(*n.object) : DatitType::error();
            if (ot.isError()) return DatitType::error();
            if (ot.kind == TypeKind::Buffer || ot.kind == TypeKind::Table || ot.kind == TypeKind::Delay) {
                if (n.fieldName == "size") {
                    expr.foldedConst = ConstValue::fromInt(static_cast<int64_t>(ot.length));
                    return DatitType::intT();
                }
            }
            if (ot.kind == TypeKind::Struct && ot.structName == "__MathNS") {
                double val = 0.0;
                bool ok = true;
                if (n.fieldName == "PI") val = kPi;
                else if (n.fieldName == "E") val = kEuler;
                else if (n.fieldName == "SQRT2") val = 1.41421356237309504880;
                else if (n.fieldName == "LN2") val = 0.69314718055994530942;
                else if (n.fieldName == "LN10") val = 2.30258509299404568402;
                else ok = false;
                if (ok) {
                    expr.foldedConst = ConstValue::fromFloat(val);
                    return DatitType::floatT();
                }
            }
            if (ot.kind != TypeKind::Struct) {
                diags_.error("DAT3021", "Member access '." + n.fieldName + "' on non-struct type '" + ot.toString() + "'", expr.span);
                return DatitType::error();
            }
            const auto* sd = findStruct(ot.structName);
            if (!sd) {
                diags_.error("DAT3005", "Unknown struct '" + ot.structName + "'", expr.span);
                return DatitType::error();
            }
            for (size_t i = 0; i < sd->fields.size(); ++i) {
                if (sd->fields[i].name == n.fieldName) {
                    n.resolvedFieldIndex = static_cast<uint32_t>(i);
                    return sd->fields[i].type;
                }
            }
            diags_.error("DAT3022", "Struct '" + sd->name + "' has no field named '" + n.fieldName + "'", expr.span);
            return DatitType::error();
        } else if constexpr (std::is_same_v<T, StructInitExpr>) {
            const auto* sd = findStruct(n.typeName);
            if (!sd) {
                diags_.error("DAT3005", "Unknown struct type '" + n.typeName + "'", expr.span);
                return DatitType::error();
            }
            for (auto& fi : n.fields) {
                const DatitType ft = fi.value ? analyzeExpr(*fi.value) : DatitType::error();
                bool matched = false;
                for (const auto& defField : sd->fields) {
                    if (defField.name == fi.fieldName) {
                        matched = true;
                        if (!ft.isError() && !ft.canImplicitlyConvertTo(defField.type))
                            diags_.error("DAT3004", "Field '" + fi.fieldName + "' expects '" + defField.type.toString() + "', got '" + ft.toString() + "'", expr.span);
                        break;
                    }
                }
                if (!matched)
                    diags_.error("DAT3022", "Struct '" + sd->name + "' has no field named '" + fi.fieldName + "'", expr.span);
            }
            return DatitType::userStruct(sd->name);
        }
        return DatitType::error();
    }, expr.node);

    expr.type = result;
    return result;
}

bool DatitAnalyzer::analyze(ProgramNode& program)
{
    discoverDynamicIoPorts(program);
    if (!checkNoRecursion(program))
        return false;
    specializeStatefulFunctions(program);

    currentProgram_ = &program;
    scopes_.clear();
    structIndex_.clear();
    functionIndex_.clear();
    spectralIndex_.clear();
    nextLocalSlot_ = 0;
    nextZ1Slot_ = 0;
    nextStatefulSlot_ = 0;
    nextSpectralCallSlot_ = 0;
    loopDepth_ = 0;
    switchDepth_ = 0;
    inSpectralScope_ = false;
    inLatencyExpr_ = false;
    inFeedScope_ = false;
    currentFunction_ = nullptr;
    currentReturnType_.reset();

    pushScope();
    registerBuiltins();
    registerDeclarations(program);

    analyzeLatency(program);

    for (auto& fn : program.functions)
        analyzeFunction(fn);

    for (auto& sp : program.spectrals)
        analyzeSpectral(sp);

    pushScope();
    for (auto& st : program.initStmts)
        if (st) analyzeStmt(*st, false);
    popScope();

    for (auto& fd : program.feeds)
        analyzeFeed(fd);

    pushScope();
    for (auto& st : program.controlStmts)
        if (st) analyzeStmt(*st, true);
    popScope();

    pushScope();
    for (auto& st : program.sampleStmts)
        if (st) analyzeStmt(*st, true);
    popScope();

    popScope();

    markBlockRateHoistable(program);

    program.totalZ1Slots = nextZ1Slot_;
    program.totalStatefulIntrinsicSlots = nextStatefulSlot_;
    program.totalSpectralCallSlots = nextSpectralCallSlot_;
    program.totalLocalSlots = nextLocalSlot_;

    return !diags_.hasErrors();
}

} // namespace plugit::core::datit
