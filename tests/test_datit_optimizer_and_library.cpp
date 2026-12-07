#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include "AllocGuard.h"
#include "plugit/core/datit/DatitCompiler.h"
#include "plugit/core/datit/DatitCppTranspiler.h"
#include "plugit/core/datit/DatitVm.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/DatitLibraryNodes.h"
#include "plugit/nodes/DatitV2Programs.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <unordered_set>
#include <vector>

using namespace plugit;

namespace {

void compareUnoptVsOpt(const std::string& src, double maxAllowedDiff,
                       bool expectFold = false, bool expectStrength = false,
                       bool expectCse = false, bool expectBranch = false)
{
    const auto unopt = core::datit::DatitCompiler::compile(src, false);
    const auto opt   = core::datit::DatitCompiler::compile(src, true);
    INFO("Compile errors: " << opt.diagnostics.format(src));
    REQUIRE(unopt.success);
    REQUIRE(opt.success);
    REQUIRE(unopt.bytecode != nullptr);
    REQUIRE(opt.bytecode != nullptr);

    if (expectFold)     REQUIRE(opt.bytecode->optStats.constantsFolded > 0);
    if (expectStrength) REQUIRE(opt.bytecode->optStats.strengthReduced > 0);
    if (expectCse)      REQUIRE(opt.bytecode->optStats.cseEliminated > 0);
    if (expectBranch)   REQUIRE(opt.bytecode->optStats.branchesFolded > 0);
    REQUIRE(opt.bytecode->optStats.finalOpCount <= opt.bytecode->optStats.originalOpCount);

    core::datit::DatitVmInstance vmU, vmO;
    vmU.prepare(unopt.bytecode, 48000.0, 64);
    vmO.prepare(opt.bytecode, 48000.0, 64);

    constexpr size_t kN = 64;
    std::array<float, kN> inL{}, inR{}, uOutL{}, uOutR{}, oOutL{}, oOutR{};
    double maxDiff = 0.0;

    for (int blk = 0; blk < 8; ++blk) {
        for (size_t i = 0; i < kN; ++i) {
            const double t = static_cast<double>(blk * kN + i) / 48000.0;
            inL[i] = static_cast<float>(0.45 * std::sin(2.0 * 3.14159265 * 220.0 * t));
            inR[i] = static_cast<float>(0.35 * std::cos(2.0 * 3.14159265 * 330.0 * t));
        }
        const std::array<std::span<const float>, 2> ins = {std::span<const float>(inL), std::span<const float>(inR)};
        std::array<std::span<float>, 2> outsU = {std::span<float>(uOutL), std::span<float>(uOutR)};
        std::array<std::span<float>, 2> outsO = {std::span<float>(oOutL), std::span<float>(oOutR)};
        vmU.executeSubBlock(ins, outsU, kN);
        vmO.executeSubBlock(ins, outsO, kN);

        for (size_t i = 0; i < kN; ++i) {
            REQUIRE(std::isfinite(uOutL[i]));
            REQUIRE(std::isfinite(oOutL[i]));
            maxDiff = std::max(maxDiff, std::abs(static_cast<double>(uOutL[i]) - static_cast<double>(oOutL[i])));
            if (opt.bytecode->numOutputPorts >= 2)
                maxDiff = std::max(maxDiff, std::abs(static_cast<double>(uOutR[i]) - static_cast<double>(oOutR[i])));
        }
    }
    REQUIRE(maxDiff <= maxAllowedDiff);
}

} // namespace

TEST_CASE("Datit Bytecode Optimizer folds constants, reduces strength, eliminates CSE/dead branches, and preserves sample parity",
          "[datit][optimizer]")
{
    // 1. Constant folding + algebraic identities + strength reduction + CSE + dead branch
    const std::string srcFoldCseBranch = R"(
in inL: audio; in inR: audio; out outL: audio; out outR: audio;
param drive(min=0.5, max=4.0, default=1.5);
sample {
    let k = sin(0.5) * 2.0 + dbtoa(-6.0) * 0.5;
    let id = (inL + 0.0) * 1.0 - 0.0;
    let sq = pow(abs(inL), 0.5) + pow(abs(inR), 0.0) * 0.1;
    let zeroDiff = inL - inL;
    let commonA = tanh(id * drive + k);
    let commonB = tanh(id * drive + k);
    let branch = (zeroDiff < 1.0) ? (commonA + commonB) : (inL * 99.0);
    if (zeroDiff < 1.0) {
        outL = branch * 0.4 + sq * 0.1;
    } else {
        outL = inL * 99.0;
    }
    outR = inR * 0.5 + k * 0.05;
}
)";
    compareUnoptVsOpt(srcFoldCseBranch, 1.0e-5, true, true, true, true);

    // 2. Stateful SVF + z1 + cubic delay + while/for loop + switch
    const std::string srcStateful = R"(
in inL: audio; in inR: audio; out outL: audio; out outR: audio;
buffer dl[512];
history z: float = 0.0;
sample {
    delay_write(dl, inL + 0.0);
    let tap = delay_read_cubic(dl, 24.0 + 8.0);
    let f = svf(tap, 800.0 + 400.0, 1.414 * 1.0, 0);
    var acc = 0.0;
    for (var i = 0; i < 4; ++i) {
        acc += f * 0.125;
    }
    let zp = prev(z);
    z = acc;
    outL = 0.5 * (acc + zp);
    outR = tanh(inR * 1.0);
}
)";
    compareUnoptVsOpt(srcStateful, 1.0e-5, false, true, false, false);

    // 3. Spectral STFT block PC remapping correctness
    const std::string srcSpectral = R"(
param tilt = 0.3 (-1.0 .. 1.0)
spectral specOpt(512, 4) {
    var scale = pow(1.0 + 1.0, tilt) * 0.5 + (1.0 - 1.0);
    var zeroMag = mag - mag;
    if (zeroMag > 1.0) {
        mag = 0.0;
    } else {
        mag = mag * scale;
    }
}
out1 = specOpt(in1);
out2 = specOpt(in2);
)";
    compareUnoptVsOpt(srcSpectral, 1.0e-5, true, true, false, true);
}

TEST_CASE("All 80 deepened Datit library modules compile, run zero-alloc, and output finite audio",
          "[datit][library][80]")
{
    std::vector<nodes::DatitModuleSpec> allSpecs;
    for (const auto& s : nodes::getDatitLibraryBank1()) allSpecs.push_back(s);
    for (const auto& s : nodes::getDatitLibraryBank2()) allSpecs.push_back(s);
    for (const auto& s : nodes::getDatitLibraryBank3()) allSpecs.push_back(s);
    for (const auto& s : nodes::getDatitLibraryBank4()) allSpecs.push_back(s);

    REQUIRE(allSpecs.size() == 80);

    std::unordered_set<std::string> seenIds;
    std::array<float, core::kSubBlockSize> inL{}, inR{}, cv1{}, cv2{}, outL{}, outR{};
    for (size_t i = 0; i < core::kSubBlockSize; ++i) {
        const float t = static_cast<float>(i) / 48000.0f;
        inL[i] = 0.35f * std::sin(2.0f * 3.14159265f * 220.0f * t);
        inR[i] = 0.30f * std::cos(2.0f * 3.14159265f * 330.0f * t);
        cv1[i] = 0.25f;
        cv2[i] = 0.10f;
    }

    for (const auto& spec : allSpecs) {
        INFO("Testing deepened Datit library module: " << spec.typeId);
        REQUIRE(seenIds.insert(spec.typeId).second);

        const auto compiled = core::datit::DatitCompiler::compile(spec.source);
        INFO("Diagnostics: " << compiled.diagnostics.format(spec.source));
        REQUIRE(compiled.success);
        REQUIRE(compiled.diagnostics.errorCount() == 0);
        REQUIRE(compiled.bytecode != nullptr);
        REQUIRE(compiled.bytecode->optStats.finalOpCount <= compiled.bytecode->optStats.originalOpCount);

        nodes::DatitLibraryNode node(spec);
        REQUIRE(node.getParameters().size() >= 1);
        node.prepare(48000.0, core::kSubBlockSize);

        const std::array<core::PortView, 4> inputs = {{
            {core::SignalType::Audio, std::span<float>(inL)},
            {core::SignalType::Audio, std::span<float>(inR)},
            {core::SignalType::CV,    std::span<float>(cv1)},
            {core::SignalType::CV,    std::span<float>(cv2)},
        }};
        std::array<core::PortView, 2> outputs = {{
            {core::SignalType::Audio, std::span<float>(outL)},
            {core::SignalType::Audio, std::span<float>(outR)},
        }};
        core::ProcessContext ctx{48000.0, core::kSubBlockSize, 0, true, 120.0};

        // Warmup sub-block
        node.processSubBlock(ctx, inputs, outputs);

        // Strict zero-alloc real-time execution
        for (int blk = 0; blk < 8; ++blk) {
            size_t allocs = 0;
            {
                plugit::testing::ScopedNoAllocs guard;
                node.processSubBlock(ctx, inputs, outputs);
                allocs = guard.count();
            }
            REQUIRE(allocs == 0);
            for (size_t i = 0; i < core::kSubBlockSize; ++i) {
                REQUIRE(std::isfinite(outL[i]));
                REQUIRE(std::isfinite(outR[i]));
                REQUIRE(std::abs(outL[i]) < 100.0f);
                REQUIRE(std::abs(outR[i]) < 100.0f);
            }
        }
    }
}

TEST_CASE("All 20 Datit v2 Pro showcase programs compile, transpile, and execute zero-alloc",
          "[datit][v2][showcase20]")
{
    const auto& programs = nodes::allDatitV2ShowcasePrograms();
    REQUIRE(programs.size() == 20);

    std::array<float, 64> inL{}, inR{}, outL{}, outR{};
    for (size_t i = 0; i < 64; ++i) {
        const float t = static_cast<float>(i) / 48000.0f;
        inL[i] = 0.4f * std::sin(2.0f * 3.14159265f * 220.0f * t);
        inR[i] = 0.4f * std::cos(2.0f * 3.14159265f * 277.0f * t);
    }

    for (const auto& prog : programs) {
        INFO("Showcase: " << prog.id << " (" << prog.name << ")");
        const auto compiled = core::datit::DatitCompiler::compile(prog.source, true);
        INFO("Diagnostics: " << compiled.diagnostics.format(prog.source));
        REQUIRE(compiled.success);
        REQUIRE(compiled.bytecode != nullptr);

        const auto tx = core::datit::DatitCppTranspiler::transpileSource(prog.source);
        REQUIRE(tx.success);
        REQUIRE_FALSE(tx.cppCode.empty());

        core::datit::DatitVmInstance vm;
        vm.prepare(compiled.bytecode, 48000.0, 64);

        const std::array<std::span<const float>, 2> ins = {std::span<const float>(inL), std::span<const float>(inR)};
        std::array<std::span<float>, 2> outs = {std::span<float>(outL), std::span<float>(outR)};

        for (int blk = 0; blk < 6; ++blk) {
            size_t allocs = 0;
            {
                plugit::testing::ScopedNoAllocs guard;
                vm.executeSubBlock(ins, outs, 64);
                allocs = guard.count();
            }
            REQUIRE(allocs == 0);
            for (size_t i = 0; i < 64; ++i) {
                REQUIRE(std::isfinite(outL[i]));
                REQUIRE(std::isfinite(outR[i]));
            }
        }
    }
}
