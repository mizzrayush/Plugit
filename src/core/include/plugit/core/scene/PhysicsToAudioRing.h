#pragma once
#include "plugit/core/scene/SceneGraphTypes.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string_view>

namespace plugit::core::scene {

// Collision/joint event pushed by Jolt 60Hz world and consumed lock-free on audio sub-block boundaries.
struct PhysicsEventAtom {
    enum class Kind : uint8_t { Hit = 0, SensorEnter = 1, SensorExit = 2, JointLimit = 3 };
    Kind kind = Kind::Hit;
    uint64_t bodyIdA = 0;
    uint64_t bodyIdB = 0;
    float strength = 0.0f;
    float hitX = 0.0f;
    float hitY = 0.0f;
    float hitZ = 0.0f;
    float speed = 0.0f;
};

template <size_t Capacity = 1024>
class PhysicsToAudioRing {
    static_assert((Capacity & (Capacity - 1)) == 0, "Capacity must be power of two");

public:
    bool push(const PhysicsEventAtom& ev) noexcept
    {
        const uint64_t seq = writeSeq_.load(std::memory_order_relaxed);
        spmcRing_[seq & (Capacity - 1u)] = ev;
        writeSeq_.store(seq + 1u, std::memory_order_release);

        const size_t w = writePos_.load(std::memory_order_relaxed);
        const size_t next = (w + 1u) & (Capacity - 1u);
        if (next == readPos_.load(std::memory_order_acquire))
            return false;
        ring_[w] = ev;
        writePos_.store(next, std::memory_order_release);
        return true;
    }

    bool pop(PhysicsEventAtom& out) noexcept
    {
        const size_t r = readPos_.load(std::memory_order_relaxed);
        if (r == writePos_.load(std::memory_order_acquire))
            return false;
        out = ring_[r];
        readPos_.store((r + 1u) & (Capacity - 1u), std::memory_order_release);
        return true;
    }

    // Non-destructive SPMC cursor reader so multiple rigid-body nodes read the same
    // collision stream without stealing events from each other.
    bool readNextByCursor(uint64_t& cursor, PhysicsEventAtom& out) const noexcept
    {
        const uint64_t wSeq = writeSeq_.load(std::memory_order_acquire);
        if (cursor >= wSeq)
            return false;
        if (wSeq - cursor > static_cast<uint64_t>(Capacity - 1u))
            cursor = wSeq - static_cast<uint64_t>(Capacity - 1u);
        out = spmcRing_[cursor & (Capacity - 1u)];
        ++cursor;
        return true;
    }

    [[nodiscard]] uint64_t currentWriteSeq() const noexcept
    {
        return writeSeq_.load(std::memory_order_acquire);
    }

    void clear() noexcept
    {
        readPos_.store(writePos_.load(std::memory_order_acquire), std::memory_order_release);
    }

    [[nodiscard]] size_t approxAvailable() const noexcept
    {
        const size_t w = writePos_.load(std::memory_order_acquire);
        const size_t r = readPos_.load(std::memory_order_acquire);
        return (w - r) & (Capacity - 1u);
    }

private:
    std::array<PhysicsEventAtom, Capacity> ring_{};
    std::array<PhysicsEventAtom, Capacity> spmcRing_{};
    alignas(64) std::atomic<size_t> writePos_{0};
    alignas(64) std::atomic<size_t> readPos_{0};
    alignas(64) std::atomic<uint64_t> writeSeq_{0};
};

// Wait-free spatial 3D audio attenuation parameters published on 30Hz background timer (5.113 - 5.116).
struct SpatialSourceAudioParams {
    float gainL = 1.0f;
    float gainR = 1.0f;
    float airAbsorptionCutoffHz = 20000.0f;
    float dopplerRate = 1.0f;
    float occlusionGain = 1.0f;
    float itdSamplesL = 0.0f; // Up to ~32 samples @ 48kHz (~0.66 ms)
    float itdSamplesR = 0.0f;
    float reverbWet = 0.0f;
    float roomSize = 0.5f;
};

class SpatialAudioStateBank {
public:
    static constexpr size_t kMaxSources = 64;
    static constexpr size_t kMaxReverbZones = 8;

    SpatialAudioStateBank() noexcept
    {
        for (auto& z : zoneWet_)
            z.store(-1.0f, std::memory_order_relaxed);
    }

    void publishZoneWet(uint32_t zoneSlot, float wet) noexcept
    {
        if (zoneSlot < kMaxReverbZones)
            zoneWet_[zoneSlot].store(wet, std::memory_order_release);
    }

    [[nodiscard]] float readZoneWet(uint32_t zoneSlot) const noexcept
    {
        if (zoneSlot >= kMaxReverbZones) return -1.0f;
        return zoneWet_[zoneSlot].load(std::memory_order_acquire);
    }

    void publishSource(uint32_t slot, const SpatialSourceAudioParams& p) noexcept
    {
        if (slot >= kMaxSources) return;
        const size_t idx = slot;
        gainL_[idx].store(p.gainL, std::memory_order_relaxed);
        gainR_[idx].store(p.gainR, std::memory_order_relaxed);
        cutoff_[idx].store(p.airAbsorptionCutoffHz, std::memory_order_relaxed);
        doppler_[idx].store(p.dopplerRate, std::memory_order_relaxed);
        occlusion_[idx].store(p.occlusionGain, std::memory_order_relaxed);
        itdL_[idx].store(p.itdSamplesL, std::memory_order_relaxed);
        itdR_[idx].store(p.itdSamplesR, std::memory_order_relaxed);
        revWet_[idx].store(p.reverbWet, std::memory_order_relaxed);
        roomSize_[idx].store(p.roomSize, std::memory_order_release);
    }

    [[nodiscard]] SpatialSourceAudioParams readSource(uint32_t slot) const noexcept
    {
        SpatialSourceAudioParams out{};
        if (slot >= kMaxSources) return out;
        const size_t idx = slot;
        out.roomSize = roomSize_[idx].load(std::memory_order_acquire);
        out.gainL = gainL_[idx].load(std::memory_order_relaxed);
        out.gainR = gainR_[idx].load(std::memory_order_relaxed);
        out.airAbsorptionCutoffHz = cutoff_[idx].load(std::memory_order_relaxed);
        out.dopplerRate = doppler_[idx].load(std::memory_order_relaxed);
        out.occlusionGain = occlusion_[idx].load(std::memory_order_relaxed);
        out.itdSamplesL = itdL_[idx].load(std::memory_order_relaxed);
        out.itdSamplesR = itdR_[idx].load(std::memory_order_relaxed);
        out.reverbWet = revWet_[idx].load(std::memory_order_relaxed);
        return out;
    }

private:
    std::array<std::atomic<float>, kMaxSources> gainL_{};
    std::array<std::atomic<float>, kMaxSources> gainR_{};
    std::array<std::atomic<float>, kMaxSources> cutoff_{};
    std::array<std::atomic<float>, kMaxSources> doppler_{};
    std::array<std::atomic<float>, kMaxSources> occlusion_{};
    std::array<std::atomic<float>, kMaxSources> itdL_{};
    std::array<std::atomic<float>, kMaxSources> itdR_{};
    std::array<std::atomic<float>, kMaxSources> revWet_{};
    std::array<std::atomic<float>, kMaxSources> roomSize_{};
    std::array<std::atomic<float>, kMaxReverbZones> zoneWet_{};
};

// Pure spatial math helper (usable on 30Hz timer thread and headless Catch2 unit tests).
[[nodiscard]] inline SpatialSourceAudioParams computeSpatialAudioParams(
    const SpatialSoundDesc& src,
    Vec3 listenerPos,
    Vec3 listenerRight,
    Vec3 listenerForward,
    double sampleRate,
    bool rayOccluded,
    float roomReverbWet = 0.0f,
    float roomSize = 0.5f) noexcept
{
    SpatialSourceAudioParams out{};
    const Vec3 delta = src.position - listenerPos;
    const float dist = std::max(0.05f, delta.length());
    const float clampedDist = std::clamp(dist, std::max(0.05f, src.minDistance), std::max(src.minDistance + 0.1f, src.maxDistance));
    const float atten = std::pow(std::max(0.05f, src.minDistance) / clampedDist, std::clamp(src.rolloff, 0.25f, 3.0f));

    const Vec3 dir = delta.normalized();
    const float panCos = std::clamp(Vec3::dot(dir, listenerRight.normalized()), -1.0f, 1.0f);
    const float frontCos = std::clamp(Vec3::dot(dir, listenerForward.normalized()), -1.0f, 1.0f);

    if (src.headphonesBinaural) {
        // Woodworth ITD <= ~0.66 ms + interaural head-shadow ILD + mild pinna front/back cue
        constexpr float kHeadRadiusMeters = 0.0875f;
        constexpr float kSpeedOfSound = 343.0f;
        const float sinTheta = std::abs(panCos);
        const float theta = std::asin(sinTheta);
        const float itdSec = (kHeadRadiusMeters / kSpeedOfSound) * (theta + sinTheta);
        const float itdSamples = itdSec * static_cast<float>(std::max(8000.0, sampleRate));
        if (panCos >= 0.0f) {
            out.itdSamplesL = itdSamples;
            out.itdSamplesR = 0.0f;
        } else {
            out.itdSamplesL = 0.0f;
            out.itdSamplesR = itdSamples;
        }
        const float shadow = 0.35f + 0.65f * (1.0f - sinTheta);
        const float backPinna = (frontCos < 0.0f) ? 0.88f : 1.0f;
        out.gainL = atten * ((panCos >= 0.0f) ? shadow : 1.0f) * backPinna;
        out.gainR = atten * ((panCos <= 0.0f) ? shadow : 1.0f) * backPinna;
    } else {
        const float theta = (panCos + 1.0f) * 0.25f * kPiF;
        out.gainL = atten * std::cos(theta);
        out.gainR = atten * std::sin(theta);
    }

    if (src.dopplerEnabled) {
        constexpr float cSound = 343.0f;
        const float vRadial = Vec3::dot(src.velocity, dir); // + when moving away -> lower pitch
        out.dopplerRate = std::clamp(cSound / std::max(40.0f, cSound + vRadial), 0.25f, 4.0f);
    }
    out.occlusionGain = (src.occlusionRaycast && rayOccluded) ? 0.22f : 1.0f;
    const float distFrac = std::clamp((dist - src.minDistance) / std::max(1.0f, src.maxDistance - src.minDistance), 0.0f, 1.0f);
    out.airAbsorptionCutoffHz = (src.occlusionRaycast && rayOccluded)
        ? 1400.0f
        : (20000.0f - 14500.0f * distFrac);
    out.reverbWet = std::clamp(roomReverbWet, 0.0f, 1.0f);
    out.roomSize = std::clamp(roomSize, 0.05f, 1.0f);
    return out;
}

struct GamepadSnapshot {
    bool connected = false;
    float leftX = 0.0f, leftY = 0.0f;
    float rightX = 0.0f, rightY = 0.0f;
    float leftTrigger = 0.0f, rightTrigger = 0.0f;
    uint32_t buttonMask = 0;
};

struct FixedLabelLine {
    std::array<char, 96> text{};
};

// Shared lock-free interaction & telemetry snapshot between Perform UI, Scene Nodes, Script, and Audio (5.76 - 5.122).
class SceneInputStateBank {
public:
    SceneInputStateBank()
    {
        for (auto& z : zoneValues_) z.store(0.5f, std::memory_order_relaxed);
        for (auto& x : zonePosX_) x.store(0.5f, std::memory_order_relaxed);
        for (auto& y : zonePosY_) y.store(0.5f, std::memory_order_relaxed);
        for (auto& p : zonePressed_) p.store(0u, std::memory_order_relaxed);
    }

    void setZoneState(uint32_t idx, float val, float posX, float posY) noexcept
    {
        if (idx >= kMaxSceneZones) return;
        zoneValues_[idx].store(val, std::memory_order_relaxed);
        zonePosX_[idx].store(posX, std::memory_order_relaxed);
        zonePosY_[idx].store(posY, std::memory_order_release);
    }

    void setZonePressed(uint32_t idx, bool down) noexcept
    {
        if (idx >= kMaxSceneZones) return;
        zonePressed_[idx].store(down ? 1u : 0u, std::memory_order_release);
    }

    [[nodiscard]] float zoneValue(uint32_t idx) const noexcept
    {
        return idx < kMaxSceneZones ? zoneValues_[idx].load(std::memory_order_acquire) : 0.0f;
    }

    [[nodiscard]] float zonePosX(uint32_t idx) const noexcept
    {
        return idx < kMaxSceneZones ? zonePosX_[idx].load(std::memory_order_acquire) : 0.5f;
    }

    [[nodiscard]] float zonePosY(uint32_t idx) const noexcept
    {
        return idx < kMaxSceneZones ? zonePosY_[idx].load(std::memory_order_acquire) : 0.5f;
    }

    [[nodiscard]] bool zonePressed(uint32_t idx) const noexcept
    {
        return idx < kMaxSceneZones ? (zonePressed_[idx].load(std::memory_order_acquire) != 0u) : false;
    }

    void setMouseState(float normX, float normY, bool down, float wheelDelta) noexcept
    {
        mouseX_.store(normX, std::memory_order_relaxed);
        mouseY_.store(normY, std::memory_order_relaxed);
        mouseDown_.store(down ? 1.0f : 0.0f, std::memory_order_relaxed);
        mouseWheel_.store(wheelDelta, std::memory_order_release);
    }

    [[nodiscard]] float mouseX() const noexcept { return mouseX_.load(std::memory_order_relaxed); }
    [[nodiscard]] float mouseY() const noexcept { return mouseY_.load(std::memory_order_relaxed); }
    [[nodiscard]] float mouseDown() const noexcept { return mouseDown_.load(std::memory_order_relaxed); }
    [[nodiscard]] float mouseWheel() const noexcept { return mouseWheel_.load(std::memory_order_relaxed); }

    void setCvParam(uint32_t idx, float v) noexcept
    {
        if (idx < kMaxSceneCvParams) cvParams_[idx].store(v, std::memory_order_relaxed);
    }

    [[nodiscard]] float cvParam(uint32_t idx) const noexcept
    {
        return idx < kMaxSceneCvParams ? cvParams_[idx].load(std::memory_order_relaxed) : 0.0f;
    }

    void setKeyDown(uint8_t keyCode, bool down) noexcept
    {
        const uint32_t wordIdx = static_cast<uint32_t>(keyCode) >> 6u;
        const uint64_t bit = 1ULL << (static_cast<uint32_t>(keyCode) & 63u);
        if (down) keyBits_[wordIdx].fetch_or(bit, std::memory_order_relaxed);
        else      keyBits_[wordIdx].fetch_and(~bit, std::memory_order_relaxed);
    }

    [[nodiscard]] bool isKeyDown(uint8_t keyCode) const noexcept
    {
        const uint32_t wordIdx = static_cast<uint32_t>(keyCode) >> 6u;
        const uint64_t bit = 1ULL << (static_cast<uint32_t>(keyCode) & 63u);
        return (keyBits_[wordIdx].load(std::memory_order_relaxed) & bit) != 0ULL;
    }

    void setSceneLabel(uint32_t idx, std::string_view text) noexcept
    {
        if (idx >= kMaxSceneLabels) return;
        auto& slot = labels_[idx];
        const size_t n = std::min(text.size(), slot.text.size() - 1);
        std::memcpy(slot.text.data(), text.data(), n);
        slot.text[n] = '\0';
    }

    [[nodiscard]] std::string_view sceneLabel(uint32_t idx) const noexcept
    {
        if (idx >= kMaxSceneLabels) return {};
        return std::string_view(labels_[idx].text.data());
    }

    std::array<GamepadSnapshot, 4> gamepads{};

private:
    std::array<std::atomic<float>, kMaxSceneZones> zoneValues_{};
    std::array<std::atomic<float>, kMaxSceneZones> zonePosX_{};
    std::array<std::atomic<float>, kMaxSceneZones> zonePosY_{};
    std::array<std::atomic<uint8_t>, kMaxSceneZones> zonePressed_{};
    std::array<std::atomic<float>, kMaxSceneCvParams> cvParams_{};
    std::array<std::atomic<uint64_t>, 4> keyBits_{};
    std::array<FixedLabelLine, kMaxSceneLabels> labels_{};
    std::atomic<float> mouseX_{0.5f};
    std::atomic<float> mouseY_{0.5f};
    std::atomic<float> mouseDown_{0.0f};
    std::atomic<float> mouseWheel_{0.0f};
};

} // namespace plugit::core::scene
