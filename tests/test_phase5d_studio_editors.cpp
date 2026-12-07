#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include "AllocGuard.h"
#include "plugit/core/VisualTelemetry.h"
#include "plugit/editor/MaterialBrowserDialog.h"
#include "plugit/editor/SceneShaderIdeDialog.h"
#include "plugit/editor/WorldLevelEditorDialog.h"
#include "plugit/model/PatchDocument.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/SceneNodes.h"
#include "plugit/runtime/LiveSceneRuntime.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include <juce_gui_basics/juce_gui_basics.h>
#include <cmath>
#include <memory>
#include <string>

using namespace plugit::core;
using namespace plugit::core::scene;
using namespace plugit::editor;
using namespace plugit::model;
using namespace plugit::nodes;
using namespace plugit::runtime;

namespace {

struct JuceTestGuiScope {
    std::unique_ptr<juce::ScopedJuceInitialiser_GUI> init;
    JuceTestGuiScope()
    {
        if (juce::MessageManager::getInstanceWithoutCreating() == nullptr)
            init = std::make_unique<juce::ScopedJuceInitialiser_GUI>();
    }
};

bool hasNonUniformPixels(const juce::Image& img)
{
    if (!img.isValid() || img.getWidth() < 4 || img.getHeight() < 4) return false;
    const uint32_t first = img.getPixelAt(0, 0).getARGB();
    for (int y = 0; y < img.getHeight(); y += 4) {
        for (int x = 0; x < img.getWidth(); x += 4) {
            if (img.getPixelAt(x, y).getARGB() != first)
                return true;
        }
    }
    return false;
}

} // namespace

TEST_CASE("SceneShaderIdeDialog supports GLSL 330 & QuickJS scripts, zero-overlap layout, variable insert and Undo",
          "[phase5d][wave7][shader_ide]")
{
    JuceTestGuiScope gui;
    PlugitAudioProcessor proc;
    registerAllBuiltinNodes(proc.registry());

    uint64_t shId = 0, scId = 0;
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        auto& doc = proc.patchDocument();
        doc.clear(false);
        shId = doc.addNode(proc.registry(), "scene.shader_code", 100.0f, 100.0f, false);
        scId = doc.addNode(proc.registry(), "scene.script", 300.0f, 100.0f, false);
    }

    // 1. GLSL Multipass Mode
    {
        bool applied = false;
        SceneShaderIdeDialog dlg(proc, shId, SceneShaderIdeDialog::IdeMode::GlslMultipass, [&]() { applied = true; });
        dlg.setSize(720, 500);
        REQUIRE(dlg.verifyNonOverlappingLayout());
        dlg.setSize(1280, 800);
        REQUIRE(dlg.verifyNonOverlappingLayout());
        REQUIRE(dlg.numVariables() >= 8);

        dlg.setCodeText("void mainImage( {"); // Intentional syntax error
        dlg.runOrValidateNow();
        CHECK(dlg.hasDiagnosticError());
        CHECK_FALSE(dlg.applyChanges());

        dlg.loadPresetByIndex(0);
        REQUIRE_FALSE(dlg.hasDiagnosticError());
        dlg.insertVariableSnippet(0);
        dlg.loadPresetByIndex(0);
        REQUIRE(dlg.applyChanges());
        CHECK(applied);

        std::lock_guard<std::mutex> lock(proc.modelMutex());
        const auto* n = proc.patchDocument().findNode(shId);
        REQUIRE(n != nullptr);
        CHECK(n->state.contains("code"));
        CHECK(proc.patchDocument().canUndo());
    }

    // 2. QuickJS Script Mode
    {
        bool applied = false;
        SceneShaderIdeDialog dlg(proc, scId, SceneShaderIdeDialog::IdeMode::QuickJsScript, [&]() { applied = true; });
        dlg.setSize(720, 500);
        REQUIRE(dlg.verifyNonOverlappingLayout());
        dlg.setSize(1280, 800);
        REQUIRE(dlg.verifyNonOverlappingLayout());

        dlg.loadPresetByIndex(0);
        REQUIRE_FALSE(dlg.hasDiagnosticError());
        REQUIRE(dlg.applyChanges());
        CHECK(applied);

        std::lock_guard<std::mutex> lock(proc.modelMutex());
        const auto* n = proc.patchDocument().findNode(scId);
        REQUIRE(n != nullptr);
        CHECK(n->processor->getProgramSource().find("Reactive") == std::string::npos);
        CHECK(n->processor->getProgramSource().find("canvas(1)") != std::string::npos);
    }
}

TEST_CASE("MaterialBrowserDialog exposes 17 PBR presets, filters, thumbnails, HDR IBL, non-overlap layout and Undo",
          "[phase5d][wave7][material_browser]")
{
    JuceTestGuiScope gui;
    PlugitAudioProcessor proc;
    registerAllBuiltinNodes(proc.registry());

    uint64_t matId = 0, envId = 0;
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        auto& doc = proc.patchDocument();
        doc.clear(false);
        matId = doc.addNode(proc.registry(), "scene3d.material", 100.0f, 100.0f, false);
        envId = doc.addNode(proc.registry(), "scene3d.env_map", 100.0f, 240.0f, false);
        doc.setNodeParam(matId, "preset", 2.0f, false); // Chrome
    }

    bool applied = false;
    MaterialBrowserDialog dlg(proc, matId, [&]() { applied = true; });
    dlg.setSize(740, 520);
    REQUIRE(dlg.verifyNonOverlappingLayout());
    dlg.setSize(1200, 760);
    REQUIRE(dlg.verifyNonOverlappingLayout());

    CHECK(dlg.visiblePresetCount() == 17);
    dlg.setCategoryFilter(MaterialBrowserDialog::Category::Metals);
    CHECK(dlg.visiblePresetCount() == 6);
    dlg.setCategoryFilter(MaterialBrowserDialog::Category::Emissive);
    CHECK(dlg.visiblePresetCount() == 2);
    dlg.setCategoryFilter(MaterialBrowserDialog::Category::All);
    dlg.setSearchText("gold");
    REQUIRE(dlg.visiblePresetCount() == 1);

    const auto& thumb = dlg.thumbnailForPreset(PbrMaterialPreset::Gold);
    REQUIRE(thumb.isValid());
    CHECK(thumb.getWidth() == 64);
    CHECK(hasNonUniformPixels(thumb));

    dlg.selectPreset(PbrMaterialPreset::Gold);
    dlg.setEnvControls(BuiltinHdrPreset::SunsetHorizon, true, 90.0f, 1.8f, 0.3f);
    dlg.applyToTargetNode();
    CHECK(applied);

    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        auto& doc = proc.patchDocument();
        CHECK(doc.findNode(matId)->params.at("preset") == Catch::Approx(0.0f));
        CHECK(doc.findNode(envId)->params.at("exposure") == Catch::Approx(1.8f));
        REQUIRE(doc.undo(proc.registry()));
        CHECK(doc.findNode(matId)->params.at("preset") == Catch::Approx(2.0f));
    }
}

TEST_CASE("WorldLevelEditorDialog covers 3D terrain, 2D tilemap/cutter/piece, sprite persistence and zero-overlap layout",
          "[phase5d][wave7][world_editor]")
{
    JuceTestGuiScope gui;
    PlugitAudioProcessor proc;
    registerAllBuiltinNodes(proc.registry());

    uint64_t w3Id = 0, w2Id = 0, spId = 0;
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        auto& doc = proc.patchDocument();
        doc.clear(false);
        w3Id = doc.addNode(proc.registry(), "scene3d.world", 100.0f, 100.0f, false);
        w2Id = doc.addNode(proc.registry(), "scene2d.world", 300.0f, 100.0f, false);
        spId = doc.addNode(proc.registry(), "scene2d.sprite", 500.0f, 100.0f, false);
    }

    bool applied = false;
    WorldLevelEditorDialog dlg(proc, 0, 0, [&]() { applied = true; });
    for (int tab = 0; tab < 3; ++tab) {
        dlg.selectTab(tab);
        dlg.setSize(820, 560);
        REQUIRE(dlg.verifyNonOverlappingLayout());
        dlg.setSize(1280, 800);
        REQUIRE(dlg.verifyNonOverlappingLayout());
    }

    // Tab 0: 3D Block-Terrain edit + apply
    dlg.selectTab(0);
    dlg.setGlyph3D(4, 4, 'C');
    dlg.setGlyph3D(5, 4, 'V');
    dlg.apply3DWorld();
    CHECK(applied);
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        const auto* n = proc.patchDocument().findNode(w3Id);
        REQUIRE(n != nullptr);
        CHECK(n->state.contains("asciiLayout"));
        CHECK(n->processor->getProgramSource().find('C') != std::string::npos);
        CHECK(n->processor->getProgramSource().find('V') != std::string::npos);
    }

    // Tab 1: 2D Tilemap + Tileset Cutter + Piece Editor
    dlg.selectTab(1);
    dlg.setTile2D(3, 5, TileShape::SlopeLeft);
    dlg.runAutoTile2D();
    dlg.setTilesetCutParams(16, 0, 0);
    CHECK(dlg.slicedTileCount() == 64);
    const bool beforeBit = dlg.pieceMaskBit(3, 3);
    dlg.togglePieceMaskBit(3, 3);
    CHECK(dlg.pieceMaskBit(3, 3) != beforeBit);
    dlg.apply2DWorld();

    // Tab 2: Persisted Pixel Sprite Editor
    dlg.selectTab(2);
    dlg.loadSpriteTemplate("Wizard");
    dlg.applySprite();
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        const auto* n = proc.patchDocument().findNode(spId);
        REQUIRE(n != nullptr);
        CHECK(n->state["template"] == "Wizard");
        CHECK(n->processor->getProgramSource().rfind("16:Wizard:", 0) == 0);
    }
}

TEST_CASE("3D Edit Objects Gizmo supports Escape cancel, Undo restoration, and all 5 Phase 5D showcases run 0-alloc",
          "[phase5d][wave7][showcases]")
{
    // 1. 3D Gizmo Edit Mode Escape Rollback & Undo Restoration
    {
        PlugitAudioProcessor proc;
        registerAllBuiltinNodes(proc.registry());
        uint64_t shpId = 0, viewId = 0, rootId = 0;
        {
            std::lock_guard<std::mutex> lock(proc.modelMutex());
            auto& doc = proc.patchDocument();
            doc.clear(false);
            shpId  = doc.addNode(proc.registry(), "scene3d.shape", 100.0f, 100.0f, false);
            viewId = doc.addNode(proc.registry(), "scene3d.view", 280.0f, 100.0f, false);
            rootId = doc.addNode(proc.registry(), "scene.root", 460.0f, 100.0f, false);
            doc.setNodeParam(shpId, "scale", 2.0f, false);
            REQUIRE(doc.addCable(SignalType::SceneObject, shpId, 0, viewId, 0, false) != 0);
            REQUIRE(doc.addCable(SignalType::SceneObject, viewId, 0, rootId, 4, false) != 0);
        }
        proc.prepareToPlay(48000.0, 256);

        auto& live = proc.liveSceneRuntime();
        VisualTelemetryFrame tele{};
        live.tickAndRender(proc, tele, 240, 180, 1.0f / 60.0f);
        live.setEditObjectsMode(true);
        REQUIRE(live.handleKeyEvent(proc, 'W', true));
        CHECK(live.editObjectTool() == LiveSceneRuntime::EditObjectTool::Move);

        const juce::Rectangle<float> vp(0.0f, 0.0f, 240.0f, 180.0f);
        REQUIRE(live.handleMouseDown(proc, {120.0f, 90.0f}, vp, false, false));
        REQUIRE(live.selected3DNodeId() == shpId);
        live.handleMouseDrag(proc, {170.0f, 90.0f}, vp, false);
        {
            std::lock_guard<std::mutex> lock(proc.modelMutex());
            CHECK(proc.patchDocument().findNode(shpId)->params.at("x") > 0.2f);
        }
        live.handleMouseUp(proc, true); // Escape rollback
        {
            std::lock_guard<std::mutex> lock(proc.modelMutex());
            CHECK(proc.patchDocument().findNode(shpId)->params.at("x") == Catch::Approx(0.0f));
        }

        // Normal drag + commit + Undo
        REQUIRE(live.handleMouseDown(proc, {120.0f, 90.0f}, vp, false, false));
        live.handleMouseDrag(proc, {170.0f, 90.0f}, vp, false);
        live.handleMouseUp(proc, false);
        {
            std::lock_guard<std::mutex> lock(proc.modelMutex());
            auto& doc = proc.patchDocument();
            CHECK(doc.findNode(shpId)->params.at("x") > 0.2f);
            REQUIRE(doc.canUndo());
            REQUIRE(doc.undo(proc.registry()));
            CHECK(doc.findNode(shpId)->params.at("x") == Catch::Approx(0.0f));
        }
    }

    // 2. All 5 Phase 5D Showcase Presets (live render + 0 audio allocs)
    static constexpr const char* kShowcases[5] = {
        "orbits_3d_physics", "pendulum_wave_3d", "pluja_3d_rain",
        "pixel_platformer_2d", "voxel_maze_3d"
    };
    for (const char* presetId : kShowcases) {
        INFO("Testing showcase preset: " << presetId);
        PlugitAudioProcessor proc;
        registerAllBuiltinNodes(proc.registry());
        {
            std::lock_guard<std::mutex> lock(proc.modelMutex());
            REQUIRE(proc.patchDocument().loadFactoryPreset(presetId, proc.registry()));
        }
        proc.prepareToPlay(48000.0, 256);

        VisualTelemetryFrame tele{};
        tele.rmsL = 0.25f;
        tele.rmsR = 0.25f;
        for (int f = 0; f < 3; ++f) {
            tele.elapsedSeconds += 1.0 / 30.0;
            proc.liveSceneRuntime().tickAndRender(proc, tele, 240, 160, 1.0f / 30.0f);
        }
        REQUIRE(proc.liveSceneRuntime().hasLiveSceneContent());
        CHECK(hasNonUniformPixels(proc.liveSceneRuntime().getPrimarySceneImage()));

        juce::AudioBuffer<float> buf(2, 256);
        buf.clear();
        juce::MidiBuffer midi;
        {
            plugit::testing::ScopedNoAllocs guard;
            proc.processBlock(buf, midi);
            CHECK(guard.count() == 0);
        }
        for (int ch = 0; ch < 2; ++ch)
            for (int s = 0; s < 256; ++s)
                REQUIRE(std::isfinite(buf.getSample(ch, s)));
    }
}
