#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include "plugit/core/scene/MeshGeometry.h"
#include "plugit/core/scene/SceneScriptEngine.h"
#include "plugit/model/PatchDocument.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/NodeRegistry.h"
#include "plugit/runtime/GameRuntimeSession.h"
#include "plugit/runtime/JoltPhysicsWorld.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include "plugit/runtime/WidgetRenderer.h"
#include <atomic>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <vector>

using namespace plugit::core::scene;
using namespace plugit::model;
using namespace plugit::nodes;
using namespace plugit::runtime;

TEST_CASE("Wave3 QuickJS: arc, polygon, knob, slider, MIDI CC, transport, JSON state & onButton", "[wave3][quickjs][script]")
{
    SceneScriptEngine eng;
    std::atomic<bool> abortFlag{false};

    const char* script = R"JS(
        c.size(640, 400);
        c.arc(100, 100, 32, -90, 90, "arc1");
        c.polygon([[10, 10], [50, 10], [30, 45]], "poly1", "#22d3ee");
        c.knob(200, 40, 64, 0.75, "k1");
        c.slider(200, 140, 140, 24, 0.35, "s1");

        noteOn(64, 110);
        noteOff(64);
        cc(74, 96, 1);

        state.hero = { hp: 5, items: ["key", "orb"] };
        state.score = 42;
        state.tNow = now();
        state.bpmRead = transport().bpm;

        onButton(function(id, down, pad) {
            state.lastBtn = id;
            state.btnDown = down ? 1 : 0;
        });
    )JS";

    eng.setAudioSnapshot(0.2f, 0.5f, 1.25f, 2.5f, 128.0f);
    REQUIRE(eng.executeScript(script, 1.25, 1000, abortFlag));

    const auto& cv = eng.canvas(1);
    auto* arcEl = const_cast<ScriptCanvasState&>(cv).findByTag("arc1");
    auto* polyEl = const_cast<ScriptCanvasState&>(cv).findByTag("poly1");
    auto* knobEl = const_cast<ScriptCanvasState&>(cv).findByTag("k1");
    auto* sliderEl = const_cast<ScriptCanvasState&>(cv).findByTag("s1");

    REQUIRE(arcEl != nullptr);
    REQUIRE(arcEl->kind == ScriptElemKind::Arc);
    REQUIRE(arcEl->startAngleDeg == Catch::Approx(-90.0f));
    REQUIRE(arcEl->endAngleDeg == Catch::Approx(90.0f));

    REQUIRE(polyEl != nullptr);
    REQUIRE(polyEl->kind == ScriptElemKind::Polygon);
    REQUIRE(polyEl->polyPts.size() == 3u);

    REQUIRE(knobEl != nullptr);
    REQUIRE(knobEl->kind == ScriptElemKind::Knob);
    REQUIRE(knobEl->value == Catch::Approx(0.75f));

    REQUIRE(sliderEl != nullptr);
    REQUIRE(sliderEl->kind == ScriptElemKind::Slider);
    REQUIRE(sliderEl->value == Catch::Approx(0.35f));

    const auto midi = eng.drainPendingNotes();
    REQUIRE(midi.size() == 3u);
    REQUIRE(midi[0].status == 0x90u);
    REQUIRE(midi[0].note == 64u);
    REQUIRE(midi[0].velocity == 110u);
    REQUIRE(midi[1].status == 0x80u);
    REQUIRE(midi[1].note == 64u);
    REQUIRE(midi[2].status == 0xB1u);
    REQUIRE(midi[2].note == 74u);
    REQUIRE(midi[2].velocity == 96u);

    REQUIRE(eng.dispatchButtonEvent("fire", true, 0));

    // Re-execute a second script and verify persisted numeric + JSON object/string state survives
    REQUIRE(eng.executeScript(R"JS(
        state.outScore = state.score;
        state.outHp = state.hero.hp;
        state.outItem = state.hero.items[1];
        state.outBtn = state.lastBtn;
    )JS", 2.0, 1000, abortFlag));

    REQUIRE(eng.persistentState().at("outScore") == Catch::Approx(42.0));
    REQUIRE(eng.persistentState().at("outHp") == Catch::Approx(5.0));
    REQUIRE(eng.persistentStateJson().at("outItem") == "\"orb\"");
    REQUIRE(eng.persistentStateJson().at("outBtn") == "\"fire\"");
}

TEST_CASE("Wave3 WidgetRenderer: prefix/suffix formatting, step quantization & overlaid black piano keys", "[wave3][widgets]")
{
    ParameterBindingModel b;
    b.minValue = -12.0f;
    b.maxValue = 12.0f;
    b.defaultValue = 0.0f;
    b.step = 3.0f;
    b.prefix = "+";
    b.suffix = " dB";

    const float qNorm = quantizeBindingNormalized(0.60f, b);
    const float qPlain = normalizedToPlainWithSkew(qNorm, b);
    REQUIRE(qPlain == Catch::Approx(3.0f).margin(0.01f));

    const auto formatted = formatWidgetBindingValue(qNorm, b, SceneSkinPreset::ObsidianCyan);
    REQUIRE(formatted == "+3 dB");

    // Piano hit test on 2-octave box (width 280 -> 14 white keys @ 20px each)
    const juce::Rectangle<float> kb(0.0f, 0.0f, 280.0f, 100.0f);
    // Boundary x=20 between C3 (slot 0) and D3 (slot 1), upper y=25 -> black key C#3 (49)
    REQUIRE(pianoHitTestNote(kb, {20.0f, 25.0f}) == 49);
    // Inside D3 (starts at x=22.57 after 3px inset) at lower y=85 -> white key D3 (50)
    REQUIRE(pianoHitTestNote(kb, {25.0f, 85.0f}) == 50);
    // Boundary/edge near F3 (slot 3 starts at x=61.71): no black key between E3 and F3 -> F3 (53)
    REQUIRE(pianoHitTestNote(kb, {63.0f, 25.0f}) == 53);
}

TEST_CASE("Wave3 Jolt: Spring joint applies damped Hooke restoring force toward restLength", "[wave3][physics][spring]")
{
    JoltPhysicsWorld world;
    world.setGravity({0.0f, 0.0f, 0.0f});

    PhysicsBodyDesc body;
    body.colliderShape = Shape3DKind::Sphere;
    body.radius = 0.4f;
    body.mass = 1.0f;
    body.motion = PhysicsBodyMotion::Dynamic;
    body.transform.position = {0.0f, 5.0f, 0.0f};
    const uint64_t bid = world.addBody(body);
    REQUIRE(bid != 0);

    PhysicsJointDesc spring;
    spring.kind = PhysicsJointKind::Spring;
    spring.bodyA = bid;
    spring.bodyB = 0; // Fixed world anchor
    spring.anchorA = {0.0f, 0.0f, 0.0f};
    spring.restLength = 1.0f;
    spring.stiffness = 60.0f;
    spring.damping = 1.5f;
    REQUIRE(world.addJoint(spring));

    for (int i = 0; i < 20; ++i)
        world.step(1.0f / 60.0f, 1);

    Vec3 endPos{};
    Quat endRot{};
    REQUIRE(world.getBodyTransform(bid, endPos, endRot));
    REQUIRE(endPos.y < 4.7f);
}

TEST_CASE("Wave3 GameRuntimeSession: 2D Top-Down 4-way movement, gamepad Jump bitmask & 3D FirstPerson look", "[wave3][game]")
{
    PlugitAudioProcessor proc;
    registerAllBuiltinNodes(proc.registry());
    const auto& reg = proc.registry();
    auto& doc = proc.patchDocument();
    doc.clear(false);

    const uint64_t w2Id = doc.addNode(reg, "scene2d.world", 0.0f, 0.0f, false);
    const uint64_t rootId = doc.addNode(reg, "scene.root", 200.0f, 0.0f, false);
    REQUIRE(doc.addCable(plugit::core::SignalType::SceneObject, w2Id, 0, rootId, 4, false) != 0);

    // Top-Down mode when gravity == 0
    doc.setNodeParam(w2Id, "gravity", 0.0f, false);

    GameRuntimeSession session;
    SceneInputStateBank bank;
    bank.setKeyDown('W', true);
    bank.setKeyDown('D', true);

    REQUIRE(session.step2D(doc, rootId, proc, bank, 1.0f / 60.0f));
    REQUIRE(session.state2D().topDownMode);
    const Vec2 startPos = session.state2D().player.pos;
    for (int i = 0; i < 10; ++i)
        REQUIRE(session.step2D(doc, rootId, proc, bank, 1.0f / 60.0f));
    REQUIRE(session.state2D().player.pos.y < startPos.y);
    REQUIRE(session.state2D().spriteAnimTime > 0.0f);

    // Platformer mode + Gamepad Jump bitmask (1u << 0)
    doc.setNodeParam(w2Id, "gravity", 18.0f, false);
    session.reset();
    bank.setKeyDown('W', false);
    bank.setKeyDown('D', false);
    // Let player settle onto ground first
    for (int i = 0; i < 30; ++i)
        (void)session.step2D(doc, rootId, proc, bank, 1.0f / 60.0f);
    bank.gamepads[0].connected = true;
    bank.gamepads[0].buttonMask = (1u << 0);
    REQUIRE(session.step2D(doc, rootId, proc, bank, 1.0f / 60.0f));
    REQUIRE(session.state2D().player.vel.y < -5.0f);

    // 3D World FirstPerson yaw turn
    const uint64_t w3Id = doc.addNode(reg, "scene3d.world", 0.0f, 150.0f, false);
    const uint64_t c3Id = doc.addNode(reg, "scene3d.character", 0.0f, 250.0f, false);
    doc.setNodeParam(c3Id, "camMode", 0.0f, false); // FirstPerson = 0
    REQUIRE(doc.addCable(plugit::core::SignalType::SceneObject, w3Id, 0, rootId, 4, false) != 0);
    REQUIRE(doc.addCable(plugit::core::SignalType::SceneObject, c3Id, 0, rootId, 4, false) != 0);

    bank.gamepads[0].buttonMask = 0u;
    bank.gamepads[0].rightX = 1.0f;
    Scene3DRenderPacket pkt{};
    for (int i = 0; i < 10; ++i)
        REQUIRE(session.step3D(doc, rootId, proc, bank, pkt, 1.0f / 60.0f, static_cast<float>(i) * 0.016f));
    REQUIRE(session.state3D().player.yawDeg > 10.0f);
    REQUIRE(std::abs(pkt.cameraTarget.x - pkt.cameraEye.x) > 0.1f);
}

TEST_CASE("Wave3 glTF Loader: extracts emissiveFactor and baseColorTexture URI into PbrMaterialDesc", "[wave3][gltf][3d]")
{
    const auto dir = std::filesystem::temp_directory_path() / "plugit_wave3_gltf";
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);

    // 3 vertices (vec3 float = 36 bytes) + 3 uint16 indices (6 bytes) + 2 bytes pad = 44 bytes
    std::vector<uint8_t> bin(44, 0u);
    auto writeF32 = [&](size_t off, float v) {
        uint32_t u = 0;
        std::memcpy(&u, &v, 4);
        bin[off + 0] = static_cast<uint8_t>(u & 0xffu);
        bin[off + 1] = static_cast<uint8_t>((u >> 8) & 0xffu);
        bin[off + 2] = static_cast<uint8_t>((u >> 16) & 0xffu);
        bin[off + 3] = static_cast<uint8_t>((u >> 24) & 0xffu);
    };
    writeF32(0, 0.0f); writeF32(4, 0.0f); writeF32(8, 0.0f);
    writeF32(12, 1.0f); writeF32(16, 0.0f); writeF32(20, 0.0f);
    writeF32(24, 0.0f); writeF32(28, 1.0f); writeF32(32, 0.0f);
    bin[36] = 0; bin[37] = 0;
    bin[38] = 1; bin[39] = 0;
    bin[40] = 2; bin[41] = 0;

    {
        std::ofstream bos(dir / "tri.bin", std::ios::binary);
        bos.write(reinterpret_cast<const char*>(bin.data()), static_cast<std::streamsize>(bin.size()));
    }

    const std::string gltfJson = R"({
        "asset": { "version": "2.0" },
        "buffers": [ { "uri": "tri.bin", "byteLength": 44 } ],
        "bufferViews": [
            { "buffer": 0, "byteOffset": 0, "byteLength": 36 },
            { "buffer": 0, "byteOffset": 36, "byteLength": 6 }
        ],
        "accessors": [
            { "bufferView": 0, "componentType": 5126, "count": 3, "type": "VEC3" },
            { "bufferView": 1, "componentType": 5123, "count": 3, "type": "SCALAR" }
        ],
        "images": [ { "uri": "albedo_map.png" } ],
        "textures": [ { "source": 0 } ],
        "materials": [
            {
                "pbrMetallicRoughness": {
                    "baseColorFactor": [0.8, 0.6, 0.4, 1.0],
                    "baseColorTexture": { "index": 0 },
                    "metallicFactor": 0.7,
                    "roughnessFactor": 0.2
                },
                "emissiveFactor": [0.9, 0.3, 0.1]
            }
        ],
        "meshes": [
            { "primitives": [ { "attributes": { "POSITION": 0 }, "indices": 1, "material": 0 } ] }
        ]
    })";
    const auto gltfPath = dir / "tri.gltf";
    {
        std::ofstream jos(gltfPath, std::ios::binary);
        jos.write(gltfJson.data(), static_cast<std::streamsize>(gltfJson.size()));
    }

    const MeshData loaded = MeshGenerator::loadGltfFromFile(gltfPath.string());
    REQUIRE(loaded.valid);
    REQUIRE(loaded.vertices.size() == 3u);
    REQUIRE(loaded.defaultMaterial.emission.r == Catch::Approx(0.9f));
    REQUIRE(loaded.defaultMaterial.emission.g == Catch::Approx(0.3f));
    REQUIRE(loaded.defaultMaterial.emission.b == Catch::Approx(0.1f));
    REQUIRE(loaded.defaultMaterial.emissionIntensity == Catch::Approx(1.0f));
    REQUIRE(loaded.defaultMaterial.albedoTexPath == "albedo_map.png");

    std::filesystem::remove_all(dir, ec);
}
