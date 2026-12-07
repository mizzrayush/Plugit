#include "plugit/core/datit/DatitAnalyzer.h"
#include <algorithm>
#include <cmath>
#include <unordered_set>

namespace plugit::core::datit {

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kTau = 6.28318530717958647692;
constexpr double kHalfPi = 1.57079632679489661923;
constexpr double kEuler = 2.71828182845904523536;

int parseIoPortIndex(std::string_view name, std::string_view prefix) noexcept
{
    if (!name.starts_with(prefix))
        return 0;
    const std::string_view rest = name.substr(prefix.size());
    if (rest.empty() || rest.size() > 2)
        return 0;
    int val = 0;
    for (char c : rest) {
        if (c < '0' || c > '9') return 0;
        val = val * 10 + (c - '0');
    }
    return (val >= 1 && val <= 16) ? val : 0;
}

void scanExprForIo(const Expr& e, int& maxIn, int& maxOut)
{
    std::visit([&](const auto& n) {
        using T = std::decay_t<decltype(n)>;
        if constexpr (std::is_same_v<T, IdentExpr>) {
            maxIn = std::max(maxIn, parseIoPortIndex(n.name, "in"));
            maxOut = std::max(maxOut, parseIoPortIndex(n.name, "out"));
        } else if constexpr (std::is_same_v<T, UnaryExpr>) {
            if (n.operand) scanExprForIo(*n.operand, maxIn, maxOut);
        } else if constexpr (std::is_same_v<T, UpdateExpr>) {
            if (n.target) scanExprForIo(*n.target, maxIn, maxOut);
        } else if constexpr (std::is_same_v<T, CastExpr>) {
            if (n.expr) scanExprForIo(*n.expr, maxIn, maxOut);
        } else if constexpr (std::is_same_v<T, BinaryExpr>) {
            if (n.lhs) scanExprForIo(*n.lhs, maxIn, maxOut);
            if (n.rhs) scanExprForIo(*n.rhs, maxIn, maxOut);
        } else if constexpr (std::is_same_v<T, TernaryExpr>) {
            if (n.cond) scanExprForIo(*n.cond, maxIn, maxOut);
            if (n.thenExpr) scanExprForIo(*n.thenExpr, maxIn, maxOut);
            if (n.elseExpr) scanExprForIo(*n.elseExpr, maxIn, maxOut);
        } else if constexpr (std::is_same_v<T, CallExpr>) {
            if (n.receiver) scanExprForIo(*n.receiver, maxIn, maxOut);
            for (const auto& a : n.args) if (a) scanExprForIo(*a, maxIn, maxOut);
        } else if constexpr (std::is_same_v<T, Z1Expr>) {
            if (n.input) scanExprForIo(*n.input, maxIn, maxOut);
            if (n.initialValue) scanExprForIo(*n.initialValue, maxIn, maxOut);
        } else if constexpr (std::is_same_v<T, IndexExpr>) {
            if (n.target) scanExprForIo(*n.target, maxIn, maxOut);
            if (n.index) scanExprForIo(*n.index, maxIn, maxOut);
        } else if constexpr (std::is_same_v<T, MemberExpr>) {
            if (n.object) scanExprForIo(*n.object, maxIn, maxOut);
        } else if constexpr (std::is_same_v<T, StructInitExpr>) {
            for (const auto& f : n.fields) if (f.value) scanExprForIo(*f.value, maxIn, maxOut);
        }
    }, e.node);
}

void scanStmtForIo(const Stmt& s, int& maxIn, int& maxOut)
{
    std::visit([&](const auto& n) {
        using T = std::decay_t<decltype(n)>;
        if constexpr (std::is_same_v<T, BlockStmt>) {
            for (const auto& sub : n.statements) if (sub) scanStmtForIo(*sub, maxIn, maxOut);
        } else if constexpr (std::is_same_v<T, VarDeclStmt>) {
            if (n.initializer) scanExprForIo(*n.initializer, maxIn, maxOut);
        } else if constexpr (std::is_same_v<T, TupleVarDeclStmt>) {
            if (n.initializer) scanExprForIo(*n.initializer, maxIn, maxOut);
        } else if constexpr (std::is_same_v<T, AssignStmt>) {
            if (n.target) scanExprForIo(*n.target, maxIn, maxOut);
            if (n.value) scanExprForIo(*n.value, maxIn, maxOut);
        } else if constexpr (std::is_same_v<T, ExprStmt>) {
            if (n.expr) scanExprForIo(*n.expr, maxIn, maxOut);
        } else if constexpr (std::is_same_v<T, IfStmt>) {
            if (n.cond) scanExprForIo(*n.cond, maxIn, maxOut);
            if (n.thenBranch) scanStmtForIo(*n.thenBranch, maxIn, maxOut);
            if (n.elseBranch) scanStmtForIo(*n.elseBranch, maxIn, maxOut);
        } else if constexpr (std::is_same_v<T, ForRangeStmt>) {
            if (n.startExpr) scanExprForIo(*n.startExpr, maxIn, maxOut);
            if (n.endExpr) scanExprForIo(*n.endExpr, maxIn, maxOut);
            if (n.body) scanStmtForIo(*n.body, maxIn, maxOut);
        } else if constexpr (std::is_same_v<T, CForStmt>) {
            if (n.init) scanStmtForIo(*n.init, maxIn, maxOut);
            if (n.cond) scanExprForIo(*n.cond, maxIn, maxOut);
            if (n.step) scanStmtForIo(*n.step, maxIn, maxOut);
            if (n.body) scanStmtForIo(*n.body, maxIn, maxOut);
        } else if constexpr (std::is_same_v<T, WhileStmt>) {
            if (n.cond) scanExprForIo(*n.cond, maxIn, maxOut);
            if (n.body) scanStmtForIo(*n.body, maxIn, maxOut);
        } else if constexpr (std::is_same_v<T, SwitchStmt>) {
            if (n.discriminant) scanExprForIo(*n.discriminant, maxIn, maxOut);
            for (const auto& c : n.cases) {
                for (const auto& mv : c.matchValues) if (mv) scanExprForIo(*mv, maxIn, maxOut);
                for (const auto& bs : c.body) if (bs) scanStmtForIo(*bs, maxIn, maxOut);
            }
        } else if constexpr (std::is_same_v<T, ReturnStmt>) {
            if (n.value) scanExprForIo(*n.value, maxIn, maxOut);
            for (const auto& ev : n.extraValues) if (ev) scanExprForIo(*ev, maxIn, maxOut);
        }
    }, s.node);
}

ExprPtr cloneExpr(const Expr& src, const std::unordered_map<std::string, std::string>& renameMap)
{
    auto out = std::make_unique<Expr>();
    out->astId = src.astId;
    out->span = src.span;
    out->type = src.type;
    out->foldedConst = src.foldedConst;
    out->isBlockRateHoistable = src.isBlockRateHoistable;

    out->node = std::visit([&](const auto& n) -> decltype(out->node) {
        using T = std::decay_t<decltype(n)>;
        if constexpr (std::is_same_v<T, LiteralExpr>) {
            return n;
        } else if constexpr (std::is_same_v<T, IdentExpr>) {
            IdentExpr c = n;
            if (const auto it = renameMap.find(c.name); it != renameMap.end())
                c.name = it->second;
            return c;
        } else if constexpr (std::is_same_v<T, UnaryExpr>) {
            return UnaryExpr{n.op, n.operand ? cloneExpr(*n.operand, renameMap) : nullptr};
        } else if constexpr (std::is_same_v<T, BinaryExpr>) {
            return BinaryExpr{n.op, n.lhs ? cloneExpr(*n.lhs, renameMap) : nullptr, n.rhs ? cloneExpr(*n.rhs, renameMap) : nullptr};
        } else if constexpr (std::is_same_v<T, TernaryExpr>) {
            return TernaryExpr{
                n.cond ? cloneExpr(*n.cond, renameMap) : nullptr,
                n.thenExpr ? cloneExpr(*n.thenExpr, renameMap) : nullptr,
                n.elseExpr ? cloneExpr(*n.elseExpr, renameMap) : nullptr,
                n.isEager};
        } else if constexpr (std::is_same_v<T, UpdateExpr>) {
            return UpdateExpr{n.isIncrement, n.isPrefix, n.target ? cloneExpr(*n.target, renameMap) : nullptr};
        } else if constexpr (std::is_same_v<T, CastExpr>) {
            return CastExpr{n.targetType, n.expr ? cloneExpr(*n.expr, renameMap) : nullptr};
        } else if constexpr (std::is_same_v<T, CallExpr>) {
            CallExpr c;
            c.callee = n.callee;
            c.isBuiltin = n.isBuiltin;
            c.isStatefulBuiltin = n.isStatefulBuiltin;
            c.isMethodCall = n.isMethodCall;
            c.isSpectralCall = n.isSpectralCall;
            c.isSharedTarget = n.isSharedTarget;
            if (n.receiver) c.receiver = cloneExpr(*n.receiver, renameMap);
            for (const auto& a : n.args) c.args.push_back(a ? cloneExpr(*a, renameMap) : nullptr);
            return c;
        } else if constexpr (std::is_same_v<T, Z1Expr>) {
            return Z1Expr{
                n.input ? cloneExpr(*n.input, renameMap) : nullptr,
                n.initialValue ? cloneExpr(*n.initialValue, renameMap) : nullptr, 0};
        } else if constexpr (std::is_same_v<T, PrevExpr>) {
            PrevExpr c = n;
            if (const auto it = renameMap.find(c.targetName); it != renameMap.end())
                c.targetName = it->second;
            return c;
        } else if constexpr (std::is_same_v<T, IndexExpr>) {
            return IndexExpr{
                n.target ? cloneExpr(*n.target, renameMap) : nullptr,
                n.index ? cloneExpr(*n.index, renameMap) : nullptr, 0};
        } else if constexpr (std::is_same_v<T, MemberExpr>) {
            return MemberExpr{n.object ? cloneExpr(*n.object, renameMap) : nullptr, n.fieldName, 0};
        } else if constexpr (std::is_same_v<T, StructInitExpr>) {
            StructInitExpr c;
            c.typeName = n.typeName;
            for (const auto& f : n.fields)
                c.fields.push_back(StructFieldInit{f.fieldName, f.value ? cloneExpr(*f.value, renameMap) : nullptr});
            return c;
        }
    }, src.node);
    return out;
}

StmtPtr cloneStmt(const Stmt& src, const std::unordered_map<std::string, std::string>& renameMap)
{
    auto out = std::make_unique<Stmt>();
    out->astId = src.astId;
    out->span = src.span;

    out->node = std::visit([&](const auto& n) -> decltype(out->node) {
        using T = std::decay_t<decltype(n)>;
        if constexpr (std::is_same_v<T, BlockStmt>) {
            BlockStmt c;
            for (const auto& s : n.statements) if (s) c.statements.push_back(cloneStmt(*s, renameMap));
            return c;
        } else if constexpr (std::is_same_v<T, VarDeclStmt>) {
            return VarDeclStmt{n.isConst, n.name, n.declaredType, n.initializer ? cloneExpr(*n.initializer, renameMap) : nullptr, 0, false};
        } else if constexpr (std::is_same_v<T, TupleVarDeclStmt>) {
            return TupleVarDeclStmt{n.isConst, n.names, {}, {}, n.initializer ? cloneExpr(*n.initializer, renameMap) : nullptr};
        } else if constexpr (std::is_same_v<T, AssignStmt>) {
            return AssignStmt{n.op, n.target ? cloneExpr(*n.target, renameMap) : nullptr, n.value ? cloneExpr(*n.value, renameMap) : nullptr};
        } else if constexpr (std::is_same_v<T, ExprStmt>) {
            return ExprStmt{n.expr ? cloneExpr(*n.expr, renameMap) : nullptr};
        } else if constexpr (std::is_same_v<T, IfStmt>) {
            return IfStmt{
                n.cond ? cloneExpr(*n.cond, renameMap) : nullptr,
                n.thenBranch ? cloneStmt(*n.thenBranch, renameMap) : nullptr,
                n.elseBranch ? cloneStmt(*n.elseBranch, renameMap) : nullptr};
        } else if constexpr (std::is_same_v<T, ForRangeStmt>) {
            return ForRangeStmt{
                n.varName,
                n.startExpr ? cloneExpr(*n.startExpr, renameMap) : nullptr,
                n.endExpr ? cloneExpr(*n.endExpr, renameMap) : nullptr,
                n.inclusive, 0, n.verifiedMaxIterations,
                n.body ? cloneStmt(*n.body, renameMap) : nullptr};
        } else if constexpr (std::is_same_v<T, CForStmt>) {
            return CForStmt{
                n.init ? cloneStmt(*n.init, renameMap) : nullptr,
                n.cond ? cloneExpr(*n.cond, renameMap) : nullptr,
                n.step ? cloneStmt(*n.step, renameMap) : nullptr,
                n.body ? cloneStmt(*n.body, renameMap) : nullptr,
                n.maxIterations};
        } else if constexpr (std::is_same_v<T, WhileStmt>) {
            return WhileStmt{n.cond ? cloneExpr(*n.cond, renameMap) : nullptr, n.maxIterations, n.body ? cloneStmt(*n.body, renameMap) : nullptr};
        } else if constexpr (std::is_same_v<T, SwitchStmt>) {
            SwitchStmt c;
            c.discriminant = n.discriminant ? cloneExpr(*n.discriminant, renameMap) : nullptr;
            for (const auto& sc : n.cases) {
                SwitchCase cc;
                cc.isDefault = sc.isDefault;
                for (const auto& mv : sc.matchValues) cc.matchValues.push_back(mv ? cloneExpr(*mv, renameMap) : nullptr);
                for (const auto& bs : sc.body) if (bs) cc.body.push_back(cloneStmt(*bs, renameMap));
                c.cases.push_back(std::move(cc));
            }
            return c;
        } else if constexpr (std::is_same_v<T, ReturnStmt>) {
            ReturnStmt c;
            c.value = n.value ? cloneExpr(*n.value, renameMap) : nullptr;
            for (const auto& ev : n.extraValues) c.extraValues.push_back(ev ? cloneExpr(*ev, renameMap) : nullptr);
            return c;
        } else if constexpr (std::is_same_v<T, BreakStmt>) {
            return BreakStmt{};
        } else {
            return ContinueStmt{};
        }
    }, src.node);
    return out;
}

bool exprUsesStateful(const Expr& e, const std::unordered_set<std::string>& statefulFns, const std::unordered_set<std::string>& spectralNames)
{
    bool res = false;
    std::visit([&](const auto& n) {
        using T = std::decay_t<decltype(n)>;
        if constexpr (std::is_same_v<T, Z1Expr> || std::is_same_v<T, PrevExpr>) {
            res = true;
        } else if constexpr (std::is_same_v<T, CallExpr>) {
            if (const auto* sig = BuiltinCatalog::find(n.callee); sig && sig->kind == BuiltinKind::StatefulDsp)
                res = true;
            if (statefulFns.contains(n.callee) || spectralNames.contains(n.callee))
                res = true;
            if (n.isMethodCall) res = true;
            if (n.receiver && exprUsesStateful(*n.receiver, statefulFns, spectralNames)) res = true;
            for (const auto& a : n.args) if (a && exprUsesStateful(*a, statefulFns, spectralNames)) res = true;
        } else if constexpr (std::is_same_v<T, UnaryExpr>) {
            if (n.operand) res = exprUsesStateful(*n.operand, statefulFns, spectralNames);
        } else if constexpr (std::is_same_v<T, UpdateExpr>) {
            if (n.target) res = exprUsesStateful(*n.target, statefulFns, spectralNames);
        } else if constexpr (std::is_same_v<T, CastExpr>) {
            if (n.expr) res = exprUsesStateful(*n.expr, statefulFns, spectralNames);
        } else if constexpr (std::is_same_v<T, BinaryExpr>) {
            if ((n.lhs && exprUsesStateful(*n.lhs, statefulFns, spectralNames))
                || (n.rhs && exprUsesStateful(*n.rhs, statefulFns, spectralNames)))
                res = true;
        } else if constexpr (std::is_same_v<T, TernaryExpr>) {
            if ((n.cond && exprUsesStateful(*n.cond, statefulFns, spectralNames))
                || (n.thenExpr && exprUsesStateful(*n.thenExpr, statefulFns, spectralNames))
                || (n.elseExpr && exprUsesStateful(*n.elseExpr, statefulFns, spectralNames)))
                res = true;
        } else if constexpr (std::is_same_v<T, IndexExpr>) {
            if ((n.target && exprUsesStateful(*n.target, statefulFns, spectralNames))
                || (n.index && exprUsesStateful(*n.index, statefulFns, spectralNames)))
                res = true;
        } else if constexpr (std::is_same_v<T, MemberExpr>) {
            if (n.object) res = exprUsesStateful(*n.object, statefulFns, spectralNames);
        } else if constexpr (std::is_same_v<T, StructInitExpr>) {
            for (const auto& f : n.fields) if (f.value && exprUsesStateful(*f.value, statefulFns, spectralNames)) res = true;
        }
    }, e.node);
    return res;
}

bool stmtUsesStateful(const Stmt& s, const std::unordered_set<std::string>& statefulFns, const std::unordered_set<std::string>& spectralNames)
{
    bool res = false;
    std::visit([&](const auto& n) {
        using T = std::decay_t<decltype(n)>;
        if constexpr (std::is_same_v<T, BlockStmt>) {
            for (const auto& sub : n.statements) if (sub && stmtUsesStateful(*sub, statefulFns, spectralNames)) res = true;
        } else if constexpr (std::is_same_v<T, VarDeclStmt>) {
            if (n.initializer) res = exprUsesStateful(*n.initializer, statefulFns, spectralNames);
        } else if constexpr (std::is_same_v<T, TupleVarDeclStmt>) {
            if (n.initializer) res = exprUsesStateful(*n.initializer, statefulFns, spectralNames);
        } else if constexpr (std::is_same_v<T, AssignStmt>) {
            if ((n.target && exprUsesStateful(*n.target, statefulFns, spectralNames))
                || (n.value && exprUsesStateful(*n.value, statefulFns, spectralNames)))
                res = true;
        } else if constexpr (std::is_same_v<T, ExprStmt>) {
            if (n.expr) res = exprUsesStateful(*n.expr, statefulFns, spectralNames);
        } else if constexpr (std::is_same_v<T, IfStmt>) {
            if ((n.cond && exprUsesStateful(*n.cond, statefulFns, spectralNames))
                || (n.thenBranch && stmtUsesStateful(*n.thenBranch, statefulFns, spectralNames))
                || (n.elseBranch && stmtUsesStateful(*n.elseBranch, statefulFns, spectralNames)))
                res = true;
        } else if constexpr (std::is_same_v<T, ForRangeStmt>) {
            if (n.body) res = stmtUsesStateful(*n.body, statefulFns, spectralNames);
        } else if constexpr (std::is_same_v<T, CForStmt>) {
            if ((n.init && stmtUsesStateful(*n.init, statefulFns, spectralNames))
                || (n.cond && exprUsesStateful(*n.cond, statefulFns, spectralNames))
                || (n.step && stmtUsesStateful(*n.step, statefulFns, spectralNames))
                || (n.body && stmtUsesStateful(*n.body, statefulFns, spectralNames)))
                res = true;
        } else if constexpr (std::is_same_v<T, WhileStmt>) {
            if ((n.cond && exprUsesStateful(*n.cond, statefulFns, spectralNames))
                || (n.body && stmtUsesStateful(*n.body, statefulFns, spectralNames)))
                res = true;
        } else if constexpr (std::is_same_v<T, SwitchStmt>) {
            if (n.discriminant && exprUsesStateful(*n.discriminant, statefulFns, spectralNames)) res = true;
            for (const auto& c : n.cases)
                for (const auto& bs : c.body) if (bs && stmtUsesStateful(*bs, statefulFns, spectralNames)) res = true;
        } else if constexpr (std::is_same_v<T, ReturnStmt>) {
            if (n.value && exprUsesStateful(*n.value, statefulFns, spectralNames)) res = true;
            for (const auto& ev : n.extraValues) if (ev && exprUsesStateful(*ev, statefulFns, spectralNames)) res = true;
        }
    }, s.node);
    return res;
}

bool isValidSpectralFrameSize(uint32_t n) noexcept
{
    switch (n) {
    case 64: case 128: case 256: case 512: case 1024: case 2048: case 4096: case 8192: case 16384:
        return true;
    default:
        return false;
    }
}

void collectCalleeNamesExpr(const Expr& e, std::unordered_set<std::string>& out)
{
    std::visit([&](const auto& n) {
        using T = std::decay_t<decltype(n)>;
        if constexpr (std::is_same_v<T, CallExpr>) {
            if (!n.isMethodCall) out.insert(n.callee);
            if (n.receiver) collectCalleeNamesExpr(*n.receiver, out);
            for (const auto& a : n.args) if (a) collectCalleeNamesExpr(*a, out);
        } else if constexpr (std::is_same_v<T, UnaryExpr>) {
            if (n.operand) collectCalleeNamesExpr(*n.operand, out);
        } else if constexpr (std::is_same_v<T, UpdateExpr>) {
            if (n.target) collectCalleeNamesExpr(*n.target, out);
        } else if constexpr (std::is_same_v<T, CastExpr>) {
            if (n.expr) collectCalleeNamesExpr(*n.expr, out);
        } else if constexpr (std::is_same_v<T, BinaryExpr>) {
            if (n.lhs) collectCalleeNamesExpr(*n.lhs, out);
            if (n.rhs) collectCalleeNamesExpr(*n.rhs, out);
        } else if constexpr (std::is_same_v<T, TernaryExpr>) {
            if (n.cond) collectCalleeNamesExpr(*n.cond, out);
            if (n.thenExpr) collectCalleeNamesExpr(*n.thenExpr, out);
            if (n.elseExpr) collectCalleeNamesExpr(*n.elseExpr, out);
        } else if constexpr (std::is_same_v<T, IndexExpr>) {
            if (n.target) collectCalleeNamesExpr(*n.target, out);
            if (n.index) collectCalleeNamesExpr(*n.index, out);
        } else if constexpr (std::is_same_v<T, MemberExpr>) {
            if (n.object) collectCalleeNamesExpr(*n.object, out);
        } else if constexpr (std::is_same_v<T, StructInitExpr>) {
            for (const auto& f : n.fields) if (f.value) collectCalleeNamesExpr(*f.value, out);
        }
    }, e.node);
}

void collectCalleeNamesStmt(const Stmt& s, std::unordered_set<std::string>& out)
{
    std::visit([&](const auto& n) {
        using T = std::decay_t<decltype(n)>;
        if constexpr (std::is_same_v<T, BlockStmt>) {
            for (const auto& sub : n.statements) if (sub) collectCalleeNamesStmt(*sub, out);
        } else if constexpr (std::is_same_v<T, VarDeclStmt>) {
            if (n.initializer) collectCalleeNamesExpr(*n.initializer, out);
        } else if constexpr (std::is_same_v<T, TupleVarDeclStmt>) {
            if (n.initializer) collectCalleeNamesExpr(*n.initializer, out);
        } else if constexpr (std::is_same_v<T, AssignStmt>) {
            if (n.target) collectCalleeNamesExpr(*n.target, out);
            if (n.value) collectCalleeNamesExpr(*n.value, out);
        } else if constexpr (std::is_same_v<T, ExprStmt>) {
            if (n.expr) collectCalleeNamesExpr(*n.expr, out);
        } else if constexpr (std::is_same_v<T, IfStmt>) {
            if (n.cond) collectCalleeNamesExpr(*n.cond, out);
            if (n.thenBranch) collectCalleeNamesStmt(*n.thenBranch, out);
            if (n.elseBranch) collectCalleeNamesStmt(*n.elseBranch, out);
        } else if constexpr (std::is_same_v<T, ForRangeStmt>) {
            if (n.startExpr) collectCalleeNamesExpr(*n.startExpr, out);
            if (n.endExpr) collectCalleeNamesExpr(*n.endExpr, out);
            if (n.body) collectCalleeNamesStmt(*n.body, out);
        } else if constexpr (std::is_same_v<T, CForStmt>) {
            if (n.init) collectCalleeNamesStmt(*n.init, out);
            if (n.cond) collectCalleeNamesExpr(*n.cond, out);
            if (n.step) collectCalleeNamesStmt(*n.step, out);
            if (n.body) collectCalleeNamesStmt(*n.body, out);
        } else if constexpr (std::is_same_v<T, WhileStmt>) {
            if (n.cond) collectCalleeNamesExpr(*n.cond, out);
            if (n.body) collectCalleeNamesStmt(*n.body, out);
        } else if constexpr (std::is_same_v<T, SwitchStmt>) {
            if (n.discriminant) collectCalleeNamesExpr(*n.discriminant, out);
            for (const auto& c : n.cases)
                for (const auto& bs : c.body) if (bs) collectCalleeNamesStmt(*bs, out);
        } else if constexpr (std::is_same_v<T, ReturnStmt>) {
            if (n.value) collectCalleeNamesExpr(*n.value, out);
            for (const auto& ev : n.extraValues) if (ev) collectCalleeNamesExpr(*ev, out);
        }
    }, s.node);
}

bool isExprBlockInvariant(const Expr& e, const std::unordered_set<uint32_t>& invariantLocalSlots, const std::unordered_set<std::string>& pureFnNames)
{
    if (e.foldedConst.has_value())
        return true;

    return std::visit([&](const auto& n) -> bool {
        using T = std::decay_t<decltype(n)>;
        if constexpr (std::is_same_v<T, LiteralExpr>) {
            return true;
        } else if constexpr (std::is_same_v<T, IdentExpr>) {
            if (n.resolvedKind == SymbolKind::Param || n.resolvedKind == SymbolKind::Const)
                return true;
            if (n.resolvedKind == SymbolKind::BuiltinConst)
                return n.resolvedSlot != 3; // SAMPLE_INDEX varies per sample
            if (n.resolvedKind == SymbolKind::Local)
                return invariantLocalSlots.contains(n.resolvedSlot);
            return false;
        } else if constexpr (std::is_same_v<T, UnaryExpr>) {
            return n.operand && isExprBlockInvariant(*n.operand, invariantLocalSlots, pureFnNames);
        } else if constexpr (std::is_same_v<T, CastExpr>) {
            return n.expr && isExprBlockInvariant(*n.expr, invariantLocalSlots, pureFnNames);
        } else if constexpr (std::is_same_v<T, BinaryExpr>) {
            return n.lhs && n.rhs
                && isExprBlockInvariant(*n.lhs, invariantLocalSlots, pureFnNames)
                && isExprBlockInvariant(*n.rhs, invariantLocalSlots, pureFnNames);
        } else if constexpr (std::is_same_v<T, TernaryExpr>) {
            return n.cond && n.thenExpr && n.elseExpr
                && isExprBlockInvariant(*n.cond, invariantLocalSlots, pureFnNames)
                && isExprBlockInvariant(*n.thenExpr, invariantLocalSlots, pureFnNames)
                && isExprBlockInvariant(*n.elseExpr, invariantLocalSlots, pureFnNames);
        } else if constexpr (std::is_same_v<T, CallExpr>) {
            if (n.isMethodCall || n.isStatefulBuiltin || n.isSpectralCall)
                return false;
            if (!n.isBuiltin && !pureFnNames.contains(n.callee))
                return false;
            for (const auto& a : n.args)
                if (!a || !isExprBlockInvariant(*a, invariantLocalSlots, pureFnNames)) return false;
            return true;
        } else {
            return false;
        }
    }, e.node);
}

} // namespace

void DatitAnalyzer::discoverDynamicIoPorts(ProgramNode& program)
{
    int maxIn = 0;
    int maxOut = 0;
    for (const auto& s : program.initStmts)    if (s) scanStmtForIo(*s, maxIn, maxOut);
    for (const auto& s : program.controlStmts) if (s) scanStmtForIo(*s, maxIn, maxOut);
    for (const auto& s : program.sampleStmts)  if (s) scanStmtForIo(*s, maxIn, maxOut);
    for (const auto& f : program.functions)    if (f.body) scanStmtForIo(*f.body, maxIn, maxOut);

    if (maxIn == 0 && maxOut == 0)
        return;

    auto hasPortNamed = [&](std::string_view n, bool isOut) {
        for (const auto& p : program.ports)
            if (p.isOutput == isOut && p.name == n) return true;
        return false;
    };

    if (maxIn > 0) {
        program.usesDynamicIo = true;
        for (int i = 1; i <= maxIn; ++i) {
            const std::string nm = "in" + std::to_string(i);
            if (!hasPortNamed(nm, false))
                program.ports.push_back(PortDecl{{}, false, nm, SignalDomain::Audio, 0});
        }
    }
    if (maxOut > 0) {
        program.usesDynamicIo = true;
        for (int i = 1; i <= maxOut; ++i) {
            const std::string nm = "out" + std::to_string(i);
            if (!hasPortNamed(nm, true))
                program.ports.push_back(PortDecl{{}, true, nm, SignalDomain::Audio, 0});
        }
    }
}

void DatitAnalyzer::desugarMathAndVariadics(Expr& expr)
{
    if (auto* call = std::get_if<CallExpr>(&expr.node)) {
        if (call->isMethodCall && call->receiver) {
            if (const auto* id = std::get_if<IdentExpr>(&call->receiver->node); id && id->name == "Math") {
                call->isMethodCall = false;
                call->receiver.reset();
            }
        }
        // Desugar variadic min(a, b, c, ...) / max(a, b, c, ...) cleanly to binary tree
        if (!call->isMethodCall && (call->callee == "min" || call->callee == "max") && call->args.size() > 2) {
            std::string fnName = call->callee;
            ExprPtr acc = std::move(call->args[0]);
            for (size_t i = 1; i < call->args.size(); ++i) {
                CallExpr nested;
                nested.callee = fnName;
                nested.args.push_back(std::move(acc));
                nested.args.push_back(std::move(call->args[i]));
                acc = std::make_unique<Expr>(Expr{expr.astId, expr.span, {}, {}, false, std::move(nested)});
            }
            expr = std::move(*acc);
            return;
        }
        // Default omitted wrap(x) -> wrap(x, 0.0, 1.0) and fold(x) -> fold(x, -1.0, 1.0)
        if (!call->isMethodCall && call->callee == "wrap" && call->args.size() == 1) {
            call->args.push_back(std::make_unique<Expr>(Expr{0, expr.span, DatitType::floatT(), ConstValue::fromFloat(0.0), false, LiteralExpr{ConstValue::fromFloat(0.0)}}));
            call->args.push_back(std::make_unique<Expr>(Expr{0, expr.span, DatitType::floatT(), ConstValue::fromFloat(1.0), false, LiteralExpr{ConstValue::fromFloat(1.0)}}));
        } else if (!call->isMethodCall && call->callee == "fold" && call->args.size() == 1) {
            call->args.push_back(std::make_unique<Expr>(Expr{0, expr.span, DatitType::floatT(), ConstValue::fromFloat(-1.0), false, LiteralExpr{ConstValue::fromFloat(-1.0)}}));
            call->args.push_back(std::make_unique<Expr>(Expr{0, expr.span, DatitType::floatT(), ConstValue::fromFloat(1.0), false, LiteralExpr{ConstValue::fromFloat(1.0)}}));
        }
    }
}

bool DatitAnalyzer::checkNoRecursion(const ProgramNode& program)
{
    std::unordered_map<std::string, size_t> fnMap;
    for (size_t i = 0; i < program.functions.size(); ++i)
        fnMap[program.functions[i].name] = i;

    std::vector<std::unordered_set<size_t>> adj(program.functions.size());
    for (size_t i = 0; i < program.functions.size(); ++i) {
        if (!program.functions[i].body) continue;
        std::unordered_set<std::string> calls;
        collectCalleeNamesStmt(*program.functions[i].body, calls);
        for (const auto& c : calls) {
            if (const auto it = fnMap.find(c); it != fnMap.end())
                adj[i].insert(it->second);
        }
    }

    std::vector<int> state(program.functions.size(), 0); // 0=unvisited, 1=visiting, 2=done
    auto dfs = [&](auto& self, size_t u) -> bool {
        state[u] = 1;
        for (size_t v : adj[u]) {
            if (state[v] == 1) {
                diags_.error("DAT3025", "Recursion is not allowed in Datit DSP function '" + program.functions[v].name + "'", program.functions[u].span);
                return false;
            }
            if (state[v] == 0 && !self(self, v))
                return false;
        }
        state[u] = 2;
        return true;
    };
    for (size_t i = 0; i < program.functions.size(); ++i) {
        if (state[i] == 0 && !dfs(dfs, i))
            return false;
    }
    return true;
}

void DatitAnalyzer::specializeStatefulFunctions(ProgramNode& program)
{
    if (program.functions.empty())
        return;

    std::unordered_set<std::string> spectralNames;
    for (const auto& sp : program.spectrals) spectralNames.insert(sp.name);

    std::unordered_set<std::string> statefulFns;
    for (auto& fn : program.functions) {
        if (!fn.localStates.empty() || !fn.localBuffers.empty() || fn.hasFunctionState
            || (fn.body && stmtUsesStateful(*fn.body, statefulFns, spectralNames)))
        {
            fn.hasFunctionState = true;
            statefulFns.insert(fn.name);
        }
    }
    // Transitive propagation (up to functions.size() iterations)
    for (size_t pass = 0; pass < program.functions.size(); ++pass) {
        bool changed = false;
        for (auto& fn : program.functions) {
            if (!fn.hasFunctionState && fn.body && stmtUsesStateful(*fn.body, statefulFns, spectralNames)) {
                fn.hasFunctionState = true;
                statefulFns.insert(fn.name);
                changed = true;
            }
        }
        if (!changed) break;
    }

    if (statefulFns.empty())
        return;

    std::unordered_map<std::string, size_t> templateByName;
    for (size_t i = 0; i < program.functions.size(); ++i)
        templateByName[program.functions[i].name] = i;

    uint32_t nextInstanceId = 1;
    std::vector<FunctionDecl> clonedFunctions;
    std::vector<int> clonedDepths;

    auto rewriteExpr = [&](auto& selfE, Expr& e, int depth) -> void {
        if (depth > 24) return;
        std::visit([&](auto& n) {
            using T = std::decay_t<decltype(n)>;
            if constexpr (std::is_same_v<T, CallExpr>) {
                if (n.receiver) selfE(selfE, *n.receiver, depth);
                for (auto& a : n.args) if (a) selfE(selfE, *a, depth);
                if (!n.isMethodCall && statefulFns.contains(n.callee)) {
                    const size_t tmplIdx = templateByName.at(n.callee);
                    const FunctionDecl& tmpl = program.functions[tmplIdx];
                    const uint32_t csId = nextInstanceId++;
                    const std::string cloneName = tmpl.name + "__cs_" + std::to_string(csId);

                    std::unordered_map<std::string, std::string> renameMap;
                    for (const auto& ls : tmpl.localStates) {
                        const std::string promoted = "__fn_" + std::to_string(csId) + "_" + ls.name;
                        renameMap[ls.name] = promoted;
                        StateDecl promotedSt;
                        promotedSt.span = ls.span;
                        promotedSt.isHistory = ls.isHistory;
                        promotedSt.name = promoted;
                        promotedSt.declaredType = ls.declaredType;
                        if (ls.initializer) promotedSt.initializer = cloneExpr(*ls.initializer, renameMap);
                        program.states.push_back(std::move(promotedSt));
                    }
                    for (const auto& lb : tmpl.localBuffers) {
                        const std::string promoted = "__fn_" + std::to_string(csId) + "_" + lb.name;
                        renameMap[lb.name] = promoted;
                        BufferDecl promotedBuf;
                        promotedBuf.span = lb.span;
                        promotedBuf.isTable = lb.isTable;
                        promotedBuf.isDelay = lb.isDelay;
                        promotedBuf.isShared = false;
                        promotedBuf.isData = lb.isData;
                        promotedBuf.name = promoted;
                        promotedBuf.capacity = lb.capacity;
                        if (lb.capacityExpr)
                            promotedBuf.capacityExpr = cloneExpr(*lb.capacityExpr, renameMap);
                        promotedBuf.capacityPerHz = lb.capacityPerHz;
                        promotedBuf.capacityBaseOffset = lb.capacityBaseOffset;
                        promotedBuf.scalesWithSampleRate = lb.scalesWithSampleRate;
                        promotedBuf.presetGenerator = lb.presetGenerator;
                        program.buffers.push_back(std::move(promotedBuf));
                    }

                    FunctionDecl cloned;
                    cloned.span = tmpl.span;
                    cloned.isInline = tmpl.isInline;
                    cloned.name = cloneName;
                    cloned.params = tmpl.params;
                    cloned.returnType = tmpl.returnType;
                    cloned.extraReturnTypes = tmpl.extraReturnTypes;
                    cloned.returnArity = tmpl.returnArity;
                    cloned.hasFunctionState = false;
                    if (tmpl.body)
                        cloned.body = cloneStmt(*tmpl.body, renameMap);
                    n.callee = cloneName;
                    clonedFunctions.push_back(std::move(cloned));
                    clonedDepths.push_back(depth + 1);
                }
            } else if constexpr (std::is_same_v<T, UnaryExpr>) {
                if (n.operand) selfE(selfE, *n.operand, depth);
            } else if constexpr (std::is_same_v<T, UpdateExpr>) {
                if (n.target) selfE(selfE, *n.target, depth);
            } else if constexpr (std::is_same_v<T, CastExpr>) {
                if (n.expr) selfE(selfE, *n.expr, depth);
            } else if constexpr (std::is_same_v<T, BinaryExpr>) {
                if (n.lhs) selfE(selfE, *n.lhs, depth);
                if (n.rhs) selfE(selfE, *n.rhs, depth);
            } else if constexpr (std::is_same_v<T, TernaryExpr>) {
                if (n.cond) selfE(selfE, *n.cond, depth);
                if (n.thenExpr) selfE(selfE, *n.thenExpr, depth);
                if (n.elseExpr) selfE(selfE, *n.elseExpr, depth);
            } else if constexpr (std::is_same_v<T, IndexExpr>) {
                if (n.target) selfE(selfE, *n.target, depth);
                if (n.index) selfE(selfE, *n.index, depth);
            } else if constexpr (std::is_same_v<T, MemberExpr>) {
                if (n.object) selfE(selfE, *n.object, depth);
            } else if constexpr (std::is_same_v<T, StructInitExpr>) {
                for (auto& f : n.fields) if (f.value) selfE(selfE, *f.value, depth);
            }
        }, e.node);
    };

    auto rewriteStmt = [&](auto& selfS, Stmt& s, int depth) -> void {
        if (depth > 24) return;
        std::visit([&](auto& n) {
            using T = std::decay_t<decltype(n)>;
            if constexpr (std::is_same_v<T, BlockStmt>) {
                for (auto& sub : n.statements) if (sub) selfS(selfS, *sub, depth);
            } else if constexpr (std::is_same_v<T, VarDeclStmt>) {
                if (n.initializer) rewriteExpr(rewriteExpr, *n.initializer, depth);
            } else if constexpr (std::is_same_v<T, TupleVarDeclStmt>) {
                if (n.initializer) rewriteExpr(rewriteExpr, *n.initializer, depth);
            } else if constexpr (std::is_same_v<T, AssignStmt>) {
                if (n.target) rewriteExpr(rewriteExpr, *n.target, depth);
                if (n.value) rewriteExpr(rewriteExpr, *n.value, depth);
            } else if constexpr (std::is_same_v<T, ExprStmt>) {
                if (n.expr) rewriteExpr(rewriteExpr, *n.expr, depth);
            } else if constexpr (std::is_same_v<T, IfStmt>) {
                if (n.cond) rewriteExpr(rewriteExpr, *n.cond, depth);
                if (n.thenBranch) selfS(selfS, *n.thenBranch, depth);
                if (n.elseBranch) selfS(selfS, *n.elseBranch, depth);
            } else if constexpr (std::is_same_v<T, ForRangeStmt>) {
                if (n.body) selfS(selfS, *n.body, depth);
            } else if constexpr (std::is_same_v<T, CForStmt>) {
                if (n.init) selfS(selfS, *n.init, depth);
                if (n.cond) rewriteExpr(rewriteExpr, *n.cond, depth);
                if (n.step) selfS(selfS, *n.step, depth);
                if (n.body) selfS(selfS, *n.body, depth);
            } else if constexpr (std::is_same_v<T, WhileStmt>) {
                if (n.cond) rewriteExpr(rewriteExpr, *n.cond, depth);
                if (n.body) selfS(selfS, *n.body, depth);
            } else if constexpr (std::is_same_v<T, SwitchStmt>) {
                if (n.discriminant) rewriteExpr(rewriteExpr, *n.discriminant, depth);
                for (auto& c : n.cases) for (auto& bs : c.body) if (bs) selfS(selfS, *bs, depth);
            } else if constexpr (std::is_same_v<T, ReturnStmt>) {
                if (n.value) rewriteExpr(rewriteExpr, *n.value, depth);
                for (auto& ev : n.extraValues) if (ev) rewriteExpr(rewriteExpr, *ev, depth);
            }
        }, s.node);
    };

    for (auto& s : program.initStmts)    if (s) rewriteStmt(rewriteStmt, *s, 0);
    for (auto& s : program.controlStmts) if (s) rewriteStmt(rewriteStmt, *s, 0);
    for (auto& s : program.sampleStmts)  if (s) rewriteStmt(rewriteStmt, *s, 0);
    for (auto& fd : program.feeds)       for (auto& s : fd.body) if (s) rewriteStmt(rewriteStmt, *s, 0);

    // Iteratively specialize calls inside newly cloned functions (supports nested stateful function calls!)
    for (size_t idx = 0; idx < clonedFunctions.size(); ++idx) {
        if (clonedFunctions[idx].body)
            rewriteStmt(rewriteStmt, *clonedFunctions[idx].body, clonedDepths[idx]);
    }

    // Remove raw stateful templates so unspecialized templates aren't analyzed with unpromoted localStates
    std::vector<FunctionDecl> finalFns;
    for (auto& fn : program.functions) {
        if (!fn.hasFunctionState)
            finalFns.push_back(std::move(fn));
    }
    for (auto& cf : clonedFunctions)
        finalFns.push_back(std::move(cf));
    program.functions = std::move(finalFns);
}

void collectMutatedLocalsExpr(const Expr& e, std::unordered_set<uint32_t>& mutated)
{
    std::visit([&](const auto& n) {
        using T = std::decay_t<decltype(n)>;
        if constexpr (std::is_same_v<T, UpdateExpr>) {
            if (n.target) {
                if (const auto* id = std::get_if<IdentExpr>(&n.target->node); id && id->resolvedKind == SymbolKind::Local)
                    mutated.insert(id->resolvedSlot);
                collectMutatedLocalsExpr(*n.target, mutated);
            }
        } else if constexpr (std::is_same_v<T, UnaryExpr>) {
            if (n.operand) collectMutatedLocalsExpr(*n.operand, mutated);
        } else if constexpr (std::is_same_v<T, CastExpr>) {
            if (n.expr) collectMutatedLocalsExpr(*n.expr, mutated);
        } else if constexpr (std::is_same_v<T, BinaryExpr>) {
            if (n.lhs) collectMutatedLocalsExpr(*n.lhs, mutated);
            if (n.rhs) collectMutatedLocalsExpr(*n.rhs, mutated);
        } else if constexpr (std::is_same_v<T, TernaryExpr>) {
            if (n.cond) collectMutatedLocalsExpr(*n.cond, mutated);
            if (n.thenExpr) collectMutatedLocalsExpr(*n.thenExpr, mutated);
            if (n.elseExpr) collectMutatedLocalsExpr(*n.elseExpr, mutated);
        } else if constexpr (std::is_same_v<T, CallExpr>) {
            if (n.receiver) collectMutatedLocalsExpr(*n.receiver, mutated);
            for (const auto& a : n.args) if (a) collectMutatedLocalsExpr(*a, mutated);
        } else if constexpr (std::is_same_v<T, Z1Expr>) {
            if (n.input) collectMutatedLocalsExpr(*n.input, mutated);
            if (n.initialValue) collectMutatedLocalsExpr(*n.initialValue, mutated);
        } else if constexpr (std::is_same_v<T, IndexExpr>) {
            if (n.target) collectMutatedLocalsExpr(*n.target, mutated);
            if (n.index) collectMutatedLocalsExpr(*n.index, mutated);
        } else if constexpr (std::is_same_v<T, MemberExpr>) {
            if (n.object) collectMutatedLocalsExpr(*n.object, mutated);
        } else if constexpr (std::is_same_v<T, StructInitExpr>) {
            for (const auto& f : n.fields) if (f.value) collectMutatedLocalsExpr(*f.value, mutated);
        }
    }, e.node);
}

void collectMutatedLocalsStmt(const Stmt& s, std::unordered_set<uint32_t>& mutated)
{
    std::visit([&](const auto& n) {
        using T = std::decay_t<decltype(n)>;
        if constexpr (std::is_same_v<T, BlockStmt>) {
            for (const auto& sub : n.statements) if (sub) collectMutatedLocalsStmt(*sub, mutated);
        } else if constexpr (std::is_same_v<T, VarDeclStmt>) {
            if (n.initializer) collectMutatedLocalsExpr(*n.initializer, mutated);
        } else if constexpr (std::is_same_v<T, TupleVarDeclStmt>) {
            if (n.initializer) collectMutatedLocalsExpr(*n.initializer, mutated);
        } else if constexpr (std::is_same_v<T, AssignStmt>) {
            if (n.target) {
                if (const auto* id = std::get_if<IdentExpr>(&n.target->node); id && id->resolvedKind == SymbolKind::Local)
                    mutated.insert(id->resolvedSlot);
                collectMutatedLocalsExpr(*n.target, mutated);
            }
            if (n.value) collectMutatedLocalsExpr(*n.value, mutated);
        } else if constexpr (std::is_same_v<T, ExprStmt>) {
            if (n.expr) collectMutatedLocalsExpr(*n.expr, mutated);
        } else if constexpr (std::is_same_v<T, IfStmt>) {
            if (n.cond) collectMutatedLocalsExpr(*n.cond, mutated);
            if (n.thenBranch) collectMutatedLocalsStmt(*n.thenBranch, mutated);
            if (n.elseBranch) collectMutatedLocalsStmt(*n.elseBranch, mutated);
        } else if constexpr (std::is_same_v<T, ForRangeStmt>) {
            if (n.body) collectMutatedLocalsStmt(*n.body, mutated);
        } else if constexpr (std::is_same_v<T, CForStmt>) {
            if (n.init) collectMutatedLocalsStmt(*n.init, mutated);
            if (n.cond) collectMutatedLocalsExpr(*n.cond, mutated);
            if (n.step) collectMutatedLocalsStmt(*n.step, mutated);
            if (n.body) collectMutatedLocalsStmt(*n.body, mutated);
        } else if constexpr (std::is_same_v<T, WhileStmt>) {
            if (n.cond) collectMutatedLocalsExpr(*n.cond, mutated);
            if (n.body) collectMutatedLocalsStmt(*n.body, mutated);
        } else if constexpr (std::is_same_v<T, SwitchStmt>) {
            if (n.discriminant) collectMutatedLocalsExpr(*n.discriminant, mutated);
            for (const auto& c : n.cases)
                for (const auto& bs : c.body) if (bs) collectMutatedLocalsStmt(*bs, mutated);
        } else if constexpr (std::is_same_v<T, ReturnStmt>) {
            if (n.value) collectMutatedLocalsExpr(*n.value, mutated);
            for (const auto& ev : n.extraValues) if (ev) collectMutatedLocalsExpr(*ev, mutated);
        }
    }, s.node);
}

void DatitAnalyzer::markBlockRateHoistable(ProgramNode& program)
{
    std::unordered_set<uint32_t> mutatedLocals;
    for (const auto& s : program.sampleStmts) {
        if (s) collectMutatedLocalsStmt(*s, mutatedLocals);
    }

    std::unordered_set<std::string> pureFnNames;
    std::unordered_set<std::string> spectralNames;
    for (const auto& sp : program.spectrals) spectralNames.insert(sp.name);
    for (const auto& fn : program.functions) {
        if (!fn.hasFunctionState && (!fn.body || !stmtUsesStateful(*fn.body, {}, spectralNames)))
            pureFnNames.insert(fn.name);
    }

    std::unordered_set<uint32_t> invariantLocalSlots;
    for (auto& s : program.sampleStmts) {
        if (!s) continue;
        if (auto* vd = std::get_if<VarDeclStmt>(&s->node)) {
            if (!vd->isConst && vd->initializer && !vd->initializer->foldedConst.has_value()
                && !mutatedLocals.contains(vd->resolvedSlot)
                && (!vd->declaredType.has_value() || vd->declaredType->kind != TypeKind::Struct)
                && isExprBlockInvariant(*vd->initializer, invariantLocalSlots, pureFnNames))
            {
                vd->isBlockRateHoistable = true;
                invariantLocalSlots.insert(vd->resolvedSlot);
            }
        }
    }
}

std::optional<double> DatitAnalyzer::evalConstExprAtSampleRate(const Expr& expr, double sampleRate, const ProgramNode& prog)
{
    if (expr.foldedConst)
        return expr.foldedConst->asFloat();

    return std::visit([&](const auto& n) -> std::optional<double> {
        using T = std::decay_t<decltype(n)>;
        if constexpr (std::is_same_v<T, LiteralExpr>) {
            return n.value.asFloat();
        } else if constexpr (std::is_same_v<T, IdentExpr>) {
            if (n.resolvedKind == SymbolKind::BuiltinConst) {
                if (n.resolvedSlot == 0) return sampleRate;
                if (n.resolvedSlot == 1) return 1.0 / sampleRate;
                if (n.resolvedSlot == 2) return 0.5 * sampleRate;
                if (n.resolvedSlot == 4) return kPi;
                if (n.resolvedSlot == 5) return kTau;
                if (n.resolvedSlot == 6) return kEuler;
                if (n.resolvedSlot == 7) return 64.0;
                if (n.resolvedSlot == 8) return kHalfPi;
            }
            for (const auto& c : prog.consts) {
                if (c.name == n.name && c.initializer)
                    return evalConstExprAtSampleRate(*c.initializer, sampleRate, prog);
            }
            return std::nullopt;
        } else if constexpr (std::is_same_v<T, UnaryExpr>) {
            const auto v = n.operand ? evalConstExprAtSampleRate(*n.operand, sampleRate, prog) : std::nullopt;
            if (!v) return std::nullopt;
            if (n.op == UnaryOp::Neg) return -*v;
            if (n.op == UnaryOp::LogicalNot) return (*v == 0.0) ? 1.0 : 0.0;
            return static_cast<double>(~static_cast<int64_t>(*v));
        } else if constexpr (std::is_same_v<T, CastExpr>) {
            return n.expr ? evalConstExprAtSampleRate(*n.expr, sampleRate, prog) : std::nullopt;
        } else if constexpr (std::is_same_v<T, BinaryExpr>) {
            const auto lv = n.lhs ? evalConstExprAtSampleRate(*n.lhs, sampleRate, prog) : std::nullopt;
            const auto rv = n.rhs ? evalConstExprAtSampleRate(*n.rhs, sampleRate, prog) : std::nullopt;
            if (!lv || !rv) return std::nullopt;
            switch (n.op) {
            case BinaryOp::Add: return *lv + *rv;
            case BinaryOp::Sub: return *lv - *rv;
            case BinaryOp::Mul: return *lv * *rv;
            case BinaryOp::Div: return (*rv != 0.0) ? (*lv / *rv) : 0.0;
            case BinaryOp::Mod: return (*rv != 0.0) ? std::fmod(*lv, *rv) : 0.0;
            case BinaryOp::Pow: return std::pow(std::max(0.0, *lv), *rv);
            default: return std::nullopt;
            }
        } else if constexpr (std::is_same_v<T, CallExpr>) {
            if (n.args.empty()) return std::nullopt;
            const auto a0 = evalConstExprAtSampleRate(*n.args[0], sampleRate, prog);
            if (!a0) return std::nullopt;
            if (n.callee == "floor") return std::floor(*a0);
            if (n.callee == "ceil")  return std::ceil(*a0);
            if (n.callee == "round") return std::round(*a0);
            if (n.callee == "abs")   return std::abs(*a0);
            if (n.callee == "sqrt")  return std::sqrt(std::max(0.0, *a0));
            if (n.args.size() >= 2) {
                const auto a1 = evalConstExprAtSampleRate(*n.args[1], sampleRate, prog);
                if (!a1) return std::nullopt;
                if (n.callee == "min") return std::min(*a0, *a1);
                if (n.callee == "max") return std::max(*a0, *a1);
                if (n.callee == "pow") return std::pow(std::max(0.0, *a0), *a1);
                if (n.callee == "hypot") return std::hypot(*a0, *a1);
            }
            return std::nullopt;
        } else {
            return std::nullopt;
        }
    }, expr.node);
}

void DatitAnalyzer::analyzeSpectral(SpectralDecl& sp)
{
    if (!isValidSpectralFrameSize(sp.frameSize)) {
        diags_.error("DAT3026", "spectral '" + sp.name + "' frameSize must be a power of 2 in [64, 16384]", sp.span);
        sp.frameSize = 1024;
    }
    if (sp.overlap != 4 && sp.overlap != 8) {
        diags_.error("DAT3026", "spectral '" + sp.name + "' overlap must be 4 or 8", sp.span);
        sp.overlap = 4;
    }

    pushScope();
    declareSymbol(SymbolEntry{"bin",  SymbolKind::SpectralVar, DatitType::intT(),   0, false, std::nullopt}, sp.span);
    declareSymbol(SymbolEntry{"bins", SymbolKind::SpectralVar, DatitType::intT(),   1, false, ConstValue::fromInt(static_cast<int64_t>(sp.frameSize / 2 + 1))}, sp.span);
    declareSymbol(SymbolEntry{"freq", SymbolKind::SpectralVar, DatitType::floatT(), 2, false, std::nullopt}, sp.span);
    declareSymbol(SymbolEntry{"mag",  SymbolKind::SpectralVar, DatitType::floatT(), 3, true,  std::nullopt}, sp.span);
    declareSymbol(SymbolEntry{"phase",SymbolKind::SpectralVar, DatitType::floatT(), 4, true,  std::nullopt}, sp.span);

    inSpectralScope_ = true;
    for (auto& st : sp.body) {
        if (st) analyzeStmt(*st, false);
    }
    inSpectralScope_ = false;
    popScope();
}

void DatitAnalyzer::analyzeFeed(FeedDecl& fd)
{
    pushScope();
    // Feed blocks read dropped audio file stereo channels via in1/in2 safely on DatitFeedWorker
    if (!lookupSymbol("in1"))
        declareSymbol(SymbolEntry{"in1", SymbolKind::PortIn, DatitType::floatT(), 0, false, std::nullopt}, fd.span);
    if (!lookupSymbol("in2"))
        declareSymbol(SymbolEntry{"in2", SymbolKind::PortIn, DatitType::floatT(), 1, false, std::nullopt}, fd.span);
    inFeedScope_ = true;
    for (auto& st : fd.body) {
        if (st) analyzeStmt(*st, false);
    }
    inFeedScope_ = false;
    popScope();
}

void DatitAnalyzer::analyzeLatency(ProgramNode& program)
{
    if (!program.latencyExpr)
        return;
    inLatencyExpr_ = true;
    const DatitType t = analyzeExpr(*program.latencyExpr);
    inLatencyExpr_ = false;
    if (!t.isError() && !t.isNumeric())
        diags_.error("DAT3004", "'latency' expression must evaluate to a numeric sample count", program.latencyExpr->span);
    if (const auto v = evalConstExprAtSampleRate(*program.latencyExpr, 48000.0, program))
        program.evaluatedConstantLatency = static_cast<uint32_t>(std::max<int64_t>(0, static_cast<int64_t>(std::llround(*v))));
}

void DatitAnalyzer::analyzeTupleVarDecl(TupleVarDeclStmt& decl, SourceSpan span)
{
    std::vector<DatitType> rhsTypes;
    if (decl.initializer) {
        const DatitType t = analyzeExpr(*decl.initializer);
        if (const auto* call = std::get_if<CallExpr>(&decl.initializer->node); call && !call->returnTypes.empty()) {
            rhsTypes = call->returnTypes;
        } else {
            rhsTypes.push_back(t);
        }
    }

    decl.resolvedSlots.resize(decl.names.size(), 0);
    decl.resolvedTypes.resize(decl.names.size(), DatitType::floatT());

    for (size_t i = 0; i < decl.names.size(); ++i) {
        DatitType slotType = DatitType::floatT();
        if (rhsTypes.size() == decl.names.size())
            slotType = rhsTypes[i];
        else if (i + 1 == decl.names.size() && !rhsTypes.empty() && !rhsTypes[0].isError())
            slotType = rhsTypes[0]; // handles `let x, y = 0;` cleanly!

        decl.resolvedTypes[i] = slotType;
        decl.resolvedSlots[i] = nextLocalSlot_++;
        declareSymbol(SymbolEntry{
            decl.names[i],
            decl.isConst ? SymbolKind::Const : SymbolKind::Local,
            slotType,
            decl.resolvedSlots[i],
            !decl.isConst,
            std::nullopt
        }, span);
    }
}

void DatitAnalyzer::analyzeCFor(CForStmt& loop, SourceSpan span, bool inSampleOrControlStage)
{
    pushScope();
    if (loop.init) analyzeStmt(*loop.init, inSampleOrControlStage);
    if (loop.cond) {
        const DatitType ct = analyzeExpr(*loop.cond);
        if (!ct.isError() && !ct.isScalar())
            diags_.error("DAT3004", "'for' condition must be scalar", loop.cond->span);
    }
    if (loop.step) analyzeStmt(*loop.step, inSampleOrControlStage);
    ++loopDepth_;
    if (loop.body) analyzeStmt(*loop.body, inSampleOrControlStage);
    --loopDepth_;
    popScope();
}

void DatitAnalyzer::analyzeSwitch(SwitchStmt& sw, SourceSpan span, bool inSampleOrControlStage)
{
    if (sw.discriminant) {
        const DatitType dt = analyzeExpr(*sw.discriminant);
        if (!dt.isError() && !dt.isScalar())
            diags_.error("DAT3004", "'switch' expression must be scalar/numeric", sw.discriminant->span);
    }
    ++switchDepth_;
    for (auto& c : sw.cases) {
        for (auto& mv : c.matchValues) {
            if (mv) analyzeExpr(*mv);
        }
        pushScope();
        for (auto& bs : c.body) {
            if (bs) analyzeStmt(*bs, inSampleOrControlStage);
        }
        popScope();
    }
    --switchDepth_;
    (void)span;
}

DatitType DatitAnalyzer::analyzeMethodCall(CallExpr& call, Expr& owner)
{
    desugarMathAndVariadics(owner);
    // Notice if desugarMathAndVariadics stripped `Math.` off `call`, `call.isMethodCall` became false -> dispatch to analyzeCall!
    if (!call.isMethodCall)
        return analyzeCall(call, owner);

    const DatitType recvT = call.receiver ? analyzeExpr(*call.receiver) : DatitType::error();
    for (auto& a : call.args) if (a) analyzeExpr(*a);
    if (recvT.isError()) return DatitType::error();

    if (const auto* recvId = call.receiver ? std::get_if<IdentExpr>(&call.receiver->node) : nullptr) {
        call.resolvedReceiverKind = recvId->resolvedKind;
        call.resolvedReceiverSlot = recvId->resolvedSlot;
        call.isSharedTarget = (recvId->resolvedKind == SymbolKind::SharedData);
    }

    if (inSpectralScope_ && (call.resolvedReceiverKind == SymbolKind::Delay)) {
        diags_.error("DAT3026", "Cannot access delay inside a spectral block", owner.span);
        return DatitType::error();
    }
    if (inFeedScope_ && call.callee == "write" && !call.isSharedTarget) {
        diags_.error("DAT3007", "Inside 'feed' block, only 'shared data' buffers may be written", owner.span);
        return DatitType::error();
    }
    if (inLatencyExpr_) {
        diags_.error("DAT3026", "Cannot invoke buffer/delay methods inside compile-time 'latency' expression", owner.span);
        return DatitType::error();
    }

    if (recvT.kind == TypeKind::Delay || recvT.kind == TypeKind::Buffer) {
        if (call.callee == "write") {
            if (recvT.kind == TypeKind::Delay && call.args.size() == 1) {
                call.isBuiltin = true;
                call.isStatefulBuiltin = true;
                call.resolvedSlot = nextStatefulSlot_++;
                return DatitType::voidT();
            }
            if (recvT.kind == TypeKind::Buffer && call.args.size() == 2) {
                return DatitType::voidT();
            }
        } else if (call.callee == "read" || call.callee == "cubic") {
            if (call.args.size() >= 1 && call.args.size() <= 2) {
                call.isBuiltin = true;
                call.isStatefulBuiltin = (recvT.kind == TypeKind::Delay);
                if (call.isStatefulBuiltin) call.resolvedSlot = nextStatefulSlot_++;
                return DatitType::floatT();
            }
        } else if (call.callee == "lookup" && recvT.kind == TypeKind::Buffer && call.args.size() == 1) {
            return DatitType::floatT();
        }
    }

    diags_.error("DAT3022", "Unknown method '" + call.callee + "' on type '" + recvT.toString() + "'", owner.span);
    return DatitType::error();
}

} // namespace plugit::core::datit
