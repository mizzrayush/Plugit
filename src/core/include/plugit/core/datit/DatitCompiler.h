#pragma once
#include "plugit/core/datit/DatitBytecode.h"
#include "plugit/core/datit/DatitCodegen.h"
#include "plugit/core/datit/DatitCompilerFrontend.h"
#include <memory>
#include <string>
#include <string_view>

namespace plugit::core::datit {

struct CompileProgramResult {
    bool success = false;
    std::shared_ptr<const DatitBytecodeProgram> bytecode;
    DiagnosticBag diagnostics;
    std::string disassembly;
    std::string canonicalSource;
};

class DatitCompiler {
public:
    [[nodiscard]] static CompileProgramResult compile(std::string_view source, bool enableOptimizer = true);
};

} // namespace plugit::core::datit
