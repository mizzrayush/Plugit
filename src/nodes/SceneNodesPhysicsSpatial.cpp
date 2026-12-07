#include "plugit/nodes/SceneNodes.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/SelectiveNodes.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <vector>

namespace plugit::nodes {
namespace {

inline void emitPhysData(core::PortView& dst, core::DataAtom::Kind kind, double val) noexcept
{
    if (dst.dataCount != nullptr && !dst.dataEvents.empty()) {
        dst.dataEvents[0] = core::DataAtom{kind, val, 0u};
        *dst.dataCount = 1;
    }
}

// 1. scene3d.physics — Global Jolt Physics Simulation Settings (5.108, 5.112)
class Scene3DPhysicsNode final : public SceneGraphNodeBase {
public:
    const char* getTypeId() const noexcept override { return "scene3d.physics"; }
    std::span<const core::PortDescriptor> getPorts() const noexcept override
    {
        static constexpr core::PortDescriptor kP[] = {
            {"resetTrig", core::SignalType::Data,        false},
            {"worldOut",  core::SignalType::SceneObject, true},
        };
        return kP;
    }
    std::span<const core::ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr core::ParameterDescriptor kP[] = {
            {"gravity",   "Gravity Y",   -30.0f, 30.0f, -9.81f, 1.0f, "m/s2"},
            {"tempoSync", "Tempo Sync",    0.0f,  1.0f,  0.0f,  1.0f, "", "Off|On", 1.0f},
            {"bounce",    "Restitution",   0.0f,  1.0f,  0.45f, 1.0f, ""},
        };
        return kP;
    }
    void prepare(double, size_t) override {}
    void reset() noexcept override {}
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) gravityY_.store(std::clamp(v, -30.0f, 30.0f), std::memory_order_relaxed);
        else if (idx == 1) tempoSync_.store(v >= 0.5f, std::memory_order_relaxed);
        else if (idx == 2) bounce_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
    }
    void processSubBlock(const core::ProcessContext&, std::span<const core::PortView>, std::span<core::PortView> outputs) noexcept override
    {
        emitPhysData(outputs[0], core::DataAtom::Kind::Float, static_cast<double>(gravityY_.load(std::memory_order_relaxed)));
    }

private:
    std::atomic<float> gravityY_{-9.81f};
    std::atomic<bool> tempoSync_{false};
    std::atomic<float> bounce_{0.45f};
};

// 2. scene3d.body — RigidBody + Lock-Free PhysicsToAudioRing Collision CV/Bang Output (5.108, 5.111)
class Scene3DBodyNode final : public SceneGraphNodeBase {
public:
    Scene3DBodyNode()
    {
        desc_.bodyId = 1;
        desc_.motion = core::scene::PhysicsBodyMotion::Dynamic;
        desc_.colliderShape = core::scene::Shape3DKind::Sphere;
    }
    const char* getTypeId() const noexcept override { return "scene3d.body"; }
    std::span<const core::PortDescriptor> getPorts() const noexcept override
    {
        static constexpr core::PortDescriptor kP[] = {
            {"shapeIn",   core::SignalType::SceneObject, false},
            {"impulseIn", core::SignalType::CV,          false},
            {"bodyOut",   core::SignalType::SceneObject, true},
            {"hitGate",   core::SignalType::CV,          true},
            {"impact",    core::SignalType::CV,          true},
            {"hitY",      core::SignalType::CV,          true},
            {"hitBang",   core::SignalType::Data,        true},
        };
        return kP;
    }
    std::span<const core::ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr core::ParameterDescriptor kP[] = {
            {"bodyId",   "Body ID",    1.0f, 1024.0f, 1.0f, 1.0f, "", "", 1.0f},
            {"motion",   "Motion",     0.0f,    2.0f, 1.0f, 1.0f, "", "Static|Dynamic|Kinematic", 1.0f},
            {"shape",    "Shape",      0.0f,    6.0f, 1.0f, 1.0f, "", "Box|Sphere|Cylinder|Cone|Torus|Plane|Mirror", 1.0f},
            {"mass",     "Mass",       0.1f,  100.0f, 1.0f, 1.0f, "kg"},
            {"bounce",   "Bounce",     0.0f,    1.0f, 0.5f, 1.0f, ""},
            {"friction", "Friction",   0.0f,    1.5f, 0.45f, 1.0f, ""},
            {"fastCcd",  "Fast CCD",   0.0f,    1.0f, 0.0f, 1.0f, "", "Off|On", 1.0f},
            {"upright",  "KeepUpright",0.0f,    1.0f, 0.0f, 1.0f, "", "Off|On", 1.0f},
        };
        return kP;
    }
    void prepare(double, size_t) override { reset(); }
    void reset() noexcept override
    {
        gateHold_ = 0;
        lastImpact_ = 0.0f;
        lastY_ = 0.0f;
        prevImpulseIn_ = 0.0f;
        pendingImpulse_.store(0.0f, std::memory_order_relaxed);
        readCursor_ = 0;
    }
    void setRuntimeBodyId(uint64_t bodyId) noexcept override
    {
        runtimeBodyId_.store(bodyId, std::memory_order_relaxed);
    }
    [[nodiscard]] float consumePendingImpulse() noexcept override
    {
        return pendingImpulse_.exchange(0.0f, std::memory_order_relaxed);
    }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) desc_.bodyId = static_cast<uint64_t>(std::max(1.0f, std::round(v)));
        else if (idx == 1) desc_.motion = static_cast<core::scene::PhysicsBodyMotion>(std::clamp(static_cast<int>(v), 0, 2));
        else if (idx == 2) desc_.colliderShape = static_cast<core::scene::Shape3DKind>(std::clamp(static_cast<int>(v), 0, 6));
        else if (idx == 3) desc_.mass = std::max(0.05f, v);
        else if (idx == 4) desc_.restitution = std::clamp(v, 0.0f, 1.0f);
        else if (idx == 5) desc_.friction = std::clamp(v, 0.0f, 1.5f);
        else if (idx == 6) desc_.fastCcd = (v >= 0.5f);
        else if (idx == 7) desc_.keepUpright = (v >= 0.5f);
    }
    [[nodiscard]] const core::scene::PhysicsBodyDesc* asPhysicsBody() const noexcept override { return &desc_; }

    void processSubBlock(const core::ProcessContext& ctx, std::span<const core::PortView> inputs, std::span<core::PortView> outputs) noexcept override
    {
        const uint64_t rtId = runtimeBodyId_.load(std::memory_order_relaxed);
        const uint64_t targetBodyId = (rtId != 0) ? rtId : desc_.bodyId;
        emitPhysData(outputs[0], core::DataAtom::Kind::Float, static_cast<double>(targetBodyId));

        if (inputs.size() > 1u && !inputs[1].audioOrCv.empty()) {
            const float imp = inputs[1].audioOrCv[0];
            if (std::isfinite(imp) && imp > 0.25f && prevImpulseIn_ <= 0.25f)
                pendingImpulse_.store(imp, std::memory_order_relaxed);
            prevImpulseIn_ = std::isfinite(imp) ? imp : 0.0f;
        }

        bool triggered = false;
        if (sharedPhysicsRing_ != nullptr) {
            core::scene::PhysicsEventAtom ev{};
            for (int k = 0; k < 32 && sharedPhysicsRing_->readNextByCursor(readCursor_, ev); ++k) {
                if (ev.bodyIdA == targetBodyId || ev.bodyIdB == targetBodyId) {
                    lastImpact_ = ev.strength;
                    lastY_ = ev.hitY;
                    gateHold_ = 256;
                    triggered = true;
                }
            }
        }
        if (triggered) {
            emitPhysData(outputs[4], core::DataAtom::Kind::Bang, static_cast<double>(lastImpact_));
        } else if (outputs.size() > 4u && outputs[4].dataCount != nullptr) {
            *outputs[4].dataCount = 0;
        }

        const size_t n = std::min(ctx.numSamples, core::kSubBlockSize);
        for (size_t s = 0; s < n; ++s) {
            const float g = (gateHold_ > 0) ? 1.0f : 0.0f;
            if (gateHold_ > 0) --gateHold_;
            outputs[1].audioOrCv[s] = g;
            outputs[2].audioOrCv[s] = lastImpact_;
            outputs[3].audioOrCv[s] = lastY_;
        }
    }

private:
    core::scene::PhysicsBodyDesc desc_{};
    std::atomic<uint64_t> runtimeBodyId_{0};
    uint64_t readCursor_ = 0;
    std::atomic<float> pendingImpulse_{0.0f};
    float prevImpulseIn_ = 0.0f;
    int gateHold_ = 0;
    float lastImpact_ = 0.0f;
    float lastY_ = 0.0f;
};

// 3. scene3d.joint — 6 Jolt Constraints (Hinge/Spring/Rope/Ball/Fixed/Slider) (5.109)
class Scene3DJointNode final : public SceneGraphNodeBase {
public:
    const char* getTypeId() const noexcept override { return "scene3d.joint"; }
    std::span<const core::PortDescriptor> getPorts() const noexcept override
    {
        static constexpr core::PortDescriptor kP[] = {
            {"bodyA",    core::SignalType::SceneObject, false},
            {"bodyB",    core::SignalType::SceneObject, false},
            {"jointOut", core::SignalType::SceneObject, true},
        };
        return kP;
    }
    std::span<const core::ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr core::ParameterDescriptor kP[] = {
            {"kind",       "Joint Type",  0.0f,  5.0f, 0.0f, 1.0f, "", "Hinge|Spring|Rope|Ball|Fixed|Slider", 1.0f},
            {"stiffness",  "Stiffness",   0.5f, 200.0f, 40.0f, 1.0f, ""},
            {"damping",    "Damping",     0.0f, 20.0f, 1.2f, 1.0f, ""},
            {"restLength", "Rest Length", 0.1f, 20.0f, 1.5f, 1.0f, "m"},
            {"motorVel",   "Motor Vel",  -20.0f, 20.0f, 0.0f, 1.0f, "rad/s"},
        };
        return kP;
    }
    void prepare(double, size_t) override {}
    void reset() noexcept override {}
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) desc_.kind = static_cast<core::scene::PhysicsJointKind>(std::clamp(static_cast<int>(v), 0, 5));
        else if (idx == 1) desc_.stiffness = std::max(0.5f, v);
        else if (idx == 2) desc_.damping = std::max(0.0f, v);
        else if (idx == 3) desc_.restLength = std::max(0.1f, v);
        else if (idx == 4) desc_.motorVelocity = v;
    }
    [[nodiscard]] const core::scene::PhysicsJointDesc* asPhysicsJoint() const noexcept override { return &desc_; }
    void processSubBlock(const core::ProcessContext&, std::span<const core::PortView>, std::span<core::PortView> outputs) noexcept override
    {
        emitPhysData(outputs[0], core::DataAtom::Kind::Float, static_cast<double>(static_cast<int>(desc_.kind)));
    }

private:
    core::scene::PhysicsJointDesc desc_{};
};

// 4. scene3d.sound — Real-Time Spatial 3D Audio DSP (Doppler + Distance + Binaural ITD/ILD + Occlusion LPF) (5.113-5.116)
class Scene3DSoundNode final : public SceneGraphNodeBase {
public:
    Scene3DSoundNode()
    {
        delayLine_.assign(kDelayLen, 0.0f);
    }

    const char* getTypeId() const noexcept override { return "scene3d.sound"; }
    std::span<const core::PortDescriptor> getPorts() const noexcept override
    {
        static constexpr core::PortDescriptor kP[] = {
            {"audioIn", core::SignalType::Audio,       false},
            {"outL",    core::SignalType::Audio,       true},
            {"outR",    core::SignalType::Audio,       true},
            {"objOut",  core::SignalType::SceneObject, true},
        };
        return kP;
    }
    std::span<const core::ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr core::ParameterDescriptor kP[] = {
            {"slot",     "Source Slot", 0.0f,  63.0f,  0.0f, 1.0f, "", "", 1.0f},
            {"posX",     "Pos X",     -50.0f,  50.0f,  0.0f, 1.0f, "m"},
            {"posY",     "Pos Y",     -50.0f,  50.0f,  1.0f, 1.0f, "m"},
            {"posZ",     "Pos Z",     -50.0f,  50.0f, -2.0f, 1.0f, "m"},
            {"minDist",  "Min Dist",    0.1f,  20.0f,  1.0f, 1.0f, "m"},
            {"maxDist",  "Max Dist",    1.0f, 150.0f, 40.0f, 1.0f, "m"},
            {"binaural", "Binaural",    0.0f,   1.0f,  1.0f, 1.0f, "", "Stereo|Binaural", 1.0f},
            {"doppler",  "Doppler",     0.0f,   1.0f,  1.0f, 1.0f, "", "Off|On", 1.0f},
        };
        return kP;
    }

    void prepare(double sampleRate, size_t) override
    {
        sampleRate_ = std::max(8000.0, sampleRate);
        if (delayLine_.size() != kDelayLen)
            delayLine_.assign(kDelayLen, 0.0f);
        reset();
    }

    void reset() noexcept override
    {
        std::fill(delayLine_.begin(), delayLine_.end(), 0.0f);
        writePos_ = 0;
        dopplerLag_ = 64.0f;
        lpfState_ = 0.0f;
    }

    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) desc_.sourceSlot = static_cast<uint32_t>(std::clamp(static_cast<int>(v), 0, 63));
        else if (idx == 1) desc_.position.x = v;
        else if (idx == 2) desc_.position.y = v;
        else if (idx == 3) desc_.position.z = v;
        else if (idx == 4) desc_.minDistance = std::max(0.05f, v);
        else if (idx == 5) desc_.maxDistance = std::max(0.5f, v);
        else if (idx == 6) desc_.headphonesBinaural = (v >= 0.5f);
        else if (idx == 7) desc_.dopplerEnabled = (v >= 0.5f);
    }

    [[nodiscard]] const core::scene::SpatialSoundDesc* asSpatialSound() const noexcept override { return &desc_; }

    void processSubBlock(const core::ProcessContext& ctx, std::span<const core::PortView> inputs, std::span<core::PortView> outputs) noexcept override
    {
        emitPhysData(outputs[2], core::DataAtom::Kind::Float, static_cast<double>(desc_.sourceSlot));
        const size_t n = std::min(ctx.numSamples, core::kSubBlockSize);
        const core::scene::SpatialSourceAudioParams sp = (sharedSpatialBank_ != nullptr)
            ? sharedSpatialBank_->readSource(desc_.sourceSlot)
            : core::scene::SpatialSourceAudioParams{};

        // 1-pole occlusion / air absorption lowpass coefficient
        const float fc = std::clamp(sp.airAbsorptionCutoffHz, 200.0f, static_cast<float>(sampleRate_ * 0.45));
        const float lpAlpha = 1.0f - std::exp(-core::scene::kTauF * fc / static_cast<float>(sampleRate_));
        const float targetLag = std::clamp(64.0f + (1.0f - sp.dopplerRate) * 256.0f, 4.0f, 1800.0f);

        auto readDelay = [&](float lagSamples) noexcept -> float {
            const float fIdx = static_cast<float>(writePos_) - std::clamp(lagSamples, 1.0f, static_cast<float>(kDelayLen - 4));
            const float wrapped = std::fmod(fIdx + static_cast<float>(kDelayLen * 4), static_cast<float>(kDelayLen));
            const size_t i0 = static_cast<size_t>(wrapped) % kDelayLen;
            const size_t i1 = (i0 + 1u) % kDelayLen;
            const float frac = wrapped - std::floor(wrapped);
            return delayLine_[i0] + (delayLine_[i1] - delayLine_[i0]) * frac;
        };

        for (size_t s = 0; s < n; ++s) {
            const float x = inputs[0].audioOrCv[s];
            lpfState_ += lpAlpha * (x - lpfState_);
            delayLine_[writePos_] = lpfState_;

            dopplerLag_ += 0.02f * (targetLag - dopplerLag_);
            const float sigL = readDelay(dopplerLag_ + sp.itdSamplesL) * sp.gainL * sp.occlusionGain;
            const float sigR = readDelay(dopplerLag_ + sp.itdSamplesR) * sp.gainR * sp.occlusionGain;

            outputs[0].audioOrCv[s] = std::isfinite(sigL) ? sigL : 0.0f;
            outputs[1].audioOrCv[s] = std::isfinite(sigR) ? sigR : 0.0f;
            writePos_ = (writePos_ + 1u) % kDelayLen;
        }
    }

private:
    static constexpr size_t kDelayLen = 2048;
    core::scene::SpatialSoundDesc desc_{};
    double sampleRate_ = 48000.0;
    std::vector<float> delayLine_;
    size_t writePos_ = 0;
    float dopplerLag_ = 64.0f;
    float lpfState_ = 0.0f;
};

// 5. scene3d.listener — 3D Spatial Audio Listener Anchor (5.113)
class Scene3DListenerNode final : public SceneGraphNodeBase {
public:
    const char* getTypeId() const noexcept override { return "scene3d.listener"; }
    std::span<const core::PortDescriptor> getPorts() const noexcept override
    {
        static constexpr core::PortDescriptor kP[] = {
            {"cameraIn",    core::SignalType::SceneObject, false},
            {"listenerOut", core::SignalType::SceneObject, true},
        };
        return kP;
    }
    std::span<const core::ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr core::ParameterDescriptor kP[] = {
            {"posX",   "Pos X",   -50.0f, 50.0f, 0.0f, 1.0f, "m"},
            {"posY",   "Pos Y",   -50.0f, 50.0f, 1.6f, 1.0f, "m"},
            {"posZ",   "Pos Z",   -50.0f, 50.0f, 4.0f, 1.0f, "m"},
            {"yawDeg", "Yaw",    -180.0f, 180.0f, 0.0f, 1.0f, "deg"},
        };
        return kP;
    }
    void prepare(double, size_t) override {}
    void reset() noexcept override {}
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) pos_.x = v;
        else if (idx == 1) pos_.y = v;
        else if (idx == 2) pos_.z = v;
        else if (idx == 3) yawDeg_ = v;
    }
    void processSubBlock(const core::ProcessContext&, std::span<const core::PortView>, std::span<core::PortView> outputs) noexcept override
    {
        emitPhysData(outputs[0], core::DataAtom::Kind::Float, static_cast<double>(yawDeg_));
    }

private:
    core::scene::Vec3 pos_{0.0f, 1.6f, 4.0f};
    float yawDeg_ = 0.0f;
};

// 6. scene3d.reverb_zone — Distance-faded 3D Reverb Room/Sphere Zone with 4-channel Hadamard FDN (5.115)
class Scene3DReverbZoneNode final : public SceneGraphNodeBase {
public:
    Scene3DReverbZoneNode()
    {
        for (auto& dl : delayLines_)
            dl.assign(kMaxDelaySamples, 0.0f);
    }

    const char* getTypeId() const noexcept override { return "scene3d.reverb_zone"; }
    std::span<const core::PortDescriptor> getPorts() const noexcept override
    {
        static constexpr core::PortDescriptor kP[] = {
            {"audioIn",  core::SignalType::Audio,       false},
            {"zoneOut",  core::SignalType::SceneObject, true},
            {"wetAudio", core::SignalType::Audio,       true},
        };
        return kP;
    }
    std::span<const core::ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr core::ParameterDescriptor kP[] = {
            {"slot",     "Zone Slot", 0.0f, 7.0f, 0.0f, 1.0f, "", "", 1.0f},
            {"isSphere", "Shape",     0.0f, 1.0f, 1.0f, 1.0f, "", "Box|Sphere", 1.0f},
            {"radius",   "Radius",    0.5f, 50.0f, 6.0f, 1.0f, "m"},
            {"roomSize", "Room Size", 0.05f, 1.0f, 0.65f, 1.0f, ""},
            {"decaySec", "Decay",     0.1f, 10.0f, 2.2f, 1.0f, "s"},
            {"wetLevel", "Wet",       0.0f, 1.0f, 0.35f, 1.0f, ""},
        };
        return kP;
    }
    void prepare(double sr, size_t) override
    {
        sampleRate_ = std::max(8000.0, sr);
        for (auto& dl : delayLines_) {
            if (dl.size() != kMaxDelaySamples)
                dl.assign(kMaxDelaySamples, 0.0f);
        }
        reset();
    }
    void reset() noexcept override
    {
        for (auto& dl : delayLines_)
            std::fill(dl.begin(), dl.end(), 0.0f);
        writePos_.fill(0u);
        dampState_.fill(0.0f);
    }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) zone_.zoneSlot = static_cast<uint32_t>(std::clamp(static_cast<int>(v), 0, 7));
        else if (idx == 1) zone_.isSphere = (v >= 0.5f);
        else if (idx == 2) zone_.radius = std::max(0.25f, v);
        else if (idx == 3) zone_.roomSize = std::clamp(v, 0.05f, 1.0f);
        else if (idx == 4) zone_.decaySec = std::clamp(v, 0.1f, 10.0f);
        else if (idx == 5) zone_.wetLevel = std::clamp(v, 0.0f, 1.0f);
    }
    [[nodiscard]] const core::scene::ReverbZoneDesc* asReverbZone() const noexcept override { return &zone_; }
    void processSubBlock(const core::ProcessContext& ctx, std::span<const core::PortView> inputs, std::span<core::PortView> outputs) noexcept override
    {
        float activeWet = zone_.wetLevel;
        if (sharedSpatialBank_ != nullptr) {
            const float bankWet = sharedSpatialBank_->readZoneWet(zone_.zoneSlot);
            if (bankWet >= 0.0f)
                activeWet = bankWet;
        }
        emitPhysData(outputs[0], core::DataAtom::Kind::Float, static_cast<double>(activeWet));

        static constexpr int kBasePrimes[4] = {1087, 1361, 1723, 2111};
        const float srScale = static_cast<float>(sampleRate_ / 48000.0);
        const float sizeScale = 0.35f + 0.65f * zone_.roomSize;
        int dLen[4]{};
        float meanSamples = 0.0f;
        for (int k = 0; k < 4; ++k) {
            dLen[k] = std::clamp(static_cast<int>(static_cast<float>(kBasePrimes[k]) * srScale * sizeScale), 64, static_cast<int>(kMaxDelaySamples - 1u));
            meanSamples += static_cast<float>(dLen[k]);
        }
        meanSamples *= 0.25f;
        const float meanDelaySec = meanSamples / static_cast<float>(sampleRate_);
        const float fb = std::clamp(std::pow(10.0f, -3.0f * (meanDelaySec / std::max(0.1f, zone_.decaySec))), 0.1f, 0.94f);

        const size_t n = std::min(ctx.numSamples, core::kSubBlockSize);
        for (size_t s = 0; s < n; ++s) {
            const float rawIn = (!inputs.empty() && s < inputs[0].audioOrCv.size()) ? inputs[0].audioOrCv[s] : 0.0f;
            const float x = std::isfinite(rawIn) ? rawIn : 0.0f;

            float d[4]{};
            for (int k = 0; k < 4; ++k) {
                const size_t len = static_cast<size_t>(dLen[k]);
                const size_t rIdx = (writePos_[static_cast<size_t>(k)] + kMaxDelaySamples - len) & (kMaxDelaySamples - 1u);
                const float rawTap = delayLines_[static_cast<size_t>(k)][rIdx];
                dampState_[static_cast<size_t>(k)] += 0.45f * (rawTap - dampState_[static_cast<size_t>(k)]);
                d[k] = dampState_[static_cast<size_t>(k)];
            }

            // Orthogonal 4x4 Hadamard feedback mixing matrix
            const float h[4] = {
                0.5f * ( d[0] + d[1] + d[2] + d[3]),
                0.5f * ( d[0] - d[1] + d[2] - d[3]),
                0.5f * ( d[0] + d[1] - d[2] - d[3]),
                0.5f * ( d[0] - d[1] - d[2] + d[3])
            };

            for (int k = 0; k < 4; ++k) {
                const float nextVal = x * 0.5f + h[k] * fb;
                delayLines_[static_cast<size_t>(k)][writePos_[static_cast<size_t>(k)]] = std::isfinite(nextVal) ? nextVal : 0.0f;
                writePos_[static_cast<size_t>(k)] = (writePos_[static_cast<size_t>(k)] + 1u) & (kMaxDelaySamples - 1u);
            }

            const float wetOut = activeWet * 0.5f * (d[0] + d[1] + d[2] + d[3]);
            outputs[1].audioOrCv[s] = std::isfinite(wetOut) ? wetOut : 0.0f;
        }
    }

private:
    static constexpr size_t kMaxDelaySamples = 8192u; // power of 2
    core::scene::ReverbZoneDesc zone_{};
    double sampleRate_ = 48000.0;
    std::array<std::vector<float>, 4> delayLines_{};
    std::array<size_t, 4> writePos_{};
    std::array<float, 4> dampState_{};
};

// 7. util.gamepad — Lock-free Gamepad Controller CV Outputs (5.118)
class UtilGamepadNode final : public SceneGraphNodeBase {
public:
    const char* getTypeId() const noexcept override { return "util.gamepad"; }
    std::span<const core::PortDescriptor> getPorts() const noexcept override
    {
        static constexpr core::PortDescriptor kP[] = {
            {"leftX",    core::SignalType::CV, true},
            {"leftY",    core::SignalType::CV, true},
            {"rightX",   core::SignalType::CV, true},
            {"rightY",   core::SignalType::CV, true},
            {"lTrigger", core::SignalType::CV, true},
            {"rTrigger", core::SignalType::CV, true},
            {"aBtn",     core::SignalType::CV, true},
            {"bBtn",     core::SignalType::CV, true},
        };
        return kP;
    }
    std::span<const core::ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr core::ParameterDescriptor kP[] = {
            {"padIndex", "Gamepad",  0.0f, 3.0f, 0.0f,  1.0f, "", "P1|P2|P3|P4", 1.0f},
            {"deadzone", "Deadzone", 0.0f, 0.4f, 0.08f, 1.0f, ""},
        };
        return kP;
    }
    void prepare(double, size_t) override {}
    void reset() noexcept override {}
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) padIndex_.store(static_cast<uint32_t>(std::clamp(static_cast<int>(v), 0, 3)), std::memory_order_relaxed);
        else if (idx == 1) deadzone_.store(std::clamp(v, 0.0f, 0.4f), std::memory_order_relaxed);
    }
    void processSubBlock(const core::ProcessContext& ctx, std::span<const core::PortView>, std::span<core::PortView> outputs) noexcept override
    {
        core::scene::GamepadSnapshot snap{};
        const uint32_t padIdx = std::min(padIndex_.load(std::memory_order_relaxed), 3u);
        const float deadz = deadzone_.load(std::memory_order_relaxed);
        if (sharedInputBank_ != nullptr)
            snap = sharedInputBank_->gamepads[padIdx];
        auto dz = [deadz](float v) noexcept { return (std::abs(v) < deadz) ? 0.0f : v; };
        const float vals[8] = {
            dz(snap.leftX), dz(snap.leftY), dz(snap.rightX), dz(snap.rightY),
            snap.leftTrigger, snap.rightTrigger,
            (snap.buttonMask & 1u) ? 1.0f : 0.0f,
            (snap.buttonMask & 2u) ? 1.0f : 0.0f
        };
        const size_t n = std::min(ctx.numSamples, core::kSubBlockSize);
        for (size_t ch = 0; ch < 8; ++ch)
            std::fill_n(outputs[ch].audioOrCv.data(), n, vals[ch]);
    }

private:
    std::atomic<uint32_t> padIndex_{0};
    std::atomic<float> deadzone_{0.08f};
};

// 8. util.keyboard — Lock-free Scene Keyboard Capture CV Outputs (5.118)
class UtilKeyboardNode final : public SceneGraphNodeBase {
public:
    const char* getTypeId() const noexcept override { return "util.keyboard"; }
    std::span<const core::PortDescriptor> getPorts() const noexcept override
    {
        static constexpr core::PortDescriptor kP[] = {
            {"moveX",  core::SignalType::CV, true},
            {"moveY",  core::SignalType::CV, true},
            {"jump",   core::SignalType::CV, true},
            {"action", core::SignalType::CV, true},
        };
        return kP;
    }
    std::span<const core::ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr core::ParameterDescriptor kP[] = {
            {"scale", "Sensitivity", 0.1f, 4.0f, 1.0f, 1.0f, ""},
        };
        return kP;
    }
    void prepare(double, size_t) override {}
    void reset() noexcept override {}
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) scale_.store(std::clamp(v, 0.1f, 4.0f), std::memory_order_relaxed);
    }
    void processSubBlock(const core::ProcessContext& ctx, std::span<const core::PortView>, std::span<core::PortView> outputs) noexcept override
    {
        float mx = 0.0f, my = 0.0f, jmp = 0.0f, act = 0.0f;
        if (sharedInputBank_ != nullptr) {
            if (sharedInputBank_->isKeyDown('A') || sharedInputBank_->isKeyDown(37)) mx -= 1.0f;
            if (sharedInputBank_->isKeyDown('D') || sharedInputBank_->isKeyDown(39)) mx += 1.0f;
            if (sharedInputBank_->isKeyDown('W') || sharedInputBank_->isKeyDown(38)) my += 1.0f;
            if (sharedInputBank_->isKeyDown('S') || sharedInputBank_->isKeyDown(40)) my -= 1.0f;
            if (sharedInputBank_->isKeyDown(' ')) jmp = 1.0f;
            if (sharedInputBank_->isKeyDown('E') || sharedInputBank_->isKeyDown(16)) act = 1.0f;
        }
        const float sc = scale_.load(std::memory_order_relaxed);
        const size_t n = std::min(ctx.numSamples, core::kSubBlockSize);
        std::fill_n(outputs[0].audioOrCv.data(), n, mx * sc);
        std::fill_n(outputs[1].audioOrCv.data(), n, my * sc);
        std::fill_n(outputs[2].audioOrCv.data(), n, jmp);
        std::fill_n(outputs[3].audioOrCv.data(), n, act);
    }

private:
    std::atomic<float> scale_{1.0f};
};

} // namespace

void register_scene3d_physics(NodeRegistry& r) { r.registerType<Scene3DPhysicsNode>("Physics World", "Physics & Spatial"); }
void register_scene3d_body(NodeRegistry& r) { r.registerType<Scene3DBodyNode>("RigidBody", "Physics & Spatial"); }
void register_scene3d_joint(NodeRegistry& r) { r.registerType<Scene3DJointNode>("Physics Joint", "Physics & Spatial"); }
void register_scene3d_sound(NodeRegistry& r) { r.registerType<Scene3DSoundNode>("3D Spatial Sound", "Physics & Spatial"); }
void register_scene3d_listener(NodeRegistry& r) { r.registerType<Scene3DListenerNode>("3D Listener", "Physics & Spatial"); }
void register_scene3d_reverb_zone(NodeRegistry& r) { r.registerType<Scene3DReverbZoneNode>("3D Reverb Zone", "Physics & Spatial"); }
void register_util_gamepad(NodeRegistry& r) { r.registerType<UtilGamepadNode>("Gamepad Input", "Input & Utility"); }
void register_util_keyboard(NodeRegistry& r) { r.registerType<UtilKeyboardNode>("Keyboard Input", "Input & Utility"); }

void registerSceneNodesPhysicsSpatial(NodeRegistry& r)
{
    register_scene3d_physics(r);
    register_scene3d_body(r);
    register_scene3d_joint(r);
    register_scene3d_sound(r);
    register_scene3d_listener(r);
    register_scene3d_reverb_zone(r);
    register_util_gamepad(r);
    register_util_keyboard(r);
}

} // namespace plugit::nodes
