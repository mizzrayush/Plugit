#include "plugit/core/scene/MeshGeometry.h"
#include <algorithm>
#include <cmath>

namespace plugit::core::scene {

void MeshData::computeBounds() noexcept
{
    if (vertices.empty()) {
        bounds = Aabb3{};
        return;
    }
    bounds.minPt = bounds.maxPt = vertices[0].pos;
    for (const auto& v : vertices) {
        bounds.minPt.x = std::min(bounds.minPt.x, v.pos.x);
        bounds.minPt.y = std::min(bounds.minPt.y, v.pos.y);
        bounds.minPt.z = std::min(bounds.minPt.z, v.pos.z);
        bounds.maxPt.x = std::max(bounds.maxPt.x, v.pos.x);
        bounds.maxPt.y = std::max(bounds.maxPt.y, v.pos.y);
        bounds.maxPt.z = std::max(bounds.maxPt.z, v.pos.z);
    }
}

void MeshData::computeSmoothNormals() noexcept
{
    for (auto& v : vertices)
        v.normal = {0.0f, 0.0f, 0.0f};
    for (size_t i = 0; i + 2 < indices.size(); i += 3) {
        const uint32_t i0 = indices[i], i1 = indices[i + 1], i2 = indices[i + 2];
        if (i0 >= vertices.size() || i1 >= vertices.size() || i2 >= vertices.size()) continue;
        const Vec3 e1 = vertices[i1].pos - vertices[i0].pos;
        const Vec3 e2 = vertices[i2].pos - vertices[i0].pos;
        const Vec3 fn = Vec3::cross(e1, e2);
        vertices[i0].normal = vertices[i0].normal + fn;
        vertices[i1].normal = vertices[i1].normal + fn;
        vertices[i2].normal = vertices[i2].normal + fn;
    }
    for (auto& v : vertices) {
        v.normal = (v.normal.lengthSq() > 1.0e-10f) ? v.normal.normalized() : Vec3{0.0f, 1.0f, 0.0f};
    }
}

float SdfPrimitive::signedDistance(Vec3 p) const noexcept
{
    const Vec3 q = p - center;
    switch (shape) {
    case Shape3DKind::Box: {
        const Vec3 d{std::abs(q.x) - extents.x, std::abs(q.y) - extents.y, std::abs(q.z) - extents.z};
        const Vec3 m{std::max(d.x, 0.0f), std::max(d.y, 0.0f), std::max(d.z, 0.0f)};
        return m.length() + std::min(std::max(d.x, std::max(d.y, d.z)), 0.0f);
    }
    case Shape3DKind::Cylinder: {
        const float dx = std::hypot(q.x, q.z) - radius;
        const float dy = std::abs(q.y) - extents.y;
        return std::min(std::max(dx, dy), 0.0f) + Vec2{std::max(dx, 0.0f), std::max(dy, 0.0f)}.length();
    }
    case Shape3DKind::Torus: {
        const float qx = std::hypot(q.x, q.z) - radius;
        return std::hypot(qx, q.y) - std::max(0.1f, radius * 0.35f);
    }
    case Shape3DKind::Plane:
        return q.y;
    default:
        return q.length() - radius;
    }
}

void ParticleSystemSim::prepare(uint32_t maxParticles)
{
    const size_t cap = std::clamp<size_t>(maxParticles, 16u, kMaxSceneParticles);
    particles_.assign(cap, ParticleState{});
    emitCarry_ = 0.0f;
    cursor_ = 0;
    aliveCount_ = 0;
}

void ParticleSystemSim::burst(uint32_t count, const ParticleEmitterDesc& desc)
{
    if (particles_.empty()) prepare(desc.maxParticles);
    auto nextRand = [&]() noexcept -> float {
        rngState_ = rngState_ * 1664525u + 1013904223u;
        return static_cast<float>(rngState_ & 0xffffu) / 65535.0f;
    };

    for (uint32_t i = 0; i < count; ++i) {
        auto& pt = particles_[cursor_];
        cursor_ = (cursor_ + 1u) % particles_.size();
        const float rx = (nextRand() - 0.5f) * 2.0f;
        const float ry = nextRand();
        const float rz = (nextRand() - 0.5f) * 2.0f;
        pt.position = {rx * 0.2f, 0.0f, rz * 0.2f};
        pt.velocity = desc.initialVel + Vec3{rx * 1.4f, ry * 0.9f, rz * 1.4f};
        pt.ageSec = 0.0f;
        pt.lifetimeSec = std::max(0.05f, desc.lifetimeSec);
        if (!pt.alive) {
            pt.alive = true;
            ++aliveCount_;
        }
    }
}

void ParticleSystemSim::step(float dtSec, const ParticleEmitterDesc& desc)
{
    if (particles_.empty()) prepare(desc.maxParticles);
    const float dt = std::clamp(dtSec, 0.0f, 0.1f);
    if (desc.emitRatePerSec > 0.0f) {
        emitCarry_ += desc.emitRatePerSec * dt;
        const uint32_t spawnN = static_cast<uint32_t>(std::floor(emitCarry_));
        if (spawnN > 0) {
            emitCarry_ -= static_cast<float>(spawnN);
            burst(std::min<uint32_t>(spawnN, static_cast<uint32_t>(particles_.size())), desc);
        }
    }

    size_t alive = 0;
    const float dragMul = std::max(0.0f, 1.0f - desc.drag * dt);
    for (auto& pt : particles_) {
        if (!pt.alive) continue;
        pt.ageSec += dt;
        if (pt.ageSec >= pt.lifetimeSec) {
            pt.alive = false;
            continue;
        }
        const float curlX = std::sin(pt.position.y * 3.1f + pt.ageSec * 2.0f) * desc.curlTurbulence;
        const float curlZ = std::cos(pt.position.x * 3.1f - pt.ageSec * 2.0f) * desc.curlTurbulence;
        pt.velocity.x = (pt.velocity.x + curlX * dt) * dragMul;
        pt.velocity.y = (pt.velocity.y + desc.gravityY * dt) * dragMul;
        pt.velocity.z = (pt.velocity.z + curlZ * dt) * dragMul;
        pt.position = pt.position + pt.velocity * dt;
        ++alive;
    }
    aliveCount_ = alive;
}

MeshData MeshGenerator::createParametric(Shape3DKind kind, float radius, uint32_t segs)
{
    MeshData mesh;
    const uint32_t s = std::clamp(segs, 6u, 64u);
    const float r = std::max(0.02f, radius);

    auto addTri = [&](uint32_t a, uint32_t b, uint32_t c) {
        mesh.indices.push_back(a);
        mesh.indices.push_back(b);
        mesh.indices.push_back(c);
    };

    if (kind == Shape3DKind::Box) {
        const float h = r;
        const std::array<Vec3, 6> nrm{{
            {0, 0, 1}, {0, 0, -1}, {1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}
        }};
        const std::array<std::array<Vec3, 4>, 6> faces{{
            {{{ -h,-h, h }, { h,-h, h }, { h, h, h }, { -h, h, h }}},
            {{{  h,-h,-h }, {-h,-h,-h }, {-h, h,-h }, {  h, h,-h }}},
            {{{  h,-h, h }, { h,-h,-h }, { h, h,-h }, {  h, h, h }}},
            {{{ -h,-h,-h }, {-h,-h, h }, {-h, h, h }, { -h, h,-h }}},
            {{{ -h, h, h }, { h, h, h }, { h, h,-h }, { -h, h,-h }}},
            {{{ -h,-h,-h }, { h,-h,-h }, { h,-h, h }, { -h,-h, h }}}
        }};
        for (size_t f = 0; f < 6; ++f) {
            const uint32_t base = static_cast<uint32_t>(mesh.vertices.size());
            mesh.vertices.push_back({faces[f][0], nrm[f], {0, 0}});
            mesh.vertices.push_back({faces[f][1], nrm[f], {1, 0}});
            mesh.vertices.push_back({faces[f][2], nrm[f], {1, 1}});
            mesh.vertices.push_back({faces[f][3], nrm[f], {0, 1}});
            addTri(base, base + 1, base + 2);
            addTri(base, base + 2, base + 3);
        }
    } else if (kind == Shape3DKind::Sphere) {
        const uint32_t rings = std::max(6u, s / 2u);
        for (uint32_t y = 0; y <= rings; ++y) {
            const float v = static_cast<float>(y) / static_cast<float>(rings);
            const float phi = v * kPiF;
            for (uint32_t x = 0; x <= s; ++x) {
                const float u = static_cast<float>(x) / static_cast<float>(s);
                const float th = u * kTauF;
                const Vec3 n{std::sin(phi) * std::cos(th), std::cos(phi), std::sin(phi) * std::sin(th)};
                mesh.vertices.push_back({n * r, n, {u, v}});
            }
        }
        const uint32_t stride = s + 1u;
        for (uint32_t y = 0; y < rings; ++y) {
            for (uint32_t x = 0; x < s; ++x) {
                const uint32_t i0 = y * stride + x;
                addTri(i0, i0 + stride, i0 + stride + 1);
                addTri(i0, i0 + stride + 1, i0 + 1);
            }
        }
    } else if (kind == Shape3DKind::Cylinder || kind == Shape3DKind::Cone) {
        const float hh = r;
        const bool isCone = (kind == Shape3DKind::Cone);
        const uint32_t topIdx = static_cast<uint32_t>(mesh.vertices.size());
        mesh.vertices.push_back({{0, hh, 0}, {0, 1, 0}, {0.5f, 1.0f}});
        const uint32_t botIdx = static_cast<uint32_t>(mesh.vertices.size());
        mesh.vertices.push_back({{0, -hh, 0}, {0, -1, 0}, {0.5f, 0.0f}});
        const uint32_t ringStart = static_cast<uint32_t>(mesh.vertices.size());
        for (uint32_t i = 0; i <= s; ++i) {
            const float u = static_cast<float>(i) / static_cast<float>(s);
            const float a = u * kTauF;
            const Vec3 rad{std::cos(a), 0.0f, std::sin(a)};
            mesh.vertices.push_back({{rad.x * (isCone ? 0.001f : r), hh, rad.z * (isCone ? 0.001f : r)}, rad, {u, 1.0f}});
            mesh.vertices.push_back({{rad.x * r, -hh, rad.z * r}, rad, {u, 0.0f}});
        }
        for (uint32_t i = 0; i < s; ++i) {
            const uint32_t b = ringStart + i * 2u;
            addTri(topIdx, b, b + 2u);
            addTri(b, b + 1u, b + 3u);
            addTri(b, b + 3u, b + 2u);
            addTri(botIdx, b + 3u, b + 1u);
        }
        mesh.computeSmoothNormals();
    } else if (kind == Shape3DKind::Torus) {
        const float rTube = r * 0.35f;
        const uint32_t ringN = std::max(8u, s / 2u);
        for (uint32_t j = 0; j <= s; ++j) {
            const float u = static_cast<float>(j) / static_cast<float>(s);
            const float th = u * kTauF;
            const Vec3 c{std::cos(th) * r, 0.0f, std::sin(th) * r};
            for (uint32_t i = 0; i <= ringN; ++i) {
                const float v = static_cast<float>(i) / static_cast<float>(ringN);
                const float ph = v * kTauF;
                const Vec3 off{
                    std::cos(ph) * rTube * std::cos(th),
                    std::sin(ph) * rTube,
                    std::cos(ph) * rTube * std::sin(th)
                };
                mesh.vertices.push_back({c + off, off.normalized(), {u, v}});
            }
        }
        const uint32_t stride = ringN + 1u;
        for (uint32_t j = 0; j < s; ++j) {
            for (uint32_t i = 0; i < ringN; ++i) {
                const uint32_t k0 = j * stride + i;
                addTri(k0, k0 + stride, k0 + stride + 1);
                addTri(k0, k0 + stride + 1, k0 + 1);
            }
        }
    } else {
        // Plane or Mirror quad facing +Y (Plane) or +Z (Mirror)
        const bool mirror = (kind == Shape3DKind::Mirror);
        const Vec3 nrm = mirror ? Vec3{0, 0, 1} : Vec3{0, 1, 0};
        if (mirror) {
            mesh.vertices.push_back({{-r, -r, 0}, nrm, {0, 0}});
            mesh.vertices.push_back({{ r, -r, 0}, nrm, {1, 0}});
            mesh.vertices.push_back({{ r,  r, 0}, nrm, {1, 1}});
            mesh.vertices.push_back({{-r,  r, 0}, nrm, {0, 1}});
        } else {
            mesh.vertices.push_back({{-r, 0,  r}, nrm, {0, 0}});
            mesh.vertices.push_back({{ r, 0,  r}, nrm, {1, 0}});
            mesh.vertices.push_back({{ r, 0, -r}, nrm, {1, 1}});
            mesh.vertices.push_back({{-r, 0, -r}, nrm, {0, 1}});
        }
        addTri(0, 1, 2);
        addTri(0, 2, 3);
    }

    mesh.computeBounds();
    mesh.valid = !mesh.vertices.empty() && !mesh.indices.empty();
    return mesh;
}

MeshData MeshGenerator::skinMeshToPose(const MeshData& src, uint32_t clipIndex, float timeSec)
{
    MeshData dst = src;
    if (src.bones.empty()) return dst;

    std::vector<Mat4> localMats(src.bones.size(), Mat4::identity());
    for (size_t bi = 0; bi < src.bones.size(); ++bi)
        localMats[bi] = src.bones[bi].bindLocal.toMatrix();

    if (clipIndex < src.clips.size()) {
        const auto& clip = src.clips[clipIndex];
        const float wrapT = (clip.durationSec > 1.0e-4f) ? std::fmod(std::max(0.0f, timeSec), clip.durationSec) : 0.0f;
        for (const auto& ch : clip.channels) {
            if (ch.boneIndex >= src.bones.size() || ch.keys.empty()) continue;
            BoneKeyframe k0 = ch.keys.front(), k1 = ch.keys.back();
            float alpha = 0.0f;
            for (size_t k = 0; k + 1 < ch.keys.size(); ++k) {
                if (wrapT >= ch.keys[k].timeSec && wrapT <= ch.keys[k + 1].timeSec) {
                    k0 = ch.keys[k];
                    k1 = ch.keys[k + 1];
                    const float span = std::max(1.0e-5f, k1.timeSec - k0.timeSec);
                    alpha = (wrapT - k0.timeSec) / span;
                    break;
                }
            }
            const Vec3 pos = Vec3::lerp(k0.translation, k1.translation, alpha);
            const Vec3 rot = Vec3::lerp(k0.rotationDeg, k1.rotationDeg, alpha);
            const Vec3 scl = Vec3::lerp(k0.scale, k1.scale, alpha);
            localMats[ch.boneIndex] = Mat4::fromTrs(pos, rot, scl);
        }
    }

    std::vector<Mat4> worldMats(src.bones.size(), Mat4::identity());
    std::vector<uint8_t> boneState(src.bones.size(), 0);
    auto evalBoneWorld = [&](auto& self, size_t bi) -> Mat4 {
        if (boneState[bi] == 2) return worldMats[bi];
        if (boneState[bi] == 1) return localMats[bi];
        boneState[bi] = 1;
        const int32_t p = src.bones[bi].parentIndex;
        worldMats[bi] = (p >= 0 && static_cast<size_t>(p) < src.bones.size() && static_cast<size_t>(p) != bi)
            ? Mat4::multiply(self(self, static_cast<size_t>(p)), localMats[bi])
            : localMats[bi];
        boneState[bi] = 2;
        return worldMats[bi];
    };

    std::vector<Mat4> skinMats(src.bones.size(), Mat4::identity());
    for (size_t bi = 0; bi < src.bones.size(); ++bi) {
        skinMats[bi] = Mat4::multiply(evalBoneWorld(evalBoneWorld, bi), src.bones[bi].inverseBindMatrix);
    }

    for (auto& v : dst.vertices) {
        Vec3 p{0, 0, 0};
        float wSum = 0.0f;
        for (size_t k = 0; k < 4; ++k) {
            const float w = v.boneWeights[k];
            const uint16_t bi = v.boneIndices[k];
            if (w > 1.0e-5f && bi < skinMats.size()) {
                p = p + skinMats[bi].transformPoint(v.pos) * w;
                wSum += w;
            }
        }
        if (wSum > 1.0e-5f)
            v.pos = p * (1.0f / wSum);
    }
    dst.computeBounds();
    dst.computeSmoothNormals();
    return dst;
}

std::vector<Mat4> MeshGenerator::generateCloneTransforms(
    const CloneArrayDesc& desc,
    std::span<const float> spectrumBins)
{
    const uint32_t n = std::clamp(desc.count, 1u, static_cast<uint32_t>(kMaxSceneClones));
    std::vector<Mat4> out;
    out.reserve(n);
    const uint32_t side = static_cast<uint32_t>(std::max(1.0f, std::ceil(std::sqrt(static_cast<float>(n)))));
    uint32_t rng = 0x13579bdfu;

    for (uint32_t i = 0; i < n; ++i) {
        const float frac = static_cast<float>(i) / static_cast<float>(std::max(1u, n - 1u));
        Vec3 pos{0, 0, 0}, rot{0, desc.twistDeg * frac, 0}, scl{1, 1, 1};

        switch (desc.pattern) {
        case ClonePattern::Line:
            pos = {(frac - 0.5f) * desc.spacing.x * static_cast<float>(n), 0.0f, 0.0f};
            break;
        case ClonePattern::Grid: {
            const uint32_t gx = i % side, gz = i / side;
            const float half = (static_cast<float>(side) - 1.0f) * 0.5f;
            pos = {(static_cast<float>(gx) - half) * desc.spacing.x, 0.0f, (static_cast<float>(gz) - half) * desc.spacing.z};
            break;
        }
        case ClonePattern::Circle: {
            const float a = (static_cast<float>(i) / static_cast<float>(n)) * kTauF;
            pos = {std::cos(a) * desc.radius, 0.0f, std::sin(a) * desc.radius};
            rot.y += a / kDegToRad;
            break;
        }
        case ClonePattern::Spiral: {
            const float a = frac * kTauF * 3.0f;
            const float r = (0.2f + 0.8f * frac) * desc.radius;
            pos = {std::cos(a) * r, (frac - 0.5f) * desc.spacing.y * 4.0f, std::sin(a) * r};
            break;
        }
        case ClonePattern::Sphere: {
            const float y = 1.0f - 2.0f * (static_cast<float>(i) + 0.5f) / static_cast<float>(n);
            const float rr = std::sqrt(std::max(0.0f, 1.0f - y * y));
            const float phi = static_cast<float>(i) * 2.39996323f;
            pos = {std::cos(phi) * rr * desc.radius, y * desc.radius, std::sin(phi) * rr * desc.radius};
            break;
        }
        case ClonePattern::Random: {
            auto r01 = [&]() noexcept {
                rng = rng * 1664525u + 1013904223u;
                return static_cast<float>(rng & 0xffffu) / 65535.0f - 0.5f;
            };
            pos = {r01() * desc.radius * 2.0f, r01() * desc.radius, r01() * desc.radius * 2.0f};
            break;
        }
        }

        if (desc.bindAudioSpectrum && !spectrumBins.empty()) {
            const size_t bin = (static_cast<size_t>(i) * spectrumBins.size()) / n;
            const float amp = std::clamp(spectrumBins[std::min(bin, spectrumBins.size() - 1)], 0.0f, 1.0f);
            scl.y = 1.0f + amp * desc.spectrumScaleAmount * 4.0f;
        }
        out.push_back(Mat4::fromTrs(pos, rot, scl));
    }
    return out;
}

MeshData MeshGenerator::createCatenaryTube(
    Vec3 start,
    Vec3 end,
    float sag,
    float radius,
    float forwardBowZ,
    uint32_t lengthSegs,
    uint32_t radialSegs)
{
    MeshData mesh;
    const uint32_t lSegs = std::clamp(lengthSegs, 4u, 64u);
    const uint32_t rSegs = std::clamp(radialSegs, 4u, 24u);
    const float rad = std::max(0.004f, radius);

    auto evalCurve = [&](float t) noexcept -> Vec3 {
        const float arc = 4.0f * t * (1.0f - t);
        return {
            start.x * (1.0f - t) + end.x * t,
            start.y * (1.0f - t) + end.y * t - sag * arc,
            start.z * (1.0f - t) + end.z * t + forwardBowZ * arc
        };
    };

    std::vector<Vec3> pts(lSegs + 1u);
    for (uint32_t i = 0; i <= lSegs; ++i)
        pts[i] = evalCurve(static_cast<float>(i) / static_cast<float>(lSegs));

    Vec3 prevT{0.0f, 1.0f, 0.0f};
    Vec3 normal{1.0f, 0.0f, 0.0f};
    for (uint32_t i = 0; i <= lSegs; ++i) {
        const Vec3 tDir = (i == 0)
            ? (pts[1] - pts[0])
            : ((i == lSegs) ? (pts[lSegs] - pts[lSegs - 1u]) : (pts[i + 1u] - pts[i - 1u]));
        Vec3 tang = (tDir.lengthSq() > 1.0e-10f) ? tDir.normalized() : Vec3{1.0f, 0.0f, 0.0f};

        if (i == 0) {
            const Vec3 ref = (std::abs(tang.z) < 0.9f) ? Vec3{0.0f, 0.0f, 1.0f} : Vec3{0.0f, 1.0f, 0.0f};
            normal = Vec3::cross(tang, ref).normalized();
        } else {
            // Parallel transport frame to prevent twisting on vertical cables
            const Vec3 axis = Vec3::cross(prevT, tang);
            const float sinA = axis.length();
            if (sinA > 1.0e-5f) {
                const float cosA = std::clamp(Vec3::dot(prevT, tang), -1.0f, 1.0f);
                const Vec3 k = axis * (1.0f / sinA);
                normal = normal * cosA + Vec3::cross(k, normal) * sinA + k * (Vec3::dot(k, normal) * (1.0f - cosA));
            }
            normal = (normal - tang * Vec3::dot(normal, tang));
            normal = (normal.lengthSq() > 1.0e-10f) ? normal.normalized() : Vec3{1.0f, 0.0f, 0.0f};
        }
        prevT = tang;
        const Vec3 binorm = Vec3::cross(tang, normal).normalized();
        const float v = static_cast<float>(i) / static_cast<float>(lSegs);

        for (uint32_t j = 0; j < rSegs; ++j) {
            const float ang = (static_cast<float>(j) / static_cast<float>(rSegs)) * kTauF;
            const Vec3 nrm = (normal * std::cos(ang) + binorm * std::sin(ang)).normalized();
            MeshVertex mv;
            mv.pos = pts[i] + nrm * rad;
            mv.normal = nrm;
            mv.uv = {static_cast<float>(j) / static_cast<float>(rSegs), v};
            mesh.vertices.push_back(mv);
        }
    }

    for (uint32_t i = 0; i < lSegs; ++i) {
        for (uint32_t j = 0; j < rSegs; ++j) {
            const uint32_t jn = (j + 1u) % rSegs;
            const uint32_t a = i * rSegs + j;
            const uint32_t b = i * rSegs + jn;
            const uint32_t c = (i + 1u) * rSegs + jn;
            const uint32_t d = (i + 1u) * rSegs + j;
            mesh.indices.push_back(a);
            mesh.indices.push_back(b);
            mesh.indices.push_back(c);
            mesh.indices.push_back(a);
            mesh.indices.push_back(c);
            mesh.indices.push_back(d);
        }
    }

    // Watertight end caps
    auto addCap = [&](uint32_t ringStart, Vec3 center, Vec3 capNormal, bool flipWinding) {
        const uint32_t cIdx = static_cast<uint32_t>(mesh.vertices.size());
        MeshVertex cv;
        cv.pos = center;
        cv.normal = capNormal;
        cv.uv = {0.5f, 0.5f};
        mesh.vertices.push_back(cv);
        for (uint32_t j = 0; j < rSegs; ++j) {
            const uint32_t a = ringStart + j;
            const uint32_t b = ringStart + ((j + 1u) % rSegs);
            if (flipWinding) {
                mesh.indices.push_back(cIdx);
                mesh.indices.push_back(b);
                mesh.indices.push_back(a);
            } else {
                mesh.indices.push_back(cIdx);
                mesh.indices.push_back(a);
                mesh.indices.push_back(b);
            }
        }
    };
    const Vec3 tStart = (pts[1] - pts[0]).lengthSq() > 1.0e-10f ? (pts[1] - pts[0]).normalized() : Vec3{0.0f, 0.0f, 1.0f};
    const Vec3 tEnd = (pts[lSegs] - pts[lSegs - 1u]).lengthSq() > 1.0e-10f ? (pts[lSegs] - pts[lSegs - 1u]).normalized() : Vec3{0.0f, 0.0f, -1.0f};
    addCap(0u, pts[0], tStart * -1.0f, true);
    addCap(lSegs * rSegs, pts[lSegs], tEnd, false);

    mesh.computeBounds();
    mesh.valid = true;
    return mesh;
}

namespace {
void appendCylinderZ(MeshData& mesh, float radius, float z0, float z1, uint32_t segs)
{
    const uint32_t rSegs = std::max(3u, segs);
    const uint32_t baseSide = static_cast<uint32_t>(mesh.vertices.size());
    for (uint32_t j = 0; j < rSegs; ++j) {
        const float a = (static_cast<float>(j) / static_cast<float>(rSegs)) * kTauF;
        const float ca = std::cos(a), sa = std::sin(a);
        const Vec3 nrm{ca, sa, 0.0f};
        mesh.vertices.push_back({{ca * radius, sa * radius, z0}, nrm, {static_cast<float>(j) / rSegs, 0.0f}});
        mesh.vertices.push_back({{ca * radius, sa * radius, z1}, nrm, {static_cast<float>(j) / rSegs, 1.0f}});
    }
    for (uint32_t j = 0; j < rSegs; ++j) {
        const uint32_t jn = (j + 1u) % rSegs;
        const uint32_t a = baseSide + j * 2u;
        const uint32_t b = baseSide + j * 2u + 1u;
        const uint32_t c = baseSide + jn * 2u + 1u;
        const uint32_t d = baseSide + jn * 2u;
        mesh.indices.push_back(a); mesh.indices.push_back(d); mesh.indices.push_back(c);
        mesh.indices.push_back(a); mesh.indices.push_back(c); mesh.indices.push_back(b);
    }

    auto addDisc = [&](float z, float nz) {
        const uint32_t cIdx = static_cast<uint32_t>(mesh.vertices.size());
        mesh.vertices.push_back({{0.0f, 0.0f, z}, {0.0f, 0.0f, nz}, {0.5f, 0.5f}});
        const uint32_t ring = static_cast<uint32_t>(mesh.vertices.size());
        for (uint32_t j = 0; j < rSegs; ++j) {
            const float a = (static_cast<float>(j) / static_cast<float>(rSegs)) * kTauF;
            const float ca = std::cos(a), sa = std::sin(a);
            mesh.vertices.push_back({{ca * radius, sa * radius, z}, {0.0f, 0.0f, nz}, {0.5f + 0.5f * ca, 0.5f + 0.5f * sa}});
        }
        for (uint32_t j = 0; j < rSegs; ++j) {
            const uint32_t v0 = ring + j;
            const uint32_t v1 = ring + ((j + 1u) % rSegs);
            if (nz > 0.0f) {
                mesh.indices.push_back(cIdx); mesh.indices.push_back(v0); mesh.indices.push_back(v1);
            } else {
                mesh.indices.push_back(cIdx); mesh.indices.push_back(v1); mesh.indices.push_back(v0);
            }
        }
    };
    addDisc(z0, -1.0f);
    addDisc(z1, 1.0f);
}

void appendBox(MeshData& mesh, Vec3 minP, Vec3 maxP)
{
    const Vec3 p[8] = {
        {minP.x, minP.y, minP.z}, {maxP.x, minP.y, minP.z}, {maxP.x, maxP.y, minP.z}, {minP.x, maxP.y, minP.z},
        {minP.x, minP.y, maxP.z}, {maxP.x, minP.y, maxP.z}, {maxP.x, maxP.y, maxP.z}, {minP.x, maxP.y, maxP.z}
    };
    const int faces[6][4] = {
        {4, 5, 6, 7}, {1, 0, 3, 2}, {3, 7, 6, 2}, {0, 1, 5, 4}, {5, 1, 2, 6}, {0, 4, 7, 3}
    };
    const Vec3 norms[6] = {
        {0, 0, 1}, {0, 0, -1}, {0, 1, 0}, {0, -1, 0}, {1, 0, 0}, {-1, 0, 0}
    };
    for (int f = 0; f < 6; ++f) {
        const uint32_t base = static_cast<uint32_t>(mesh.vertices.size());
        mesh.vertices.push_back({p[faces[f][0]], norms[f], {0, 0}});
        mesh.vertices.push_back({p[faces[f][1]], norms[f], {1, 0}});
        mesh.vertices.push_back({p[faces[f][2]], norms[f], {1, 1}});
        mesh.vertices.push_back({p[faces[f][3]], norms[f], {0, 1}});
        mesh.indices.push_back(base + 0); mesh.indices.push_back(base + 1); mesh.indices.push_back(base + 2);
        mesh.indices.push_back(base + 0); mesh.indices.push_back(base + 2); mesh.indices.push_back(base + 3);
    }
}
} // namespace

MeshData MeshGenerator::createKnobPointerMesh(float radius, float height)
{
    MeshData mesh;
    const float r = std::max(0.05f, radius);
    const float h = std::max(0.05f, height);
    // Skirt base + main knurled barrel along +Z faceplate normal
    appendCylinderZ(mesh, r * 1.12f, 0.0f, h * 0.25f, 20u);
    appendCylinderZ(mesh, r, h * 0.25f, h, 20u);
    // Raised indicator pointer bar along +Y (rotates visibly around Z)
    const float barHalfW = r * 0.14f;
    appendBox(mesh, {-barHalfW, r * 0.12f, h * 0.90f}, {barHalfW, r * 1.04f, h * 1.22f});
    mesh.computeBounds();
    mesh.valid = true;
    return mesh;
}

MeshData MeshGenerator::createPatchJackMesh(float radius, float depth)
{
    MeshData mesh;
    const float r = std::max(0.04f, radius);
    const float d = std::max(0.04f, depth);
    // Hexagonal Eurorack nut base + round barrel socket along +Z
    appendCylinderZ(mesh, r * 1.18f, 0.0f, d * 0.55f, 6u);
    appendCylinderZ(mesh, r * 0.72f, d * 0.55f, d, 14u);
    mesh.computeBounds();
    mesh.valid = true;
    return mesh;
}

} // namespace plugit::core::scene
