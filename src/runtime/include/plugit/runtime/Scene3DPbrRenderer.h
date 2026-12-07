#pragma once
#include <juce_graphics/juce_graphics.h>
#include "plugit/core/scene/SurfaceShaderCompiler.h"
#include "plugit/runtime/SceneSoftwareRasterizer.h"
#include "plugit/runtime/ShaderCache.h"
#include <cstddef>
#include <string>
#include <string_view>
#include <unordered_map>

namespace plugit::runtime {

// Manages 3D PBR scene rendering, GLSL shader caching via ShaderCache, planar mirrors (<= 4),
// viewport ray-picking, and GfxBackend::OpenGL / GfxBackend::Software parity (5.89-5.107).
class Scene3DPbrRenderer {
public:
    explicit Scene3DPbrRenderer(juce::File customShaderCacheDir = {});

    void setBackend(core::scene::GfxBackend backend) noexcept { backend_ = backend; }
    [[nodiscard]] core::scene::GfxBackend backend() const noexcept { return backend_; }

    [[nodiscard]] core::scene::CompiledSurfaceGlsl prepareSurfaceShader(
        const core::scene::SurfaceProgramDesc& prog,
        const core::scene::PbrMaterialDesc& mat,
        std::string_view glVendor = "Plugit",
        std::string_view glRenderer = "SoftwarePBR",
        std::string_view glVersion = "3.30");

    [[nodiscard]] juce::Image renderPacketToImage(const Scene3DRenderPacket& packet);
    void renderPacketInto(const Scene3DRenderPacket& packet, juce::Image& targetImage);

    [[nodiscard]] bool pickObjectRay(
        const Scene3DRenderPacket& packet,
        float normX,
        float normY,
        size_t& outObjIndex,
        float& outDist) const noexcept;

    [[nodiscard]] const std::string& lastShaderKey() const noexcept { return lastShaderKey_; }
    [[nodiscard]] size_t compiledShaderCount() const noexcept { return compiledShaders_.size(); }
    [[nodiscard]] size_t shaderCacheHits() const noexcept { return cacheHits_; }
    [[nodiscard]] size_t mirrorPassCountLastFrame() const noexcept { return mirrorPassCountLastFrame_; }

    [[nodiscard]] const core::scene::IblPrecomputeBundle& ensureCachedIbl(
        core::scene::BuiltinHdrPreset preset,
        const std::string& customHdrPath = {});

private:
    core::scene::GfxBackend backend_ = core::scene::GfxBackend::Software;
    ShaderCache shaderCache_;
    std::unordered_map<std::string, core::scene::CompiledSurfaceGlsl> compiledShaders_;
    std::string lastShaderKey_;
    size_t cacheHits_ = 0;
    size_t mirrorPassCountLastFrame_ = 0;
    juce::Image frameBuffer_;

    core::scene::IblPrecomputeBundle cachedIbl_;
    core::scene::BuiltinHdrPreset cachedEnvPreset_ = core::scene::BuiltinHdrPreset::StudioSoftbox;
    std::string cachedEnvPath_;
    bool hasCachedIbl_ = false;
};

} // namespace plugit::runtime
