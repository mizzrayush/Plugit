#pragma once
#include <juce_opengl/juce_opengl.h>
#include "plugit/core/scene/HdrEnvironmentLoader.h"
#include "plugit/core/scene/SceneGraphTypes.h"
#include "plugit/runtime/SceneSoftwareRasterizer.h"
#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace plugit::runtime {

// OpenGL 3.3 Core Hardware 3D PBR Engine:
// - 16-layer 1024x1024 PCF Shadow Map GL_TEXTURE_2D_ARRAY
// - <= 4 Planar Mirror 512x512 reflection FBO passes
// - Equirectangular .hdr Environment, Diffuse Irradiance, GGX Specular Mip Chain & BRDF LUT
// - Single & Instanced Clones / Particle Billboard rendering
// - Full HDR Post-Process Graph: GTAO -> 5-mip Bloom -> DoF -> TAA -> Cel Outline -> ACES Tonemap
class OpenGl3DPbrEngine {
public:
    OpenGl3DPbrEngine() = default;
    ~OpenGl3DPbrEngine() = default;

    OpenGl3DPbrEngine(const OpenGl3DPbrEngine&) = delete;
    OpenGl3DPbrEngine& operator=(const OpenGl3DPbrEngine&) = delete;

    // Safe from Message / UI thread (queued for upload on next GL tick)
    void setPendingIblBundle(const core::scene::IblPrecomputeBundle& bundle);
    void setPendingIblPreset(core::scene::BuiltinHdrPreset preset);

    struct SkyAtmosphereUniforms {
        core::scene::Vec3 sunDir{0.5f, 0.7f, 0.4f};
        core::scene::Vec3 zenithCol{0.08f, 0.22f, 0.55f};
        core::scene::Vec3 horizonCol{0.52f, 0.68f, 0.84f};
    };
    struct PlanarMirrorCamera {
        core::scene::Vec3 eye{};
        core::scene::Vec3 target{};
        core::scene::Vec3 up{0.0f, 1.0f, 0.0f};
        core::scene::Vec3 planeNormal{0.0f, 1.0f, 0.0f};
        core::scene::Mat4 viewProj = core::scene::Mat4::identity();
    };
    [[nodiscard]] static SkyAtmosphereUniforms computeSkyAtmosphere(const core::scene::SkyDesc& sky) noexcept;
    [[nodiscard]] static PlanarMirrorCamera computePlanarMirrorCamera(
        const core::scene::Mat4& mirrorModel,
        const core::scene::Vec3& camEye,
        const core::scene::Vec3& camTarget,
        const core::scene::Vec3& camUp,
        float fovDeg,
        float aspect,
        float nearZ,
        float farZ) noexcept;
    [[nodiscard]] static uint64_t hashMeshContent(const core::scene::MeshData& mesh) noexcept;

    // Strictly invoked inside active OpenGL 3.2/3.3 context
    void initialize(juce::OpenGLContext& ctx);
    void release(juce::OpenGLContext& ctx);
    void renderPacket(
        juce::OpenGLContext& ctx,
        const Scene3DRenderPacket& packet,
        int viewportW,
        int viewportH);
    void renderPacketToRect(
        juce::OpenGLContext& ctx,
        const Scene3DRenderPacket& packet,
        int dstX,
        int dstY,
        int dstW,
        int dstH);

    [[nodiscard]] bool isInitialized() const noexcept { return initialized_.load(std::memory_order_acquire); }
    [[nodiscard]] uint32_t drawCallCountLastFrame() const noexcept { return drawCallCount_.load(std::memory_order_relaxed); }
    [[nodiscard]] uint32_t shadowPassCountLastFrame() const noexcept { return shadowPassCount_.load(std::memory_order_relaxed); }
    [[nodiscard]] std::string lastGlError() const;

private:
    struct GpuMeshHandle {
        unsigned int vao = 0;
        unsigned int vbo = 0;
        unsigned int ebo = 0;
        uint32_t indexCount = 0;
        size_t versionHash = 0;
    };

    void ensureSceneFbos(int w, int h);
    void destroySceneFbos();
    void ensureAuxFbos();
    void destroyAuxFbos();
    void ensureEnvMatchesPacket(const Scene3DRenderPacket& packet);
    void uploadIblIfDirty();
    const GpuMeshHandle* ensureGpuMesh(const core::scene::MeshData* mesh);
    unsigned int ensureMaterialTexture(const std::string& path);
    std::unique_ptr<juce::OpenGLShaderProgram> compileCachedProgram(
        juce::OpenGLContext& ctx, const std::string& vs, const std::string& fs, const char* tag);
    juce::OpenGLShaderProgram* resolveSurfaceShader(
        juce::OpenGLContext& ctx,
        const std::optional<core::scene::SurfaceProgramDesc>& surf);

    void renderShadowPasses(juce::OpenGLContext& ctx, const Scene3DRenderPacket& packet,
                            std::array<core::scene::Mat4, 16>& lightMatrices,
                            std::array<int, 32>& lightShadowIndices,
                            uint32_t& outDrawCalls, uint32_t& outShadowPasses);
    void renderGeometryPass(
        juce::OpenGLContext& ctx,
        const Scene3DRenderPacket& packet,
        const core::scene::Mat4& viewProj,
        const core::scene::Vec3& camEye,
        const std::array<core::scene::Mat4, 16>& lightMatrices,
        const std::array<int, 32>& lightShadowIndices,
        const std::array<core::scene::Mat4, 4>& mirrorViewProjs,
        int activeMirrorCount,
        bool skipMirrors,
        uint32_t& outDrawCalls);
    void renderParticlesPass(
        juce::OpenGLContext& ctx,
        const Scene3DRenderPacket& packet,
        const core::scene::Mat4& viewProj,
        const core::scene::Vec3& camRight,
        const core::scene::Vec3& camUp,
        uint32_t& outDrawCalls);
    void drawFullscreenQuad();

    mutable std::mutex stateMutex_;
    core::scene::IblPrecomputeBundle pendingIbl_;
    bool iblDirty_ = false;
    std::string lastGlError_;

    std::atomic<bool> initialized_{false};
    std::atomic<uint32_t> drawCallCount_{0};
    std::atomic<uint32_t> shadowPassCount_{0};

    int sceneW_ = 0, sceneH_ = 0;
    unsigned int quadVao_ = 0, quadVbo_ = 0;
    unsigned int instVbo_ = 0;
    unsigned int partVao_ = 0, partCornerVbo_ = 0, partInstVbo_ = 0;

    unsigned int hdrFbo_ = 0, hdrColorTex_ = 0, hdrDepthTex_ = 0;
    unsigned int ppFbo_ = 0, ppTex_ = 0;
    unsigned int gtaoFbo_ = 0, gtaoTex_ = 0;
    unsigned int taaFbo_[2] = {0, 0};
    unsigned int taaTex_[2] = {0, 0};
    int taaReadIdx_ = 0;
    unsigned int bloomFbo_[5] = {0, 0, 0, 0, 0};
    unsigned int bloomTex_[5] = {0, 0, 0, 0, 0};
    unsigned int bloomScratchFbo_[5] = {0, 0, 0, 0, 0};
    unsigned int bloomScratchTex_[5] = {0, 0, 0, 0, 0};

    unsigned int shadowFbo_ = 0, shadowArrayTex_ = 0;
    unsigned int mirrorFbo_[4] = {0, 0, 0, 0};
    unsigned int mirrorTex_[4] = {0, 0, 0, 0};
    unsigned int mirrorDepth_[4] = {0, 0, 0, 0};

    unsigned int envTex_ = 0, irrTex_ = 0, prefilterTex_ = 0, brdfLutTex_ = 0;
    bool hasUploadedEnv_ = false;
    core::scene::BuiltinHdrPreset lastUploadedEnvPreset_ = core::scene::BuiltinHdrPreset::StudioSoftbox;
    std::string lastUploadedEnvPath_;

    std::unordered_map<uint64_t, GpuMeshHandle> meshCache_;
    std::unordered_map<uint64_t, std::unique_ptr<juce::OpenGLShaderProgram>> surfaceProgs_;
    std::unordered_map<std::string, unsigned int> materialTexCache_;
    unsigned int whiteTex_ = 0;

    std::unique_ptr<juce::OpenGLShaderProgram> shadowProg_;
    std::unique_ptr<juce::OpenGLShaderProgram> pbrDefaultProg_;
    std::unique_ptr<juce::OpenGLShaderProgram> skyProg_;
    std::unique_ptr<juce::OpenGLShaderProgram> particleProg_;
    std::unique_ptr<juce::OpenGLShaderProgram> gtaoProg_;
    std::unique_ptr<juce::OpenGLShaderProgram> bloomExtractProg_;
    std::unique_ptr<juce::OpenGLShaderProgram> bloomBlurProg_;
    std::unique_ptr<juce::OpenGLShaderProgram> dofProg_;
    std::unique_ptr<juce::OpenGLShaderProgram> taaProg_;
    std::unique_ptr<juce::OpenGLShaderProgram> celProg_;
    std::unique_ptr<juce::OpenGLShaderProgram> tonemapProg_;
};

} // namespace plugit::runtime
