#include "plugit/nodes/SceneNodes.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/SelectiveNodes.h"
#include <algorithm>
#include <array>
#include <cmath>

namespace plugit::nodes {

namespace {

inline void emitCtrlAtom(core::PortView& dst, core::DataAtom::Kind kind, double val) noexcept
{
    if (dst.dataCount != nullptr && !dst.dataEvents.empty()) {
        dst.dataEvents[0] = core::DataAtom{kind, val, 0u};
        *dst.dataCount = 1;
    }
}

// 1-7: Headless Scene Controls with custom replaceable Body / Pointer / Track / Fill / Thumb slots (5.87)
class HeadlessSceneControlNode final : public SceneGraphNodeBase {
public:
    HeadlessSceneControlNode(std::string typeId, core::scene::SceneControlKind kind)
        : typeId_(std::move(typeId))
    {
        desc_.kind = kind;
    }

    const char* getTypeId() const noexcept override { return typeId_.c_str(); }
    std::span<const core::PortDescriptor> getPorts() const noexcept override
    {
        static constexpr core::PortDescriptor kPorts[] = {
            {"bodyObj",    core::SignalType::SceneObject, false},
            {"pointerObj", core::SignalType::SceneObject, false},
            {"trackObj",   core::SignalType::SceneObject, false},
            {"fillObj",    core::SignalType::SceneObject, false},
            {"thumbObj",   core::SignalType::SceneObject, false},
            {"valueOut",   core::SignalType::CV,          true},
            {"posOut",     core::SignalType::CV,          true},
            {"valueYOut",  core::SignalType::CV,          true},
            {"trigOut",    core::SignalType::Data,        true},
            {"objectOut",  core::SignalType::SceneObject, true},
        };
        return kPorts;
    }

    std::span<const core::ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr core::ParameterDescriptor kParams[] = {
            {"value",     "Value",          0.0f, 1.0f, 0.5f, 1.0f, ""},
            {"valueY",    "Value Y",        0.0f, 1.0f, 0.5f, 1.0f, ""},
            {"active",    "Active",         0.0f, 1.0f, 1.0f, 1.0f, ""},
            {"glissando", "GlissandoGrp",   0.0f, 16.0f, 0.0f, 1.0f, "", "", 1.0f},
        };
        return kParams;
    }

    void prepare(double, size_t) override {}
    void reset() noexcept override {}
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) {
            const float c = std::clamp(v, 0.0f, 1.0f);
            valX_.store(c, std::memory_order_relaxed);
            desc_.value = c;
        } else if (idx == 1) {
            const float c = std::clamp(v, 0.0f, 1.0f);
            valY_.store(c, std::memory_order_relaxed);
            desc_.valueY = c;
        } else if (idx == 2) {
            active_.store(v >= 0.5f, std::memory_order_relaxed);
            desc_.active = (v >= 0.5f);
        } else if (idx == 3) {
            glissandoGroupId_.store(std::clamp(static_cast<int>(std::round(v)), 0, 16), std::memory_order_relaxed);
        }
    }

    bool setProgramSource(std::string_view source, std::string*) override
    {
        desc_.menuSpec = std::string(source);
        return true;
    }
    [[nodiscard]] std::string_view getProgramSource() const noexcept override { return desc_.menuSpec; }
    [[nodiscard]] const core::scene::SceneControlDesc* asSceneControlDesc() const noexcept override { return &desc_; }

    void processSubBlock(const core::ProcessContext& ctx, std::span<const core::PortView> inputs, std::span<core::PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, core::kSubBlockSize);
        const float vx = valX_.load(std::memory_order_relaxed);
        const float vy = valY_.load(std::memory_order_relaxed);

        for (size_t i = 0; i < n; ++i) {
            outputs[0].audioOrCv[i] = vx;
            outputs[1].audioOrCv[i] = vx;
            outputs[2].audioOrCv[i] = vy;
        }

        const bool fireTrig = (desc_.kind == core::scene::SceneControlKind::Button || desc_.kind == core::scene::SceneControlKind::Toggle)
                           && (std::abs(vx - prevVal_) > 0.25f) && (vx >= 0.5f);
        if (fireTrig)
            emitCtrlAtom(outputs[3], core::DataAtom::Kind::Bang, 1.0);
        else if (outputs[3].dataCount)
            *outputs[3].dataCount = 0;

        prevVal_ = vx;
        (void)inputs;
        emitCtrlAtom(outputs[4], core::DataAtom::Kind::Float, static_cast<double>(static_cast<uint32_t>(desc_.kind) + 200u));
    }

private:
    std::string typeId_;
    core::scene::SceneControlDesc desc_{};
    std::atomic<float> valX_{0.5f};
    std::atomic<float> valY_{0.5f};
    std::atomic<bool> active_{true};
    std::atomic<int> glissandoGroupId_{0};
    float prevVal_ = 0.0f;
};

// 8-11: Typed Wireless Send / Receive / Sub Send / Sub Receive (5.88)
class SceneTypedBusNode final : public SceneGraphNodeBase {
public:
    SceneTypedBusNode(std::string typeId, bool isReceive, bool isSubgraph)
        : typeId_(std::move(typeId)), isReceive_(isReceive), isSubgraph_(isSubgraph)
    {}

    const char* getTypeId() const noexcept override { return typeId_.c_str(); }
    std::span<const core::PortDescriptor> getPorts() const noexcept override
    {
        if (isReceive_) {
            static constexpr core::PortDescriptor kRx[] = {
                {"objectOut",   core::SignalType::SceneObject,   true},
                {"materialOut", core::SignalType::SceneMaterial, true},
                {"surfaceOut",  core::SignalType::SceneSurface,  true},
            };
            return kRx;
        }
        static constexpr core::PortDescriptor kTx[] = {
            {"objectIn",   core::SignalType::SceneObject,   false},
            {"materialIn", core::SignalType::SceneMaterial, false},
            {"surfaceIn",  core::SignalType::SceneSurface,  false},
        };
        return kTx;
    }
    std::span<const core::ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr core::ParameterDescriptor kP[] = {
            {"channel", "Bus Channel", 0.0f, 31.0f, 0.0f, 1.0f, "", "", 1.0f},
        };
        return kP;
    }
    void prepare(double, size_t) override {}
    void reset() noexcept override {}
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) channel_ = static_cast<uint32_t>(std::clamp(static_cast<int>(v), 0, 31));
    }
    bool setProgramSource(std::string_view busName, std::string*) override
    {
        busName_ = std::string(busName);
        return true;
    }
    [[nodiscard]] std::string_view getProgramSource() const noexcept override { return busName_; }

    void processSubBlock(const core::ProcessContext&, std::span<const core::PortView>, std::span<core::PortView> outputs) noexcept override
    {
        const double token = static_cast<double>((isSubgraph_ ? 900u : 800u) + channel_);
        for (auto& out : outputs)
            emitCtrlAtom(out, core::DataAtom::Kind::Float, token);
    }

private:
    std::string typeId_;
    bool isReceive_ = false;
    bool isSubgraph_ = false;
    uint32_t channel_ = 0;
    std::string busName_{"DefaultBus"};
};

} // namespace

#define PLUGIT_DEFINE_SCENE_CTRL_REG(fnName, typeStr, enumVal) \
void fnName(NodeRegistry& registry) { \
    HeadlessSceneControlNode proto(typeStr, enumVal); \
    registry.registerNode({typeStr, typeStr, "Scene Controls", \
        std::vector<core::PortDescriptor>(proto.getPorts().begin(), proto.getPorts().end()), \
        std::vector<core::ParameterDescriptor>(proto.getParameters().begin(), proto.getParameters().end())}, \
        []() { return std::make_unique<HeadlessSceneControlNode>(typeStr, enumVal); }); \
}

#define PLUGIT_DEFINE_SCENE_BUS_REG(fnName, typeStr, isRx, isSub) \
void fnName(NodeRegistry& registry) { \
    SceneTypedBusNode proto(typeStr, isRx, isSub); \
    registry.registerNode({typeStr, typeStr, "Scene Routing", \
        std::vector<core::PortDescriptor>(proto.getPorts().begin(), proto.getPorts().end()), \
        std::vector<core::ParameterDescriptor>(proto.getParameters().begin(), proto.getParameters().end())}, \
        []() { return std::make_unique<SceneTypedBusNode>(typeStr, isRx, isSub); }); \
}

PLUGIT_DEFINE_SCENE_CTRL_REG(register_scene_knob,      "scene.knob",      core::scene::SceneControlKind::Knob)
PLUGIT_DEFINE_SCENE_CTRL_REG(register_scene_slider,    "scene.slider",    core::scene::SceneControlKind::Slider)
PLUGIT_DEFINE_SCENE_CTRL_REG(register_scene_button,    "scene.button",    core::scene::SceneControlKind::Button)
PLUGIT_DEFINE_SCENE_CTRL_REG(register_scene_toggle,    "scene.toggle",    core::scene::SceneControlKind::Toggle)
PLUGIT_DEFINE_SCENE_CTRL_REG(register_scene_menu,      "scene.menu",      core::scene::SceneControlKind::Menu)
PLUGIT_DEFINE_SCENE_CTRL_REG(register_scene_game_menu, "scene.game_menu", core::scene::SceneControlKind::GameMenu)
PLUGIT_DEFINE_SCENE_CTRL_REG(register_scene_xy_pad,    "scene.xy_pad",    core::scene::SceneControlKind::XyPad)

PLUGIT_DEFINE_SCENE_BUS_REG(register_scene_send,        "scene.send",        false, false)
PLUGIT_DEFINE_SCENE_BUS_REG(register_scene_receive,     "scene.receive",     true,  false)
PLUGIT_DEFINE_SCENE_BUS_REG(register_scene_sub_send,    "scene.sub_send",    false, true)
PLUGIT_DEFINE_SCENE_BUS_REG(register_scene_sub_receive, "scene.sub_receive", true,  true)

void registerSceneNodesControls(NodeRegistry& r)
{
    register_scene_knob(r);
    register_scene_slider(r);
    register_scene_button(r);
    register_scene_toggle(r);
    register_scene_menu(r);
    register_scene_game_menu(r);
    register_scene_xy_pad(r);
    register_scene_send(r);
    register_scene_receive(r);
    register_scene_sub_send(r);
    register_scene_sub_receive(r);
}

} // namespace plugit::nodes
