#pragma once
#include "plugit/core/scene/PhysicsToAudioRing.h"
#include "plugit/core/scene/SceneGraphTypes.h"
#include "plugit/core/scene/SceneMath.h"
#include <array>
#include <memory>
#include <mutex>

namespace plugit::runtime {

class JoltPhysicsWorld;

// 30Hz headless spatial 3D audio solver (Doppler 343 u/s, Distance Attenuation,
// Binaural ITD/ILD, Jolt Occlusion Raycast, and Reverb Zone fade blending).
// Runs cleanly on PlugitAudioProcessor::timerCallback() even without an open UI.
class SpatialAudioEngine {
public:
    SpatialAudioEngine();

    void setSampleRate(double sampleRate) noexcept;
    void setListener(core::scene::Vec3 pos, core::scene::Vec3 forward, core::scene::Vec3 up) noexcept;

    void upsertSource(uint32_t slot, const core::scene::SpatialSoundDesc& desc);
    void upsertReverbZone(uint32_t zoneSlot, const core::scene::ReverbZoneDesc& zone);
    void clearScenes();

    void tick30Hz(float dtSec, const JoltPhysicsWorld* optionalPhysics = nullptr);

    [[nodiscard]] std::shared_ptr<core::scene::SpatialAudioStateBank> stateBank() const noexcept { return stateBank_; }
    [[nodiscard]] std::shared_ptr<core::scene::PhysicsToAudioRing<1024>> physicsRing() const noexcept { return physicsRing_; }
    [[nodiscard]] std::shared_ptr<core::scene::SceneInputStateBank> inputBank() const noexcept { return inputBank_; }

private:
    double sampleRate_ = 48000.0;
    core::scene::Vec3 listenerPos_{0.0f, 1.6f, 0.0f};
    core::scene::Vec3 listenerForward_{0.0f, 0.0f, -1.0f};
    core::scene::Vec3 listenerUp_{0.0f, 1.0f, 0.0f};

    std::mutex configMutex_;
    std::array<core::scene::SpatialSoundDesc, core::scene::SpatialAudioStateBank::kMaxSources> sources_{};
    std::array<bool, core::scene::SpatialAudioStateBank::kMaxSources> sourceActive_{};
    std::array<core::scene::ReverbZoneDesc, 8> reverbZones_{};
    std::array<bool, 8> reverbActive_{};

    std::shared_ptr<core::scene::SpatialAudioStateBank> stateBank_;
    std::shared_ptr<core::scene::PhysicsToAudioRing<1024>> physicsRing_;
    std::shared_ptr<core::scene::SceneInputStateBank> inputBank_;
};

} // namespace plugit::runtime
