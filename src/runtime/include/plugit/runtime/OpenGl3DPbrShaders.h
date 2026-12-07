#pragma once
#include "plugit/core/scene/SceneGraphTypes.h"
#include <optional>
#include <string>
#include <string_view>

namespace plugit::runtime {

// Complete OpenGL 3.3 Core GLSL shader library for MNodes 3D PBR, Shadow Maps (16 layers),
// Equirectangular IBL, Clones Instancing, Particle Billboards, and Post-Processing (GTAO,
// 5-mip Bloom, DoF, TAA, Cel Outline, ACES Tonemapping & Grading) (5.89-5.107).
class OpenGl3DPbrShaders {
public:
    [[nodiscard]] static std::string shadowDepthVertexShader();
    [[nodiscard]] static std::string shadowDepthFragmentShader();

    [[nodiscard]] static std::string pbrGeometryVertexShader();
    [[nodiscard]] static std::string pbrGeometryFragmentShader(
        const std::optional<core::scene::SurfaceProgramDesc>& surfaceProg = std::nullopt);

    [[nodiscard]] static std::string skyDomeVertexShader();
    [[nodiscard]] static std::string skyDomeFragmentShader();

    [[nodiscard]] static std::string particleVertexShader();
    [[nodiscard]] static std::string particleFragmentShader();

    [[nodiscard]] static std::string fullscreenQuadVertexShader();
    [[nodiscard]] static std::string gtaoFragmentShader();
    [[nodiscard]] static std::string bloomExtractFragmentShader();
    [[nodiscard]] static std::string bloomBlurFragmentShader();
    [[nodiscard]] static std::string dofFragmentShader();
    [[nodiscard]] static std::string taaResolveFragmentShader();
    [[nodiscard]] static std::string celOutlineFragmentShader();
    [[nodiscard]] static std::string tonemapGradeFragmentShader();

    [[nodiscard]] static bool validateGlsl330Syntax(std::string_view src, std::string& outError);
};

} // namespace plugit::runtime
