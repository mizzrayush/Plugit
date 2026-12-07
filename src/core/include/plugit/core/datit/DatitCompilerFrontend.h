#pragma once
#include "plugit/core/datit/DatitAnalyzer.h"
#include "plugit/core/datit/DatitAst.h"
#include "plugit/core/datit/DatitLexer.h"
#include "plugit/core/datit/DatitParser.h"
#include "plugit/core/datit/SourceLocation.h"
#include <string>
#include <string_view>
#include <vector>

namespace plugit::core::datit {

struct FrontendResult {
    bool success = false;
    ProgramNode program{};
    std::vector<Token> tokens;
    DiagnosticBag diagnostics;

    [[nodiscard]] std::string formatDiagnostics(std::string_view source) const
    {
        return diagnostics.format(source);
    }
};

struct DatitTemplateEntry {
    std::string id;
    std::string name;
    std::string category;
    std::string source;
};

class DatitCompilerFrontend {
public:
    [[nodiscard]] static FrontendResult compileSource(std::string_view source);

    // Built-in reference Datit programs (parse, type-check, and AST-print cleanly)
    [[nodiscard]] static const std::vector<DatitTemplateEntry>& starterTemplates();
};

} // namespace plugit::core::datit
