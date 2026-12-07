#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include "AllocGuard.h"
#include "plugit/core/GraphCompiler.h"
#include "plugit/core/NodeProcessor.h"
#include "plugit/model/PatchDocument.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/NodeRegistry.h"
#include <array>
#include <cmath>
#include <filesystem>

using namespace plugit;

TEST_CASE("Phase 5.18 Bypass CV/Generator Silence Exceptions vs Filter Audio Passthrough", "[phase5][remediation][bypass]")
{
    nodes::NodeRegistry reg;
    nodes::registerAllBuiltinNodes(reg);

    // 1. Bypassed osc.basic and mod.lfo MUST emit exact 0.0f silence (not garbage or running signal)
    {
        auto osc = reg.create("osc.basic");
        auto lfo = reg.create("mod.lfo");
        auto out = reg.create("core.audio_out");
        osc->prepare(48000.0, core::kSubBlockSize);
        lfo->prepare(48000.0, core::kSubBlockSize);
        out->prepare(48000.0, core::kSubBlockSize);

        const core::GraphNodeDesc gNodes[] = {
            {1, osc.get(), true}, // bypassed generator
            {2, lfo.get(), true}, // bypassed CV modulator
            {3, out.get(), false},
        };
        const core::GraphCableDesc gCables[] = {
            {1, 0, 3, 0},
            {1, 0, 3, 1},
        };
        auto comp = core::GraphCompiler::compile(gNodes, gCables, 3);
        REQUIRE(comp.success);
        REQUIRE(comp.tape != nullptr);
        REQUIRE(comp.tape->steps.size() >= 2);
        REQUIRE(comp.tape->steps[0].bypassSilencesCv);

        std::array<float, core::kSubBlockSize> outL{}, outR{};
        outL.fill(0.5f);
        outR.fill(0.5f);
        core::ProcessContext ctx{};
        ctx.sampleRate = 48000.0;
        ctx.numSamples = core::kSubBlockSize;
        ctx.hostAudioOutLeft = outL.data();
        ctx.hostAudioOutRight = outR.data();
        {
            plugit::testing::ScopedNoAllocs guard;
            comp.tape->executeSubBlock(ctx);
            REQUIRE(guard.count() == 0);
        }
        for (float v : outL) REQUIRE(v == 0.0f);
        for (float v : outR) REQUIRE(v == 0.0f);
    }

    // 2. Bypassed flt.svf MUST pass its audio input through cleanly
    {
        auto inN = reg.create("core.audio_in");
        auto flt = reg.create("flt.svf");
        auto out = reg.create("core.audio_out");
        inN->prepare(48000.0, core::kSubBlockSize);
        flt->prepare(48000.0, core::kSubBlockSize);
        out->prepare(48000.0, core::kSubBlockSize);
        out->setParameter(0, 1.0f);
        out->reset();

        const core::GraphNodeDesc gNodes[] = {
            {1, inN.get(), false},
            {2, flt.get(), true}, // bypassed filter -> passthrough!
            {3, out.get(), false},
        };
        const core::GraphCableDesc gCables[] = {
            {1, 0, 2, 0},
            {2, 0, 3, 0},
            {2, 0, 3, 1},
        };
        auto comp = core::GraphCompiler::compile(gNodes, gCables, 3);
        REQUIRE(comp.success);

        std::array<float, core::kSubBlockSize> inBuf{}, outL{}, outR{};
        inBuf.fill(0.42f);
        core::ProcessContext ctx{};
        ctx.sampleRate = 48000.0;
        ctx.numSamples = core::kSubBlockSize;
        ctx.hostAudioInLeft = inBuf.data();
        ctx.hostAudioInRight = inBuf.data();
        ctx.hostAudioOutLeft = outL.data();
        ctx.hostAudioOutRight = outR.data();
        {
            plugit::testing::ScopedNoAllocs guard;
            comp.tape->executeSubBlock(ctx);
            REQUIRE(guard.count() == 0);
        }
        REQUIRE(outL.back() == Catch::Approx(0.42f).margin(0.02f));
    }
}

TEST_CASE("Phase 5.7 Converter Nodes (conv.cv_to_data, conv.cv_to_event, conv.data_to_cv) zero-alloc execution", "[phase5][remediation][converters]")
{
    nodes::NodeRegistry reg;
    nodes::registerAllBuiltinNodes(reg);

    const char* convIds[] = {"conv.cv_to_data", "conv.cv_to_event", "conv.data_to_cv"};
    for (const char* id : convIds) {
        auto p = reg.create(id);
        REQUIRE(p != nullptr);
        p->prepare(48000.0, core::kSubBlockSize);
        const core::GraphNodeDesc gNodes[] = {{1, p.get()}};
        auto comp = core::GraphCompiler::compile(gNodes, {}, 0);
        REQUIRE(comp.success);
        core::ProcessContext ctx{};
        ctx.sampleRate = 48000.0;
        ctx.numSamples = core::kSubBlockSize;
        {
            plugit::testing::ScopedNoAllocs guard;
            comp.tape->executeSubBlock(ctx);
            REQUIRE(guard.count() == 0);
        }
    }
}

TEST_CASE("Phase 5.13 Data -> Choice Label Resolution on SVF & Basic Osc", "[phase5][remediation][choice]")
{
    REQUIRE(core::resolveChoiceOptionIndex("LP|BP|HP|Notch", "lp") == 0);
    REQUIRE(core::resolveChoiceOptionIndex("LP|BP|HP|Notch", "BP") == 1);
    REQUIRE(core::resolveChoiceOptionIndex("LP|BP|HP|Notch", "Notch") == 3);
    REQUIRE(core::resolveChoiceOptionIndex("LP|BP|HP|Notch", "invalid") == -1);

    nodes::NodeRegistry reg;
    nodes::registerAllBuiltinNodes(reg);
    auto flt = reg.create("flt.svf");
    REQUIRE(flt != nullptr);
    const auto params = flt->getParameters();
    REQUIRE(!params.empty());
    REQUIRE(std::string_view(params[0].choiceLabels) == "LP|BP|HP|Notch");
}

TEST_CASE("Phase 5.5 Stereo Pair Auto-Splice on Reverb Effect", "[phase5][remediation][splice]")
{
    nodes::NodeRegistry reg;
    nodes::registerAllBuiltinNodes(reg);
    model::PatchDocument doc;

    const uint64_t inN = doc.addNode(reg, "core.audio_in", 0.0f, 0.0f, false);
    const uint64_t outN = doc.addNode(reg, "core.audio_out", 400.0f, 0.0f, false);
    const uint64_t revN = doc.addNode(reg, "fx.reverb", 200.0f, 0.0f, false);

    const uint64_t cL = doc.addCable(core::SignalType::Audio, inN, 0, outN, 0, false);
    const uint64_t cR = doc.addCable(core::SignalType::Audio, inN, 1, outN, 1, false);
    REQUIRE(cL != 0);
    REQUIRE(cR != 0);
    REQUIRE(doc.cables().size() == 2);

    // Splicing stereo fx.reverb onto cL MUST auto-splice BOTH L and R pair cleanly -> 4 cables!
    REQUIRE(doc.spliceNodeOnCable(cL, revN, true));
    REQUIRE(doc.cables().size() == 4);
    int toRev = 0, fromRev = 0;
    for (const auto& c : doc.cables()) {
        if (c.dstNodeId == revN) ++toRev;
        if (c.srcNodeId == revN) ++fromRev;
    }
    REQUIRE(toRev == 2);
    REQUIRE(fromRev == 2);
}

TEST_CASE("Phase 5.30 Bidirectional Front Panel Jack <-> Graph Sync, Stereo Pair & Normalled CV", "[phase5][remediation][jacks]")
{
    nodes::NodeRegistry reg;
    nodes::registerAllBuiltinNodes(reg);
    model::PatchDocument doc;

    const uint64_t jOutL = doc.addNode(reg, "ui.jack_out", 40.0f, 40.0f, false);
    const uint64_t jOutR = doc.addNode(reg, "ui.jack_out", 40.0f, 120.0f, false);
    const uint64_t jInL = doc.addNode(reg, "ui.jack_in", 240.0f, 40.0f, false);
    const uint64_t jInR = doc.addNode(reg, "ui.jack_in", 240.0f, 120.0f, false);

    auto makeJackWidget = [&](model::SceneWidgetKind kind, uint64_t nid, const char* grp, const char* ch) {
        model::SceneWidgetModel w;
        w.kind = kind;
        w.label = std::string(grp) + ch;
        w.binding.targetNodeId = nid;
        w.stereoPairGroup = grp;
        w.stereoChannel = ch;
        w.jackOutput = (kind == model::SceneWidgetKind::JackOut);
        return doc.addSceneWidget(std::move(w), false);
    };
    const uint64_t wOutL = makeJackWidget(model::SceneWidgetKind::JackOut, jOutL, "Main", "L");
    const uint64_t wOutR = makeJackWidget(model::SceneWidgetKind::JackOut, jOutR, "Main", "R");
    const uint64_t wInL  = makeJackWidget(model::SceneWidgetKind::JackIn, jInL, "Dest", "L");
    const uint64_t wInR  = makeJackWidget(model::SceneWidgetKind::JackIn, jInR, "Dest", "R");

    // Connecting wOutL -> wInL MUST auto-link Stereo Pair wOutR -> wInR AND materialize DSP graph cables!
    const uint64_t wireId = doc.connectPanelJacks(wOutL, wInL, true);
    REQUIRE(wireId != 0);
    REQUIRE(doc.scene().panelWires.size() == 2);
    REQUIRE(doc.cables().size() == 2);
    REQUIRE(doc.findNode(jInL)->params.at("connectedState") == Catch::Approx(1.0f));
    REQUIRE(doc.findNode(jInR)->params.at("connectedState") == Catch::Approx(1.0f));

    // Disconnect restores Normalled CV fallback (connectedState == 0) and removes graph cable
    REQUIRE(doc.disconnectPanelWire(wireId, true));
    REQUIRE(doc.scene().panelWires.size() == 1);
    REQUIRE(doc.cables().size() == 1);
    REQUIRE(doc.findNode(jInL)->params.at("connectedState") == Catch::Approx(0.0f));

    // Direct DSP graph cable feeding jInL is detected by isPanelJackFedByGraph()
    const uint64_t lfo = doc.addNode(reg, "mod.lfo", 0.0f, 0.0f, false);
    REQUIRE(doc.addCable(core::SignalType::CV, lfo, 0, jInL, 0, false) != 0);
    REQUIRE(doc.isPanelJackFedByGraph(wInL));
}

TEST_CASE("Phase 5.27/5.29/5.38 Layers Ungroup/Reparent/Z-Order, Undo Timeline & Scene v2 Serialization", "[phase5][remediation][layers]")
{
    nodes::NodeRegistry reg;
    nodes::registerAllBuiltinNodes(reg);
    model::PatchDocument doc;

    model::SceneWidgetModel w1, w2;
    w1.kind = model::SceneWidgetKind::RotaryKnob; w1.label = "Cutoff"; w1.tabOrder = 2;
    w2.kind = model::SceneWidgetKind::ToggleButton; w2.label = "Bypass"; w2.tabOrder = 1;
    const uint64_t id1 = doc.addSceneWidget(std::move(w1), true);
    const uint64_t id2 = doc.addSceneWidget(std::move(w2), true);

    const uint64_t ids[] = {id1, id2};
    const uint64_t gid = doc.groupSelectedSceneWidgets(ids, "Synth Controls", true);
    REQUIRE(gid != 0);
    REQUIRE(doc.scene().findWidget(id1)->parentGroupId == gid);

    REQUIRE(doc.bringSceneWidgetToFront(id1, true));
    REQUIRE(doc.scene().widgets.back().id == id1);
    REQUIRE(doc.sendSceneWidgetToBack(id1, true));
    REQUIRE(doc.scene().widgets.front().id == id1);

    REQUIRE(doc.reparentSceneWidget(id1, 0, true));
    REQUIRE(doc.scene().findWidget(id1)->parentGroupId == 0);
    REQUIRE(doc.ungroupLayerGroup(gid, true));
    REQUIRE(doc.scene().layerGroups.empty());
    REQUIRE(doc.scene().findWidget(id2)->parentGroupId == 0);

    // Undo / Redo timeline jump
    const auto undoDescs = doc.undoDescriptions();
    REQUIRE(undoDescs.size() >= 3);
    REQUIRE(doc.undoTo(1, reg));
    const auto redoDescs = doc.redoDescriptions();
    REQUIRE(!redoDescs.empty());
    REQUIRE(doc.redoTo(0, reg));

    // Scene v2 new fields roundtrip
    doc.scene().backgroundImagePath = "C:/skins/panel.png";
    doc.scene().backgroundImageMode = 2;
    doc.scene().tooltipBgColor = 0xff112233u;
    doc.scene().tooltipTextColor = 0xffddeeffu;
    const auto j = doc.toJson();
    model::PatchDocument loaded;
    REQUIRE(loaded.fromJson(j, reg));
    REQUIRE(loaded.scene().backgroundImagePath == "C:/skins/panel.png");
    REQUIRE(loaded.scene().backgroundImageMode == 2);
    REQUIRE(loaded.scene().tooltipBgColor == 0xff112233u);
    REQUIRE(loaded.scene().tooltipTextColor == 0xffddeeffu);
}

TEST_CASE("Phase 5.39/5.40 4-Stereo Sidechain In Node & Authored Help Patches", "[phase5][remediation][sidechain]")
{
    nodes::NodeRegistry reg;
    nodes::registerAllBuiltinNodes(reg);

    auto sc = reg.create("core.sidechain_in");
    REQUIRE(sc != nullptr);
    REQUIRE(sc->getPorts().size() == 8); // sc1L/R .. sc4L/R
    sc->prepare(48000.0, core::kSubBlockSize);

    const core::GraphNodeDesc gNodes[] = {{1, sc.get()}};
    auto comp = core::GraphCompiler::compile(gNodes, {}, 0);
    REQUIRE(comp.success);

    std::array<float, core::kSubBlockSize> bus4L{}, bus4R{};
    bus4L.fill(0.33f);
    bus4R.fill(-0.27f);
    core::ProcessContext ctx{};
    ctx.sampleRate = 48000.0;
    ctx.numSamples = core::kSubBlockSize;
    ctx.hostSidechainInLeft[3] = bus4L.data();
    ctx.hostSidechainInRight[3] = bus4R.data();
    {
        plugit::testing::ScopedNoAllocs guard;
        comp.tape->executeSubBlock(ctx);
        REQUIRE(guard.count() == 0);
    }

    // Verify authored assets/help/*.plugit load and compile cleanly when run from repo root
    const std::filesystem::path helpDir = std::filesystem::current_path() / "assets" / "help";
    if (std::filesystem::is_directory(helpDir)) {
        int loadedCount = 0;
        for (const auto& entry : std::filesystem::directory_iterator(helpDir)) {
            if (entry.path().extension() == ".plugit") {
                model::PatchDocument hp;
                REQUIRE(hp.loadFromFile(entry.path().string(), reg));
                auto hcomp = hp.compile(48000.0, core::kSubBlockSize, reg);
                REQUIRE(hcomp.success);
                ++loadedCount;
            }
        }
        REQUIRE(loadedCount >= 4);
    }
}
