#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include <juce_events/juce_events.h>
#include <juce_graphics/juce_graphics.h>
#include "AllocGuard.h"
#include "plugit/core/BusBank.h"
#include "plugit/core/GraphCompiler.h"
#include "plugit/core/datit/DatitCompiler.h"
#include "plugit/core/datit/DatitCppTranspiler.h"
#include "plugit/core/datit/DatitVm.h"
#include "plugit/editor/LearnTutorialsCatalog.h"
#include "plugit/mcp/McpServer.h"
#include "plugit/model/LabEngine.h"
#include "plugit/model/PatchDocument.h"
#include "plugit/model/PatchVersioning.h"
#include "plugit/nodes/ContainerNodes6B.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/DatitVmNode.h"
#include "plugit/runtime/HardwareSkinRenderer.h"
#include "plugit/runtime/RackCanvasRuntime.h"
#include <algorithm>
#include <array>
#include <filesystem>
#include <vector>

using namespace plugit::core;
using namespace plugit::core::datit;
using namespace plugit::editor;
using namespace plugit::mcp;
using namespace plugit::model;
using namespace plugit::nodes;
using namespace plugit::runtime;

TEST_CASE("Pre-6E Hardening: SubgraphContainerNode dynamic ports + zero RT allocs", "[pre6e][phase6b]")
{
    SubgraphContainerNode sub;
    std::vector<PortDescriptor> ports = {
        {nullptr, SignalType::Audio, false},
        {nullptr, SignalType::Audio, true},
    };
    std::vector<std::string> names = {"dynInL", "dynOutL"};
    sub.setDynamicPorts(ports, names);
    REQUIRE(sub.getPorts().size() == 2);
    REQUIRE(std::string_view(sub.getPorts()[0].name) == "dynInL");

    NodeRegistry reg;
    registerAllBuiltinNodes(reg);
    PatchDocument inner;
    const uint64_t sIn = inner.addNode(reg, "sub.in_audio", 40.0f, 40.0f, false);
    const uint64_t sOut = inner.addNode(reg, "sub.out_audio", 240.0f, 40.0f, false);
    REQUIRE(sIn != 0);
    REQUIRE(sOut != 0);
    inner.addCable(SignalType::Audio, sIn, 0, sOut, 0, false);

    auto comp = inner.compile(48000.0, kSubBlockSize, reg);
    REQUIRE(comp.success);
    REQUIRE(comp.tape != nullptr);
    auto snap = std::make_unique<MacroSnapshot6B>();
    snap->tape = std::move(comp.tape);
    sub.prepare(48000.0, kSubBlockSize);
    (void)sub.swapSnapshot(std::move(snap));

    std::array<float, kSubBlockSize> inBuf{};
    std::array<float, kSubBlockSize> outBuf{};
    inBuf.fill(0.5f);

    PortView inView{};
    inView.type = SignalType::Audio;
    inView.audioOrCv = inBuf;
    PortView outView{};
    outView.type = SignalType::Audio;
    outView.audioOrCv = outBuf;

    ProcessContext ctx{};
    ctx.sampleRate = 48000.0;
    ctx.numSamples = kSubBlockSize;

    {
        plugit::testing::ScopedNoAllocs guard;
        sub.processSubBlock(ctx, {&inView, 1}, {&outView, 1});
        REQUIRE(guard.count() == 0);
    }
    REQUIRE(outBuf[kSubBlockSize - 1] == Catch::Approx(0.5f).margin(0.05f));

    sub.clearDynamicPorts();
    REQUIRE(sub.getPorts().size() == 7);
}

TEST_CASE("Pre-6E Hardening: Datit SR-scaled buffers, feed safety, explicit latency override & live state", "[pre6e][datit_v2]")
{
    const std::string srSrc =
        "@name \"SrBuf\";\n"
        "in x: audio;\n"
        "out y: audio;\n"
        "delay dl[SR * 0.01];\n"
        "sample { dl.write(x); y = dl.read(4.0); }\n";
    auto srComp = DatitCompiler::compile(srSrc);
    INFO(srComp.diagnostics.format(srSrc));
    REQUIRE(srComp.success);
    REQUIRE(srComp.bytecode != nullptr);
    REQUIRE(srComp.bytecode->buffers.size() == 1);
    REQUIRE(srComp.bytecode->buffers[0].scalesWithSampleRate);
    REQUIRE(srComp.bytecode->buffers[0].capacity == 480);

    DatitVmInstance vm;
    vm.prepare(srComp.bytecode, 48000.0, kSubBlockSize);
    std::array<float, kSubBlockSize> sIn{}, sOut{};
    sIn[0] = 1.0f;
    std::array<std::span<const float>, 1> sIns = {sIn};
    std::array<std::span<float>, 1> sOuts = {sOut};
    vm.setSampleRate(96000.0);
    vm.executeSubBlock(sIns, sOuts, kSubBlockSize);

    // feed block cannot mutate top-level history scalars (only locals or shared data)
    const std::string badFeedSrc =
        "@name \"BadFeed\";\n"
        "in x: audio; out y: audio;\n"
        "history h: float = 0.0;\n"
        "feed bg { h = 1.0; }\n"
        "sample { y = x; }\n";
    auto badFeed = DatitCompiler::compile(badFeedSrc);
    REQUIRE_FALSE(badFeed.success);

    const std::string goodFeedSrc =
        "@name \"GoodFeed\";\n"
        "in x: audio; out y: audio;\n"
        "shared data g(4);\n"
        "feed bg { g.write(0, 1.0); }\n"
        "sample { y = x + g.read(0); }\n";
    auto goodFeed = DatitCompiler::compile(goodFeedSrc);
    INFO(goodFeed.diagnostics.format(goodFeedSrc));
    REQUIRE(goodFeed.success);

    // latency explicitly overrides spectral PDC instead of adding onto it
    const std::string latSrc =
        "@name \"LatOverride\";\n"
        "in x: audio; out y: audio;\n"
        "latency 128;\n"
        "spectral sp(256, 4) {\n"
        "    mag = mag;\n"
        "    phase = phase;\n"
        "}\n"
        "sample {\n"
        "    y = sp(x);\n"
        "}\n";
    auto latComp = DatitCompiler::compile(latSrc);
    INFO(latComp.diagnostics.format(latSrc));
    REQUIRE(latComp.success);
    REQUIRE(latComp.bytecode != nullptr);
    REQUIRE(latComp.bytecode->hasExplicitLatency);
    DatitVmInstance vmLat;
    vmLat.prepare(latComp.bytecode, 48000.0, kSubBlockSize);
    REQUIRE(vmLat.getLatencySamples() == 128);

    // 2x transpiler emits HalfbandStage oversampling class cleanly
    const std::string osSrc =
        "@name \"Os2x\";\n"
        "@oversample 2;\n"
        "in x: audio; out y: audio;\n"
        "sample { y = tanh(x * 2.0); }\n";
    auto txRes = DatitCppTranspiler::transpileSource(osSrc);
    REQUIRE(txRes.success);
    REQUIRE(txRes.cppCode.find("HalfbandStage") != std::string::npos);

    // DatitVmNode preserves matching parameter + compatible scalar state across hot-reload
    DatitVmNode node;
    const std::string progA =
        "@name \"StateA\";\n"
        "in inL: audio; in inR: audio; in cv1: cv; in cv2: cv;\n"
        "out outL: audio; out outR: audio;\n"
        "param gain(min=0.0, max=2.0, default=1.0);\n"
        "history acc: float = 0.0;\n"
        "sample { acc = 0.75; outL = inL * gain; outR = inR * gain; }\n";
    REQUIRE(node.setProgramSource(progA));
    node.prepare(48000.0, kSubBlockSize);
    node.setParameter(0, 1.35f);
    std::array<float, kSubBlockSize> bufL{}, bufR{}, c1{}, c2{}, outL{}, outR{};
    bufL.fill(0.25f);
    bufR.fill(0.25f);
    PortView ins[4] = {
        {SignalType::Audio, bufL}, {SignalType::Audio, bufR},
        {SignalType::CV, c1}, {SignalType::CV, c2}
    };
    PortView outs[2] = {
        {SignalType::Audio, outL}, {SignalType::Audio, outR}
    };
    ProcessContext ctx{};
    ctx.sampleRate = 48000.0;
    ctx.numSamples = kSubBlockSize;
    node.processSubBlock(ctx, ins, outs);

    const std::string progB =
        "@name \"StateB\";\n"
        "in inL: audio; in inR: audio; in cv1: cv; in cv2: cv;\n"
        "out outL: audio; out outR: audio;\n"
        "param gain(min=0.0, max=2.0, default=1.0);\n"
        "history acc: float = 0.0;\n"
        "sample { acc = acc; outL = acc * 0.5 + inL * gain * 0.1; outR = outL; }\n";
    REQUIRE(node.setProgramSource(progB));
    for (int blk = 0; blk < 8; ++blk)
        node.processSubBlock(ctx, ins, outs);
    REQUIRE(outL[kSubBlockSize - 1] == Catch::Approx(0.425f).margin(0.01f));
}

TEST_CASE("Pre-6E Hardening: Lab generateFrontPanel, MCP 15th tool, States DSP sync, Skin knobsColor, Rack & Versioning", "[pre6e][phase6c][phase6d][versioning]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    // 1. Lab generateFrontPanel toggle & WestCoast source
    LabRecipe rec;
    rec.mode = LabMode::Instrument;
    rec.source = LabSourceType::WestCoast;
    rec.voices = LabVoicesChoice::V8;
    rec.generateFrontPanel = false;
    PatchDocument docNoPanel;
    const auto resNoPanel = LabGenerator::generate(docNoPanel, nullptr, 0, rec, reg, false);
    REQUIRE(resNoPanel.success);
    REQUIRE(docNoPanel.scene().widgets.empty());

    rec.generateFrontPanel = true;
    PatchDocument docWithPanel;
    const auto resWithPanel = LabGenerator::generate(docWithPanel, nullptr, 0, rec, reg, false);
    REQUIRE(resWithPanel.success);
    REQUIRE_FALSE(docWithPanel.scene().widgets.empty());

    // 2. MCP 15th tool plugit_write_patch_json
    const auto tmpMcp = std::filesystem::temp_directory_path() / "plugit_pre6e_mcp";
    std::error_code ec;
    std::filesystem::remove_all(tmpMcp, ec);
    McpServerSession mcp(tmpMcp);
    const auto toolsResp = mcp.handleJsonRpc({{"jsonrpc", "2.0"}, {"id", 1}, {"method", "tools/list"}});
    REQUIRE(toolsResp["result"]["tools"].size() == 15);
    const auto wrResp = mcp.handleJsonRpc({
        {"jsonrpc", "2.0"}, {"id", 2}, {"method", "tools/call"},
        {"params", {
            {"name", "plugit_write_patch_json"},
            {"arguments", {
                {"name", "pre6e_written"},
                {"autoRepair", false},
                {"patchJson", docWithPanel.toJson()}
            }}
        }}
    });
    REQUIRE_FALSE(wrResp["result"].value("isError", false));
    std::filesystem::remove_all(tmpMcp, ec);

    // 3. recallStatesSnapshot syncs DSP cables cleanly
    PatchDocument doc;
    const uint64_t oscId = doc.addNode(reg, "osc.basic", 100.0f, 100.0f, false);
    const uint64_t outId = doc.addNode(reg, "core.audio_out", 300.0f, 100.0f, false);
    SceneWidgetModel jOut;
    jOut.kind = SceneWidgetKind::JackOut;
    jOut.jackSignalType = 0;
    jOut.jackOutput = true;
    jOut.scopeNodeId = oscId;
    const uint64_t jOutId = doc.addSceneWidget(std::move(jOut), false);

    SceneWidgetModel jIn;
    jIn.kind = SceneWidgetKind::JackIn;
    jIn.jackSignalType = 0;
    jIn.jackOutput = false;
    jIn.scopeNodeId = outId;
    const uint64_t jInId = doc.addSceneWidget(std::move(jIn), false);

    REQUIRE(doc.connectPanelJacks(jOutId, jInId, false) != 0);
    REQUIRE(doc.cables().size() == 1);
    doc.captureStatesSnapshot("Wired", false);

    REQUIRE(doc.disconnectPanelJacksByDst(jInId, false));
    REQUIRE(doc.cables().empty());
    doc.captureStatesSnapshot("Unwired", false);

    REQUIRE(doc.recallStatesSnapshot(0, false));
    REQUIRE(doc.scene().panelWires.size() == 1);
    REQUIRE(doc.cables().size() == 1);

    // 4. HardwareSkinRenderer honors scene.knobsColor
    std::unique_ptr<juce::ScopedJuceInitialiser_GUI> guiInit;
    if (juce::MessageManager::getInstanceWithoutCreating() == nullptr)
        guiInit = std::make_unique<juce::ScopedJuceInitialiser_GUI>();

    SceneModel scA;
    scA.lookMode = "hardware";
    scA.singleAccentOnly = false;
    scA.knobsColor = 0xffef4444u;
    SceneModel scB = scA;
    scB.knobsColor = 0xff22c55eu;

    juce::Image imgA(juce::Image::ARGB, 96, 112, true);
    juce::Image imgB(juce::Image::ARGB, 96, 112, true);
    {
        juce::Graphics gA(imgA);
        HardwareSkinRenderer::paintSkinnedKnob(gA, {0, 0, 96, 112}, SceneSkinPreset::ObsidianCyan,
                                               juce::Colour(0xff38bdf8u), juce::Colour(0xff12151cu),
                                               juce::Colours::white, "CUTOFF", "1000 Hz", 0.5f, &scA);
        juce::Graphics gB(imgB);
        HardwareSkinRenderer::paintSkinnedKnob(gB, {0, 0, 96, 112}, SceneSkinPreset::ObsidianCyan,
                                               juce::Colour(0xff38bdf8u), juce::Colour(0xff12151cu),
                                               juce::Colours::white, "CUTOFF", "1000 Hz", 0.5f, &scB);
    }
    int diffPixels = 0;
    for (int y = 0; y < 112; ++y)
        for (int x = 0; x < 96; ++x)
            if (imgA.getPixelAt(x, y) != imgB.getPixelAt(x, y)) ++diffPixels;
    REQUIRE(diffPixels > 10);

    // 5. RackCanvas multi-knob distinct hits + stale cable pruning
    RackCanvasState rack;
    rack.zoom = 1.0f;
    const uint64_t m1 = RackCanvasRuntime::instantiateModule("osc.basic", 0, 0, rack);
    const uint64_t m2 = RackCanvasRuntime::instantiateModule("mod.adsr", 0, 12, rack);
    const uint64_t rcId = rack.addCable(m1, "out", m2, "gateCv", 1);
    REQUIRE(rcId != 0);

    PatchDocument rackDoc;
    RackCanvasRuntime::syncRackToPatchGraph(rack, rackDoc, reg);
    REQUIRE(rackDoc.cables().size() == 1);

    const auto* adsrMod = rack.findModule(m2);
    REQUIRE(adsrMod != nullptr);
    const auto adsrRect = RackCanvasRuntime::moduleScreenBounds({0, 0, 800, 300}, rack, *adsrMod);
    std::vector<std::string> hitKeys;
    for (int px = 12; px < static_cast<int>(adsrRect.getWidth()) - 10; px += 8) {
        const auto hit = RackCanvasRuntime::hitTest(
            {0, 0, 800, 300}, rack, {adsrRect.getX() + static_cast<float>(px), adsrRect.getY() + adsrRect.getHeight() * 0.40f});
        if (hit.kind == RackHitResult::Kind::ModuleKnob && std::find(hitKeys.begin(), hitKeys.end(), hit.paramKey) == hitKeys.end())
            hitKeys.push_back(hit.paramKey);
    }
    REQUIRE(hitKeys.size() >= 2);

    rack.removeCable(rcId);
    RackCanvasRuntime::syncRackToPatchGraph(rack, rackDoc, reg);
    REQUIRE(rackDoc.cables().empty());

    // 6. PatchVersioning rapid same-second snapshots don't collide
    const auto verRoot = std::filesystem::temp_directory_path() / "plugit_pre6e_ver";
    std::filesystem::remove_all(verRoot, ec);
    REQUIRE(PatchVersioning::saveVersionSnapshot(verRoot, doc, "snap", false));
    REQUIRE(PatchVersioning::saveVersionSnapshot(verRoot, doc, "snap", false));
    REQUIRE(PatchVersioning::saveVersionSnapshot(verRoot, doc, "snap", false));
    REQUIRE(PatchVersioning::listVersions(verRoot, doc.name()).size() == 3);
    std::filesystem::remove_all(verRoot, ec);

    // 7. Learn lessons with Poly/Parallel modules populate non-empty internal subgraphs
    bool checkedPoly = false, checkedPar = false;
    for (const auto& l : LearnTutorialsCatalog::allLessons()) {
        if (l.usePolyModule && !checkedPoly) {
            PatchDocument ld;
            REQUIRE(LearnTutorialsCatalog::buildLessonPatch(l, ld, reg));
            for (const auto& n : ld.nodes()) {
                if (n.typeId == "mod.poly_module" && n.subgraph) {
                    REQUIRE(n.subgraph->nodes().size() >= 4);
                    checkedPoly = true;
                }
            }
        }
        if (l.useParallelModule && !checkedPar) {
            PatchDocument ld;
            REQUIRE(LearnTutorialsCatalog::buildLessonPatch(l, ld, reg));
            for (const auto& n : ld.nodes()) {
                if (n.typeId == "mod.parallel_module" && n.subgraph) {
                    REQUIRE(n.subgraph->nodes().size() >= 3);
                    checkedPar = true;
                }
            }
        }
    }
    REQUIRE(checkedPoly);
    REQUIRE(checkedPar);
}
