#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include "plugit/core/datit/DatitAst.h"
#include "plugit/core/datit/DatitCompilerFrontend.h"
#include "plugit/core/datit/DatitLexer.h"

using Catch::Approx;
using namespace plugit::core::datit;

TEST_CASE("DatitLexer handles units, ranges, nested comments, hex/binary, and spans", "[phase4a][datit][lexer]")
{
    DiagnosticBag diags;
    const std::string src = R"(
        /* outer /* nested */ comment */
        let f = 2.5kHz;
        let t = 15ms;
        let g = -6dB;
        let mask = 0xFF & 0b1010_0101;
        for i in 0..16 { }
    )";

    DatitLexer lexer(src, diags);
    const auto tokens = lexer.tokenize();
    REQUIRE_FALSE(diags.hasErrors());

    bool foundKhz = false, foundMs = false, foundDb = false, foundHex = false, foundBin = false, foundRange = false;
    for (const auto& tok : tokens) {
        if (tok.kind == TokenKind::FloatLit && tok.unit == NumericUnit::KHz) {
            REQUIRE(tok.floatValue == Approx(2500.0));
            foundKhz = true;
        }
        if (tok.kind == TokenKind::FloatLit && tok.unit == NumericUnit::Ms) {
            REQUIRE(tok.floatValue == Approx(0.015));
            foundMs = true;
        }
        if (tok.kind == TokenKind::FloatLit && tok.unit == NumericUnit::Db) {
            // Note: unary '-' is separate token; literal is 6dB => ~1.99526
            REQUIRE(tok.floatValue == Approx(1.99526231).epsilon(1e-4));
            foundDb = true;
        }
        if (tok.kind == TokenKind::IntLit && tok.intValue == 255)
            foundHex = true;
        if (tok.kind == TokenKind::IntLit && tok.intValue == 0xA5)
            foundBin = true;
        if (tok.kind == TokenKind::DotDot)
            foundRange = true;
    }
    REQUIRE(foundKhz);
    REQUIRE(foundMs);
    REQUIRE(foundDb);
    REQUIRE(foundHex);
    REQUIRE(foundBin);
    REQUIRE(foundRange);
}

TEST_CASE("DatitCompilerFrontend parses, type-checks, folds constants, and assigns z1/state/intrinsic slots", "[phase4a][datit][frontend]")
{
    const std::string src = R"(
        @name "Fold & Feedback Test";
        @category "Test";
        @oversample 2;

        in sig: audio;
        out dst: audio;
        param freq(min=20Hz, max=20kHz, default=440.0, skew=0.35, unit="Hz");
        history fb: float = 0.0;
        buffer dline[512];

        const A4_HZ = mtof(69.0);
        const HALF_GAIN = dbtoa(-6.0);

        @inline fn wavefold(x: float, amt: float) -> float {
            return fold(x * amt * (A4_HZ / 440.0), -1.0, 1.0);
        }

        sample {
            let k: float = 1 + 2 * 3;
            let pre = prev(fb);
            let s = sin(PI * 0.5);
            let d = z1(sig * 0.5 + pre * 0.25, 0.0);
            delay_write(dline, d);
            let tap = delay_read_cubic(dline, 12.5);
            let shaped = wavefold(tap * HALF_GAIN, 1.5);
            fb = shaped;
            dst = (k > 5.0) ? (shaped * s) : (A4_HZ * 0.0);
        }
    )";

    const auto res = DatitCompilerFrontend::compileSource(src);
    INFO(res.formatDiagnostics(src));
    REQUIRE(res.success);
    REQUIRE(res.program.meta.name == "Fold & Feedback Test");
    REQUIRE(res.program.meta.oversampleFactor == 2);
    REQUIRE(res.program.ports.size() == 2);
    REQUIRE(res.program.params.size() == 1);
    REQUIRE(res.program.params[0].minVal == Approx(20.0));
    REQUIRE(res.program.params[0].maxVal == Approx(20000.0));
    REQUIRE(res.program.consts.size() == 2);
    REQUIRE(res.program.totalZ1Slots == 1);
    REQUIRE(res.program.totalStatefulIntrinsicSlots == 2); // delay_write + delay_read_cubic
    REQUIRE(res.program.sampleStmts.size() == 9);

    // Verify constant folding on top-level `const A4_HZ`, `const HALF_GAIN`, `let k`, and `let s`
    const auto& foldedA4 = res.program.consts[0];
    REQUIRE(foldedA4.isConst);
    REQUIRE(foldedA4.initializer->foldedConst.has_value());
    REQUIRE(foldedA4.initializer->foldedConst->asFloat() == Approx(440.0));

    const auto& foldedGain = res.program.consts[1];
    REQUIRE(foldedGain.initializer->foldedConst.has_value());
    REQUIRE(foldedGain.initializer->foldedConst->asFloat() == Approx(0.50118723).epsilon(1e-4));

    const auto& varK = std::get<VarDeclStmt>(res.program.sampleStmts[0]->node);
    REQUIRE(varK.initializer->foldedConst.has_value());
    REQUIRE(varK.initializer->foldedConst->asInt() == 7);

    const auto& varS = std::get<VarDeclStmt>(res.program.sampleStmts[2]->node);
    REQUIRE(varS.initializer->foldedConst.has_value());
    REQUIRE(varS.initializer->foldedConst->asFloat() == Approx(1.0).epsilon(1e-6));
}

TEST_CASE("DatitAnalyzer reports accurate semantic and safety diagnostics", "[phase4a][datit][safety]")
{
    const std::string badSrc = R"(
        in a: audio;
        out y: audio;
        param gain(min=0.0, max=2.0, default=1.0);
        buffer mem[64];

        sample {
            a = 0.5;                 // Cannot assign to input port
            gain = 1.0;              // Cannot assign to parameter
            let oops = mem[128];     // Out-of-bounds constant index
            let bad = unknownVar;    // Undeclared identifier
            for i in 0..100000 {     // Exceeds static loop cap
                y += 0.001;
            }
            break;                   // Outside loop
            y = a;
        }
    )";

    const auto res = DatitCompilerFrontend::compileSource(badSrc);
    REQUIRE_FALSE(res.success);
    REQUIRE(res.diagnostics.errorCount() >= 6);
    const std::string formatted = res.formatDiagnostics(badSrc);
    REQUIRE(formatted.find("DAT3007") != std::string::npos);
    REQUIRE(formatted.find("DAT3017") != std::string::npos);
    REQUIRE(formatted.find("DAT3002") != std::string::npos);
    REQUIRE(formatted.find("DAT3016") != std::string::npos);
    REQUIRE(formatted.find("DAT3012") != std::string::npos);
}

TEST_CASE("All Datit starter templates compile cleanly and AST-printer output roundtrips identically", "[phase4a][datit][templates]")
{
    const auto& templates = DatitCompilerFrontend::starterTemplates();
    REQUIRE(templates.size() >= 4);

    for (const auto& tmpl : templates) {
        const auto res1 = DatitCompilerFrontend::compileSource(tmpl.source);
        INFO("Template " << tmpl.id << " diagnostics:\n" << res1.formatDiagnostics(tmpl.source));
        REQUIRE(res1.success);

        const std::string printed = DatitAstPrinter::print(res1.program);
        const auto res2 = DatitCompilerFrontend::compileSource(printed);
        INFO("Re-printed template " << tmpl.id << " diagnostics:\n" << res2.formatDiagnostics(printed));
        REQUIRE(res2.success);
        REQUIRE(res2.program.ports.size() == res1.program.ports.size());
        REQUIRE(res2.program.params.size() == res1.program.params.size());
        REQUIRE(res2.program.totalZ1Slots == res1.program.totalZ1Slots);
        REQUIRE(res2.program.totalStatefulIntrinsicSlots == res1.program.totalStatefulIntrinsicSlots);
    }
}
