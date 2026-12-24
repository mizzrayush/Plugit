#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include "plugit/editor/LayoutMetrics.h"
#include "plugit/editor/NodeCanvasComponent.h"
#include "plugit/editor/NodeInspectorComponent.h"
#include "plugit/editor/NodePaletteComponent.h"
#include "plugit/editor/NodesDrawerComponent.h"
#include "plugit/editor/StudioPreferences.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/runtime/PlugitAudioProcessor.h"

using namespace plugit;

TEST_CASE("Wave 1: Canvas camera bookmarks round-trip JSON & jump", "[wave1][patch]")
{
    runtime::PlugitAudioProcessor proc;
    nodes::registerAllBuiltinNodes(proc.registry());

    model::PatchDocument doc;
    model::CanvasBookmark bm;
    bm.name = "Voices";
    bm.panX = 123.5f;
    bm.panY = -45.25f;
    bm.zoom = 1.4f;
    bm.valid = true;
    doc.setCanvasBookmark(2, bm);

    const auto j = doc.toJson();
    REQUIRE(j.contains("canvasBookmarks"));

    model::PatchDocument loaded;
    std::string err;
    REQUIRE(loaded.fromJson(j, proc.registry(), &err));
    const auto* got = loaded.canvasBookmark(2);
    REQUIRE(got != nullptr);
    REQUIRE(got->valid);
    REQUIRE(got->name == "Voices");
    REQUIRE(got->panX == Catch::Approx(123.5f));
    REQUIRE(got->panY == Catch::Approx(-45.25f));
    REQUIRE(got->zoom == Catch::Approx(1.4f));
}

TEST_CASE("Wave 1: Batch swap by type & batch parameter edit with undo", "[wave1][patch]")
{
    runtime::PlugitAudioProcessor proc;
    nodes::registerAllBuiltinNodes(proc.registry());

    auto& doc = proc.patchDocument();
    doc.clear(false);
    const uint64_t o1 = doc.addNode(proc.registry(), "osc.basic", 0.0f, 0.0f, false);
    const uint64_t o2 = doc.addNode(proc.registry(), "osc.basic", 220.0f, 0.0f, false);
    REQUIRE(o1 != 0);
    REQUIRE(o2 != 0);

    REQUIRE(doc.batchSetParameter({o1, o2}, "level", 0.33f, true) == 2);
    REQUIRE(doc.findNode(o1)->params.at("level") == Catch::Approx(0.33f));
    REQUIRE(doc.findNode(o2)->params.at("level") == Catch::Approx(0.33f));

    REQUIRE(doc.undo(proc.registry()));
    const size_t swapped = doc.batchSwapNodesByType("osc.basic", "util.gain", proc.registry(), true);
    REQUIRE(swapped == 2);
    for (const auto& n : doc.nodes()) {
        REQUIRE(n.typeId == "util.gain");
    }
    REQUIRE(doc.undo(proc.registry()));
    for (const auto& n : doc.nodes()) {
        REQUIRE(n.typeId == "osc.basic");
    }
}

TEST_CASE("Wave 1: Nodes favorites/recents/templates & compatible palette filter", "[wave1][nodes]")
{
    juce::ScopedJuceInitialiser_GUI guiInit;
    runtime::PlugitAudioProcessor proc;
    nodes::registerAllBuiltinNodes(proc.registry());

    editor::StudioPreferences prefs;
    prefs.suppressDiskSave = true;
    prefs.favoriteNodeTypes.clear();
    prefs.recentNodeTypes.clear();
    prefs.userNodeTemplates.clear();

    prefs.toggleFavoriteNodeType("osc.basic");
    REQUIRE(prefs.isFavoriteNodeType("osc.basic"));
    prefs.recordRecentNodeType("flt.svf");
    prefs.recordRecentNodeType("osc.basic");
    REQUIRE(prefs.recentNodeTypes.size() == 2);
    REQUIRE(prefs.recentNodeTypes.front() == "osc.basic");

    editor::UserNodeTemplate tmpl;
    tmpl.id = "t1";
    tmpl.name = "Warm SVF";
    tmpl.typeId = "flt.svf";
    tmpl.params["cutoffHz"] = 950.0f;
    prefs.saveUserNodeTemplate(tmpl);
    REQUIRE(prefs.userNodeTemplates.size() == 1);

    editor::NodesDrawerComponent drawer(proc.registry());
    drawer.setPreferences(&prefs);
    drawer.setQuickScope(editor::NodesDrawerComponent::QuickScope::Favorites);
    REQUIRE(drawer.filteredCount() >= 1);

    editor::NodePaletteComponent palette(proc.registry());
    palette.setCompatiblePortFilter(core::SignalType::Midi, true);
    const auto firstTid = palette.firstFilteredTypeId();
    REQUIRE(!firstTid.empty());
    auto probe = proc.registry().create(firstTid);
    REQUIRE(probe != nullptr);
    bool hasMidiIn = false;
    for (const auto& p : probe->getPorts()) {
        if (!p.isOutput && p.type == core::SignalType::Midi)
            hasMidiIn = true;
    }
    REQUIRE(hasMidiIn);
}

TEST_CASE("Wave 1: Multi-node batch inspector & zero-overlap layout audit", "[wave1][inspector][overlap]")
{
    juce::ScopedJuceInitialiser_GUI guiInit;
    runtime::PlugitAudioProcessor proc;
    nodes::registerAllBuiltinNodes(proc.registry());

    auto& doc = proc.patchDocument();
    doc.clear(false);
    const uint64_t o1 = doc.addNode(proc.registry(), "osc.basic", 0.0f, 0.0f, false);
    const uint64_t o2 = doc.addNode(proc.registry(), "osc.basic", 220.0f, 0.0f, false);

    editor::StudioPreferences prefs;
    prefs.suppressDiskSave = true;

    editor::NodesDrawerComponent drawer(proc.registry());
    drawer.setPreferences(&prefs);
    for (auto [w, h] : {std::pair{264, 640}, std::pair{308, 720}, std::pair{380, 900}}) {
        drawer.setSize(w, h);
        const auto rep = editor::LayoutMetrics::checkVisibleChildOverlaps(drawer);
        INFO("NodesDrawer " << w << "x" << h << " overlap: " << rep.firstPair);
        REQUIRE_FALSE(rep.hasOverlap);
    }

    editor::NodeInspectorComponent insp(proc, &prefs);
    insp.inspectNodes({o1, o2});
    REQUIRE(insp.batchSelectedCount() == 2);
    for (auto [w, h] : {std::pair{288, 640}, std::pair{308, 720}, std::pair{380, 900}}) {
        insp.setSize(w, h);
        const auto rep = editor::LayoutMetrics::checkVisibleChildOverlaps(insp);
        INFO("NodeInspector(batch) " << w << "x" << h << " overlap: " << rep.firstPair);
        REQUIRE_FALSE(rep.hasOverlap);
    }

    insp.inspectNode(o1);
    for (auto [w, h] : {std::pair{288, 640}, std::pair{308, 720}, std::pair{380, 900}}) {
        insp.setSize(w, h);
        const auto rep = editor::LayoutMetrics::checkVisibleChildOverlaps(insp);
        INFO("NodeInspector(single) " << w << "x" << h << " overlap: " << rep.firstPair);
        REQUIRE_FALSE(rep.hasOverlap);
    }
}
