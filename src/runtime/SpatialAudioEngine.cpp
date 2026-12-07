#include "plugit/runtime/SpatialAudioEngine.h"
#include "plugit/runtime/JoltPhysicsWorld.h"
#include <algorithm>
#include <cmath>

namespace plugit::runtime {

using namespace plugit::core::scene;

SpatialAudioEngine::SpatialAudioEngine()
    : stateBank_(std::make_shared<SpatialAudioStateBank>())
    , physicsRing_(std::make_shared<PhysicsToAudioRing<1024>>())
    , inputBank_(std::make_shared<SceneInputStateBank>())
{
    for (uint32_t i = 0; i < SpatialAudioStateBank::kMaxSources; ++i) {
        sources_[i].sourceSlot = i;
        stateBank_->publishSource(i, SpatialSourceAudioParams{});
    }
}

void SpatialAudioEngine::setSampleRate(double sampleRate) noexcept
{
    sampleRate_ = std::max(8000.0, sampleRate);
}

void SpatialAudioEngine::setListener(Vec3 pos, Vec3 forward, Vec3 up) noexcept
{
    std::lock_guard<std::mutex> lock(configMutex_);
    listenerPos_ = pos;
    listenerForward_ = (forward.lengthSq() > 1.0e-5f) ? forward.normalized() : Vec3{0.0f, 0.0f, -1.0f};
    listenerUp_ = (up.lengthSq() > 1.0e-5f) ? up.normalized() : Vec3{0.0f, 1.0f, 0.0f};
}

void SpatialAudioEngine::upsertSource(uint32_t slot, const SpatialSoundDesc& desc)
{
    if (slot >= SpatialAudioStateBank::kMaxSources) return;
    std::lock_guard<std::mutex> lock(configMutex_);
    sources_[slot] = desc;
    sources_[slot].sourceSlot = slot;
    sourceActive_[slot] = true;
}

void SpatialAudioEngine::upsertReverbZone(uint32_t zoneSlot, const ReverbZoneDesc& zone)
{
    if (zoneSlot >= reverbZones_.size()) return;
    std::lock_guard<std::mutex> lock(configMutex_);
    reverbZones_[zoneSlot] = zone;
    reverbZones_[zoneSlot].zoneSlot = zoneSlot;
    reverbActive_[zoneSlot] = true;
}

void SpatialAudioEngine::clearScenes()
{
    std::lock_guard<std::mutex> lock(configMutex_);
    sourceActive_.fill(false);
    reverbActive_.fill(false);
}

void SpatialAudioEngine::tick30Hz(float, const JoltPhysicsWorld* optionalPhysics)
{
    Vec3 lPos{}, lFwd{}, lUp{};
    std::array<SpatialSoundDesc, SpatialAudioStateBank::kMaxSources> srcCopy{};
    std::array<bool, SpatialAudioStateBank::kMaxSources> srcActiveCopy{};
    std::array<ReverbZoneDesc, 8> zoneCopy{};
    std::array<bool, 8> zoneActiveCopy{};

    {
        std::lock_guard<std::mutex> lock(configMutex_);
        lPos = listenerPos_;
        lFwd = listenerForward_;
        lUp = listenerUp_;
        srcCopy = sources_;
        srcActiveCopy = sourceActive_;
        zoneCopy = reverbZones_;
        zoneActiveCopy = reverbActive_;
    }

    Vec3 lRight = Vec3::cross(lFwd, lUp).normalized();
    if (lRight.lengthSq() < 1.0e-5f) lRight = {1.0f, 0.0f, 0.0f};

    // Compute ambient ReverbZone blend at listener position (5.115) & publish per-zone wet levels
    float roomWet = 0.0f;
    float roomSize = 0.5f;
    for (size_t z = 0; z < zoneCopy.size(); ++z) {
        if (!zoneActiveCopy[z]) {
            stateBank_->publishZoneWet(static_cast<uint32_t>(z), -1.0f);
            continue;
        }
        const auto& rz = zoneCopy[z];
        float d = 0.0f;
        if (rz.isSphere) {
            d = (lPos - rz.center).length() - rz.radius;
        } else {
            const Vec3 q{
                std::max(0.0f, std::abs(lPos.x - rz.center.x) - rz.halfExtents.x),
                std::max(0.0f, std::abs(lPos.y - rz.center.y) - rz.halfExtents.y),
                std::max(0.0f, std::abs(lPos.z - rz.center.z) - rz.halfExtents.z),
            };
            d = q.length();
        }
        const float fade = std::max(0.05f, rz.fadeDistance);
        const float weight = (d <= 0.0f) ? 1.0f : std::clamp(1.0f - (d / fade), 0.0f, 1.0f);
        const float zWet = rz.wetLevel * weight;
        stateBank_->publishZoneWet(static_cast<uint32_t>(z), zWet);
        if (weight > 0.0f && zWet > roomWet) {
            roomWet = zWet;
            roomSize = rz.roomSize;
        }
    }

    for (uint32_t i = 0; i < SpatialAudioStateBank::kMaxSources; ++i) {
        if (!srcActiveCopy[i]) continue;
        bool occluded = false;
        if (optionalPhysics != nullptr && srcCopy[i].occlusionRaycast) {
            occluded = (optionalPhysics->computeOcclusionFactor(lPos, srcCopy[i].position) > 0.35f);
        }
        const auto params = computeSpatialAudioParams(
            srcCopy[i], lPos, lRight, lFwd, sampleRate_, occluded, roomWet, roomSize);
        stateBank_->publishSource(i, params);
    }
}

} // namespace plugit::runtime
