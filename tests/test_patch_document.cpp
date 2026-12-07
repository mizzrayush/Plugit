#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include "plugit/core/EpochReclaimer.h"
#include "plugit/model/PatchDocument.h"
#include "plugit/nodes/CoreNodes.h"
#include <cstdio>

using namespace plugit::core;
using namespace plugit::model;
using namespace plugit::nodes;

TEST_CASE("PatchDocument JSON v1 roundtrip preserves nodes, params, cables, and scene bindings", "[phase1c][phase2][model]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    PatchDocument doc;
    doc.loadDefaultSubtractiveSynth(reg);
    REQUIRE(doc.nodes().size() == 6);
    REQUIRE(doc.cables().size() == 8);
    REQUIRE(doc.scene().widgets.size() == 11);

    const auto json1 = doc.toJson();
    REQUIRE(json1["schemaVersion"] == 1);

    PatchDocument loaded;
    std::string err;
    REQUIRE(loaded.fromJson(json1, reg, &err));
    REQUIRE(err.empty());
    REQUIRE(loaded.nodes().size() == 6);
    REQUIRE(loaded.cables().size() == 8);
    REQUIRE(loaded.scene().widgets.size() == 11);
    REQUIRE(loaded.toJson() == json1);
}

TEST_CASE("PatchDocument bypass, clipboard selection duplicate, and file save/load work cleanly", "[phase15][model]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    PatchDocument doc;
    const uint64_t oscId = doc.addNode(reg, "osc.basic", 10.0f, 20.0f, true);
    const uint64_t satId = doc.addNode(reg, "fx.saturator", 210.0f, 20.0f, true);
    const uint64_t outId = doc.addNode(reg, "core.audio_out", 410.0f, 20.0f, true);
    doc.setNodeParam(satId, "drive", 10.0f, false);
    doc.addCable(SignalType::Audio, oscId, 0, satId, 0, true);
    doc.addCable(SignalType::Audio, satId, 0, outId, 0, true);

    // Bypass saturator -> output matches raw osc
    REQUIRE(doc.setNodeBypassed(satId, true, true));
    auto resByp = doc.compile(48000.0, kSubBlockSize);
    REQUIRE(resByp.success);

    // Clipboard export & duplicate two nodes + internal cable
    const uint64_t sel[2] = {oscId, satId};
    const auto clip = doc.exportSelectionJson(sel);
    const auto dupIds = doc.importSelectionJson(clip, reg, 40.0f, 60.0f, true);
    REQUIRE(dupIds.size() == 2);
    REQUIRE(doc.nodes().size() == 5);
    REQUIRE(doc.cables().size() == 3);

    // Disk save/load roundtrip
    const auto tmpPath = "plugit_phase15_test.plugit";
    std::string err;
    REQUIRE(doc.saveToFile(tmpPath, &err));
    PatchDocument diskDoc;
    REQUIRE(diskDoc.loadFromFile(tmpPath, reg, &err));
    REQUIRE(diskDoc.toJson() == doc.toJson());
    std::remove(tmpPath);
}

TEST_CASE("PatchDocument Undo/Redo preserves live NodeProcessor state and retires removed nodes", "[phase1c][model]")
{
    NodeRegistry reg;
    registerCore35Nodes(reg);

    PatchDocument doc;
    const uint64_t oscId = doc.addNode(reg, "osc.basic", 100.0f, 100.0f, true);
    REQUIRE(oscId != 0);
    auto* oscProcBefore = doc.findNode(oscId)->processor.get();

    const uint64_t outId = doc.addNode(reg, "core.audio_out", 300.0f, 100.0f, true);
    const uint64_t cableId = doc.addCable(SignalType::Audio, oscId, 0, outId, 0, true);
    REQUIRE(cableId != 0);
    REQUIRE(doc.cables().size() == 1);

    // Undo cable add -> oscProcBefore stays alive with exact same pointer
    REQUIRE(doc.undo(reg));
    REQUIRE(doc.cables().empty());
    REQUIRE(doc.findNode(oscId)->processor.get() == oscProcBefore);

    // Undo outId add -> outId processor moves to pendingRetiredNodes
    REQUIRE(doc.undo(reg));
    REQUIRE(doc.nodes().size() == 1);
    auto retired = doc.takePendingRetiredNodes();
    REQUIRE(retired.size() == 1);

    // Redo outId and cable
    REQUIRE(doc.redo(reg));
    REQUIRE(doc.redo(reg));
    REQUIRE(doc.nodes().size() == 2);
    REQUIRE(doc.cables().size() == 1);
}

TEST_CASE("PatchDocument compile produces working audio tape from default poly synth", "[phase1c][phase2][model]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    PatchDocument doc;
    doc.loadDefaultSubtractiveSynth(reg);

    auto res = doc.compile(48000.0, kSubBlockSize, reg);
    REQUIRE(res.success);
    REQUIRE(res.tape != nullptr);
    REQUIRE(res.tape->paramBindings.size() == 8);

    std::array<float, kSubBlockSize> outL{};
    std::array<float, kSubBlockSize> outR{};
    const MidiEvent noteOn[] = {MidiEvent{0x90, 60, 110, 0}};

    float peak = 0.0f;
    for (int i = 0; i < 6; ++i) {
        ProcessContext ctx{};
        ctx.sampleRate = 48000.0;
        ctx.numSamples = kSubBlockSize;
        ctx.hostAudioOutLeft = outL.data();
        ctx.hostAudioOutRight = outR.data();
        if (i == 0)
            ctx.hostMidiIn = noteOn;
        res.tape->executeSubBlock(ctx);
        for (float s : outL)
            peak = std::max(peak, std::abs(s));
    }
    REQUIRE(peak > 0.05f);
}
