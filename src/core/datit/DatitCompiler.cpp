#include "plugit/core/datit/DatitCompiler.h"

namespace plugit::core::datit {

CompileProgramResult DatitCompiler::compile(std::string_view source, bool enableOptimizer)
{
    CompileProgramResult res;
    auto front = DatitCompilerFrontend::compileSource(source);
    res.diagnostics = std::move(front.diagnostics);
    if (!front.success)
        return res;

    res.canonicalSource = DatitAstPrinter::print(front.program);
    DatitCodegen cg(front.program, res.diagnostics);
    auto prog = cg.generate(enableOptimizer);
    res.success = !res.diagnostics.hasErrors();
    if (res.success) {
        res.disassembly = prog.disassemble();
        res.bytecode = std::make_shared<DatitBytecodeProgram>(std::move(prog));
    }
    return res;
}

} // namespace plugit::core::datit
