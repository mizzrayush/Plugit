#pragma once
#include "plugit/core/datit/DatitAst.h"
#include "plugit/core/datit/SourceLocation.h"
#include <string>
#include <string_view>

namespace plugit::core::datit {

struct TranspileOptions {
    std::string className{"TranspiledDatitNode"};
    std::string namespaceName{"plugit::generated"};
    std::string typeId{"datit.transpiled"};
    bool emitHeaderIncludes = true;
};

struct TranspileResult {
    bool success = false;
    std::string cppCode;
    DiagnosticBag diagnostics;
};

class DatitCppTranspiler {
public:
    [[nodiscard]] static TranspileResult transpileSource(
        std::string_view source,
        const TranspileOptions& options = {});

    [[nodiscard]] static TranspileResult transpileProgram(
        const ProgramNode& program,
        const TranspileOptions& options = {});
};

} // namespace plugit::core::datit
