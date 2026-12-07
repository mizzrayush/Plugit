#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include "AllocGuard.h"
#include "plugit/core/GraphCompiler.h"
#include "plugit/core/datit/DatitCompiler.h"
#include "plugit/core/datit/DatitVm.h"
#include "plugit/model/PatchDocument.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/DatitVmNode.h"
#include <array>
#include <cmath>
#include <vector>

using Catch::Approx;
using namespace plugit::core;
using namespace plugit::core::datit;
using namespace plugit::model;
using namespace plugit::nodes;

TEST_CASE("DatitVm executes exact 1-sample z^-1 feedback and history prev() without heap allocations", "[phase4b][datit][vm]")
{
    const std::string src = R"(
        @name "Exact z^-1 Comb";
        in x: audio;
        out y: audio;
        out delayed1: audio;
        history h: float = 0.0;

        sample {
            let yn = x + 0.5 * prev(h);
            h = yn;
            y = yn;
            delayed1 = z1(x, 0.0);
        }
    )";

    const auto compiled = DatitCompiler::compile(src);
    INFO(compiled.diagnostics.format(src));
    REQUIRE(compiled.success);
    REQUIRE(compiled.bytecode != nullptr);
    REQUIRE_FALSE(compiled.disassembly.empty());

    DatitVmInstance vm;
    vm.prepare(compiled.bytecode, 48000.0, 64);

    std::array<float, 8> inBuf{1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
    std::array<float, 8> outY{};
    std::array<float, 8> outDel{};
    const std::array<std::span<const float>, 1> inSpans{std::span<const float>(inBuf)};
    std::array<std::span<float>, 2> outSpans{std::span<float>(outY), std::span<float>(outDel)};

    {
        plugit::testing::ScopedNoAllocs guard;
        vm.executeSubBlock(inSpans, outSpans, 8);
        REQUIRE(guard.count() == 0);
    }

    REQUIRE(vm.telemetry().trapFlags == 0);
    REQUIRE(outY[0] == Approx(1.0f));
    REQUIRE(outY[1] == Approx(0.5f));
    REQUIRE(outY[2] == Approx(0.25f));
    REQUIRE(outY[3] == Approx(0.125f));
    REQUIRE(outY[4] == Approx(0.0625f));

    REQUIRE(outDel[0] == Approx(0.0f));
    REQUIRE(outDel[1] == Approx(1.0f));
    REQUIRE(outDel[2] == Approx(0.0f));
}

TEST_CASE("All Datit starter templates compile cleanly and run with zero allocations and finite output", "[phase4b][datit][templates]")
{
    for (const auto& tmpl : DatitCompilerFrontend::starterTemplates()) {
        const auto compiled = DatitCompiler::compile(tmpl.source);
        INFO("Template: " << tmpl.id << "\n" << compiled.diagnostics.format(tmpl.source));
        REQUIRE(compiled.success);

        DatitVmInstance vm;
        vm.prepare(compiled.bytecode, 48000.0, 64);

        const size_t nIn = std::max<size_t>(1, compiled.bytecode->numInputPorts);
        const size_t nOut = std::max<size_t>(1, compiled.bytecode->numOutputPorts);
        std::vector<std::array<float, 64>> inBufs(nIn);
        std::vector<std::array<float, 64>> outBufs(nOut);
        for (size_t c = 0; c < nIn; ++c) {
            inBufs[c][0] = 1.0f; // excitation impulse + sine tone tail
            for (size_t i = 1; i < 64; ++i)
                inBufs[c][i] = 0.25f * std::sin(2.0f * 3.14159265f * 440.0f * static_cast<float>(i) / 48000.0f);
        }

        std::vector<std::span<const float>> inSpans;
        std::vector<std::span<float>> outSpans;
        for (size_t c = 0; c < nIn; ++c) inSpans.emplace_back(inBufs[c]);
        for (size_t c = 0; c < nOut; ++c) outSpans.emplace_back(outBufs[c]);

        double peak = 0.0;
        {
            plugit::testing::ScopedNoAllocs guard;
            for (int b = 0; b < 4; ++b)
                vm.executeSubBlock(inSpans, outSpans, 64);
            REQUIRE(guard.count() == 0);
        }

        for (size_t c = 0; c < nOut; ++c) {
            for (float s : outBufs[c]) {
                REQUIRE(std::isfinite(s));
                peak = std::max(peak, static_cast<double>(std::abs(s)));
            }
        }
        REQUIRE(peak > 0.001);
        REQUIRE(vm.telemetry().trapFlags == 0);
    }
}

TEST_CASE("DatitVm executes functions, tables, loops, and stateful SVF/biquad/phasor/slew intrinsics", "[phase4b][datit][dsp]")
{
    const std::string src = R"(
        @name "DSP Stdlib Integration";
        in x: audio;
        out y: audio;
        out pOut: audio;

        table sineLut[64] = sine(64);
        param cutoff(min=100.0, max=10000.0, default=1500.0);

        fn gainStage(v: float, mul: float) -> float {
            return tanh(v * mul);
        }

        sample {
            let ph = phasor(480.0);
            let idx = (SAMPLE_INDEX) & 63;
            let oscVal = sineLut[idx];
            let acc: float = 0.0;
            for i in 0..4 {
                acc += oscVal * 0.1;
            }
            let filtered = svf(acc + noise() * 0.05, cutoff, 1.5, 0);
            let shaped = biquad(filtered, 2000.0, 0.707, 3.0, 4);
            let smooth = slew(shaped, 0.002, 0.002);
            y = gainStage(smooth + x * 0.1, 1.2);
            pOut = ph;
        }
    )";

    const auto compiled = DatitCompiler::compile(src);
    INFO(compiled.diagnostics.format(src));
    REQUIRE(compiled.success);

    DatitVmInstance vm;
    vm.prepare(compiled.bytecode, 48000.0, 64);

    std::array<float, 64> in{}, out{}, ph{};
    const std::array<std::span<const float>, 1> inS{in};
    std::array<std::span<float>, 2> outS{out, ph};

    {
        plugit::testing::ScopedNoAllocs guard;
        vm.executeSubBlock(inS, outS, 64);
        REQUIRE(guard.count() == 0);
    }

    REQUIRE(vm.telemetry().trapFlags == 0);
    REQUIRE(ph[0] == Approx(0.0f).margin(1e-5));
    REQUIRE(ph[1] == Approx(0.01f).margin(1e-4));
    REQUIRE(ph[50] == Approx(0.50f).margin(1e-3));
    for (float s : out) REQUIRE(std::isfinite(s));
}

TEST_CASE("DatitVm traps infinite while loops and dynamic out-of-bounds buffer access safely", "[phase4b][datit][safety]")
{
    const std::string src = R"(
        in x: audio;
        out y: audio;
        buffer mem[16];

        sample {
            let k: int = 0;
            while @max(12) (true) {
                k += 1;
            }
            let dynIdx: int = k + 500;
            mem[dynIdx] = x;
            let safeRead = mem[dynIdx];
            y = safeRead + float(k);
        }
    )";

    const auto compiled = DatitCompiler::compile(src);
    INFO(compiled.diagnostics.format(src));
    REQUIRE(compiled.success);

    DatitVmInstance vm;
    vm.prepare(compiled.bytecode, 48000.0, 16);

    std::array<float, 16> in{}, out{};
    in[0] = 0.5f;
    const std::array<std::span<const float>, 1> inS{in};
    std::array<std::span<float>, 1> outS{out};

    {
        plugit::testing::ScopedNoAllocs guard;
        vm.executeSubBlock(inS, outS, 16);
        REQUIRE(guard.count() == 0);
    }

    const uint32_t flags = vm.telemetry().trapFlags;
    REQUIRE((flags & static_cast<uint32_t>(VmTrapFlags::LoopGuardTriggered)) != 0);
    REQUIRE((flags & static_cast<uint32_t>(VmTrapFlags::IndexOutOfBounds)) != 0);
    REQUIRE(std::isfinite(out[0]));
}

TEST_CASE("DatitVmNode hot-swaps source lock-free, serializes in PatchDocument, and runs zero-alloc in GraphCompiler", "[phase4b][datit][node]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    PatchDocument doc;
    doc.clear(false);
    const uint64_t inId  = doc.addNode(reg, "core.audio_in", 0.0f, 0.0f, false);
    const uint64_t vmId  = doc.addNode(reg, "datit.vm", 200.0f, 0.0f, false);
    const uint64_t outId = doc.addNode(reg, "core.audio_out", 400.0f, 0.0f, false);

    doc.addCable(SignalType::Audio, inId, 0, vmId, 0, false);
    doc.addCable(SignalType::Audio, inId, 1, vmId, 1, false);
    doc.addCable(SignalType::Audio, vmId, 0, outId, 0, false);
    doc.addCable(SignalType::Audio, vmId, 1, outId, 1, false);

    const std::string customSrc = R"(
        in inL: audio;
        in inR: audio;
        out outL: audio;
        out outR: audio;
        param gain(min=0.0, max=2.0, default=2.0);
        sample {
            outL = inL * gain;
            outR = inR * gain;
        }
    )";
    auto* vmNm = doc.findNode(vmId);
    REQUIRE(vmNm != nullptr);
    vmNm->state = nlohmann::json{{"source", customSrc}};
    REQUIRE(vmNm->processor->setProgramSource(customSrc));
    doc.setNodeParam(vmId, "p0", 1.0f, false);
    doc.setNodeParam(outId, "gain", 1.0f, false);

    // JSON roundtrip preserves custom Datit source inside datit.vm node
    const auto json = doc.toJson();
    PatchDocument reloaded;
    REQUIRE(reloaded.fromJson(json, reg));
    const auto res = reloaded.compile(48000.0, kSubBlockSize, reg);
    REQUIRE(res.success);

    std::array<float, kSubBlockSize> inL{}, inR{}, outL{}, outR{};
    inL.fill(0.25f);
    inR.fill(-0.25f);

    ProcessContext ctx{};
    ctx.sampleRate = 48000.0;
    ctx.numSamples = kSubBlockSize;
    ctx.hostAudioInLeft = inL.data();
    ctx.hostAudioInRight = inR.data();
    ctx.hostAudioOutLeft = outL.data();
    ctx.hostAudioOutRight = outR.data();

    {
        plugit::testing::ScopedNoAllocs guard;
        for (int b = 0; b < 8; ++b)
            res.tape->executeSubBlock(ctx);
        REQUIRE(guard.count() == 0);
    }

    // After 8 sub-blocks (> fadeTotalSamples), output reflects 2.0x gain cleanly
    REQUIRE(outL[kSubBlockSize - 1] == Approx(0.5f).epsilon(0.02f));
    REQUIRE(outR[kSubBlockSize - 1] == Approx(-0.5f).epsilon(0.02f));
}
