#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include "AllocGuard.h"
#include "plugit/core/VisualTelemetry.h"
#include "plugit/model/PatchDocument.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/runtime/LiveScene2DRenderer.h"
#include "plugit/runtime/LiveSceneRuntime.h"
#include "plugit/runtime/LiveSceneZones.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include "plugit/runtime/XInputGamepadPoller.h"
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

using namespace plugit::core;
using namespace plugit::core::scene;
using namespace plugit::model;
using namespace plugit::nodes;
using namespace plugit::runtime;

namespace {

uint64_t imagePixelChecksum(const juce::Image& img)
{
    if (!img.isValid())
        return 0;
    uint64_t acc = 0x9e3779b97f4a7c15ull;
    const int w = img.getWidth();
    const int h = img.getHeight();
    const int stepX = 4;
    const int stepY = 4;
    for (int y = 0; y < h; y += stepY) {
        for (int x = 0; x < w; x += stepX) {
            const uint32_t argb = img.getPixelAt(x, y).getARGB();
            acc ^= static_cast<uint64_t>(argb) + 0x517cc1b727220a95ull + (acc << 6) + (acc >> 2);
        }
    }
    return acc;
}

} // namespace

TEST_CASE("LiveSceneRuntime executes Orbits 3D physics preset live with Jolt motion and 0 audio-thread allocs",
          "[phase5d][wave4][live_scene]")
{
    PlugitAudioProcessor proc;
    registerAllBuiltinNodes(proc.registry());
    uint64_t bodyNodeId = 0;
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        REQUIRE(proc.patchDocument().loadFactoryPreset("orbits_3d_physics", proc.registry()));
        for (const auto& n : proc.patchDocument().nodes()) {
            if (n.typeId == "scene3d.body") {
                bodyNodeId = n.id;
                break;
            }
        }
    }
    REQUIRE(bodyNodeId != 0);
    proc.prepareToPlay(48000.0, 256);

    VisualTelemetryFrame tele{};
    tele.rmsL = 0.25f;
    tele.rmsR = 0.25f;
    tele.elapsedSeconds = 0.0;

    auto& live = proc.liveSceneRuntime();
    live.setPausedWhenHidden(false);
    live.tickAndRender(proc, tele, 320, 240, 1.0f / 30.0f);

    REQUIRE(live.hasLiveSceneContent());
    REQUIRE(live.has3DContent());
    REQUIRE(proc.physicsWorld().bodyCount() >= 2);

    // Regression guard: Mat4::perspective must map [nearZ, farZ] to NDC [-1, +1]
    {
        const Mat4 proj = Mat4::perspective(50.0f, 4.0f / 3.0f, 0.05f, 200.0f);
        const auto ndcZFor = [&](float z) noexcept {
            const float clipZ = proj.m[10] * z + proj.m[14];
            const float clipW = proj.m[11] * z;
            return clipZ / clipW;
        };
        REQUIRE(ndcZFor(-0.05f) == Catch::Approx(-1.0f).margin(1e-4f));
        REQUIRE(ndcZFor(-200.0f) == Catch::Approx(1.0f).margin(1e-3f));
        REQUIRE(ndcZFor(-6.5f) > -1.0f);
        REQUIRE(ndcZFor(-6.5f) < 1.0f);
    }

    Vec3 p0{};
    Quat q0{};
    REQUIRE(proc.physicsWorld().getBodyTransform(bodyNodeId, p0, q0));

    const uint64_t firstHash = imagePixelChecksum(live.getPrimarySceneImage());
    REQUIRE(live.getPrimarySceneImage().isValid());
    REQUIRE(live.getPrimarySceneImage().getWidth() == 320);
    REQUIRE(live.getPrimarySceneImage().getHeight() == 240);

    for (int f = 0; f < 30; ++f) {
        tele.peakL = 0.2f + 0.02f * static_cast<float>(f % 10);
        tele.elapsedSeconds += 1.0 / 30.0;
        live.tickAndRender(proc, tele, 320, 240, 1.0f / 30.0f);
    }

    Vec3 p1{};
    Quat q1{};
    REQUIRE(proc.physicsWorld().getBodyTransform(bodyNodeId, p1, q1));
    REQUIRE((p1 - p0).length() > 0.05f);

    const uint64_t laterHash = imagePixelChecksum(live.getPrimarySceneImage());
    REQUIRE(laterHash != 0);
    REQUIRE(laterHash != firstHash);

    // Zero audio-thread heap allocations guarantee
    juce::AudioBuffer<float> buf(2, 256);
    buf.clear();
    juce::MidiBuffer midi;
    {
        plugit::testing::ScopedNoAllocs guard;
        proc.processBlock(buf, midi);
        REQUIRE(guard.count() == 0);
    }
    for (int ch = 0; ch < 2; ++ch) {
        for (int s = 0; s < 256; ++s)
            REQUIRE(std::isfinite(buf.getSample(ch, s)));
    }
}

TEST_CASE("LiveSceneRuntime evaluates composable Surface -> Material -> Shape -> Clones -> View -> Scene, Sphere Preview & Copy-as-Script",
          "[phase5d][wave4][surface]")
{
    PlugitAudioProcessor proc;
    registerAllBuiltinNodes(proc.registry());
    uint64_t surfId = 0, matId = 0, shapeId = 0, clonesId = 0, viewId = 0, rootId = 0;
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        auto& doc = proc.patchDocument();
        doc.clear(false);
        surfId   = doc.addNode(proc.registry(), "surface.noise",    60.0f, 60.0f, false);
        matId    = doc.addNode(proc.registry(), "scene3d.material", 240.0f, 60.0f, false);
        shapeId  = doc.addNode(proc.registry(), "scene3d.shape",    420.0f, 60.0f, false);
        clonesId = doc.addNode(proc.registry(), "scene3d.clones",   600.0f, 60.0f, false);
        viewId   = doc.addNode(proc.registry(), "scene3d.view",     780.0f, 60.0f, false);
        rootId   = doc.addNode(proc.registry(), "scene.root",       960.0f, 60.0f, false);

        REQUIRE(surfId != 0);
        REQUIRE(matId != 0);
        REQUIRE(shapeId != 0);
        REQUIRE(clonesId != 0);
        REQUIRE(viewId != 0);
        REQUIRE(rootId != 0);

        doc.setNodeParam(matId, "preset", 0.0f, false); // Gold
        doc.setNodeParam(clonesId, "count", 8.0f, false);
        doc.setNodeParam(clonesId, "pattern", 2.0f, false); // Circle

        REQUIRE(doc.addCable(SignalType::SceneSurface,  surfId,   0, matId,    0, false) != 0);
        REQUIRE(doc.addCable(SignalType::SceneMaterial, matId,    0, shapeId,  0, false) != 0);
        REQUIRE(doc.addCable(SignalType::SceneObject,   shapeId,  0, clonesId, 0, false) != 0);
        REQUIRE(doc.addCable(SignalType::SceneObject,   clonesId, 0, viewId,   0, false) != 0);
        REQUIRE(doc.addCable(SignalType::SceneObject,   viewId,   0, rootId,   4, false) != 0);
    }
    proc.prepareToPlay(48000.0, 256);

    auto surfOpt = LiveSceneRuntime::compileSurfaceForNode(proc.patchDocument(), matId);
    REQUIRE(surfOpt.has_value());
    REQUIRE(surfOpt->opCount >= 2);

    auto& live = proc.liveSceneRuntime();
    live.setPausedWhenHidden(false);
    const juce::Image sphere = live.renderMaterialSpherePreview(
        calibratedPbrPreset(PbrMaterialPreset::Gold), surfOpt, 96, 35.0f, 1.0f);
    REQUIRE(sphere.isValid());
    REQUIRE(sphere.getWidth() == 96);
    REQUIRE(sphere.getHeight() == 96);
    REQUIRE(imagePixelChecksum(sphere) != 0);

    VisualTelemetryFrame tele{};
    tele.elapsedSeconds = 0.1;
    live.tickAndRender(proc, tele, 240, 180, 1.0f / 30.0f);
    REQUIRE(live.hasLiveSceneContent());
    REQUIRE(live.has3DContent());
    REQUIRE(live.getSceneImage(rootId).isValid());

    const std::string js = LiveScene2DRenderer::copySubtreeAsScript(proc.patchDocument(), rootId);
    REQUIRE(js.find("scene(1)") != std::string::npos);
    REQUIRE(js.find("c.view3d") != std::string::npos);
}

TEST_CASE("LiveScene2DRenderer renders custom Knob sub-objects, SVG paths, Wave, GameMenu and World2D",
          "[phase5d][wave4][scene2d]")
{
    const auto menuItems = LiveScene2DRenderer::parseGameMenuSpec(
        "Resume\nMusic: 0 to 10 (8)\nMode: Fast / Quality");
    REQUIRE(menuItems.size() == 3);
    REQUIRE(menuItems[0].kind == LiveScene2DRenderer::GameMenuItem::Kind::Action);
    REQUIRE(menuItems[1].kind == LiveScene2DRenderer::GameMenuItem::Kind::Range);
    REQUIRE(menuItems[1].currentVal == Catch::Approx(8.0f));
    REQUIRE(menuItems[2].kind == LiveScene2DRenderer::GameMenuItem::Kind::Choice);
    REQUIRE(menuItems[2].choices.size() == 2);

    PlugitAudioProcessor proc;
    registerAllBuiltinNodes(proc.registry());
    uint64_t rootId = 0;
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        auto& doc = proc.patchDocument();
        doc.clear(false);
        const uint64_t oscId   = doc.addNode(proc.registry(), "osc.basic",       40.0f, 40.0f, false);
        const uint64_t rectId  = doc.addNode(proc.registry(), "scene.rect",      40.0f, 160.0f, false);
        const uint64_t knobId  = doc.addNode(proc.registry(), "scene.knob",      240.0f, 160.0f, false);
        const uint64_t pathId  = doc.addNode(proc.registry(), "scene.path",      240.0f, 280.0f, false);
        const uint64_t waveId  = doc.addNode(proc.registry(), "scene.wave",      240.0f, 40.0f, false);
        const uint64_t menuId  = doc.addNode(proc.registry(), "scene.game_menu", 240.0f, 400.0f, false);
        const uint64_t worldId = doc.addNode(proc.registry(), "scene2d.world",   240.0f, 520.0f, false);
        rootId = doc.addNode(proc.registry(), "scene.root", 520.0f, 200.0f, false);

        if (auto* pn = doc.findNode(pathId); pn && pn->processor) {
            std::string err;
            pn->processor->setProgramSource("M 0.1 0.1 L 0.9 0.1 L 0.5 0.9 Z", &err);
        }
        if (auto* mn = doc.findNode(menuId); mn && mn->processor) {
            std::string err;
            mn->processor->setProgramSource("Play\nVolume: 0 to 10 (7)\nTheme: Neon, Dusk", &err);
        }

        REQUIRE(doc.addCable(SignalType::Audio,       oscId,   0, waveId,  0, false) != 0);
        REQUIRE(doc.addCable(SignalType::SceneObject, rectId,  0, knobId,  0, false) != 0);
        REQUIRE(doc.addCable(SignalType::SceneObject, knobId,  4, rootId,  4, false) != 0);
        REQUIRE(doc.addCable(SignalType::SceneObject, pathId,  0, rootId,  4, false) != 0);
        REQUIRE(doc.addCable(SignalType::SceneObject, waveId,  0, rootId,  4, false) != 0);
        REQUIRE(doc.addCable(SignalType::SceneObject, menuId,  4, rootId,  4, false) != 0);
        REQUIRE(doc.addCable(SignalType::SceneObject, worldId, 0, rootId,  4, false) != 0);
    }
    proc.prepareToPlay(48000.0, 256);

    VisualTelemetryFrame tele{};
    tele.elapsedSeconds = 0.2;
    for (size_t i = 0; i < tele.waveformSamples.size(); ++i)
        tele.waveformSamples[i] = 0.6f * std::sin(static_cast<float>(i) * 0.25f);
    for (size_t i = 0; i < tele.spectrumBins.size(); ++i)
        tele.spectrumBins[i] = 0.4f;

    auto& live = proc.liveSceneRuntime();
    live.setPausedWhenHidden(false);
    live.tickAndRender(proc, tele, 256, 192, 1.0f / 60.0f);

    REQUIRE(live.hasLiveSceneContent());
    const auto& img = live.getSceneImage(rootId);
    REQUIRE(img.isValid());
    REQUIRE(imagePixelChecksum(img) != 0);
}

TEST_CASE("LiveSceneZones enforces 8 zone types, Ring hole pass-through, Shift precision, Radio, Glissando, Silent Set & Edit Zones",
          "[phase5d][wave4][zones]")
{
    LiveSceneZones zones;
    const char* kZonesJson = R"([
        {"name":"Sl",   "type":"slider", "shape":"rect",   "x":0.05,"y":0.70,"w":0.20,"h":0.25,"vertical":true,"default":0.5,"min":0,"max":1},
        {"name":"Kn",   "type":"knob",   "shape":"circle", "x":0.30,"y":0.70,"w":0.15,"h":0.20,"default":0.25,"min":0,"max":100},
        {"name":"Btn",  "type":"button", "shape":"rect",   "x":0.50,"y":0.75,"w":0.12,"h":0.12},
        {"name":"Tog",  "type":"toggle", "shape":"rect",   "x":0.66,"y":0.75,"w":0.12,"h":0.12,"default":0},
        {"name":"XY",   "type":"xy",     "shape":"rect",   "x":0.05,"y":0.35,"w":0.25,"h":0.25},
        {"name":"Ring", "type":"knob",   "shape":"ring",   "x":0.40,"y":0.40,"w":0.20,"h":0.20,"innerRatio":0.6},
        {"name":"RadA", "type":"radio",  "shape":"rect",   "x":0.70,"y":0.50,"w":0.10,"h":0.10,"group":"mode","default":1},
        {"name":"RadB", "type":"radio",  "shape":"rect",   "x":0.82,"y":0.50,"w":0.10,"h":0.10,"group":"mode","default":0},
        {"name":"Rot",  "type":"rotate", "shape":"circle", "x":0.55,"y":0.05,"w":0.15,"h":0.15},
        {"name":"Drag", "type":"drag",   "shape":"rect",   "x":0.74,"y":0.05,"w":0.18,"h":0.15},
        {"name":"Pad1", "type":"button", "shape":"rect",   "x":0.10,"y":0.05,"w":0.20,"h":0.15,"glissandoGroup":"keys"},
        {"name":"Pad2", "type":"button", "shape":"rect",   "x":0.32,"y":0.05,"w":0.20,"h":0.15,"glissandoGroup":"keys"}
    ])";

    std::string err;
    REQUIRE(zones.parseZonesJson(kZonesJson, err));
    REQUIRE(err.empty());
    REQUIRE(zones.zones().size() == 12);

    // Ring hole pass-through: center (0.50, 0.50) must return -1, outer edge (0.41, 0.50) hits Ring (index 5)
    REQUIRE(zones.hitTestBottomLeftNorm(0.50f, 0.50f) == -1);
    REQUIRE(zones.hitTestBottomLeftNorm(0.41f, 0.50f) == 5);

    const juce::Rectangle<float> bounds(0.0f, 0.0f, 400.0f, 400.0f);
    // Notice bottom-left Y -> top-left JUCE Y = bounds.bottom - ny * height
    auto toScreen = [&](float nx, float ny) -> juce::Point<float> {
        return {nx * bounds.getWidth(), (1.0f - ny) * bounds.getHeight()};
    };

    // Shift 5x fine drag on vertical Slider
    REQUIRE(zones.onMouseDown(toScreen(0.15f, 0.80f), bounds, false));
    REQUIRE(zones.onMouseDrag(toScreen(0.15f, 0.90f), bounds, false));
    const float vFast = zones.zones()[0].normValue;
    zones.onMouseUp();
    const float vAfterFast = zones.zones()[0].normValue;
    REQUIRE(zones.onMouseDown(toScreen(0.15f, 0.80f), bounds, false));
    REQUIRE(zones.onMouseDrag(toScreen(0.15f, 0.90f), bounds, true));
    const float deltaFine = std::abs(zones.zones()[0].normValue - vAfterFast);
    const float deltaFast = std::abs(vFast - 0.5f);
    REQUIRE(deltaFine < deltaFast * 0.35f);
    zones.onMouseUp();

    // Radio mutual exclusion: click RadB -> RadB=1, RadA=0
    REQUIRE(zones.onMouseDown(toScreen(0.87f, 0.55f), bounds, false));
    zones.onMouseUp();
    REQUIRE(zones.zones()[7].normValue == Catch::Approx(1.0f));
    REQUIRE(zones.zones()[6].normValue == Catch::Approx(0.0f));

    // Glissando swipe across Pad1 (index 10) -> Pad2 (index 11)
    REQUIRE(zones.onMouseDown(toScreen(0.20f, 0.12f), bounds, false));
    REQUIRE(zones.zones()[10].pressed);
    REQUIRE_FALSE(zones.zones()[11].pressed);
    REQUIRE(zones.onMouseDrag(toScreen(0.42f, 0.12f), bounds, false));
    REQUIRE_FALSE(zones.zones()[10].pressed);
    REQUIRE(zones.zones()[11].pressed);
    zones.onMouseUp();
    REQUIRE_FALSE(zones.zones()[11].pressed);

    // Silent Set must update value without emitting onZoneEmitted
    int emitCount = 0;
    zones.onZoneEmitted = [&](int, const SceneZoneRuntime&) { ++emitCount; };
    REQUIRE(zones.applySilentSet(R"({"Kn": 75.0})"));
    REQUIRE(emitCount == 0);
    REQUIRE(zones.zones()[1].plainValue() == Catch::Approx(75.0f));

    // Malformed JSON keeps existing valid zones intact
    REQUIRE_FALSE(zones.parseZonesJson("{not valid json", err));
    REQUIRE_FALSE(err.empty());
    REQUIRE(zones.zones().size() == 12);

    // Edit Zones drag moves selected zone & serializes back to valid JSON
    zones.setEditZonesMode(true);
    zones.selectZone(2);
    const float origX = zones.zones()[2].x;
    zones.nudgeSelectedZone(0.05f, 0.0f);
    REQUIRE(zones.zones()[2].x == Catch::Approx(origX + 0.05f));
    const std::string savedJson = zones.toJsonString();
    REQUIRE(savedJson.find("\"Btn\"") != std::string::npos);
}

TEST_CASE("XInputGamepadPoller normalizes deadzones, triggers, buttons and polls safely",
          "[phase5d][wave4][gamepad]")
{
    GamepadSnapshot snap{};
    // Tiny stick noise below XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE (7849) clamps to 0
    XInputGamepadPoller::normalizeRawState(0x1000u, 255, 128, 3000, -4000, 32767, 0, snap);
    REQUIRE(snap.connected);
    REQUIRE(snap.leftX == Catch::Approx(0.0f));
    REQUIRE(snap.leftY == Catch::Approx(0.0f));
    REQUIRE(snap.rightX > 0.99f);
    REQUIRE(snap.leftTrigger == Catch::Approx(1.0f));
    REQUIRE(snap.rightTrigger == Catch::Approx((128.0f - 30.0f) / (255.0f - 30.0f)));
    REQUIRE((snap.buttonMask & (1u << 0)) != 0u);

    SceneInputStateBank bank{};
    XInputGamepadPoller poller;
    poller.setEnabled(false);
    poller.pollInto(bank);
    REQUIRE_FALSE(bank.gamepads[0].connected);

    poller.setEnabled(true);
    poller.pollInto(bank); // Must succeed safely whether physical XInput pad is connected or not
}
