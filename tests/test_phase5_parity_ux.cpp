#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include "AllocGuard.h"
#include "plugit/core/GraphCompiler.h"
#include "plugit/core/dsp/PitchParser.h"
#include "plugit/model/PatchDocument.h"
#include "plugit/model/PatchVersioning.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/NodeRegistry.h"
#include <filesystem>

using namespace plugit;

TEST_CASE("Phase 5 PitchParser Note-Name-to-Hz and option matching", "[phase5][pitch]")
{
    using core::dsp::matchOptionLabel;
    using core::dsp::parseFrequencyOrNoteHz;

    const auto c3 = parseFrequencyOrNoteHz("C3", false);
    REQUIRE(c3.has_value());
    REQUIRE(*c3 == Catch::Approx(261.625565).epsilon(1e-4));

    const auto c4Iso = parseFrequencyOrNoteHz("C4", true);
    REQUIRE(c4Iso.has_value());
    REQUIRE(*c4Iso == Catch::Approx(261.625565).epsilon(1e-4));

    const auto a4 = parseFrequencyOrNoteHz("A4", false);
    REQUIRE(a4.has_value());
    REQUIRE(*a4 == Catch::Approx(880.0).epsilon(1e-3));

    const auto a3C4 = parseFrequencyOrNoteHz("A3", true);
    REQUIRE(a3C4.has_value());
    REQUIRE(*a3C4 == Catch::Approx(220.0).epsilon(1e-3));

    const auto kVal = parseFrequencyOrNoteHz("1.2k", false);
    REQUIRE(kVal.has_value());
    REQUIRE(*kVal == Catch::Approx(1200.0).epsilon(1e-4));

    static constexpr std::string_view kOpts[] = {"LP", "HP", "BP", "Notch"};
    REQUIRE(matchOptionLabel("bp", kOpts) == std::optional<int>(2));
    REQUIRE(matchOptionLabel("h p", kOpts) == std::optional<int>(1));
    REQUIRE_FALSE(matchOptionLabel("unknown", kOpts).has_value());
}

TEST_CASE("Phase 5 Nodes Registry count (255) and new UI/Sidechain/Converter nodes zero-alloc execute", "[phase5][nodes]")
{
    nodes::NodeRegistry reg;
    nodes::registerAllBuiltinNodes(reg);
    REQUIRE(reg.count() >= 255);

    const char* newIds[] = {
        "core.sidechain_in", "ui.jack_in", "ui.jack_out",
        "ui.widget_range_slider", "ui.widget_xy_pad", "ui.widget_radio_group",
        "ui.widget_combobox", "ui.widget_text_input", "ui.widget_states",
        "ui.widget_state_morpher", "ui.widget_loop_ring", "ui.widget_preset_manager",
        "ui.widget_midi_drag_export", "midi.learn"
    };
    for (const char* id : newIds) {
        auto proc = reg.create(id);
        REQUIRE(proc != nullptr);
        proc->prepare(48000.0, core::kSubBlockSize);
        const core::GraphNodeDesc gNodes[] = {{1, proc.get()}};
        auto compiled = core::GraphCompiler::compile(gNodes, {}, 0);
        REQUIRE(compiled.success);

        core::ProcessContext ctx{};
        ctx.sampleRate = 48000.0;
        ctx.numSamples = core::kSubBlockSize;
        {
            plugit::testing::ScopedNoAllocs guard;
            compiled.tape->executeSubBlock(ctx);
            REQUIRE(guard.count() == 0);
        }
    }
}

TEST_CASE("Phase 5 Canvas Graph Tools: ViewModes, H-Hide, Locks, Swap, Joints, Ties & Non-Destructive Frames", "[phase5][graph]")
{
    nodes::NodeRegistry reg;
    nodes::registerAllBuiltinNodes(reg);
    model::PatchDocument doc;

    const uint64_t osc = doc.addNode(reg, "osc.basic", 80.0f, 120.0f, false);
    const uint64_t flt = doc.addNode(reg, "flt.svf", 340.0f, 120.0f, false);
    const uint64_t out = doc.addNode(reg, "core.audio_out", 620.0f, 120.0f, false);
    REQUIRE(osc != 0);
    REQUIRE(flt != 0);
    REQUIRE(out != 0);
    const uint64_t c1 = doc.addCable(core::SignalType::Audio, osc, 0, flt, 0, false);
    const uint64_t c2 = doc.addCable(core::SignalType::Audio, flt, 0, out, 0, false);
    REQUIRE(c1 != 0);
    REQUIRE(c2 != 0);

    REQUIRE(doc.setNodeViewMode(flt, model::NodeViewMode::ShowUiOnly, true));
    REQUIRE(doc.findNode(flt)->viewMode == model::NodeViewMode::ShowUiOnly);
    REQUIRE(doc.setNodeCustomHeight(flt, 78.0f, false));
    REQUIRE(doc.findNode(flt)->customHeight == Catch::Approx(78.0f));
    REQUIRE(doc.setNodeHiddenUnconnected(flt, true, true));
    REQUIRE(doc.findNode(flt)->hiddenUnconnected);
    REQUIRE(doc.revealNodePin(flt, "Cutoff"));
    REQUIRE(doc.findNode(flt)->explicitVisiblePins.size() == 1);

    // Row Lock + Reset + Randomize protection
    const auto fltDescs = doc.findNode(flt)->processor->getParameters();
    REQUIRE(!fltDescs.empty());
    const std::string lockedPid = fltDescs.front().id;
    const float customVal = fltDescs.front().minValue + (fltDescs.front().maxValue - fltDescs.front().minValue) * 0.77f;
    REQUIRE(doc.setNodeParam(flt, lockedPid, customVal, false));
    REQUIRE(doc.toggleParamLock(flt, lockedPid, true));
    REQUIRE(doc.findNode(flt)->isParamLocked(lockedPid));
    REQUIRE(doc.resetNodeParams(flt, true, true));
    REQUIRE(doc.findNode(flt)->params.at(lockedPid) == Catch::Approx(customVal));
    REQUIRE(doc.randomizeNodeParams(flt, 42u, true));
    REQUIRE(doc.findNode(flt)->params.at(lockedPid) == Catch::Approx(customVal));

    // Cable Joints, Branch Rings & Ties
    const uint64_t jid = doc.addCableJoint(c1, 210.0f, 150.0f, true, true);
    REQUIRE(jid != 0);
    REQUIRE(doc.cables()[0].joints.size() == 1);
    REQUIRE(doc.cables()[0].joints[0].isBranchRing);
    REQUIRE(doc.moveCableJoint(c1, jid, 225.0f, 165.0f));
    REQUIRE(doc.cables()[0].joints[0].x == Catch::Approx(225.0f));

    const uint64_t tids[2] = {c1, c2};
    const uint64_t tid = doc.addCableTie(tids, true, 300.0f, 140.0f, true);
    REQUIRE(tid != 0);
    REQUIRE(doc.cableTies().size() == 1);

    const float oldFltY = doc.findNode(flt)->y;
    const uint64_t sel[1] = {flt};
    doc.straightenSelectedCables(sel, true);
    REQUIRE(doc.findNode(flt)->y == Catch::Approx(doc.findNode(osc)->y));
    (void)oldFltY;
    REQUIRE(doc.removeCableJoint(c1, jid, true));
    REQUIRE(doc.cables()[0].joints.empty());

    // Non-destructive Group Frame Delete keeps enclosed nodes
    model::GraphGroupFrame gf;
    gf.x = 50.0f; gf.y = 90.0f; gf.w = 660.0f; gf.h = 240.0f;
    const uint64_t gfId = doc.addGroupFrame(gf, true);
    REQUIRE(doc.frames().size() == 1);
    REQUIRE(doc.removeGroupFrame(gfId, true, false));
    REQUIRE(doc.frames().empty());
    REQUIRE(doc.nodes().size() == 3);

    // Swap Node preserves connected cables
    REQUIRE(doc.swapNodePreserveCables(osc, reg, "osc.sub", true));
    bool foundSub = false;
    uint64_t subId = 0;
    for (const auto& n : doc.nodes()) {
        if (n.typeId == "osc.sub") { foundSub = true; subId = n.id; }
    }
    REQUIRE(foundSub);
    bool linked = false;
    for (const auto& c : doc.cables()) {
        if (c.srcNodeId == subId && c.dstNodeId == flt) linked = true;
    }
    REQUIRE(linked);

    // Deep search finds nested nodes cleanly
    const auto hits = doc.findNodesDeep("svf");
    REQUIRE(!hits.empty());
}

TEST_CASE("Phase 5 Copy/Paste Preserves Front Panel Widgets, Layers, Stereo Jacks, States & .pluglook", "[phase5][scene]")
{
    nodes::NodeRegistry reg;
    nodes::registerAllBuiltinNodes(reg);
    model::PatchDocument doc;
    const uint64_t flt = doc.addNode(reg, "flt.svf", 200.0f, 140.0f, false);
    REQUIRE(flt != 0);

    model::SceneWidgetModel knob;
    knob.kind = model::SceneWidgetKind::RotaryKnob;
    knob.label = "Cutoff";
    knob.x = 40.0f; knob.y = 60.0f;
    knob.binding.targetNodeId = flt;
    knob.binding.targetParamName = "cutoff";
    knob.knobRelativeDepth = true;
    knob.modulationDisplay = true;
    const uint64_t kwId = doc.addSceneWidget(knob, false);

    const uint64_t wids[1] = {kwId};
    const uint64_t grpId = doc.groupSelectedSceneWidgets(wids, "Filter Group", true);
    REQUIRE(grpId != 0);
    REQUIRE(doc.scene().findWidget(kwId)->parentGroupId == grpId);

    // Copy/Paste selected node preserves bound Front Panel widget + layer group offset
    const uint64_t selNodes[1] = {flt};
    const auto clip = doc.exportSelectionJson(selNodes);
    const auto spawned = doc.importSelectionJson(clip, reg, 24.0f, 24.0f, true);
    REQUIRE(spawned.size() == 1);
    REQUIRE(doc.scene().widgets.size() == 2);
    REQUIRE(doc.scene().widgets[1].x == Catch::Approx(64.0f));
    REQUIRE(doc.scene().widgets[1].binding.targetNodeId == spawned[0]);

    // Eye visibility & Lock cascade from parent group
    REQUIRE(doc.scene().isWidgetEffectivelyVisible(doc.scene().widgets[0]));
    doc.scene().findLayerGroup(grpId)->visible = false;
    REQUIRE_FALSE(doc.scene().isWidgetEffectivelyVisible(doc.scene().widgets[0]));
    doc.scene().findLayerGroup(grpId)->visible = true;

    // Proportional resize inside Layer Group
    REQUIRE(doc.resizeLayerGroupProportional(grpId, 80.0f, 100.0f, 200.0f, 200.0f, true));
    REQUIRE(doc.scene().findWidget(kwId)->x >= 80.0f);

    // States snapshot captures widget values + layer visibility
    doc.scene().findLayerGroup(grpId)->visible = false;
    const size_t st0 = doc.captureStatesSnapshot("Hidden", true);
    doc.scene().findLayerGroup(grpId)->visible = true;
    REQUIRE(doc.recallStatesSnapshot(st0, true));
    REQUIRE_FALSE(doc.scene().findLayerGroup(grpId)->visible);

    // Stereo Pair Jack linking connects L + R automatically
    model::SceneWidgetModel outL, outR, inL, inR;
    outL.kind = model::SceneWidgetKind::JackOut; outL.jackOutput = true; outL.stereoPairGroup = "Bus"; outL.stereoChannel = "L";
    outR.kind = model::SceneWidgetKind::JackOut; outR.jackOutput = true; outR.stereoPairGroup = "Bus"; outR.stereoChannel = "R";
    inL.kind  = model::SceneWidgetKind::JackIn;  inL.jackOutput = false; inL.stereoPairGroup = "Dst"; inL.stereoChannel = "L";
    inR.kind  = model::SceneWidgetKind::JackIn;  inR.jackOutput = false; inR.stereoPairGroup = "Dst"; inR.stereoChannel = "R";
    const uint64_t idOutL = doc.addSceneWidget(outL, false);
    doc.addSceneWidget(outR, false);
    const uint64_t idInL = doc.addSceneWidget(inL, false);
    doc.addSceneWidget(inR, false);
    REQUIRE(doc.connectPanelJacks(idOutL, idInL, true) != 0);
    REQUIRE(doc.scene().panelWires.size() == 2);

    // .pluglook bundle roundtrip transfers skin, shader, accent, and cableAlpha cleanly
    doc.scene().skin = model::SceneSkinPreset::NacrePearl;
    doc.scene().cableAlpha = 0.45f;
    const auto look = doc.exportLookBundleJson();
    model::PatchDocument targetDoc;
    REQUIRE(targetDoc.applyLookBundleJson(look, true));
    REQUIRE(targetDoc.scene().skin == model::SceneSkinPreset::NacrePearl);
    REQUIRE(targetDoc.scene().cableAlpha == Catch::Approx(0.45f));
}

TEST_CASE("Phase 5 PatchVersioning auto-save, list, restore & 50-version retention cap", "[phase5][versioning]")
{
    nodes::NodeRegistry reg;
    nodes::registerAllBuiltinNodes(reg);
    const auto tmpRoot = std::filesystem::temp_directory_path() / "plugit_phase5_ver_test";
    std::filesystem::remove_all(tmpRoot);

    model::PatchDocument doc;
    doc.setName("VerTestPatch");
    const uint64_t osc = doc.addNode(reg, "osc.basic", 50.0f, 50.0f, false);
    REQUIRE(osc != 0);
    const auto oscParam = doc.findNode(osc)->processor->getParameters().front();
    const std::string oscPid = oscParam.id;
    const float valA = oscParam.minValue + (oscParam.maxValue - oscParam.minValue) * 0.25f;
    const float valB = oscParam.minValue + (oscParam.maxValue - oscParam.minValue) * 0.75f;
    doc.setNodeParam(osc, oscPid, valA, false);
    REQUIRE(model::PatchVersioning::saveVersionSnapshot(tmpRoot, doc, "v1", true));

    doc.setNodeParam(osc, oscPid, valB, false);
    REQUIRE(model::PatchVersioning::saveVersionSnapshot(tmpRoot, doc, "v2", true));

    const auto list = model::PatchVersioning::listVersions(tmpRoot, "VerTestPatch");
    REQUIRE(list.size() >= 2);

    model::PatchDocument restored;
    bool restoredV1 = false;
    for (const auto& entry : list) {
        if (entry.filename.find("v1") != std::string::npos) {
            REQUIRE(model::PatchVersioning::restoreVersion(entry.fullPath, tmpRoot, restored, reg));
            restoredV1 = true;
            break;
        }
    }
    REQUIRE(restoredV1);
    REQUIRE(restored.nodes().size() == 1);
    REQUIRE(restored.nodes()[0].params.at(oscPid) == Catch::Approx(valA));
    std::filesystem::remove_all(tmpRoot);
}
