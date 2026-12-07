#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include <juce_events/juce_events.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include "AllocGuard.h"
#include "plugit/core/VisualTelemetry.h"
#include "plugit/core/scene/GameWorldEngine.h"
#include "plugit/core/scene/SceneGraphTypes.h"
#include "plugit/core/scene/SceneScriptEngine.h"
#include "plugit/editor/MaterialBrowserDialog.h"
#include "plugit/editor/WorldLevelEditorDialog.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/SceneNodes.h"
#include "plugit/runtime/LiveSceneRuntime.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include <array>
#include <atomic>
#include <filesystem>
#include <memory>
#include <string>

using namespace plugit;

namespace {

struct OptionalJuceGuiGuard {
    std::unique_ptr<juce::ScopedJuceInitialiser_GUI> init;
    OptionalJuceGuiGuard()
    {
        if (juce::MessageManager::getInstanceWithoutCreating() == nullptr)
            init = std::make_unique<juce::ScopedJuceInitialiser_GUI>();
    }
};

} // namespace

TEST_CASE("Wave 6: QuickJS onStart/onTick/onInput, cv, note, gamepad, view3d & save.game disk persistence",
          "[wave6][quickjs][save]")
{
    const auto tmpSave = (std::filesystem::temp_directory_path() / "plugit_wave6_save_slots.json").string();
    std::error_code ec;
    std::filesystem::remove(tmpSave, ec);

    {
        core::scene::SceneScriptEngine eng;
        eng.setSaveFilePath(tmpSave);
        eng.setInputParam(1, 0.35f);

        core::scene::GamepadSnapshot gp{};
        gp.connected = true;
        gp.leftX = 0.65f;
        gp.buttonMask = 1u;
        eng.setGamepadSnapshot(0, gp);

        constexpr std::string_view kJs = R"JS(
            const c1 = canvas(1).size(640, 360);
            const v3 = c1.view3d(20, 20, 300, 200, "v3");
            v3.sphere({ x: 1, y: 2, z: 3, r: 0.5, metal: 0.9, rough: 0.1, color: "#22d3ee" });
            onStart(() => {
                const p = cv(1);
                const g = gamepad(0);
                cv(1, p + g.leftX);
                note(64, 110);
                save.game().slot(1).set("score", 420);
                save.game().slot(1).set("level", 3);
            });
            onTick((dt, t) => {
                cv(2, cv(2) + dt);
            });
            onInput((evt) => {
                if (evt.down) cv(3, evt.key);
            });
        )JS";

        std::atomic<bool> abortFlag{false};
        REQUIRE(eng.executeScript(kJs, 0.25, 1500, abortFlag));
        REQUIRE(eng.lastError().empty());

        // onStart ran cleanly
        REQUIRE(eng.readOutput(1) == Catch::Approx(1.0f).margin(1e-4f));
        const auto notes = eng.drainPendingNotes();
        REQUIRE(notes.size() == 1);
        REQUIRE(notes[0].note == 64);
        REQUIRE(notes[0].velocity == 110);

        // view3d retained 3D sphere attached to canvas element
        const auto* v3Elem = eng.canvas(1).findByTag("v3");
        REQUIRE(v3Elem != nullptr);
        REQUIRE(v3Elem->scene3dPrims.size() == 1);
        REQUIRE(v3Elem->scene3dPrims[0].kind == "sphere");
        REQUIRE(v3Elem->scene3dPrims[0].y == Catch::Approx(2.0f));

        // onTick and onInput fire cleanly
        eng.stepTick(0.25f);
        eng.stepTick(0.25f);
        REQUIRE(eng.readOutput(2) >= 0.45f);
        REQUIRE(eng.dispatchInputEvent("keyDown", 65, 0.0f, 0.0f, true));
        REQUIRE(eng.readOutput(3) == Catch::Approx(65.0f));
    }

    // Fresh engine instance reloads persisted JSON save slots from disk
    {
        core::scene::SceneScriptEngine reloaded;
        reloaded.setSaveFilePath(tmpSave);
        REQUIRE(reloaded.loadGameSlot(1, "score") == Catch::Approx(420.0));
        REQUIRE(reloaded.loadGameSlot(1, "level") == Catch::Approx(3.0));
    }

    std::filesystem::remove(tmpSave, ec);
}

TEST_CASE("Wave 6: MaterialBrowserDialog full PBR/IBL persistence, LiveSceneRuntime envPreset & .plugmat round-trip",
          "[wave6][material][ibl]")
{
    OptionalJuceGuiGuard gui;

    runtime::PlugitAudioProcessor proc;
    nodes::registerAllBuiltinNodes(proc.registry());

    uint64_t matId = 0, envId = 0, shapeId = 0, viewId = 0, rootId = 0;
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        auto& doc = proc.patchDocument();
        doc.clear(false);
        matId   = doc.addNode(proc.registry(), "scene3d.material", 80,  80, false);
        envId   = doc.addNode(proc.registry(), "scene3d.env_map",  80, 200, false);
        shapeId = doc.addNode(proc.registry(), "scene3d.shape",   260,  80, false);
        viewId  = doc.addNode(proc.registry(), "scene3d.view",    440, 120, false);
        rootId  = doc.addNode(proc.registry(), "scene.root",      620, 120, false);
        REQUIRE(doc.addCable(core::SignalType::SceneMaterial, matId,   0, shapeId, 0, false) != 0);
        REQUIRE(doc.addCable(core::SignalType::SceneObject,   shapeId, 0, viewId,  0, false) != 0);
        REQUIRE(doc.addCable(core::SignalType::SceneObject,   envId,   0, viewId,  2, false) != 0);
        REQUIRE(doc.addCable(core::SignalType::SceneObject,   viewId,  0, rootId,  4, false) != 0);
    }

    proc.prepareToPlay(48000.0, 256);

    editor::MaterialBrowserDialog dlg(proc, matId, {});
    dlg.setSize(940, 620);
    REQUIRE(dlg.verifyNonOverlappingLayout());

    dlg.selectPreset(core::scene::PbrMaterialPreset::Ceramic);
    dlg.setEnvControls(core::scene::BuiltinHdrPreset::MidnightNeon, false, 145.0f, 2.2f, 0.35f);
    dlg.applyToTargetNode();

    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        const auto* matNode = proc.patchDocument().findNode(matId);
        const auto* envNode = proc.patchDocument().findNode(envId);
        REQUIRE(matNode != nullptr);
        REQUIRE(envNode != nullptr);
        REQUIRE(matNode->params.at("clearcoat") == Catch::Approx(0.75f).margin(0.05f));
        REQUIRE(envNode->params.at("preset") == Catch::Approx(static_cast<float>(core::scene::BuiltinHdrPreset::MidnightNeon)));
        REQUIRE(envNode->params.at("showBackdrop") == Catch::Approx(0.0f));
    }

    core::VisualTelemetryFrame tele{};
    proc.liveSceneRuntime().setPausedWhenHidden(false);
    proc.liveSceneRuntime().tickAndRender(proc, tele, 240, 160, 1.0f / 30.0f);
    REQUIRE(proc.liveSceneRuntime().lastPacket().envPreset == core::scene::BuiltinHdrPreset::MidnightNeon);
    REQUIRE_FALSE(proc.liveSceneRuntime().lastPacket().showEnvBackdrop);

    // Save .plugmat file and reload into a clean dialog
    const juce::File tmpMat = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("plugit_wave6_test.plugmat");
    tmpMat.deleteFile();
    REQUIRE(dlg.saveCustomPresetToFile(tmpMat));

    editor::MaterialBrowserDialog dlgReload(proc, 0, {});
    dlgReload.setSize(940, 620);
    REQUIRE(dlgReload.loadCustomPresetFromFile(tmpMat));
    REQUIRE(dlgReload.selectedPreset() == core::scene::PbrMaterialPreset::Ceramic);
    REQUIRE(dlgReload.selectedEnvPreset() == core::scene::BuiltinHdrPreset::MidnightNeon);
    REQUIRE_FALSE(dlgReload.isBackdropShown());
    tmpMat.deleteFile();
}

TEST_CASE("Wave 6: WorldLevelEditorDialog Heights 1..9, 2D Tilemap & Multi-Frame Sprite persistence & Game event outputs",
          "[wave6][worlds][sprite][events]")
{
    OptionalJuceGuiGuard gui;

    // 1. 3D ASCII Heights 1..9 generate stepped heights
    {
        core::scene::World3DBlockMapDesc hMap;
        hMap.asciiLayout = "19\n..\n";
        const auto built = core::scene::World3DGameSim::buildFromAscii(hMap, 2.0f);
        REQUIRE(built.staticColliders.size() == 2);
        REQUIRE(built.staticColliders[0].halfExtents.y == Catch::Approx(0.5f));  // digit '1' -> 2 * 0.5 * 1 / 2 = 0.5
        REQUIRE(built.staticColliders[1].halfExtents.y == Catch::Approx(4.5f));  // digit '9' -> 2 * 0.5 * 9 / 2 = 4.5
    }

    // 2. 2D Tilemap + Piece Mask + Multi-Frame Sprite persist across dialogs
    runtime::PlugitAudioProcessor proc;
    nodes::registerAllBuiltinNodes(proc.registry());

    uint64_t world2dId = 0, spriteId = 0, world3dId = 0;
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        auto& doc = proc.patchDocument();
        doc.clear(false);
        world3dId = doc.addNode(proc.registry(), "scene3d.world", 80, 80, false);
        world2dId = doc.addNode(proc.registry(), "scene2d.world", 80, 200, false);
        spriteId  = doc.addNode(proc.registry(), "scene2d.sprite", 80, 320, false);
    }

    editor::WorldLevelEditorDialog ed1(proc, 0, 0, {});
    ed1.setSize(980, 650);
    REQUIRE(ed1.verifyNonOverlappingLayout());
    ed1.setHeightBrush3D(7);
    ed1.setGlyph3D(3, 3, '7');
    REQUIRE(ed1.asciiLayout3D().find('7') != std::string::npos);

    ed1.selectTab(1);
    REQUIRE(ed1.verifyNonOverlappingLayout());
    ed1.setTile2D(5, 4, core::scene::TileShape::SlopeLeft);
    ed1.togglePieceMaskBit(3, 2);
    ed1.apply2DWorld();

    ed1.selectTab(2);
    REQUIRE(ed1.verifyNonOverlappingLayout());
    ed1.selectSpriteFrame(1);
    const_cast<core::scene::PixelSpriteEngine&>(ed1.spriteEngine()).setPixel(2, 2, 0xffef4444u);
    ed1.applySprite();

    editor::WorldLevelEditorDialog ed2(proc, 0, 1, {});
    ed2.setSize(980, 650);
    REQUIRE(ed2.tile2DAt(5, 4) == core::scene::TileShape::SlopeLeft);
    REQUIRE_FALSE(ed2.pieceMaskBit(3, 2)); // toggled off from default 1
    ed2.selectSpriteFrame(1);
    REQUIRE(ed2.spriteEngine().getPixel(2, 2) == 0xffef4444u);

    // 3. Game node live scoreOut & eventOut Data Bang execute with zero allocs
    auto char2d = proc.registry().create("scene2d.character");
    REQUIRE(char2d != nullptr);
    auto* sn = dynamic_cast<nodes::SceneGraphNodeBase*>(char2d.get());
    REQUIRE(sn != nullptr);
    char2d->prepare(48000.0, core::kSubBlockSize);
    sn->publishGameState(350.0f, 1u);

    std::array<float, core::kSubBlockSize> zeroIn{}, scoreOut{};
    std::array<core::DataAtom, 4> objData{}, evData{};
    size_t objCnt = 0, evCnt = 0;
    core::PortView inP[2] = {
        {core::SignalType::CV, zeroIn},
        {core::SignalType::CV, zeroIn}
    };
    core::PortView outP[3] = {
        {core::SignalType::SceneObject, {}, {}, nullptr, objData, &objCnt},
        {core::SignalType::CV, scoreOut},
        {core::SignalType::Data, {}, {}, nullptr, evData, &evCnt}
    };
    {
        plugit::testing::ScopedNoAllocs guard;
        core::ProcessContext ctx{48000.0, core::kSubBlockSize};
        char2d->processSubBlock(ctx, inP, outP);
        REQUIRE(guard.count() == 0);
    }
    REQUIRE(scoreOut[0] == Catch::Approx(350.0f));
    REQUIRE(evCnt == 1);
    REQUIRE(evData[0].kind == core::DataAtom::Kind::Bang);
    REQUIRE(evData[0].numericValue == Catch::Approx(1.0));
}
