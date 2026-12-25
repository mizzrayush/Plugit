#include "plugit/core/scene/MeshGeometry.h"
#include "plugit/core/scene/SurfaceShaderCompiler.h"
#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace plugit::core::scene {

namespace {

inline uint64_t packEdgeKey(uint32_t a, uint32_t b) noexcept
{
    if (a > b) std::swap(a, b);
    return (static_cast<uint64_t>(a) << 32u) | static_cast<uint64_t>(b);
}

inline float sminPoly(float a, float b, float k) noexcept
{
    const float kk = std::max(1.0e-4f, k);
    const float h = std::clamp(0.5f + 0.5f * (b - a) / kk, 0.0f, 1.0f);
    return b * (1.0f - h) + a * h - kk * h * (1.0f - h);
}

inline float evalSdfCombo(const SdfPrimitive& a, const SdfPrimitive& b, SdfJoinOp op, float smoothK, Vec3 p) noexcept
{
    const float da = a.signedDistance(p);
    const float db = b.signedDistance(p);
    switch (op) {
    case SdfJoinOp::Merge:       return std::min(da, db);
    case SdfJoinOp::BlendSmooth: return sminPoly(da, db, smoothK);
    case SdfJoinOp::Intersect:   return std::max(da, db);
    case SdfJoinOp::Cut:         return std::max(da, -db);
    }
    return da;
}

} // namespace

MeshData MeshGenerator::subdivideCatmullClark(const MeshData& src, uint32_t levels)
{
    MeshData current = src;
    const uint32_t safeLevels = std::min(levels, 5u);
    if (safeLevels == 0 || !current.valid) return current;

    for (uint32_t lvl = 0; lvl < safeLevels; ++lvl) {
        if (current.indices.size() > 65536) break;
        MeshData next;
        next.bones = current.bones;
        next.clips = current.clips;
        next.defaultMaterial = current.defaultMaterial;

        const size_t nVerts = current.vertices.size();
        const size_t nTris = current.indices.size() / 3u;
        next.vertices.resize(nVerts);
        for (size_t i = 0; i < nVerts; ++i)
            next.vertices[i] = current.vertices[i];

        std::unordered_map<uint64_t, uint32_t> edgeMidVert;
        std::vector<Vec3> faceCentroids(nTris);
        std::vector<Vec3> avgAccum(nVerts);
        std::vector<uint32_t> valence(nVerts, 0);

        for (size_t t = 0; t < nTris; ++t) {
            const uint32_t i0 = current.indices[t * 3 + 0];
            const uint32_t i1 = current.indices[t * 3 + 1];
            const uint32_t i2 = current.indices[t * 3 + 2];
            faceCentroids[t] = (current.vertices[i0].pos + current.vertices[i1].pos + current.vertices[i2].pos) * (1.0f / 3.0f);
            avgAccum[i0] = avgAccum[i0] + faceCentroids[t]; valence[i0]++;
            avgAccum[i1] = avgAccum[i1] + faceCentroids[t]; valence[i1]++;
            avgAccum[i2] = avgAccum[i2] + faceCentroids[t]; valence[i2]++;
        }

        // Relax existing control vertices slightly toward incident face averages (Loop/Catmull smoothing)
        for (size_t i = 0; i < nVerts; ++i) {
            if (valence[i] > 0) {
                const Vec3 fAvg = avgAccum[i] * (1.0f / static_cast<float>(valence[i]));
                next.vertices[i].pos = Vec3::lerp(current.vertices[i].pos, fAvg, 0.35f);
            }
        }

        auto getEdgeMid = [&](uint32_t a, uint32_t b, const Vec3& faceC) -> uint32_t {
            const uint64_t key = packEdgeKey(a, b);
            const auto it = edgeMidVert.find(key);
            if (it != edgeMidVert.end()) {
                next.vertices[it->second].pos = Vec3::lerp(next.vertices[it->second].pos, faceC, 0.2f);
                return it->second;
            }
            MeshVertex mv{};
            mv.pos = (current.vertices[a].pos + current.vertices[b].pos + faceC) * (1.0f / 3.0f);
            mv.uv = (current.vertices[a].uv + current.vertices[b].uv) * 0.5f;
            mv.boneIndices = current.vertices[a].boneIndices;
            mv.boneWeights = current.vertices[a].boneWeights;
            const uint32_t idx = static_cast<uint32_t>(next.vertices.size());
            next.vertices.push_back(mv);
            edgeMidVert.emplace(key, idx);
            return idx;
        };

        next.indices.reserve(nTris * 12u);
        for (size_t t = 0; t < nTris; ++t) {
            const uint32_t i0 = current.indices[t * 3 + 0];
            const uint32_t i1 = current.indices[t * 3 + 1];
            const uint32_t i2 = current.indices[t * 3 + 2];
            const Vec3& fc = faceCentroids[t];
            const uint32_t m01 = getEdgeMid(i0, i1, fc);
            const uint32_t m12 = getEdgeMid(i1, i2, fc);
            const uint32_t m20 = getEdgeMid(i2, i0, fc);

            auto pushT = [&](uint32_t a, uint32_t b, uint32_t c) {
                next.indices.push_back(a);
                next.indices.push_back(b);
                next.indices.push_back(c);
            };
            pushT(i0, m01, m20);
            pushT(m01, i1, m12);
            pushT(m20, m12, i2);
            pushT(m01, m12, m20);
        }

        next.computeSmoothNormals();
        next.computeBounds();
        next.valid = !next.indices.empty();
        current = std::move(next);
    }
    return current;
}

void MeshGenerator::displaceMeshBySurface(MeshData& mesh, const SurfaceProgramDesc& prog, float strength)
{
    for (auto& v : mesh.vertices) {
        const Vec4 s = SurfaceShaderCompiler::evaluateCpu(prog, v.pos, v.normal, {0, 0, 1}, v.uv);
        v.pos = v.pos + v.normal * ((s.x - 0.5f) * strength);
    }
    mesh.computeSmoothNormals();
    mesh.computeBounds();
}

MeshData MeshGenerator::extractSdfBooleanMesh(
    const SdfPrimitive& a,
    const SdfPrimitive& b,
    SdfJoinOp op,
    float smoothK,
    uint32_t gridRes)
{
    MeshData mesh;
    const uint32_t N = std::clamp(gridRes, 8u, 36u);
    const Vec3 minB{
        std::min(a.center.x - a.radius - 0.5f, b.center.x - b.radius - 0.5f),
        std::min(a.center.y - a.radius - 0.5f, b.center.y - b.radius - 0.5f),
        std::min(a.center.z - a.radius - 0.5f, b.center.z - b.radius - 0.5f)
    };
    const Vec3 maxB{
        std::max(a.center.x + a.radius + 0.5f, b.center.x + b.radius + 0.5f),
        std::max(a.center.y + a.radius + 0.5f, b.center.y + b.radius + 0.5f),
        std::max(a.center.z + a.radius + 0.5f, b.center.z + b.radius + 0.5f)
    };
    const Vec3 step{
        (maxB.x - minB.x) / static_cast<float>(N),
        (maxB.y - minB.y) / static_cast<float>(N),
        (maxB.z - minB.z) / static_cast<float>(N)
    };

    const uint32_t stride = N + 1u;
    std::vector<float> field(static_cast<size_t>(stride) * stride * stride);
    auto idx3 = [stride](uint32_t x, uint32_t y, uint32_t z) noexcept -> size_t {
        return (static_cast<size_t>(z) * stride + y) * stride + x;
    };

    for (uint32_t z = 0; z <= N; ++z) {
        for (uint32_t y = 0; y <= N; ++y) {
            for (uint32_t x = 0; x <= N; ++x) {
                const Vec3 p{
                    minB.x + step.x * static_cast<float>(x),
                    minB.y + step.y * static_cast<float>(y),
                    minB.z + step.z * static_cast<float>(z)
                };
                field[idx3(x, y, z)] = evalSdfCombo(a, b, op, smoothK, p);
            }
        }
    }

    // Dual-contouring / Surface-Nets vertex placement per sign-changing cell
    std::vector<int32_t> cellVert(static_cast<size_t>(N) * N * N, -1);
    auto cidx = [N](uint32_t x, uint32_t y, uint32_t z) noexcept -> size_t {
        return (static_cast<size_t>(z) * N + y) * N + x;
    };

    constexpr uint32_t kEdgePairs[12][2][3] = {
        {{0,0,0},{1,0,0}}, {{0,1,0},{1,1,0}}, {{0,0,1},{1,0,1}}, {{0,1,1},{1,1,1}},
        {{0,0,0},{0,1,0}}, {{1,0,0},{1,1,0}}, {{0,0,1},{0,1,1}}, {{1,0,1},{1,1,1}},
        {{0,0,0},{0,0,1}}, {{1,0,0},{1,0,1}}, {{0,1,0},{0,1,1}}, {{1,1,0},{1,1,1}}
    };

    for (uint32_t z = 0; z < N; ++z) {
        for (uint32_t y = 0; y < N; ++y) {
            for (uint32_t x = 0; x < N; ++x) {
                Vec3 sum{0, 0, 0};
                int crossings = 0;
                for (int e = 0; e < 12; ++e) {
                    const uint32_t x0 = x + kEdgePairs[e][0][0], y0 = y + kEdgePairs[e][0][1], z0 = z + kEdgePairs[e][0][2];
                    const uint32_t x1 = x + kEdgePairs[e][1][0], y1 = y + kEdgePairs[e][1][1], z1 = z + kEdgePairs[e][1][2];
                    const float d0 = field[idx3(x0, y0, z0)];
                    const float d1 = field[idx3(x1, y1, z1)];
                    if ((d0 < 0.0f) != (d1 < 0.0f)) {
                        const float t = d0 / (d0 - d1);
                        const Vec3 p0{minB.x + step.x * static_cast<float>(x0), minB.y + step.y * static_cast<float>(y0), minB.z + step.z * static_cast<float>(z0)};
                        const Vec3 p1{minB.x + step.x * static_cast<float>(x1), minB.y + step.y * static_cast<float>(y1), minB.z + step.z * static_cast<float>(z1)};
                        sum = sum + Vec3::lerp(p0, p1, t);
                        ++crossings;
                    }
                }
                if (crossings > 0) {
                    const Vec3 vp = sum * (1.0f / static_cast<float>(crossings));
                    cellVert[cidx(x, y, z)] = static_cast<int32_t>(mesh.vertices.size());
                    mesh.vertices.push_back(MeshVertex{vp, {0, 1, 0}, {vp.x * 0.5f + 0.5f, vp.y * 0.5f + 0.5f}});
                }
            }
        }
    }

    auto emitQuad = [&](int32_t v0, int32_t v1, int32_t v2, int32_t v3, bool flip) {
        if (v0 < 0 || v1 < 0 || v2 < 0 || v3 < 0) return;
        if (flip) { std::swap(v1, v3); }
        mesh.indices.push_back(static_cast<uint32_t>(v0));
        mesh.indices.push_back(static_cast<uint32_t>(v1));
        mesh.indices.push_back(static_cast<uint32_t>(v2));
        mesh.indices.push_back(static_cast<uint32_t>(v0));
        mesh.indices.push_back(static_cast<uint32_t>(v2));
        mesh.indices.push_back(static_cast<uint32_t>(v3));
    };

    for (uint32_t z = 1; z < N; ++z) {
        for (uint32_t y = 1; y < N; ++y) {
            for (uint32_t x = 1; x < N; ++x) {
                const float d0 = field[idx3(x, y, z)];
                if (x + 1 <= N && ((d0 < 0.0f) != (field[idx3(x + 1, y, z)] < 0.0f)))
                    emitQuad(cellVert[cidx(x, y - 1, z - 1)], cellVert[cidx(x, y, z - 1)], cellVert[cidx(x, y, z)], cellVert[cidx(x, y - 1, z)], d0 >= 0.0f);
                if (y + 1 <= N && ((d0 < 0.0f) != (field[idx3(x, y + 1, z)] < 0.0f)))
                    emitQuad(cellVert[cidx(x - 1, y, z - 1)], cellVert[cidx(x - 1, y, z)], cellVert[cidx(x, y, z)], cellVert[cidx(x, y, z - 1)], d0 >= 0.0f);
                if (z + 1 <= N && ((d0 < 0.0f) != (field[idx3(x, y, z + 1)] < 0.0f)))
                    emitQuad(cellVert[cidx(x - 1, y - 1, z)], cellVert[cidx(x, y - 1, z)], cellVert[cidx(x, y, z)], cellVert[cidx(x - 1, y, z)], d0 >= 0.0f);
            }
        }
    }

    mesh.computeSmoothNormals();
    mesh.computeBounds();
    mesh.valid = !mesh.vertices.empty() && !mesh.indices.empty();
    return mesh;
}

AsyncSdfJoinWorker::AsyncSdfJoinWorker()
{
    thread_ = std::thread([this]() { try { workerLoop(); } catch (...) {} });
}

AsyncSdfJoinWorker::~AsyncSdfJoinWorker()
{
    stop_.store(true, std::memory_order_release);
    cv_.notify_all();
    if (thread_.joinable()) thread_.join();
}

void AsyncSdfJoinWorker::submitJob(SdfPrimitive a, SdfPrimitive b, SdfJoinOp op, float smoothK, uint32_t gridRes)
{
    {
        std::lock_guard<std::mutex> lock(mutex_);
        pendingA_ = a;
        pendingB_ = b;
        pendingOp_ = op;
        pendingSmoothK_ = smoothK;
        pendingRes_ = gridRes;
        hasJob_ = true;
        busy_.store(true, std::memory_order_release);
    }
    cv_.notify_one();
}

bool AsyncSdfJoinWorker::waitUntilIdle(uint32_t maxWaitMs)
{
    std::unique_lock<std::mutex> lock(mutex_);
    return doneCv_.wait_for(lock, std::chrono::milliseconds(maxWaitMs), [this]() {
        return !hasJob_ && !busy_.load(std::memory_order_acquire);
    });
}

MeshData AsyncSdfJoinWorker::latestMesh() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return latest_;
}

void AsyncSdfJoinWorker::workerLoop()
{
    while (true) {
        SdfPrimitive a{}, b{};
        SdfJoinOp op = SdfJoinOp::BlendSmooth;
        float sk = 0.25f;
        uint32_t res = 18;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            cv_.wait(lock, [this]() { return stop_.load(std::memory_order_acquire) || hasJob_; });
            if (stop_.load(std::memory_order_acquire)) return;
            a = pendingA_; b = pendingB_; op = pendingOp_; sk = pendingSmoothK_; res = pendingRes_;
            hasJob_ = false;
        }
        auto mesh = MeshGenerator::extractSdfBooleanMesh(a, b, op, sk, res);
        {
            std::lock_guard<std::mutex> lock(mutex_);
            latest_ = std::move(mesh);
            if (!hasJob_) busy_.store(false, std::memory_order_release);
        }
        doneCv_.notify_all();
    }
}

} // namespace plugit::core::scene
