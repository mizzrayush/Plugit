#pragma once
#include "plugit/core/scene/SceneGraphTypes.h"
#include "plugit/core/scene/SceneMath.h"
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace plugit::core::scene {

struct MeshVertex {
    Vec3 pos;
    Vec3 normal{0.0f, 1.0f, 0.0f};
    Vec2 uv;
    std::array<uint16_t, 4> boneIndices{0, 0, 0, 0};
    std::array<float, 4> boneWeights{1.0f, 0.0f, 0.0f, 0.0f};
};

struct SkeletonBone {
    std::string name;
    int32_t parentIndex = -1;
    Transform3D bindLocal{};
    Mat4 inverseBindMatrix{};
};

struct BoneKeyframe {
    float timeSec = 0.0f;
    Vec3 translation{0.0f, 0.0f, 0.0f};
    Vec3 rotationDeg{0.0f, 0.0f, 0.0f};
    Vec3 scale{1.0f, 1.0f, 1.0f};
};

struct BoneAnimChannel {
    uint32_t boneIndex = 0;
    std::vector<BoneKeyframe> keys;
};

struct AnimClip {
    std::string name{"Default"};
    float durationSec = 1.0f;
    std::vector<BoneAnimChannel> channels;
};

struct MeshData {
    std::vector<MeshVertex> vertices;
    std::vector<uint32_t> indices;
    std::vector<SkeletonBone> bones;
    std::vector<AnimClip> clips;
    PbrMaterialDesc defaultMaterial{};
    Aabb3 bounds{};
    bool valid = false;
    std::string diagnostic;

    void computeBounds() noexcept;
    void computeSmoothNormals() noexcept;
};

struct SdfPrimitive {
    Shape3DKind shape = Shape3DKind::Sphere;
    Vec3 center{0.0f, 0.0f, 0.0f};
    Vec3 extents{0.8f, 0.8f, 0.8f};
    float radius = 0.8f;

    [[nodiscard]] float signedDistance(Vec3 p) const noexcept;
};

struct ParticleState {
    Vec3 position;
    Vec3 velocity;
    float ageSec = 0.0f;
    float lifetimeSec = 2.0f;
    bool alive = false;
};

// Pre-allocated particle emitter up to 131,072 particles (5.106).
class ParticleSystemSim {
public:
    void prepare(uint32_t maxParticles);
    void burst(uint32_t count, const ParticleEmitterDesc& desc);
    void step(float dtSec, const ParticleEmitterDesc& desc);
    [[nodiscard]] const std::vector<ParticleState>& particles() const noexcept { return particles_; }
    [[nodiscard]] size_t aliveCount() const noexcept { return aliveCount_; }

private:
    std::vector<ParticleState> particles_;
    float emitCarry_ = 0.0f;
    size_t cursor_ = 0;
    size_t aliveCount_ = 0;
    uint32_t rngState_ = 0x9e3779b9u;
};

// Pure C++20 parametric 3D geometry, OBJ/glTF+Skeleton loaders, Catmull-Clark subdiv, and SDF CSG (5.91-5.105).
class MeshGenerator {
public:
    [[nodiscard]] static MeshData createParametric(Shape3DKind kind, float radius = 0.5f, uint32_t segs = 24);
    [[nodiscard]] static MeshData createCatenaryTube(
        Vec3 start,
        Vec3 end,
        float sag = 0.55f,
        float radius = 0.032f,
        float forwardBowZ = 0.25f,
        uint32_t lengthSegs = 20,
        uint32_t radialSegs = 8);
    [[nodiscard]] static MeshData createKnobPointerMesh(float radius = 0.28f, float height = 0.24f);
    [[nodiscard]] static MeshData createPatchJackMesh(float radius = 0.14f, float depth = 0.12f);
    [[nodiscard]] static MeshData skinMeshToPose(const MeshData& src, uint32_t clipIndex, float timeSec);
    [[nodiscard]] static std::vector<Mat4> generateCloneTransforms(
        const CloneArrayDesc& desc,
        std::span<const float> spectrumBins = {});

    [[nodiscard]] static MeshData loadObjFromString(std::string_view objText);
    [[nodiscard]] static MeshData loadObjFromFile(const std::string& path);
    [[nodiscard]] static MeshData loadGlbFromBytes(std::span<const uint8_t> glbBytes);
    [[nodiscard]] static MeshData loadGltfFromFile(const std::string& path);

    [[nodiscard]] static MeshData subdivideCatmullClark(const MeshData& src, uint32_t levels);
    static void displaceMeshBySurface(MeshData& mesh, const SurfaceProgramDesc& prog, float strength);
    [[nodiscard]] static MeshData extractSdfBooleanMesh(
        const SdfPrimitive& a,
        const SdfPrimitive& b,
        SdfJoinOp op,
        float smoothK = 0.25f,
        uint32_t gridRes = 18);
};

// Async worker evaluating SDF CSG Boolean operations without blocking UI or audio (5.104).
class AsyncSdfJoinWorker {
public:
    AsyncSdfJoinWorker();
    ~AsyncSdfJoinWorker();

    void submitJob(SdfPrimitive a, SdfPrimitive b, SdfJoinOp op, float smoothK = 0.25f, uint32_t gridRes = 18);
    [[nodiscard]] bool isBusy() const noexcept { return busy_.load(std::memory_order_acquire); }
    [[nodiscard]] bool waitUntilIdle(uint32_t maxWaitMs = 3000);
    [[nodiscard]] MeshData latestMesh() const;

private:
    void workerLoop();

    std::atomic<bool> stop_{false};
    std::atomic<bool> busy_{false};
    mutable std::mutex mutex_;
    std::condition_variable cv_;
    std::condition_variable doneCv_;
    bool hasJob_ = false;
    SdfPrimitive pendingA_{};
    SdfPrimitive pendingB_{};
    SdfJoinOp pendingOp_ = SdfJoinOp::BlendSmooth;
    float pendingSmoothK_ = 0.25f;
    uint32_t pendingRes_ = 18;
    MeshData latest_;
    std::thread thread_;
};

} // namespace plugit::core::scene
