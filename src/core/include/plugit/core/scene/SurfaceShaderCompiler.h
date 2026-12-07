#pragma once
#include "plugit/core/scene/SceneGraphTypes.h"
#include "plugit/core/scene/SceneMath.h"
#include <string>

namespace plugit::core::scene {

struct CompiledSurfaceGlsl {
    bool valid = true;
    uint8_t opCountUsed = 0;
    uint8_t textureCountUsed = 0;
    std::string vertexShader;
    std::string fragmentShader;
    std::string diagnostic;
};

// Compiles a Composable GPU Surface node graph (<= 32 ops, <= 4 textures) into cached GLSL 330
// shaders and provides exact CPU parity evaluation for all 6 procedural noise kernels + Fresnel (5.95-5.97).
class SurfaceShaderCompiler {
public:
    [[nodiscard]] static CompiledSurfaceGlsl compileToGlsl(
        const SurfaceProgramDesc& prog,
        const PbrMaterialDesc& baseMat);

    [[nodiscard]] static float evaluateNoise3D(SurfaceNoiseKind kind, Vec3 p) noexcept;

    [[nodiscard]] static Vec4 evaluateCpu(
        const SurfaceProgramDesc& prog,
        Vec3 worldPos,
        Vec3 normal,
        Vec3 viewDir,
        Vec2 uv) noexcept;
};

} // namespace plugit::core::scene
