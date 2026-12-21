#include <catch2/catch_test_macros.hpp>
#include <juce_events/juce_events.h>
#include "AllocGuard.h"
#include "plugit/core/scene/MeshGeometry.h"
#include "plugit/export/ExportValidator.h"
#include "plugit/export/ManifestCodegen.h"
#include "plugit/model/PatchDocument.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/SceneNodes.h"
#include "plugit/runtime/LiveSceneRuntime.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>

using namespace plugit::core;
using namespace plugit::core::scene;
using namespace plugit::exporter;
using namespace plugit::model;
using namespace plugit::nodes;
using namespace plugit::runtime;

namespace {
bool findProjectedScreenPoint(
    const Scene3DRenderPacket& pkt,
    Vec3 worldPt,
    float viewW,
    float viewH,
    juce::Point<float>& outPt)
{
    const float aspect = viewW / std::max(1.0f, viewH);
    const Mat4 view = Mat4::lookAt(pkt.cameraEye, pkt.cameraTarget, pkt.cameraUp);
    const Mat4 proj = Mat4::perspective(pkt.fovDeg, aspect, pkt.nearZ, pkt.farZ);
    const Mat4 vp = Mat4::multiply(proj, view);
    const float cx = vp.m[0] * worldPt.x + vp.m[4] * worldPt.y + vp.m[8] * worldPt.z + vp.m[12];
    const float cy = vp.m[1] * worldPt.x + vp.m[5] * worldPt.y + vp.m[9] * worldPt.z + vp.m[13];
    const float cw = vp.m[3] * worldPt.x + vp.m[7] * worldPt.y + vp.m[11] * worldPt.z + vp.m[15];
    if (cw <= 0.01f)
        return false;
    outPt = {
        (0.5f + 0.5f * (cx / cw)) * viewW,
        (0.5f - 0.5f * (cy / cw)) * viewH
    };
    return true;
}

bool meshHasFiniteVerticesAndNormals(const MeshData& m)
{
    if (!m.valid || m.vertices.empty() || m.indices.empty() || (m.indices.size() % 3u) != 0u)
        return false;
    for (const auto& v : m.vertices) {
        if (!std::isfinite(v.pos.x) || !std::isfinite(v.pos.y) || !std::isfinite(v.pos.z))
            return false;
        if (!std::isfinite(v.normal.x) || !std::isfinite(v.normal.y) || !std::isfinite(v.normal.z))
            return false;
    }
    return true;
}
} // namespace

TEST_CASE("3D Modular hardware meshes (catenary cable, knob, jack) are valid and sag under gravity", "[scene3d][modular]")
{
    const Vec3 a{-1.0f, 0.5f, 0.0f};
    const Vec3 b{1.0f, 0.5f, 0.0f};
    const auto cable = MeshGenerator::createCatenaryTube(a, b, 0.6f, 0.035f, 0.25f, 20u, 8u);
    REQUIRE(meshHasFiniteVerticesAndNormals(cable));
    REQUIRE(cable.bounds.minPt.y < 0.0f); // Sag drops below endpoints at y=0.5
    REQUIRE(cable.bounds.maxPt.z > 0.2f); // Forward bow pulls cable in front of faceplate

    const auto knob = MeshGenerator::createKnobPointerMesh(0.28f, 0.24f);
    REQUIRE(meshHasFiniteVerticesAndNormals(knob));
    REQUIRE(knob.bounds.maxPt.z > knob.bounds.minPt.z);

    const auto jack = MeshGenerator::createPatchJackMesh(0.14f, 0.12f);
    REQUIRE(meshHasFiniteVerticesAndNormals(jack));
    REQUIRE(jack.bounds.maxPt.z > jack.bounds.minPt.z);
}

TEST_CASE("scene3d.control, scene3d.jack, and scene3d.cable are strictly zero-alloc on RT audio thread", "[scene3d][modular][rt]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    auto ctrl = reg.create("scene3d.control");
    auto jack = reg.create("scene3d.jack");
    auto cable = reg.create("scene3d.cable");
    REQUIRE(ctrl != nullptr);
    REQUIRE(jack != nullptr);
    REQUIRE(cable != nullptr);

    ctrl->prepare(48000.0, kSubBlockSize);
    jack->prepare(48000.0, kSubBlockSize);
    cable->prepare(48000.0, kSubBlockSize);

    ctrl->setParameter(0, 2.0f); // Button
    ctrl->setParameter(1, 0.0f);
    ctrl->reset();

    std::array<float, kSubBlockSize> audIn{}, cvIn{}, objBuf{}, audOut{}, cvOut{}, trigOut{};
    for (size_t i = 0; i < kSubBlockSize; ++i) {
        audIn[i] = 0.42f;
        cvIn[i] = 0.75f;
    }
    std::array<DataAtom, 4> dataOut{};
    size_t dataCount = 0;

    ProcessContext ctx{};
    ctx.sampleRate = 48000.0;
    ctx.numSamples = kSubBlockSize;

    // Trigger rising edge on Button -> emits 1.0 trigger pulse
    ctrl->setParameter(1, 1.0f);
    {
        std::array<PortView, 2> ins{};
        ins[1].audioOrCv = cvIn;
        std::array<PortView, 3> outs{};
        outs[0].dataEvents = dataOut;
        outs[0].dataCount = &dataCount;
        outs[1].audioOrCv = cvOut;
        outs[2].audioOrCv = trigOut;
        plugit::testing::ScopedNoAllocs guard;
        ctrl->processSubBlock(ctx, ins, outs);
        REQUIRE(guard.count() == 0);
    }
    REQUIRE(trigOut[0] == 1.0f);
    REQUIRE(cvOut[0] > 1.7f);

    // Jack passes Audio & CV through with zero allocs and updates liveSignalLevel
    {
        std::array<PortView, 3> ins{};
        ins[0].audioOrCv = audIn;
        ins[1].audioOrCv = cvIn;
        std::array<PortView, 3> outs{};
        outs[0].dataEvents = dataOut;
        outs[0].dataCount = &dataCount;
        outs[1].audioOrCv = audOut;
        outs[2].audioOrCv = cvOut;
        plugit::testing::ScopedNoAllocs guard;
        jack->processSubBlock(ctx, ins, outs);
        REQUIRE(guard.count() == 0);
    }
    REQUIRE(audOut[0] == 0.42f);
    REQUIRE(cvOut[0] == 0.75f);
    auto* jackBase = dynamic_cast<SceneGraphNodeBase*>(jack.get());
    REQUIRE(jackBase != nullptr);
    REQUIRE(jackBase->liveSignalLevel() > 0.7f);

    // Cable emits token with zero allocs
    {
        std::array<PortView, 3> ins{};
        std::array<PortView, 1> outs{};
        outs[0].dataEvents = dataOut;
        outs[0].dataCount = &dataCount;
        plugit::testing::ScopedNoAllocs guard;
        cable->processSubBlock(ctx, ins, outs);
        REQUIRE(guard.count() == 0);
    }
    (void)objBuf;
}

TEST_CASE("LiveSceneRuntime supports twisting 3D knobs, toggling, dragging 3D patch cables & unplugging", "[scene3d][modular][interactive]")
{
    juce::ScopedJuceInitialiser_GUI juceInit;
    PlugitAudioProcessor proc;
    registerAllBuiltinNodes(proc.registry());

    uint64_t viewId = 0, camId = 0, knobId = 0, toggleId = 0, btnId = 0, outJackId = 0, inJackId = 0, oscId = 0, outId = 0;
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        auto& doc = proc.patchDocument();
        doc.clear(false);
        viewId    = doc.addNode(proc.registry(), "scene3d.view",    0, 0,     false);
        camId     = doc.addNode(proc.registry(), "scene3d.camera",  0, 80,    false);
        knobId    = doc.addNode(proc.registry(), "scene3d.control", 100, 0,   false);
        toggleId  = doc.addNode(proc.registry(), "scene3d.control", 100, 80,  false);
        btnId     = doc.addNode(proc.registry(), "scene3d.control", 100, 160, false);
        outJackId = doc.addNode(proc.registry(), "scene3d.jack",    200, 0,   false);
        inJackId  = doc.addNode(proc.registry(), "scene3d.jack",    200, 80,  false);
        oscId     = doc.addNode(proc.registry(), "osc.basic",       300, 0,   false);
        outId     = doc.addNode(proc.registry(), "core.audio_out",  400, 0,   false);

        // Head-on camera looking straight at faceplate z=0
        doc.setNodeParam(camId, "yawDeg", 0.0f, false);
        doc.setNodeParam(camId, "pitchDeg", 0.0f, false);
        doc.setNodeParam(camId, "distance", 5.5f, false);
        doc.setNodeParam(camId, "fov", 45.0f, false);

        doc.setNodeParam(knobId, "kind", 0.0f, false);
        doc.setNodeParam(knobId, "value", 0.5f, false);
        doc.setNodeParam(knobId, "x", -1.2f, false);
        doc.setNodeParam(knobId, "y", 0.6f, false);
        doc.setNodeParam(knobId, "z", 0.0f, false);
        doc.setNodeParam(knobId, "scale", 1.3f, false);

        doc.setNodeParam(toggleId, "kind", 3.0f, false);
        doc.setNodeParam(toggleId, "value", 0.0f, false);
        doc.setNodeParam(toggleId, "x", 0.0f, false);
        doc.setNodeParam(toggleId, "y", 0.6f, false);
        doc.setNodeParam(toggleId, "z", 0.0f, false);
        doc.setNodeParam(toggleId, "scale", 1.4f, false);

        doc.setNodeParam(btnId, "kind", 2.0f, false);
        doc.setNodeParam(btnId, "value", 0.0f, false);
        doc.setNodeParam(btnId, "x", 1.2f, false);
        doc.setNodeParam(btnId, "y", 0.6f, false);
        doc.setNodeParam(btnId, "z", 0.0f, false);
        doc.setNodeParam(btnId, "scale", 1.4f, false);

        doc.setNodeParam(outJackId, "direction", 1.0f, false); // Output
        doc.setNodeParam(outJackId, "signalKind", 0.0f, false); // Audio
        doc.setNodeParam(outJackId, "x", -0.8f, false);
        doc.setNodeParam(outJackId, "y", 0.0f, false);
        doc.setNodeParam(outJackId, "z", 0.0f, false);
        doc.setNodeParam(outJackId, "scale", 1.4f, false);

        doc.setNodeParam(inJackId, "direction", 0.0f, false); // Input
        doc.setNodeParam(inJackId, "signalKind", 0.0f, false); // Audio
        doc.setNodeParam(inJackId, "x", 0.8f, false);
        doc.setNodeParam(inJackId, "y", 0.0f, false);
        doc.setNodeParam(inJackId, "z", 0.0f, false);
        doc.setNodeParam(inJackId, "scale", 1.4f, false);

        doc.addCable(SignalType::SceneObject, camId,     0, viewId, 1, false);
        doc.addCable(SignalType::SceneObject, knobId,    0, viewId, 0, false);
        doc.addCable(SignalType::SceneObject, toggleId,  0, viewId, 0, false);
        doc.addCable(SignalType::SceneObject, btnId,     0, viewId, 0, false);
        doc.addCable(SignalType::SceneObject, outJackId, 0, viewId, 0, false);
        doc.addCable(SignalType::SceneObject, inJackId,  0, viewId, 0, false);

        doc.addCable(SignalType::Audio, oscId,    0, outJackId, 0, false);
        doc.addCable(SignalType::Audio, inJackId, 1, outId,     0, false);
        doc.addCable(SignalType::Audio, inJackId, 1, outId,     1, false);
    }

    proc.recompileGraph();
    const juce::Rectangle<float> bounds(0.0f, 0.0f, 640.0f, 360.0f);
    VisualTelemetryFrame tele{};
    auto& live = proc.liveSceneRuntime();
    live.tickAndRender(proc, tele, 640, 360, 1.0f / 60.0f, true);
    REQUIRE(live.has3DContent());
    REQUIRE(live.rendered3DCableCount() == 0);

    // 1. Ray-pick and twist 3D Knob upward -> increases value
    juce::Point<float> knobPt{};
    REQUIRE(findProjectedScreenPoint(live.lastPacket(), {-1.2f, 0.6f, 0.2f}, 640.0f, 360.0f, knobPt));
    REQUIRE(live.handleMouseDown(proc, knobPt, bounds, false, false));
    REQUIRE(live.active3DControlNodeId() == knobId);
    REQUIRE(live.handleMouseDrag(proc, {knobPt.x, knobPt.y - 40.0f}, bounds, false));
    live.handleMouseUp(proc, false);
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        REQUIRE(proc.patchDocument().findNode(knobId)->params.at("value") > 0.65f);
    }

    // 2. Click 3D Toggle -> flips 0 -> 1
    juce::Point<float> togPt{};
    REQUIRE(findProjectedScreenPoint(live.lastPacket(), {0.0f, 0.6f, 0.15f}, 640.0f, 360.0f, togPt));
    REQUIRE(live.handleMouseDown(proc, togPt, bounds, false, false));
    live.handleMouseUp(proc, false);
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        REQUIRE(proc.patchDocument().findNode(toggleId)->params.at("value") == 1.0f);
    }

    // 3. Press & release 3D Button -> 1 then back to 0
    juce::Point<float> btnPt{};
    REQUIRE(findProjectedScreenPoint(live.lastPacket(), {1.2f, 0.6f, 0.10f}, 640.0f, 360.0f, btnPt));
    REQUIRE(live.handleMouseDown(proc, btnPt, bounds, false, false));
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        REQUIRE(proc.patchDocument().findNode(btnId)->params.at("value") == 1.0f);
    }
    live.handleMouseUp(proc, false);
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        REQUIRE(proc.patchDocument().findNode(btnId)->params.at("value") == 0.0f);
    }

    // 4. Drag from Output Jack -> Input Jack to patch a real Audio cable & spawn a 3D catenary cable mesh
    juce::Point<float> outJackPt{}, inJackPt{};
    REQUIRE(findProjectedScreenPoint(live.lastPacket(), {-0.8f, 0.0f, 0.08f}, 640.0f, 360.0f, outJackPt));
    REQUIRE(findProjectedScreenPoint(live.lastPacket(), {0.8f, 0.0f, 0.08f}, 640.0f, 360.0f, inJackPt));
    REQUIRE(live.handleMouseDown(proc, outJackPt, bounds, false, false));
    REQUIRE(live.dragging3DJackSrcId() == outJackId);
    REQUIRE(live.handleMouseDrag(proc, inJackPt, bounds, false));
    live.handleMouseUp(proc, false);
    REQUIRE(live.dragging3DJackSrcId() == 0);

    bool foundCable = false;
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        for (const auto& c : proc.patchDocument().cables()) {
            if (c.signalType == SignalType::Audio && c.srcNodeId == outJackId && c.dstNodeId == inJackId)
                foundCable = true;
        }
    }
    REQUIRE(foundCable);

    live.tickAndRender(proc, tele, 640, 360, 1.0f / 60.0f, true);
    REQUIRE(live.rendered3DCableCount() == 1);

    // 5. Drag from connected Input Jack into empty space -> unplugs cable!
    REQUIRE(live.handleMouseDown(proc, inJackPt, bounds, false, false));
    REQUIRE(live.handleMouseDrag(proc, {320.0f, 340.0f}, bounds, false));
    live.handleMouseUp(proc, false);
    foundCable = false;
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        for (const auto& c : proc.patchDocument().cables()) {
            if (c.signalType == SignalType::Audio && c.srcNodeId == outJackId && c.dstNodeId == inJackId)
                foundCable = true;
        }
    }
    REQUIRE_FALSE(foundCable);
    live.tickAndRender(proc, tele, 640, 360, 1.0f / 60.0f, true);
    REQUIRE(live.rendered3DCableCount() == 0);
}

TEST_CASE("Direct Export Standalone .exe codegen selectively links 3D modular nodes cleanly", "[scene3d][modular][export]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    PatchDocument doc;
    const auto helpPath = std::filesystem::path(PLUGIT_REPO_ROOT) / "assets/help/scene3d.cable.plugit";
    std::string loadErr;
    REQUIRE(doc.loadFromFile(helpPath.string(), reg, &loadErr));

    ExportRequest req;
    req.targetPlatform = ExportTargetPlatform::Windows;
    req.formats = {ExportFormat::Standalone};
    req.outputDir = std::filesystem::temp_directory_path() / "plugit_3d_modular_export_test";

    const auto report = ExportValidator::validate(doc, req);
    REQUIRE(report.valid);
    REQUIRE(report.errorCount() == 0);

    const std::string usedNodes = ManifestCodegen::renderUsedNodesRegister(report, false);
    REQUIRE(usedNodes.find("register_scene3d_control") != std::string::npos);
    REQUIRE(usedNodes.find("register_scene3d_jack") != std::string::npos);
    REQUIRE(usedNodes.find("register_scene3d_cable") != std::string::npos);

    const std::string cmake = ManifestCodegen::renderCMakeLists(report, req, false);
    REQUIRE(cmake.find("Standalone") != std::string::npos);
}
