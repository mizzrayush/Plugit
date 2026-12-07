#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include "AllocGuard.h"
#include "plugit/core/GraphCompiler.h"
#include "plugit/core/datit/DatitCompiler.h"
#include "plugit/core/datit/DatitCompilerFrontend.h"
#include "plugit/core/datit/DatitCppTranspiler.h"
#include "plugit/core/datit/DatitVm.h"
#include "plugit/model/PatchDocument.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/DatitV2Programs.h"
#include "plugit/nodes/DatitVmNode.h"
#include "plugit/nodes/PolyContainerNode.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <string>
#include <vector>

using Catch::Approx;
using namespace plugit::core;
using namespace plugit::core::datit;
using namespace plugit::model;
using namespace plugit::nodes;

namespace {

double computeSnrDb(const std::vector<float>& ref, const std::vector<float>& test, size_t startSample, size_t count)
{
    double sigPow = 0.0;
    double errPow = 0.0;
    for (size_t i = 0; i < count; ++i) {
        const double r = static_cast<double>(ref[startSample + i]);
        const double t = static_cast<double>(test[startSample + i]);
        sigPow += r * r;
        const double d = t - r;
        errPow += d * d;
    }
    if (sigPow <= 1.0e-18) return 0.0;
    if (errPow <= 1.0e-18) return 180.0;
    return 10.0 * std::log10(sigPow / errPow);
}

} // namespace

TEST_CASE("Datit v2 syntax: param step quantization, omitted range, comma decls, switch, loops, **, ++/--, eager ternary, tuple multi-return", "[phase5c][datit_v2][syntax]")
{
    const std::string src = R"(
        param bits = 8 (1 .. 16 step 1)
        param level = 0.5
        param ratio: 1.0 .. 4.0 = 2.0

        function pairStats(a: float, b: float) -> (float, float) {
            return (a + b) * 0.5, abs(a - b)
        }

        function statefulAcc(x: float) -> float {
            history mem = 0.0
            var nxt = mem * 0.5 + x
            mem = nxt
            return nxt
        }

        var dfltA, dfltB = 1.0
        var cVal = 0.0
        for (var i = 0; i < 4; ++i) {
            cVal += 0.25
        }

        var wCount = 0
        var wAcc = 0.0
        while (wCount < 3) {
            ++wCount
            wAcc += 1.0
        }

        var pPow = 2.0 ** 3.0
        var eager = (in1 > 0.0) ? (in1 + 1.0) : (in1 - 1.0)
        var sMode = 2
        var swOut = 0.0
        switch (sMode) {
            case 0:
            case 1:
                swOut = 10.0
                break
            case 2:
                swOut = 20.0
                break
            default:
                swOut = 99.0
                break
        }

        var avg, diff = pairStats(in1, in2)
        var accA = statefulAcc(in1)
        var accB = statefulAcc(in2)

        var strictEq = (bits === 8) ? 1.0 : 0.0
        var strictNeq = (bits !== 7) ? 1.0 : 0.0

        out1 = accA + cVal * 0.0 + swOut * 0.0 + avg * 0.0 + (pPow - 8.0) + (wAcc - 3.0) + (dfltA * 0.0) + (dfltB - 1.0) + (strictEq + strictNeq - 2.0)
        out2 = accB + (eager * 0.0) + diff + bits * 0.0 + level * 0.0 + ratio * 0.0
        out3 = swOut
        out4 = pPow + wAcc
    )";

    const auto compiled = DatitCompiler::compile(src);
    INFO(compiled.diagnostics.format(src));
    REQUIRE(compiled.success);
    REQUIRE(compiled.bytecode != nullptr);
    REQUIRE(compiled.bytecode->usesDynamicIo);
    REQUIRE(compiled.bytecode->numOutputPorts >= 4);

    DatitVmInstance vm;
    vm.prepare(compiled.bytecode, 48000.0, 64);

    // Parameter step=1 check on bits (slot 0)
    vm.setParam(0, 7.6f);
    REQUIRE(vm.getParam(0) == Approx(8.0f));
    vm.setParam(0, 3.2f);
    REQUIRE(vm.getParam(0) == Approx(3.0f));
    vm.setParam(0, 8.0f);
    REQUIRE(vm.getParam(0) == Approx(8.0f));

    std::array<float, 4> in1{1.0f, 0.0f, 0.0f, 0.0f};
    std::array<float, 4> in2{0.0f, 1.0f, 0.0f, 0.0f};
    std::array<float, 4> o1{}, o2{}, o3{}, o4{};
    std::array<std::span<const float>, 2> ins{in1, in2};
    std::array<std::span<float>, 4> outs{o1, o2, o3, o4};

    {
        plugit::testing::ScopedNoAllocs guard;
        vm.executeSubBlock(ins, outs, 4);
        REQUIRE(guard.count() == 0);
    }

    // Per-callsite statefulAcc independence: accA got impulse at t=0, accB at t=1
    REQUIRE(o1[0] == Approx(1.0f));
    REQUIRE(o1[1] == Approx(0.5f));
    // at t=0: in1=1, in2=0 -> accB=0, diff=|1-0|=1 => o2[0]=1
    REQUIRE(o2[0] == Approx(1.0f));
    // at t=1: in1=0, in2=1 -> accB=1, diff=|0-1|=1 => o2[1]=2
    REQUIRE(o2[1] == Approx(2.0f));
    REQUIRE(o3[0] == Approx(20.0f));
    REQUIRE(o4[0] == Approx(11.0f)); // 2**3 + 3 = 11

    // Recursion must fail with DAT3025
    const std::string recSrc = R"(
        function rec(x: float) -> float {
            return rec(x * 0.5)
        }
        out1 = rec(in1)
    )";
    const auto recRes = DatitCompilerFrontend::compileSource(recSrc);
    REQUIRE_FALSE(recRes.success);
    REQUIRE(recRes.diagnostics.format(recSrc).find("DAT3025") != std::string::npos);
}

TEST_CASE("Datit v2 shared data across 16 polyphonic voices shares single backing slot and background feed runs lock-free", "[phase5c][datit_v2][shared_data][feed][poly]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    PatchDocument doc;
    doc.clear(false);
    const uint64_t midiInId = doc.addNode(reg, "core.midi_in", 40.0f, 120.0f, false);
    const uint64_t polyId   = doc.addNode(reg, "core.poly_container", 260.0f, 120.0f, false);
    const uint64_t outId    = doc.addNode(reg, "core.audio_out", 520.0f, 120.0f, false);
    doc.addCable(SignalType::Midi, midiInId, 0, polyId, 0, false);
    doc.addCable(SignalType::Audio, polyId, 0, outId, 0, false);
    doc.addCable(SignalType::Audio, polyId, 1, outId, 1, false);

    auto* polyNm = doc.findNode(polyId);
    REQUIRE(polyNm != nullptr);
    polyNm->subgraph = std::make_unique<PatchDocument>();
    polyNm->subgraph->clear(false);
    const uint64_t pMidi = polyNm->subgraph->addNode(reg, "poly.midi_in", 40.0f, 120.0f, false);
    const uint64_t pDat  = polyNm->subgraph->addNode(reg, "datit.vm", 280.0f, 120.0f, false);
    const uint64_t pOut  = polyNm->subgraph->addNode(reg, "poly.audio_out", 520.0f, 120.0f, false);
    polyNm->subgraph->addCable(SignalType::Audio, pDat, 0, pOut, 0, false);
    polyNm->subgraph->addCable(SignalType::Audio, pDat, 1, pOut, 1, false);
    (void)pMidi;

    const std::string sharedSrc = R"(
        shared data lut(128)

        feed mic {
            var idx = (SAMPLE_INDEX) % 128
            lut.write(idx, in1)
        }

        var v = lut.lookup(phasor(440.0))
        out1 = v + (lut.size * 0.0)
        out2 = lut.read(16)
    )";

    auto* datNodeModel = polyNm->subgraph->findNode(pDat);
    REQUIRE(datNodeModel != nullptr);
    REQUIRE(datNodeModel->processor != nullptr);
    REQUIRE(datNodeModel->processor->setProgramSource(sharedSrc));

    auto compRes = doc.compile(48000.0, kSubBlockSize, reg);
    REQUIRE(compRes.success);
    REQUIRE(compRes.tape != nullptr);

    // Verify all 16 voice pool clones share the EXACT SAME SharedDataBank and underlying SharedTableSlot vector pointer
    auto* templateDatit = dynamic_cast<DatitVmNode*>(datNodeModel->processor.get());
    REQUIRE(templateDatit != nullptr);
    auto bank = templateDatit->sharedDataBank();
    REQUIRE(bank != nullptr);
    auto slotPtr = bank->find("lut");
    REQUIRE(slotPtr != nullptr);
    REQUIRE(slotPtr->size() == 128);

    const float* baseReadPtr = slotPtr->readPtr();
    for (size_t v = 0; v < kMaxPolyVoices; ++v) {
        auto it = polyNm->voicePools[v].find(pDat);
        REQUIRE(it != polyNm->voicePools[v].end());
        auto* voiceDatit = dynamic_cast<DatitVmNode*>(it->second.processor.get());
        REQUIRE(voiceDatit != nullptr);
        REQUIRE(voiceDatit->sharedDataBank().get() == bank.get());
        REQUIRE(voiceDatit->sharedDataBank()->find("lut")->readPtr() == baseReadPtr);
    }

    // Trigger background feed synchronously for deterministic unit check and verify zero audio allocs while rendering
    std::array<float, 128> feedSamples{};
    for (size_t i = 0; i < feedSamples.size(); ++i)
        feedSamples[i] = 0.5f;
    REQUIRE(templateDatit->feedCount() == 1);
    REQUIRE(templateDatit->feedName(0) == "mic");
    REQUIRE(templateDatit->triggerFeedSamples(0, feedSamples, feedSamples, 48000.0, true));

    std::array<float, kSubBlockSize> outL{};
    std::array<float, kSubBlockSize> outR{};
    const MidiEvent noteOn{0x90, 60, 100, 0};

    {
        plugit::testing::ScopedNoAllocs guard;
        for (int b = 0; b < 4; ++b) {
            ProcessContext ctx{};
            ctx.sampleRate = 48000.0;
            ctx.numSamples = kSubBlockSize;
            ctx.hostAudioOutLeft = outL.data();
            ctx.hostAudioOutRight = outR.data();
            if (b == 0) ctx.hostMidiIn = std::span<const MidiEvent>(&noteOn, 1);
            compRes.tape->executeSubBlock(ctx);
        }
        REQUIRE(guard.count() == 0);
    }

    REQUIRE(outL[0] > 0.1f);
    REQUIRE(outR[0] > 0.1f);
}

TEST_CASE("GraphCompiler Automatic Parallel-Path PDC aligns delayed and dry branches to exact sample phase and supports latency-preserving bypass", "[phase5c][datit_v2][pdc]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    auto inNode = reg.create("core.audio_in");
    auto latNode = reg.create("datit.vm");
    auto gainDryNode = reg.create("util.gain");
    auto mixerNode = reg.create("util.mixer4");
    auto outNode = reg.create("core.audio_out");
    REQUIRE(inNode != nullptr);
    REQUIRE(latNode != nullptr);
    REQUIRE(gainDryNode != nullptr);
    REQUIRE(mixerNode != nullptr);
    REQUIRE(outNode != nullptr);

    const std::string latSrc = R"(
        latency 256
        delay dl(512)
        dl.write(in1)
        out1 = dl.read(256)
        out2 = dl.read(256)
    )";
    REQUIRE(latNode->setProgramSource(latSrc));
    latNode->prepare(48000.0, kSubBlockSize);
    REQUIRE(latNode->getLatencySamples() == 256);

    inNode->prepare(48000.0, kSubBlockSize);
    gainDryNode->prepare(48000.0, kSubBlockSize);
    mixerNode->prepare(48000.0, kSubBlockSize);
    outNode->setParameter(0, 1.0f);
    outNode->prepare(48000.0, kSubBlockSize);

    std::array<GraphNodeDesc, 5> nodes{{
        {1, inNode.get(), false},
        {2, latNode.get(), false},
        {3, gainDryNode.get(), false},
        {4, mixerNode.get(), false},
        {5, outNode.get(), false},
    }};
    std::array<GraphCableDesc, 6> cables{{
        {1, 0, 2, 0}, // audio_in -> latNode
        {1, 0, 3, 0}, // audio_in -> gainDryNode (parallel fast branch)
        {2, 0, 4, 0}, // latNode -> mixer ch0
        {3, 0, 4, 1}, // gainDryNode -> mixer ch1
        {4, 0, 5, 0}, // mixer -> outL
        {4, 0, 5, 1}, // mixer -> outR
    }};

    auto res = GraphCompiler::compile(nodes, cables, 5);
    REQUIRE(res.success);
    REQUIRE(res.pdcDelaysInserted >= 1);
    REQUIRE(res.totalLatencySamples == 256);

    // Send 1.0 impulse at t=0 and collect 512 output samples; both branches must sum cleanly at t=256!
    std::vector<float> outL(512, 0.0f);
    std::vector<float> outR(512, 0.0f);
    std::array<float, kSubBlockSize> inL{};
    std::array<float, kSubBlockSize> inR{};

    {
        plugit::testing::ScopedNoAllocs guard;
        for (size_t blk = 0; blk < 8; ++blk) {
            inL.fill(0.0f);
            inR.fill(0.0f);
            if (blk == 0) inL[0] = 0.4f;

            ProcessContext ctx{};
            ctx.sampleRate = 48000.0;
            ctx.numSamples = kSubBlockSize;
            ctx.hostAudioInLeft = inL.data();
            ctx.hostAudioInRight = inR.data();
            ctx.hostAudioOutLeft = &outL[blk * kSubBlockSize];
            ctx.hostAudioOutRight = &outR[blk * kSubBlockSize];
            res.tape->executeSubBlock(ctx);
        }
        REQUIRE(guard.count() == 0);
    }

    // Both branches must align with 0-sample phase error right on sample 256 (sum = ~0.8)
    REQUIRE(std::abs(outL[0]) < 1.0e-5f);
    REQUIRE(outL[256] == Approx(0.8f).margin(0.05f));

    // Latency-preserving bypass: bypassing latNode keeps 256-sample arrival latency intact
    latNode->reset();
    nodes[1].bypassed = true;
    auto bypRes = GraphCompiler::compile(nodes, cables, 5);
    REQUIRE(bypRes.success);
    REQUIRE(bypRes.totalLatencySamples == 256);

    std::vector<float> bypOutL(512, 0.0f);
    std::vector<float> bypOutR(512, 0.0f);
    for (size_t blk = 0; blk < 8; ++blk) {
        inL.fill(0.0f);
        if (blk == 0) inL[0] = 0.4f;
        ProcessContext ctx{};
        ctx.sampleRate = 48000.0;
        ctx.numSamples = kSubBlockSize;
        ctx.hostAudioInLeft = inL.data();
        ctx.hostAudioInRight = inR.data();
        ctx.hostAudioOutLeft = &bypOutL[blk * kSubBlockSize];
        ctx.hostAudioOutRight = &bypOutR[blk * kSubBlockSize];
        bypRes.tape->executeSubBlock(ctx);
    }
    REQUIRE(std::abs(bypOutL[0]) < 1.0e-5f);
    REQUIRE(bypOutL[256] == Approx(0.8f).margin(0.05f));

    // Zero-latency fast path check: 0 PDC steps inserted when all nodes report 0 latency
    std::array<GraphNodeDesc, 3> fastNodes{{
        {1, inNode.get(), false},
        {3, gainDryNode.get(), false},
        {5, outNode.get(), false},
    }};
    std::array<GraphCableDesc, 2> fastCables{{
        {1, 0, 3, 0},
        {3, 0, 5, 0},
    }};
    auto fastRes = GraphCompiler::compile(fastNodes, fastCables, 5);
    REQUIRE(fastRes.success);
    REQUIRE(fastRes.pdcDelaysInserted == 0);
    REQUIRE(fastRes.totalLatencySamples == 0);
}

TEST_CASE("Datit v2 spectral STFT identity > 110 dB SNR with zero audio allocations and DAT3026 scope isolation", "[phase5c][datit_v2][spectral]")
{
    for (const auto [frameSize, overlap] : std::array<std::pair<uint32_t, uint32_t>, 2>{{{1024u, 4u}, {2048u, 8u}}}) {
        const std::string src = "spectral specId(" + std::to_string(frameSize) + ", " + std::to_string(overlap) + R"() {
            mag = mag
            phase = phase
        }
        out1 = specId(in1)
        out2 = out1)";

        const auto compiled = DatitCompiler::compile(src);
        INFO("spectral(" << frameSize << ", " << overlap << "): " << compiled.diagnostics.format(src));
        REQUIRE(compiled.success);

        DatitVmInstance vm;
        vm.prepare(compiled.bytecode, 48000.0, kSubBlockSize);
        REQUIRE(vm.getLatencySamples() == frameSize);

        const size_t total = 16384;
        std::vector<float> in(total, 0.0f);
        std::vector<float> out1(total, 0.0f);
        std::vector<float> out2(total, 0.0f);
        for (size_t i = 0; i < total; ++i)
            in[i] = static_cast<float>(0.6 * std::sin(2.0 * 3.14159265358979323846 * 440.0 * static_cast<double>(i) / 48000.0));

        {
            plugit::testing::ScopedNoAllocs guard;
            for (size_t pos = 0; pos < total; pos += kSubBlockSize) {
                std::array<std::span<const float>, 1> ins{std::span<const float>(&in[pos], kSubBlockSize)};
                std::array<std::span<float>, 2> outs{
                    std::span<float>(&out1[pos], kSubBlockSize),
                    std::span<float>(&out2[pos], kSubBlockSize),
                };
                vm.executeSubBlock(ins, outs, kSubBlockSize);
            }
            REQUIRE(guard.count() == 0);
        }

        // Compare output against input delayed by exact `frameSize` samples after OLA warmup
        const size_t evalStart = frameSize * 2u;
        const size_t evalCount = total - evalStart - frameSize;
        std::vector<float> delayedRef(evalCount);
        for (size_t i = 0; i < evalCount; ++i)
            delayedRef[i] = in[evalStart + i - frameSize];
        std::vector<float> sliceOut(out1.begin() + static_cast<ptrdiff_t>(evalStart),
                                    out1.begin() + static_cast<ptrdiff_t>(evalStart + evalCount));

        const double snrDb = computeSnrDb(delayedRef, sliceOut, 0, evalCount);
        INFO("STFT(" << frameSize << ", " << overlap << ") SNR = " << snrDb << " dB");
        REQUIRE(snrDb > 110.0);
    }

    // Scope isolation DAT3026: referencing outside history inside spectral must error cleanly
    const std::string badSpec = R"(
        history leak = 0.0
        spectral bad(1024, 4) {
            mag = mag + leak
        }
        out1 = bad(in1)
    )";
    const auto badRes = DatitCompilerFrontend::compileSource(badSpec);
    REQUIRE_FALSE(badRes.success);
    REQUIRE(badRes.diagnostics.format(badSpec).find("DAT3026") != std::string::npos);
}

TEST_CASE("Datit v2 intrinsics, 32 params, dynamic 16-ch IO, 16.7M buffer limit & shared 2048 loop cap diagnostics", "[phase5c][datit_v2][limits][intrinsics]")
{
    // All v2 intrinsics + 16-channel dynamic IO + Math.*
    std::string dynSrc;
    for (int i = 0; i < 32; ++i)
        dynSrc += "param p" + std::to_string(i) + " = 0.5 (0.0 .. 1.0)\n";
    dynSrc += R"(
        delay dl(256)
        dl.write(in1)
        var w = wrap(1.25, 0.0, 1.0)
        var f = fold(1.25, -1.0, 1.0)
        var dcb = dcblock(in1)
        var dlt = delta(in1)
        var sh = sah(in1, phasor(1000.0))
        var cy = cycle(220.0)
        var lp = lowpass(in1, 1000.0)
        var hp = highpass(in1, 400.0)
        var hy = hypot(3.0, 4.0)
        var mn = min(1.0, 2.0, -3.0)
        var mx = max(1.0, 9.0, 4.0)
        var ms = Math.sin(halfpi)
        out1 = w + f + hy + mn + mx + ms + dl.read(4) * 0.0
        out16 = in16 + dcb + dlt + sh + cy + lp + hp + p31 * 0.0
    )";

    DatitVmNode vmNode;
    std::string err;
    REQUIRE(vmNode.setProgramSource(dynSrc, &err));
    REQUIRE(vmNode.getPorts().size() == 32); // 16 inputs + 16 outputs
    REQUIRE(vmNode.getParameters().size() == 33); // 32 macro params + mix

    // 16.7M total buffer sample limit diagnostic
    const std::string tooBigBuf = R"(
        delay hugeA(10000000)
        delay hugeB(10000000)
        hugeA.write(in1)
        hugeB.write(in2)
        out1 = hugeA.read(1) + hugeB.read(1)
    )";
    const auto bigRes = DatitCompilerFrontend::compileSource(tooBigBuf);
    REQUIRE_FALSE(bigRes.success);

    // Shared 2048 loop iteration cap sets LoopGuardTriggered and records offending line
    const std::string heavyLoop = R"(param trip = 1 (0 .. 1)
var acc = 0.0
for (var k = 0; k < 5000; ++k) {
    acc += 0.0001
}
out1 = acc
out2 = acc)";
    DatitVmNode capNode;
    REQUIRE(capNode.setProgramSource(heavyLoop));
    capNode.prepare(48000.0, 1);

    std::array<float, 1> in0{0.0f}, o0{}, o1{};
    std::array<PortView, 4> inV{PortView{SignalType::Audio, in0}, PortView{SignalType::Audio, in0}, PortView{}, PortView{}};
    std::array<PortView, 2> outV{PortView{SignalType::Audio, o0}, PortView{SignalType::Audio, o1}};
    ProcessContext ctx{48000.0, 1};
    capNode.processSubBlock(ctx, inV, outV);
    REQUIRE(capNode.lastOffendingLoopLine() == 3);
}

TEST_CASE("All 10 Datit v2 showcase programs (5.59-5.68) compile to VM + C++20 and process audio with zero heap allocations", "[phase5c][datit_v2][showcase][transpiler]")
{
    const auto& programs = allDatitV2ShowcasePrograms();
    REQUIRE(programs.size() >= 10);

    for (const auto& prog : programs) {
        INFO("Showcase: " << prog.id << " (" << prog.name << ")");

        DatitVmNode vmNode;
        std::string err;
        const bool ok = vmNode.setProgramSource(prog.source, &err);
        INFO("VM compile error: " << err);
        REQUIRE(ok);
        vmNode.prepare(48000.0, kSubBlockSize);

        // Transpile to native C++20
        const auto tx = DatitCppTranspiler::transpileSource(
            prog.source, TranspileOptions{"Tx_" + prog.id.substr(3), "plugit::generated", "datit.tx." + prog.id, true});
        INFO("Transpile diags: " << tx.diagnostics.format(prog.source));
        REQUIRE(tx.success);
        REQUIRE(tx.cppCode.find("getLatencySamples()") != std::string::npos);

        if (prog.source.find("spectral") != std::string::npos) {
            REQUIRE(tx.cppCode.find("SpectralStftRunner<1024u, 4u>") != std::string::npos);
            REQUIRE(vmNode.getLatencySamples() >= 1024);
        }
        if (prog.source.find("latency 0.005 * samplerate") != std::string::npos) {
            REQUIRE(vmNode.getLatencySamples() == 240);
        }

        // Render 4096 samples with stereo sine + impulse stimulus under zero-allocation guard
        std::array<float, kSubBlockSize> inL{}, inR{}, cv1{}, cv2{};
        std::array<float, kSubBlockSize> outL{}, outR{};
        float peakOut = 0.0f;

        {
            plugit::testing::ScopedNoAllocs guard;
            for (size_t blk = 0; blk < 64; ++blk) {
                for (size_t s = 0; s < kSubBlockSize; ++s) {
                    const size_t t = blk * kSubBlockSize + s;
                    const float sig = static_cast<float>(0.45 * std::sin(2.0 * 3.14159265358979323846 * 220.0 * static_cast<double>(t) / 48000.0))
                                    + (t == 0 ? 0.5f : 0.0f);
                    inL[s] = sig;
                    inR[s] = sig * 0.85f;
                }
                std::array<PortView, 4> ins{PortView{SignalType::Audio, inL}, PortView{SignalType::Audio, inR}, PortView{SignalType::CV, cv1}, PortView{SignalType::CV, cv2}};
                std::array<PortView, 2> outs{PortView{SignalType::Audio, outL}, PortView{SignalType::Audio, outR}};
                ProcessContext ctx{48000.0, kSubBlockSize};
                vmNode.processSubBlock(ctx, ins, outs);

                for (size_t s = 0; s < kSubBlockSize; ++s) {
                    REQUIRE(std::isfinite(outL[s]));
                    REQUIRE(std::isfinite(outR[s]));
                    peakOut = std::max(peakOut, std::max(std::abs(outL[s]), std::abs(outR[s])));
                }
            }
            REQUIRE(guard.count() == 0);
        }

        REQUIRE(peakOut > 1.0e-4f);
    }
}
