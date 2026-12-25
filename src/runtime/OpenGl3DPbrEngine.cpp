#include "plugit/runtime/OpenGl3DPbrEngine.h"
#include "plugit/runtime/OpenGl3DPbrShaders.h"
#include "plugit/runtime/ShaderCache.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace plugit::runtime {
namespace {

using namespace plugit::core::scene;

constexpr int kShadowSize = 1024;
constexpr int kMirrorSize = 512;

unsigned int makeColorTex(int w, int h, GLint internalFmt, GLenum fmt, GLenum type, const void* data = nullptr)
{
    unsigned int tex = 0;
    juce::gl::glGenTextures(1, &tex);
    juce::gl::glBindTexture(juce::gl::GL_TEXTURE_2D, tex);
    juce::gl::glTexParameteri(juce::gl::GL_TEXTURE_2D, juce::gl::GL_TEXTURE_MIN_FILTER, juce::gl::GL_LINEAR);
    juce::gl::glTexParameteri(juce::gl::GL_TEXTURE_2D, juce::gl::GL_TEXTURE_MAG_FILTER, juce::gl::GL_LINEAR);
    juce::gl::glTexParameteri(juce::gl::GL_TEXTURE_2D, juce::gl::GL_TEXTURE_WRAP_S, juce::gl::GL_CLAMP_TO_EDGE);
    juce::gl::glTexParameteri(juce::gl::GL_TEXTURE_2D, juce::gl::GL_TEXTURE_WRAP_T, juce::gl::GL_CLAMP_TO_EDGE);
    juce::gl::glTexImage2D(juce::gl::GL_TEXTURE_2D, 0, internalFmt, w, h, 0, fmt, type, data);
    return tex;
}

unsigned int makeDepthTex(int w, int h)
{
    unsigned int tex = 0;
    juce::gl::glGenTextures(1, &tex);
    juce::gl::glBindTexture(juce::gl::GL_TEXTURE_2D, tex);
    juce::gl::glTexParameteri(juce::gl::GL_TEXTURE_2D, juce::gl::GL_TEXTURE_MIN_FILTER, juce::gl::GL_NEAREST);
    juce::gl::glTexParameteri(juce::gl::GL_TEXTURE_2D, juce::gl::GL_TEXTURE_MAG_FILTER, juce::gl::GL_NEAREST);
    juce::gl::glTexParameteri(juce::gl::GL_TEXTURE_2D, juce::gl::GL_TEXTURE_WRAP_S, juce::gl::GL_CLAMP_TO_EDGE);
    juce::gl::glTexParameteri(juce::gl::GL_TEXTURE_2D, juce::gl::GL_TEXTURE_WRAP_T, juce::gl::GL_CLAMP_TO_EDGE);
    juce::gl::glTexImage2D(juce::gl::GL_TEXTURE_2D, 0, juce::gl::GL_DEPTH_COMPONENT24,
                           w, h, 0, juce::gl::GL_DEPTH_COMPONENT, juce::gl::GL_FLOAT, nullptr);
    return tex;
}

uint64_t hashSurfaceDesc(const SurfaceProgramDesc& s) noexcept
{
    uint64_t h = 0x517cc1b727220a95ull ^ static_cast<uint64_t>(s.opCount);
    const size_t n = std::min<size_t>(s.opCount, s.ops.size());
    for (size_t i = 0; i < n; ++i) {
        const auto& op = s.ops[i];
        uint32_t bits = 0;
        std::memcpy(&bits, &op.p0, sizeof(bits));
        h ^= (static_cast<uint64_t>(op.kind) << 24) ^ (static_cast<uint64_t>(op.argA) << 16)
           ^ (static_cast<uint64_t>(op.argB) << 8) ^ static_cast<uint64_t>(bits);
        h *= 0x9e3779b97f4a7c15ull;
    }
    return h;
}

Mat4 buildLightViewProj(const Light3DDesc& l, Vec3 targetCenter) noexcept
{
    if (l.kind == Light3DKind::Directional || l.kind == Light3DKind::Environment) {
        const Vec3 dir = (l.direction.lengthSq() > 1.0e-5f) ? l.direction.normalized() : Vec3{0.0f, -1.0f, 0.0f};
        const Vec3 eye = targetCenter - dir * 18.0f;
        const Vec3 up = (std::abs(dir.y) > 0.95f) ? Vec3{0.0f, 0.0f, 1.0f} : Vec3{0.0f, 1.0f, 0.0f};
        Mat4 ortho{};
        const float half = 12.0f;
        const float nearZ = 0.5f, farZ = 48.0f;
        const float invZ = 1.0f / (farZ - nearZ);
        ortho.m = {
            1.0f / half, 0.0f, 0.0f, 0.0f,
            0.0f, 1.0f / half, 0.0f, 0.0f,
            0.0f, 0.0f, -2.0f * invZ, 0.0f,
            0.0f, 0.0f, -(farZ + nearZ) * invZ, 1.0f
        };
        return Mat4::multiply(ortho, Mat4::lookAt(eye, targetCenter, up));
    }
    const Vec3 dir = (l.direction.lengthSq() > 1.0e-5f) ? l.direction.normalized() : (targetCenter - l.position).normalized();
    const Vec3 up = (std::abs(dir.y) > 0.95f) ? Vec3{0.0f, 0.0f, 1.0f} : Vec3{0.0f, 1.0f, 0.0f};
    return Mat4::multiply(Mat4::perspective(75.0f, 1.0f, 0.25f, 40.0f),
                          Mat4::lookAt(l.position, l.position + dir, up));
}

} // namespace

void OpenGl3DPbrEngine::setPendingIblBundle(const IblPrecomputeBundle& bundle)
{
    std::lock_guard<std::mutex> lock(stateMutex_);
    pendingIbl_ = bundle;
    iblDirty_ = true;
}

void OpenGl3DPbrEngine::setPendingIblPreset(BuiltinHdrPreset preset)
{
    const auto env = HdrEnvironmentLoader::generateBuiltinPreset(preset, 128, 64);
    setPendingIblBundle(HdrEnvironmentLoader::buildIblBundle(env, 32, 16, 64, 32, 5, 64));
}

OpenGl3DPbrEngine::SkyAtmosphereUniforms OpenGl3DPbrEngine::computeSkyAtmosphere(const SkyDesc& sky) noexcept
{
    const float elev = sky.sunHeightDeg * kDegToRad;
    const float azim = sky.sunTurnDeg * kDegToRad;
    const float ce = std::cos(elev);
    const Vec3 sunDir = Vec3{ce * std::cos(azim), std::sin(elev), ce * std::sin(azim)}.normalized();
    const float dayT = std::clamp((sunDir.y + 0.15f) / 0.55f, 0.0f, 1.0f);
    const float sunsetT = std::clamp(1.0f - std::abs(sunDir.y - 0.05f) * 3.5f, 0.0f, 1.0f);
    const float turb = std::clamp(sky.turbidity * 0.12f, 0.05f, 0.8f);

    const Vec3 zenithDay{0.08f, 0.24f, 0.62f};
    const Vec3 zenithNight{0.015f, 0.022f, 0.055f};
    const Vec3 horizDay = Vec3::lerp({0.52f, 0.70f, 0.88f}, {0.84f, 0.66f, 0.50f}, turb);
    const Vec3 horizSunset{0.92f, 0.44f, 0.24f};
    const Vec3 horizNight{0.045f, 0.06f, 0.11f};

    SkyAtmosphereUniforms out{};
    out.sunDir = sunDir;
    out.zenithCol = Vec3::lerp(zenithNight, zenithDay, dayT);
    out.horizonCol = Vec3::lerp(Vec3::lerp(horizNight, horizDay, dayT), horizSunset, sunsetT * 0.55f);
    return out;
}

OpenGl3DPbrEngine::PlanarMirrorCamera OpenGl3DPbrEngine::computePlanarMirrorCamera(
    const Mat4& mirrorModel,
    const Vec3& camEye,
    const Vec3& camTarget,
    const Vec3& camUp,
    float fovDeg,
    float aspect,
    float nearZ,
    float farZ) noexcept
{
    const Vec3 mPos{mirrorModel.m[12], mirrorModel.m[13], mirrorModel.m[14]};
    Vec3 normal{mirrorModel.m[4], mirrorModel.m[5], mirrorModel.m[6]};
    if (normal.lengthSq() < 1.0e-5f)
        normal = {0.0f, 1.0f, 0.0f};
    else
        normal = normal.normalized();

    if (Vec3::dot(camEye - mPos, normal) < 0.0f)
        normal = normal * -1.0f;

    auto reflectPt = [&](Vec3 p) noexcept -> Vec3 {
        const float dist = Vec3::dot(p - mPos, normal);
        return p - normal * (2.0f * dist);
    };
    auto reflectDir = [&](Vec3 d) noexcept -> Vec3 {
        return d - normal * (2.0f * Vec3::dot(d, normal));
    };

    PlanarMirrorCamera mc{};
    mc.planeNormal = normal;
    mc.eye = reflectPt(camEye);
    mc.target = reflectPt(camTarget);
    Vec3 reflUp = reflectDir(camUp);
    if (reflUp.lengthSq() < 1.0e-5f)
        reflUp = {0.0f, 1.0f, 0.0f};
    else
        reflUp = reflUp.normalized();
    mc.up = reflUp;

    const Mat4 mView = Mat4::lookAt(mc.eye, mc.target, mc.up);
    const Mat4 mProj = Mat4::perspective(fovDeg, std::max(0.1f, aspect), nearZ, farZ);
    mc.viewProj = Mat4::multiply(mProj, mView);
    return mc;
}

uint64_t OpenGl3DPbrEngine::hashMeshContent(const MeshData& mesh) noexcept
{
    uint64_t h = 0xcbf29ce484222325ull;
    auto mix = [&](uint64_t v) noexcept {
        h ^= v;
        h *= 0x100000001b3ull;
    };
    mix(static_cast<uint64_t>(mesh.vertices.size()));
    mix(static_cast<uint64_t>(mesh.indices.size()));
    const size_t vStride = std::max<size_t>(1u, mesh.vertices.size() / 16u);
    for (size_t i = 0; i < mesh.vertices.size(); i += vStride) {
        const auto& v = mesh.vertices[i];
        uint32_t bits[8]{};
        std::memcpy(&bits[0], &v.pos.x, sizeof(float));
        std::memcpy(&bits[1], &v.pos.y, sizeof(float));
        std::memcpy(&bits[2], &v.pos.z, sizeof(float));
        std::memcpy(&bits[3], &v.normal.x, sizeof(float));
        std::memcpy(&bits[4], &v.normal.y, sizeof(float));
        std::memcpy(&bits[5], &v.normal.z, sizeof(float));
        std::memcpy(&bits[6], &v.uv.x, sizeof(float));
        std::memcpy(&bits[7], &v.uv.y, sizeof(float));
        for (uint32_t b : bits) mix(b);
    }
    const size_t iStride = std::max<size_t>(1u, mesh.indices.size() / 16u);
    for (size_t i = 0; i < mesh.indices.size(); i += iStride)
        mix(mesh.indices[i]);
    return h;
}

void OpenGl3DPbrEngine::ensureEnvMatchesPacket(const Scene3DRenderPacket& packet)
{
    if (hasUploadedEnv_
        && packet.envPreset == lastUploadedEnvPreset_
        && packet.envMapPath == lastUploadedEnvPath_)
    {
        return;
    }

    HdrImage env;
    if (!packet.envMapPath.empty()) {
        (void)HdrEnvironmentLoader::loadRadianceHdrFromFile(packet.envMapPath, env);
    }
    if (!env.valid()) {
        env = HdrEnvironmentLoader::generateBuiltinPreset(packet.envPreset, 128, 64);
    }
    setPendingIblBundle(HdrEnvironmentLoader::buildIblBundle(env, 32, 16, 64, 32, 5, 64));
    lastUploadedEnvPreset_ = packet.envPreset;
    lastUploadedEnvPath_ = packet.envMapPath;
    hasUploadedEnv_ = true;
}

std::string OpenGl3DPbrEngine::lastGlError() const
{
    std::lock_guard<std::mutex> lock(stateMutex_);
    return lastGlError_;
}

std::unique_ptr<juce::OpenGLShaderProgram> OpenGl3DPbrEngine::compileCachedProgram(
    juce::OpenGLContext& ctx,
    const std::string& vs,
    const std::string& fs,
    const char* tag)
{
    auto p = std::make_unique<juce::OpenGLShaderProgram>(ctx);
    auto safeGlStr = [](GLenum name) -> std::string {
        const auto* s = juce::gl::glGetString(name);
        return s ? reinterpret_cast<const char*>(s) : "unknown";
    };
    const ShaderCache diskCache;
    const std::string cacheKey = ShaderCache::computeKey(
        vs, fs, safeGlStr(juce::gl::GL_VENDOR), safeGlStr(juce::gl::GL_RENDERER), safeGlStr(juce::gl::GL_VERSION));

    bool loadedFromBinary = false;
    {
        uint32_t binFmt = 0;
        std::vector<uint8_t> binBytes;
        if (diskCache.tryLoad(cacheKey, binFmt, binBytes) && !binBytes.empty()) {
            const auto pid = p->getProgramID();
            if (pid != 0 && juce::gl::glProgramBinary != nullptr) {
                juce::gl::glProgramBinary(pid, static_cast<GLenum>(binFmt),
                                          binBytes.data(), static_cast<GLsizei>(binBytes.size()));
                GLint linkOk = 0;
                ctx.extensions.glGetProgramiv(pid, juce::gl::GL_LINK_STATUS, &linkOk);
                loadedFromBinary = (linkOk == juce::gl::GL_TRUE);
            }
        }
    }

    if (!loadedFromBinary) {
        if (!p->addVertexShader(vs) || !p->addFragmentShader(fs) || !p->link()) {
            std::lock_guard<std::mutex> lock(stateMutex_);
            lastGlError_ = std::string(tag) + ": " + p->getLastError().toStdString();
            return nullptr;
        }
        const auto pid = p->getProgramID();
        if (pid != 0 && juce::gl::glGetProgramBinary != nullptr) {
            GLint binLen = 0;
            ctx.extensions.glGetProgramiv(pid, juce::gl::GL_PROGRAM_BINARY_LENGTH, &binLen);
            if (binLen > 0 && binLen < 16 * 1024 * 1024) {
                std::vector<uint8_t> binBytes(static_cast<size_t>(binLen));
                GLsizei outLen = 0;
                GLenum outFmt = 0;
                juce::gl::glGetProgramBinary(pid, binLen, &outLen, &outFmt, binBytes.data());
                if (outLen > 0)
                    diskCache.store(cacheKey, static_cast<uint32_t>(outFmt), binBytes.data(), static_cast<size_t>(outLen));
            }
        }
    }
    return p;
}

unsigned int OpenGl3DPbrEngine::ensureMaterialTexture(const std::string& path)
{
    if (path.empty())
        return whiteTex_;
    if (auto it = materialTexCache_.find(path); it != materialTexCache_.end())
        return it->second;

    const juce::File f(path);
    juce::Image img = f.existsAsFile() ? juce::ImageFileFormat::loadFrom(f) : juce::Image{};
    if (!img.isValid() || img.getWidth() <= 0 || img.getHeight() <= 0) {
        materialTexCache_[path] = whiteTex_;
        return whiteTex_;
    }

    const int w = img.getWidth(), h = img.getHeight();
    std::vector<uint8_t> rgba(static_cast<size_t>(w) * static_cast<size_t>(h) * 4u, 255u);
    {
        const juce::Image::BitmapData bd(img, juce::Image::BitmapData::readOnly);
        for (int y = 0; y < h; ++y) {
            const auto* src = bd.getLinePointer(h - 1 - y);
            uint8_t* dst = rgba.data() + static_cast<size_t>(y) * static_cast<size_t>(w) * 4u;
            for (int x = 0; x < w; ++x) {
                const auto* px = reinterpret_cast<const juce::PixelARGB*>(src + x * bd.pixelStride);
                dst[x * 4 + 0] = px->getRed();
                dst[x * 4 + 1] = px->getGreen();
                dst[x * 4 + 2] = px->getBlue();
                dst[x * 4 + 3] = px->getAlpha();
            }
        }
    }
    unsigned int tex = 0;
    juce::gl::glGenTextures(1, &tex);
    juce::gl::glBindTexture(juce::gl::GL_TEXTURE_2D, tex);
    juce::gl::glTexParameteri(juce::gl::GL_TEXTURE_2D, juce::gl::GL_TEXTURE_MIN_FILTER, juce::gl::GL_LINEAR);
    juce::gl::glTexParameteri(juce::gl::GL_TEXTURE_2D, juce::gl::GL_TEXTURE_MAG_FILTER, juce::gl::GL_LINEAR);
    juce::gl::glTexParameteri(juce::gl::GL_TEXTURE_2D, juce::gl::GL_TEXTURE_WRAP_S, juce::gl::GL_REPEAT);
    juce::gl::glTexParameteri(juce::gl::GL_TEXTURE_2D, juce::gl::GL_TEXTURE_WRAP_T, juce::gl::GL_REPEAT);
    juce::gl::glTexImage2D(juce::gl::GL_TEXTURE_2D, 0, juce::gl::GL_RGBA8, w, h, 0,
                           juce::gl::GL_RGBA, juce::gl::GL_UNSIGNED_BYTE, rgba.data());
    if (materialTexCache_.size() > 64) {
        for (const auto& [k, tid] : materialTexCache_) {
            if (tid != 0)
                juce::gl::glDeleteTextures(1, &tid);
        }
        materialTexCache_.clear();
    }
    materialTexCache_[path] = tex;
    return tex;
}

void OpenGl3DPbrEngine::initialize(juce::OpenGLContext& ctx)
{
    if (initialized_.load(std::memory_order_acquire))
        return;

    auto buildProg = [&](const std::string& vs, const std::string& fs, const char* tag) -> std::unique_ptr<juce::OpenGLShaderProgram> {
        return compileCachedProgram(ctx, vs, fs, tag);
    };

    shadowProg_       = buildProg(OpenGl3DPbrShaders::shadowDepthVertexShader(),   OpenGl3DPbrShaders::shadowDepthFragmentShader(),   "Shadow");
    pbrDefaultProg_   = buildProg(OpenGl3DPbrShaders::pbrGeometryVertexShader(),   OpenGl3DPbrShaders::pbrGeometryFragmentShader(),   "PBR");
    skyProg_          = buildProg(OpenGl3DPbrShaders::skyDomeVertexShader(),       OpenGl3DPbrShaders::skyDomeFragmentShader(),       "Sky");
    particleProg_     = buildProg(OpenGl3DPbrShaders::particleVertexShader(),      OpenGl3DPbrShaders::particleFragmentShader(),      "Particles");
    gtaoProg_         = buildProg(OpenGl3DPbrShaders::fullscreenQuadVertexShader(), OpenGl3DPbrShaders::gtaoFragmentShader(),        "GTAO");
    bloomExtractProg_ = buildProg(OpenGl3DPbrShaders::fullscreenQuadVertexShader(), OpenGl3DPbrShaders::bloomExtractFragmentShader(),"BloomExtract");
    bloomBlurProg_    = buildProg(OpenGl3DPbrShaders::fullscreenQuadVertexShader(), OpenGl3DPbrShaders::bloomBlurFragmentShader(),   "BloomBlur");
    dofProg_          = buildProg(OpenGl3DPbrShaders::fullscreenQuadVertexShader(), OpenGl3DPbrShaders::dofFragmentShader(),         "DoF");
    taaProg_          = buildProg(OpenGl3DPbrShaders::fullscreenQuadVertexShader(), OpenGl3DPbrShaders::taaResolveFragmentShader(),  "TAA");
    celProg_          = buildProg(OpenGl3DPbrShaders::fullscreenQuadVertexShader(), OpenGl3DPbrShaders::celOutlineFragmentShader(),  "Cel");
    tonemapProg_      = buildProg(OpenGl3DPbrShaders::fullscreenQuadVertexShader(), OpenGl3DPbrShaders::tonemapGradeFragmentShader(),"Tonemap");

    if (!pbrDefaultProg_ || !tonemapProg_)
        return;

    static constexpr float kQuad[8] = { -1.0f, -1.0f, 1.0f, -1.0f, -1.0f, 1.0f, 1.0f, 1.0f };
    if (juce::gl::glGenVertexArrays != nullptr)
        juce::gl::glGenVertexArrays(1, &quadVao_);
    if (quadVao_ != 0 && juce::gl::glBindVertexArray != nullptr)
        juce::gl::glBindVertexArray(quadVao_);
    juce::gl::glGenBuffers(1, &quadVbo_);
    juce::gl::glBindBuffer(juce::gl::GL_ARRAY_BUFFER, quadVbo_);
    juce::gl::glBufferData(juce::gl::GL_ARRAY_BUFFER, sizeof(kQuad), kQuad, juce::gl::GL_STATIC_DRAW);

    juce::gl::glGenBuffers(1, &instVbo_);
    if (juce::gl::glGenVertexArrays != nullptr)
        juce::gl::glGenVertexArrays(1, &partVao_);
    juce::gl::glGenBuffers(1, &partCornerVbo_);
    juce::gl::glGenBuffers(1, &partInstVbo_);

    static constexpr uint32_t kWhite = 0xffffffffu;
    whiteTex_ = makeColorTex(1, 1, juce::gl::GL_RGBA8, juce::gl::GL_RGBA, juce::gl::GL_UNSIGNED_BYTE, &kWhite);

    ensureAuxFbos();
    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        if (!pendingIbl_.valid()) {
            const auto env = HdrEnvironmentLoader::generateBuiltinPreset(BuiltinHdrPreset::StudioSoftbox, 64, 32);
            pendingIbl_ = HdrEnvironmentLoader::buildIblBundle(env, 16, 8, 32, 16, 4, 32);
            iblDirty_ = true;
            lastUploadedEnvPreset_ = BuiltinHdrPreset::StudioSoftbox;
            lastUploadedEnvPath_.clear();
            hasUploadedEnv_ = true;
        }
    }
    uploadIblIfDirty();
    initialized_.store(true, std::memory_order_release);
}

void OpenGl3DPbrEngine::release(juce::OpenGLContext&)
{
    initialized_.store(false, std::memory_order_release);

    for (auto& [ptr, h] : meshCache_) {
        (void)ptr;
        if (h.vbo != 0) juce::gl::glDeleteBuffers(1, &h.vbo);
        if (h.ebo != 0) juce::gl::glDeleteBuffers(1, &h.ebo);
        if (h.vao != 0 && juce::gl::glDeleteVertexArrays != nullptr) juce::gl::glDeleteVertexArrays(1, &h.vao);
    }
    meshCache_.clear();
    surfaceProgs_.clear();
    shadowProg_.reset(); pbrDefaultProg_.reset(); skyProg_.reset(); particleProg_.reset();
    gtaoProg_.reset(); bloomExtractProg_.reset(); bloomBlurProg_.reset(); dofProg_.reset();
    taaProg_.reset(); celProg_.reset(); tonemapProg_.reset();

    destroySceneFbos();
    destroyAuxFbos();

    if (instVbo_ != 0) { juce::gl::glDeleteBuffers(1, &instVbo_); instVbo_ = 0; }
    if (partCornerVbo_ != 0) { juce::gl::glDeleteBuffers(1, &partCornerVbo_); partCornerVbo_ = 0; }
    if (partInstVbo_ != 0) { juce::gl::glDeleteBuffers(1, &partInstVbo_); partInstVbo_ = 0; }
    if (partVao_ != 0 && juce::gl::glDeleteVertexArrays != nullptr) { juce::gl::glDeleteVertexArrays(1, &partVao_); partVao_ = 0; }
    if (quadVbo_ != 0) { juce::gl::glDeleteBuffers(1, &quadVbo_); quadVbo_ = 0; }
    if (quadVao_ != 0 && juce::gl::glDeleteVertexArrays != nullptr) { juce::gl::glDeleteVertexArrays(1, &quadVao_); quadVao_ = 0; }

    unsigned int ibls[5] = {envTex_, irrTex_, prefilterTex_, brdfLutTex_, whiteTex_};
    juce::gl::glDeleteTextures(5, ibls);
    for (const auto& [tp, tid] : materialTexCache_) {
        (void)tp;
        if (tid != 0 && tid != whiteTex_)
            juce::gl::glDeleteTextures(1, &tid);
    }
    materialTexCache_.clear();
    envTex_ = irrTex_ = prefilterTex_ = brdfLutTex_ = whiteTex_ = 0;
}

void OpenGl3DPbrEngine::ensureAuxFbos()
{
    if (shadowFbo_ == 0) {
        juce::gl::glGenFramebuffers(1, &shadowFbo_);
        juce::gl::glGenTextures(1, &shadowArrayTex_);
        juce::gl::glBindTexture(juce::gl::GL_TEXTURE_2D_ARRAY, shadowArrayTex_);
        juce::gl::glTexParameteri(juce::gl::GL_TEXTURE_2D_ARRAY, juce::gl::GL_TEXTURE_MIN_FILTER, juce::gl::GL_NEAREST);
        juce::gl::glTexParameteri(juce::gl::GL_TEXTURE_2D_ARRAY, juce::gl::GL_TEXTURE_MAG_FILTER, juce::gl::GL_NEAREST);
        juce::gl::glTexParameteri(juce::gl::GL_TEXTURE_2D_ARRAY, juce::gl::GL_TEXTURE_WRAP_S, juce::gl::GL_CLAMP_TO_EDGE);
        juce::gl::glTexParameteri(juce::gl::GL_TEXTURE_2D_ARRAY, juce::gl::GL_TEXTURE_WRAP_T, juce::gl::GL_CLAMP_TO_EDGE);
        juce::gl::glTexImage3D(juce::gl::GL_TEXTURE_2D_ARRAY, 0, juce::gl::GL_DEPTH_COMPONENT24,
                               kShadowSize, kShadowSize, 16, 0, juce::gl::GL_DEPTH_COMPONENT, juce::gl::GL_FLOAT, nullptr);
    }
    if (mirrorFbo_[0] == 0) {
        juce::gl::glGenFramebuffers(4, mirrorFbo_);
        for (int i = 0; i < 4; ++i) {
            mirrorTex_[i] = makeColorTex(kMirrorSize, kMirrorSize, juce::gl::GL_RGBA16F, juce::gl::GL_RGBA, juce::gl::GL_FLOAT);
            mirrorDepth_[i] = makeDepthTex(kMirrorSize, kMirrorSize);
            juce::gl::glBindFramebuffer(juce::gl::GL_FRAMEBUFFER, mirrorFbo_[i]);
            juce::gl::glFramebufferTexture2D(juce::gl::GL_FRAMEBUFFER, juce::gl::GL_COLOR_ATTACHMENT0, juce::gl::GL_TEXTURE_2D, mirrorTex_[i], 0);
            juce::gl::glFramebufferTexture2D(juce::gl::GL_FRAMEBUFFER, juce::gl::GL_DEPTH_ATTACHMENT, juce::gl::GL_TEXTURE_2D, mirrorDepth_[i], 0);
        }
        juce::gl::glBindFramebuffer(juce::gl::GL_FRAMEBUFFER, 0);
    }
}

void OpenGl3DPbrEngine::destroyAuxFbos()
{
    if (shadowFbo_ != 0) { juce::gl::glDeleteFramebuffers(1, &shadowFbo_); shadowFbo_ = 0; }
    if (shadowArrayTex_ != 0) { juce::gl::glDeleteTextures(1, &shadowArrayTex_); shadowArrayTex_ = 0; }
    if (mirrorFbo_[0] != 0) { juce::gl::glDeleteFramebuffers(4, mirrorFbo_); std::fill(std::begin(mirrorFbo_), std::end(mirrorFbo_), 0u); }
    if (mirrorTex_[0] != 0) { juce::gl::glDeleteTextures(4, mirrorTex_); std::fill(std::begin(mirrorTex_), std::end(mirrorTex_), 0u); }
    if (mirrorDepth_[0] != 0) { juce::gl::glDeleteTextures(4, mirrorDepth_); std::fill(std::begin(mirrorDepth_), std::end(mirrorDepth_), 0u); }
}

void OpenGl3DPbrEngine::ensureSceneFbos(int w, int h)
{
    if (sceneW_ == w && sceneH_ == h && hdrFbo_ != 0)
        return;
    destroySceneFbos();
    sceneW_ = w;
    sceneH_ = h;

    juce::gl::glGenFramebuffers(1, &hdrFbo_);
    hdrColorTex_ = makeColorTex(w, h, juce::gl::GL_RGBA16F, juce::gl::GL_RGBA, juce::gl::GL_FLOAT);
    hdrDepthTex_ = makeDepthTex(w, h);
    juce::gl::glBindFramebuffer(juce::gl::GL_FRAMEBUFFER, hdrFbo_);
    juce::gl::glFramebufferTexture2D(juce::gl::GL_FRAMEBUFFER, juce::gl::GL_COLOR_ATTACHMENT0, juce::gl::GL_TEXTURE_2D, hdrColorTex_, 0);
    juce::gl::glFramebufferTexture2D(juce::gl::GL_FRAMEBUFFER, juce::gl::GL_DEPTH_ATTACHMENT, juce::gl::GL_TEXTURE_2D, hdrDepthTex_, 0);

    auto makeSimpleFbo = [&](unsigned int& fbo, unsigned int& tex, int fw, int fh) {
        juce::gl::glGenFramebuffers(1, &fbo);
        tex = makeColorTex(fw, fh, juce::gl::GL_RGBA16F, juce::gl::GL_RGBA, juce::gl::GL_FLOAT);
        juce::gl::glBindFramebuffer(juce::gl::GL_FRAMEBUFFER, fbo);
        juce::gl::glFramebufferTexture2D(juce::gl::GL_FRAMEBUFFER, juce::gl::GL_COLOR_ATTACHMENT0, juce::gl::GL_TEXTURE_2D, tex, 0);
    };
    makeSimpleFbo(ppFbo_, ppTex_, w, h);
    makeSimpleFbo(gtaoFbo_, gtaoTex_, w, h);
    makeSimpleFbo(taaFbo_[0], taaTex_[0], w, h);
    makeSimpleFbo(taaFbo_[1], taaTex_[1], w, h);
    for (int m = 0; m < 5; ++m) {
        const int bw = std::max(4, w >> (m + 1));
        const int bh = std::max(4, h >> (m + 1));
        makeSimpleFbo(bloomFbo_[m], bloomTex_[m], bw, bh);
        makeSimpleFbo(bloomScratchFbo_[m], bloomScratchTex_[m], bw, bh);
    }
    juce::gl::glBindFramebuffer(juce::gl::GL_FRAMEBUFFER, 0);
}

void OpenGl3DPbrEngine::destroySceneFbos()
{
    auto delFbo = [](unsigned int& fbo, unsigned int& tex) {
        if (fbo != 0) { juce::gl::glDeleteFramebuffers(1, &fbo); fbo = 0; }
        if (tex != 0) { juce::gl::glDeleteTextures(1, &tex); tex = 0; }
    };
    delFbo(hdrFbo_, hdrColorTex_);
    if (hdrDepthTex_ != 0) { juce::gl::glDeleteTextures(1, &hdrDepthTex_); hdrDepthTex_ = 0; }
    delFbo(ppFbo_, ppTex_);
    delFbo(gtaoFbo_, gtaoTex_);
    delFbo(taaFbo_[0], taaTex_[0]);
    delFbo(taaFbo_[1], taaTex_[1]);
    for (int m = 0; m < 5; ++m) {
        delFbo(bloomFbo_[m], bloomTex_[m]);
        delFbo(bloomScratchFbo_[m], bloomScratchTex_[m]);
    }
    sceneW_ = sceneH_ = 0;
}

void OpenGl3DPbrEngine::uploadIblIfDirty()
{
    IblPrecomputeBundle copy;
    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        if (!iblDirty_ || !pendingIbl_.valid())
            return;
        copy = pendingIbl_;
        iblDirty_ = false;
    }

    auto uploadRgbHdr = [](unsigned int& tex, const HdrImage& img) {
        if (tex == 0) juce::gl::glGenTextures(1, &tex);
        juce::gl::glBindTexture(juce::gl::GL_TEXTURE_2D, tex);
        juce::gl::glTexParameteri(juce::gl::GL_TEXTURE_2D, juce::gl::GL_TEXTURE_MIN_FILTER, juce::gl::GL_LINEAR);
        juce::gl::glTexParameteri(juce::gl::GL_TEXTURE_2D, juce::gl::GL_TEXTURE_MAG_FILTER, juce::gl::GL_LINEAR);
        juce::gl::glTexParameteri(juce::gl::GL_TEXTURE_2D, juce::gl::GL_TEXTURE_WRAP_S, juce::gl::GL_REPEAT);
        juce::gl::glTexParameteri(juce::gl::GL_TEXTURE_2D, juce::gl::GL_TEXTURE_WRAP_T, juce::gl::GL_CLAMP_TO_EDGE);
        juce::gl::glTexImage2D(juce::gl::GL_TEXTURE_2D, 0, juce::gl::GL_RGB16F,
                               img.width, img.height, 0, juce::gl::GL_RGB, juce::gl::GL_FLOAT, img.rgb.data());
    };
    uploadRgbHdr(envTex_, copy.environment);
    uploadRgbHdr(irrTex_, copy.diffuseIrradiance);

    if (prefilterTex_ == 0) juce::gl::glGenTextures(1, &prefilterTex_);
    juce::gl::glBindTexture(juce::gl::GL_TEXTURE_2D, prefilterTex_);
    const int maxLevel = std::max(0, static_cast<int>(copy.prefilteredSpecularMips.size()) - 1);
    juce::gl::glTexParameteri(juce::gl::GL_TEXTURE_2D, juce::gl::GL_TEXTURE_MIN_FILTER, juce::gl::GL_LINEAR_MIPMAP_LINEAR);
    juce::gl::glTexParameteri(juce::gl::GL_TEXTURE_2D, juce::gl::GL_TEXTURE_MAG_FILTER, juce::gl::GL_LINEAR);
    juce::gl::glTexParameteri(juce::gl::GL_TEXTURE_2D, juce::gl::GL_TEXTURE_WRAP_S, juce::gl::GL_REPEAT);
    juce::gl::glTexParameteri(juce::gl::GL_TEXTURE_2D, juce::gl::GL_TEXTURE_WRAP_T, juce::gl::GL_CLAMP_TO_EDGE);
    juce::gl::glTexParameteri(juce::gl::GL_TEXTURE_2D, juce::gl::GL_TEXTURE_MAX_LEVEL, maxLevel);
    for (int m = 0; m <= maxLevel; ++m) {
        const auto& mip = copy.prefilteredSpecularMips[static_cast<size_t>(m)];
        juce::gl::glTexImage2D(juce::gl::GL_TEXTURE_2D, m, juce::gl::GL_RGB16F,
                               mip.width, mip.height, 0, juce::gl::GL_RGB, juce::gl::GL_FLOAT, mip.rgb.data());
    }

    if (brdfLutTex_ == 0) juce::gl::glGenTextures(1, &brdfLutTex_);
    juce::gl::glBindTexture(juce::gl::GL_TEXTURE_2D, brdfLutTex_);
    juce::gl::glTexParameteri(juce::gl::GL_TEXTURE_2D, juce::gl::GL_TEXTURE_MIN_FILTER, juce::gl::GL_LINEAR);
    juce::gl::glTexParameteri(juce::gl::GL_TEXTURE_2D, juce::gl::GL_TEXTURE_MAG_FILTER, juce::gl::GL_LINEAR);
    juce::gl::glTexParameteri(juce::gl::GL_TEXTURE_2D, juce::gl::GL_TEXTURE_WRAP_S, juce::gl::GL_CLAMP_TO_EDGE);
    juce::gl::glTexParameteri(juce::gl::GL_TEXTURE_2D, juce::gl::GL_TEXTURE_WRAP_T, juce::gl::GL_CLAMP_TO_EDGE);
    juce::gl::glTexImage2D(juce::gl::GL_TEXTURE_2D, 0, juce::gl::GL_RG16F,
                           copy.brdfLutSize, copy.brdfLutSize, 0, juce::gl::GL_RG, juce::gl::GL_FLOAT, copy.brdfLutRg.data());
}

const OpenGl3DPbrEngine::GpuMeshHandle* OpenGl3DPbrEngine::ensureGpuMesh(const MeshData* mesh)
{
    if (mesh == nullptr || !mesh->valid || mesh->vertices.empty() || mesh->indices.empty())
        return nullptr;

    const uint64_t mKey = hashMeshContent(*mesh);
    if (auto it = meshCache_.find(mKey); it != meshCache_.end() && it->second.vao != 0)
        return &it->second;

    if (meshCache_.size() > 256) {
        for (auto& [k, h] : meshCache_) {
            (void)k;
            if (h.vbo != 0) juce::gl::glDeleteBuffers(1, &h.vbo);
            if (h.ebo != 0) juce::gl::glDeleteBuffers(1, &h.ebo);
            if (h.vao != 0 && juce::gl::glDeleteVertexArrays != nullptr) juce::gl::glDeleteVertexArrays(1, &h.vao);
        }
        meshCache_.clear();
    }

    auto& entry = meshCache_[mKey];
    entry.versionHash = static_cast<size_t>(mKey);

    if (entry.vbo == 0) juce::gl::glGenBuffers(1, &entry.vbo);
    if (entry.ebo == 0) juce::gl::glGenBuffers(1, &entry.ebo);
    if (entry.vao == 0 && juce::gl::glGenVertexArrays != nullptr) juce::gl::glGenVertexArrays(1, &entry.vao);

    if (entry.vao != 0 && juce::gl::glBindVertexArray != nullptr)
        juce::gl::glBindVertexArray(entry.vao);

    juce::gl::glBindBuffer(juce::gl::GL_ARRAY_BUFFER, entry.vbo);
    juce::gl::glBufferData(juce::gl::GL_ARRAY_BUFFER,
                           static_cast<GLsizeiptr>(mesh->vertices.size() * sizeof(MeshVertex)),
                           mesh->vertices.data(), juce::gl::GL_STATIC_DRAW);

    juce::gl::glBindBuffer(juce::gl::GL_ELEMENT_ARRAY_BUFFER, entry.ebo);
    juce::gl::glBufferData(juce::gl::GL_ELEMENT_ARRAY_BUFFER,
                           static_cast<GLsizeiptr>(mesh->indices.size() * sizeof(uint32_t)),
                           mesh->indices.data(), juce::gl::GL_STATIC_DRAW);

    constexpr GLsizei stride = static_cast<GLsizei>(sizeof(MeshVertex));
    juce::gl::glEnableVertexAttribArray(0);
    juce::gl::glVertexAttribPointer(0, 3, juce::gl::GL_FLOAT, juce::gl::GL_FALSE, stride,
                                    reinterpret_cast<const void*>(offsetof(MeshVertex, pos)));
    juce::gl::glEnableVertexAttribArray(1);
    juce::gl::glVertexAttribPointer(1, 3, juce::gl::GL_FLOAT, juce::gl::GL_FALSE, stride,
                                    reinterpret_cast<const void*>(offsetof(MeshVertex, normal)));
    juce::gl::glEnableVertexAttribArray(2);
    juce::gl::glVertexAttribPointer(2, 2, juce::gl::GL_FLOAT, juce::gl::GL_FALSE, stride,
                                    reinterpret_cast<const void*>(offsetof(MeshVertex, uv)));

    entry.indexCount = static_cast<uint32_t>(mesh->indices.size());
    return &entry;
}

juce::OpenGLShaderProgram* OpenGl3DPbrEngine::resolveSurfaceShader(
    juce::OpenGLContext& ctx,
    const std::optional<SurfaceProgramDesc>& surf)
{
    if (!surf.has_value() || surf->opCount == 0)
        return pbrDefaultProg_.get();
    const uint64_t h = hashSurfaceDesc(*surf);
    if (auto it = surfaceProgs_.find(h); it != surfaceProgs_.end())
        return it->second.get();

    auto p = compileCachedProgram(ctx,
        OpenGl3DPbrShaders::pbrGeometryVertexShader(),
        OpenGl3DPbrShaders::pbrGeometryFragmentShader(surf),
        "Surface PBR");
    if (!p)
        return pbrDefaultProg_.get();
    auto* raw = p.get();
    if (surfaceProgs_.size() > 64)
        surfaceProgs_.clear();
    surfaceProgs_.emplace(h, std::move(p));
    return raw;
}

void OpenGl3DPbrEngine::drawFullscreenQuad()
{
    if (quadVao_ != 0 && juce::gl::glBindVertexArray != nullptr)
        juce::gl::glBindVertexArray(quadVao_);
    juce::gl::glBindBuffer(juce::gl::GL_ARRAY_BUFFER, quadVbo_);
    juce::gl::glEnableVertexAttribArray(0);
    juce::gl::glVertexAttribPointer(0, 2, juce::gl::GL_FLOAT, juce::gl::GL_FALSE, 0, nullptr);
    juce::gl::glDrawArrays(juce::gl::GL_TRIANGLE_STRIP, 0, 4);
    juce::gl::glDisableVertexAttribArray(0);
}

void OpenGl3DPbrEngine::renderShadowPasses(
    juce::OpenGLContext&,
    const Scene3DRenderPacket& packet,
    std::array<Mat4, 16>& lightMatrices,
    std::array<int, 32>& lightShadowIndices,
    uint32_t& outDrawCalls,
    uint32_t& outShadowPasses)
{
    lightShadowIndices.fill(-1);
    if (!shadowProg_ || shadowFbo_ == 0 || juce::gl::glFramebufferTextureLayer == nullptr)
        return;

    const size_t lc = std::min<size_t>(packet.lights.size(), 32u);
    juce::gl::glViewport(0, 0, kShadowSize, kShadowSize);
    juce::gl::glEnable(juce::gl::GL_DEPTH_TEST);
    shadowProg_->use();
    shadowProg_->setUniform("uUseInstancing", 0);

    size_t shadowSlot = 0;
    for (size_t i = 0; i < lc && shadowSlot < 16u; ++i) {
        const auto& l = packet.lights[i];
        if (!l.castShadows) continue;

        const Mat4 lvp = buildLightViewProj(l, packet.cameraTarget);
        lightMatrices[shadowSlot] = lvp;
        lightShadowIndices[i] = static_cast<int>(shadowSlot);
        ++outShadowPasses;

        juce::gl::glBindFramebuffer(juce::gl::GL_FRAMEBUFFER, shadowFbo_);
        juce::gl::glFramebufferTextureLayer(
            juce::gl::GL_FRAMEBUFFER, juce::gl::GL_DEPTH_ATTACHMENT,
            shadowArrayTex_, 0, static_cast<GLint>(shadowSlot));
        ++shadowSlot;
        juce::gl::glClear(juce::gl::GL_DEPTH_BUFFER_BIT);
        shadowProg_->setUniformMat4("uLightViewProj", lvp.m.data(), 1, false);
        shadowProg_->setUniform("uUseInstancing", 0);

        for (const auto& obj : packet.objects) {
            const auto* gm = ensureGpuMesh(obj.mesh);
            if (gm == nullptr) continue;
            shadowProg_->setUniformMat4("uModel", obj.model.m.data(), 1, false);
            if (gm->vao != 0 && juce::gl::glBindVertexArray != nullptr)
                juce::gl::glBindVertexArray(gm->vao);
            juce::gl::glBindBuffer(juce::gl::GL_ELEMENT_ARRAY_BUFFER, gm->ebo);
            juce::gl::glDrawElements(juce::gl::GL_TRIANGLES, static_cast<GLsizei>(gm->indexCount),
                                     juce::gl::GL_UNSIGNED_INT, nullptr);
            ++outDrawCalls;
        }

        if (instVbo_ != 0 && juce::gl::glDrawElementsInstanced != nullptr && juce::gl::glVertexAttribDivisor != nullptr) {
            struct ShadowInstVert { Mat4 model; float fft; };
            std::vector<ShadowInstVert> instBuf;
            for (const auto& batch : packet.instancedBatches) {
                const auto* gm = ensureGpuMesh(batch.mesh);
                if (gm == nullptr || batch.instanceModels.empty()) continue;
                const size_t nInst = std::min<size_t>(batch.instanceModels.size(), 4096u);
                instBuf.resize(nInst);
                for (size_t k = 0; k < nInst; ++k) {
                    instBuf[k].model = batch.instanceModels[k];
                    instBuf[k].fft = (k < batch.instanceFft.size()) ? batch.instanceFft[k] : 0.0f;
                }
                if (gm->vao != 0 && juce::gl::glBindVertexArray != nullptr)
                    juce::gl::glBindVertexArray(gm->vao);
                juce::gl::glBindBuffer(juce::gl::GL_ARRAY_BUFFER, instVbo_);
                juce::gl::glBufferData(juce::gl::GL_ARRAY_BUFFER,
                                       static_cast<GLsizeiptr>(nInst * sizeof(ShadowInstVert)),
                                       instBuf.data(), juce::gl::GL_DYNAMIC_DRAW);
                for (int col = 0; col < 4; ++col) {
                    const GLuint loc = static_cast<GLuint>(3 + col);
                    juce::gl::glEnableVertexAttribArray(loc);
                    juce::gl::glVertexAttribPointer(loc, 4, juce::gl::GL_FLOAT, juce::gl::GL_FALSE,
                                                    sizeof(ShadowInstVert),
                                                    reinterpret_cast<const void*>(static_cast<size_t>(col) * 16));
                    juce::gl::glVertexAttribDivisor(loc, 1);
                }
                shadowProg_->setUniform("uUseInstancing", 1);
                juce::gl::glBindBuffer(juce::gl::GL_ELEMENT_ARRAY_BUFFER, gm->ebo);
                juce::gl::glDrawElementsInstanced(juce::gl::GL_TRIANGLES, static_cast<GLsizei>(gm->indexCount),
                                                  juce::gl::GL_UNSIGNED_INT, nullptr, static_cast<GLsizei>(nInst));
                ++outDrawCalls;
                for (int col = 0; col < 4; ++col) {
                    const GLuint loc = static_cast<GLuint>(3 + col);
                    juce::gl::glVertexAttribDivisor(loc, 0);
                    juce::gl::glDisableVertexAttribArray(loc);
                }
                shadowProg_->setUniform("uUseInstancing", 0);
            }
        }
    }
}

void OpenGl3DPbrEngine::renderGeometryPass(
    juce::OpenGLContext& ctx,
    const Scene3DRenderPacket& packet,
    const Mat4& viewProj,
    const Vec3& camEye,
    const std::array<Mat4, 16>& lightMatrices,
    const std::array<int, 32>& lightShadowIndices,
    const std::array<Mat4, 4>& mirrorViewProjs,
    int activeMirrorCount,
    bool skipMirrors,
    uint32_t& outDrawCalls)
{
    const size_t lc = std::min<size_t>(packet.lights.size(), 32u);
    std::array<float, 128> posType{}, dirSpot{}, colInt{};
    for (size_t i = 0; i < lc; ++i) {
        const auto& l = packet.lights[i];
        posType[i * 4 + 0] = l.position.x; posType[i * 4 + 1] = l.position.y;
        posType[i * 4 + 2] = l.position.z; posType[i * 4 + 3] = static_cast<float>(l.kind);
        dirSpot[i * 4 + 0] = l.direction.x; dirSpot[i * 4 + 1] = l.direction.y;
        dirSpot[i * 4 + 2] = l.direction.z; dirSpot[i * 4 + 3] = std::cos(l.spotAngleDeg * kDegToRad);
        colInt[i * 4 + 0] = l.color.r; colInt[i * 4 + 1] = l.color.g;
        colInt[i * 4 + 2] = l.color.b; colInt[i * 4 + 3] = l.intensity;
    }

    auto bindCommonShaderState = [&](juce::OpenGLShaderProgram* prog,
                                     const core::scene::PbrMaterialDesc& mat,
                                     const std::optional<core::scene::SurfaceProgramDesc>& surf) {
        prog->setUniformMat4("uViewProj", viewProj.m.data(), 1, false);
        prog->setUniform("uCameraPos", camEye.x, camEye.y, camEye.z);
        prog->setUniform("uAlbedo", mat.albedo.r, mat.albedo.g, mat.albedo.b, mat.albedo.a);
        prog->setUniform("uMetallic", mat.metallic);
        prog->setUniform("uRoughness", mat.roughness);
        prog->setUniform("uClearcoat", mat.clearcoat);
        prog->setUniform("uEmission", mat.emission.r, mat.emission.g, mat.emission.b);
        prog->setUniform("uEmissionInt", mat.emissionIntensity);
        prog->setUniform("uLightCount", static_cast<int>(lc));
        if (const int loc = prog->getUniformIDFromName("uLightPosType"); loc >= 0) juce::gl::glUniform4fv(loc, 32, posType.data());
        if (const int loc = prog->getUniformIDFromName("uLightDirSpot"); loc >= 0) juce::gl::glUniform4fv(loc, 32, dirSpot.data());
        if (const int loc = prog->getUniformIDFromName("uLightColorInt"); loc >= 0) juce::gl::glUniform4fv(loc, 32, colInt.data());
        if (const int loc = prog->getUniformIDFromName("uLightShadowIdx"); loc >= 0) juce::gl::glUniform1iv(loc, 32, lightShadowIndices.data());
        if (const int loc = prog->getUniformIDFromName("uLightViewProj"); loc >= 0) juce::gl::glUniformMatrix4fv(loc, 16, juce::gl::GL_FALSE, lightMatrices[0].m.data());

        juce::gl::glActiveTexture(juce::gl::GL_TEXTURE0);
        juce::gl::glBindTexture(juce::gl::GL_TEXTURE_2D_ARRAY, shadowArrayTex_);
        prog->setUniform("uShadowMaps", 0);
        juce::gl::glActiveTexture(juce::gl::GL_TEXTURE1);
        juce::gl::glBindTexture(juce::gl::GL_TEXTURE_2D, envTex_);
        prog->setUniform("uEnvMap", 1);
        juce::gl::glActiveTexture(juce::gl::GL_TEXTURE2);
        juce::gl::glBindTexture(juce::gl::GL_TEXTURE_2D, irrTex_);
        prog->setUniform("uIrradianceMap", 2);
        juce::gl::glActiveTexture(juce::gl::GL_TEXTURE3);
        juce::gl::glBindTexture(juce::gl::GL_TEXTURE_2D, prefilterTex_);
        prog->setUniform("uPrefilterMap", 3);
        juce::gl::glActiveTexture(juce::gl::GL_TEXTURE4);
        juce::gl::glBindTexture(juce::gl::GL_TEXTURE_2D, brdfLutTex_);
        prog->setUniform("uBrdfLut", 4);

        const std::string tex0Path = !mat.albedoTexPath.empty()
            ? mat.albedoTexPath
            : (surf.has_value() ? surf->texturePaths[0] : std::string{});
        const unsigned int tex0Id = !tex0Path.empty() ? ensureMaterialTexture(tex0Path) : whiteTex_;
        prog->setUniform("uHasAlbedoTex", (!mat.albedoTexPath.empty() && tex0Id != 0 && tex0Id != whiteTex_) ? 1 : 0);

        for (int slot = 0; slot < 4; ++slot) {
            unsigned int tid = (slot == 0) ? tex0Id
                : (surf.has_value() && !surf->texturePaths[slot].empty() ? ensureMaterialTexture(surf->texturePaths[slot]) : whiteTex_);
            if (tid == 0) tid = whiteTex_;
            juce::gl::glActiveTexture(static_cast<GLenum>(juce::gl::GL_TEXTURE6 + slot));
            juce::gl::glBindTexture(juce::gl::GL_TEXTURE_2D, tid);
        }
        static constexpr int kTexUnits[4] = {6, 7, 8, 9};
        if (const int loc = prog->getUniformIDFromName("uTex"); loc >= 0)
            juce::gl::glUniform1iv(loc, 4, kTexUnits);

        prog->setUniform("uEnvRotRad", packet.envRotationDeg * kDegToRad);
        prog->setUniform("uEnvIntensity", packet.envIntensity);
        prog->setUniform("uEnvBlur", packet.envBlur);
        prog->setUniform("uFogColor", packet.fog.color.r, packet.fog.color.g, packet.fog.color.b);
        prog->setUniform("uFogDensity", packet.fog.density);
        prog->setUniform("uFogBaseHeight", packet.fog.baseHeight);
        prog->setUniform("uFogFalloff", packet.fog.heightFalloff);
    };

    int mirrorSlotIdx = 0;
    for (const auto& obj : packet.objects) {
        if (skipMirrors && obj.isMirror) continue;
        const auto* gm = ensureGpuMesh(obj.mesh);
        if (gm == nullptr) continue;

        auto* prog = resolveSurfaceShader(ctx, obj.surfaceProgram);
        if (!prog) continue;
        prog->use();
        prog->setUniformMat4("uModel", obj.model.m.data(), 1, false);
        prog->setUniform("uUseInstancing", 0);
        bindCommonShaderState(prog, obj.material, obj.surfaceProgram);

        const bool bindMirror = (!skipMirrors && obj.isMirror && mirrorSlotIdx < activeMirrorCount);
        prog->setUniform("uIsMirror", bindMirror ? 1 : 0);
        if (bindMirror) {
            prog->setUniformMat4("uMirrorViewProj", mirrorViewProjs[static_cast<size_t>(mirrorSlotIdx)].m.data(), 1, false);
            juce::gl::glActiveTexture(juce::gl::GL_TEXTURE5);
            juce::gl::glBindTexture(juce::gl::GL_TEXTURE_2D, mirrorTex_[mirrorSlotIdx]);
            prog->setUniform("uMirrorTex", 5);
            ++mirrorSlotIdx;
        } else {
            const Mat4 idM = Mat4::identity();
            prog->setUniformMat4("uMirrorViewProj", idM.m.data(), 1, false);
            juce::gl::glActiveTexture(juce::gl::GL_TEXTURE5);
            juce::gl::glBindTexture(juce::gl::GL_TEXTURE_2D, envTex_);
            prog->setUniform("uMirrorTex", 5);
        }

        if (gm->vao != 0 && juce::gl::glBindVertexArray != nullptr)
            juce::gl::glBindVertexArray(gm->vao);
        juce::gl::glBindBuffer(juce::gl::GL_ELEMENT_ARRAY_BUFFER, gm->ebo);
        juce::gl::glDrawElements(juce::gl::GL_TRIANGLES, static_cast<GLsizei>(gm->indexCount),
                                 juce::gl::GL_UNSIGNED_INT, nullptr);
        ++outDrawCalls;
    }

    if (instVbo_ != 0 && juce::gl::glDrawElementsInstanced != nullptr && juce::gl::glVertexAttribDivisor != nullptr) {
        struct InstVert { Mat4 model; float fft; };
        std::vector<InstVert> instBuf;
        const Mat4 idM = Mat4::identity();
        for (const auto& batch : packet.instancedBatches) {
            const auto* gm = ensureGpuMesh(batch.mesh);
            if (gm == nullptr || batch.instanceModels.empty()) continue;
            auto* prog = resolveSurfaceShader(ctx, batch.surfaceProgram);
            if (!prog) continue;

            const size_t nInst = std::min<size_t>(batch.instanceModels.size(), 4096u);
            instBuf.resize(nInst);
            for (size_t k = 0; k < nInst; ++k) {
                instBuf[k].model = batch.instanceModels[k];
                instBuf[k].fft = (k < batch.instanceFft.size()) ? batch.instanceFft[k] : 0.0f;
            }

            prog->use();
            prog->setUniformMat4("uModel", idM.m.data(), 1, false);
            prog->setUniform("uUseInstancing", 1);
            bindCommonShaderState(prog, batch.material, batch.surfaceProgram);
            prog->setUniform("uIsMirror", 0);
            prog->setUniformMat4("uMirrorViewProj", idM.m.data(), 1, false);
            juce::gl::glActiveTexture(juce::gl::GL_TEXTURE5);
            juce::gl::glBindTexture(juce::gl::GL_TEXTURE_2D, envTex_);
            prog->setUniform("uMirrorTex", 5);

            if (gm->vao != 0 && juce::gl::glBindVertexArray != nullptr)
                juce::gl::glBindVertexArray(gm->vao);
            juce::gl::glBindBuffer(juce::gl::GL_ARRAY_BUFFER, instVbo_);
            juce::gl::glBufferData(juce::gl::GL_ARRAY_BUFFER,
                                   static_cast<GLsizeiptr>(nInst * sizeof(InstVert)),
                                   instBuf.data(), juce::gl::GL_DYNAMIC_DRAW);
            for (int col = 0; col < 4; ++col) {
                const GLuint loc = static_cast<GLuint>(3 + col);
                juce::gl::glEnableVertexAttribArray(loc);
                juce::gl::glVertexAttribPointer(loc, 4, juce::gl::GL_FLOAT, juce::gl::GL_FALSE,
                                                sizeof(InstVert),
                                                reinterpret_cast<const void*>(static_cast<size_t>(col) * 16));
                juce::gl::glVertexAttribDivisor(loc, 1);
            }
            juce::gl::glEnableVertexAttribArray(7);
            juce::gl::glVertexAttribPointer(7, 1, juce::gl::GL_FLOAT, juce::gl::GL_FALSE,
                                            sizeof(InstVert),
                                            reinterpret_cast<const void*>(sizeof(Mat4)));
            juce::gl::glVertexAttribDivisor(7, 1);

            juce::gl::glBindBuffer(juce::gl::GL_ELEMENT_ARRAY_BUFFER, gm->ebo);
            juce::gl::glDrawElementsInstanced(juce::gl::GL_TRIANGLES, static_cast<GLsizei>(gm->indexCount),
                                              juce::gl::GL_UNSIGNED_INT, nullptr, static_cast<GLsizei>(nInst));
            ++outDrawCalls;

            for (GLuint loc = 3; loc <= 7; ++loc) {
                juce::gl::glVertexAttribDivisor(loc, 0);
                juce::gl::glDisableVertexAttribArray(loc);
            }
            prog->setUniform("uUseInstancing", 0);
        }
    }
}

void OpenGl3DPbrEngine::renderParticlesPass(
    juce::OpenGLContext&,
    const Scene3DRenderPacket& packet,
    const Mat4& viewProj,
    const Vec3& camRight,
    const Vec3& camUp,
    uint32_t& outDrawCalls)
{
    if (!particleProg_ || packet.particles.empty() || juce::gl::glDrawElementsInstanced == nullptr)
        return;

    const size_t cap = std::min<size_t>(packet.particles.size(), 65536u);
    struct PartVert { float px, py, pz, sc, r, g, b, a; };
    std::vector<PartVert> instData;
    instData.reserve(cap);
    const auto& st = packet.particleStyle;
    const float pSize = std::max(0.01f, st.particleSize);
    for (size_t i = 0; i < cap; ++i) {
        const auto& p = packet.particles[i];
        if (!p.alive) continue;
        const float lifeNorm = std::clamp(1.0f - p.ageSec / std::max(0.01f, p.lifetimeSec), 0.0f, 1.0f);
        const float t = 1.0f - lifeNorm;
        const float cr = st.colorStart.r + (st.colorEnd.r - st.colorStart.r) * t;
        const float cg = st.colorStart.g + (st.colorEnd.g - st.colorStart.g) * t;
        const float cb = st.colorStart.b + (st.colorEnd.b - st.colorStart.b) * t;
        const float ca = std::clamp(st.colorStart.a + (st.colorEnd.a - st.colorStart.a) * t, 0.0f, 1.0f) * lifeNorm;
        instData.push_back({p.position.x, p.position.y, p.position.z, pSize, cr, cg, cb, ca});
    }
    if (instData.empty()) return;

    static constexpr float kCorners[8] = {-1.0f, -1.0f, 1.0f, -1.0f, -1.0f, 1.0f, 1.0f, 1.0f};
    if (partVao_ != 0 && juce::gl::glBindVertexArray != nullptr)
        juce::gl::glBindVertexArray(partVao_);

    juce::gl::glBindBuffer(juce::gl::GL_ARRAY_BUFFER, partCornerVbo_);
    juce::gl::glBufferData(juce::gl::GL_ARRAY_BUFFER, sizeof(kCorners), kCorners, juce::gl::GL_STATIC_DRAW);
    juce::gl::glEnableVertexAttribArray(0);
    juce::gl::glVertexAttribPointer(0, 2, juce::gl::GL_FLOAT, juce::gl::GL_FALSE, 0, nullptr);
    if (juce::gl::glVertexAttribDivisor != nullptr) juce::gl::glVertexAttribDivisor(0, 0);

    juce::gl::glBindBuffer(juce::gl::GL_ARRAY_BUFFER, partInstVbo_);
    juce::gl::glBufferData(juce::gl::GL_ARRAY_BUFFER,
                           static_cast<GLsizeiptr>(instData.size() * sizeof(PartVert)),
                           instData.data(), juce::gl::GL_DYNAMIC_DRAW);
    juce::gl::glEnableVertexAttribArray(1);
    juce::gl::glVertexAttribPointer(1, 4, juce::gl::GL_FLOAT, juce::gl::GL_FALSE, sizeof(PartVert), nullptr);
    juce::gl::glEnableVertexAttribArray(2);
    juce::gl::glVertexAttribPointer(2, 4, juce::gl::GL_FLOAT, juce::gl::GL_FALSE, sizeof(PartVert),
                                    reinterpret_cast<const void*>(4 * sizeof(float)));
    if (juce::gl::glVertexAttribDivisor != nullptr) {
        juce::gl::glVertexAttribDivisor(1, 1);
        juce::gl::glVertexAttribDivisor(2, 1);
    }

    particleProg_->use();
    particleProg_->setUniformMat4("uViewProj", viewProj.m.data(), 1, false);
    particleProg_->setUniform("uCamRight", camRight.x, camRight.y, camRight.z);
    particleProg_->setUniform("uCamUp", camUp.x, camUp.y, camUp.z);
    particleProg_->setUniform("uParticleShape", static_cast<int>(st.shapeKind));
    juce::gl::glEnable(juce::gl::GL_BLEND);
    juce::gl::glBlendFunc(juce::gl::GL_SRC_ALPHA, juce::gl::GL_ONE);
    juce::gl::glDepthMask(juce::gl::GL_FALSE);
    if (juce::gl::glDrawArraysInstanced != nullptr) {
        juce::gl::glDrawArraysInstanced(juce::gl::GL_TRIANGLE_STRIP, 0, 4, static_cast<GLsizei>(instData.size()));
        ++outDrawCalls;
    }
    juce::gl::glDepthMask(juce::gl::GL_TRUE);
    juce::gl::glDisable(juce::gl::GL_BLEND);
}

void OpenGl3DPbrEngine::renderPacket(
    juce::OpenGLContext& ctx,
    const Scene3DRenderPacket& packet,
    int viewportW,
    int viewportH)
{
    renderPacketToRect(ctx, packet, 0, 0, viewportW, viewportH);
}

void OpenGl3DPbrEngine::renderPacketToRect(
    juce::OpenGLContext& ctx,
    const Scene3DRenderPacket& packet,
    int dstX,
    int dstY,
    int dstW,
    int dstH)
{
    if (!initialized_.load(std::memory_order_acquire))
        return;

    juce::gl::glDisable(juce::gl::GL_SCISSOR_TEST);
    const int w = std::max(16, dstW);
    const int h = std::max(16, dstH);
    ensureSceneFbos(w, h);
    ensureAuxFbos();
    ensureEnvMatchesPacket(packet);
    uploadIblIfDirty();

    uint32_t draws = 0;
    uint32_t shadows = 0;
    std::array<Mat4, 16> lightMatrices{};
    std::array<int, 32> lightShadowIndices{};
    renderShadowPasses(ctx, packet, lightMatrices, lightShadowIndices, draws, shadows);

    const float aspect = static_cast<float>(w) / static_cast<float>(h);
    const Mat4 view = Mat4::lookAt(packet.cameraEye, packet.cameraTarget, packet.cameraUp);
    const bool useOrtho = packet.orthographic || packet.postProcess.orthographic;
    const float oh = std::max(0.25f, packet.orthoHalfHeight);
    Mat4 proj = useOrtho
        ? Mat4::orthographic(-oh * aspect, oh * aspect, -oh, oh, packet.nearZ, packet.farZ)
        : Mat4::perspective(packet.fovDeg, aspect, packet.nearZ, packet.farZ);
    if (packet.postProcess.taaEnabled) {
        auto halton = [](uint32_t idx, uint32_t base) noexcept -> float {
            float f = 1.0f, r = 0.0f;
            while (idx > 0u) {
                f /= static_cast<float>(base);
                r += f * static_cast<float>(idx % base);
                idx /= base;
            }
            return r - 0.5f;
        };
        const uint32_t sampleIdx = (packet.taaFrameIndex % 8u) + 1u;
        proj.m[8]  += (halton(sampleIdx, 2u) * 2.0f) / static_cast<float>(w);
        proj.m[9]  += (halton(sampleIdx, 3u) * 2.0f) / static_cast<float>(h);
    }
    const Mat4 viewProj = Mat4::multiply(proj, view);
    const Vec3 fwd = (packet.cameraTarget - packet.cameraEye).normalized();
    const Vec3 right = Vec3::cross(fwd, packet.cameraUp).normalized();
    const Vec3 up = Vec3::cross(right, fwd).normalized();
    const SkyAtmosphereUniforms skyU = computeSkyAtmosphere(packet.sky);

    auto drawSkyWithCamera = [&](Vec3 cFwd, Vec3 cRight, Vec3 cUp, float cAspect) {
        if (!skyProg_) return;
        juce::gl::glDisable(juce::gl::GL_DEPTH_TEST);
        skyProg_->use();
        skyProg_->setUniform("uCamFwd", cFwd.x, cFwd.y, cFwd.z);
        skyProg_->setUniform("uCamRight", cRight.x, cRight.y, cRight.z);
        skyProg_->setUniform("uCamUp", cUp.x, cUp.y, cUp.z);
        skyProg_->setUniform("uAspect", cAspect);
        skyProg_->setUniform("uTanHalfFov", std::tan(std::clamp(packet.fovDeg, 5.0f, 170.0f) * kDegToRad * 0.5f));
        skyProg_->setUniform("uSunDir", skyU.sunDir.x, skyU.sunDir.y, skyU.sunDir.z);
        skyProg_->setUniform("uZenithCol", skyU.zenithCol.x, skyU.zenithCol.y, skyU.zenithCol.z);
        skyProg_->setUniform("uHorizonCol", skyU.horizonCol.x, skyU.horizonCol.y, skyU.horizonCol.z);
        skyProg_->setUniform("uFogColor", packet.fog.color.r, packet.fog.color.g, packet.fog.color.b);
        skyProg_->setUniform("uFogDensity", packet.fog.density);
        juce::gl::glActiveTexture(juce::gl::GL_TEXTURE0);
        juce::gl::glBindTexture(juce::gl::GL_TEXTURE_2D, envTex_);
        skyProg_->setUniform("uEnvMap", 0);
        skyProg_->setUniform("uShowEnv", packet.showEnvBackdrop ? 1 : 0);
        skyProg_->setUniform("uEnvRotRad", packet.envRotationDeg * kDegToRad);
        skyProg_->setUniform("uEnvIntensity", packet.envIntensity);
        skyProg_->setUniform("uEnvBlur", packet.envBlur);
        drawFullscreenQuad();
        ++draws;
        juce::gl::glEnable(juce::gl::GL_DEPTH_TEST);
    };

    // Main HDR Scene Pass
    juce::gl::glBindFramebuffer(juce::gl::GL_FRAMEBUFFER, hdrFbo_);
    juce::gl::glViewport(0, 0, w, h);
    juce::gl::glClear(juce::gl::GL_COLOR_BUFFER_BIT | juce::gl::GL_DEPTH_BUFFER_BIT);
    drawSkyWithCamera(fwd, right, up, aspect);

    // Planar mirror reflection passes (up to 4 mirrors)
    std::array<Mat4, 4> mirrorViewProjs{};
    int mirrorSlot = 0;
    for (const auto& obj : packet.objects) {
        if (!obj.isMirror || mirrorSlot >= 4) continue;
        const auto mCam = computePlanarMirrorCamera(
            obj.model, packet.cameraEye, packet.cameraTarget, packet.cameraUp,
            packet.fovDeg, aspect, packet.nearZ, packet.farZ);
        mirrorViewProjs[static_cast<size_t>(mirrorSlot)] = mCam.viewProj;

        const Vec3 mFwd = (mCam.target - mCam.eye).normalized();
        const Vec3 mRight = Vec3::cross(mFwd, mCam.up).normalized();
        const Vec3 mUp = Vec3::cross(mRight, mFwd).normalized();

        juce::gl::glBindFramebuffer(juce::gl::GL_FRAMEBUFFER, mirrorFbo_[mirrorSlot]);
        juce::gl::glViewport(0, 0, kMirrorSize, kMirrorSize);
        juce::gl::glClear(juce::gl::GL_COLOR_BUFFER_BIT | juce::gl::GL_DEPTH_BUFFER_BIT);
        drawSkyWithCamera(mFwd, mRight, mUp, aspect);
        renderGeometryPass(ctx, packet, mCam.viewProj, mCam.eye,
                           lightMatrices, lightShadowIndices, mirrorViewProjs, 0, true, draws);
        ++mirrorSlot;
    }

    // Restore main HDR FBO for primary geometry + particles
    juce::gl::glBindFramebuffer(juce::gl::GL_FRAMEBUFFER, hdrFbo_);
    juce::gl::glViewport(0, 0, w, h);
    renderGeometryPass(ctx, packet, viewProj, packet.cameraEye, lightMatrices, lightShadowIndices,
                       mirrorViewProjs, mirrorSlot, false, draws);
    renderParticlesPass(ctx, packet, viewProj, right, up, draws);

    // Full HDR Post-Processing Chain (GTAO -> 5-mip Bloom -> DoF -> TAA -> Cel Outline -> ACES Tonemap)
    juce::gl::glDisable(juce::gl::GL_DEPTH_TEST);
    unsigned int activeHdrTex = hdrColorTex_;
    unsigned int scratchHdrTex = ppTex_;
    unsigned int scratchHdrFbo = ppFbo_;

    auto swapToTarget = [&](unsigned int targetFbo, unsigned int targetTex) {
        if (targetFbo == ppFbo_) {
            activeHdrTex = ppTex_;
            scratchHdrTex = gtaoTex_;
            scratchHdrFbo = gtaoFbo_;
        } else {
            activeHdrTex = targetTex;
            scratchHdrTex = ppTex_;
            scratchHdrFbo = ppFbo_;
        }
    };

    if (packet.postProcess.gtaoEnabled && gtaoProg_) {
        juce::gl::glBindFramebuffer(juce::gl::GL_FRAMEBUFFER, scratchHdrFbo);
        juce::gl::glViewport(0, 0, w, h);
        gtaoProg_->use();
        juce::gl::glActiveTexture(juce::gl::GL_TEXTURE0);
        juce::gl::glBindTexture(juce::gl::GL_TEXTURE_2D, activeHdrTex);
        gtaoProg_->setUniform("uColorTex", 0);
        juce::gl::glActiveTexture(juce::gl::GL_TEXTURE1);
        juce::gl::glBindTexture(juce::gl::GL_TEXTURE_2D, hdrDepthTex_);
        gtaoProg_->setUniform("uDepthTex", 1);
        gtaoProg_->setUniform("uRadiusPx", 8.0f);
        gtaoProg_->setUniform("uStrength", 0.65f);
        drawFullscreenQuad();
        swapToTarget(scratchHdrFbo, scratchHdrTex);
    }

    if (packet.postProcess.dofEnabled && dofProg_) {
        juce::gl::glBindFramebuffer(juce::gl::GL_FRAMEBUFFER, scratchHdrFbo);
        juce::gl::glViewport(0, 0, w, h);
        dofProg_->use();
        juce::gl::glActiveTexture(juce::gl::GL_TEXTURE0);
        juce::gl::glBindTexture(juce::gl::GL_TEXTURE_2D, activeHdrTex);
        dofProg_->setUniform("uColorTex", 0);
        juce::gl::glActiveTexture(juce::gl::GL_TEXTURE1);
        juce::gl::glBindTexture(juce::gl::GL_TEXTURE_2D, hdrDepthTex_);
        dofProg_->setUniform("uDepthTex", 1);
        const float focusDist = std::clamp(packet.postProcess.dofFocusDistance, packet.nearZ + 0.05f, packet.farZ - 0.1f);
        const float focusDepth = std::clamp((focusDist - packet.nearZ) / std::max(0.1f, packet.farZ - packet.nearZ), 0.02f, 0.98f);
        dofProg_->setUniform("uFocusDepth", focusDepth);
        dofProg_->setUniform("uAperture", std::clamp(packet.postProcess.dofBlurAmount * 12.0f, 0.0f, 16.0f));
        drawFullscreenQuad();
        swapToTarget(scratchHdrFbo, scratchHdrTex);
    }

    if (packet.postProcess.celOutline && celProg_) {
        juce::gl::glBindFramebuffer(juce::gl::GL_FRAMEBUFFER, scratchHdrFbo);
        juce::gl::glViewport(0, 0, w, h);
        celProg_->use();
        juce::gl::glActiveTexture(juce::gl::GL_TEXTURE0);
        juce::gl::glBindTexture(juce::gl::GL_TEXTURE_2D, activeHdrTex);
        celProg_->setUniform("uColorTex", 0);
        juce::gl::glActiveTexture(juce::gl::GL_TEXTURE1);
        juce::gl::glBindTexture(juce::gl::GL_TEXTURE_2D, hdrDepthTex_);
        celProg_->setUniform("uDepthTex", 1);
        drawFullscreenQuad();
        swapToTarget(scratchHdrFbo, scratchHdrTex);
    }

    if (packet.postProcess.taaEnabled && taaProg_) {
        const int writeIdx = 1 - taaReadIdx_;
        juce::gl::glBindFramebuffer(juce::gl::GL_FRAMEBUFFER, taaFbo_[writeIdx]);
        juce::gl::glViewport(0, 0, w, h);
        taaProg_->use();
        juce::gl::glActiveTexture(juce::gl::GL_TEXTURE0);
        juce::gl::glBindTexture(juce::gl::GL_TEXTURE_2D, activeHdrTex);
        taaProg_->setUniform("uCurrentTex", 0);
        juce::gl::glActiveTexture(juce::gl::GL_TEXTURE1);
        juce::gl::glBindTexture(juce::gl::GL_TEXTURE_2D, taaTex_[taaReadIdx_]);
        taaProg_->setUniform("uHistoryTex", 1);
        taaProg_->setUniform("uHistoryBlend", (packet.taaFrameIndex > 0) ? 0.82f : 0.0f);
        drawFullscreenQuad();
        taaReadIdx_ = writeIdx;
        activeHdrTex = taaTex_[taaReadIdx_];
    }

    unsigned int bloomResultTex = bloomTex_[0];
    if (packet.postProcess.bloomEnabled && bloomExtractProg_ && bloomBlurProg_) {
        juce::gl::glBindFramebuffer(juce::gl::GL_FRAMEBUFFER, bloomFbo_[0]);
        juce::gl::glViewport(0, 0, std::max(4, w >> 1), std::max(4, h >> 1));
        bloomExtractProg_->use();
        juce::gl::glActiveTexture(juce::gl::GL_TEXTURE0);
        juce::gl::glBindTexture(juce::gl::GL_TEXTURE_2D, activeHdrTex);
        bloomExtractProg_->setUniform("uColorTex", 0);
        bloomExtractProg_->setUniform("uThreshold", packet.postProcess.bloomThreshold);
        drawFullscreenQuad();

        for (int m = 0; m < 3; ++m) {
            const int bw = std::max(4, w >> (m + 1));
            const int bh = std::max(4, h >> (m + 1));
            const unsigned int srcTex = (m == 0) ? bloomTex_[0] : bloomTex_[m - 1];
            juce::gl::glBindFramebuffer(juce::gl::GL_FRAMEBUFFER, bloomScratchFbo_[m]);
            juce::gl::glViewport(0, 0, bw, bh);
            bloomBlurProg_->use();
            juce::gl::glBindTexture(juce::gl::GL_TEXTURE_2D, srcTex);
            bloomBlurProg_->setUniform("uTex", 0);
            bloomBlurProg_->setUniform("uDir", 1.0f, 0.0f);
            drawFullscreenQuad();

            juce::gl::glBindFramebuffer(juce::gl::GL_FRAMEBUFFER, bloomFbo_[m]);
            juce::gl::glBindTexture(juce::gl::GL_TEXTURE_2D, bloomScratchTex_[m]);
            bloomBlurProg_->setUniform("uDir", 0.0f, 1.0f);
            drawFullscreenQuad();
        }
        // Additive upsample pass from mip 2 -> 1 -> 0 so all bloom levels accumulate into bloomTex_[0]
        juce::gl::glEnable(juce::gl::GL_BLEND);
        juce::gl::glBlendFunc(juce::gl::GL_ONE, juce::gl::GL_ONE);
        for (int m = 2; m >= 1; --m) {
            const int dstW = std::max(4, w >> m);
            const int dstH = std::max(4, h >> m);
            juce::gl::glBindFramebuffer(juce::gl::GL_FRAMEBUFFER, bloomFbo_[m - 1]);
            juce::gl::glViewport(0, 0, dstW, dstH);
            bloomBlurProg_->use();
            juce::gl::glActiveTexture(juce::gl::GL_TEXTURE0);
            juce::gl::glBindTexture(juce::gl::GL_TEXTURE_2D, bloomTex_[m]);
            bloomBlurProg_->setUniform("uTex", 0);
            bloomBlurProg_->setUniform("uDir", 0.5f, 0.5f);
            drawFullscreenQuad();
        }
        juce::gl::glDisable(juce::gl::GL_BLEND);
        bloomResultTex = bloomTex_[0];
    }

    juce::gl::glBindFramebuffer(juce::gl::GL_FRAMEBUFFER, ctx.getFrameBufferID());
    juce::gl::glViewport(dstX, dstY, w, h);
    if (dstX != 0 || dstY != 0) {
        juce::gl::glEnable(juce::gl::GL_SCISSOR_TEST);
        juce::gl::glScissor(dstX, dstY, w, h);
    }
    if (tonemapProg_) {
        tonemapProg_->use();
        juce::gl::glActiveTexture(juce::gl::GL_TEXTURE0);
        juce::gl::glBindTexture(juce::gl::GL_TEXTURE_2D, activeHdrTex);
        tonemapProg_->setUniform("uHdrTex", 0);
        juce::gl::glActiveTexture(juce::gl::GL_TEXTURE1);
        juce::gl::glBindTexture(juce::gl::GL_TEXTURE_2D, bloomResultTex);
        tonemapProg_->setUniform("uBloomTex", 1);
        tonemapProg_->setUniform("uBloomGain", packet.postProcess.bloomEnabled ? (packet.postProcess.bloomIntensity * 0.25f) : 0.0f);
        tonemapProg_->setUniform("uSaturation", packet.postProcess.saturation);
        tonemapProg_->setUniform("uContrast", packet.postProcess.contrast);
        tonemapProg_->setUniform("uWarmth", packet.postProcess.warmth);
        tonemapProg_->setUniform("uVignette", packet.postProcess.vignette);
        drawFullscreenQuad();
        ++draws;
    }

    drawCallCount_.store(draws, std::memory_order_relaxed);
    shadowPassCount_.store(shadows, std::memory_order_relaxed);

    // Leave clean GL state for subsequent overlay compositing
    juce::gl::glUseProgram(0);
    if (juce::gl::glBindVertexArray != nullptr)
        juce::gl::glBindVertexArray(0);
    juce::gl::glBindBuffer(juce::gl::GL_ARRAY_BUFFER, 0);
    juce::gl::glBindBuffer(juce::gl::GL_ELEMENT_ARRAY_BUFFER, 0);
    juce::gl::glActiveTexture(juce::gl::GL_TEXTURE0);
    juce::gl::glBindTexture(juce::gl::GL_TEXTURE_2D, 0);
    juce::gl::glDisable(juce::gl::GL_DEPTH_TEST);
    juce::gl::glDisable(juce::gl::GL_CULL_FACE);
    juce::gl::glDisable(juce::gl::GL_BLEND);
    juce::gl::glDisable(juce::gl::GL_SCISSOR_TEST);
}

} // namespace plugit::runtime
