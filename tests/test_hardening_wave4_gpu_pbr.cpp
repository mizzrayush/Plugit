#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include <juce_events/juce_events.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include "AllocGuard.h"
#include "plugit/core/VisualTelemetry.h"
#include "plugit/core/scene/GlslShaderTranspiler.h"
#include "plugit/core/scene/MeshGeometry.h"
#include "plugit/core/scene/SceneGraphTypes.h"
#include "plugit/editor/SceneShaderIdeDialog.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/SceneNodes.h"
#include "plugit/runtime/LiveSceneRuntime.h"
#include "plugit/runtime/OpenGl3DPbrEngine.h"
#include "plugit/runtime/OpenGl3DPbrShaders.h"
#include "plugit/runtime/OpenGlMultipassFbo.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include "plugit/runtime/SceneGpuRenderer.h"
#include <array>
#include <cmath>
#include <cstdint>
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

TEST_CASE("Wave 4: PlugitAudioProcessor transport atomics update liveBeat/liveBpm with zero heap allocs",
          "[wave4][runtime][transport]")
{
    runtime::PlugitAudioProcessor proc;
    nodes::registerAllBuiltinNodes(proc.registry());
    proc.prepareToPlay(48000.0, 512);

    const double beat0 = proc.liveBeat();
    REQUIRE(proc.liveBpm() == Catch::Approx(120.0));

    juce::AudioBuffer<float> buf(2, 512);
    buf.clear();
    juce::MidiBuffer midi;
    {
        plugit::testing::ScopedNoAllocs guard;
        for (int b = 0; b < 10; ++b)
            proc.processBlock(buf, midi);
        REQUIRE(guard.count() == 0);
    }

    // 5120 samples @ 48kHz = 0.106667 sec -> at 120 BPM (2 beats/sec) = ~0.21333 beats
    const double expectedDelta = (5120.0 / 48000.0) * (120.0 / 60.0);
    REQUIRE(proc.liveBeat() - beat0 == Catch::Approx(expectedDelta).margin(1e-4));
}

TEST_CASE("Wave 4: LiveSceneRuntime produces deep-owned 3D snapshot and transparent 2D HUD overlay over 3D",
          "[wave4][runtime][snapshot][hud]")
{
    OptionalJuceGuiGuard gui;

    runtime::PlugitAudioProcessor proc;
    nodes::registerAllBuiltinNodes(proc.registry());

    uint64_t shapeId = 0, partId = 0, viewId = 0, scriptId = 0, rootId = 0;
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        auto& doc = proc.patchDocument();
        doc.clear(false);
        shapeId  = doc.addNode(proc.registry(), "scene3d.shape",     60.0f, 60.0f, false);
        partId   = doc.addNode(proc.registry(), "scene3d.particles", 60.0f, 180.0f, false);
        viewId   = doc.addNode(proc.registry(), "scene3d.view",      280.0f, 60.0f, false);
        scriptId = doc.addNode(proc.registry(), "scene.script",      280.0f, 200.0f, false);
        rootId   = doc.addNode(proc.registry(), "scene.root",        520.0f, 120.0f, false);
        REQUIRE(shapeId != 0);
        REQUIRE(partId != 0);
        REQUIRE(viewId != 0);
        REQUIRE(scriptId != 0);
        REQUIRE(rootId != 0);

        if (auto* sn = doc.findNode(scriptId); sn && sn->processor) {
            const std::string hudJs =
                "const c = canvas(1);\n"
                "c.size(320, 200);\n"
                "c.rect({ x: 16, y: 14, w: 120, h: 40, fill: \"#22d3ee\" });\n";
            sn->processor->setProgramSource(hudJs);
            sn->state["code"] = hudJs;
        }

        REQUIRE(doc.addCable(core::SignalType::SceneObject, shapeId,  0, viewId, 0, false) != 0);
        REQUIRE(doc.addCable(core::SignalType::SceneObject, partId,   0, viewId, 0, false) != 0);
        REQUIRE(doc.addCable(core::SignalType::SceneObject, viewId,   0, rootId, 4, false) != 0);
        REQUIRE(doc.addCable(core::SignalType::SceneObject, scriptId, 0, rootId, 4, false) != 0);
    }

    proc.prepareToPlay(48000.0, 256);

    core::VisualTelemetryFrame tele{};
    tele.rmsL = 0.25f;
    tele.rmsR = 0.25f;

    auto& live = proc.liveSceneRuntime();
    live.setPausedWhenHidden(false);
    // Run a few frames so script worker compiles & populates Canvas 1
    for (int i = 0; i < 6; ++i) {
        tele.elapsedSeconds += 1.0 / 30.0;
        live.tickAndRender(proc, tele, 320, 200, 1.0f / 30.0f);
        juce::Thread::sleep(12);
    }

    runtime::Scene3DRenderSnapshot snap;
    REQUIRE(live.copy3DRenderSnapshot(snap));
    REQUIRE(snap.revision > 0);
    REQUIRE_FALSE(snap.packet.objects.empty());
    REQUIRE_FALSE(snap.ownedMeshes.empty());
    const core::scene::MeshData* ownedPtr = snap.packet.objects[0].mesh;
    REQUIRE(ownedPtr != nullptr);
    REQUIRE(ownedPtr >= snap.ownedMeshes.data());
    REQUIRE(ownedPtr < snap.ownedMeshes.data() + snap.ownedMeshes.size());
    REQUIRE(ownedPtr->valid);
    REQUIRE(snap.packet.particles.data() == snap.ownedParticles.data());

    // Advancing live runtime must not corrupt the snapshot already copied
    const size_t expectedVerts = ownedPtr->vertices.size();
    live.tickAndRender(proc, tele, 320, 200, 1.0f / 30.0f);
    REQUIRE(snap.packet.objects[0].mesh->vertices.size() == expectedVerts);

    // Ensure transparent 2D HUD overlay is built when 2D script/overlay sits over 3D scene
    REQUIRE(live.has2DOverlay());
    const auto& hudImg = live.get2DOverlayImage();
    REQUIRE(hudImg.isValid());
    REQUIRE(hudImg.getWidth() == 320);
    REQUIRE(hudImg.getHeight() == 200);
    // Corner inside rect (x=24, y=24) should have opaque cyan pixels; outside (x=300, y=180) transparent
    REQUIRE(hudImg.getPixelAt(24, 24).getAlpha() > 200);
    REQUIRE(hudImg.getPixelAt(300, 180).getAlpha() == 0);
}

TEST_CASE("Wave 4: OpenGl3DPbrEngine dynamic sky, planar mirror reflection & content mesh hashing",
          "[wave4][opengl][sky][mirror]")
{
    core::scene::SkyDesc noon{};
    noon.sunHeightDeg = 60.0f;
    noon.sunTurnDeg = 30.0f;
    noon.turbidity = 2.0f;
    const auto skyNoon = runtime::OpenGl3DPbrEngine::computeSkyAtmosphere(noon);

    core::scene::SkyDesc night{};
    night.sunHeightDeg = -30.0f;
    night.sunTurnDeg = 30.0f;
    night.turbidity = 2.0f;
    const auto skyNight = runtime::OpenGl3DPbrEngine::computeSkyAtmosphere(night);

    REQUIRE(skyNoon.sunDir.y > 0.7f);
    REQUIRE(skyNight.sunDir.y < -0.4f);
    REQUIRE(skyNoon.zenithCol.z > skyNight.zenithCol.z * 3.0f);
    REQUIRE(skyNoon.horizonCol.x > skyNight.horizonCol.x * 3.0f);

    // Floor mirror at y=0 (normal +Y): eye (1, 4, 5) must reflect to (1, -4, 5)
    const auto floorMirror = runtime::OpenGl3DPbrEngine::computePlanarMirrorCamera(
        core::scene::Mat4::identity(),
        {1.0f, 4.0f, 5.0f},
        {0.0f, 1.0f, 0.0f},
        {0.0f, 1.0f, 0.0f},
        60.0f, 1.0f, 0.1f, 100.0f);
    REQUIRE(floorMirror.planeNormal.y == Catch::Approx(1.0f).margin(1e-4f));
    REQUIRE(floorMirror.eye.x == Catch::Approx(1.0f).margin(1e-4f));
    REQUIRE(floorMirror.eye.y == Catch::Approx(-4.0f).margin(1e-4f));
    REQUIRE(floorMirror.eye.z == Catch::Approx(5.0f).margin(1e-4f));
    REQUIRE(floorMirror.target.y == Catch::Approx(-1.0f).margin(1e-4f));

    // Tilted/vertical mirror at z=-2 facing +Z (local +Y rotated +90 deg around X)
    const core::scene::Mat4 wallModel = core::scene::Mat4::fromTrs(
        {0.0f, 1.0f, -2.0f}, {90.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f});
    const auto wallMirror = runtime::OpenGl3DPbrEngine::computePlanarMirrorCamera(
        wallModel,
        {0.0f, 2.0f, 3.0f},
        {0.0f, 1.0f, 0.0f},
        {0.0f, 1.0f, 0.0f},
        60.0f, 1.0f, 0.1f, 100.0f);
    REQUIRE(std::abs(wallMirror.planeNormal.z) == Catch::Approx(1.0f).margin(1e-3f));
    REQUIRE(wallMirror.eye.z == Catch::Approx(-7.0f).margin(1e-3f));

    // Content hash parity across copies vs distinct shapes
    const auto s1 = core::scene::MeshGenerator::createParametric(core::scene::Shape3DKind::Sphere, 0.5f, 12);
    const auto s2 = s1;
    const auto b1 = core::scene::MeshGenerator::createParametric(core::scene::Shape3DKind::Box, 0.5f, 12);
    REQUIRE(runtime::OpenGl3DPbrEngine::hashMeshContent(s1) == runtime::OpenGl3DPbrEngine::hashMeshContent(s2));
    REQUIRE(runtime::OpenGl3DPbrEngine::hashMeshContent(s1) != runtime::OpenGl3DPbrEngine::hashMeshContent(b1));
}

TEST_CASE("Wave 4: PBR shader includes mirror uniforms, MultipassFbo takes live transport/params & Shader IDE stays non-overlapping",
          "[wave4][shader][ide]")
{
    OptionalJuceGuiGuard gui;

    const std::string pbrFs = runtime::OpenGl3DPbrShaders::pbrGeometryFragmentShader(std::nullopt);
    std::string valErr;
    REQUIRE(runtime::OpenGl3DPbrShaders::validateGlsl330Syntax(pbrFs, valErr));
    REQUIRE(pbrFs.find("uIsMirror") != std::string::npos);
    REQUIRE(pbrFs.find("uMirrorViewProj") != std::string::npos);
    REQUIRE(pbrFs.find("uMirrorTex") != std::string::npos);

    const std::string mpCode =
        "// @buffer A\n"
        "void mainImage(out vec4 fragColor, in vec2 fragCoord) {\n"
        "    vec2 uv = fragCoord / iResolution.xy;\n"
        "    fragColor = vec4(uv.x * iParam[0], fract(iBeat), 0.25, 1.0);\n"
        "}\n"
        "// @image\n"
        "void mainImage(out vec4 fragColor, in vec2 fragCoord) {\n"
        "    fragColor = readA(fragCoord / iResolution.xy);\n"
        "}\n";
    const auto transpiled = core::scene::GlslShaderTranspiler::transpile(mpCode);
    REQUIRE(transpiled.valid);
    REQUIRE(transpiled.usesBufferA);
    REQUIRE((transpiled.usedParamsMask & 1ull) != 0);

    runtime::OpenGlMultipassFbo fbo;
    fbo.setSource(mpCode);
    std::array<float, 60> p{};
    p.fill(0.5f);
    p[0] = 0.85f;
    core::VisualTelemetryFrame tele{};
    tele.rmsL = 0.3f;
    fbo.updateAudioAndParams(tele, p, 0.4f, 0.6f, true, 12.5, 128.0, true);

    runtime::PlugitAudioProcessor proc;
    nodes::registerAllBuiltinNodes(proc.registry());
    editor::SceneShaderIdeDialog dlg(proc, 0, editor::SceneShaderIdeDialog::IdeMode::GlslMultipass, {});
    dlg.setSize(960, 620);
    dlg.setCodeText(mpCode);
    dlg.runOrValidateNow();
    REQUIRE_FALSE(dlg.hasDiagnosticError());
    REQUIRE(dlg.verifyNonOverlappingLayout());
}
