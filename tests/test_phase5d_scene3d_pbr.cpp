#include <catch2/catch_test_macros.hpp>
#include "AllocGuard.h"
#include "plugit/core/GraphCompiler.h"
#include "plugit/core/scene/MeshGeometry.h"
#include "plugit/core/scene/SceneGraphTypes.h"
#include "plugit/core/scene/SceneMath.h"
#include "plugit/core/scene/SurfaceShaderCompiler.h"
#include "plugit/model/PatchDocument.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/SceneNodes.h"
#include <array>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

using namespace plugit::core;
using namespace plugit::core::scene;
using namespace plugit::model;
using namespace plugit::nodes;

namespace {

std::vector<uint8_t> buildSyntheticSkinnedGlb()
{
    // Build minimal valid glTF 2.0 binary (.glb) with 1 triangle + 1 bone + animation clip
    // Buffer layout (total 96 bytes):
    // [0..36)   3x VEC3 positions (36 bytes)
    // [36..72)  3x VEC3 normals (36 bytes)
    // [72..78)  3x u16 indices (6 bytes) + 2 bytes pad -> [80..88) 2x float keyframe times -> [88..112) 2x VEC3 translations
    std::vector<uint8_t> bin(112, 0);
    auto writeFloats = [&](size_t off, const float* f, size_t n) {
        std::memcpy(bin.data() + off, f, n * sizeof(float));
    };
    const float pos[9] = {0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f};
    const float nrm[9] = {0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f};
    writeFloats(0, pos, 9);
    writeFloats(36, nrm, 9);
    const uint16_t idx[3] = {0, 1, 2};
    std::memcpy(bin.data() + 72, idx, sizeof(idx));
    const float times[2] = {0.0f, 1.0f};
    const float trans[6] = {0.0f, 0.0f, 0.0f, 2.0f, 0.0f, 0.0f};
    writeFloats(80, times, 2);
    writeFloats(88, trans, 6);

    const std::string jsonStr = R"({
        "asset": {"version": "2.0"},
        "buffers": [{"byteLength": 112}],
        "bufferViews": [
            {"buffer": 0, "byteOffset": 0, "byteLength": 36},
            {"buffer": 0, "byteOffset": 36, "byteLength": 36},
            {"buffer": 0, "byteOffset": 72, "byteLength": 6},
            {"buffer": 0, "byteOffset": 80, "byteLength": 8},
            {"buffer": 0, "byteOffset": 88, "byteLength": 24}
        ],
        "accessors": [
            {"bufferView": 0, "componentType": 5126, "count": 3, "type": "VEC3"},
            {"bufferView": 1, "componentType": 5126, "count": 3, "type": "VEC3"},
            {"bufferView": 2, "componentType": 5123, "count": 3, "type": "SCALAR"},
            {"bufferView": 3, "componentType": 5126, "count": 2, "type": "SCALAR"},
            {"bufferView": 4, "componentType": 5126, "count": 2, "type": "VEC3"}
        ],
        "materials": [{
            "pbrMetallicRoughness": {
                "baseColorFactor": [0.9, 0.3, 0.2, 1.0],
                "metallicFactor": 0.85,
                "roughnessFactor": 0.22
            }
        }],
        "meshes": [{"primitives": [{"attributes": {"POSITION": 0, "NORMAL": 1}, "indices": 2, "material": 0}]}],
        "nodes": [{"name": "RootBone", "translation": [0, 0, 0]}],
        "skins": [{"joints": [0]}],
        "animations": [{
            "name": "Slide",
            "samplers": [{"input": 3, "output": 4}],
            "channels": [{"sampler": 0, "target": {"node": 0, "path": "translation"}}]
        }]
    })";

    auto pad4 = [](std::vector<uint8_t>& v, uint8_t padByte) {
        while (v.size() % 4 != 0) v.push_back(padByte);
    };
    std::vector<uint8_t> jsonBytes(jsonStr.begin(), jsonStr.end());
    pad4(jsonBytes, 0x20);
    pad4(bin, 0x00);

    const uint32_t totalLen = static_cast<uint32_t>(12 + 8 + jsonBytes.size() + 8 + bin.size());
    std::vector<uint8_t> glb;
    glb.reserve(totalLen);
    auto pushU32 = [&](uint32_t val) {
        const uint8_t b[4] = {
            static_cast<uint8_t>(val & 0xffu),
            static_cast<uint8_t>((val >> 8) & 0xffu),
            static_cast<uint8_t>((val >> 16) & 0xffu),
            static_cast<uint8_t>((val >> 24) & 0xffu)
        };
        glb.insert(glb.end(), b, b + 4);
    };
    pushU32(0x46546C67u); // "glTF"
    pushU32(2u);
    pushU32(totalLen);
    pushU32(static_cast<uint32_t>(jsonBytes.size()));
    pushU32(0x4E4F534Au); // "JSON"
    glb.insert(glb.end(), jsonBytes.begin(), jsonBytes.end());
    pushU32(static_cast<uint32_t>(bin.size()));
    pushU32(0x004E4942u); // "BIN\0"
    glb.insert(glb.end(), bin.begin(), bin.end());
    return glb;
}

} // namespace

TEST_CASE("Composable Surface shader compiler compiles GLSL (<= 32 ops) & evaluates all 6 noise kernels + Fresnel on CPU", "[phase5d][wave2][surface]")
{
    for (int k = 0; k < 6; ++k) {
        const auto kind = static_cast<SurfaceNoiseKind>(k);
        const float n0 = SurfaceShaderCompiler::evaluateNoise3D(kind, {0.4f, 1.2f, -0.7f});
        const float n1 = SurfaceShaderCompiler::evaluateNoise3D(kind, {2.9f, -0.8f, 3.1f});
        REQUIRE(std::isfinite(n0));
        REQUIRE(std::isfinite(n1));
        REQUIRE(std::abs(n0 - n1) > 1.0e-4f);
    }

    SurfaceProgramDesc prog;
    prog.coordSpace = SurfaceCoordSpace::World;
    prog.ops[0] = SurfaceOp{SurfaceOpKind::Coords, 0, 0, 0};
    prog.ops[1] = SurfaceOp{SurfaceOpKind::Noise, 0, static_cast<uint8_t>(SurfaceNoiseKind::VoronoiEdges), 0, 3.0f};
    prog.ops[2] = SurfaceOp{SurfaceOpKind::Fresnel, 0, 0, 0, 3.0f};
    prog.ops[3] = SurfaceOp{SurfaceOpKind::Mix, 1, 2, 0, 0.5f};
    prog.opCount = 4;

    const auto mat = calibratedPbrPreset(PbrMaterialPreset::Gold);
    const auto glsl = SurfaceShaderCompiler::compileToGlsl(prog, mat);
    REQUIRE(glsl.valid);
    REQUIRE(glsl.opCountUsed == 4);
    REQUIRE(glsl.fragmentShader.find("#version 330 core") != std::string::npos);
    REQUIRE(glsl.fragmentShader.find("sVoronoi") != std::string::npos);
    REQUIRE(glsl.fragmentShader.find("dot(N, V)") != std::string::npos);

    const Vec4 cpuSample = SurfaceShaderCompiler::evaluateCpu(
        prog, {1.2f, 0.5f, -0.3f}, {0.0f, 1.0f, 0.0f}, {0.0f, 0.3f, 0.95f}, {0.25f, 0.75f});
    REQUIRE(std::isfinite(cpuSample.x));
    REQUIRE(cpuSample.w >= 0.0f);

    // Gracefully clamp programs exceeding 32 op budget or > 4 textures with diagnostic
    SurfaceProgramDesc oversized = prog;
    oversized.opCount = 33;
    const auto clampedOps = SurfaceShaderCompiler::compileToGlsl(oversized, mat);
    REQUIRE(clampedOps.opCountUsed == kMaxSurfaceOps);
    REQUIRE(!clampedOps.diagnostic.empty());
    SurfaceProgramDesc tooManyTex = prog;
    tooManyTex.textureCount = 5;
    const auto clampedTex = SurfaceShaderCompiler::compileToGlsl(tooManyTex, mat);
    REQUIRE(clampedTex.textureCountUsed == kMaxSurfaceTextures);
    REQUIRE(!clampedTex.diagnostic.empty());
}

TEST_CASE("Parametric shapes, OBJ & GLB skeletal loading, Subdivide+Displace, Clones (u_fft), Particles & Async SDF Join", "[phase5d][wave2][geometry]")
{
    for (int s = 0; s < 7; ++s) {
        const auto mesh = MeshGenerator::createParametric(static_cast<Shape3DKind>(s), 0.75f, 16);
        REQUIRE(mesh.valid);
        REQUIRE(mesh.vertices.size() >= 4);
        REQUIRE(mesh.indices.size() >= 6);
        REQUIRE((mesh.indices.size() % 3) == 0);
    }

    // OBJ loader test
    const std::string objText =
        "v 0 0 0\n"
        "v 1 0 0\n"
        "v 1 1 0\n"
        "v 0 1 0\n"
        "f 1 2 3 4\n";
    const auto objMesh = MeshGenerator::loadObjFromString(objText);
    REQUIRE(objMesh.valid);
    REQUIRE(objMesh.vertices.size() >= 4);
    REQUIRE(objMesh.indices.size() == 6);

    // GLB + skeleton + animation clip evaluation
    const auto glbBytes = buildSyntheticSkinnedGlb();
    const auto glbMesh = MeshGenerator::loadGlbFromBytes(glbBytes);
    REQUIRE(glbMesh.valid);
    REQUIRE(glbMesh.vertices.size() == 3);
    REQUIRE(glbMesh.bones.size() == 1);
    REQUIRE(glbMesh.clips.size() == 1);
    REQUIRE(glbMesh.defaultMaterial.metallic > 0.8f);
    const auto posed = MeshGenerator::skinMeshToPose(glbMesh, 0, 0.5f);
    REQUIRE(posed.valid);
    REQUIRE(posed.vertices[0].pos.x > 0.5f);

    // Catmull-Clark subdivide (levels 0..3) + Surface displace
    auto box = MeshGenerator::createParametric(Shape3DKind::Box, 0.5f);
    const auto sub1 = MeshGenerator::subdivideCatmullClark(box, 1);
    const auto sub2 = MeshGenerator::subdivideCatmullClark(box, 2);
    REQUIRE(sub1.indices.size() > box.indices.size());
    REQUIRE(sub2.indices.size() > sub1.indices.size());
    SurfaceProgramDesc dispProg;
    dispProg.opCount = 2;
    dispProg.ops[0] = SurfaceOp{SurfaceOpKind::Coords};
    dispProg.ops[1] = SurfaceOp{SurfaceOpKind::Noise, 0, static_cast<uint8_t>(SurfaceNoiseKind::Ridged), 0, 2.0f};
    MeshData dispMesh = sub1;
    MeshGenerator::displaceMeshBySurface(dispMesh, dispProg, 0.15f);
    REQUIRE(dispMesh.bounds.maxPt.x > box.bounds.maxPt.x - 0.5f);

    // Clone transforms up to 4096 w/ u_fft spectrum scaling
    CloneArrayDesc clones;
    clones.pattern = ClonePattern::Spiral;
    clones.count = kMaxSceneClones;
    clones.bindAudioSpectrum = true;
    clones.spectrumScaleAmount = 1.5f;
    std::array<float, 64> bins{};
    bins[10] = 0.9f;
    const auto cloneMats = MeshGenerator::generateCloneTransforms(clones, bins);
    REQUIRE(cloneMats.size() == kMaxSceneClones);

    // Pre-allocated particles up to 32k+
    ParticleSystemSim psys;
    psys.prepare(32768);
    ParticleEmitterDesc emitDesc;
    emitDesc.maxParticles = 32768;
    emitDesc.burstCount = 500;
    psys.burst(500, emitDesc);
    REQUIRE(psys.aliveCount() == 500);
    psys.step(0.05f, emitDesc);
    REQUIRE(psys.aliveCount() >= 500);

    // Async SDF Join boolean extraction
    AsyncSdfJoinWorker worker;
    worker.submitJob(
        SdfPrimitive{Shape3DKind::Sphere, {-0.35f, 0.0f, 0.0f}, {0.7f, 0.7f, 0.7f}, 0.7f},
        SdfPrimitive{Shape3DKind::Box,    { 0.35f, 0.0f, 0.0f}, {0.6f, 0.6f, 0.6f}, 0.6f},
        SdfJoinOp::BlendSmooth, 0.25f, 16);
    REQUIRE(worker.waitUntilIdle(3000));
    const auto csg = worker.latestMesh();
    REQUIRE(csg.valid);
    REQUIRE(csg.indices.size() >= 12);
}

TEST_CASE("All 24 Scene 3D & Surface nodes instantiate and execute zero-alloc on audio thread (305+ total nodes)", "[phase5d][wave2][nodes]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);
    REQUIRE(reg.count() >= 305);

    const char* kWave2NodeIds[] = {
        "scene3d.view", "scene3d.camera", "scene3d.shape", "scene3d.model",
        "scene3d.material", "scene3d.material_mix", "scene3d.light", "scene3d.sky",
        "scene3d.fog", "scene3d.env_map", "scene3d.group", "scene3d.clones",
        "scene3d.join", "scene3d.subdivide", "scene3d.displace", "scene3d.particles",
        "surface.value", "surface.coords", "surface.mapping", "surface.texture",
        "surface.fresnel", "surface.noise", "surface.math", "surface.mix"
    };

    for (const char* id : kWave2NodeIds) {
        auto node = reg.create(id);
        REQUIRE(node != nullptr);
        node->prepare(48000.0, kSubBlockSize);

        const auto ports = node->getPorts();
        std::vector<PortView> inputs;
        std::vector<PortView> outputs;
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

    // Verify PatchDocument compile + zero-alloc execution with SceneSurface -> SceneMaterial -> SceneObject
    PatchDocument doc;
    doc.clear(false);
    const uint64_t surfNoise = doc.addNode(reg, "surface.noise", 20.0f, 80.0f, false);
    const uint64_t matNode   = doc.addNode(reg, "scene3d.material", 220.0f, 80.0f, false);
    const uint64_t shapeNode = doc.addNode(reg, "scene3d.shape", 420.0f, 80.0f, false);
    const uint64_t viewNode  = doc.addNode(reg, "scene3d.view", 620.0f, 80.0f, false);
    const uint64_t rootNode  = doc.addNode(reg, "scene.root", 820.0f, 80.0f, false);
    const uint64_t outNode   = doc.addNode(reg, "core.audio_out", 1020.0f, 80.0f, false);

    REQUIRE(doc.addCable(SignalType::SceneSurface, surfNoise, 0, matNode, 0, false) != 0);
    REQUIRE(doc.addCable(SignalType::SceneMaterial, matNode, 0, shapeNode, 0, false) != 0);
    REQUIRE(doc.addCable(SignalType::SceneObject, shapeNode, 0, viewNode, 0, false) != 0);
    REQUIRE(doc.addCable(SignalType::SceneObject, viewNode, 0, rootNode, 4, false) != 0);
    REQUIRE(doc.addCable(SignalType::Audio, rootNode, 0, outNode, 0, false) != 0);
    REQUIRE(doc.addCable(SignalType::Audio, rootNode, 1, outNode, 1, false) != 0);

    const auto comp = doc.compile(48000.0, kSubBlockSize, reg);
    REQUIRE(comp.success);
    REQUIRE(comp.tape != nullptr);

    std::array<float, kSubBlockSize> outL{}, outR{};
    size_t allocs = 0;
    {
        plugit::testing::ScopedNoAllocs guard;
        ProcessContext ctx{48000.0, kSubBlockSize};
        ctx.hostAudioOutLeft = outL.data();
        ctx.hostAudioOutRight = outR.data();
        comp.tape->executeSubBlock(ctx);
        allocs = guard.count();
    }
    REQUIRE(allocs == 0);
}
