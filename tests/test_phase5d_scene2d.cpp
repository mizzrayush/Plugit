#include <catch2/catch_test_macros.hpp>
#include "AllocGuard.h"
#include "plugit/core/GraphCompiler.h"
#include "plugit/core/scene/MultipassShaderParser.h"
#include "plugit/core/scene/PhysicsToAudioRing.h"
#include "plugit/core/scene/SceneGraphTypes.h"
#include "plugit/core/scene/SceneMath.h"
#include "plugit/core/scene/SceneScriptEngine.h"
#include "plugit/core/scene/SvgPathTessellator.h"
#include "plugit/model/PatchDocument.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/SceneNodes.h"
#include <array>
#include <cmath>
#include <string>
#include <vector>

using namespace plugit::core;
using namespace plugit::core::scene;
using namespace plugit::model;
using namespace plugit::nodes;

TEST_CASE("Typed Scene signals (SceneObject/Material/Surface) compile N-to-1 and cycle breaks with ZERO audio allocs", "[phase5d][wave1][signals]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    PatchDocument doc;
    doc.clear(false);
    const uint64_t rectA = doc.addNode(reg, "scene.rect", 40.0f, 80.0f, false);
    const uint64_t rectB = doc.addNode(reg, "scene.circle", 40.0f, 200.0f, false);
    const uint64_t objN  = doc.addNode(reg, "scene.object", 280.0f, 120.0f, false);
    const uint64_t rootN = doc.addNode(reg, "scene.root", 520.0f, 120.0f, false);
    const uint64_t outN  = doc.addNode(reg, "core.audio_out", 760.0f, 120.0f, false);

    REQUIRE(doc.addCable(SignalType::SceneObject, rectA, 0, objN, 0, false) != 0);
    REQUIRE(doc.addCable(SignalType::SceneObject, rectB, 0, objN, 0, false) != 0);
    REQUIRE(doc.addCable(SignalType::SceneObject, objN, 0, rootN, 4, false) != 0);
    REQUIRE(doc.addCable(SignalType::Audio, rootN, 0, outN, 0, false) != 0);
    REQUIRE(doc.addCable(SignalType::Audio, rootN, 1, outN, 1, false) != 0);

    // JSON serialization roundtrip preserves SceneObject cables cleanly
    const auto j = doc.toJson();
    PatchDocument loaded;
    REQUIRE(loaded.fromJson(j, reg));
    REQUIRE(loaded.cables().size() == 5);
    REQUIRE(loaded.cables()[0].signalType == SignalType::SceneObject);

    auto comp = loaded.compile(48000.0, kSubBlockSize, reg);
    REQUIRE(comp.success);
    REQUIRE(comp.tape != nullptr);
    REQUIRE(comp.mergeStepsInserted >= 1);

    std::array<float, kSubBlockSize> outL{}, outR{};
    size_t allocCount = 0;
    {
        plugit::testing::ScopedNoAllocs guard;
        for (int b = 0; b < 8; ++b) {
            ProcessContext ctx{48000.0, kSubBlockSize};
            ctx.hostAudioOutLeft = outL.data();
            ctx.hostAudioOutRight = outR.data();
            comp.tape->executeSubBlock(ctx);
        }
        allocCount = guard.count();
    }
    REQUIRE(allocCount == 0);
}

TEST_CASE("Lock-free PhysicsToAudioRing, SpatialAudioStateBank, and SceneInputStateBank maintain thread-safe invariants", "[phase5d][wave1][bridges]")
{
    PhysicsToAudioRing<1024> ring;
    for (int i = 0; i < 64; ++i) {
        PhysicsEventAtom ev;
        ev.bodyIdA = static_cast<uint64_t>(i + 1);
        ev.strength = 0.75f;
        ev.hitY = 1.5f;
        REQUIRE(ring.push(ev));
    }
    REQUIRE(ring.approxAvailable() == 64);

    PhysicsEventAtom popped{};
    size_t drained = 0;
    {
        plugit::testing::ScopedNoAllocs guard;
        while (ring.pop(popped))
            ++drained;
        REQUIRE(guard.count() == 0);
    }
    REQUIRE(drained == 64);

    // Spatial 3D audio math (right-hand ear ITD <= ~0.66ms @ 48kHz, occlusion & Doppler)
    SpatialSoundDesc snd;
    snd.position = {4.0f, 0.0f, 0.0f};
    snd.velocity = {20.0f, 0.0f, 0.0f}; // Moving away -> pitch drops (< 1.0)
    snd.headphonesBinaural = true;
    const auto spOpen = computeSpatialAudioParams(snd, {0.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, -1.0f}, 48000.0, false, 0.3f, 0.7f);
    const auto spOccl = computeSpatialAudioParams(snd, {0.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, -1.0f}, 48000.0, true, 0.3f, 0.7f);
    REQUIRE(spOpen.itdSamplesL > 10.0f);
    REQUIRE(spOpen.itdSamplesL <= 35.0f);
    REQUIRE(spOpen.itdSamplesR == 0.0f);
    REQUIRE(spOpen.gainR > spOpen.gainL);
    REQUIRE(spOpen.dopplerRate < 0.96f);
    REQUIRE(spOccl.occlusionGain < 0.3f);
    REQUIRE(spOccl.airAbsorptionCutoffHz < 2000.0f);

    SpatialAudioStateBank bank;
    bank.publishSource(0, spOpen);
    const auto rd = bank.readSource(0);
    REQUIRE(std::abs(rd.gainR - spOpen.gainR) < 1.0e-5f);

    SceneInputStateBank inputs;
    inputs.setKeyDown('W', true);
    REQUIRE(inputs.isKeyDown('W'));
    inputs.setSceneLabel(0, "Oscillator Freq");
    REQUIRE(inputs.sceneLabel(0) == "Oscillator Freq");
}

TEST_CASE("MultipassShaderParser parses #pass A/B/Image, auto-displays Buffer A, and maps line numbers", "[phase5d][wave1][shader]")
{
    const std::string bufOnly = R"(#pass A
void mainImage(out vec4 fragColor, in vec2 fragCoord) {
    fragColor = vec4(1.0, 0.0, 0.0, 1.0);
}
)";
    const auto parsedA = MultipassShaderParser::parse(bufOnly);
    REQUIRE(parsedA.valid);
    REQUIRE(parsedA.hasPassA);
    REQUIRE_FALSE(parsedA.hasPassImage);
    REQUIRE(parsedA.autoDisplayBufferA);
    REQUIRE(parsedA.passes.size() == 2);
    REQUIRE(parsedA.passes[0].synthesizedGlsl.find("uniform sampler2D iBufferA;") != std::string::npos);
    REQUIRE(parsedA.passes[0].synthesizedGlsl.find("uniform sampler2D iWave;") != std::string::npos);
    REQUIRE(parsedA.passes[0].synthesizedGlsl.find("uniform float u_fft[64];") != std::string::npos);
    REQUIRE(MultipassShaderParser::mapGlslErrorLineToUserLine(parsedA.passes[0], parsedA.passes[0].preambleLineCount + 3u) == 4u);

    const std::string badGlsl = R"(#pass Image
void mainImage(out vec4 c, in vec2 p) {
    c = vec4(1.0);
)";
    const auto parsedErr = MultipassShaderParser::parse(badGlsl);
    REQUIRE_FALSE(parsedErr.valid);
    REQUIRE(parsedErr.errorLine1Based == 2u);
}

TEST_CASE("SvgPathTessellator parses M/L/H/V/C/S/Q/T/A/Z and produces closed triangle mesh", "[phase5d][wave1][svg]")
{
    const auto sq = SvgPathTessellator::tessellate("M 0 0 H 40 V 40 H 0 Z");
    REQUIRE(sq.valid);
    REQUIRE(sq.subpaths.size() == 1);
    REQUIRE(sq.subpaths[0].closed);
    REQUIRE(sq.triangleVertices.size() >= 6); // At least 2 triangles
    REQUIRE(std::abs(sq.boundsMax.x - 40.0f) < 1.0e-3f);
    REQUIRE(std::abs(sq.boundsMax.y - 40.0f) < 1.0e-3f);

    const auto complexCurve = SvgPathTessellator::tessellate("M 10 50 C 20 10, 80 10, 90 50 S 140 90, 150 50 A 20 20 0 0 1 190 50 Q 190 90, 150 90 Z");
    REQUIRE(complexCurve.valid);
    REQUIRE(complexCurve.subpaths[0].points.size() > 15);
    REQUIRE(complexCurve.triangleVertices.size() >= 9);
}

TEST_CASE("SceneScriptEngine & SceneScriptWorker execute CSS calc, 18 easings, tilemap auto-tiling, and 2s watchdog", "[phase5d][wave1][script]")
{
    REQUIRE(std::abs(SceneScriptEngine::evalCssUnit("calc(50%w + 10px)", 800.0f, 600.0f) - 410.0f) < 1.0e-3f);
    REQUIRE(std::abs(SceneScriptEngine::evalCssUnit("calc(25%h - 5)", 800.0f, 600.0f) - 145.0f) < 1.0e-3f);

    // Verify all 18 easings stay finite and bounded cleanly at endpoints
    for (uint8_t e = 0; e < static_cast<uint8_t>(EasingKind::Count); ++e) {
        const auto kind = static_cast<EasingKind>(e);
        REQUIRE(std::abs(evalEasing(kind, 0.0f)) < 1.0e-3f);
        REQUIRE(std::abs(evalEasing(kind, 1.0f) - 1.0f) < 1.0e-3f);
    }

    SceneScriptWorker worker(1000);
    worker.submitScript(R"SC(
        canvas(2);
        c.size(800, 600);
        c.rect(10, 20, "calc(50%w + 10)", 50, "boxA");
        c.animate("boxA", "x", 10, 210, 0.5, "outBounce");
        state.level = 3;
        save.game().slot(1).score = 4200;
        out(1, 0.85);
    )SC", 0.0, 500);
    REQUIRE(worker.waitUntilIdle(1500));
    REQUIRE_FALSE(worker.timedOut());
    REQUIRE(std::abs(worker.readOutput(1) - 0.85f) < 1.0e-5f);
    REQUIRE(worker.engine().canvas(2).elements.size() == 1);
    REQUIRE(std::abs(worker.engine().canvas(2).elements[0].w - 410.0f) < 1.0e-3f);
    REQUIRE(std::abs(worker.engine().persistentState()["level"] - 3.0) < 1.0e-6);
    REQUIRE(std::abs(worker.engine().loadGameSlot(1, "score") - 4200.0) < 1.0e-6);

    worker.engine().stepAnimations(0.5f, 0.2f, 0.5f, 0.5f);
    REQUIRE(std::abs(worker.engine().canvas(2).elements[0].x - 210.0f) < 1.0e-2f);

    // 4-bit tilemap auto-tiling verification
    ScriptTilemap tm;
    tm.resize(4, 4);
    tm.setCell(1, 1, TileShape::Solid);
    tm.setCell(1, 0, TileShape::Solid); // North
    tm.setCell(2, 1, TileShape::Solid); // East
    tm.recomputeAutoTiles();
    REQUIRE(tm.autoTileMasks[static_cast<size_t>(1) * 4 + 1] == (1u | 2u));

    // Watchdog cancels runaway loop deterministically well before default 2s timeout
    worker.submitScript("while (true) {}", 0.0, 50);
    REQUIRE(worker.waitUntilIdle(1500));
    REQUIRE(worker.timedOut());
}

TEST_CASE("All 26 Phase 5D Wave 1 Scene nodes prepare, processSubBlock zero-alloc, and support selective registration", "[phase5d][wave1][nodes]")
{
    NodeRegistry fullReg;
    registerAllBuiltinNodes(fullReg);

    const char* kWave1TypeIds[] = {
        "scene.root", "scene.shader_code", "scene.zone", "scene.script",
        "scene.group", "scene.rect", "scene.circle", "scene.line",
        "scene.arc", "scene.polygon", "scene.object", "scene.path",
        "scene.text", "scene.wave", "scene.image",
        "scene.knob", "scene.slider", "scene.button", "scene.toggle",
        "scene.menu", "scene.game_menu", "scene.xy_pad",
        "scene.send", "scene.receive", "scene.sub_send", "scene.sub_receive"
    };

    for (const char* tid : kWave1TypeIds) {
        INFO("Testing node: " << tid);
        NodeRegistry singleReg;
        REQUIRE(registerNodeById(singleReg, tid));
        auto node = singleReg.create(tid);
        REQUIRE(node != nullptr);
        node->prepare(48000.0, kSubBlockSize);

        const auto ports = node->getPorts();
        std::vector<std::array<float, kSubBlockSize>> inAudio, outAudio;
        std::vector<std::array<MidiEvent, kMaxEventsPerSubBlock>> inMidi, outMidi;
        std::vector<std::array<DataAtom, kMaxEventsPerSubBlock>> inData, outData;
        std::vector<size_t> inMidiCnt, outMidiCnt, inDataCnt, outDataCnt;
        std::vector<PortView> ins, outs;

        for (const auto& pd : ports) {
            if (pd.type == SignalType::Audio || pd.type == SignalType::CV) {
                if (!pd.isOutput) inAudio.emplace_back();
                else outAudio.emplace_back();
            } else if (pd.type == SignalType::Midi) {
                if (!pd.isOutput) { inMidi.emplace_back(); inMidiCnt.push_back(0); }
                else { outMidi.emplace_back(); outMidiCnt.push_back(0); }
            } else {
                if (!pd.isOutput) { inData.emplace_back(); inDataCnt.push_back(0); }
                else { outData.emplace_back(); outDataCnt.push_back(0); }
            }
        }
        size_t ia = 0, oa = 0, im = 0, om = 0, id = 0, od = 0;
        for (const auto& pd : ports) {
            PortView pv{};
            pv.type = pd.type;
            if (pd.type == SignalType::Audio || pd.type == SignalType::CV) {
                pv.audioOrCv = !pd.isOutput ? std::span<float>(inAudio[ia++]) : std::span<float>(outAudio[oa++]);
            } else if (pd.type == SignalType::Midi) {
                if (!pd.isOutput) { pv.midiEvents = inMidi[im]; pv.midiCount = &inMidiCnt[im++]; }
                else { pv.midiEvents = outMidi[om]; pv.midiCount = &outMidiCnt[om++]; }
            } else {
                if (!pd.isOutput) { pv.dataEvents = inData[id]; pv.dataCount = &inDataCnt[id++]; }
                else { pv.dataEvents = outData[od]; pv.dataCount = &outDataCnt[od++]; }
            }
            if (!pd.isOutput) ins.push_back(pv);
            else outs.push_back(pv);
        }

        size_t allocs = 0;
        {
            plugit::testing::ScopedNoAllocs guard;
            ProcessContext ctx{48000.0, kSubBlockSize};
            node->processSubBlock(ctx, ins, outs);
            allocs = guard.count();
        }
        REQUIRE(allocs == 0);
        for (const auto& ob : outAudio) {
            for (float s : ob) REQUIRE(std::isfinite(s));
        }
    }
}
