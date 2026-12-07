#pragma once
#include <juce_graphics/juce_graphics.h>
#include "plugit/core/scene/HdrEnvironmentLoader.h"
#include "plugit/core/scene/MeshGeometry.h"
#include "plugit/core/scene/SceneGraphTypes.h"
#include "plugit/core/scene/SceneMath.h"
#include <array>
#include <optional>
#include <span>
#include <vector>

namespace plugit::runtime {

struct Scene3DRenderObject {
    const core::scene::MeshData* mesh = nullptr;
    core::scene::Mat4 model = core::scene::Mat4::identity();
    core::scene::PbrMaterialDesc material{};
    std::optional<core::scene::SurfaceProgramDesc> surfaceProgram{};
    bool isMirror = false;
    bool wireframe = false;
};

struct Scene3DInstancedBatch {
    const core::scene::MeshData* mesh = nullptr;
    core::scene::PbrMaterialDesc material{};
    std::optional<core::scene::SurfaceProgramDesc> surfaceProgram{};
    std::vector<core::scene::Mat4> instanceModels;
    std::vector<float> instanceFft;
};

struct ParticleRenderStyle {
    core::scene::ColorRgba colorStart{0.98f, 0.42f, 0.14f, 0.90f};
    core::scene::ColorRgba colorEnd{0.32f, 0.88f, 1.45f, 0.0f};
    float particleSize = 0.16f;
    uint8_t shapeKind = 0; // 0=Circle, 1=SoftGlow, 2=Quad, 3=Spark
};

struct Scene3DRenderPacket {
    int width = 320;
    int height = 200;
    core::scene::Vec3 cameraEye{0.0f, 2.2f, 5.5f};
    core::scene::Vec3 cameraTarget{0.0f, 0.4f, 0.0f};
    core::scene::Vec3 cameraUp{0.0f, 1.0f, 0.0f};
    float fovDeg = 50.0f;
    bool orthographic = false;
    float orthoHalfHeight = 3.0f;
    float nearZ = 0.08f;
    float farZ = 150.0f;
    bool wireframe = false;
    bool showLights = false;

    std::vector<Scene3DRenderObject> objects;
    std::vector<Scene3DInstancedBatch> instancedBatches;
    std::vector<core::scene::Light3DDesc> lights;
    core::scene::SkyDesc sky{};
    core::scene::FogDesc fog{};
    core::scene::PostProcess3DDesc postProcess{};
    ParticleRenderStyle particleStyle{};
    std::span<const core::scene::ParticleState> particles{};

    // HDR Environment & Split-Sum IBL (5.102)
    std::string envMapPath;
    core::scene::BuiltinHdrPreset envPreset = core::scene::BuiltinHdrPreset::StudioSoftbox;
    float envRotationDeg = 0.0f;
    float envIntensity = 1.0f;
    float envBlur = 0.0f;
    bool showEnvBackdrop = false;
    uint32_t taaFrameIndex = 0;
    const core::scene::IblPrecomputeBundle* activeIbl = nullptr;
};

// Deterministic pure-CPU 3D PBR rasterizer providing GfxBackend::Software parity (5.107),
// Cook-Torrance GGX shading, Composable Surface evaluation, exponential height fog,
// particle splats, Bloom + Cel edge outline post-process, and Moller-Trumbore ray picking.
class SceneSoftwareRasterizer {
public:
    static void renderFrame(const Scene3DRenderPacket& packet, juce::Image& targetImage);

    [[nodiscard]] static bool pickMeshRay(
        const core::scene::Ray3& ray,
        const core::scene::MeshData& mesh,
        const core::scene::Mat4& model,
        float& outDist) noexcept;
};

} // namespace plugit::runtime
