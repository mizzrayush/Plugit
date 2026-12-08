#include "plugit/runtime/SceneSoftwareRasterizer.h"
#include "plugit/core/scene/SurfaceShaderCompiler.h"
#include <algorithm>
#include <cmath>
#include <limits>

namespace plugit::runtime {
namespace {

using namespace plugit::core::scene;

struct ClipVert {
    Vec4 clip{};
    Vec3 worldPos{};
    Vec3 worldNormal{};
    Vec2 uv{};
};

[[nodiscard]] Vec4 mulMat4Vec4(const Mat4& m, Vec3 v, float w) noexcept
{
    return {
        m.m[0] * v.x + m.m[4] * v.y + m.m[8]  * v.z + m.m[12] * w,
        m.m[1] * v.x + m.m[5] * v.y + m.m[9]  * v.z + m.m[13] * w,
        m.m[2] * v.x + m.m[6] * v.y + m.m[10] * v.z + m.m[14] * w,
        m.m[3] * v.x + m.m[7] * v.y + m.m[11] * v.z + m.m[15] * w,
    };
}

[[nodiscard]] Vec3 mulMat4Dir(const Mat4& m, Vec3 d) noexcept
{
    return {
        m.m[0] * d.x + m.m[4] * d.y + m.m[8]  * d.z,
        m.m[1] * d.x + m.m[5] * d.y + m.m[9]  * d.z,
        m.m[2] * d.x + m.m[6] * d.y + m.m[10] * d.z,
    };
}

[[nodiscard]] Mat4 makeOrtho(float halfW, float halfH, float nearZ, float farZ) noexcept
{
    const float invZ = 1.0f / std::max(1.0e-4f, farZ - nearZ);
    Mat4 r{};
    r.m = {
        1.0f / std::max(1.0e-3f, halfW), 0.0f, 0.0f, 0.0f,
        0.0f, 1.0f / std::max(1.0e-3f, halfH), 0.0f, 0.0f,
        0.0f, 0.0f, -2.0f * invZ, 0.0f,
        0.0f, 0.0f, -(farZ + nearZ) * invZ, 1.0f
    };
    return r;
}

[[nodiscard]] Vec3 sunDirectionFromSky(const SkyDesc& sky) noexcept
{
    const float elev = sky.sunHeightDeg * kDegToRad;
    const float azim = sky.sunTurnDeg * kDegToRad;
    const float ce = std::cos(elev);
    return Vec3{ce * std::cos(azim), std::sin(elev), ce * std::sin(azim)}.normalized();
}

[[nodiscard]] Vec3 evaluateSkyColor(Vec3 rayDir, const SkyDesc& sky) noexcept
{
    const Vec3 d = rayDir.normalized();
    const Vec3 sunDir = sunDirectionFromSky(sky);
    const float up = std::clamp(d.y, -1.0f, 1.0f);
    const float sunUp = std::clamp(sunDir.y, -0.5f, 1.0f);
    const float dayT = std::clamp((sunUp + 0.15f) / 0.55f, 0.0f, 1.0f);
    const float turb = std::clamp(sky.turbidity * 0.12f, 0.05f, 0.8f);

    const Vec3 zenithDay{0.10f, 0.28f, 0.65f};
    const Vec3 horizDay = Vec3::lerp({0.58f, 0.74f, 0.90f}, {0.82f, 0.68f, 0.54f}, turb);
    const Vec3 zenithNight{0.015f, 0.022f, 0.055f};
    const Vec3 horizNight{0.045f, 0.06f, 0.11f};

    const Vec3 zenith = Vec3::lerp(zenithNight, zenithDay, dayT);
    const Vec3 horizon = Vec3::lerp(horizNight, horizDay, dayT);

    Vec3 col;
    if (up >= 0.0f) {
        const float hT = std::pow(1.0f - up, 2.2f);
        col = Vec3::lerp(zenith, horizon, hT);
    } else {
        col = Vec3::lerp(horizon * 0.55f, {0.06f, 0.07f, 0.09f}, std::clamp(-up * 2.0f, 0.0f, 1.0f));
    }

    const float sunCos = std::max(0.0f, Vec3::dot(d, sunDir));
    const float mieHalo = std::pow(sunCos, 14.0f) * 0.45f * (0.3f + 0.7f * dayT);
    const float sunDisk = (sunCos > 0.9985f) ? 4.2f : std::pow(sunCos, 380.0f) * 2.0f;
    const Vec3 sunTint = Vec3::lerp({1.0f, 0.48f, 0.22f}, {1.0f, 0.96f, 0.88f}, dayT);
    col = col + sunTint * (mieHalo + sunDisk * dayT);

    if (dayT < 0.35f && up > 0.05f && sky.starVisibility > 0.01f) {
        const float sx = std::sin(d.x * 137.5f + d.z * 211.3f);
        const float sy = std::cos(d.y * 193.7f - d.x * 91.1f);
        const float starMask = (sx * sy > 0.975f) ? 1.0f : 0.0f;
        col = col + Vec3{0.85f, 0.90f, 1.0f} * (starMask * sky.starVisibility * (1.0f - dayT / 0.35f) * 1.4f);
    }
    return col;
}

[[nodiscard]] float ggxD(float ndh, float roughness) noexcept
{
    const float a = std::max(0.045f, roughness * roughness);
    const float a2 = a * a;
    const float denom = ndh * ndh * (a2 - 1.0f) + 1.0f;
    return a2 / std::max(1.0e-5f, kPiF * denom * denom);
}

[[nodiscard]] float schlickG1(float ndv, float k) noexcept
{
    return ndv / std::max(1.0e-5f, ndv * (1.0f - k) + k);
}

[[nodiscard]] Vec3 shadePbrPixel(
    Vec3 worldPos,
    Vec3 normal,
    Vec2 uv,
    const Scene3DRenderPacket& packet,
    const Scene3DRenderObject& obj) noexcept
{
    Vec3 N = normal.normalized();
    if (N.lengthSq() < 1.0e-5f) N = {0.0f, 1.0f, 0.0f};
    const Vec3 V = (packet.cameraEye - worldPos).normalized();

    PbrMaterialDesc mat = obj.material;
    if (obj.surfaceProgram.has_value() && obj.surfaceProgram->opCount > 0) {
        const Vec4 surf = SurfaceShaderCompiler::evaluateCpu(*obj.surfaceProgram, worldPos, N, V, uv);
        mat.albedo.r = std::clamp(mat.albedo.r * (0.35f + 0.85f * surf.x), 0.0f, 1.5f);
        mat.albedo.g = std::clamp(mat.albedo.g * (0.35f + 0.85f * surf.y), 0.0f, 1.5f);
        mat.albedo.b = std::clamp(mat.albedo.b * (0.35f + 0.85f * surf.z), 0.0f, 1.5f);
        mat.roughness = std::clamp(mat.roughness * (0.65f + 0.55f * (1.0f - surf.w)), 0.04f, 1.0f);
    }

    const Vec3 baseAlbedo{mat.albedo.r, mat.albedo.g, mat.albedo.b};
    const float metallic = std::clamp(mat.metallic, 0.0f, 1.0f);
    const float roughness = std::clamp(mat.roughness, 0.045f, 1.0f);
    const Vec3 F0 = Vec3::lerp({0.04f, 0.04f, 0.04f}, baseAlbedo, metallic);
    const float ndv = std::max(0.001f, Vec3::dot(N, V));
    const float kDirect = (roughness + 1.0f) * (roughness + 1.0f) * 0.125f;

    Vec3 Lo{0.0f, 0.0f, 0.0f};
    const size_t lightLimit = std::min(packet.lights.size(), kMaxSceneLights);
    for (size_t i = 0; i < lightLimit; ++i) {
        const auto& l = packet.lights[i];
        Vec3 L{};
        float atten = l.intensity;
        if (l.kind == Light3DKind::Directional || l.kind == Light3DKind::Environment) {
            L = (-l.direction).normalized();
        } else {
            const Vec3 delta = l.position - worldPos;
            const float dist = delta.length();
            if (dist > std::max(0.1f, l.range)) continue;
            L = (dist > 1.0e-5f) ? (delta * (1.0f / dist)) : Vec3{0.0f, 1.0f, 0.0f};
            const float fade = std::clamp(1.0f - (dist / std::max(0.1f, l.range)), 0.0f, 1.0f);
            atten *= (fade * fade) / (1.0f + 0.12f * dist * dist);
            if (l.kind == Light3DKind::Spot) {
                const float cosTheta = Vec3::dot(-L, l.direction.normalized());
                const float cosOuter = std::cos(std::clamp(l.spotAngleDeg, 5.0f, 89.0f) * kDegToRad);
                if (cosTheta < cosOuter) continue;
                atten *= std::clamp((cosTheta - cosOuter) / std::max(0.05f, 1.0f - cosOuter), 0.0f, 1.0f);
            }
        }

        const float ndl = std::max(0.0f, Vec3::dot(N, L));
        if (ndl <= 0.0f) continue;

        const Vec3 H = (V + L).normalized();
        const float ndh = std::max(0.0f, Vec3::dot(N, H));
        const float hdv = std::clamp(Vec3::dot(H, V), 0.0f, 1.0f);
        const float oneMinusH = 1.0f - hdv;
        const float oneMinusH2 = oneMinusH * oneMinusH;
        const float fresT = oneMinusH2 * oneMinusH2 * oneMinusH;
        const Vec3 F = F0 + (Vec3{1.0f, 1.0f, 1.0f} - F0) * fresT;

        const float D = ggxD(ndh, roughness);
        const float G = schlickG1(ndv, kDirect) * schlickG1(ndl, kDirect);
        const Vec3 spec = (F * (D * G)) * (1.0f / std::max(0.001f, 4.0f * ndv * ndl));
        const Vec3 kD = (Vec3{1.0f, 1.0f, 1.0f} - F) * (1.0f - metallic);
        const Vec3 diff = kD * baseAlbedo * (1.0f / kPiF);
        const Vec3 lCol{l.color.r, l.color.g, l.color.b};
        Lo = Lo + (diff + spec) * (lCol * (atten * ndl));
    }

    // Split-Sum .hdr IBL (diffuse irradiance + GGX prefiltered specular mip + BRDF LUT) or sky fallback
    const Vec3 R = (N * (2.0f * Vec3::dot(N, V)) - V).normalized();
    Vec3 envSpec{};
    Vec3 envDiff{};
    const float envScale = std::max(0.0f, packet.envIntensity);
    if (packet.activeIbl != nullptr && packet.activeIbl->valid()) {
        envDiff = HdrEnvironmentLoader::sampleEquirectangular(
            packet.activeIbl->diffuseIrradiance, N, packet.envRotationDeg) * envScale;
        const size_t mipCount = packet.activeIbl->prefilteredSpecularMips.size();
        const float mipF = std::clamp(roughness, 0.0f, 1.0f) * static_cast<float>(std::max<size_t>(1, mipCount) - 1u);
        const size_t m0 = std::min(mipCount - 1u, static_cast<size_t>(std::floor(mipF)));
        const size_t m1 = std::min(mipCount - 1u, m0 + 1u);
        const float mf = mipF - static_cast<float>(m0);
        const Vec3 s0 = HdrEnvironmentLoader::sampleEquirectangular(
            packet.activeIbl->prefilteredSpecularMips[m0], R, packet.envRotationDeg);
        const Vec3 s1 = HdrEnvironmentLoader::sampleEquirectangular(
            packet.activeIbl->prefilteredSpecularMips[m1], R, packet.envRotationDeg);
        envSpec = Vec3::lerp(s0, s1, mf) * envScale;
    } else {
        envSpec = evaluateSkyColor(R, packet.sky) * envScale;
        envDiff = evaluateSkyColor(N, packet.sky) * (0.35f * envScale);
    }

    const float oneMinusNdv = 1.0f - ndv;
    const float oneMinusNdv2 = oneMinusNdv * oneMinusNdv;
    const float envFres = oneMinusNdv2 * oneMinusNdv2;
    const Vec3 kS = F0 + (Vec3{std::max(0.04f, 1.0f - roughness) - F0.x,
                               std::max(0.04f, 1.0f - roughness) - F0.y,
                               std::max(0.04f, 1.0f - roughness) - F0.z}) * envFres;
    Vec3 specTerm = envSpec * kS * (obj.isMirror ? 0.85f : (0.28f + 0.55f * (1.0f - roughness)));
    if (packet.activeIbl != nullptr && packet.activeIbl->valid() && !obj.isMirror) {
        const Vec2 brdf = packet.activeIbl->sampleBrdfLut(ndv, roughness);
        specTerm = envSpec * (F0 * brdf.x + Vec3{brdf.y, brdf.y, brdf.y});
    }
    Vec3 ambient = envDiff * baseAlbedo * (1.0f - metallic) + specTerm;
    if (mat.clearcoat > 0.01f) {
        ambient = ambient + envSpec * (mat.clearcoat * 0.25f * (0.04f + 0.96f * envFres));
    }

    const Vec3 emissive{
        mat.emission.r * mat.emissionIntensity,
        mat.emission.g * mat.emissionIntensity,
        mat.emission.b * mat.emissionIntensity
    };
    return Lo + ambient + emissive;
}

void drawLineHdr(
    int w, int h,
    std::vector<Vec3>& colorBuf,
    std::vector<float>& depthBuf,
    Vec3 p0, Vec3 p1,
    Vec3 col) noexcept
{
    const float dx = p1.x - p0.x;
    const float dy = p1.y - p0.y;
    const int steps = std::max(1, static_cast<int>(std::ceil(std::max(std::abs(dx), std::abs(dy)))));
    for (int s = 0; s <= steps; ++s) {
        const float t = static_cast<float>(s) / static_cast<float>(steps);
        const int px = static_cast<int>(std::lround(p0.x + dx * t));
        const int py = static_cast<int>(std::lround(p0.y + dy * t));
        const float pz = p0.z + (p1.z - p0.z) * t - 0.0008f;
        if (px < 0 || px >= w || py < 0 || py >= h) continue;
        const size_t idx = static_cast<size_t>(py) * static_cast<size_t>(w) + static_cast<size_t>(px);
        if (pz < depthBuf[idx]) {
            depthBuf[idx] = pz;
            colorBuf[idx] = col;
        }
    }
}

void rasterizeTriangle(
    int w, int h,
    const ClipVert& v0, const ClipVert& v1, const ClipVert& v2,
    const Scene3DRenderPacket& packet,
    const Scene3DRenderObject& obj,
    std::vector<Vec3>& colorBuf,
    std::vector<float>& depthBuf,
    std::vector<float>& ndcDepthBuf)
{
    auto clipToScreen = [w, h](const ClipVert& v) noexcept -> Vec3 {
        const float invW = (std::abs(v.clip.w) > 1.0e-5f) ? (1.0f / v.clip.w) : 1.0f;
        const float ndcX = v.clip.x * invW;
        const float ndcY = v.clip.y * invW;
        const float ndcZ = v.clip.z * invW;
        return {
            (ndcX * 0.5f + 0.5f) * static_cast<float>(w),
            (0.5f - ndcY * 0.5f) * static_cast<float>(h),
            ndcZ * 0.5f + 0.5f
        };
    };

    const Vec3 s0 = clipToScreen(v0);
    const Vec3 s1 = clipToScreen(v1);
    const Vec3 s2 = clipToScreen(v2);

    const float area = (s1.x - s0.x) * (s2.y - s0.y) - (s1.y - s0.y) * (s2.x - s0.x);
    if (std::abs(area) < 1.0e-4f) return;

    if (packet.wireframe || obj.wireframe) {
        const Vec3 wireCol{obj.material.albedo.r + 0.25f, obj.material.albedo.g + 0.55f, obj.material.albedo.b + 0.7f};
        drawLineHdr(w, h, colorBuf, depthBuf, s0, s1, wireCol);
        drawLineHdr(w, h, colorBuf, depthBuf, s1, s2, wireCol);
        drawLineHdr(w, h, colorBuf, depthBuf, s2, s0, wireCol);
        return;
    }

    const int minX = std::max(0, static_cast<int>(std::floor(std::min({s0.x, s1.x, s2.x}))));
    const int maxX = std::min(w - 1, static_cast<int>(std::ceil(std::max({s0.x, s1.x, s2.x}))));
    const int minY = std::max(0, static_cast<int>(std::floor(std::min({s0.y, s1.y, s2.y}))));
    const int maxY = std::min(h - 1, static_cast<int>(std::ceil(std::max({s0.y, s1.y, s2.y}))));
    if (minX > maxX || minY > maxY) return;

    const float invArea = 1.0f / area;
    const float w0Recip = (std::abs(v0.clip.w) > 1.0e-5f) ? (1.0f / v0.clip.w) : 1.0f;
    const float w1Recip = (std::abs(v1.clip.w) > 1.0e-5f) ? (1.0f / v1.clip.w) : 1.0f;
    const float w2Recip = (std::abs(v2.clip.w) > 1.0e-5f) ? (1.0f / v2.clip.w) : 1.0f;
    const bool backface = area > 0.0f; // CCW screen check: flip normal if viewed from inside/back

    for (int py = minY; py <= maxY; ++py) {
        for (int px = minX; px <= maxX; ++px) {
            const float cx = static_cast<float>(px) + 0.5f;
            const float cy = static_cast<float>(py) + 0.5f;
            const float b0 = ((s1.x - cx) * (s2.y - cy) - (s1.y - cy) * (s2.x - cx)) * invArea;
            const float b1 = ((s2.x - cx) * (s0.y - cy) - (s2.y - cy) * (s0.x - cx)) * invArea;
            const float b2 = 1.0f - b0 - b1;
            if (b0 < -1.0e-4f || b1 < -1.0e-4f || b2 < -1.0e-4f) continue;

            const float z = b0 * s0.z + b1 * s1.z + b2 * s2.z;
            if (z < 0.0f || z > 1.0f) continue;
            const size_t idx = static_cast<size_t>(py) * static_cast<size_t>(w) + static_cast<size_t>(px);
            if (z >= depthBuf[idx]) continue;

            const float perspDenom = b0 * w0Recip + b1 * w1Recip + b2 * w2Recip;
            const float invDenom = (std::abs(perspDenom) > 1.0e-6f) ? (1.0f / perspDenom) : 1.0f;
            const float a0 = (b0 * w0Recip) * invDenom;
            const float a1 = (b1 * w1Recip) * invDenom;
            const float a2 = 1.0f - a0 - a1;

            const Vec3 worldPos = v0.worldPos * a0 + v1.worldPos * a1 + v2.worldPos * a2;
            Vec3 worldN = v0.worldNormal * a0 + v1.worldNormal * a1 + v2.worldNormal * a2;
            if (backface) worldN = -worldN;
            const Vec2 uv = v0.uv * a0 + v1.uv * a1 + v2.uv * a2;

            Vec3 shaded = shadePbrPixel(worldPos, worldN, uv, packet, obj);

            if (packet.fog.density > 1.0e-5f) {
                const float dist = (worldPos - packet.cameraEye).length();
                const float hFactor = std::exp(-std::max(0.0f, worldPos.y - packet.fog.baseHeight)
                                               * std::max(0.0f, packet.fog.heightFalloff));
                const float fogAmt = 1.0f - std::exp(-packet.fog.density * dist * hFactor);
                const Vec3 fogCol{packet.fog.color.r, packet.fog.color.g, packet.fog.color.b};
                shaded = Vec3::lerp(shaded, fogCol, std::clamp(fogAmt, 0.0f, 1.0f));
            }

            depthBuf[idx] = z;
            ndcDepthBuf[idx] = z;
            if (obj.material.transmission > 0.05f && obj.material.albedo.a < 0.99f) {
                const float alpha = std::clamp(obj.material.albedo.a, 0.12f, 0.95f);
                colorBuf[idx] = Vec3::lerp(colorBuf[idx], shaded, alpha);
            } else {
                colorBuf[idx] = shaded;
            }
        }
    }
}

void clipAndRasterizeTriangle(
    int w, int h,
    const ClipVert& v0, const ClipVert& v1, const ClipVert& v2,
    float nearZ,
    const Scene3DRenderPacket& packet,
    const Scene3DRenderObject& obj,
    std::vector<Vec3>& colorBuf,
    std::vector<float>& depthBuf,
    std::vector<float>& ndcDepthBuf)
{
    auto lerpClip = [](const ClipVert& a, const ClipVert& b, float t) noexcept -> ClipVert {
        return {
            {
                a.clip.x + (b.clip.x - a.clip.x) * t,
                a.clip.y + (b.clip.y - a.clip.y) * t,
                a.clip.z + (b.clip.z - a.clip.z) * t,
                a.clip.w + (b.clip.w - a.clip.w) * t,
            },
            Vec3::lerp(a.worldPos, b.worldPos, t),
            Vec3::lerp(a.worldNormal, b.worldNormal, t),
            {a.uv.x + (b.uv.x - a.uv.x) * t, a.uv.y + (b.uv.y - a.uv.y) * t}
        };
    };

    const ClipVert inPoly[3] = {v0, v1, v2};
    ClipVert outPoly[6]{};
    int outCount = 0;

    for (int i = 0; i < 3; ++i) {
        const ClipVert& cur = inPoly[i];
        const ClipVert& nxt = inPoly[(i + 1) % 3];
        const bool curIn = packet.orthographic ? (cur.clip.z >= -cur.clip.w) : (cur.clip.w >= nearZ);
        const bool nxtIn = packet.orthographic ? (nxt.clip.z >= -nxt.clip.w) : (nxt.clip.w >= nearZ);
        if (curIn) outPoly[outCount++] = cur;
        if (curIn != nxtIn) {
            const float dCur = packet.orthographic ? (cur.clip.z + cur.clip.w) : (cur.clip.w - nearZ);
            const float dNxt = packet.orthographic ? (nxt.clip.z + nxt.clip.w) : (nxt.clip.w - nearZ);
            const float denom = dCur - dNxt;
            const float t = (std::abs(denom) > 1.0e-6f) ? std::clamp(dCur / denom, 0.0f, 1.0f) : 0.5f;
            outPoly[outCount++] = lerpClip(cur, nxt, t);
        }
    }
    if (outCount < 3) return;
    for (int i = 1; i + 1 < outCount; ++i) {
        rasterizeTriangle(w, h, outPoly[0], outPoly[i], outPoly[i + 1],
                          packet, obj, colorBuf, depthBuf, ndcDepthBuf);
    }
}

} // namespace

void SceneSoftwareRasterizer::renderFrame(const Scene3DRenderPacket& packet, juce::Image& targetImage)
{
    const int w = std::max(8, packet.width);
    const int h = std::max(8, packet.height);
    if (!targetImage.isValid() || targetImage.getWidth() != w || targetImage.getHeight() != h) {
        targetImage = juce::Image(juce::Image::ARGB, w, h, true);
    }

    const size_t totalPx = static_cast<size_t>(w) * static_cast<size_t>(h);
    std::vector<Vec3> colorBuf(totalPx, {0.0f, 0.0f, 0.0f});
    std::vector<float> depthBuf(totalPx, 1.0f);
    std::vector<float> ndcDepthBuf(totalPx, 1.0f);

    const float aspect = static_cast<float>(w) / static_cast<float>(h);
    const Mat4 view = Mat4::lookAt(packet.cameraEye, packet.cameraTarget, packet.cameraUp);
    const Mat4 proj = packet.orthographic
        ? makeOrtho(packet.orthoHalfHeight * aspect, packet.orthoHalfHeight, packet.nearZ, packet.farZ)
        : Mat4::perspective(packet.fovDeg, aspect, packet.nearZ, packet.farZ);
    const Mat4 viewProj = Mat4::multiply(proj, view);

    // 1. Sky backdrop + horizon fog
    const Vec3 fwd = (packet.cameraTarget - packet.cameraEye).normalized();
    Vec3 right = Vec3::cross(fwd, packet.cameraUp).normalized();
    if (right.lengthSq() < 1.0e-5f) right = {1.0f, 0.0f, 0.0f};
    const Vec3 up = Vec3::cross(right, fwd).normalized();
    const float tanHalfFov = std::tan(std::clamp(packet.fovDeg, 5.0f, 170.0f) * kDegToRad * 0.5f);

    for (int py = 0; py < h; ++py) {
        const float ndcY = 1.0f - (2.0f * (static_cast<float>(py) + 0.5f) / static_cast<float>(h));
        for (int px = 0; px < w; ++px) {
            const float ndcX = (2.0f * (static_cast<float>(px) + 0.5f) / static_cast<float>(w)) - 1.0f;
            const Vec3 rayDir = (fwd + right * (ndcX * aspect * tanHalfFov) + up * (ndcY * tanHalfFov)).normalized();
            Vec3 skyCol{};
            if (packet.showEnvBackdrop && packet.activeIbl != nullptr && packet.activeIbl->valid()) {
                const auto& mips = packet.activeIbl->prefilteredSpecularMips;
                const size_t blurMip = mips.empty()
                    ? 0u : std::min(mips.size() - 1u, static_cast<size_t>(std::round(std::clamp(packet.envBlur, 0.0f, 1.0f) * static_cast<float>(mips.size() - 1u))));
                const HdrImage& srcMap = mips.empty() ? packet.activeIbl->environment : mips[blurMip];
                skyCol = HdrEnvironmentLoader::sampleEquirectangular(srcMap, rayDir, packet.envRotationDeg) * std::max(0.0f, packet.envIntensity);
            } else {
                skyCol = evaluateSkyColor(rayDir, packet.sky);
            }
            if (packet.fog.density > 1.0e-5f) {
                const float horizonBlend = std::clamp((1.0f - std::abs(rayDir.y)) * packet.fog.density * 10.0f, 0.0f, 0.85f);
                const Vec3 fogCol{packet.fog.color.r, packet.fog.color.g, packet.fog.color.b};
                skyCol = Vec3::lerp(skyCol, fogCol, horizonBlend);
            }
            colorBuf[static_cast<size_t>(py) * static_cast<size_t>(w) + static_cast<size_t>(px)] = skyCol;
        }
    }

    // 2. Rasterize all 3D mesh objects + capped subset of instanced batches for Software fallback
    auto rasterizeOne = [&](const Scene3DRenderObject& obj) {
        if (obj.mesh == nullptr || !obj.mesh->valid || obj.mesh->vertices.empty() || obj.mesh->indices.size() < 3)
            return;
        const auto& verts = obj.mesh->vertices;
        const auto& idx = obj.mesh->indices;
        const size_t triCount = idx.size() / 3;
        for (size_t t = 0; t < triCount; ++t) {
            const uint32_t i0 = idx[t * 3 + 0];
            const uint32_t i1 = idx[t * 3 + 1];
            const uint32_t i2 = idx[t * 3 + 2];
            if (i0 >= verts.size() || i1 >= verts.size() || i2 >= verts.size()) continue;

            auto xformVert = [&](const MeshVertex& mv) noexcept -> ClipVert {
                const Vec3 wp = obj.model.transformPoint(mv.pos);
                const Vec3 wn = mulMat4Dir(obj.model, mv.normal).normalized();
                return {mulMat4Vec4(viewProj, wp, 1.0f), wp, wn, mv.uv};
            };
            clipAndRasterizeTriangle(
                w, h,
                xformVert(verts[i0]), xformVert(verts[i1]), xformVert(verts[i2]),
                packet.nearZ, packet, obj, colorBuf, depthBuf, ndcDepthBuf);
        }
    };

    for (const auto& obj : packet.objects)
        rasterizeOne(obj);
    for (const auto& batch : packet.instancedBatches) {
        const size_t swLimit = std::min<size_t>(batch.instanceModels.size(), 128u);
        for (size_t bi = 0; bi < swLimit; ++bi) {
            rasterizeOne(Scene3DRenderObject{batch.mesh, batch.instanceModels[bi], batch.material, batch.surfaceProgram, false, false});
        }
    }

    // 3. Particle splats (up to visible subset of pre-allocated ParticleState buffer)
    for (const auto& p : packet.particles) {
        if (!p.alive) continue;
        const Vec4 clip = mulMat4Vec4(viewProj, p.position, 1.0f);
        if (clip.w <= packet.nearZ) continue;
        const float invW = 1.0f / clip.w;
        const int sx = static_cast<int>((clip.x * invW * 0.5f + 0.5f) * static_cast<float>(w));
        const int sy = static_cast<int>((0.5f - clip.y * invW * 0.5f) * static_cast<float>(h));
        const float sz = (clip.z * invW) * 0.5f + 0.5f;
        if (sz < 0.0f || sz > 1.0f) continue;

        const float lifeNorm = std::clamp(1.0f - p.ageSec / std::max(0.01f, p.lifetimeSec), 0.0f, 1.0f);
        const int rad = std::clamp(static_cast<int>(1.5f + 5.0f / std::max(0.8f, clip.w)), 1, 5);
        const Vec3 pCol = Vec3::lerp({0.98f, 0.42f, 0.14f}, {0.32f, 0.88f, 1.45f}, lifeNorm);
        for (int dy = -rad; dy <= rad; ++dy) {
            const int py = sy + dy;
            if (py < 0 || py >= h) continue;
            for (int dx = -rad; dx <= rad; ++dx) {
                const int px = sx + dx;
                if (px < 0 || px >= w) continue;
                const float r2 = static_cast<float>(dx * dx + dy * dy) / static_cast<float>(rad * rad + 1);
                if (r2 > 1.0f) continue;
                const size_t pxIdx = static_cast<size_t>(py) * static_cast<size_t>(w) + static_cast<size_t>(px);
                if (sz < depthBuf[pxIdx]) {
                    const float falloff = (1.0f - r2) * lifeNorm * 0.85f;
                    colorBuf[pxIdx] = colorBuf[pxIdx] + pCol * falloff;
                }
            }
        }
    }

    // 4. Optional Light Gizmo Icons in Viewport
    if (packet.showLights) {
        const size_t lightLimit = std::min(packet.lights.size(), kMaxSceneLights);
        for (size_t i = 0; i < lightLimit; ++i) {
            const auto& l = packet.lights[i];
            if (l.kind == Light3DKind::Environment) continue;
            const Vec4 clip = mulMat4Vec4(viewProj, l.position, 1.0f);
            if (clip.w <= packet.nearZ) continue;
            const int sx = static_cast<int>((clip.x / clip.w * 0.5f + 0.5f) * static_cast<float>(w));
            const int sy = static_cast<int>((0.5f - clip.y / clip.w * 0.5f) * static_cast<float>(h));
            for (int dy = -3; dy <= 3; ++dy) {
                for (int dx = -3; dx <= 3; ++dx) {
                    if (dx * dx + dy * dy > 10) continue;
                    const int px = sx + dx, py = sy + dy;
                    if (px < 0 || px >= w || py < 0 || py >= h) continue;
                    colorBuf[static_cast<size_t>(py) * static_cast<size_t>(w) + static_cast<size_t>(px)] =
                        {l.color.r * 1.8f, l.color.g * 1.8f, l.color.b * 1.8f};
                }
            }
        }
    }

    // 5. Post-Processing: Bloom + Cel Outline
    if (packet.postProcess.bloomEnabled && packet.postProcess.bloomIntensity > 0.01f) {
        std::vector<Vec3> bright(totalPx, {0.0f, 0.0f, 0.0f});
        const float thresh = packet.postProcess.bloomThreshold;
        for (size_t i = 0; i < totalPx; ++i) {
            const float lum = 0.2126f * colorBuf[i].x + 0.7152f * colorBuf[i].y + 0.0722f * colorBuf[i].z;
            if (lum > thresh) {
                const float scale = (lum - thresh) / std::max(0.05f, lum);
                bright[i] = colorBuf[i] * scale;
            }
        }
        const float gain = packet.postProcess.bloomIntensity * 0.22f;
        for (int py = 1; py + 1 < h; ++py) {
            for (int px = 1; px + 1 < w; ++px) {
                const size_t idx = static_cast<size_t>(py) * static_cast<size_t>(w) + static_cast<size_t>(px);
                Vec3 blur = bright[idx] * 4.0f
                          + bright[idx - 1] * 2.0f + bright[idx + 1] * 2.0f
                          + bright[idx - static_cast<size_t>(w)] * 2.0f
                          + bright[idx + static_cast<size_t>(w)] * 2.0f;
                colorBuf[idx] = colorBuf[idx] + blur * gain;
            }
        }
    }

    if (packet.postProcess.celOutline) {
        for (int py = 1; py + 1 < h; ++py) {
            for (int px = 1; px + 1 < w; ++px) {
                const size_t idx = static_cast<size_t>(py) * static_cast<size_t>(w) + static_cast<size_t>(px);
                const float dzX = std::abs(ndcDepthBuf[idx + 1] - ndcDepthBuf[idx - 1]);
                const float dzY = std::abs(ndcDepthBuf[idx + static_cast<size_t>(w)] - ndcDepthBuf[idx - static_cast<size_t>(w)]);
                if (dzX + dzY > 0.014f) {
                    colorBuf[idx] = colorBuf[idx] * 0.16f;
                }
            }
        }
    }

    // 6. Color Grading (Saturation, Contrast, Warmth, Vignette), ACES-ish tone map & fast LUT ARGB write
    static const auto kSrgbLut = []() {
        std::array<uint8_t, 1025> tbl{};
        for (size_t i = 0; i <= 1024; ++i) {
            const float x = static_cast<float>(i) / 1024.0f;
            const float g = std::pow(x, 1.0f / 2.2f);
            tbl[i] = static_cast<uint8_t>(std::clamp(g * 255.0f + 0.5f, 0.0f, 255.0f));
        }
        return tbl;
    }();
    auto toByte = [&](float x) noexcept -> uint8_t {
        const size_t idx = static_cast<size_t>(std::clamp(x, 0.0f, 1.0f) * 1024.0f + 0.5f);
        return kSrgbLut[std::min<size_t>(idx, 1024u)];
    };

    juce::Image::BitmapData bmp(targetImage, juce::Image::BitmapData::writeOnly);
    const float sat = std::clamp(packet.postProcess.saturation, 0.0f, 2.5f);
    const float con = std::clamp(packet.postProcess.contrast, 0.2f, 2.5f);
    const float warm = std::clamp(packet.postProcess.warmth, -1.0f, 1.0f);
    const float vig = std::clamp(packet.postProcess.vignette, 0.0f, 1.0f);
    const float invW = 2.0f / static_cast<float>(std::max(1, w));
    const float invH = 2.0f / static_cast<float>(std::max(1, h));
    const bool directArgb = (bmp.pixelFormat == juce::Image::ARGB && bmp.pixelStride == static_cast<int>(sizeof(juce::PixelARGB)));

    for (int py = 0; py < h; ++py) {
        const float vNorm = static_cast<float>(py) * invH - 1.0f;
        const size_t rowBase = static_cast<size_t>(py) * static_cast<size_t>(w);
        auto* argbRow = directArgb ? reinterpret_cast<juce::PixelARGB*>(bmp.getLinePointer(py)) : nullptr;
        for (int px = 0; px < w; ++px) {
            const float uNorm = static_cast<float>(px) * invW - 1.0f;
            Vec3 c = colorBuf[rowBase + static_cast<size_t>(px)];

            // Reinhard + fast sRGB LUT curve
            c.x = c.x / (1.0f + c.x);
            c.y = c.y / (1.0f + c.y);
            c.z = c.z / (1.0f + c.z);

            const float lum = 0.2126f * c.x + 0.7152f * c.y + 0.0722f * c.z;
            c.x = lum + (c.x - lum) * sat;
            c.y = lum + (c.y - lum) * sat;
            c.z = lum + (c.z - lum) * sat;

            c.x = (c.x - 0.5f) * con + 0.5f + warm * 0.06f;
            c.y = (c.y - 0.5f) * con + 0.5f;
            c.z = (c.z - 0.5f) * con + 0.5f - warm * 0.06f;

            const float dist2 = std::min(1.5f, uNorm * uNorm + vNorm * vNorm);
            const float vFactor = std::clamp(1.0f - vig * dist2 * 0.45f, 0.15f, 1.0f);
            c = c * vFactor;

            const uint8_t rb = toByte(c.x);
            const uint8_t gb = toByte(c.y);
            const uint8_t bb = toByte(c.z);
            if (argbRow != nullptr)
                argbRow[px].setARGB(255, rb, gb, bb);
            else
                bmp.setPixelColour(px, py, juce::Colour::fromRGBA(rb, gb, bb, 255));
        }
    }
}

bool SceneSoftwareRasterizer::pickMeshRay(
    const Ray3& ray,
    const MeshData& mesh,
    const Mat4& model,
    float& outDist) noexcept
{
    if (!mesh.valid || mesh.vertices.empty() || mesh.indices.size() < 3) return false;
    const Vec3 dir = ray.dir.normalized();
    float bestT = std::numeric_limits<float>::max();
    bool hit = false;

    const size_t triCount = mesh.indices.size() / 3;
    for (size_t t = 0; t < triCount; ++t) {
        const uint32_t i0 = mesh.indices[t * 3 + 0];
        const uint32_t i1 = mesh.indices[t * 3 + 1];
        const uint32_t i2 = mesh.indices[t * 3 + 2];
        if (i0 >= mesh.vertices.size() || i1 >= mesh.vertices.size() || i2 >= mesh.vertices.size()) continue;

        const Vec3 v0 = model.transformPoint(mesh.vertices[i0].pos);
        const Vec3 v1 = model.transformPoint(mesh.vertices[i1].pos);
        const Vec3 v2 = model.transformPoint(mesh.vertices[i2].pos);

        const Vec3 e1 = v1 - v0;
        const Vec3 e2 = v2 - v0;
        const Vec3 pvec = Vec3::cross(dir, e2);
        const float det = Vec3::dot(e1, pvec);
        if (std::abs(det) < 1.0e-7f) continue;

        const float invDet = 1.0f / det;
        const Vec3 tvec = ray.origin - v0;
        const float u = Vec3::dot(tvec, pvec) * invDet;
        if (u < 0.0f || u > 1.0f) continue;

        const Vec3 qvec = Vec3::cross(tvec, e1);
        const float v = Vec3::dot(dir, qvec) * invDet;
        if (v < 0.0f || u + v > 1.0f) continue;

        const float dist = Vec3::dot(e2, qvec) * invDet;
        if (dist > 1.0e-4f && dist < bestT) {
            bestT = dist;
            hit = true;
        }
    }
    if (hit) outDist = bestT;
    return hit;
}

} // namespace plugit::runtime
