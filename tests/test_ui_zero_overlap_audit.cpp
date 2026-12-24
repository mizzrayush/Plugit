#include <catch2/catch_test_macros.hpp>
#include "plugit/editor/AssistDrawerComponent.h"
#include "plugit/editor/DatitIdeComponent.h"
#include "plugit/editor/ExportDialogComponent.h"
#include "plugit/editor/LabDrawerComponent.h"
#include "plugit/editor/LayoutMetrics.h"
#include "plugit/editor/ModulesDrawerComponent.h"
#include "plugit/editor/NodeInspectorComponent.h"
#include "plugit/editor/NodesDrawerComponent.h"
#include "plugit/editor/PresetBrowserComponent.h"
#include "plugit/editor/SceneEditComponent.h"
#include "plugit/editor/StudioPreferences.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include "plugit/runtime/ScenePerformComponent.h"

using namespace plugit;

TEST_CASE("Wave 4: Full Cross-Tab Zero-Overlap UI Audit", "[wave4][overlap]")
{
    juce::ScopedJuceInitialiser_GUI guiInit;
    runtime::PlugitAudioProcessor proc;
    nodes::registerAllBuiltinNodes(proc.registry());
    proc.patchDocument().loadDefaultSubtractiveSynth(proc.registry());

    editor::StudioPreferences prefs;
    prefs.suppressDiskSave = true;

    const std::pair<int, int> drawerSizes[] = {{264, 640}, {308, 720}, {380, 900}};
    const std::pair<int, int> workSizes[] = {{1024, 640}, {1280, 720}, {1600, 900}};

    editor::NodesDrawerComponent nodesD(proc.registry());
    nodesD.setPreferences(&prefs);
    for (auto [w, h] : drawerSizes) {
        nodesD.setSize(w, h);
        const auto r = editor::LayoutMetrics::checkVisibleChildOverlaps(nodesD);
        INFO("NodesDrawer " << w << "x" << h << ": " << r.firstPair);
        REQUIRE_FALSE(r.hasOverlap);
    }

    editor::PresetBrowserComponent filesD(proc, &prefs);
    for (auto [w, h] : drawerSizes) {
        filesD.setSize(w, h);
        const auto r = editor::LayoutMetrics::checkVisibleChildOverlaps(filesD);
        INFO("PresetBrowser " << w << "x" << h << ": " << r.firstPair);
        REQUIRE_FALSE(r.hasOverlap);
    }

    editor::ModulesDrawerComponent modsD(proc, prefs);
    for (auto [w, h] : drawerSizes) {
        modsD.setSize(w, h);
        const auto r = editor::LayoutMetrics::checkVisibleChildOverlaps(modsD);
        INFO("ModulesDrawer " << w << "x" << h << ": " << r.firstPair);
        REQUIRE_FALSE(r.hasOverlap);
    }

    editor::LabDrawerComponent labD(proc, prefs);
    for (auto [w, h] : drawerSizes) {
        labD.setSize(w, h);
        const auto r = editor::LayoutMetrics::checkVisibleChildOverlaps(labD);
        INFO("LabDrawer " << w << "x" << h << ": " << r.firstPair);
        REQUIRE_FALSE(r.hasOverlap);
    }

    editor::AssistDrawerComponent assistD(proc, prefs);
    for (auto [w, h] : drawerSizes) {
        assistD.setSize(w, h);
        const auto r = editor::LayoutMetrics::checkVisibleChildOverlaps(assistD);
        INFO("AssistDrawer " << w << "x" << h << ": " << r.firstPair);
        REQUIRE_FALSE(r.hasOverlap);
    }

    editor::NodeInspectorComponent insp(proc, &prefs);
    for (auto [w, h] : drawerSizes) {
        insp.setSize(std::max(288, w), h);
        const auto r = editor::LayoutMetrics::checkVisibleChildOverlaps(insp);
        INFO("NodeInspector " << w << "x" << h << ": " << r.firstPair);
        REQUIRE_FALSE(r.hasOverlap);
    }

    editor::DatitIdeComponent datit(proc);
    for (auto [w, h] : workSizes) {
        datit.setSize(w, h);
        const auto r = editor::LayoutMetrics::checkVisibleChildOverlaps(datit);
        INFO("DatitIde " << w << "x" << h << ": " << r.firstPair);
        REQUIRE_FALSE(r.hasOverlap);
        datit.setFindBarVisible(true);
        const auto rf = editor::LayoutMetrics::checkVisibleChildOverlaps(datit);
        INFO("DatitIde+Find " << w << "x" << h << ": " << rf.firstPair);
        REQUIRE_FALSE(rf.hasOverlap);
        datit.setFindBarVisible(false);
    }

    editor::SceneEditComponent sceneEdit(proc);
    for (auto [w, h] : workSizes) {
        sceneEdit.setSize(w, h);
        const auto r = editor::LayoutMetrics::checkVisibleChildOverlaps(sceneEdit);
        INFO("SceneEdit(Layout) " << w << "x" << h << ": " << r.firstPair);
        REQUIRE_FALSE(r.hasOverlap);
        sceneEdit.setLookStudioActive(true);
        const auto rl = editor::LayoutMetrics::checkVisibleChildOverlaps(sceneEdit);
        INFO("SceneEdit(Look) " << w << "x" << h << ": " << rl.firstPair);
        REQUIRE_FALSE(rl.hasOverlap);
        sceneEdit.setWebUiActive(true);
        const auto rw = editor::LayoutMetrics::checkVisibleChildOverlaps(sceneEdit);
        INFO("SceneEdit(WebUI) " << w << "x" << h << ": " << rw.firstPair);
        REQUIRE_FALSE(rw.hasOverlap);
        sceneEdit.setLookStudioActive(false);
        sceneEdit.setWebUiActive(false);
    }

    editor::ExportDialogComponent exp(proc, &prefs);
    for (auto [w, h] : workSizes) {
        exp.setPackagingPanelExpanded(false);
        exp.setSize(w, h);
        REQUIRE_FALSE(exp.hasVisibleChildOverlap());
        exp.setPackagingPanelExpanded(true);
        exp.setSize(w, std::max(740, h));
        REQUIRE_FALSE(exp.hasVisibleChildOverlap());
    }
}
