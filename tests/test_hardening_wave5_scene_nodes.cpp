#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include "AllocGuard.h"
#include "plugit/core/VisualTelemetry.h"
#include "plugit/core/scene/PhysicsToAudioRing.h"
#include "plugit/core/scene/SceneGraphTypes.h"
#include "plugit/core/scene/SceneMath.h"
#include "plugit/model/PatchDocument.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/SceneNodes.h"
#include "plugit/runtime/LiveScene2DRenderer.h"
#include "plugit/runtime/LiveSceneRuntime.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

using namespace plugit;

TEST_CASE("Wave 5: Per-body SPMC PhysicsToAudioRing isolation, CV impulse & zero-alloc on Scene3DBodyNode",
          "[wave5][physics][spmc]")
{
    nodes::NodeRegistry reg;
    nodes::registerAllBuiltinNodes(reg);

    auto sharedRing = std::make_shared<core::scene::PhysicsToAudioRing<1024>>();

    auto bodyA = reg.create("scene3d.body");
    auto bodyB = reg.create("scene3d.body");
    REQUIRE(bodyA != nullptr);
    REQUIRE(bodyB != nullptr);

    auto* snA = dynamic_cast<nodes::SceneGraphNodeBase*>(bodyA.get());
    auto* snB = dynamic_cast<nodes::SceneGraphNodeBase*>(bodyB.get());
    REQUIRE(snA != nullptr);
    REQUIRE(snB != nullptr);

    bodyA->setParameter(0, 101.0f); // fallback bodyId = 101
    bodyB->setParameter(0, 202.0f); // fallback bodyId = 202
    snA->setRuntimeBodyId(101);
    snB->setRuntimeBodyId(202);
    snA->setSharedPhysicsRing(sharedRing);
    snB->setSharedPhysicsRing(sharedRing);
    bodyA->prepare(48000.0, core::kSubBlockSize);
    bodyB->prepare(48000.0, core::kSubBlockSize);

    // Push a collision ONLY involving body 202 + floor (900001)
    core::scene::PhysicsEventAtom ev202{};
    ev202.kind = core::scene::PhysicsEventAtom::Kind::Hit;
    ev202.bodyIdA = 202;
    ev202.bodyIdB = 900001;
    ev202.strength = 0.85f;
    ev202.hitY = 1.25f;
    REQUIRE(sharedRing->push(ev202));

    auto runBody = [&](core::NodeProcessor& node, float impulseCv,
                       std::array<float, core::kSubBlockSize>& outGate,
                       std::array<float, core::kSubBlockSize>& outImpact,
                       std::array<float, core::kSubBlockSize>& outHitY,
                       size_t& outBangCount) {
        std::array<float, core::kSubBlockSize> zeroSig{}, impSig{};
        impSig.fill(impulseCv);
        std::array<core::DataAtom, 8> dIn{}, dOutObj{}, dOutBang{};
        size_t zeroD = 0, dObjCnt = 0, dBangCnt = 0;

        core::PortView inP[2] = {
            {core::SignalType::SceneObject, {}, {}, nullptr, dIn, &zeroD},
            {core::SignalType::CV, impSig}
        };
        core::PortView outP[5] = {
            {core::SignalType::SceneObject, {}, {}, nullptr, dOutObj, &dObjCnt},
            {core::SignalType::CV, outGate},
            {core::SignalType::CV, outImpact},
            {core::SignalType::CV, outHitY},
            {core::SignalType::Data, {}, {}, nullptr, dOutBang, &dBangCnt}
        };
        plugit::testing::ScopedNoAllocs guard;
        core::ProcessContext ctx{48000.0, core::kSubBlockSize};
        node.processSubBlock(ctx, inP, outP);
        REQUIRE(guard.count() == 0);
        outBangCount = dBangCnt;
    };

    std::array<float, core::kSubBlockSize> gA{}, impA{}, yA{}, gB{}, impB{}, yB{};
    size_t bangA = 0, bangB = 0;

    // Even if bodyA executes FIRST, it must NOT steal or fire for body 202!
    runBody(*bodyA, 0.9f, gA, impA, yA, bangA);
    REQUIRE(bangA == 0);
    REQUIRE(gA[0] == Catch::Approx(0.0f));
    REQUIRE(snA->consumePendingImpulse() == Catch::Approx(0.9f));

    // When bodyB runs, ev202 is still visible on SPMC cursor for 202!
    runBody(*bodyB, 0.0f, gB, impB, yB, bangB);
    REQUIRE(bangB == 1);
    REQUIRE(gB[0] == Catch::Approx(1.0f));
    REQUIRE(impB[0] == Catch::Approx(0.85f));
    REQUIRE(yB[0] == Catch::Approx(1.25f));

    // Now push a collision for body 101 and verify A triggers while B does NOT
    core::scene::PhysicsEventAtom ev101{};
    ev101.bodyIdA = 101;
    ev101.bodyIdB = 900001;
    ev101.strength = 0.42f;
    ev101.hitY = 0.75f;
    REQUIRE(sharedRing->push(ev101));

    runBody(*bodyA, 0.0f, gA, impA, yA, bangA);
    runBody(*bodyB, 0.0f, gB, impB, yB, bangB);
    REQUIRE(bangA == 1);
    REQUIRE(impA[0] == Catch::Approx(0.42f));
    REQUIRE(bangB == 0);
}

TEST_CASE("Wave 5: Scene3DReverbZoneNode runs real 4ch Hadamard FDN tail with zero allocs & SpatialAudioEngine proximity",
          "[wave5][spatial][fdn]")
{
    nodes::NodeRegistry reg;
    nodes::registerAllBuiltinNodes(reg);

    auto bank = std::make_shared<core::scene::SpatialAudioStateBank>();
    auto rzNode = reg.create("scene3d.reverb_zone");
    REQUIRE(rzNode != nullptr);
    auto* sn = dynamic_cast<nodes::SceneGraphNodeBase*>(rzNode.get());
    REQUIRE(sn != nullptr);
    sn->setSharedSpatialBank(bank);

    rzNode->setParameter(0, 2.0f);  // slot 2
    rzNode->setParameter(3, 0.65f); // roomSize
    rzNode->setParameter(4, 2.5f);  // decaySec
    rzNode->setParameter(5, 0.8f);  // wetLevel
    rzNode->prepare(48000.0, core::kSubBlockSize);

    // SpatialAudioEngine publishes proximity-weighted zoneWet for slot 2 when listener enters sphere
    runtime::SpatialAudioEngine eng;
    eng.setSampleRate(48000.0);
    core::scene::ReverbZoneDesc zoneDesc;
    zoneDesc.zoneSlot = 2;
    zoneDesc.isSphere = true;
    zoneDesc.center = {0.0f, 0.0f, 0.0f};
    zoneDesc.radius = 5.0f;
    zoneDesc.fadeDistance = 5.0f;
    zoneDesc.wetLevel = 0.75f;
    eng.upsertReverbZone(2, zoneDesc);

    eng.setListener({0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, -1.0f}, {0.0f, 1.0f, 0.0f});
    eng.tick30Hz(1.0f / 30.0f, nullptr);
    const float insideWet = eng.stateBank()->readZoneWet(2);
    REQUIRE(insideWet == Catch::Approx(0.75f));

    eng.setListener({20.0f, 0.0f, 0.0f}, {0.0f, 0.0f, -1.0f}, {0.0f, 1.0f, 0.0f});
    eng.tick30Hz(1.0f / 30.0f, nullptr);
    const float farWet = eng.stateBank()->readZoneWet(2);
    REQUIRE(farWet == Catch::Approx(0.0f));

    // Re-enter zone in bank bound to node
    bank->publishZoneWet(2, 0.8f);

    std::array<float, core::kSubBlockSize> inAudio{}, wetOut{};
    std::array<core::DataAtom, 4> dOut{};
    size_t dCnt = 0;
    inAudio[0] = 1.0f; // Single unit impulse

    double earlyEnergy = 0.0;
    double lateTailEnergy = 0.0;
    {
        plugit::testing::ScopedNoAllocs guard;
        for (int blk = 0; blk < 120; ++blk) {
            if (blk > 0) inAudio[0] = 0.0f;
            core::PortView inP{core::SignalType::Audio, inAudio};
            core::PortView outP[2] = {
                {core::SignalType::SceneObject, {}, {}, nullptr, dOut, &dCnt},
                {core::SignalType::Audio, wetOut}
            };
            core::ProcessContext ctx{48000.0, core::kSubBlockSize};
            rzNode->processSubBlock(ctx, {&inP, 1}, outP);
            for (float s : wetOut) {
                REQUIRE(std::isfinite(s));
                if (blk < 10) earlyEnergy += std::abs(s);
                if (blk >= 35 && blk < 100) lateTailEnergy += std::abs(s);
            }
        }
        REQUIRE(guard.count() == 0);
    }

    // Real FDN reverb must have diffuse tail energy well after input went completely silent (blk >= 35)!
    REQUIRE(lateTailEnergy > 0.25);
    REQUIRE(earlyEnergy < 0.01); // First reflection occurs after ~15ms (~12 blocks), not on sample 0
}

TEST_CASE("Wave 5: LiveSceneRuntime wires group, camera, model, join, multi-particles, Jolt Quat & spatial listener",
          "[wave5][scene3d][live]")
{
    const auto tmpObj = std::filesystem::temp_directory_path() / "plugit_wave5_tri.obj";
    {
        std::ofstream ofs(tmpObj);
        ofs << "v 0.0 1.2 0.0\n"
            << "v -1.0 -0.8 0.5\n"
            << "v 1.0 -0.8 -0.5\n"
            << "v 0.0 -0.8 1.0\n"
            << "f 1 2 3\n"
            << "f 1 3 4\n";
    }

    runtime::PlugitAudioProcessor proc;
    nodes::registerAllBuiltinNodes(proc.registry());

    uint64_t shapeAId = 0, shapeBId = 0, joinId = 0, modelId = 0, grpId = 0, camId = 0, viewId = 0;
    uint64_t p1Id = 0, p2Id = 0, listId = 0, rootId = 0;
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        auto& doc = proc.patchDocument();
        doc.clear(false);

        shapeAId = doc.addNode(proc.registry(), "scene3d.shape",     50,  50, false);
        shapeBId = doc.addNode(proc.registry(), "scene3d.shape",     50, 140, false);
        joinId   = doc.addNode(proc.registry(), "scene3d.join",     220,  90, false);
        modelId  = doc.addNode(proc.registry(), "scene3d.model",    220, 220, false);
        grpId    = doc.addNode(proc.registry(), "scene3d.group",    390, 150, false);
        camId    = doc.addNode(proc.registry(), "scene3d.camera",   390, 290, false);
        p1Id     = doc.addNode(proc.registry(), "scene3d.particles",390, 380, false);
        p2Id     = doc.addNode(proc.registry(), "scene3d.particles",390, 460, false);
        viewId   = doc.addNode(proc.registry(), "scene3d.view",     580, 180, false);
        listId   = doc.addNode(proc.registry(), "scene3d.listener", 580, 320, false);
        rootId   = doc.addNode(proc.registry(), "scene.root",       760, 220, false);

        REQUIRE(doc.findNode(modelId)->processor->setProgramSource(tmpObj.string()));
        doc.setNodeParam(shapeAId, "shape", 1.0f, false); // Sphere
        doc.setNodeParam(shapeAId, "x", -0.8f, false);
        doc.setNodeParam(shapeBId, "shape", 0.0f, false); // Box
        doc.setNodeParam(shapeBId, "x", 0.8f, false);
        doc.setNodeParam(grpId, "posX", 5.0f, false);
        doc.setNodeParam(grpId, "posY", 2.0f, false);
        doc.setNodeParam(camId, "fov", 77.0f, false);
        doc.setNodeParam(camId, "distance", 9.0f, false);
        doc.setNodeParam(camId, "turntable", 1.5f, false);
        doc.setNodeParam(listId, "posX", 3.5f, false);
        doc.setNodeParam(listId, "posZ", 7.25f, false);

        REQUIRE(doc.addCable(core::SignalType::SceneObject, shapeAId, 0, joinId, 0, false) != 0);
        REQUIRE(doc.addCable(core::SignalType::SceneObject, shapeBId, 0, joinId, 1, false) != 0);
        REQUIRE(doc.addCable(core::SignalType::SceneObject, joinId,   0, grpId,  0, false) != 0);
        REQUIRE(doc.addCable(core::SignalType::SceneObject, modelId,  0, grpId,  0, false) != 0);
        REQUIRE(doc.addCable(core::SignalType::SceneObject, grpId,    0, viewId, 0, false) != 0);
        REQUIRE(doc.addCable(core::SignalType::SceneObject, p1Id,     0, viewId, 0, false) != 0);
        REQUIRE(doc.addCable(core::SignalType::SceneObject, p2Id,     0, viewId, 0, false) != 0);
        REQUIRE(doc.addCable(core::SignalType::SceneObject, camId,    0, viewId, 1, false) != 0);
        REQUIRE(doc.addCable(core::SignalType::SceneObject, viewId,   0, rootId, 4, false) != 0);
    }

    proc.prepareToPlay(48000.0, 256);
    auto& live = proc.liveSceneRuntime();
    live.setPausedWhenHidden(false);

    core::VisualTelemetryFrame tele{};
    live.tickAndRender(proc, tele, 240, 160, 0.05f);
    const auto eye0 = live.lastPacket().cameraEye;

    live.tickAndRender(proc, tele, 240, 160, 0.05f);
    const auto& pkt = live.lastPacket();

    // Camera FOV & turntable rotation applied
    REQUIRE(pkt.fovDeg == Catch::Approx(77.0f));
    REQUIRE((pkt.cameraEye - eye0).length() > 0.01f);

    // Group translation (5, 2, 0) applied to both SDF join and custom OBJ model
    REQUIRE(pkt.objects.size() >= 2);
    for (const auto& obj : pkt.objects) {
        REQUIRE(obj.model.m[12] == Catch::Approx(5.0f).margin(1e-3f));
        REQUIRE(obj.model.m[13] == Catch::Approx(2.0f).margin(1e-3f));
        REQUIRE(obj.mesh != nullptr);
        REQUIRE(obj.mesh->valid);
    }

    // Multiple particle systems accumulate cleanly (each bursts 64 -> >= 128 particles)
    REQUIRE(pkt.particles.size() >= 128u);

    // Mat4::fromPosQuatScale preserves non-identity quaternion rotation (for Jolt body orientation)
    const core::scene::Quat q90 = core::scene::Quat::fromEulerDeg({0.0f, 0.0f, 90.0f});
    const core::scene::Mat4 mRot = core::scene::Mat4::fromPosQuatScale({1.0f, 2.0f, 3.0f}, q90, {1.0f, 1.0f, 1.0f});
    const core::scene::Vec3 rotatedX = mRot.transformPoint({1.0f, 0.0f, 0.0f});
    REQUIRE(rotatedX.x == Catch::Approx(1.0f).margin(1e-4f));
    REQUIRE(rotatedX.y == Catch::Approx(3.0f).margin(1e-4f));
    REQUIRE(rotatedX.z == Catch::Approx(3.0f).margin(1e-4f));

    std::error_code ec;
    std::filesystem::remove(tmpObj, ec);
}

TEST_CASE("Wave 5: copySubtreeAsScript serializes real parameters & Shape/Control setParameter is zero-alloc",
          "[wave5][script][realtime]")
{
    nodes::NodeRegistry reg;
    nodes::registerAllBuiltinNodes(reg);

    // Verify setParameter on scene3d.shape and scene.knob causes zero heap allocations
    auto shapeNode = reg.create("scene3d.shape");
    auto knobNode = reg.create("scene.knob");
    REQUIRE(shapeNode != nullptr);
    REQUIRE(knobNode != nullptr);
    {
        plugit::testing::ScopedNoAllocs guard;
        for (int i = 0; i < 7; ++i)
            shapeNode->setParameter(0, static_cast<float>(i));
        knobNode->setParameter(3, 5.0f);
        REQUIRE(guard.count() == 0);
    }

    model::PatchDocument doc;
    const uint64_t rectId = doc.addNode(reg, "scene.rect", 60, 60, false);
    const uint64_t textId = doc.addNode(reg, "scene.text", 60, 140, false);
    const uint64_t rootId = doc.addNode(reg, "scene.root", 260, 90, false);
    REQUIRE(rectId != 0);
    REQUIRE(textId != 0);
    REQUIRE(rootId != 0);

    doc.setNodeParam(rectId, "w", 0.37f, false);
    doc.setNodeParam(rectId, "fill", static_cast<float>(0xffff4422u), false);
    doc.findNode(textId)->processor->setProgramSource("CustomWaveTitle");
    REQUIRE(doc.addCable(core::SignalType::SceneObject, rectId, 0, rootId, 4, false) != 0);
    REQUIRE(doc.addCable(core::SignalType::SceneObject, textId, 0, rootId, 4, false) != 0);

    const std::string script = runtime::LiveScene2DRenderer::copySubtreeAsScript(doc, rootId);
    REQUIRE(script.find("CustomWaveTitle") != std::string::npos);
    REQUIRE(script.find("37%") != std::string::npos);
}
