#include "plugit/core/datit/DatitAst.h"
#include <iomanip>
#include <sstream>

namespace plugit::core::datit {

namespace {

std::string_view unaryOpStr(UnaryOp op) noexcept
{
    switch (op) {
    case UnaryOp::Neg:        return "-";
    case UnaryOp::LogicalNot: return "!";
    case UnaryOp::BitNot:     return "~";
    }
    return "";
}

std::string_view binaryOpStr(BinaryOp op) noexcept
{
    switch (op) {
    case BinaryOp::Add:    return "+";
    case BinaryOp::Sub:    return "-";
    case BinaryOp::Mul:    return "*";
    case BinaryOp::Div:    return "/";
    case BinaryOp::Mod:    return "%";
    case BinaryOp::Pow:    return "**";
    case BinaryOp::Eq:     return "==";
    case BinaryOp::Neq:    return "!=";
    case BinaryOp::Lt:     return "<";
    case BinaryOp::Le:     return "<=";
    case BinaryOp::Gt:     return ">";
    case BinaryOp::Ge:     return ">=";
    case BinaryOp::And:    return "&&";
    case BinaryOp::Or:     return "||";
    case BinaryOp::BitAnd: return "&";
    case BinaryOp::BitOr:  return "|";
    case BinaryOp::BitXor: return "^";
    case BinaryOp::Shl:    return "<<";
    case BinaryOp::Shr:    return ">>";
    }
    return "?";
}

std::string_view assignOpStr(AssignOp op) noexcept
{
    switch (op) {
    case AssignOp::Assign:    return "=";
    case AssignOp::AddAssign: return "+=";
    case AssignOp::SubAssign: return "-=";
    case AssignOp::MulAssign: return "*=";
    case AssignOp::DivAssign: return "/=";
    }
    return "=";
}

void writeIndent(std::ostringstream& os, int indent)
{
    for (int i = 0; i < indent; ++i)
        os << "    ";
}

void writeExpr(std::ostringstream& os, const Expr& e)
{
    std::visit([&](const auto& n) {
        using T = std::decay_t<decltype(n)>;
        if constexpr (std::is_same_v<T, LiteralExpr>) {
            if (n.value.kind == ConstValue::Kind::Bool)
                os << (n.value.boolVal ? "true" : "false");
            else if (n.value.kind == ConstValue::Kind::Int)
                os << n.value.intVal;
            else
                os << std::setprecision(9) << n.value.floatVal;
        } else if constexpr (std::is_same_v<T, IdentExpr>) {
            os << n.name;
        } else if constexpr (std::is_same_v<T, UnaryExpr>) {
            os << unaryOpStr(n.op) << "(";
            if (n.operand) writeExpr(os, *n.operand);
            os << ")";
        } else if constexpr (std::is_same_v<T, BinaryExpr>) {
            os << "(";
            if (n.lhs) writeExpr(os, *n.lhs);
            os << " " << binaryOpStr(n.op) << " ";
            if (n.rhs) writeExpr(os, *n.rhs);
            os << ")";
        } else if constexpr (std::is_same_v<T, TernaryExpr>) {
            os << "(";
            if (n.cond) writeExpr(os, *n.cond);
            os << " ? ";
            if (n.thenExpr) writeExpr(os, *n.thenExpr);
            os << " : ";
            if (n.elseExpr) writeExpr(os, *n.elseExpr);
            os << ")";
        } else if constexpr (std::is_same_v<T, UpdateExpr>) {
            if (n.isPrefix) os << (n.isIncrement ? "++" : "--");
            if (n.target) writeExpr(os, *n.target);
            if (!n.isPrefix) os << (n.isIncrement ? "++" : "--");
        } else if constexpr (std::is_same_v<T, CastExpr>) {
            if (n.expr) writeExpr(os, *n.expr);
            os << " as " << n.targetType.toString();
        } else if constexpr (std::is_same_v<T, CallExpr>) {
            if (n.isMethodCall && n.receiver) {
                writeExpr(os, *n.receiver);
                os << ".";
            }
            os << n.callee << "(";
            for (size_t i = 0; i < n.args.size(); ++i) {
                if (i > 0) os << ", ";
                if (n.args[i]) writeExpr(os, *n.args[i]);
            }
            os << ")";
        } else if constexpr (std::is_same_v<T, Z1Expr>) {
            os << "z1(";
            if (n.input) writeExpr(os, *n.input);
            if (n.initialValue) {
                os << ", ";
                writeExpr(os, *n.initialValue);
            }
            os << ")";
        } else if constexpr (std::is_same_v<T, PrevExpr>) {
            os << "prev(" << n.targetName << ")";
        } else if constexpr (std::is_same_v<T, IndexExpr>) {
            if (n.target) writeExpr(os, *n.target);
            os << "[";
            if (n.index) writeExpr(os, *n.index);
            os << "]";
        } else if constexpr (std::is_same_v<T, MemberExpr>) {
            if (n.object) writeExpr(os, *n.object);
            os << "." << n.fieldName;
        } else if constexpr (std::is_same_v<T, StructInitExpr>) {
            os << n.typeName << " { ";
            for (size_t i = 0; i < n.fields.size(); ++i) {
                if (i > 0) os << ", ";
                os << n.fields[i].fieldName << ": ";
                if (n.fields[i].value) writeExpr(os, *n.fields[i].value);
            }
            os << " }";
        }
    }, e.node);
}

void writeStmt(std::ostringstream& os, const Stmt& s, int indent)
{
    std::visit([&](const auto& n) {
        using T = std::decay_t<decltype(n)>;
        if constexpr (std::is_same_v<T, BlockStmt>) {
            writeIndent(os, indent);
            os << "{\n";
            for (const auto& st : n.statements) {
                if (st) writeStmt(os, *st, indent + 1);
            }
            writeIndent(os, indent);
            os << "}\n";
        } else if constexpr (std::is_same_v<T, VarDeclStmt>) {
            writeIndent(os, indent);
            os << (n.isConst ? "const " : "let ") << n.name;
            if (n.declaredType)
                os << ": " << n.declaredType->toString();
            if (n.initializer) {
                os << " = ";
                writeExpr(os, *n.initializer);
            }
            os << ";\n";
        } else if constexpr (std::is_same_v<T, TupleVarDeclStmt>) {
            writeIndent(os, indent);
            os << (n.isConst ? "const " : "let ");
            for (size_t i = 0; i < n.names.size(); ++i) {
                if (i > 0) os << ", ";
                os << n.names[i];
            }
            if (n.initializer) {
                os << " = ";
                writeExpr(os, *n.initializer);
            }
            os << ";\n";
        } else if constexpr (std::is_same_v<T, AssignStmt>) {
            writeIndent(os, indent);
            if (n.target) writeExpr(os, *n.target);
            os << " " << assignOpStr(n.op) << " ";
            if (n.value) writeExpr(os, *n.value);
            os << ";\n";
        } else if constexpr (std::is_same_v<T, ExprStmt>) {
            writeIndent(os, indent);
            if (n.expr) writeExpr(os, *n.expr);
            os << ";\n";
        } else if constexpr (std::is_same_v<T, IfStmt>) {
            writeIndent(os, indent);
            os << "if ";
            if (n.cond) writeExpr(os, *n.cond);
            os << " ";
            if (n.thenBranch) writeStmt(os, *n.thenBranch, indent);
            if (n.elseBranch) {
                writeIndent(os, indent);
                os << "else\n";
                writeStmt(os, *n.elseBranch, indent);
            }
        } else if constexpr (std::is_same_v<T, ForRangeStmt>) {
            writeIndent(os, indent);
            os << "for " << n.varName << " in ";
            if (n.startExpr) writeExpr(os, *n.startExpr);
            os << (n.inclusive ? "..=" : "..");
            if (n.endExpr) writeExpr(os, *n.endExpr);
            os << "\n";
            if (n.body) writeStmt(os, *n.body, indent);
        } else if constexpr (std::is_same_v<T, CForStmt>) {
            writeIndent(os, indent);
            os << "for (";
            if (n.init) {
                std::ostringstream tmp;
                writeStmt(tmp, *n.init, 0);
                std::string sInit = tmp.str();
                while (!sInit.empty() && (sInit.back() == '\n' || sInit.back() == ';')) sInit.pop_back();
                os << sInit;
            }
            os << "; ";
            if (n.cond) writeExpr(os, *n.cond);
            os << "; ";
            if (n.step) {
                std::ostringstream tmp;
                writeStmt(tmp, *n.step, 0);
                std::string sStep = tmp.str();
                while (!sStep.empty() && (sStep.back() == '\n' || sStep.back() == ';')) sStep.pop_back();
                os << sStep;
            }
            os << ")\n";
            if (n.body) writeStmt(os, *n.body, indent);
        } else if constexpr (std::is_same_v<T, WhileStmt>) {
            writeIndent(os, indent);
            os << "while @max(" << n.maxIterations << ") ";
            if (n.cond) writeExpr(os, *n.cond);
            os << "\n";
            if (n.body) writeStmt(os, *n.body, indent);
        } else if constexpr (std::is_same_v<T, SwitchStmt>) {
            writeIndent(os, indent);
            os << "switch (";
            if (n.discriminant) writeExpr(os, *n.discriminant);
            os << ") {\n";
            for (const auto& c : n.cases) {
                if (c.isDefault) {
                    writeIndent(os, indent + 1);
                    os << "default:\n";
                } else {
                    for (const auto& mv : c.matchValues) {
                        writeIndent(os, indent + 1);
                        os << "case ";
                        if (mv) writeExpr(os, *mv);
                        os << ":\n";
                    }
                }
                for (const auto& bs : c.body) {
                    if (bs) writeStmt(os, *bs, indent + 2);
                }
            }
            writeIndent(os, indent);
            os << "}\n";
        } else if constexpr (std::is_same_v<T, ReturnStmt>) {
            writeIndent(os, indent);
            os << "return";
            if (n.value) {
                os << " ";
                writeExpr(os, *n.value);
                for (const auto& ev : n.extraValues) {
                    os << ", ";
                    if (ev) writeExpr(os, *ev);
                }
            }
            os << ";\n";
        } else if constexpr (std::is_same_v<T, BreakStmt>) {
            writeIndent(os, indent);
            os << "break;\n";
        } else if constexpr (std::is_same_v<T, ContinueStmt>) {
            writeIndent(os, indent);
            os << "continue;\n";
        }
    }, s.node);
}

} // namespace

std::string DatitAstPrinter::printExpr(const Expr& expr)
{
    std::ostringstream os;
    writeExpr(os, expr);
    return os.str();
}

std::string DatitAstPrinter::print(const ProgramNode& prog)
{
    std::ostringstream os;
    os << "@name \"" << prog.meta.name << "\";\n";
    os << "@category \"" << prog.meta.category << "\";\n";
    if (prog.meta.oversampleFactor > 1)
        os << "@oversample " << prog.meta.oversampleFactor << ";\n";
    os << "\n";

    for (const auto& p : prog.ports) {
        os << (p.isOutput ? "out " : "in ") << p.name << ": " << signalDomainName(p.domain) << ";\n";
    }
    for (const auto& p : prog.params) {
        os << "param " << p.name << "(min=" << p.minVal << ", max=" << p.maxVal
           << ", default=" << p.defaultVal << ", skew=" << p.skew;
        if (p.step > 0.0)
            os << ", step=" << p.step;
        if (!p.unit.empty())
            os << ", unit=\"" << p.unit << "\"";
        os << ");\n";
    }
    if (prog.latencyExpr) {
        os << "latency ";
        writeExpr(os, *prog.latencyExpr);
        os << ";\n";
    }
    for (const auto& c : prog.consts) {
        os << "const " << c.name;
        if (c.declaredType)
            os << ": " << c.declaredType->toString();
        if (c.initializer) {
            os << " = ";
            writeExpr(os, *c.initializer);
        }
        os << ";\n";
    }
    for (const auto& s : prog.states) {
        os << (s.isHistory ? "history " : "state ") << s.name;
        if (s.declaredType)
            os << ": " << s.declaredType->toString();
        if (s.initializer) {
            os << " = ";
            writeExpr(os, *s.initializer);
        }
        os << ";\n";
    }
    for (const auto& b : prog.buffers) {
        if (b.isDelay) {
            os << "delay " << b.name << "(" << b.capacity << ");\n";
        } else if (b.isShared || b.isData) {
            os << (b.isShared ? "shared data " : "data ") << b.name << "(" << b.capacity << ");\n";
        } else {
            os << (b.isTable ? "table " : "buffer ") << b.name << "[" << b.capacity << "]";
            if (!b.presetGenerator.empty())
                os << " = " << b.presetGenerator << "(" << b.capacity << ")";
            os << ";\n";
        }
    }
    for (const auto& sp : prog.spectrals) {
        os << "\nspectral " << sp.name << "(" << sp.frameSize << ", " << sp.overlap << ") {\n";
        for (const auto& s : sp.body) if (s) writeStmt(os, *s, 1);
        os << "}\n";
    }
    for (const auto& fd : prog.feeds) {
        os << "\nfeed " << fd.name << " {\n";
        for (const auto& s : fd.body) if (s) writeStmt(os, *s, 1);
        os << "}\n";
    }
    for (const auto& st : prog.structs) {
        os << "\nstruct " << st.name << " {\n";
        for (const auto& f : st.fields) {
            os << "    " << f.name << ": " << f.type.toString() << ";\n";
        }
        os << "}\n";
    }
    for (const auto& fn : prog.functions) {
        os << "\n" << (fn.isInline ? "@inline " : "") << "fn " << fn.name << "(";
        for (size_t i = 0; i < fn.params.size(); ++i) {
            if (i > 0) os << ", ";
            os << fn.params[i].name << ": " << fn.params[i].type.toString();
        }
        os << ") -> " << fn.returnType.toString() << "\n";
        if (fn.body) writeStmt(os, *fn.body, 0);
    }

    auto printStage = [&](const char* label, const std::vector<StmtPtr>& stmts) {
        if (stmts.empty()) return;
        os << "\n" << label << " {\n";
        for (const auto& s : stmts) {
            if (s) writeStmt(os, *s, 1);
        }
        os << "}\n";
    };
    printStage("init", prog.initStmts);
    printStage("control", prog.controlStmts);
    printStage("sample", prog.sampleStmts);
    return os.str();
}

} // namespace plugit::core::datit
