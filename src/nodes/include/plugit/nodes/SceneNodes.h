#pragma once
#include "plugit/core/NodeProcessor.h"
#include "plugit/core/scene/PhysicsToAudioRing.h"
#include "plugit/core/scene/SceneGraphTypes.h"
#include <atomic>
#include <memory>
#include <string>

namespace plugit::core::scene {
struct MeshData;
class SceneScriptWorker;
}

namespace plugit::nodes {

// Pure C++20 base helper for typed 2D/3D/Physics/Spatial/Game Scene nodes (zero JUCE dependency).
// Audio-thread methods remain strictly lock-free and allocation-free.
class SceneGraphNodeBase : public core::NodeProcessor {
public:
    ~SceneGraphNodeBase() override = default;

    [[nodiscard]] std::shared_ptr<core::scene::SceneInputStateBank> sharedSceneBank() const noexcept
    {
        return sharedInputBank_;
    }
    void setSharedSceneBank(std::shared_ptr<core::scene::SceneInputStateBank> bank) noexcept
    {
        sharedInputBank_ = std::move(bank);
    }
    [[nodiscard]] std::shared_ptr<core::scene::PhysicsToAudioRing<1024>> sharedPhysicsRing() const noexcept
    {
        return sharedPhysicsRing_;
    }
    void setSharedPhysicsRing(std::shared_ptr<core::scene::PhysicsToAudioRing<1024>> ring) noexcept
    {
        sharedPhysicsRing_ = std::move(ring);
    }
    [[nodiscard]] std::shared_ptr<core::scene::SpatialAudioStateBank> sharedSpatialBank() const noexcept
    {
        return sharedSpatialBank_;
    }
    void setSharedSpatialBank(std::shared_ptr<core::scene::SpatialAudioStateBank> bank) noexcept
    {
        sharedSpatialBank_ = std::move(bank);
    }

    [[nodiscard]] virtual const core::scene::SceneConfigDesc* asSceneConfig() const noexcept { return nullptr; }
    [[nodiscard]] virtual const core::scene::ZoneDesc* asZoneDesc() const noexcept { return nullptr; }
    [[nodiscard]] virtual const core::scene::Scene2DNodeDesc* asScene2DDesc() const noexcept { return nullptr; }
    [[nodiscard]] virtual const core::scene::SceneControlDesc* asSceneControlDesc() const noexcept { return nullptr; }
    [[nodiscard]] virtual const core::scene::PbrMaterialDesc* asPbrMaterial() const noexcept { return nullptr; }
    [[nodiscard]] virtual const core::scene::SurfaceProgramDesc* asSurfaceProgram() const noexcept { return nullptr; }
    [[nodiscard]] virtual const core::scene::Light3DDesc* asLight3D() const noexcept { return nullptr; }
    [[nodiscard]] virtual const core::scene::SkyDesc* asSky() const noexcept { return nullptr; }
    [[nodiscard]] virtual const core::scene::FogDesc* asFog() const noexcept { return nullptr; }
    [[nodiscard]] virtual const core::scene::PostProcess3DDesc* asPostProcess3D() const noexcept { return nullptr; }
    [[nodiscard]] virtual const core::scene::Camera3DDesc* asCamera3D() const noexcept { return nullptr; }
    [[nodiscard]] virtual const core::scene::MeshData* asLoadedMesh() const noexcept { return nullptr; }
    [[nodiscard]] virtual const core::scene::CloneArrayDesc* asCloneArray() const noexcept { return nullptr; }
    [[nodiscard]] virtual const core::scene::ParticleEmitterDesc* asParticleEmitter() const noexcept { return nullptr; }
    [[nodiscard]] virtual const core::scene::PhysicsBodyDesc* asPhysicsBody() const noexcept { return nullptr; }
    [[nodiscard]] virtual const core::scene::PhysicsJointDesc* asPhysicsJoint() const noexcept { return nullptr; }
    [[nodiscard]] virtual const core::scene::SpatialSoundDesc* asSpatialSound() const noexcept { return nullptr; }
    [[nodiscard]] virtual const core::scene::ReverbZoneDesc* asReverbZone() const noexcept { return nullptr; }
    [[nodiscard]] virtual const core::scene::World2DDesc* asWorld2D() const noexcept { return nullptr; }
    [[nodiscard]] virtual const core::scene::Sprite2DDesc* asSprite2D() const noexcept { return nullptr; }
    [[nodiscard]] virtual const core::scene::World3DBlockMapDesc* asWorld3DBlockMap() const noexcept { return nullptr; }
    [[nodiscard]] virtual const core::scene::Control3DDesc* asControl3D() const noexcept { return nullptr; }
    [[nodiscard]] virtual const core::scene::Jack3DDesc* asJack3D() const noexcept { return nullptr; }
    [[nodiscard]] virtual const core::scene::Cable3DDesc* asCable3D() const noexcept { return nullptr; }
    [[nodiscard]] virtual float liveSignalLevel() const noexcept { return 0.0f; }
    [[nodiscard]] virtual core::scene::SceneScriptWorker* asScriptWorker() noexcept { return nullptr; }
    [[nodiscard]] virtual uint32_t consumePendingBurst() noexcept { return 0; }
    virtual void setRuntimeBodyId(uint64_t) noexcept {}
    [[nodiscard]] virtual float consumePendingImpulse() noexcept { return 0.0f; }
    [[nodiscard]] virtual float liveCvModulation(int /*slot*/) const noexcept { return 0.0f; }
    virtual void publishGameState(float /*score*/, uint32_t /*eventBits*/) noexcept {}
    virtual void applyPendingUiUpdates() {}
    [[nodiscard]] virtual std::string lastCompileDiagnostic() const { return {}; }

protected:
    std::shared_ptr<core::scene::SceneInputStateBank> sharedInputBank_{
        std::make_shared<core::scene::SceneInputStateBank>()
    };
    std::shared_ptr<core::scene::PhysicsToAudioRing<1024>> sharedPhysicsRing_{
        std::make_shared<core::scene::PhysicsToAudioRing<1024>>()
    };
    std::shared_ptr<core::scene::SpatialAudioStateBank> sharedSpatialBank_{
        std::make_shared<core::scene::SpatialAudioStateBank>()
    };
};

} // namespace plugit::nodes
