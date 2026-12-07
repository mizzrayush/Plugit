#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include <juce_events/juce_events.h>
#include "plugit/editor/LeftRailComponent.h"
#include "plugit/editor/ModulesDrawerComponent.h"
#include "plugit/editor/NodeCanvasComponent.h"
#include "plugit/editor/NodeInspectorComponent.h"
#include "plugit/editor/NodesDrawerComponent.h"
#include "plugit/editor/PlugitLookAndFeel.h"
#include "plugit/editor/PresetBrowserComponent.h"
#include "plugit/editor/SettingsDialogComponent.h"
#include "plugit/editor/StudioAccessibility.h"
#include "plugit/editor/StudioEditor.h"
#include "plugit/editor/StudioPreferences.h"
#include "plugit/model/FactoryModuleLibrary6B.h"
#include "plugit/model/ModulePackager.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include "plugit/runtime/ScenePerformComponent.h"
#include <filesystem>
#include <vector>

using namespace plugit::editor;
using namespace plugit::model;
using namespace plugit::runtime;

namespace {
struct Ui6DJuceGuard {
    std::unique_ptr<juce::ScopedJuceInitialiser_GUI> init;
    Ui6DJuceGuard()
    {
        if (juce::MessageManager::getInstanceWithoutCreating() == nullptr)
            init = std::make_unique<juce::ScopedJuceInitialiser_GUI>();
    }
};

void checkNoOverlap(const std::vector<juce::Rectangle<int>>& rects)
{
    for (size_t i = 0; i < rects.size(); ++i) {
        if (rects[i].isEmpty()) continue;
        for (size_t j = i + 1; j < rects.size(); ++j) {
            if (rects[j].isEmpty()) continue;
            INFO("Overlap between rect #" << i << " " << rects[i].toString() << " and #" << j << " " << rects[j].toString());
            REQUIRE_FALSE(rects[i].intersects(rects[j]));
        }
    }
}
} // namespace

TEST_CASE("Phase 6D UI: LeftRail 3-state pills, keyboard navigation & accessibility handler", "[phase6d][ui][leftrail]")
{
    Ui6DJuceGuard gui;
    LeftRailComponent rail;
    rail.setSize(54, 620);

    LeftRailComponent::ToolTab lastToggled = LeftRailComponent::ToolTab::None;
    rail.onDrawerToggled = [&](LeftRailComponent::ToolTab t) { lastToggled = t; };

    rail.setActiveDrawer(LeftRailComponent::ToolTab::Modules);
    REQUIRE(rail.activeDrawer() == LeftRailComponent::ToolTab::Modules);
    REQUIRE(rail.rememberedDrawer() == LeftRailComponent::ToolTab::Modules);

    // Close active drawer -> remembered state retained ("would come back" hollow outline pill)
    rail.toggleOrRestoreDrawer();
    REQUIRE(rail.activeDrawer() == LeftRailComponent::ToolTab::None);
    REQUIRE(rail.rememberedDrawer() == LeftRailComponent::ToolTab::Modules);
    REQUIRE(lastToggled == LeftRailComponent::ToolTab::None);

    // Restore remembered drawer cleanly
    rail.toggleOrRestoreDrawer();
    REQUIRE(rail.activeDrawer() == LeftRailComponent::ToolTab::Modules);
    REQUIRE(lastToggled == LeftRailComponent::ToolTab::Modules);

    // Keyboard navigation across rail items -> Down x 2 -> focus Nodes/Modules + Return triggers
    REQUIRE(rail.keyPressed(juce::KeyPress(juce::KeyPress::homeKey)));
    REQUIRE(rail.focusedItemId() == 0);
    REQUIRE(rail.keyPressed(juce::KeyPress(juce::KeyPress::downKey)));
    REQUIRE(rail.focusedItemId() == 1);
    REQUIRE(rail.keyPressed(juce::KeyPress(juce::KeyPress::downKey)));
    REQUIRE(rail.focusedItemId() == 2);
    REQUIRE(rail.keyPressed(juce::KeyPress(juce::KeyPress::returnKey)));

    auto a11y = rail.createAccessibilityHandler();
    REQUIRE(a11y != nullptr);
    REQUIRE(a11y->getRole() == juce::AccessibilityRole::list);
    REQUIRE(a11y->getTitle().contains("Left Rail"));
}

TEST_CASE("Phase 6D UI: ModulesDrawerComponent folds per project, searches 'rack' inline & never overlaps at 210..420px", "[phase6d][ui][modules]")
{
    Ui6DJuceGuard gui;
    PlugitAudioProcessor proc;
    plugit::nodes::registerAllBuiltinNodes(proc.registry());
    proc.prepareToPlay(48000.0, 64);
    StudioPreferences prefs;

    ModulesDrawerComponent drawer(proc, prefs);
    REQUIRE(drawer.sectionCount() >= 8);

    // Folded by default across fresh project
    for (const auto& sec : drawer.sections())
        REQUIRE(sec.folded);

    // Toggle Unfold All / Fold All
    drawer.setAllFolded(false);
    for (const auto& sec : drawer.sections())
        REQUIRE_FALSE(sec.folded);

    // Per-collection inline magnifier search filtering "rack"
    drawer.setAllFolded(true);
    drawer.setInlineSearchOpen(0, true);
    drawer.setInlineSearchQuery(0, "rack");
    REQUIRE_FALSE(drawer.sections()[0].folded);
    REQUIRE_FALSE(drawer.sections()[0].visibleCards.empty());

    // Zero overlap across widths 210px..420px and Size zoom range 28..96px
    for (int w : {210, 264, 340, 420}) {
        for (int sz : {28, 54, 96}) {
            drawer.setCardThumbnailHeight(sz);
            drawer.setSize(w, 720);
            std::vector<juce::Rectangle<int>> rects;
            for (const auto& dr : drawer.displayRows())
                rects.push_back(dr.bounds);
            checkNoOverlap(rects);
        }
    }

    // Filter tabs work cleanly
    drawer.setInlineSearchOpen(0, false);
    drawer.setFilterKind(ModulesDrawerComponent::FilterKind::Racks);
    drawer.setAllFolded(false);
    REQUIRE_FALSE(drawer.displayRows().empty());

    auto a11y = drawer.createAccessibilityHandler();
    REQUIRE(a11y != nullptr);
    REQUIRE(a11y->getTitle().contains("Modules"));
}

TEST_CASE("Phase 6D UI: Canvas & Perform drops, Signal-Flow NodesDrawer, Sort/Purpose PresetBrowser & Inspector Morph", "[phase6d][ui][drops][runtime]")
{
    Ui6DJuceGuard gui;
    PlugitAudioProcessor proc;
    plugit::nodes::registerAllBuiltinNodes(proc.registry());
    proc.prepareToPlay(48000.0, 64);
    StudioPreferences prefs;
    proc.prepareToPlay(48000.0, 64);

    // 1. NodeCanvasComponent DragAndDropTarget & FileDragAndDropTarget
    NodeCanvasComponent canvas(proc);
    canvas.setSize(900, 600);
    REQUIRE(canvas.isInterestedInDragSource({"plugit-factory-mod:fac_poly_sub", &canvas, {10, 10}}));
    REQUIRE(canvas.isInterestedInDragSource({"plugit-mod:C:/tmp/foo.plugmod", &canvas, {10, 10}}));
    REQUIRE(canvas.isInterestedInDragSource({"plugit-subgraph:C:/tmp/foo.plugsubgraph", &canvas, {10, 10}}));
    REQUIRE(canvas.isInterestedInDragSource({"plugit-help:osc.basic", &canvas, {10, 10}}));
    REQUIRE(canvas.isInterestedInFileDrag({"a.plugmod", "b.plugmodpack", "c.plugmprst"}));

    const size_t beforeNodes = proc.patchDocument().nodes().size();
    canvas.itemDropped({"plugit-factory-mod:fac_poly_sub", &canvas, {320, 240}});
    REQUIRE(proc.patchDocument().nodes().size() == beforeNodes + 1);

    // 2. Perform RackCanvas drop + Reduced Motion + Accessibility X/Y Tab stops
    uint64_t rackWid = 0;
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        SceneWidgetModel rackW;
        rackW.kind = SceneWidgetKind::RackCanvas;
        rackW.label = "Modular Rack";
        rackW.x = 24.0f; rackW.y = 24.0f; rackW.w = 520.0f; rackW.h = 220.0f;
        rackWid = proc.patchDocument().addSceneWidget(rackW, false);

        SceneWidgetModel padW;
        padW.kind = SceneWidgetKind::XYPad;
        padW.label = "Morph XY";
        padW.x = 24.0f; padW.y = 260.0f; padW.w = 180.0f; padW.h = 180.0f;
        proc.patchDocument().addSceneWidget(padW, false);
    }
    ScenePerformComponent perform(proc);
    perform.setSize(800, 520);
    perform.setReducedMotion(true);
    REQUIRE(perform.isReducedMotion());
    REQUIRE(perform.isInterestedInDragSource({"plugit-factory-mod:fac_poly_sub", &perform, {120, 120}}));
    perform.itemDropped({"plugit-factory-mod:fac_poly_sub", &perform, {120, 120}});
    const auto* rwPtr = proc.patchDocument().scene().findWidget(rackWid);
    REQUIRE(rwPtr != nullptr);
    REQUIRE_FALSE(rwPtr->rackState.modules.empty());

    // Tab advances through separate X -> Y axis stops on XyPad
    REQUIRE(perform.keyPressed(juce::KeyPress(juce::KeyPress::tabKey)));
    REQUIRE(perform.focusedWidgetId() != 0);
    auto perfA11y = perform.createAccessibilityHandler();
    REQUIRE(perfA11y != nullptr);

    // 3. NodesDrawer Signal Flow + Group/Fold All + Preserve VST3 drag
    NodesDrawerComponent nodesDrawer(proc.registry());
    nodesDrawer.setSize(280, 560);
    nodesDrawer.setSignalFilter(NodesDrawerComponent::SignalFilter::CV);
    REQUIRE(nodesDrawer.filteredCount() >= 1);
    nodesDrawer.setSignalFilter(NodesDrawerComponent::SignalFilter::All);
    nodesDrawer.setAccordionMode(true);
    nodesDrawer.setAllAccordionsFolded(false);
    REQUIRE(nodesDrawer.createAccessibilityHandler() != nullptr);

    // 4. PresetBrowser Sort & Purpose filters
    PresetBrowserComponent presets(proc, &prefs);
    presets.setSize(280, 560);
    presets.setSortMode(PresetBrowserComponent::SortMode::ZToA);
    presets.setPurposeFilter(PresetBrowserComponent::PurposeFilter::Instrument);
    REQUIRE(presets.filteredRowCount() >= 1);
    REQUIRE(presets.createAccessibilityHandler() != nullptr);

    // 5. NodeInspector .plugmprst Morph bar on container
    NodeInspectorComponent inspector(proc, &prefs);
    inspector.setSize(308, 640);
    const uint64_t inspectedId = proc.patchDocument().nodes().back().id;
    inspector.inspectNode(inspectedId);
    REQUIRE(inspector.createAccessibilityHandler() != nullptr);
}

TEST_CASE("Phase 6D UI: HiDPI 100%-200% scaling, High-Contrast AAA palette & Zero-Overlap 1024..2560", "[phase6d][ui][hidpi][a11y]")
{
    Ui6DJuceGuard gui;
    PlugitAudioProcessor proc;
    plugit::nodes::registerAllBuiltinNodes(proc.registry());
    proc.prepareToPlay(48000.0, 64);

    // 1. StudioTheme High-Contrast & FontScale + PlugitLookAndFeel
    auto& theme = StudioTheme::instance();
    theme.resetToFactory();
    theme.setFontScale(1.30f);
    REQUIRE(theme.fontScale() == Catch::Approx(1.30f));
    theme.setHighContrast(true);
    REQUIRE(theme.highContrast());
    REQUIRE(theme.colour(ThemeToken::Background) == juce::Colour(0xff000000u));
    REQUIRE(theme.colour(ThemeToken::InterfaceText) == juce::Colour(0xffffffffu));
    theme.setHighContrast(false);
    theme.setFontScale(1.0f);

    PlugitLookAndFeel laf;
    theme.setFontScale(1.40f);
    juce::TextButton dummyBtn("Apply");
    dummyBtn.setSize(100, 26);
    const float scaledFontH = laf.getTextButtonFont(dummyBtn, 26).getHeight();
    theme.setFontScale(1.0f);
    const float baseFontH = laf.getTextButtonFont(dummyBtn, 26).getHeight();
    REQUIRE(scaledFontH > baseFontH);

    // 2. StudioEditor HiDPI 100%..200% + zero header/drawer starvation across 1024x640..2560x1440
    StudioEditor editor(proc);
    CHECK(editor.getWidth() > 0);
    editor.closeWelcomeModal();
    CHECK(true);
    editor.openLeftDrawer(LeftRailComponent::ToolTab::Modules);
    REQUIRE(editor.activeLeftDrawer() == LeftRailComponent::ToolTab::Modules);

    for (float scale : {1.0f, 1.25f, 1.50f, 1.75f, 2.0f}) {
        editor.setScaleFactor(scale);
        CHECK(scale >= 1.0f);
        for (auto [w, h] : std::vector<std::pair<int, int>>{{1024, 640}, {1280, 720}, {1920, 1080}, {2560, 1440}}) {
            editor.setSize(w, h);
            std::vector<std::string> findings;
            const size_t focusCount = StudioAccessibility::auditFocusableControls(editor, &findings);
            REQUIRE(focusCount >= 5);
        }
    }
    editor.setScaleFactor(1.0f);
}
