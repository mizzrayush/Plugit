#pragma once
#include "plugit/core/datit/DatitCppTranspiler.h"
#include <iomanip>
#include <sstream>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace plugit::core::datit::transpile_detail {

inline std::string fmtDouble(double v)
{
    if (!std::isfinite(v)) return "0.0";
    std::ostringstream os;
    os << std::setprecision(12) << v;
    std::string s = os.str();
    if (s.find('.') == std::string::npos && s.find('e') == std::string::npos && s.find('E') == std::string::npos)
        s += ".0";
    return s;
}

inline std::string cppTypeStr(const DatitType& t)
{
    switch (t.kind) {
    case TypeKind::Void:   return "void";
    case TypeKind::Float:  return "double";
    case TypeKind::Int:    return "int64_t";
    case TypeKind::Bool:   return "bool";
    case TypeKind::Struct: return "Struct_" + t.structName;
    default:               return "double";
    }
}

inline std::string returnCppTypeStr(const FunctionDecl& fn)
{
    if (fn.returnArity <= 1 || fn.extraReturnTypes.empty())
        return cppTypeStr(fn.returnType);
    std::string s = "std::tuple<" + cppTypeStr(fn.returnType);
    for (const auto& t : fn.extraReturnTypes)
        s += ", " + cppTypeStr(t);
    s += ">";
    return s;
}

struct SpectralInstanceSpec {
    uint32_t frameSize = 1024;
    uint32_t overlap = 4;
};

class TranspileEmitter {
public:
    TranspileEmitter(const ProgramNode& prog, const TranspileOptions& opts);

    [[nodiscard]] std::string emitClass();

private:
    void emitStructs(std::ostringstream& os);
    void emitDescriptors(std::ostringstream& os);
    void emitLifecycle(std::ostringstream& os);
    void emitMembers(std::ostringstream& os);

    void emitFunctions(std::ostringstream& os);
    void emitStages(std::ostringstream& os);
    void emitAssignPortInDynamic(std::ostringstream& os, const char* rawPrefix);
    void emitAssignPortInClassic(std::ostringstream& os, size_t idx, const char* raw);
    void emitWritePortOutDynamic(std::ostringstream& os);
    void emitWritePortOutClassic(std::ostringstream& os);

    void indent(std::ostringstream& os, int depth);
    void emitStmt(std::ostringstream& os, const Stmt& stmt, int depth, bool allowHoistSkip = false);
    std::string emitStmtInlineExprStep(const Stmt& stmt);
    std::string emitLValue(const Expr& e);
    std::string emitExpr(const Expr& e);
    std::string emitCall(const CallExpr& c);
    std::string emitMethodCall(const CallExpr& c);
    std::string emitSpectralCall(const CallExpr& c);

    const ProgramNode& prog_;
    const TranspileOptions& opts_;
    std::vector<const PortDecl*> inPorts_;
    std::vector<const PortDecl*> outPorts_;
    bool dynamicIoMode_ = false;

    std::unordered_map<uint32_t, std::string> usedKinds_;
    std::unordered_map<uint32_t, uint32_t> tapCaps_;
    std::unordered_map<uint32_t, SpectralInstanceSpec> spectralSlots_;
    std::unordered_map<uint32_t, SpectralInstanceSpec> audioSpectralSlots_;
    std::unordered_map<uint32_t, DatitType> hoistedLocals_;
    std::unordered_map<uint32_t, std::string> hoistedInitCode_;
    std::unordered_set<std::string> sharedBufferNames_;
    std::unordered_set<std::string> delayBufferNames_;
    const FunctionDecl* currentFn_ = nullptr;
    bool emittingFeed_ = false;
};

} // namespace plugit::core::datit::transpile_detail
