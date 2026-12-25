#include "plugit/nodes/SceneNodes.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/SelectiveNodes.h"
#include "plugit/core/scene/MeshGeometry.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <mutex>

namespace plugit::nodes {

namespace {

inline void emit3dToken(core::PortView& dst, double token) noexcept
{
    if (dst.dataCount != nullptr && !dst.dataEvents.empty()) {
        dst.dataEvents[0] = core::DataAtom{core::DataAtom::Kind::Float, token, 0u};
        *dst.dataCount = 1;
    }
}

// 1. scene3d.view — PBR post-processing 3D viewport (Bloom/DoF/GTAO/TAA/Outline/Mirror) (5.89)
class Scene3DViewNode final : public SceneGraphNodeBase {
public:
    const char* getTypeId() const noexcept override { return "scene3d.view"; }
    std::span<const core::PortDescriptor> getPorts() const noexcept override
    {
        static constexpr core::PortDescriptor kP[] = {
            {"objectsIn", core::SignalType::SceneObject, false},
            {"cameraIn",  core::SignalType::SceneObject, false},
            {"skyIn",     core::SignalType::SceneObject, false},
            {"objectOut", core::SignalType::SceneObject, true},
            {"hitIdOut",  core::SignalType::CV,          true},
        };
        return kP;
    }
    std::span<const core::ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr core::ParameterDescriptor kP[] = {
            {"quality",     "Quality",      0.0f, 2.0f, 0.0f, 1.0f, "", "High|Balanced|Low", 1.0f},
            {"bloom",       "Bloom",        0.0f, 1.0f, 1.0f, 1.0f, ""},
            {"dof",         "Focus Blur",   0.0f, 1.0f, 0.0f, 1.0f, ""},
            {"gtao",        "GTAO",         0.0f, 1.0f, 0.0f, 1.0f, ""},
            {"taa",         "Temporal AA",  0.0f, 1.0f, 0.0f, 1.0f, ""},
            {"outline",     "Cel Outline",  0.0f, 1.0f, 0.0f, 1.0f, ""},
            {"ortho",       "Orthographic", 0.0f, 1.0f, 0.0f, 1.0f, ""},
            {"saturation",  "Saturation",   0.0f, 2.0f, 1.0f, 1.0f, ""},
        };
        return kP;
    }
    void prepare(double, size_t) override {}
    void reset() noexcept override {}
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 1) pp_.bloomEnabled = (v >= 0.5f);
        else if (idx == 2) pp_.dofEnabled = (v >= 0.5f);
        else if (idx == 3) pp_.gtaoEnabled = (v >= 0.5f);
        else if (idx == 4) pp_.taaEnabled = (v >= 0.5f);
        else if (idx == 5) pp_.celOutline = (v >= 0.5f);
        else if (idx == 6) pp_.orthographic = (v >= 0.5f);
        else if (idx == 7) pp_.saturation = std::clamp(v, 0.0f, 2.0f);
    }
    [[nodiscard]] const core::scene::PostProcess3DDesc* asPostProcess3D() const noexcept override { return &pp_; }
    void processSubBlock(const core::ProcessContext& ctx, std::span<const core::PortView>, std::span<core::PortView> outputs) noexcept override
    {
        emit3dToken(outputs[0], 3001.0);
        const size_t n = std::min(ctx.numSamples, core::kSubBlockSize);
        std::fill_n(outputs[1].audioOrCv.data(), n, 0.0f);
    }

private:
    core::scene::PostProcess3DDesc pp_{};
};

// 2. scene3d.camera — Follow / Keep Out of Walls / Spin / Turntable (5.90)
class Scene3DCameraNode final : public SceneGraphNodeBase {
public:
    const char* getTypeId() const noexcept override { return "scene3d.camera"; }
    std::span<const core::PortDescriptor> getPorts() const noexcept override
    {
        static constexpr core::PortDescriptor kP[] = {
            {"targetObj", core::SignalType::SceneObject, false},
            {"cameraOut", core::SignalType::SceneObject, true},
        };
        return kP;
    }
    std::span<const core::ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr core::ParameterDescriptor kP[] = {
            {"fov",       "FOV",       15.0f, 120.0f, 52.0f, 1.0f, "deg"},
            {"distance",  "Distance",  0.5f, 50.0f, 6.0f, 1.0f, "m"},
            {"pitchDeg",  "Pitch",     -85.0f, 85.0f, 18.0f, 1.0f, "deg"},
            {"yawDeg",    "Yaw",       -180.0f, 180.0f, 32.0f, 1.0f, "deg"},
            {"turntable", "Turntable", 0.0f, 4.0f, 0.0f, 1.0f, "rad/s"},
            {"follow",    "Follow",    0.0f, 2.0f, 0.0f, 1.0f, "", "Off|Behind|Above", 1.0f},
        };
        return kP;
    }
    void prepare(double, size_t) override {}
    void reset() noexcept override {}
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx < params_.size()) params_[idx] = v;
        if (idx == 0) cam_.fovDeg = std::clamp(v, 15.0f, 120.0f);
        else if (idx == 1) cam_.distance = std::clamp(v, 0.5f, 80.0f);
        else if (idx == 2) cam_.pitchDeg = std::clamp(v, -85.0f, 85.0f);
        else if (idx == 3) cam_.yawDeg = v;
        else if (idx == 4) cam_.turntableRadSec = v;
        else if (idx == 5) cam_.followMode = std::clamp(static_cast<int>(std::round(v)), 0, 2);
    }
    [[nodiscard]] const core::scene::Camera3DDesc* asCamera3D() const noexcept override { return &cam_; }
    void processSubBlock(const core::ProcessContext&, std::span<const core::PortView>, std::span<core::PortView> outputs) noexcept override
    {
        emit3dToken(outputs[0], 3002.0);
    }

private:
    std::array<float, 6> params_{52.0f, 6.0f, 18.0f, 32.0f, 0.0f, 0.0f};
    core::scene::Camera3DDesc cam_{};
};

// 3. scene3d.shape — Box | Sphere | Cylinder | Cone | Torus | Plane | Mirror (5.91)
class Scene3DShapeNode final : public SceneGraphNodeBase {
public:
    Scene3DShapeNode() = default;
    const char* getTypeId() const noexcept override { return "scene3d.shape"; }
    std::span<const core::PortDescriptor> getPorts() const noexcept override
    {
        static constexpr core::PortDescriptor kP[] = {
            {"materialIn", core::SignalType::SceneMaterial, false},
            {"posX",       core::SignalType::CV,            false},
            {"posY",       core::SignalType::CV,            false},
            {"posZ",       core::SignalType::CV,            false},
            {"objectOut",  core::SignalType::SceneObject,   true},
        };
        return kP;
    }
    std::span<const core::ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr core::ParameterDescriptor kP[] = {
            {"shape",  "Shape",  0.0f, 6.0f, 0.0f, 1.0f, "", "Box|Sphere|Cylinder|Cone|Torus|Plane|Mirror", 1.0f},
            {"scale",  "Scale",  0.05f, 20.0f, 1.0f, 1.0f, ""},
            {"x",      "Pos X",  -20.0f, 20.0f, 0.0f, 1.0f, ""},
            {"y",      "Pos Y",  -20.0f, 20.0f, 0.0f, 1.0f, ""},
            {"z",      "Pos Z",  -20.0f, 20.0f, 0.0f, 1.0f, ""},
            {"rotX",   "Rot X",  -360.0f, 360.0f, 0.0f, 1.0f, "deg"},
            {"rotY",   "Rot Y",  -360.0f, 360.0f, 0.0f, 1.0f, "deg"},
            {"rotZ",   "Rot Z",  -360.0f, 360.0f, 0.0f, 1.0f, "deg"},
        };
        return kP;
    }
    void prepare(double, size_t) override {}
    void reset() noexcept override
    {
        for (auto& c : cvPos_) c.store(0.0f, std::memory_order_relaxed);
    }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) kind_ = static_cast<core::scene::Shape3DKind>(std::clamp(static_cast<int>(v), 0, 6));
        else if (idx == 1) scale_ = std::max(0.05f, v);
        else if (idx == 2) pos_.x = v;
        else if (idx == 3) pos_.y = v;
        else if (idx == 4) pos_.z = v;
        else if (idx == 5) rot_.x = v;
        else if (idx == 6) rot_.y = v;
        else if (idx == 7) rot_.z = v;
    }
    [[nodiscard]] float liveCvModulation(int slot) const noexcept override
    {
        if (slot >= 0 && slot < 3)
            return cvPos_[static_cast<size_t>(slot)].load(std::memory_order_relaxed);
        return 0.0f;
    }
    void processSubBlock(const core::ProcessContext&, std::span<const core::PortView> inputs, std::span<core::PortView> outputs) noexcept override
    {
        for (size_t k = 0; k < 3; ++k) {
            if (inputs.size() > k + 1u && !inputs[k + 1u].audioOrCv.empty()) {
                const float v = inputs[k + 1u].audioOrCv[0];
                cvPos_[k].store(std::isfinite(v) ? v : 0.0f, std::memory_order_relaxed);
            }
        }
        emit3dToken(outputs[0], 3003.0 + static_cast<double>(kind_));
    }

private:
    core::scene::Shape3DKind kind_ = core::scene::Shape3DKind::Box;
    core::scene::Vec3 pos_{0, 0, 0};
    core::scene::Vec3 rot_{0, 0, 0};
    float scale_ = 1.0f;
    std::array<std::atomic<float>, 3> cvPos_{};
};

// 4. scene3d.model — OBJ + glTF/GLB Skeletal Model Loader (5.92)
class Scene3DModelNode final : public SceneGraphNodeBase {
public:
    const char* getTypeId() const noexcept override { return "scene3d.model"; }
    std::span<const core::PortDescriptor> getPorts() const noexcept override
    {
        static constexpr core::PortDescriptor kP[] = {
            {"materialIn", core::SignalType::SceneMaterial, false},
            {"animPhase",  core::SignalType::CV,            false},
            {"objectOut",  core::SignalType::SceneObject,   true},
        };
        return kP;
    }
    std::span<const core::ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr core::ParameterDescriptor kP[] = {
            {"clip",  "Clip",       0.0f, 16.0f, 0.0f, 1.0f, "", "", 1.0f},
            {"speed", "Anim Speed", 0.0f, 4.0f, 1.0f, 1.0f, "x"},
        };
        return kP;
    }
    void prepare(double, size_t) override {}
    void reset() noexcept override {}
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) clipIndex_ = static_cast<uint32_t>(std::max(0, static_cast<int>(v)));
        else if (idx == 1) animSpeed_ = v;
    }
    bool setProgramSource(std::string_view assetPath, std::string* errOut = nullptr) override
    {
        std::lock_guard<std::mutex> lock(mutex_);
        assetPath_ = std::string(assetPath);
        if (assetPath_.empty()) return false;
        if (assetPath_.size() >= 4 && assetPath_.substr(assetPath_.size() - 4) == ".obj")
            loaded_ = core::scene::MeshGenerator::loadObjFromFile(assetPath_);
        else
            loaded_ = core::scene::MeshGenerator::loadGltfFromFile(assetPath_);
        if (!loaded_.valid && errOut) *errOut = loaded_.diagnostic;
        return loaded_.valid;
    }
    [[nodiscard]] std::string_view getProgramSource() const noexcept override
    {
        std::lock_guard<std::mutex> lock(mutex_);
        return assetPath_;
    }
    [[nodiscard]] const core::scene::MeshData* asLoadedMesh() const noexcept override
    {
        std::lock_guard<std::mutex> lock(mutex_);
        return loaded_.valid ? &loaded_ : nullptr;
    }
    void processSubBlock(const core::ProcessContext&, std::span<const core::PortView>, std::span<core::PortView> outputs) noexcept override
    {
        emit3dToken(outputs[0], 3004.0);
    }

private:
    mutable std::mutex mutex_;
    std::string assetPath_;
    core::scene::MeshData loaded_;
    uint32_t clipIndex_ = 0;
    float animSpeed_ = 1.0f;
};

// 5. scene3d.material — 17 Calibrated PBR Presets (5.93)
class Scene3DMaterialNode final : public SceneGraphNodeBase {
public:
    Scene3DMaterialNode() { mat_ = core::scene::calibratedPbrPreset(core::scene::PbrMaterialPreset::Chrome); }
    const char* getTypeId() const noexcept override { return "scene3d.material"; }
    std::span<const core::PortDescriptor> getPorts() const noexcept override
    {
        static constexpr core::PortDescriptor kP[] = {
            {"surfaceIn",   core::SignalType::SceneSurface,  false},
            {"materialOut", core::SignalType::SceneMaterial, true},
        };
        return kP;
    }
    std::span<const core::ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr core::ParameterDescriptor kP[] = {
            {"preset",       "Preset",       0.0f, 16.0f, 2.0f, 1.0f, "", "Gold|Silver|Chrome|Copper|Brass|Iron|Plastic|Rubber|Glass|Ceramic|Wood|Marble|Bricks|Tiles|Concrete|Neon|Lamp", 1.0f},
            {"metallic",     "Metallic",     0.0f, 1.0f, 1.0f, 1.0f, ""},
            {"roughness",    "Roughness",    0.02f, 1.0f, 0.15f, 1.0f, ""},
            {"emission",     "Emission",     0.0f, 10.0f, 0.0f, 1.0f, ""},
            {"clearcoat",    "Clearcoat",    0.0f, 1.0f, 0.0f, 1.0f, ""},
            {"transmission", "Transmission", 0.0f, 1.0f, 0.0f, 1.0f, ""},
            {"ior",          "IOR",          1.0f, 2.5f, 1.5f, 1.0f, ""},
        };
        return kP;
    }
    void prepare(double, size_t) override {}
    void reset() noexcept override {}
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) mat_ = core::scene::calibratedPbrPreset(static_cast<core::scene::PbrMaterialPreset>(std::clamp(static_cast<int>(v), 0, 16)));
        else if (idx == 1) mat_.metallic = std::clamp(v, 0.0f, 1.0f);
        else if (idx == 2) mat_.roughness = std::clamp(v, 0.02f, 1.0f);
        else if (idx == 3) mat_.emissionIntensity = std::max(0.0f, v);
        else if (idx == 4) mat_.clearcoat = std::clamp(v, 0.0f, 1.0f);
        else if (idx == 5) mat_.transmission = std::clamp(v, 0.0f, 1.0f);
        else if (idx == 6) mat_.ior = std::clamp(v, 1.0f, 2.5f);
    }
    [[nodiscard]] const core::scene::PbrMaterialDesc* asPbrMaterial() const noexcept override { return &mat_; }
    void processSubBlock(const core::ProcessContext&, std::span<const core::PortView>, std::span<core::PortView> outputs) noexcept override
    {
        emit3dToken(outputs[0], 3005.0 + static_cast<double>(mat_.preset));
    }

private:
    core::scene::PbrMaterialDesc mat_{};
};

// 6. scene3d.material_mix (5.94)
class Scene3DMaterialMixNode final : public SceneGraphNodeBase {
public:
    const char* getTypeId() const noexcept override { return "scene3d.material_mix"; }
    std::span<const core::PortDescriptor> getPorts() const noexcept override
    {
        static constexpr core::PortDescriptor kP[] = {
            {"matA",        core::SignalType::SceneMaterial, false},
            {"matB",        core::SignalType::SceneMaterial, false},
            {"mixCv",       core::SignalType::CV,            false},
            {"materialOut", core::SignalType::SceneMaterial, true},
        };
        return kP;
    }
    std::span<const core::ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr core::ParameterDescriptor kP[] = {{"mix", "Mix", 0.0f, 1.0f, 0.5f, 1.0f, ""}};
        return kP;
    }
    void prepare(double, size_t) override {}
    void reset() noexcept override { cvMix_.store(0.0f, std::memory_order_relaxed); }
    void setParameter(uint32_t idx, float v) noexcept override { if (idx == 0) mix_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed); }
    [[nodiscard]] const core::scene::PbrMaterialDesc* asPbrMaterial() const noexcept override { return &mat_; }
    [[nodiscard]] float liveCvModulation(int slot) const noexcept override { return (slot == 0) ? cvMix_.load(std::memory_order_relaxed) : 0.0f; }
    void processSubBlock(const core::ProcessContext&, std::span<const core::PortView> inputs, std::span<core::PortView> outputs) noexcept override
    {
        if (inputs.size() > 2u && !inputs[2].audioOrCv.empty()) {
            const float v = inputs[2].audioOrCv[0];
            cvMix_.store(std::isfinite(v) ? v : 0.0f, std::memory_order_relaxed);
        }
        emit3dToken(outputs[0], 3006.0 + static_cast<double>(mix_.load(std::memory_order_relaxed)));
    }

private:
    std::atomic<float> mix_{0.5f};
    std::atomic<float> cvMix_{0.0f};
    core::scene::PbrMaterialDesc mat_{};
};

// 7. scene3d.light (5.98)
class Scene3DLightNode final : public SceneGraphNodeBase {
public:
    const char* getTypeId() const noexcept override { return "scene3d.light"; }
    std::span<const core::PortDescriptor> getPorts() const noexcept override
    {
        static constexpr core::PortDescriptor kP[] = {
            {"intensityCv", core::SignalType::CV,          false},
            {"lightOut",    core::SignalType::SceneObject, true},
        };
        return kP;
    }
    std::span<const core::ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr core::ParameterDescriptor kP[] = {
            {"kind",      "Light Type", 0.0f, 4.0f, 0.0f, 1.0f, "", "Directional|Point|Spot|Panel|Env", 1.0f},
            {"intensity", "Intensity",  0.0f, 20.0f, 2.5f, 1.0f, ""},
            {"shadows",   "Shadows",    0.0f, 1.0f, 1.0f, 1.0f, ""},
        };
        return kP;
    }
    void prepare(double, size_t) override {}
    void reset() noexcept override { cvInt_.store(0.0f, std::memory_order_relaxed); }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) desc_.kind = static_cast<core::scene::Light3DKind>(std::clamp(static_cast<int>(v), 0, 4));
        else if (idx == 1) desc_.intensity = std::max(0.0f, v);
        else if (idx == 2) desc_.castShadows = (v >= 0.5f);
    }
    [[nodiscard]] const core::scene::Light3DDesc* asLight3D() const noexcept override { return &desc_; }
    [[nodiscard]] float liveCvModulation(int slot) const noexcept override { return (slot == 0) ? cvInt_.load(std::memory_order_relaxed) : 0.0f; }
    void processSubBlock(const core::ProcessContext&, std::span<const core::PortView> inputs, std::span<core::PortView> outputs) noexcept override
    {
        if (!inputs.empty() && !inputs[0].audioOrCv.empty()) {
            const float v = inputs[0].audioOrCv[0];
            cvInt_.store(std::isfinite(v) ? v : 0.0f, std::memory_order_relaxed);
        }
        emit3dToken(outputs[0], 3007.0);
    }

private:
    core::scene::Light3DDesc desc_{};
    std::atomic<float> cvInt_{0.0f};
};

// 8. scene3d.sky (5.99)
class Scene3DSkyNode final : public SceneGraphNodeBase {
public:
    const char* getTypeId() const noexcept override { return "scene3d.sky"; }
    std::span<const core::PortDescriptor> getPorts() const noexcept override
    {
        static constexpr core::PortDescriptor kP[] = {{"sunHeightCv", core::SignalType::CV, false}, {"skyOut", core::SignalType::SceneObject, true}};
        return kP;
    }
    std::span<const core::ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr core::ParameterDescriptor kP[] = {
            {"sunHeight", "Sun Height", -45.0f, 90.0f, 35.0f, 1.0f, "deg"},
            {"sunTurn",   "Sun Turn",   -180.0f, 180.0f, 45.0f, 1.0f, "deg"},
        };
        return kP;
    }
    void prepare(double, size_t) override {}
    void reset() noexcept override { cvSun_.store(0.0f, std::memory_order_relaxed); }
    void setParameter(uint32_t idx, float v) noexcept override { if (idx == 0) desc_.sunHeightDeg = v; else if (idx == 1) desc_.sunTurnDeg = v; }
    [[nodiscard]] const core::scene::SkyDesc* asSky() const noexcept override { return &desc_; }
    [[nodiscard]] float liveCvModulation(int slot) const noexcept override { return (slot == 0) ? cvSun_.load(std::memory_order_relaxed) : 0.0f; }
    void processSubBlock(const core::ProcessContext&, std::span<const core::PortView> inputs, std::span<core::PortView> outputs) noexcept override
    {
        if (!inputs.empty() && !inputs[0].audioOrCv.empty()) {
            const float v = inputs[0].audioOrCv[0];
            cvSun_.store(std::isfinite(v) ? v : 0.0f, std::memory_order_relaxed);
        }
        emit3dToken(outputs[0], 3008.0);
    }

private:
    core::scene::SkyDesc desc_{};
    std::atomic<float> cvSun_{0.0f};
};

// 9. scene3d.fog (5.100)
class Scene3DFogNode final : public SceneGraphNodeBase {
public:
    const char* getTypeId() const noexcept override { return "scene3d.fog"; }
    std::span<const core::PortDescriptor> getPorts() const noexcept override
    {
        static constexpr core::PortDescriptor kP[] = {{"densityCv", core::SignalType::CV, false}, {"fogOut", core::SignalType::SceneObject, true}};
        return kP;
    }
    std::span<const core::ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr core::ParameterDescriptor kP[] = {
            {"density", "Density", 0.0f, 0.5f, 0.02f, 1.0f, ""},
            {"height",  "Height",  -10.0f, 30.0f, 0.0f, 1.0f, "m"},
        };
        return kP;
    }
    void prepare(double, size_t) override {}
    void reset() noexcept override { cvDens_.store(0.0f, std::memory_order_relaxed); }
    void setParameter(uint32_t idx, float v) noexcept override { if (idx == 0) desc_.density = std::max(0.0f, v); else if (idx == 1) desc_.baseHeight = v; }
    [[nodiscard]] const core::scene::FogDesc* asFog() const noexcept override { return &desc_; }
    [[nodiscard]] float liveCvModulation(int slot) const noexcept override { return (slot == 0) ? cvDens_.load(std::memory_order_relaxed) : 0.0f; }
    void processSubBlock(const core::ProcessContext&, std::span<const core::PortView> inputs, std::span<core::PortView> outputs) noexcept override
    {
        if (!inputs.empty() && !inputs[0].audioOrCv.empty()) {
            const float v = inputs[0].audioOrCv[0];
            cvDens_.store(std::isfinite(v) ? v : 0.0f, std::memory_order_relaxed);
        }
        emit3dToken(outputs[0], 3009.0);
    }

private:
    core::scene::FogDesc desc_{};
    std::atomic<float> cvDens_{0.0f};
};

// 10. scene3d.env_map (5.101)
class Scene3DEnvMapNode final : public SceneGraphNodeBase {
public:
    const char* getTypeId() const noexcept override { return "scene3d.env_map"; }
    std::span<const core::PortDescriptor> getPorts() const noexcept override
    {
        static constexpr core::PortDescriptor kP[] = {{"envOut", core::SignalType::SceneObject, true}};
        return kP;
    }
    std::span<const core::ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr core::ParameterDescriptor kP[] = {
            {"exposure",     "Exposure",   0.1f, 8.0f, 1.0f, 1.0f, ""},
            {"turn",         "Turn",       -180.0f, 180.0f, 0.0f, 1.0f, "deg"},
            {"blur",         "Blur",       0.0f, 1.0f, 0.2f, 1.0f, ""},
            {"preset",       "HDR Preset", 0.0f, 3.0f, 0.0f, 1.0f, "", "Studio Softbox|Sunset Horizon|Midnight Neon|Alpine Overcast", 1.0f},
            {"showBackdrop", "Backdrop",   0.0f, 1.0f, 1.0f, 1.0f, "", "Off|On", 1.0f},
        };
        return kP;
    }
    void prepare(double, size_t) override {}
    void reset() noexcept override {}
    void setParameter(uint32_t idx, float v) noexcept override { if (idx < 5) p_[idx] = v; }
    bool setProgramSource(std::string_view s, std::string*) override { path_ = std::string(s); return true; }
    [[nodiscard]] std::string_view getProgramSource() const noexcept override { return path_; }
    void processSubBlock(const core::ProcessContext&, std::span<const core::PortView>, std::span<core::PortView> outputs) noexcept override { emit3dToken(outputs[0], 3010.0); }

private:
    std::array<float, 5> p_{1.0f, 0.0f, 0.2f, 0.0f, 1.0f};
    std::string path_;
};

// 11. scene3d.group (5.102)
class Scene3DGroupNode final : public SceneGraphNodeBase {
public:
    const char* getTypeId() const noexcept override { return "scene3d.group"; }
    std::span<const core::PortDescriptor> getPorts() const noexcept override
    {
        static constexpr core::PortDescriptor kP[] = {{"objectsIn", core::SignalType::SceneObject, false}, {"groupOut", core::SignalType::SceneObject, true}};
        return kP;
    }
    std::span<const core::ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr core::ParameterDescriptor kP[] = {
            {"posX", "Pos X", -20.0f, 20.0f, 0.0f, 1.0f, ""},
            {"posY", "Pos Y", -20.0f, 20.0f, 0.0f, 1.0f, ""},
            {"posZ", "Pos Z", -20.0f, 20.0f, 0.0f, 1.0f, ""},
            {"rotY", "Rot Y", -360.0f, 360.0f, 0.0f, 1.0f, "deg"},
            {"scale","Scale", 0.05f, 10.0f, 1.0f, 1.0f, ""},
        };
        return kP;
    }
    void prepare(double, size_t) override {}
    void reset() noexcept override {}
    void setParameter(uint32_t idx, float v) noexcept override { if (idx < 5) t_[idx] = v; }
    void processSubBlock(const core::ProcessContext&, std::span<const core::PortView>, std::span<core::PortView> outputs) noexcept override { emit3dToken(outputs[0], 3011.0); }

private:
    std::array<float, 5> t_{0, 0, 0, 0, 1.0f};
};

// 12. scene3d.clones (<= 4096 instances + spectrum binding) (5.103)
class Scene3DClonesNode final : public SceneGraphNodeBase {
public:
    const char* getTypeId() const noexcept override { return "scene3d.clones"; }
    std::span<const core::PortDescriptor> getPorts() const noexcept override
    {
        static constexpr core::PortDescriptor kP[] = {
            {"objectIn",   core::SignalType::SceneObject, false},
            {"spectrumCv", core::SignalType::CV,          false},
            {"clonesOut",  core::SignalType::SceneObject, true},
        };
        return kP;
    }
    std::span<const core::ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr core::ParameterDescriptor kP[] = {
            {"pattern",   "Pattern",   0.0f, 5.0f, 1.0f, 1.0f, "", "Line|Grid|Circle|Spiral|Sphere|Random", 1.0f},
            {"count",     "Count",     1.0f, 4096.0f, 16.0f, 0.4f, "", "", 1.0f},
            {"radius",    "Radius",    0.1f, 30.0f, 4.0f, 1.0f, ""},
            {"bindSpec",  "Bind FFT",  0.0f, 1.0f, 0.0f, 1.0f, ""},
        };
        return kP;
    }
    void prepare(double, size_t) override {}
    void reset() noexcept override {}
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) desc_.pattern = static_cast<core::scene::ClonePattern>(std::clamp(static_cast<int>(v), 0, 5));
        else if (idx == 1) desc_.count = static_cast<uint32_t>(std::clamp(static_cast<int>(v), 1, 4096));
        else if (idx == 2) desc_.radius = std::max(0.1f, v);
        else if (idx == 3) desc_.bindAudioSpectrum = (v >= 0.5f);
    }
    [[nodiscard]] const core::scene::CloneArrayDesc* asCloneArray() const noexcept override { return &desc_; }
    void processSubBlock(const core::ProcessContext&, std::span<const core::PortView>, std::span<core::PortView> outputs) noexcept override { emit3dToken(outputs[0], 3012.0); }

private:
    core::scene::CloneArrayDesc desc_{};
};

// 13. scene3d.join — Async SDF Boolean Merge / BlendSmooth / Intersect / Cut (5.104)
class Scene3DJoinNode final : public SceneGraphNodeBase {
public:
    const char* getTypeId() const noexcept override { return "scene3d.join"; }
    std::span<const core::PortDescriptor> getPorts() const noexcept override
    {
        static constexpr core::PortDescriptor kP[] = {
            {"objA",      core::SignalType::SceneObject, false},
            {"objB",      core::SignalType::SceneObject, false},
            {"objectOut", core::SignalType::SceneObject, true},
        };
        return kP;
    }
    std::span<const core::ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr core::ParameterDescriptor kP[] = {
            {"op",      "Op",      0.0f, 3.0f, 1.0f, 1.0f, "", "Merge|Blend|Intersect|Cut", 1.0f},
            {"smoothK", "SmoothK", 0.01f, 2.0f, 0.25f, 1.0f, ""},
        };
        return kP;
    }
    void prepare(double, size_t) override {}
    void reset() noexcept override {}
    void setParameter(uint32_t idx, float v) noexcept override { if (idx == 0) op_ = static_cast<int>(v); else if (idx == 1) k_ = v; }
    void processSubBlock(const core::ProcessContext&, std::span<const core::PortView>, std::span<core::PortView> outputs) noexcept override { emit3dToken(outputs[0], 3013.0); }

private:
    int op_ = 1;
    float k_ = 0.25f;
};

// 14. scene3d.subdivide (Levels 0..5) (5.105)
class Scene3DSubdivideNode final : public SceneGraphNodeBase {
public:
    const char* getTypeId() const noexcept override { return "scene3d.subdivide"; }
    std::span<const core::PortDescriptor> getPorts() const noexcept override
    {
        static constexpr core::PortDescriptor kP[] = {{"objectIn", core::SignalType::SceneObject, false}, {"objectOut", core::SignalType::SceneObject, true}};
        return kP;
    }
    std::span<const core::ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr core::ParameterDescriptor kP[] = {{"levels", "Levels", 0.0f, 5.0f, 1.0f, 1.0f, "", "", 1.0f}};
        return kP;
    }
    void prepare(double, size_t) override {}
    void reset() noexcept override {}
    void setParameter(uint32_t idx, float v) noexcept override { if (idx == 0) levels_.store(std::clamp(static_cast<int>(v), 0, 5), std::memory_order_relaxed); }
    void processSubBlock(const core::ProcessContext&, std::span<const core::PortView>, std::span<core::PortView> outputs) noexcept override { emit3dToken(outputs[0], 3014.0 + levels_.load(std::memory_order_relaxed)); }

private:
    std::atomic<int> levels_{1};
};

// 15. scene3d.displace (5.105)
class Scene3DDisplaceNode final : public SceneGraphNodeBase {
public:
    const char* getTypeId() const noexcept override { return "scene3d.displace"; }
    std::span<const core::PortDescriptor> getPorts() const noexcept override
    {
        static constexpr core::PortDescriptor kP[] = {
            {"objectIn",  core::SignalType::SceneObject,  false},
            {"surfaceIn", core::SignalType::SceneSurface, false},
            {"amountCv",  core::SignalType::CV,           false},
            {"objectOut", core::SignalType::SceneObject,  true},
        };
        return kP;
    }
    std::span<const core::ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr core::ParameterDescriptor kP[] = {{"strength", "Strength", -2.0f, 2.0f, 0.2f, 1.0f, ""}};
        return kP;
    }
    void prepare(double, size_t) override {}
    void reset() noexcept override { cvAmount_.store(0.0f, std::memory_order_relaxed); }
    void setParameter(uint32_t idx, float v) noexcept override { if (idx == 0) strength_ = v; }
    [[nodiscard]] float liveCvModulation(int slot) const noexcept override { return (slot == 0) ? cvAmount_.load(std::memory_order_relaxed) : 0.0f; }
    void processSubBlock(const core::ProcessContext&, std::span<const core::PortView> inputs, std::span<core::PortView> outputs) noexcept override
    {
        if (inputs.size() > 2u && !inputs[2].audioOrCv.empty()) {
            const float v = inputs[2].audioOrCv[0];
            cvAmount_.store(std::isfinite(v) ? v : 0.0f, std::memory_order_relaxed);
        }
        emit3dToken(outputs[0], 3015.0);
    }

private:
    float strength_ = 0.2f;
    std::atomic<float> cvAmount_{0.0f};
};

// 16. scene3d.particles (<= 131,072 particles + Burst Data trigger) (5.106)
class Scene3DParticlesNode final : public SceneGraphNodeBase {
public:
    const char* getTypeId() const noexcept override { return "scene3d.particles"; }
    std::span<const core::PortDescriptor> getPorts() const noexcept override
    {
        static constexpr core::PortDescriptor kP[] = {
            {"burstTrig", core::SignalType::Data,          false},
            {"rateCv",    core::SignalType::CV,            false},
            {"matIn",     core::SignalType::SceneMaterial, false},
            {"objectOut", core::SignalType::SceneObject,   true},
        };
        return kP;
    }
    std::span<const core::ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr core::ParameterDescriptor kP[] = {
            {"maxParticles", "Max Particles", 64.0f, 131072.0f, 32768.0f, 0.4f, "", "", 1.0f},
            {"emitRate",     "Emit Rate",     0.0f, 20000.0f, 120.0f, 0.5f, "/s"},
            {"gravityY",     "Gravity Y",     -30.0f, 30.0f, -9.81f, 1.0f, ""},
            {"turbulence",   "Curl",          0.0f, 5.0f, 0.35f, 1.0f, ""},
        };
        return kP;
    }
    void prepare(double, size_t) override {}
    void reset() noexcept override
    {
        pendingBurst_.store(0, std::memory_order_relaxed);
        cvRate_.store(0.0f, std::memory_order_relaxed);
    }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) desc_.maxParticles = static_cast<uint32_t>(std::clamp(static_cast<int>(v), 64, 131072));
        else if (idx == 1) desc_.emitRatePerSec = std::max(0.0f, v);
        else if (idx == 2) desc_.gravityY = v;
        else if (idx == 3) desc_.curlTurbulence = std::max(0.0f, v);
    }
    [[nodiscard]] const core::scene::ParticleEmitterDesc* asParticleEmitter() const noexcept override { return &desc_; }
    [[nodiscard]] uint32_t consumePendingBurst() noexcept override { return pendingBurst_.exchange(0u, std::memory_order_relaxed); }
    [[nodiscard]] float liveCvModulation(int slot) const noexcept override { return (slot == 0) ? cvRate_.load(std::memory_order_relaxed) : 0.0f; }
    void processSubBlock(const core::ProcessContext&, std::span<const core::PortView> inputs, std::span<core::PortView> outputs) noexcept override
    {
        if (!inputs.empty() && inputs[0].dataCount != nullptr && *inputs[0].dataCount > 0)
            pendingBurst_.fetch_add(64u, std::memory_order_relaxed);
        if (inputs.size() > 1u && !inputs[1].audioOrCv.empty()) {
            const float v = inputs[1].audioOrCv[0];
            cvRate_.store(std::isfinite(v) ? v : 0.0f, std::memory_order_relaxed);
        }
        emit3dToken(outputs[0], 3016.0);
    }

private:
    core::scene::ParticleEmitterDesc desc_{};
    std::atomic<uint32_t> pendingBurst_{0};
    std::atomic<float> cvRate_{0.0f};
};

// 17. scene3d.control — Physical 3D Knob / Slider / Button / Toggle
class Scene3DControlNode final : public SceneGraphNodeBase {
public:
    const char* getTypeId() const noexcept override { return "scene3d.control"; }
    std::span<const core::PortDescriptor> getPorts() const noexcept override
    {
        static constexpr core::PortDescriptor kP[] = {
            {"materialIn", core::SignalType::SceneMaterial, false},
            {"modIn",      core::SignalType::CV,            false},
            {"objectOut",  core::SignalType::SceneObject,   true},
            {"cvOut",      core::SignalType::CV,            true},
            {"trigOut",    core::SignalType::CV,            true},
        };
        return kP;
    }
    std::span<const core::ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr core::ParameterDescriptor kP[] = {
            {"kind",   "Kind",   0.0f,   3.0f, 0.0f, 1.0f, "", "Knob|Slider|Button|Toggle", 1.0f},
            {"value",  "Value",  0.0f,   1.0f, 0.5f, 1.0f, ""},
            {"x",      "Pos X", -20.0f, 20.0f, 0.0f, 1.0f, ""},
            {"y",      "Pos Y", -20.0f, 20.0f, 0.0f, 1.0f, ""},
            {"z",      "Pos Z", -20.0f, 20.0f, 0.0f, 1.0f, ""},
            {"rotX",   "Rot X", -360.0f, 360.0f, 0.0f, 1.0f, "deg"},
            {"rotY",   "Rot Y", -360.0f, 360.0f, 0.0f, 1.0f, "deg"},
            {"rotZ",   "Rot Z", -360.0f, 360.0f, 0.0f, 1.0f, "deg"},
            {"scale",  "Scale",  0.05f, 10.0f, 1.0f, 1.0f, ""},
            {"travel", "Travel", 0.1f,   2.0f, 0.6f, 1.0f, "m"},
            {"color",  "Color",  0.0f,   7.0f, 0.0f, 1.0f, "", "Cyan|Amber|Coral|Emerald|Violet|White|Gold|Red", 1.0f},
        };
        return kP;
    }
    void prepare(double, size_t) override {}
    void reset() noexcept override
    {
        prevVal_ = value_.load(std::memory_order_relaxed);
        trigHoldSamples_ = 0;
    }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) desc_.kind = static_cast<core::scene::Control3DKind>(std::clamp(static_cast<int>(std::round(v)), 0, 3));
        else if (idx == 1) {
            const float c = std::clamp(std::isfinite(v) ? v : 0.0f, 0.0f, 1.0f);
            value_.store(c, std::memory_order_relaxed);
            desc_.value = c;
        }
        else if (idx == 2) desc_.position.x = v;
        else if (idx == 3) desc_.position.y = v;
        else if (idx == 4) desc_.position.z = v;
        else if (idx == 5) desc_.rotationDeg.x = v;
        else if (idx == 6) desc_.rotationDeg.y = v;
        else if (idx == 7) desc_.rotationDeg.z = v;
        else if (idx == 8) desc_.scale = std::clamp(v, 0.05f, 10.0f);
        else if (idx == 9) desc_.travel = std::clamp(v, 0.1f, 2.0f);
        else if (idx == 10) desc_.colorIndex = static_cast<uint8_t>(std::clamp(static_cast<int>(std::round(v)), 0, 7));
    }
    [[nodiscard]] const core::scene::Control3DDesc* asControl3D() const noexcept override { return &desc_; }
    void processSubBlock(const core::ProcessContext& ctx, std::span<const core::PortView> inputs, std::span<core::PortView> outputs) noexcept override
    {
        if (!outputs.empty())
            emit3dToken(outputs[0], 3017.0);
        const float val = value_.load(std::memory_order_relaxed);
        if (val >= 0.5f && prevVal_ < 0.5f)
            trigHoldSamples_ = static_cast<int>(core::kSubBlockSize);
        prevVal_ = val;

        const size_t n = std::min(ctx.numSamples, core::kSubBlockSize);
        const bool hasMod = (inputs.size() > 1u && !inputs[1].audioOrCv.empty());
        if (outputs.size() > 1u && !outputs[1].audioOrCv.empty()) {
            for (size_t s = 0; s < n; ++s) {
                const float m = hasMod ? inputs[1].audioOrCv[s] : 0.0f;
                outputs[1].audioOrCv[s] = std::isfinite(m) ? (val + m) : val;
            }
        }
        if (outputs.size() > 2u && !outputs[2].audioOrCv.empty()) {
            for (size_t s = 0; s < n; ++s) {
                outputs[2].audioOrCv[s] = (trigHoldSamples_ > 0) ? 1.0f : 0.0f;
                if (trigHoldSamples_ > 0) --trigHoldSamples_;
            }
        }
    }

private:
    core::scene::Control3DDesc desc_{};
    std::atomic<float> value_{0.5f};
    float prevVal_ = 0.5f;
    int trigHoldSamples_ = 0;
};

// 18. scene3d.jack — Physical 3D Eurorack Patch Jack (Audio/CV Passthrough + Live LED Level)
class Scene3DJackNode final : public SceneGraphNodeBase {
public:
    const char* getTypeId() const noexcept override { return "scene3d.jack"; }
    std::span<const core::PortDescriptor> getPorts() const noexcept override
    {
        static constexpr core::PortDescriptor kP[] = {
            {"signalIn",   core::SignalType::Audio,         false},
            {"cvIn",       core::SignalType::CV,            false},
            {"materialIn", core::SignalType::SceneMaterial, false},
            {"objectOut",  core::SignalType::SceneObject,   true},
            {"signalOut",  core::SignalType::Audio,         true},
            {"cvOut",      core::SignalType::CV,            true},
        };
        return kP;
    }
    std::span<const core::ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr core::ParameterDescriptor kP[] = {
            {"direction",  "Direction",   0.0f,   1.0f, 0.0f, 1.0f, "", "Input|Output", 1.0f},
            {"signalKind", "Signal Kind", 0.0f,   1.0f, 0.0f, 1.0f, "", "Audio|CV", 1.0f},
            {"x",          "Pos X",     -20.0f,  20.0f, 0.0f, 1.0f, ""},
            {"y",          "Pos Y",     -20.0f,  20.0f, 0.0f, 1.0f, ""},
            {"z",          "Pos Z",     -20.0f,  20.0f, 0.0f, 1.0f, ""},
            {"rotX",       "Rot X",    -360.0f, 360.0f, 0.0f, 1.0f, "deg"},
            {"rotY",       "Rot Y",    -360.0f, 360.0f, 0.0f, 1.0f, "deg"},
            {"rotZ",       "Rot Z",    -360.0f, 360.0f, 0.0f, 1.0f, "deg"},
            {"scale",      "Scale",      0.05f,  10.0f, 1.0f, 1.0f, ""},
            {"color",      "Color",      0.0f,    7.0f, 1.0f, 1.0f, "", "Cyan|Amber|Coral|Emerald|Violet|White|Gold|Red", 1.0f},
        };
        return kP;
    }
    void prepare(double, size_t) override {}
    void reset() noexcept override { liveLevel_.store(0.0f, std::memory_order_relaxed); }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) desc_.isOutput = (v >= 0.5f);
        else if (idx == 1) desc_.signalKind = static_cast<uint8_t>(std::clamp(static_cast<int>(std::round(v)), 0, 1));
        else if (idx == 2) desc_.position.x = v;
        else if (idx == 3) desc_.position.y = v;
        else if (idx == 4) desc_.position.z = v;
        else if (idx == 5) desc_.rotationDeg.x = v;
        else if (idx == 6) desc_.rotationDeg.y = v;
        else if (idx == 7) desc_.rotationDeg.z = v;
        else if (idx == 8) desc_.scale = std::clamp(v, 0.05f, 10.0f);
        else if (idx == 9) desc_.colorIndex = static_cast<uint8_t>(std::clamp(static_cast<int>(std::round(v)), 0, 7));
    }
    [[nodiscard]] const core::scene::Jack3DDesc* asJack3D() const noexcept override { return &desc_; }
    [[nodiscard]] float liveSignalLevel() const noexcept override { return liveLevel_.load(std::memory_order_relaxed); }
    void processSubBlock(const core::ProcessContext& ctx, std::span<const core::PortView> inputs, std::span<core::PortView> outputs) noexcept override
    {
        if (!outputs.empty())
            emit3dToken(outputs[0], 3018.0);
        const size_t n = std::min(ctx.numSamples, core::kSubBlockSize);
        float peak = 0.0f;
        const bool hasAud = (!inputs.empty() && !inputs[0].audioOrCv.empty());
        if (outputs.size() > 1u && !outputs[1].audioOrCv.empty()) {
            for (size_t s = 0; s < n; ++s) {
                const float v = hasAud ? inputs[0].audioOrCv[s] : 0.0f;
                const float clean = std::isfinite(v) ? v : 0.0f;
                outputs[1].audioOrCv[s] = clean;
                peak = std::max(peak, std::abs(clean));
            }
        }
        const bool hasCv = (inputs.size() > 1u && !inputs[1].audioOrCv.empty());
        if (outputs.size() > 2u && !outputs[2].audioOrCv.empty()) {
            for (size_t s = 0; s < n; ++s) {
                const float v = hasCv ? inputs[1].audioOrCv[s] : 0.0f;
                const float clean = std::isfinite(v) ? v : 0.0f;
                outputs[2].audioOrCv[s] = clean;
                peak = std::max(peak, std::abs(clean));
            }
        }
        liveLevel_.store(std::clamp(peak, 0.0f, 1.0f), std::memory_order_relaxed);
    }

private:
    core::scene::Jack3DDesc desc_{};
    std::atomic<float> liveLevel_{0.0f};
};

// 19. scene3d.cable — Explicit Sagging 3D Catenary Patch Cable Between Two 3D Jacks
class Scene3DCableNode final : public SceneGraphNodeBase {
public:
    const char* getTypeId() const noexcept override { return "scene3d.cable"; }
    std::span<const core::PortDescriptor> getPorts() const noexcept override
    {
        static constexpr core::PortDescriptor kP[] = {
            {"jackA",      core::SignalType::SceneObject,   false},
            {"jackB",      core::SignalType::SceneObject,   false},
            {"materialIn", core::SignalType::SceneMaterial, false},
            {"objectOut",  core::SignalType::SceneObject,   true},
        };
        return kP;
    }
    std::span<const core::ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr core::ParameterDescriptor kP[] = {
            {"sag",       "Gravity Sag", 0.0f,   2.5f, 0.55f,  1.0f, "m"},
            {"thickness", "Thickness",   0.008f, 0.12f, 0.032f, 1.0f, "m"},
            {"bowZ",      "Forward Bow", 0.0f,   1.5f, 0.25f,  1.0f, "m"},
            {"color",     "Color",       0.0f,   7.0f, 2.0f,   1.0f, "", "Cyan|Amber|Coral|Emerald|Violet|White|Gold|Red", 1.0f},
        };
        return kP;
    }
    void prepare(double, size_t) override {}
    void reset() noexcept override {}
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) desc_.sag = std::clamp(v, 0.0f, 2.5f);
        else if (idx == 1) desc_.thickness = std::clamp(v, 0.008f, 0.12f);
        else if (idx == 2) desc_.bowZ = std::clamp(v, 0.0f, 1.5f);
        else if (idx == 3) desc_.colorIndex = static_cast<uint8_t>(std::clamp(static_cast<int>(std::round(v)), 0, 7));
    }
    [[nodiscard]] const core::scene::Cable3DDesc* asCable3D() const noexcept override { return &desc_; }
    void processSubBlock(const core::ProcessContext&, std::span<const core::PortView>, std::span<core::PortView> outputs) noexcept override
    {
        if (!outputs.empty())
            emit3dToken(outputs[0], 3019.0);
    }

private:
    core::scene::Cable3DDesc desc_{};
};

} // namespace

void register_scene3d_view(NodeRegistry& r) { r.registerType<Scene3DViewNode>("Scene 3D View", "Scene 3D"); }
void register_scene3d_camera(NodeRegistry& r) { r.registerType<Scene3DCameraNode>("Scene 3D Camera", "Scene 3D"); }
void register_scene3d_shape(NodeRegistry& r) { r.registerType<Scene3DShapeNode>("Scene 3D Shape", "Scene 3D"); }
void register_scene3d_model(NodeRegistry& r) { r.registerType<Scene3DModelNode>("Scene 3D Model", "Scene 3D"); }
void register_scene3d_material(NodeRegistry& r) { r.registerType<Scene3DMaterialNode>("Scene 3D Material", "Scene 3D"); }
void register_scene3d_material_mix(NodeRegistry& r) { r.registerType<Scene3DMaterialMixNode>("Scene 3D Material Mix", "Scene 3D"); }
void register_scene3d_light(NodeRegistry& r) { r.registerType<Scene3DLightNode>("Scene 3D Light", "Scene 3D"); }
void register_scene3d_sky(NodeRegistry& r) { r.registerType<Scene3DSkyNode>("Scene 3D Sky", "Scene 3D"); }
void register_scene3d_fog(NodeRegistry& r) { r.registerType<Scene3DFogNode>("Scene 3D Fog", "Scene 3D"); }
void register_scene3d_env_map(NodeRegistry& r) { r.registerType<Scene3DEnvMapNode>("Scene 3D Env Map", "Scene 3D"); }
void register_scene3d_group(NodeRegistry& r) { r.registerType<Scene3DGroupNode>("Scene 3D Group", "Scene 3D"); }
void register_scene3d_clones(NodeRegistry& r) { r.registerType<Scene3DClonesNode>("Scene 3D Clones", "Scene 3D"); }
void register_scene3d_join(NodeRegistry& r) { r.registerType<Scene3DJoinNode>("Scene 3D Join", "Scene 3D"); }
void register_scene3d_subdivide(NodeRegistry& r) { r.registerType<Scene3DSubdivideNode>("Scene 3D Subdivide", "Scene 3D"); }
void register_scene3d_displace(NodeRegistry& r) { r.registerType<Scene3DDisplaceNode>("Scene 3D Displace", "Scene 3D"); }
void register_scene3d_particles(NodeRegistry& r) { r.registerType<Scene3DParticlesNode>("Scene 3D Particles", "Scene 3D"); }
void register_scene3d_control(NodeRegistry& r) { r.registerType<Scene3DControlNode>("Scene 3D Control", "Scene 3D"); }
void register_scene3d_jack(NodeRegistry& r) { r.registerType<Scene3DJackNode>("Scene 3D Jack", "Scene 3D"); }
void register_scene3d_cable(NodeRegistry& r) { r.registerType<Scene3DCableNode>("Scene 3D Cable", "Scene 3D"); }

void registerSceneNodes3D(NodeRegistry& r)
{
    register_scene3d_view(r);
    register_scene3d_camera(r);
    register_scene3d_shape(r);
    register_scene3d_model(r);
    register_scene3d_material(r);
    register_scene3d_material_mix(r);
    register_scene3d_light(r);
    register_scene3d_sky(r);
    register_scene3d_fog(r);
    register_scene3d_env_map(r);
    register_scene3d_group(r);
    register_scene3d_clones(r);
    register_scene3d_join(r);
    register_scene3d_subdivide(r);
    register_scene3d_displace(r);
    register_scene3d_particles(r);
    register_scene3d_control(r);
    register_scene3d_jack(r);
    register_scene3d_cable(r);
}

} // namespace plugit::nodes
