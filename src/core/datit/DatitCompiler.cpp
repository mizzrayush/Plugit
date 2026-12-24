#include "plugit/core/datit/DatitCompiler.h"
#include "plugit/core/datit/DatitPreprocessor.h"

namespace plugit::core::datit {

CompileProgramResult DatitCompiler::compile(std::string_view source, bool enableOptimizer)
{
    CompileProgramResult res;
    const std::string expanded = DatitPreprocessor::expand(source, {}, res.diagnostics);
    if (res.diagnostics.hasErrors())
        return res;
    auto front = DatitCompilerFrontend::compileSource(expanded);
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
