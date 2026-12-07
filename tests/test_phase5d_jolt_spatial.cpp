#include <catch2/catch_test_macros.hpp>
#include "AllocGuard.h"
#include "plugit/core/scene/GameWorldEngine.h"
#include "plugit/core/scene/PhysicsToAudioRing.h"
#include "plugit/core/scene/SceneGraphTypes.h"
#include "plugit/core/scene/SceneMath.h"
#include "plugit/editor/SceneTransformGizmo.h"
#include "plugit/model/PatchDocument.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/SceneNodes.h"
#include "plugit/runtime/JoltPhysicsWorld.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include "plugit/runtime/SpatialAudioEngine.h"
#include <array>
#include <cmath>
#include <string>
#include <vector>

using namespace plugit::core;
using namespace plugit::core::scene;
using namespace plugit::editor;
using namespace plugit::model;
using namespace plugit::nodes;
using namespace plugit::runtime;

TEST_CASE("JoltPhysicsWorld simulates gravity drop, PhysicsToAudioRing impact events, all 6 Joint types, Grab/Flick & Occlusion Raycast", "[phase5d][wave3][jolt]")
{
    JoltPhysicsWorld world;
    PhysicsToAudioRing<1024> ring;
    world.setEventRing(&ring);
    world.reset({0.0f, -9.81f, 0.0f});

    // Static floor at y = 0
    PhysicsBodyDesc floorDesc;
    floorDesc.bodyId = 1;
    floorDesc.motion = PhysicsBodyMotion::Static;
    floorDesc.colliderShape = Shape3DKind::Box;
    floorDesc.transform.position = {0.0f, -0.5f, 0.0f};
    floorDesc.halfExtents = {20.0f, 0.5f, 20.0f};
    REQUIRE(world.addBody(floorDesc) == 1);

    // Dynamic sphere above floor
    PhysicsBodyDesc ballDesc;
    ballDesc.bodyId = 2;
    ballDesc.motion = PhysicsBodyMotion::Dynamic;
    ballDesc.colliderShape = Shape3DKind::Sphere;
    ballDesc.transform.position = {0.0f, 2.2f, 0.0f};
    ballDesc.radius = 0.5f;
    ballDesc.restitution = 0.6f;
    ballDesc.fastCcd = true;
    REQUIRE(world.addBody(ballDesc) == 2);

    Vec3 p0{}, p1{};
    Quat r0{};
    REQUIRE(world.getBodyTransform(2, p0, r0));

    for (int f = 0; f < 90; ++f)
        world.step(1.0f / 60.0f);

    REQUIRE(world.getBodyTransform(2, p1, r0));
    REQUIRE(p1.y < p0.y);
    REQUIRE(ring.approxAvailable() >= 1);

    PhysicsEventAtom hitEv{};
    REQUIRE(ring.pop(hitEv));
    REQUIRE(hitEv.strength > 0.0f);

    // Add 6 anchored bodies & test all 6 joint kinds (Hinge, Spring, Rope, Ball, Fixed, Slider)
    for (int j = 0; j < 6; ++j) {
        PhysicsBodyDesc jb;
        jb.bodyId = static_cast<uint64_t>(10 + j);
        jb.motion = PhysicsBodyMotion::Dynamic;
        jb.colliderShape = Shape3DKind::Box;
        jb.transform.position = {static_cast<float>(j) * 3.0f + 5.0f, 3.0f, 0.0f};
        jb.halfExtents = {0.4f, 0.4f, 0.4f};
        REQUIRE(world.addBody(jb) == jb.bodyId);

        PhysicsJointDesc jd;
        jd.kind = static_cast<PhysicsJointKind>(j);
        jd.bodyA = jb.bodyId;
        jd.bodyB = 0; // World anchor
        jd.anchorA = {jb.transform.position.x, 4.5f, 0.0f};
        jd.motorVelocity = (j == 0) ? 2.5f : 0.0f;
        REQUIRE(world.addJoint(jd));
    }
    REQUIRE(world.jointCount() == 6);
    world.stepTempoSynced(128.0, 1.0f / 30.0f);

    // Raycast Grab & Flick
    uint64_t grabbedId = 0;
    Vec3 hitPt{};
    float frac = 0.0f;
    REQUIRE(world.raycast({{5.0f, 3.0f, 5.0f}, {0.0f, 0.0f, -1.0f}}, 15.0f, grabbedId, hitPt, frac));
    REQUIRE(grabbedId == 10);
    REQUIRE(world.grabBody({{5.0f, 3.0f, 5.0f}, {0.0f, 0.0f, -1.0f}}, 15.0f, grabbedId));
    world.flickBody(grabbedId, {2.0f, 3.0f, -4.0f});
    REQUIRE(world.getBodyLinearVelocity(grabbedId).length() > 1.0f);

    // Audio Occlusion Raycast: clear path = 0.0, wall between listener & source > 0.5
    const Vec3 listener{0.0f, 1.5f, -10.0f};
    const Vec3 source{0.0f, 1.5f, -16.0f};
    REQUIRE(world.computeOcclusionFactor(listener, source) < 0.05f);

    PhysicsBodyDesc wall;
    wall.bodyId = 99;
    wall.motion = PhysicsBodyMotion::Static;
    wall.colliderShape = Shape3DKind::Box;
    wall.transform.position = {0.0f, 1.5f, -13.0f};
    wall.halfExtents = {4.0f, 3.0f, 0.5f};
    REQUIRE(world.addBody(wall) == 99);
    REQUIRE(world.computeOcclusionFactor(listener, source) > 0.5f);
}

TEST_CASE("SpatialAudioEngine, 30Hz tick, scene3d.sound zero-alloc Doppler/Binaural DSP & PlugitAudioProcessor bridge", "[phase5d][wave3][spatial]")
{
    JoltPhysicsWorld world;
    PhysicsBodyDesc wall;
    wall.bodyId = 50;
    wall.motion = PhysicsBodyMotion::Static;
    wall.colliderShape = Shape3DKind::Box;
    wall.transform.position = {4.0f, 1.0f, 0.0f};
    wall.halfExtents = {0.4f, 3.0f, 4.0f};
    world.addBody(wall);

    SpatialAudioEngine engine;
    engine.setSampleRate(48000.0);
    engine.setListener({0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, -1.0f}, {0.0f, 1.0f, 0.0f});

    SpatialSoundDesc src;
    src.sourceSlot = 0;
    src.position = {8.0f, 1.0f, 0.0f}; // Right of listener & behind wall!
    src.velocity = {25.0f, 0.0f, 0.0f}; // Moving away -> Doppler downshift < 1.0
    src.headphonesBinaural = true;
    src.dopplerEnabled = true;
    src.occlusionRaycast = true;
    engine.upsertSource(0, src);

    ReverbZoneDesc rz;
    rz.zoneSlot = 0;
    rz.isSphere = true;
    rz.center = {0.0f, 1.0f, 0.0f};
    rz.radius = 5.0f;
    rz.wetLevel = 0.6f;
    engine.upsertReverbZone(0, rz);

    engine.tick30Hz(1.0f / 30.0f, &world);
    const auto sp = engine.stateBank()->readSource(0);
    REQUIRE(sp.dopplerRate < 0.99f);
    REQUIRE(sp.gainR > sp.gainL);
    REQUIRE(sp.itdSamplesL > sp.itdSamplesR);
    REQUIRE(sp.occlusionGain < 0.5f);
    REQUIRE(sp.reverbWet > 0.5f);

    // Run real-time scene3d.sound node with ZERO audio-thread allocations
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);
    auto soundNode = reg.create("scene3d.sound");
    REQUIRE(soundNode != nullptr);
    auto* sn = dynamic_cast<SceneGraphNodeBase*>(soundNode.get());
    REQUIRE(sn != nullptr);
    sn->setSharedSpatialBank(engine.stateBank());
    soundNode->prepare(48000.0, kSubBlockSize);

    std::array<float, kSubBlockSize> inAudio{}, outL{}, outR{};
    for (size_t i = 0; i < kSubBlockSize; ++i)
        inAudio[i] = std::sin(static_cast<float>(i) * 0.25f) * 0.8f;

    std::array<DataAtom, 4> dataScratch{};
    size_t dCount = 0;
    PortView inP{SignalType::Audio, inAudio};
    PortView outViews[3] = {
        {SignalType::Audio, outL},
        {SignalType::Audio, outR},
        {SignalType::SceneObject, {}, {}, nullptr, dataScratch, &dCount}
    };

    size_t allocs = 0;
    {
        plugit::testing::ScopedNoAllocs guard;
        ProcessContext ctx{48000.0, kSubBlockSize};
        for (int b = 0; b < 4; ++b)
            soundNode->processSubBlock(ctx, {&inP, 1}, outViews);
        allocs = guard.count();
    }
    REQUIRE(allocs == 0);
    float energyR = 0.0f;
    for (float v : outR) energyR += std::abs(v);
    REQUIRE(energyR > 0.01f);
}

TEST_CASE("2D Game World, Pixel Sprite Editor (16/32 & 6 templates), 3D ASCII 15-glyph World & Edit Gizmo", "[phase5d][wave3][games]")
{
    PixelSpriteEngine sprite;
    sprite.resize(16);
    static constexpr const char* kTemplates[] = {"Hero", "Knight", "Wizard", "Slime", "Robot", "Cat"};
    for (const char* name : kTemplates) {
        sprite.loadTemplate(name);
        REQUIRE(sprite.getPixel(8, 8) != 0u);
    }
    sprite.setPixel(1, 1, 0u);
    sprite.floodFill(1, 1, 0xffff00ffu);
    REQUIRE(sprite.getPixel(1, 1) == 0xffff00ffu);
    sprite.resize(32);
    REQUIRE(sprite.gridSize() == 32);
    sprite.setPixel(2, 5, 0xff22d3eeu);
    sprite.mirrorHorizontal();
    REQUIRE(sprite.getPixel(29, 5) == 0xff22d3eeu);

    World2DSim w2;
    w2.configure(World2DDesc{32, 18, 1, 6, 28.0f});
    Actor2DState player{{2.0f, 16.5f}, {0.0f, 0.0f}, true};
    w2.stepCharacter(player, 1.0f, true, false, 0.016f);
    REQUIRE(player.vel.y < 0.0f); // Jumped upward
    w2.stepCharacter(player, 1.0f, false, true, 0.016f);
    REQUIRE(player.dashTimer > 0.0f);
    REQUIRE(w2.parallaxLayerOffset(0, 12.0f) != w2.parallaxLayerOffset(5, 12.0f));

    // All 15 ASCII glyphs parsed cleanly
    World3DBlockMapDesc mapDesc;
    mapDesc.asciiLayout =
        "########\n"
        "#P./\\A=#\n"
        "#~IS^oG#\n"
        "#C..V.E#\n"
        "########\n";
    const auto built = World3DGameSim::buildFromAscii(mapDesc, 2.0f);
    REQUIRE(built.geometry.valid);
    REQUIRE(built.staticColliders.size() >= 10);
    REQUIRE(built.coinPositions.size() == 1);
    REQUIRE(built.checkpointPositions.size() == 1);
    REQUIRE(built.hazardPositions.size() == 1);
    REQUIRE(built.enemyPositions.size() == 1);
    for (uint32_t c : built.glyphCounts)
        REQUIRE(c >= 1u);

    Actor3DState hero3d{built.playerSpawn};
    World3DGameSim::stepCharacter3D(hero3d, Char3DCameraMode::FirstPerson, 1.0f, 0.0f, true, true, 1.2f, 0.016f);
    REQUIRE(hero3d.pos.x > built.playerSpawn.x);

    // Edit-Mode Transform Gizmo Translate/Rotate/Scale
    SceneTransformGizmo gizmo;
    const juce::Point<float> origin{100.0f, 100.0f};
    REQUIRE(gizmo.hitTest2D(origin, {136.0f, 100.0f}) == SceneTransformGizmo::Axis::X);
    REQUIRE(gizmo.hitTest2D(origin, {100.0f, 64.0f}) == SceneTransformGizmo::Axis::Y);
    REQUIRE(gizmo.hitTest2D(origin, origin) == SceneTransformGizmo::Axis::Free);
    const Transform3D startTr{};
    const auto moved = gizmo.applyDragDelta(startTr, SceneTransformGizmo::Axis::X, {50.0f, 0.0f}, true);
    REQUIRE(moved.position.x > 0.5f);
    gizmo.setMode(SceneTransformGizmo::Mode::Rotate);
    REQUIRE(gizmo.hitTest2D(origin, {100.0f + 44.0f * 0.85f, 100.0f}) == SceneTransformGizmo::Axis::Z);
}

TEST_CASE("All 19 Wave 3 Physics, Spatial & Game nodes execute zero-alloc (324+ total) & 3 Showcase Presets run", "[phase5d][wave3][nodes][presets]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);
    REQUIRE(reg.count() >= 324);

    const char* kWave3Ids[] = {
        "scene3d.physics", "scene3d.body", "scene3d.joint", "scene3d.sound",
        "scene3d.listener", "scene3d.reverb_zone", "util.gamepad", "util.keyboard",
        "scene2d.world", "scene2d.background", "scene2d.sprite", "scene2d.character",
        "scene2d.enemy", "scene2d.item", "scene2d.camera",
        "scene3d.world", "scene3d.character", "scene3d.enemy", "scene3d.item"
    };

    for (const char* id : kWave3Ids) {
        auto node = reg.create(id);
        REQUIRE(node != nullptr);
        node->prepare(48000.0, kSubBlockSize);

        const auto ports = node->getPorts();
        std::vector<PortView> inputs, outputs;
        std::array<float, kSubBlockSize> zeroAudio{};
        std::array<DataAtom, 16> scratchData{};
        std::array<MidiEvent, 16> scratchMidi{};
        std::array<size_t, 8> outCounts{};
        std::vector<std::array<float, kSubBlockSize>> outAudio(ports.size());
        size_t zeroCount = 0;

        for (size_t i = 0; i < ports.size(); ++i) {
            PortView pv;
            pv.type = ports[i].type;
            if (ports[i].isOutput) {
                pv.audioOrCv = outAudio[i];
                pv.midiEvents = scratchMidi;
                pv.midiCount = &outCounts[i % outCounts.size()];
                pv.dataEvents = scratchData;
                pv.dataCount = &outCounts[i % outCounts.size()];
                outputs.push_back(pv);
            } else {
                pv.audioOrCv = zeroAudio;
                pv.midiEvents = scratchMidi;
                pv.midiCount = &zeroCount;
                pv.dataEvents = scratchData;
                pv.dataCount = &zeroCount;
                inputs.push_back(pv);
            }
        }

        size_t allocs = 0;
        {
            plugit::testing::ScopedNoAllocs guard;
            ProcessContext ctx{48000.0, kSubBlockSize};
            node->processSubBlock(ctx, inputs, outputs);
            allocs = guard.count();
        }
        REQUIRE(allocs == 0);
    }

    // Selective node registration for Direct Export
    NodeRegistry selReg;
    for (const char* id : kWave3Ids)
        REQUIRE(registerNodeById(selReg, id));
    REQUIRE(selReg.count() == 19);

    // Flagship presets run end-to-end inside PlugitAudioProcessor (with 30Hz timer + Jolt/Spatial)
    for (const char* presetId : {"orbits_3d_physics", "pendulum_wave_3d", "pluja_3d_rain"}) {
        PlugitAudioProcessor proc;
        {
            std::lock_guard<std::mutex> lock(proc.modelMutex());
            REQUIRE(proc.patchDocument().loadFactoryPreset(presetId, proc.registry()));
        }
        proc.prepareToPlay(48000.0, 256);
        proc.spatialAudioEngine().tick30Hz(1.0f / 30.0f, &proc.physicsWorld());
        juce::AudioBuffer<float> buf(2, 256);
        buf.clear();
        juce::MidiBuffer midi;
        proc.processBlock(buf, midi);
        for (int ch = 0; ch < 2; ++ch) {
            for (int s = 0; s < 256; ++s)
                REQUIRE(std::isfinite(buf.getSample(ch, s)));
        }
    }
}
