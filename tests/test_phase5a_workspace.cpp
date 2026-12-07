#include <catch2/catch_test_macros.hpp>
#include "plugit/core/GraphCompiler.h"
#include "plugit/model/PatchDocument.h"
#include "plugit/nodes/CoreNodes.h"

using namespace plugit::core;
using namespace plugit::model;
using namespace plugit::nodes;

TEST_CASE("PatchDocument spliceNodeOnCable inserts node cleanly with Undo/Redo", "[phase5a][model]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    PatchDocument doc;
    const auto oscId = doc.addNode(reg, "osc.basic", 100.0f, 100.0f, false);
    const auto outId = doc.addNode(reg, "core.audio_out", 500.0f, 100.0f, false);
    const auto origCableId = doc.addCable(SignalType::Audio, oscId, 0, outId, 0, false);
    REQUIRE(origCableId != 0);
    REQUIRE(doc.cables().size() == 1);

    const auto svfId = doc.addNode(reg, "flt.svf", 300.0f, 100.0f, true);
    REQUIRE(doc.spliceNodeOnCable(origCableId, svfId, true));
    REQUIRE(doc.cables().size() == 2);

    bool hasIn = false, hasOut = false;
    for (const auto& c : doc.cables()) {
        if (c.srcNodeId == oscId && c.dstNodeId == svfId) hasIn = true;
        if (c.srcNodeId == svfId && c.dstNodeId == outId) hasOut = true;
    }
    REQUIRE(hasIn);
    REQUIRE(hasOut);

    REQUIRE(doc.undo(reg));
    REQUIRE(doc.cables().size() == 1);
    REQUIRE(doc.cables()[0].srcNodeId == oscId);
    REQUIRE(doc.cables()[0].dstNodeId == outId);
}

TEST_CASE("PatchDocument GraphGroupFrame, customAccentColor & Auto-Layout serialize cleanly", "[phase5a][model]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    PatchDocument doc;
    const auto oscId = doc.addNode(reg, "osc.basic", 600.0f, 400.0f, false);
    const auto fltId = doc.addNode(reg, "flt.svf", 120.0f, 200.0f, false);
    const auto outId = doc.addNode(reg, "core.audio_out", 40.0f, 80.0f, false);
    doc.addCable(SignalType::Audio, oscId, 0, fltId, 0, false);
    doc.addCable(SignalType::Audio, fltId, 0, outId, 0, false);

    if (auto* nm = doc.findNode(fltId))
        nm->customAccentColor = 0xfff59e0bu;

    GraphGroupFrame frame;
    frame.title = "Synth Voice Core";
    frame.comment = "Oscillator through ZDF SVF";
    frame.x = 60.0f; frame.y = 40.0f; frame.w = 600.0f; frame.h = 440.0f;
    frame.accentColor = 0xff22d3eeu;
    const auto frameId = doc.addGroupFrame(frame, true);
    REQUIRE(frameId != 0);

    // Topological auto-layout orders osc < flt < out cleanly left-to-right
    doc.arrangeNodesAutoLayout(true);
    REQUIRE(doc.findNode(oscId)->x < doc.findNode(fltId)->x);
    REQUIRE(doc.findNode(fltId)->x < doc.findNode(outId)->x);

    // Align Left snaps selection to leftmost X
    const uint64_t sel[] = {oscId, fltId};
    doc.alignSelectedNodes(sel, PatchDocument::AlignMode::Left, true);
    REQUIRE(doc.findNode(oscId)->x == doc.findNode(fltId)->x);

    // JSON roundtrip preserves customAccentColor & GraphGroupFrame
    const auto json = doc.toJson();
    PatchDocument reloaded;
    REQUIRE(reloaded.fromJson(json, reg));
    REQUIRE(reloaded.frames().size() == 1);
    REQUIRE(reloaded.frames()[0].title == "Synth Voice Core");
    REQUIRE(reloaded.findNode(fltId)->customAccentColor == 0xfff59e0bu);

    // Port probe descriptors exist on compiled tape
    const auto res = reloaded.compile(48000.0, kSubBlockSize, reg);
    REQUIRE(res.success);
    REQUIRE(res.tape != nullptr);
    const auto* probe = res.tape->findPortProbe(oscId, 0, true);
    REQUIRE(probe != nullptr);
    REQUIRE(probe->type == SignalType::Audio);
    REQUIRE(probe->audioArenaOffset != CompiledExecutionTape::kInvalidOffset);
}
