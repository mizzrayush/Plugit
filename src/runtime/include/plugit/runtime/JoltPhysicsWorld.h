#pragma once
#include "plugit/core/scene/PhysicsToAudioRing.h"
#include "plugit/core/scene/SceneGraphTypes.h"
#include "plugit/core/scene/SceneMath.h"
#include <cstdint>
#include <memory>

namespace plugit::runtime {

// Pinned Jolt Physics v5.3.0 simulation world (up to 65,536 bodies, 6 joint types,
// linear-cast CCD, raycast grab/flick & audio occlusion raycasting, and lock-free
// PhysicsToAudioRing collision event bridge). Lives strictly in plugit_runtime so
// Studio and Direct Exported VST3/CLAP/AU plugins share identical physics simulation.
class JoltPhysicsWorld {
public:
    JoltPhysicsWorld();
    ~JoltPhysicsWorld();

    JoltPhysicsWorld(const JoltPhysicsWorld&) = delete;
    JoltPhysicsWorld& operator=(const JoltPhysicsWorld&) = delete;

    void reset(core::scene::Vec3 gravity = {0.0f, -9.81f, 0.0f});
    void setGravity(core::scene::Vec3 gravity);
    void setEventRing(core::scene::PhysicsToAudioRing<1024>* ring) noexcept;

    // Adds a RigidBody matching PhysicsBodyDesc (returns assigned bodyId).
    uint64_t addBody(const core::scene::PhysicsBodyDesc& desc);
    bool removeBody(uint64_t bodyId);

    // Adds any of the 6 joint types: Hinge, Spring, Rope, Ball, Fixed, Slider.
    bool addJoint(const core::scene::PhysicsJointDesc& desc);

    // Fixed or tempo-synced simulation step (5.108, 5.112).
    void step(float dtSec, int collisionSteps = 1);
    void stepTempoSynced(double bpm, float wallDtSec);

    [[nodiscard]] bool getBodyTransform(
        uint64_t bodyId,
        core::scene::Vec3& outPos,
        core::scene::Quat& outRot) const;

    [[nodiscard]] core::scene::Vec3 getBodyLinearVelocity(uint64_t bodyId) const;
    void setBodyLinearVelocity(uint64_t bodyId, core::scene::Vec3 vel);
    void applyImpulse(uint64_t bodyId, core::scene::Vec3 impulse);

    [[nodiscard]] bool raycast(
        const core::scene::Ray3& ray,
        float maxDist,
        uint64_t& outBodyId,
        core::scene::Vec3& outHitPoint,
        float& outFraction) const;

    // Occlusion raycast between listener & audio source (0.0 = clear, ~0.85 = occluded) (5.114).
    [[nodiscard]] float computeOcclusionFactor(
        core::scene::Vec3 listenerPos,
        core::scene::Vec3 sourcePos) const;

    // Interactive Grab & Flick helpers for Perform UI & Edit interaction (5.111).
    [[nodiscard]] bool grabBody(const core::scene::Ray3& ray, float maxDist, uint64_t& outGrabbedId);
    void flickBody(uint64_t bodyId, core::scene::Vec3 velocity);

    [[nodiscard]] uint32_t bodyCount() const noexcept;
    [[nodiscard]] uint32_t jointCount() const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace plugit::runtime
