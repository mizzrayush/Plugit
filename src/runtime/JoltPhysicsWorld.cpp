// <Jolt/Jolt.h> MUST always be included first before any other Jolt headers.
#include <Jolt/Jolt.h>
#include <Jolt/RegisterTypes.h>
#include <Jolt/Core/Factory.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Core/JobSystemSingleThreaded.h>
#include <Jolt/Physics/PhysicsSettings.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Collision/Shape/CylinderShape.h>
#include <Jolt/Physics/Collision/Shape/TaperedCylinderShape.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Body/BodyInterface.h>
#include <Jolt/Physics/Constraints/HingeConstraint.h>
#include <Jolt/Physics/Constraints/DistanceConstraint.h>
#include <Jolt/Physics/Constraints/PointConstraint.h>
#include <Jolt/Physics/Constraints/FixedConstraint.h>
#include <Jolt/Physics/Constraints/SliderConstraint.h>

#include "plugit/runtime/JoltPhysicsWorld.h"
#include <algorithm>
#include <cmath>
#include <mutex>
#include <unordered_map>
#include <vector>

namespace plugit::runtime {
namespace {

using namespace plugit::core::scene;

namespace Layers {
static constexpr JPH::ObjectLayer NON_MOVING = 0;
static constexpr JPH::ObjectLayer MOVING = 1;
static constexpr JPH::ObjectLayer NUM_LAYERS = 2;
} // namespace Layers

namespace BroadPhaseLayers {
static constexpr JPH::BroadPhaseLayer NON_MOVING(0);
static constexpr JPH::BroadPhaseLayer MOVING(1);
static constexpr JPH::uint NUM_LAYERS = 2;
} // namespace BroadPhaseLayers

class PlugitBPLayerInterface final : public JPH::BroadPhaseLayerInterface {
public:
    PlugitBPLayerInterface()
    {
        objectToBroadPhase_[Layers::NON_MOVING] = BroadPhaseLayers::NON_MOVING;
        objectToBroadPhase_[Layers::MOVING] = BroadPhaseLayers::MOVING;
    }

    JPH::uint GetNumBroadPhaseLayers() const override { return BroadPhaseLayers::NUM_LAYERS; }

    JPH::BroadPhaseLayer GetBroadPhaseLayer(JPH::ObjectLayer inLayer) const override
    {
        return objectToBroadPhase_[inLayer];
    }

#if defined(JPH_EXTERNAL_PROFILE) || defined(JPH_PROFILE_ENABLED)
    const char* GetBroadPhaseLayerName(JPH::BroadPhaseLayer inLayer) const override
    {
        return (inLayer == BroadPhaseLayers::NON_MOVING) ? "NON_MOVING" : "MOVING";
    }
#endif

private:
    JPH::BroadPhaseLayer objectToBroadPhase_[Layers::NUM_LAYERS]{};
};

class PlugitObjVsBpFilter final : public JPH::ObjectVsBroadPhaseLayerFilter {
public:
    bool ShouldCollide(JPH::ObjectLayer inLayer1, JPH::BroadPhaseLayer inLayer2) const override
    {
        if (inLayer1 == Layers::NON_MOVING)
            return inLayer2 == BroadPhaseLayers::MOVING;
        return true;
    }
};

class PlugitObjLayerPairFilter final : public JPH::ObjectLayerPairFilter {
public:
    bool ShouldCollide(JPH::ObjectLayer inObject1, JPH::ObjectLayer inObject2) const override
    {
        if (inObject1 == Layers::NON_MOVING)
            return inObject2 == Layers::MOVING;
        return true;
    }
};

class PlugitContactListener final : public JPH::ContactListener {
public:
    void setRing(PhysicsToAudioRing<1024>* r) noexcept { ring_ = r; }

    JPH::ValidateResult OnContactValidate(
        const JPH::Body&, const JPH::Body&, JPH::RVec3Arg, const JPH::CollideShapeResult&) override
    {
        return JPH::ValidateResult::AcceptAllContactsForThisBodyPair;
    }

    void OnContactAdded(
        const JPH::Body& inBody1,
        const JPH::Body& inBody2,
        const JPH::ContactManifold& inManifold,
        JPH::ContactSettings&) override
    {
        if (ring_ == nullptr) return;
        const JPH::RVec3 pt = inManifold.GetWorldSpaceContactPointOn1(0);
        const JPH::Vec3 relVel = inBody1.GetLinearVelocity() - inBody2.GetLinearVelocity();
        const float speed = relVel.Length();
        const float strength = std::clamp(speed * 0.14f, 0.08f, 1.0f);

        PhysicsEventAtom ev{};
        ev.kind = (inBody1.IsSensor() || inBody2.IsSensor())
            ? PhysicsEventAtom::Kind::SensorEnter
            : PhysicsEventAtom::Kind::Hit;
        ev.bodyIdA = static_cast<uint64_t>(inBody1.GetUserData());
        ev.bodyIdB = static_cast<uint64_t>(inBody2.GetUserData());
        ev.strength = strength;
        ev.hitX = static_cast<float>(pt.GetX());
        ev.hitY = static_cast<float>(pt.GetY());
        ev.hitZ = static_cast<float>(pt.GetZ());
        ev.speed = speed;
        (void)ring_->push(ev);
    }

private:
    PhysicsToAudioRing<1024>* ring_ = nullptr;
};

void ensureJoltInitializedOnce()
{
    static std::once_flag sOnce;
    std::call_once(sOnce, []() {
        JPH::RegisterDefaultAllocator();
        JPH::Trace = [](const char*, ...) {};
        if (JPH::Factory::sInstance == nullptr)
            JPH::Factory::sInstance = new JPH::Factory();
        JPH::RegisterTypes();
    });
}

inline JPH::RVec3 toJphVec(Vec3 v) noexcept { return JPH::RVec3(v.x, v.y, v.z); }
inline JPH::Vec3 toJphVec3(Vec3 v) noexcept { return JPH::Vec3(v.x, v.y, v.z); }

inline JPH::Quat toJphQuat(Vec3 eulerDeg) noexcept
{
    const Quat q = Quat::fromEulerDeg(eulerDeg);
    return JPH::Quat(q.x, q.y, q.z, q.w).Normalized();
}

} // namespace

struct JoltPhysicsWorld::Impl {
    std::unique_ptr<JPH::TempAllocatorImplWithMallocFallback> tempAlloc;
    std::unique_ptr<JPH::JobSystemSingleThreaded> jobSystem;
    PlugitBPLayerInterface bpInterface;
    PlugitObjVsBpFilter objVsBpFilter;
    PlugitObjLayerPairFilter objPairFilter;
    PlugitContactListener contactListener;
    std::unique_ptr<JPH::PhysicsSystem> physics;
    std::unordered_map<uint64_t, JPH::BodyID> bodyMap;
    std::vector<JPH::Ref<JPH::Constraint>> constraints;
    std::vector<PhysicsJointDesc> activeSprings;
    uint64_t nextBodyId = 1;
    PhysicsToAudioRing<1024>* eventRing = nullptr;
    float timeAccumulator = 0.0f;

    void initWorld(Vec3 gravity)
    {
        ensureJoltInitializedOnce();
        constraints.clear();
        activeSprings.clear();
        bodyMap.clear();
        nextBodyId = 1;
        timeAccumulator = 0.0f;

        if (!tempAlloc)
            tempAlloc = std::make_unique<JPH::TempAllocatorImplWithMallocFallback>(2u * 1024u * 1024u);
        if (!jobSystem)
            jobSystem = std::make_unique<JPH::JobSystemSingleThreaded>(JPH::cMaxPhysicsJobs);

        physics = std::make_unique<JPH::PhysicsSystem>();
        constexpr JPH::uint kMaxBodies = static_cast<JPH::uint>(kMaxJoltBodies);
        constexpr JPH::uint kNumBodyMutexes = 0;
        constexpr JPH::uint kMaxBodyPairs = 65536;
        constexpr JPH::uint kMaxContactConstraints = 16384;

        physics->Init(kMaxBodies, kNumBodyMutexes, kMaxBodyPairs, kMaxContactConstraints,
                      bpInterface, objVsBpFilter, objPairFilter);
        contactListener.setRing(eventRing);
        physics->SetContactListener(&contactListener);
        physics->SetGravity(toJphVec3(gravity));
    }
};

JoltPhysicsWorld::JoltPhysicsWorld()
    : impl_(std::make_unique<Impl>())
{
    impl_->initWorld({0.0f, -9.81f, 0.0f});
}

JoltPhysicsWorld::~JoltPhysicsWorld()
{
    if (impl_ && impl_->physics) {
        auto& bi = impl_->physics->GetBodyInterface();
        for (const auto& [uid, bid] : impl_->bodyMap) {
            (void)uid;
            if (!bid.IsInvalid()) {
                bi.RemoveBody(bid);
                bi.DestroyBody(bid);
            }
        }
        impl_->constraints.clear();
        impl_->bodyMap.clear();
    }
}

void JoltPhysicsWorld::reset(Vec3 gravity)
{
    if (impl_->physics) {
        auto& bi = impl_->physics->GetBodyInterface();
        for (const auto& [uid, bid] : impl_->bodyMap) {
            (void)uid;
            if (!bid.IsInvalid()) {
                bi.RemoveBody(bid);
                bi.DestroyBody(bid);
            }
        }
    }
    impl_->initWorld(gravity);
}

void JoltPhysicsWorld::setGravity(Vec3 gravity)
{
    if (impl_->physics)
        impl_->physics->SetGravity(toJphVec3(gravity));
}

void JoltPhysicsWorld::setEventRing(PhysicsToAudioRing<1024>* ring) noexcept
{
    impl_->eventRing = ring;
    impl_->contactListener.setRing(ring);
}

uint64_t JoltPhysicsWorld::addBody(const PhysicsBodyDesc& desc)
{
    if (!impl_->physics) return 0;

    const uint64_t assignedId = (desc.bodyId != 0) ? desc.bodyId : impl_->nextBodyId++;
    if (desc.bodyId >= impl_->nextBodyId)
        impl_->nextBodyId = desc.bodyId + 1;

    JPH::ShapeRefC shape;
    switch (desc.colliderShape) {
    case Shape3DKind::Sphere:
        shape = new JPH::SphereShape(std::max(0.05f, desc.radius));
        break;
    case Shape3DKind::Cylinder:
        shape = new JPH::CylinderShape(std::max(0.05f, desc.halfExtents.y), std::max(0.05f, desc.radius));
        break;
    case Shape3DKind::Cone: {
        JPH::TaperedCylinderShapeSettings cone(std::max(0.05f, desc.halfExtents.y), 0.01f, std::max(0.05f, desc.radius));
        auto res = cone.Create();
        if (res.IsValid()) shape = res.Get();
        else shape = new JPH::CylinderShape(std::max(0.05f, desc.halfExtents.y), std::max(0.05f, desc.radius));
        break;
    }
    case Shape3DKind::Plane:
    case Shape3DKind::Mirror:
        shape = new JPH::BoxShape(JPH::Vec3(
            std::max(1.0f, desc.halfExtents.x),
            std::max(0.05f, std::min(desc.halfExtents.y, 0.25f)),
            std::max(1.0f, desc.halfExtents.z)));
        break;
    default:
        shape = new JPH::BoxShape(JPH::Vec3(
            std::max(0.05f, desc.halfExtents.x),
            std::max(0.05f, desc.halfExtents.y),
            std::max(0.05f, desc.halfExtents.z)));
        break;
    }

    JPH::EMotionType jMotion = JPH::EMotionType::Dynamic;
    JPH::ObjectLayer jLayer = Layers::MOVING;
    if (desc.motion == PhysicsBodyMotion::Static) {
        jMotion = JPH::EMotionType::Static;
        jLayer = Layers::NON_MOVING;
    } else if (desc.motion == PhysicsBodyMotion::Kinematic) {
        jMotion = JPH::EMotionType::Kinematic;
        jLayer = Layers::MOVING;
    }

    JPH::BodyCreationSettings bcs(
        shape,
        toJphVec(desc.transform.position),
        toJphQuat(desc.transform.rotationDeg),
        jMotion,
        jLayer);
    bcs.mUserData = static_cast<JPH::uint64>(assignedId);
    bcs.mRestitution = std::clamp(desc.restitution, 0.0f, 1.0f);
    bcs.mFriction = std::clamp(desc.friction, 0.0f, 2.0f);
    bcs.mIsSensor = desc.isSensor;
    bcs.mMotionQuality = desc.fastCcd ? JPH::EMotionQuality::LinearCast : JPH::EMotionQuality::Discrete;

    if (jMotion == JPH::EMotionType::Dynamic) {
        bcs.mOverrideMassProperties = JPH::EOverrideMassProperties::CalculateInertia;
        bcs.mMassPropertiesOverride.mMass = std::max(0.05f, desc.mass);
        if (desc.keepUpright) {
            bcs.mAllowedDOFs = JPH::EAllowedDOFs::TranslationX
                             | JPH::EAllowedDOFs::TranslationY
                             | JPH::EAllowedDOFs::TranslationZ
                             | JPH::EAllowedDOFs::RotationY;
        }
    }

    auto& bi = impl_->physics->GetBodyInterface();
    JPH::Body* body = bi.CreateBody(bcs);
    if (body == nullptr) return 0;

    bi.AddBody(body->GetID(), (jMotion == JPH::EMotionType::Static)
        ? JPH::EActivation::DontActivate : JPH::EActivation::Activate);
    impl_->bodyMap[assignedId] = body->GetID();
    return assignedId;
}

bool JoltPhysicsWorld::removeBody(uint64_t bodyId)
{
    auto it = impl_->bodyMap.find(bodyId);
    if (it == impl_->bodyMap.end() || !impl_->physics) return false;
    auto& bi = impl_->physics->GetBodyInterface();
    bi.RemoveBody(it->second);
    bi.DestroyBody(it->second);
    impl_->bodyMap.erase(it);
    impl_->activeSprings.erase(
        std::remove_if(impl_->activeSprings.begin(), impl_->activeSprings.end(),
                       [bodyId](const PhysicsJointDesc& s) { return s.bodyA == bodyId || s.bodyB == bodyId; }),
        impl_->activeSprings.end());
    return true;
}

bool JoltPhysicsWorld::addJoint(const PhysicsJointDesc& desc)
{
    if (!impl_->physics) return false;
    auto itA = impl_->bodyMap.find(desc.bodyA);
    if (itA == impl_->bodyMap.end()) return false;

    auto& lockIface = impl_->physics->GetBodyLockInterfaceNoLock();
    JPH::Body* bA = lockIface.TryGetBody(itA->second);
    if (bA == nullptr) return false;

    JPH::Body* bB = &JPH::Body::sFixedToWorld;
    if (desc.bodyB != 0) {
        auto itB = impl_->bodyMap.find(desc.bodyB);
        if (itB != impl_->bodyMap.end()) {
            if (JPH::Body* foundB = lockIface.TryGetBody(itB->second))
                bB = foundB;
        }
    }

    const JPH::RVec3 anchor = toJphVec(desc.anchorA);
    const JPH::Vec3 axis = (desc.axis.lengthSq() > 1.0e-5f)
        ? toJphVec3(desc.axis.normalized())
        : JPH::Vec3(0.0f, 0.0f, 1.0f);

    JPH::Constraint* created = nullptr;
    switch (desc.kind) {
    case PhysicsJointKind::Hinge: {
        JPH::HingeConstraintSettings s;
        s.mPoint1 = s.mPoint2 = anchor;
        s.mHingeAxis1 = s.mHingeAxis2 = axis;
        s.mNormalAxis1 = s.mNormalAxis2 = axis.GetNormalizedPerpendicular();
        if (std::abs(desc.motorVelocity) > 1.0e-4f) {
            s.mMotorSettings.mSpringSettings.mFrequency = 2.0f;
            s.mMotorSettings.mSpringSettings.mDamping = 0.5f;
        }
        auto* h = static_cast<JPH::HingeConstraint*>(s.Create(*bA, *bB));
        if (h != nullptr && std::abs(desc.motorVelocity) > 1.0e-4f) {
            h->SetMotorState(JPH::EMotorState::Velocity);
            h->SetTargetAngularVelocity(desc.motorVelocity);
        }
        created = h;
        break;
    }
    case PhysicsJointKind::Spring: {
        JPH::DistanceConstraintSettings s;
        s.mPoint1 = bA->GetPosition();
        s.mPoint2 = anchor;
        s.mMinDistance = std::max(0.05f, desc.restLength * 0.25f);
        s.mMaxDistance = std::max(0.2f, desc.restLength * 2.5f);
        s.mLimitsSpringSettings.mMode = JPH::ESpringMode::StiffnessAndDamping;
        s.mLimitsSpringSettings.mStiffness = std::max(0.5f, desc.stiffness);
        s.mLimitsSpringSettings.mDamping = std::max(0.0f, desc.damping);
        created = s.Create(*bA, *bB);
        break;
    }
    case PhysicsJointKind::Rope: {
        JPH::DistanceConstraintSettings s;
        s.mPoint1 = bA->GetPosition();
        s.mPoint2 = anchor;
        s.mMinDistance = 0.0f;
        s.mMaxDistance = std::max(0.1f, desc.restLength);
        created = s.Create(*bA, *bB);
        break;
    }
    case PhysicsJointKind::Ball: {
        JPH::PointConstraintSettings s;
        s.mPoint1 = s.mPoint2 = anchor;
        created = s.Create(*bA, *bB);
        break;
    }
    case PhysicsJointKind::Fixed: {
        JPH::FixedConstraintSettings s;
        s.mPoint1 = s.mPoint2 = anchor;
        s.mAxisX1 = s.mAxisX2 = JPH::Vec3::sAxisX();
        s.mAxisY1 = s.mAxisY2 = JPH::Vec3::sAxisY();
        created = s.Create(*bA, *bB);
        break;
    }
    case PhysicsJointKind::Slider: {
        JPH::SliderConstraintSettings s;
        s.mPoint1 = s.mPoint2 = anchor;
        s.mSliderAxis1 = s.mSliderAxis2 = axis;
        s.mNormalAxis1 = s.mNormalAxis2 = axis.GetNormalizedPerpendicular();
        s.mLimitsMin = -std::max(0.25f, desc.restLength);
        s.mLimitsMax = std::max(0.25f, desc.restLength);
        created = s.Create(*bA, *bB);
        break;
    }
    }

    if (created == nullptr) return false;
    impl_->physics->AddConstraint(created);
    impl_->constraints.emplace_back(created);
    if (desc.kind == PhysicsJointKind::Spring)
        impl_->activeSprings.push_back(desc);
    return true;
}

void JoltPhysicsWorld::step(float dtSec, int collisionSteps)
{
    if (!impl_->physics) return;
    if (!impl_->activeSprings.empty()) {
        auto& bi = impl_->physics->GetBodyInterface();
        auto& lockIface = impl_->physics->GetBodyLockInterfaceNoLock();
        for (const auto& sp : impl_->activeSprings) {
            const auto itA = impl_->bodyMap.find(sp.bodyA);
            if (itA == impl_->bodyMap.end()) continue;
            JPH::Body* bA = lockIface.TryGetBody(itA->second);
            if (bA == nullptr || !bA->IsDynamic()) continue;

            JPH::Body* bB = nullptr;
            JPH::BodyID idB;
            JPH::RVec3 posB = toJphVec(sp.anchorA);
            JPH::Vec3 velB = JPH::Vec3::sZero();
            if (sp.bodyB != 0) {
                if (const auto itB = impl_->bodyMap.find(sp.bodyB); itB != impl_->bodyMap.end()) {
                    bB = lockIface.TryGetBody(itB->second);
                    if (bB != nullptr) {
                        idB = itB->second;
                        posB = bB->GetPosition();
                        velB = bB->GetLinearVelocity();
                    }
                }
            }

            const JPH::Vec3 d = JPH::Vec3(bA->GetPosition() - posB);
            const float dist = d.Length();
            if (dist > 1.0e-4f) {
                const JPH::Vec3 dir = d / dist;
                const float ext = dist - std::max(0.05f, sp.restLength);
                const float velAlong = (bA->GetLinearVelocity() - velB).Dot(dir);
                const float forceMag = std::clamp(
                    -std::max(0.5f, sp.stiffness) * ext - std::max(0.0f, sp.damping) * velAlong,
                    -5000.0f, 5000.0f);
                const JPH::Vec3 force = dir * forceMag;
                bi.ActivateBody(itA->second);
                bi.AddForce(itA->second, force);
                if (bB != nullptr && bB->IsDynamic()) {
                    bi.ActivateBody(idB);
                    bi.AddForce(idB, -force);
                }
            }
        }
    }
    const float clampedDt = std::clamp(dtSec, 1.0f / 240.0f, 1.0f / 15.0f);
    impl_->physics->Update(clampedDt, std::max(1, collisionSteps),
                           impl_->tempAlloc.get(), impl_->jobSystem.get());
}

void JoltPhysicsWorld::stepTempoSynced(double bpm, float wallDtSec)
{
    const double safeBpm = std::clamp(bpm, 20.0, 320.0);
    const float scaledDt = wallDtSec * static_cast<float>(safeBpm / 120.0);
    impl_->timeAccumulator += std::clamp(scaledDt, 0.0f, 0.1f);
    constexpr float kFixedStep = 1.0f / 60.0f;
    int subSteps = 0;
    while (impl_->timeAccumulator >= kFixedStep && subSteps < 4) {
        step(kFixedStep, 1);
        impl_->timeAccumulator -= kFixedStep;
        ++subSteps;
    }
}

bool JoltPhysicsWorld::getBodyTransform(uint64_t bodyId, Vec3& outPos, Quat& outRot) const
{
    if (!impl_->physics) return false;
    auto it = impl_->bodyMap.find(bodyId);
    if (it == impl_->bodyMap.end()) return false;
    const auto& bi = impl_->physics->GetBodyInterface();
    JPH::RVec3 pos;
    JPH::Quat rot;
    bi.GetPositionAndRotation(it->second, pos, rot);
    outPos = {static_cast<float>(pos.GetX()), static_cast<float>(pos.GetY()), static_cast<float>(pos.GetZ())};
    outRot = {rot.GetX(), rot.GetY(), rot.GetZ(), rot.GetW()};
    return true;
}

Vec3 JoltPhysicsWorld::getBodyLinearVelocity(uint64_t bodyId) const
{
    if (!impl_->physics) return {};
    auto it = impl_->bodyMap.find(bodyId);
    if (it == impl_->bodyMap.end()) return {};
    const JPH::Vec3 v = impl_->physics->GetBodyInterface().GetLinearVelocity(it->second);
    return {v.GetX(), v.GetY(), v.GetZ()};
}

void JoltPhysicsWorld::setBodyLinearVelocity(uint64_t bodyId, Vec3 vel)
{
    if (!impl_->physics) return;
    auto it = impl_->bodyMap.find(bodyId);
    if (it == impl_->bodyMap.end()) return;
    auto& bi = impl_->physics->GetBodyInterface();
    bi.ActivateBody(it->second);
    bi.SetLinearVelocity(it->second, toJphVec3(vel));
}

void JoltPhysicsWorld::applyImpulse(uint64_t bodyId, Vec3 impulse)
{
    if (!impl_->physics) return;
    auto it = impl_->bodyMap.find(bodyId);
    if (it == impl_->bodyMap.end()) return;
    auto& bi = impl_->physics->GetBodyInterface();
    bi.ActivateBody(it->second);
    bi.AddImpulse(it->second, toJphVec3(impulse));
}

bool JoltPhysicsWorld::raycast(
    const Ray3& ray,
    float maxDist,
    uint64_t& outBodyId,
    Vec3& outHitPoint,
    float& outFraction) const
{
    if (!impl_->physics) return false;
    const Vec3 dir = ray.dir.normalized() * std::max(0.05f, maxDist);
    const JPH::RRayCast jRay(toJphVec(ray.origin), toJphVec3(dir));
    JPH::RayCastResult hit;
    if (!impl_->physics->GetNarrowPhaseQuery().CastRay(jRay, hit))
        return false;

    const auto& lockIface = impl_->physics->GetBodyLockInterfaceNoLock();
    const JPH::Body* b = lockIface.TryGetBody(hit.mBodyID);
    outBodyId = (b != nullptr) ? static_cast<uint64_t>(b->GetUserData()) : 0;
    const JPH::RVec3 hp = jRay.GetPointOnRay(hit.mFraction);
    outHitPoint = {static_cast<float>(hp.GetX()), static_cast<float>(hp.GetY()), static_cast<float>(hp.GetZ())};
    outFraction = hit.mFraction;
    return true;
}

float JoltPhysicsWorld::computeOcclusionFactor(Vec3 listenerPos, Vec3 sourcePos) const
{
    const Vec3 delta = sourcePos - listenerPos;
    const float dist = delta.length();
    if (dist < 0.25f) return 0.0f;

    // Inset start/end slightly so source body itself doesn't self-occlude
    const Vec3 dir = delta * (1.0f / dist);
    const Ray3 ray{listenerPos + dir * 0.1f, dir};
    uint64_t hitBody = 0;
    Vec3 hitPt{};
    float frac = 1.0f;
    if (raycast(ray, dist - 0.35f, hitBody, hitPt, frac)) {
        if (frac < 0.98f)
            return 0.85f;
    }
    return 0.0f;
}

bool JoltPhysicsWorld::grabBody(const Ray3& ray, float maxDist, uint64_t& outGrabbedId)
{
    Vec3 hp{};
    float frac = 0.0f;
    if (!raycast(ray, maxDist, outGrabbedId, hp, frac))
        return false;
    auto it = impl_->bodyMap.find(outGrabbedId);
    if (it != impl_->bodyMap.end() && impl_->physics)
        impl_->physics->GetBodyInterface().ActivateBody(it->second);
    return outGrabbedId != 0;
}

void JoltPhysicsWorld::flickBody(uint64_t bodyId, Vec3 velocity)
{
    setBodyLinearVelocity(bodyId, velocity);
}

uint32_t JoltPhysicsWorld::bodyCount() const noexcept
{
    return impl_ ? static_cast<uint32_t>(impl_->bodyMap.size()) : 0u;
}

uint32_t JoltPhysicsWorld::jointCount() const noexcept
{
    return impl_ ? static_cast<uint32_t>(impl_->constraints.size()) : 0u;
}

} // namespace plugit::runtime
