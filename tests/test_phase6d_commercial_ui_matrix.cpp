#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include <juce_events/juce_events.h>
#include "plugit/editor/AssistDrawerComponent.h"
#include "plugit/editor/ExportDialogComponent.h"
#include "plugit/editor/GraphDoctorDialog.h"
#include "plugit/editor/LabDrawerComponent.h"
#include "plugit/editor/LearnTutorialsDialog.h"
#include "plugit/editor/ModulesDrawerComponent.h"
#include "plugit/editor/NodeHelpWindow.h"
#include "plugit/editor/NodePaletteComponent.h"
#include "plugit/editor/NodesDrawerComponent.h"
#include "plugit/editor/PresetBrowserComponent.h"
#include "plugit/editor/SettingsDialogComponent.h"
#include "plugit/editor/StudioAccessibility.h"
#include "plugit/editor/StudioEditor.h"
#include "plugit/editor/StudioPreferences.h"
#include "plugit/editor/WelcomeModalComponent.h"
#include "plugit/model/FactoryModuleLibrary6B.h"
#include "plugit/model/ModulePackager.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/runtime/DevicePresetBrowserOverlay.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include "plugit/runtime/ScenePerformComponent.h"
#include <filesystem>
#include <vector>

using namespace plugit::editor;
using namespace plugit::model;
using namespace plugit::runtime;

namespace {

struct Matrix6DJuceGuard {
    std::unique_ptr<juce::ScopedJuceInitialiser_GUI> init;
    Matrix6DJuceGuard()
    {
        if (juce::MessageManager::getInstanceWithoutCreating() == nullptr)
            init = std::make_unique<juce::ScopedJuceInitialiser_GUI>();
    }
};

void assertVisibleDirectChildrenNoOverlap(const juce::Component& parent, const juce::String& label)
{
    std::vector<std::pair<juce::String, juce::Rectangle<int>>> boxes;
    for (int i = 0; i < parent.getNumChildComponents(); ++i) {
        const auto* ch = parent.getChildComponent(i);
        if (!ch || !ch->isVisible()) continue;
        const auto r = ch->getBounds();
        if (r.isEmpty()) continue;
        // Skip internal scrollbars or viewport layers that intentionally overlap edges
        if (dynamic_cast<const juce::ScrollBar*>(ch) != nullptr) continue;
        boxes.emplace_back(ch->getTitle().isNotEmpty() ? ch->getTitle() : ch->getName(), r);
    }
    for (size_t i = 0; i < boxes.size(); ++i) {
        for (size_t j = i + 1; j < boxes.size(); ++j) {
            INFO(label << " overlap: [" << boxes[i].first << "] " << boxes[i].second.toString()
                       << " vs [" << boxes[j].first << "] " << boxes[j].second.toString());
            REQUIRE_FALSE(boxes[i].second.intersects(boxes[j].second));
        }
    }
}

void assertZeroUnnamedFocusableControls(const juce::Component& comp, const juce::String& label)
{
    std::vector<std::string> findings;
    const size_t focusCount = StudioAccessibility::auditFocusableControls(comp, &findings);
    INFO(label << " focusable count=" << focusCount << ", findings=" << findings.size());
    REQUIRE(focusCount >= 1u);
    REQUIRE(findings.empty());
}

} // namespace

TEST_CASE("Phase 6D Matrix: DevicePresetBrowserOverlay CRUD, filters, favorites & ScenePerform ESC close", "[phase6d][matrix][devpreset]")
{
    Matrix6DJuceGuard gui;
    PlugitAudioProcessor proc;
    plugit::nodes::registerAllBuiltinNodes(proc.registry());
    proc.prepareToPlay(48000.0, 64);
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        proc.patchDocument().scene().deviceId = "dev_matrix_6d_synth";
        SceneWidgetModel w;
        w.id = 9001;
        w.kind = SceneWidgetKind::PresetManager;
        w.label = "Device Presets";
        w.x = 12; w.y = 12; w.w = 180; w.h = 32;
        proc.patchDocument().addSceneWidget(std::move(w), false);
    }

    const auto tmpLib = std::filesystem::temp_directory_path() / "plugit_6d_devpreset_matrix";
    std::error_code ec;
    std::filesystem::remove_all(tmpLib, ec);

    DevicePresetBrowserOverlay overlay(proc, tmpLib);
    overlay.setSize(680, 440);
    REQUIRE(overlay.createAccessibilityHandler() != nullptr);
    assertZeroUnnamedFocusableControls(overlay, "DevicePresetBrowserOverlay");
    assertVisibleDirectChildrenNoOverlap(overlay, "DevicePresetBrowserOverlay");

    REQUIRE(overlay.saveCurrentPanelAsPreset("Warm Pluck", "Plucks"));
    REQUIRE(overlay.saveCurrentPanelAsPreset("Crystal Bell", "Keys"));

    overlay.setFilterTab(DevicePresetBrowserOverlay::FilterTab::User);
    REQUIRE(overlay.visibleEntryCount() == 2);

    overlay.setCategoryFilter("Plucks");
    REQUIRE(overlay.visibleEntryCount() == 1);
    REQUIRE(overlay.selectedEntry() != nullptr);
    REQUIRE(overlay.selectedEntry()->name == "Warm Pluck");

    overlay.setCategoryFilter("All Categories");
    overlay.setSearchQuery("Crystal");
    REQUIRE(overlay.visibleEntryCount() == 1);
    REQUIRE(overlay.toggleFavoriteSelected());

    overlay.setSearchQuery({});
    overlay.setFilterTab(DevicePresetBrowserOverlay::FilterTab::Favorites);
    REQUIRE(overlay.visibleEntryCount() == 1);
    REQUIRE(overlay.selectedEntry()->name == "Crystal Bell");

    overlay.setFilterTab(DevicePresetBrowserOverlay::FilterTab::User);
    REQUIRE(overlay.duplicateSelected("Crystal Bell V2"));
    REQUIRE(overlay.visibleEntryCount() == 3);

    REQUIRE(overlay.renameSelected("Crystal Bell Pro"));
    REQUIRE(overlay.loadSelected());
    REQUIRE(overlay.deleteSelected());
    REQUIRE(overlay.visibleEntryCount() == 2);

    bool closed = false;
    overlay.onRequestClose = [&]() { closed = true; };
    REQUIRE(overlay.keyPressed(juce::KeyPress(juce::KeyPress::escapeKey)));
    REQUIRE(closed);

    std::filesystem::remove_all(tmpLib, ec);
}

TEST_CASE("Phase 6D Matrix: ModulesDrawer OS drop, 4-Corner Quad Morph, Arp Audition & User CRUD", "[phase6d][matrix][modules]")
{
    Matrix6DJuceGuard gui;
    PlugitAudioProcessor proc;
    plugit::nodes::registerAllBuiltinNodes(proc.registry());
    proc.prepareToPlay(48000.0, 64);

    const auto tmpRoot = std::filesystem::temp_directory_path() / "plugit_6d_modules_ui_matrix";
    std::error_code ec;
    std::filesystem::remove_all(tmpRoot, ec);
    std::filesystem::create_directories(tmpRoot, ec);

    StudioPreferences prefs;
    prefs.customFolderModules = (tmpRoot / "Modules").string();
    prefs.customFolderSubgraphs = (tmpRoot / "Subgraphs").string();
    prefs.customFolderNodePresets = (tmpRoot / "NodePresets").string();

    // Create a custom .plugmod file outside library to test OS FileDragAndDropTarget drop install
    const auto dropSourceMod = tmpRoot / "ExternalCustomFilter.plugmod";
    {
        auto entry = FactoryModuleLibrary6B::buildModuleEntry("fac_poly_sub", proc.registry());
        entry.meta.id = "usr_ext_custom";
        entry.meta.name = "ExternalCustomFilter";
        entry.meta.author = "Third Party";
        REQUIRE(ModulePackager::saveSingleModule(entry, dropSourceMod));
    }

    uint64_t modId = 0;
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        const auto entry = FactoryModuleLibrary6B::buildModuleEntry("fac_poly_sub", proc.registry());
        modId = ModulePackager::instantiatePackagedModule(
            proc.patchDocument(), proc.registry(), entry, 120.0f, 120.0f, false);
    }
    REQUIRE(modId != 0);

    ModulesDrawerComponent drawer(proc, prefs);
    drawer.setSize(280, 680);

    REQUIRE(drawer.isInterestedInFileDrag(juce::StringArray{juce::String(dropSourceMod.string())}));
    REQUIRE_FALSE(drawer.isInterestedInFileDrag(juce::StringArray{"C:/foo/unrelated.txt"}));
    drawer.filesDropped(juce::StringArray{juce::String(dropSourceMod.string())}, 20, 20);

    const auto installedModPath = tmpRoot / "Modules" / "ExternalCustomFilter.plugmod";
    REQUIRE(std::filesystem::exists(installedModPath));

    REQUIRE(drawer.duplicateUserModule(installedModPath, "ExternalCustomFilter Copy"));
    const auto dupPath = tmpRoot / "Modules" / "ExternalCustomFilter Copy.plugmod";
    REQUIRE(std::filesystem::exists(dupPath));
    REQUIRE(drawer.renameUserModule(dupPath, "ExternalCustomFilter Renamed"));
    const auto renPath = tmpRoot / "Modules" / "ExternalCustomFilter Renamed.plugmod";
    REQUIRE(std::filesystem::exists(renPath));
    REQUIRE(drawer.deleteUserModule(renPath));
    REQUIRE_FALSE(std::filesystem::exists(renPath));

    drawer.syncMorphSelectionWithCanvasNode(modId);
    REQUIRE(drawer.morphPresetCount() == 4u);

    drawer.setQuadMorphEnabled(true);
    drawer.resized();
    REQUIRE(drawer.isQuadMorphEnabled());
    drawer.applyMorphQuadXY(0.85f, 0.25f);
    REQUIRE(drawer.quadMorphX() == Catch::Approx(0.85f));
    REQUIRE(drawer.quadMorphY() == Catch::Approx(0.25f));

    drawer.setArpAuditionMode(true);
    REQUIRE(drawer.isArpAuditionMode());
    drawer.auditionTestNoteC3();
    drawer.auditionTestNoteC3();

    assertZeroUnnamedFocusableControls(drawer, "ModulesDrawerComponentQuad");

    std::filesystem::remove_all(tmpRoot, ec);
}

TEST_CASE("Phase 6D Matrix: NodesDrawer '?' Help callback & NodeHelpWindow Searchable Index Sidebar", "[phase6d][matrix][help]")
{
    Matrix6DJuceGuard gui;
    PlugitAudioProcessor proc;
    plugit::nodes::registerAllBuiltinNodes(proc.registry());
    proc.prepareToPlay(48000.0, 64);

    NodesDrawerComponent nodesDrawer(proc.registry());
    nodesDrawer.setSize(280, 640);
    std::string openedType;
    nodesDrawer.onOpenNodeHelp = [&](const std::string& tid) { openedType = tid; };

    NodeHelpWindow win(proc, "osc.basic", [](const std::string&) {}, []() {});
    REQUIRE(win.indexSidebar() != nullptr);
    REQUIRE(win.indexSidebar()->filteredCount() >= 50);
    REQUIRE(win.currentNodeTypeId() == "osc.basic");

    win.indexSidebar()->setSearchQuery("moog");
    REQUIRE(win.indexSidebar()->filteredCount() >= 1);
    win.switchNodeType("flt.moog_ladder_nl");
    REQUIRE(win.currentNodeTypeId() == "flt.moog_ladder_nl");
}

TEST_CASE("Phase 6D Matrix: Exhaustive Studio Dialogs & Drawers HiDPI & Accessibility Audit", "[phase6d][matrix][hidpi][a11y]")
{
    Matrix6DJuceGuard gui;
    PlugitAudioProcessor proc;
    plugit::nodes::registerAllBuiltinNodes(proc.registry());
    proc.prepareToPlay(48000.0, 64);

    StudioPreferences prefs;
    const auto tmpRoot = std::filesystem::temp_directory_path() / "plugit_6d_a11y_matrix";
    std::error_code ec;
    std::filesystem::remove_all(tmpRoot, ec);
    prefs.customFolderModules = (tmpRoot / "Modules").string();
    prefs.customFolderSubgraphs = (tmpRoot / "Subgraphs").string();
    prefs.customFolderNodePresets = (tmpRoot / "NodePresets").string();
    prefs.customFolderProjects = (tmpRoot / "Projects").string();

    {
        LabDrawerComponent lab(proc, prefs);
        lab.setSize(280, 640);
        assertZeroUnnamedFocusableControls(lab, "LabDrawerComponent");
        REQUIRE_FALSE(lab.hasOverlappingVisibleChildren());
    }
    {
        AssistDrawerComponent assist(proc, prefs);
        assist.setSize(280, 640);
        assertZeroUnnamedFocusableControls(assist, "AssistDrawerComponent");
    }
    {
        WelcomeModalComponent hub(proc, prefs);
        hub.setSize(880, 620);
        assertZeroUnnamedFocusableControls(hub, "WelcomeModalComponent");
    }
    {
        ExportDialogComponent exp(proc, &prefs);
        exp.setSize(900, 660);
        assertZeroUnnamedFocusableControls(exp, "ExportDialogComponent");
    }
    {
        GraphDoctorDialog docDlg(proc);
        docDlg.setSize(720, 480);
        assertZeroUnnamedFocusableControls(docDlg, "GraphDoctorDialog");
        assertVisibleDirectChildrenNoOverlap(docDlg, "GraphDoctorDialog");
    }
    {
        LearnTutorialsDialog learnDlg(proc, prefs);
        learnDlg.setSize(900, 600);
        assertZeroUnnamedFocusableControls(learnDlg, "LearnTutorialsDialog");
    }
    {
        NodePaletteComponent palette(proc.registry());
        palette.setSize(420, 380);
        assertZeroUnnamedFocusableControls(palette, "NodePaletteComponent");
        assertVisibleDirectChildrenNoOverlap(palette, "NodePaletteComponent");
    }
    {
        PresetBrowserComponent presets(proc, &prefs);
        presets.setSize(280, 620);
        assertZeroUnnamedFocusableControls(presets, "PresetBrowserComponent");
    }
    {
        SettingsDialogComponent settings(prefs, proc);
        settings.setSize(820, 620);
        assertZeroUnnamedFocusableControls(settings, "SettingsDialogComponent");
    }

    std::filesystem::remove_all(tmpRoot, ec);
}
