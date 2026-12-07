#include <catch2/catch_test_macros.hpp>
#include "plugit/core/scene/MeshGeometry.h"
#include "plugit/core/scene/SceneGraphTypes.h"
#include "plugit/core/scene/SceneMath.h"
#include "plugit/runtime/Scene3DPbrRenderer.h"
#include <juce_core/juce_core.h>
#include <set>

using namespace plugit::core::scene;
using namespace plugit::runtime;

TEST_CASE("Scene3DPbrRenderer software PBR rasterizer renders multi-light scene, Composable Surface, Fog, Particles & Bloom", "[phase5d][wave2][runtime]")
{
    const auto tempCacheDir = juce::File::getSpecialLocation(juce::File::tempDirectory)
        .getChildFile("plugit_test_scene3d_shader_cache");
    tempCacheDir.deleteRecursively();

    Scene3DPbrRenderer renderer(tempCacheDir);
    REQUIRE(renderer.backend() == GfxBackend::Software);

    const auto boxMesh = MeshGenerator::createParametric(Shape3DKind::Box, 0.8f);
    const auto sphereMesh = MeshGenerator::createParametric(Shape3DKind::Sphere, 0.65f, 16);
    const auto mirrorMesh = MeshGenerator::createParametric(Shape3DKind::Mirror, 2.2f);
    REQUIRE(boxMesh.valid);
    REQUIRE(sphereMesh.valid);
    REQUIRE(mirrorMesh.valid);

    SurfaceProgramDesc surf;
    surf.coordSpace = SurfaceCoordSpace::World;
    surf.ops[0] = SurfaceOp{SurfaceOpKind::Coords};
    surf.ops[1] = SurfaceOp{SurfaceOpKind::Noise, 0, static_cast<uint8_t>(SurfaceNoiseKind::VoronoiCells), 0, 2.5f};
    surf.ops[2] = SurfaceOp{SurfaceOpKind::Fresnel, 0, 0, 0, 2.5f};
    surf.ops[3] = SurfaceOp{SurfaceOpKind::Mix, 1, 2, 0, 0.45f};
    surf.opCount = 4;

    ParticleSystemSim psys;
    psys.prepare(256);
    ParticleEmitterDesc emitDesc;
    emitDesc.maxParticles = 256;
    emitDesc.burstCount = 80;
    psys.burst(80, emitDesc);
    psys.step(0.08f, emitDesc);

    Scene3DRenderPacket packet;
    packet.width = 240;
    packet.height = 150;
    packet.cameraEye = {0.0f, 1.8f, 4.8f};
    packet.cameraTarget = {0.0f, 0.2f, 0.0f};
    packet.showLights = true;
    packet.sky.sunHeightDeg = 32.0f;
    packet.fog.density = 0.025f;
    packet.postProcess.bloomEnabled = true;
    packet.postProcess.celOutline = true;
    packet.particles = psys.particles();

    Scene3DRenderObject boxObj;
    boxObj.mesh = &boxMesh;
    boxObj.model = Mat4::fromTrs({-1.15f, 0.45f, 0.0f}, {12.0f, 28.0f, 0.0f}, {1.0f, 1.0f, 1.0f});
    boxObj.material = calibratedPbrPreset(PbrMaterialPreset::Gold);
    boxObj.surfaceProgram = surf;
    packet.objects.push_back(boxObj);

    Scene3DRenderObject sphereObj;
    sphereObj.mesh = &sphereMesh;
    sphereObj.model = Mat4::fromTrs({1.15f, 0.5f, 0.1f}, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f});
    sphereObj.material = calibratedPbrPreset(PbrMaterialPreset::Neon);
    packet.objects.push_back(sphereObj);

    Scene3DRenderObject floorMirror;
    floorMirror.mesh = &mirrorMesh;
    floorMirror.isMirror = true;
    floorMirror.model = Mat4::fromTrs({0.0f, -0.55f, 0.0f}, {0.0f, 0.0f, 0.0f}, {1.6f, 1.0f, 1.6f});
    floorMirror.material = calibratedPbrPreset(PbrMaterialPreset::Chrome);
    packet.objects.push_back(floorMirror);

    Light3DDesc dirLight;
    dirLight.kind = Light3DKind::Directional;
    dirLight.direction = {-0.4f, -0.8f, -0.45f};
    dirLight.intensity = 3.0f;
    packet.lights.push_back(dirLight);

    Light3DDesc ptLight;
    ptLight.kind = Light3DKind::Point;
    ptLight.position = {0.2f, 1.6f, 1.4f};
    ptLight.color = {0.2f, 0.85f, 1.0f, 1.0f};
    ptLight.intensity = 2.4f;
    packet.lights.push_back(ptLight);

    const juce::Image img1 = renderer.renderPacketToImage(packet);
    REQUIRE(img1.isValid());
    REQUIRE(img1.getWidth() == 240);
    REQUIRE(img1.getHeight() == 150);
    REQUIRE(renderer.mirrorPassCountLastFrame() == 1);
    REQUIRE(renderer.compiledShaderCount() == 1);
    REQUIRE(!renderer.lastShaderKey().empty());

    // Render second time -> ShaderCache hit increments
    const juce::Image img2 = renderer.renderPacketToImage(packet);
    REQUIRE(img2.isValid());
    REQUIRE(renderer.shaderCacheHits() >= 1);

    // Ensure non-trivial shaded color variance across rendered frame (sky + gold surface + neon + outline)
    std::set<uint32_t> distinctColors;
    for (int y = 0; y < img1.getHeight(); y += 4) {
        for (int x = 0; x < img1.getWidth(); x += 4) {
            distinctColors.insert(img1.getPixelAt(x, y).getARGB());
        }
    }
    REQUIRE(distinctColors.size() > 35);

    // Viewport ray-picking hits placed objects cleanly and misses empty sky corner
    size_t hitIdx = 999;
    float hitDist = 0.0f;
    REQUIRE(renderer.pickObjectRay(packet, 0.50f, 0.65f, hitIdx, hitDist));
    REQUIRE(hitIdx < packet.objects.size());
    REQUIRE(hitDist > 0.1f);
    REQUIRE_FALSE(renderer.pickObjectRay(packet, 0.02f, 0.02f, hitIdx, hitDist));

    tempCacheDir.deleteRecursively();
}
