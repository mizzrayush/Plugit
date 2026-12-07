#include "plugit/runtime/Scene3DPbrRenderer.h"
#include <algorithm>
#include <cmath>
#include <limits>

namespace plugit::runtime {

using namespace plugit::core::scene;

Scene3DPbrRenderer::Scene3DPbrRenderer(juce::File customShaderCacheDir)
    : shaderCache_(std::move(customShaderCacheDir))
{
}

CompiledSurfaceGlsl Scene3DPbrRenderer::prepareSurfaceShader(
    const SurfaceProgramDesc& prog,
    const PbrMaterialDesc& mat,
    std::string_view glVendor,
    std::string_view glRenderer,
    std::string_view glVersion)
{
    CompiledSurfaceGlsl glsl = SurfaceShaderCompiler::compileToGlsl(prog, mat);
    lastShaderKey_ = ShaderCache::computeKey(
        glsl.vertexShader, glsl.fragmentShader, glVendor, glRenderer, glVersion);

    if (auto it = compiledShaders_.find(lastShaderKey_); it != compiledShaders_.end()) {
        ++cacheHits_;
        return it->second;
    }

    compiledShaders_.emplace(lastShaderKey_, glsl);
    // Persist GLSL source signature in ShaderCache so repeat headless/GL boots observe cached entry
    if (!glsl.fragmentShader.empty()) {
        shaderCache_.store(lastShaderKey_, 0x474C534Cu /*GLSL*/,
                           glsl.fragmentShader.data(), glsl.fragmentShader.size());
    }
    return glsl;
}

juce::Image Scene3DPbrRenderer::renderPacketToImage(const Scene3DRenderPacket& packet)
{
    renderPacketInto(packet, frameBuffer_);
    return frameBuffer_;
}

const IblPrecomputeBundle& Scene3DPbrRenderer::ensureCachedIbl(
    BuiltinHdrPreset preset,
    const std::string& customHdrPath)
{
    if (!hasCachedIbl_ || cachedEnvPreset_ != preset || cachedEnvPath_ != customHdrPath) {
        cachedEnvPreset_ = preset;
        cachedEnvPath_ = customHdrPath;
        HdrImage env;
        if (customHdrPath.empty() || !HdrEnvironmentLoader::loadRadianceHdrFromFile(customHdrPath, env))
            env = HdrEnvironmentLoader::generateBuiltinPreset(preset, 64, 32);
        cachedIbl_ = HdrEnvironmentLoader::buildIblBundle(env, 16, 8, 32, 16, 4, 32);
        hasCachedIbl_ = true;
    }
    return cachedIbl_;
}

void Scene3DPbrRenderer::renderPacketInto(const Scene3DRenderPacket& packet, juce::Image& targetImage)
{
    mirrorPassCountLastFrame_ = 0;
    Scene3DRenderPacket working = packet;
    if (working.activeIbl == nullptr)
        working.activeIbl = &ensureCachedIbl(working.envPreset, working.envMapPath);

    // Evaluate up to 4 planar mirror sub-passes to modulate mirror albedo/tint cleanly (5.100)
    for (auto& obj : working.objects) {
        if (!obj.isMirror) continue;
        if (mirrorPassCountLastFrame_ >= kMaxSceneMirrors) break;
        ++mirrorPassCountLastFrame_;

        // Trace reflected view ray into software rasterizer miniature probe buffer
        Scene3DRenderPacket mirrorSub = packet;
        mirrorSub.width = std::max(16, packet.width / 8);
        mirrorSub.height = std::max(16, packet.height / 8);
        mirrorSub.objects.clear();
        for (const auto& candidate : packet.objects) {
            if (!candidate.isMirror) mirrorSub.objects.push_back(candidate);
        }
        const Vec3 mirrorPos{obj.model.m[12], obj.model.m[13], obj.model.m[14]};
        mirrorSub.cameraEye = mirrorPos + Vec3{0.0f, 0.35f, 0.0f};
        mirrorSub.cameraTarget = packet.cameraEye;
        juce::Image probeImg;
        SceneSoftwareRasterizer::renderFrame(mirrorSub, probeImg);
        if (probeImg.isValid()) {
            const auto centerCol = probeImg.getPixelAt(probeImg.getWidth() / 2, probeImg.getHeight() / 2);
            obj.material.albedo.r = 0.5f * obj.material.albedo.r + 0.5f * centerCol.getFloatRed();
            obj.material.albedo.g = 0.5f * obj.material.albedo.g + 0.5f * centerCol.getFloatGreen();
            obj.material.albedo.b = 0.5f * obj.material.albedo.b + 0.5f * centerCol.getFloatBlue();
            obj.material.metallic = 1.0f;
            obj.material.roughness = std::min(obj.material.roughness, 0.08f);
        }
    }

    // Prepare cached GLSL shader descriptors for any Composable Surface materials
    for (const auto& obj : working.objects) {
        if (obj.surfaceProgram.has_value() && obj.surfaceProgram->opCount > 0) {
            (void)prepareSurfaceShader(*obj.surfaceProgram, obj.material);
        }
    }

    SceneSoftwareRasterizer::renderFrame(working, targetImage);
}

bool Scene3DPbrRenderer::pickObjectRay(
    const Scene3DRenderPacket& packet,
    float normX,
    float normY,
    size_t& outObjIndex,
    float& outDist) const noexcept
{
    const float w = static_cast<float>(std::max(1, packet.width));
    const float h = static_cast<float>(std::max(1, packet.height));
    const float aspect = w / h;

    const Vec3 fwd = (packet.cameraTarget - packet.cameraEye).normalized();
    Vec3 right = Vec3::cross(fwd, packet.cameraUp).normalized();
    if (right.lengthSq() < 1.0e-5f) right = {1.0f, 0.0f, 0.0f};
    const Vec3 up = Vec3::cross(right, fwd).normalized();

    const float ndcX = std::clamp(normX, 0.0f, 1.0f) * 2.0f - 1.0f;
    const float ndcY = 1.0f - std::clamp(normY, 0.0f, 1.0f) * 2.0f;

    Ray3 ray{};
    if (packet.orthographic) {
        ray.origin = packet.cameraEye
                   + right * (ndcX * packet.orthoHalfHeight * aspect)
                   + up * (ndcY * packet.orthoHalfHeight);
        ray.dir = fwd;
    } else {
        const float tanHalfFov = std::tan(std::clamp(packet.fovDeg, 5.0f, 170.0f) * kDegToRad * 0.5f);
        ray.origin = packet.cameraEye;
        ray.dir = (fwd + right * (ndcX * aspect * tanHalfFov) + up * (ndcY * tanHalfFov)).normalized();
    }

    float bestDist = std::numeric_limits<float>::max();
    bool hit = false;
    for (size_t i = 0; i < packet.objects.size(); ++i) {
        const auto& obj = packet.objects[i];
        if (obj.mesh == nullptr) continue;
        float dist = 0.0f;
        if (SceneSoftwareRasterizer::pickMeshRay(ray, *obj.mesh, obj.model, dist)) {
            if (dist < bestDist) {
                bestDist = dist;
                outObjIndex = i;
                hit = true;
            }
        }
    }
    if (hit) outDist = bestDist;
    return hit;
}

} // namespace plugit::runtime
