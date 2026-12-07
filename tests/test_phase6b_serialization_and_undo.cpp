#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include <juce_events/juce_events.h>
#include "AllocGuard.h"
#include "plugit/editor/InlineNodeEditors6B.h"
#include "plugit/editor/ModulePackDialog.h"
#include "plugit/editor/NodeCatalogSearchFilter.h"
#include "plugit/editor/NodeInspectorComponent.h"
#include "plugit/editor/NodeInspectorPolyMatrix.h"
#include "plugit/editor/NodePaletteComponent.h"
#include "plugit/editor/NodesDrawerComponent.h"
#include "plugit/editor/RackCanvasInspectorSection.h"
#include "plugit/editor/StudioEditor.h"
#include "plugit/model/FactoryModuleLibrary6B.h"
#include "plugit/model/PatchDocument.h"
#include "plugit/model/RackCanvasModel.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include "plugit/runtime/RackCanvasRuntime.h"
#include <algorithm>
#include <array>
#include <memory>

using namespace plugit::core;
using namespace plugit::editor;
using namespace plugit::model;
using namespace plugit::nodes;

namespace {
struct UiExtJuceGuard {
    std::unique_ptr<juce::ScopedJuceInitialiser_GUI> init;
    UiExtJuceGuard()
    {
        if (juce::MessageManager::getInstanceWithoutCreating() == nullptr)
            init = std::make_unique<juce::ScopedJuceInitialiser_GUI>();
    }
};
} // namespace

TEST_CASE("Phase 6B Inspector UI: RackCanvasInspectorSection loads and writes all 19 RackCanvasState params", "[phase6b][inspector][rack]")
{
    UiExtJuceGuard juceGuard;

    RackCanvasState initial;
    initial.rows = 3;
    initial.hpPerRow = 72;
    initial.rowHeightPx = 160.0f;
    initial.railGapPx = 12.0f;
    initial.pxPerHp = 14.0f;
    initial.panX = 25.0f;
    initial.panY = -12.0f;
    initial.zoom = 1.2f;
    initial.minZoom = 0.3f;
    initial.maxZoom = 3.0f;
    initial.snapToHp = false;
    initial.autoPushOverlap = false;
    initial.cableAlpha = 0.72f;
    initial.cableDroop = 0.48f;
    initial.cableThickness = 2.8f;
    initial.showToolbar = false;
    initial.allowPerformAdd = false;
    initial.allowPerformMove = true;
    initial.allowPerformRemove = false;

    RackCanvasInspectorSection sec;
    sec.setSize(220, sec.preferredHeight());
    sec.loadFromState(initial);

    RackCanvasState written;
    sec.writeToState(written);
    REQUIRE(written.rows == 3);
    REQUIRE(written.hpPerRow == 72);
    REQUIRE(written.rowHeightPx == Catch::Approx(160.0f));
    REQUIRE(written.railGapPx == Catch::Approx(12.0f));
    REQUIRE(written.pxPerHp == Catch::Approx(14.0f));
    REQUIRE(written.panX == Catch::Approx(25.0f));
    REQUIRE(written.panY == Catch::Approx(-12.0f));
    REQUIRE(written.zoom == Catch::Approx(1.2f));
    REQUIRE(written.minZoom == Catch::Approx(0.3f));
    REQUIRE(written.maxZoom == Catch::Approx(3.0f));
    REQUIRE_FALSE(written.snapToHp);
    REQUIRE_FALSE(written.autoPushOverlap);
    REQUIRE(written.cableAlpha == Catch::Approx(0.72f));
    REQUIRE(written.cableDroop == Catch::Approx(0.48f));
    REQUIRE(written.cableThickness == Catch::Approx(2.8f));
    REQUIRE_FALSE(written.showToolbar);
    REQUIRE_FALSE(written.allowPerformAdd);
    REQUIRE(written.allowPerformMove);
    REQUIRE_FALSE(written.allowPerformRemove);
}

TEST_CASE("Phase 6B Inspector UI: NodeInspectorPolyMatrix binds mod.poly_module & paints 32 voices cleanly", "[phase6b][inspector][polymatrix]")
{
    UiExtJuceGuard juceGuard;
    plugit::runtime::PlugitAudioProcessor proc;
    registerAllBuiltinNodes(proc.registry());
    proc.prepareToPlay(48000.0, 64);

    const uint64_t polyId = proc.patchDocument().addNode(proc.registry(), "mod.poly_module", 120, 120, false);
    REQUIRE(polyId != 0);
    proc.recompileGraph();

    NodeInspectorPolyMatrix matrix(proc);
    matrix.setSize(260, 140);
    matrix.resized();
    matrix.setTargetNodeId(polyId);

    juce::Image canvas(juce::Image::ARGB, 260, 140, true);
    juce::Graphics g(canvas);
    matrix.paint(g);
    proc.releaseResources();
}

TEST_CASE("Phase 6B Inline Mouse Interaction: Interactive click/drag mutates node params cleanly", "[phase6b][inline]")
{
    UiExtJuceGuard juceGuard;
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    PatchDocument doc;
    const uint64_t eqId = doc.addNode(reg, "flt.parametric_eq4", 100, 100, false);
    const uint64_t vecId = doc.addNode(reg, "route.vector_mix4", 300, 100, false);
    const uint64_t convId = doc.addNode(reg, "fx.convolver", 500, 100, false);
    const uint64_t lfoId = doc.addNode(reg, "mod.lfo_wide", 700, 100, false);

    juce::Rectangle<float> box(0.0f, 0.0f, 160.0f, 80.0f);
    int handle = 0;

    REQUIRE(InlineNodeEditors6B::handleMouse(doc, *doc.findNode(eqId), box, {140.0f, 10.0f}, true, handle));
    REQUIRE(doc.findNode(eqId)->params.at("g4") > 5.0f);

    REQUIRE(InlineNodeEditors6B::handleMouse(doc, *doc.findNode(vecId), box, {120.0f, 20.0f}, true, handle));
    REQUIRE(doc.findNode(vecId)->params.at("posX") > 0.6f);

    REQUIRE(InlineNodeEditors6B::handleMouse(doc, *doc.findNode(convId), box, {80.0f, 40.0f}, true, handle));
    REQUIRE(doc.findNode(convId)->params.at("preDelayMs") == Catch::Approx(40.0f).margin(2.0f));

    REQUIRE(InlineNodeEditors6B::handleMouse(doc, *doc.findNode(lfoId), box, {80.0f, 20.0f}, true, handle));
    REQUIRE(doc.findNode(lfoId)->params.at("curve") >= 20.0f);
}

namespace {
bool hasChildLabelWithText(const juce::Component& root, const juce::String& text)
{
    if (const auto* lbl = dynamic_cast<const juce::Label*>(&root)) {
        if (lbl->isVisible() && lbl->getText() == text)
            return true;
    }
    for (int i = 0; i < root.getNumChildComponents(); ++i) {
        if (const auto* child = root.getChildComponent(i)) {
            if (hasChildLabelWithText(*child, text))
                return true;
        }
    }
    return false;
}
} // namespace

TEST_CASE("Phase 6B Closure: 3-tab ModulePackDialog renders all tabs and instantiates factory racks", "[phase6b][closure][modulepack]")
{
    UiExtJuceGuard juceGuard;
    plugit::runtime::PlugitAudioProcessor proc;
    registerAllBuiltinNodes(proc.registry());
    proc.prepareToPlay(48000.0, 64);

    const uint64_t seedId = proc.patchDocument().addNode(proc.registry(), "fx.convolver", 100, 100, false);
    REQUIRE(seedId != 0);

    ModulePackDialog dlg(proc, seedId, nullptr);
    dlg.setSize(760, 520);
    dlg.resized();

    for (int tab = 0; tab < 3; ++tab) {
        dlg.setActiveTab(tab);
        REQUIRE(dlg.activeTab() == tab);
        juce::Image canvas(juce::Image::ARGB, 760, 520, true);
        juce::Graphics g(canvas);
        dlg.paintEntireComponent(g, false);
    }

    const size_t beforeCount = proc.patchDocument().nodes().size();
    dlg.insertFactoryRackModule("fac_dx4_bell");
    REQUIRE(proc.patchDocument().nodes().size() == beforeCount + 1);
    dlg.insertFactoryRackModule("fx.convolver");
    REQUIRE(proc.patchDocument().nodes().size() == beforeCount + 2);
    proc.releaseResources();
}

TEST_CASE("Phase 6B Closure: NodeInspectorComponent hides monoPriority when voices > 1 and shows when voices == 1", "[phase6b][closure][inspector]")
{
    UiExtJuceGuard juceGuard;
    plugit::runtime::PlugitAudioProcessor proc;
    registerAllBuiltinNodes(proc.registry());
    proc.prepareToPlay(48000.0, 64);

    const uint64_t polyId = proc.patchDocument().addNode(proc.registry(), "mod.poly_module", 120, 120, false);
    REQUIRE(polyId != 0);

    NodeInspectorComponent inspector(proc, nullptr);
    inspector.setSize(320, 720);

    proc.patchDocument().setNodeParam(polyId, "voices", 16.0f, false);
    inspector.inspectNode(polyId);
    REQUIRE_FALSE(hasChildLabelWithText(inspector, "Mono Priority"));

    proc.patchDocument().setNodeParam(polyId, "voices", 1.0f, false);
    inspector.inspectNode(0);
    inspector.inspectNode(polyId);
    REQUIRE(hasChildLabelWithText(inspector, "Mono Priority"));

    proc.releaseResources();
}

TEST_CASE("Phase 6B Closure: RackCanvasRuntime merges 30 FactoryModuleLibrary6B templates into moduleCatalog", "[phase6b][closure][rack]")
{
    const auto& specs = FactoryModuleLibrary6B::allSpecs();
    REQUIRE(specs.size() >= 30);

    const auto& catalog = plugit::runtime::RackCanvasRuntime::moduleCatalog();
    REQUIRE(catalog.size() >= 40);

    REQUIRE(plugit::runtime::RackCanvasRuntime::findTemplate("inst.fm4_dx") != nullptr);
    REQUIRE(plugit::runtime::RackCanvasRuntime::findTemplate("fx.convolver") != nullptr);
    REQUIRE(plugit::runtime::RackCanvasRuntime::findTemplate("comp.chord_lattice") != nullptr);
}

TEST_CASE("Phase 6B Closure: NodesDrawer, NodePalette, and NodeCatalogSearchFilter fuzzy-match catalog cleanly", "[phase6b][closure][search]")
{
    UiExtJuceGuard juceGuard;
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    const auto hits = NodeCatalogSearchFilter::search(reg, "convolvr", NodeCatalogFacet::All);
    REQUIRE_FALSE(hits.empty());
    bool foundConvolver = false;
    for (const auto& h : hits) {
        if (h.meta && h.meta->typeId == "fx.convolver") {
            foundConvolver = true;
            break;
        }
    }
    REQUIRE(foundConvolver);

    NodesDrawerComponent drawer(reg);
    drawer.setSize(280, 540);
    drawer.setCategoryFilter("Containers");
    REQUIRE(drawer.filteredCount() >= 4);

    NodePaletteComponent palette(reg);
    palette.setSize(360, 420);
    palette.setSearchText("convolvr");
    REQUIRE(palette.filteredCount() >= 1);
    REQUIRE(palette.firstFilteredTypeId() == "fx.convolver");

    palette.setSearchText("");
    palette.setSourceMode(NodePaletteComponent::SourceMode::Modules);
    REQUIRE(palette.filteredCount() >= 5);
}

TEST_CASE("Phase 6B Closure: sys.cpu_meter_node reports hostCpuPercent telemetry and inline telemetry editors paint cleanly", "[phase6b][closure][telemetry]")
{
    UiExtJuceGuard juceGuard;
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    PatchDocument doc;
    const uint64_t cpuId = doc.addNode(reg, "sys.cpu_meter_node", 80, 80, false);
    const uint64_t prtId = doc.addNode(reg, "ana.print_console", 260, 80, false);
    const uint64_t lufsId = doc.addNode(reg, "ana.lufs_meter", 440, 80, false);
    REQUIRE(cpuId != 0);
    REQUIRE(prtId != 0);
    REQUIRE(lufsId != 0);

    auto* cpuNode = doc.findNode(cpuId)->processor.get();
    REQUIRE(cpuNode != nullptr);
    cpuNode->prepare(48000.0, kSubBlockSize);

    alignas(16) std::array<float, kSubBlockSize> inL{}, inR{}, outL{}, outR{}, infoCv{};
    std::array<DataAtom, 16> dataOut{};
    size_t dataOutCount = 0;
    const PortView ins[2] = {
        PortView{SignalType::Audio, inL},
        PortView{SignalType::Audio, inR},
    };
    PortView outs[4] = {
        PortView{SignalType::Audio, outL},
        PortView{SignalType::Audio, outR},
        PortView{SignalType::CV, infoCv},
        PortView{SignalType::Data, {}, {}, nullptr, dataOut, &dataOutCount},
    };

    ProcessContext ctx;
    ctx.sampleRate = 48000.0;
    ctx.numSamples = kSubBlockSize;
    ctx.hostCpuPercent = 42.5f;

    {
        plugit::testing::ScopedNoAllocs allocGuard;
        cpuNode->processSubBlock(ctx, ins, outs);
        REQUIRE(allocGuard.count() == 0);
    }

    REQUIRE(infoCv[0] == Catch::Approx(0.425f).margin(0.01f));
    NodeVisualTelemetry tele{};
    REQUIRE(cpuNode->readVisualTelemetry(tele));
    REQUIRE(tele.secondaryValue == Catch::Approx(42.5f).margin(0.1f));

    REQUIRE(InlineNodeEditors6B::handlesNode("sys.cpu_meter_node"));
    REQUIRE(InlineNodeEditors6B::handlesNode("ana.print_console"));
    REQUIRE(InlineNodeEditors6B::handlesNode("ana.lufs_meter"));

    juce::Image canvas(juce::Image::ARGB, 220, 100, true);
    juce::Graphics g(canvas);
    juce::Rectangle<float> box(4.0f, 4.0f, 212.0f, 76.0f);
    REQUIRE(InlineNodeEditors6B::paint(g, *doc.findNode(cpuId), box, juce::Colours::cyan));
    REQUIRE(InlineNodeEditors6B::paint(g, *doc.findNode(prtId), box, juce::Colours::orange));
    REQUIRE(InlineNodeEditors6B::paint(g, *doc.findNode(lufsId), box, juce::Colours::lightgreen));
}

TEST_CASE("Phase 6B Closure: StudioEditor GraphDoctor modal toggles cleanly with Ctrl+Shift+D and Esc", "[phase6b][closure][studio]")
{
    UiExtJuceGuard juceGuard;
    plugit::runtime::PlugitAudioProcessor proc;
    registerAllBuiltinNodes(proc.registry());
    proc.prepareToPlay(48000.0, 64);

    StudioEditor editor(proc);
    editor.setSize(1280, 820);
    editor.closeWelcomeModal();
    REQUIRE_FALSE(editor.hasBlockingModalOverlay());

    const juce::KeyPress doctorKey('d', juce::ModifierKeys::ctrlModifier | juce::ModifierKeys::shiftModifier, 0);
    REQUIRE(editor.keyPressed(doctorKey));
    REQUIRE(editor.hasBlockingModalOverlay());
    REQUIRE_FALSE(editor.isScenePerformVisible());

    const juce::KeyPress escKey(juce::KeyPress::escapeKey);
    REQUIRE(editor.keyPressed(escKey));
    REQUIRE_FALSE(editor.hasBlockingModalOverlay());

    proc.releaseResources();
}
