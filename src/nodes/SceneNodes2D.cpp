#include "plugit/nodes/SceneNodes.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/SelectiveNodes.h"
#include "plugit/core/scene/MultipassShaderParser.h"
#include "plugit/core/scene/SceneScriptEngine.h"
#include "plugit/core/scene/SvgPathTessellator.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <mutex>

namespace plugit::nodes {

namespace {

inline float sanitizeSceneFloat(float x) noexcept
{
    return std::isfinite(x) ? std::clamp(x, -16.0f, 16.0f) : 0.0f;
}

inline void emitSceneTokenAtom(core::PortView& dst, double numericId) noexcept
{
    if (dst.dataCount != nullptr && !dst.dataEvents.empty()) {
        dst.dataEvents[0] = core::DataAtom{core::DataAtom::Kind::Float, numericId, 0u};
        *dst.dataCount = 1;
    }
}

// 1. scene.root — Node-based Scene container accepting Audio In A/B, Code, Zones, Set, Objects, P1..P8
class SceneRootNode final : public SceneGraphNodeBase {
public:
    const char* getTypeId() const noexcept override { return "scene.root"; }
    std::span<const core::PortDescriptor> getPorts() const noexcept override
    {
        static constexpr core::PortDescriptor kPorts[] = {
            {"inA",       core::SignalType::Audio,       false},
            {"inB",       core::SignalType::Audio,       false},
            {"code",      core::SignalType::Data,        false},
            {"zones",     core::SignalType::Data,        false},
            {"objects",   core::SignalType::SceneObject, false},
            {"p1",        core::SignalType::CV,          false},
            {"p2",        core::SignalType::CV,          false},
            {"speed",     core::SignalType::CV,          false},
            {"reset",     core::SignalType::Data,        false},
            {"outA",      core::SignalType::Audio,       true},
            {"outB",      core::SignalType::Audio,       true},
            {"zoneValue", core::SignalType::CV,          true},
            {"zonePos",   core::SignalType::CV,          true},
            {"mouseX",    core::SignalType::CV,          true},
            {"mouseY",    core::SignalType::CV,          true},
            {"mouseDown", core::SignalType::Data,        true},
            {"fps",       core::SignalType::CV,          true},
        };
        return kPorts;
    }
    std::span<const core::ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr core::ParameterDescriptor kParams[] = {
            {"resolution",  "Resolution",  0.0f, 2.0f, 0.0f, 1.0f, "", "Full|Half|Quarter", 1.0f},
            {"frameRate",   "Frame Rate",  0.0f, 1.0f, 1.0f, 1.0f, "", "30 fps|60 fps", 1.0f},
            {"speed",       "Speed",       0.0f, 4.0f, 1.0f, 1.0f, "x"},
            {"transparent", "Transparent", 0.0f, 1.0f, 0.0f, 1.0f, ""},
            {"keyboard",    "Keyboard",    0.0f, 1.0f, 0.0f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double, size_t) override { reset(); }
    void reset() noexcept override { activeFps_ = (frameRateMode_ == 0) ? 30.0f : 60.0f; }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) cfg_.resolution = static_cast<core::scene::SceneResolutionMode>(std::clamp(static_cast<int>(v), 0, 2));
        else if (idx == 1) {
            frameRateMode_ = std::clamp(static_cast<int>(v), 0, 1);
            cfg_.frameRate = frameRateMode_ == 0 ? core::scene::SceneFrameRateMode::Fps30 : core::scene::SceneFrameRateMode::Fps60;
            activeFps_ = frameRateMode_ == 0 ? 30.0f : 60.0f;
        }
        else if (idx == 2) cfg_.speed = std::clamp(v, 0.0f, 4.0f);
        else if (idx == 3) cfg_.transparentBackground = (v >= 0.5f);
        else if (idx == 4) cfg_.captureKeyboard = (v >= 0.5f);
    }
    [[nodiscard]] const core::scene::SceneConfigDesc* asSceneConfig() const noexcept override { return &cfg_; }

    void processSubBlock(const core::ProcessContext& ctx, std::span<const core::PortView> inputs, std::span<core::PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, core::kSubBlockSize);
        for (size_t i = 0; i < n; ++i) {
            outputs[0].audioOrCv[i] = sanitizeSceneFloat(inputs[0].audioOrCv[i]);
            outputs[1].audioOrCv[i] = sanitizeSceneFloat(inputs[1].audioOrCv[i]);
            outputs[2].audioOrCv[i] = sharedInputBank_ ? sharedInputBank_->zoneValue(0) : 0.5f;
            outputs[3].audioOrCv[i] = sharedInputBank_ ? sharedInputBank_->zonePosX(0) : 0.5f;
            outputs[4].audioOrCv[i] = sharedInputBank_ ? sharedInputBank_->mouseX() : 0.5f;
            outputs[5].audioOrCv[i] = sharedInputBank_ ? sharedInputBank_->mouseY() : 0.5f;
            outputs[7].audioOrCv[i] = activeFps_;
        }
        if (sharedInputBank_ && inputs.size() > 6 && !inputs[5].audioOrCv.empty()) {
            sharedInputBank_->setCvParam(0, inputs[5].audioOrCv[0]);
            sharedInputBank_->setCvParam(1, inputs[6].audioOrCv[0]);
        }
        const bool mDown = sharedInputBank_ && (sharedInputBank_->mouseDown() >= 0.5f);
        if (mDown && !prevMouseDown_ && outputs.size() > 6 && outputs[6].dataCount) {
            outputs[6].dataEvents[0] = core::DataAtom{core::DataAtom::Kind::Bang, 1.0, 0u};
            *outputs[6].dataCount = 1;
        } else if (outputs.size() > 6 && outputs[6].dataCount) {
            *outputs[6].dataCount = 0;
        }
        prevMouseDown_ = mDown;
    }

private:
    core::scene::SceneConfigDesc cfg_{};
    int frameRateMode_ = 1;
    float activeFps_ = 60.0f;
    bool prevMouseDown_ = false;
};

// 2. scene.shader_code — Multipass GLSL shader source node with live error line diagnostics (5.77)
class SceneShaderCodeNode final : public SceneGraphNodeBase {
public:
    SceneShaderCodeNode()
    {
        setProgramSource("void mainImage(out vec4 fragColor, in vec2 fragCoord) {\n    vec2 uv = fragCoord / iResolution;\n    fragColor = vec4(uv, 0.5 + 0.5 * sin(iTime), 1.0);\n}\n");
    }
    const char* getTypeId() const noexcept override { return "scene.shader_code"; }
    std::span<const core::PortDescriptor> getPorts() const noexcept override
    {
        static constexpr core::PortDescriptor kP[] = {{"codeOut", core::SignalType::Data, true}};
        return kP;
    }
    void prepare(double, size_t) override {}
    void reset() noexcept override {}
    void setParameter(uint32_t, float) noexcept override {}

    bool setProgramSource(std::string_view source, std::string* errOut = nullptr) override
    {
        const auto parsed = core::scene::MultipassShaderParser::parse(source);
        std::lock_guard<std::mutex> lock(srcMutex_);
        source_ = std::string(source);
        parsed_ = parsed;
        if (!parsed.valid) {
            lastDiag_ = "L" + std::to_string(parsed.errorLine1Based) + ": " + parsed.errorMessage;
            if (errOut) *errOut = lastDiag_;
            return false;
        }
        lastDiag_.clear();
        return true;
    }
    [[nodiscard]] std::string_view getProgramSource() const noexcept override
    {
        std::lock_guard<std::mutex> lock(srcMutex_);
        return source_;
    }
    [[nodiscard]] std::string lastCompileDiagnostic() const override
    {
        std::lock_guard<std::mutex> lock(srcMutex_);
        return lastDiag_;
    }

    void processSubBlock(const core::ProcessContext&, std::span<const core::PortView>, std::span<core::PortView> outputs) noexcept override
    {
        emitSceneTokenAtom(outputs[0], 7701.0);
    }

private:
    mutable std::mutex srcMutex_;
    std::string source_;
    core::scene::ParsedMultipassShader parsed_{};
    std::string lastDiag_;
};

// 3. scene.zone — Interactive daisy-chained Zone up to 32 per Scene (all 8 types) (5.78)
class SceneZoneNode final : public SceneGraphNodeBase {
public:
    const char* getTypeId() const noexcept override { return "scene.zone"; }
    std::span<const core::PortDescriptor> getPorts() const noexcept override
    {
        static constexpr core::PortDescriptor kP[] = {
            {"zonesIn",  core::SignalType::Data, false},
            {"zonesOut", core::SignalType::Data, true},
            {"value",    core::SignalType::CV,   true},
            {"posX",     core::SignalType::CV,   true},
            {"bangOut",  core::SignalType::Data, true},
        };
        return kP;
    }
    std::span<const core::ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr core::ParameterDescriptor kParams[] = {
            {"type",      "Zone Type",  0.0f, 7.0f, 0.0f, 1.0f, "", "Knob|Slider|Button|Toggle|Radio|XY|Rotate|Drag", 1.0f},
            {"zoneIndex", "Zone Index", 0.0f, 31.0f, 0.0f, 1.0f, "", "", 1.0f},
            {"value",     "Value",      0.0f, 1.0f, 0.5f, 1.0f, ""},
            {"showZones", "Show Zones", 0.0f, 1.0f, 1.0f, 1.0f, "", "Hide|Show", 1.0f},
        };
        return kParams;
    }
    void prepare(double, size_t) override {}
    void reset() noexcept override {}
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) desc_.type = static_cast<core::scene::ZoneType>(std::clamp(static_cast<int>(v), 0, 7));
        else if (idx == 1) desc_.zoneIndex = static_cast<uint32_t>(std::clamp(static_cast<int>(v), 0, 31));
        else if (idx == 2) {
            val_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
            desc_.defaultValue = val_.load(std::memory_order_relaxed);
            if (sharedInputBank_) sharedInputBank_->setZoneState(desc_.zoneIndex, desc_.defaultValue, desc_.defaultValue, desc_.defaultValue);
        } else if (idx == 3) {
            desc_.showZones = (v >= 0.5f);
        }
    }
    [[nodiscard]] const core::scene::ZoneDesc* asZoneDesc() const noexcept override { return &desc_; }

    void processSubBlock(const core::ProcessContext& ctx, std::span<const core::PortView> inputs, std::span<core::PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, core::kSubBlockSize);
        const float v = sharedInputBank_ ? sharedInputBank_->zoneValue(desc_.zoneIndex) : val_.load(std::memory_order_relaxed);
        const float px = sharedInputBank_ ? sharedInputBank_->zonePosX(desc_.zoneIndex) : v;
        double chainedCount = static_cast<double>(desc_.zoneIndex + 1u);
        if (!inputs.empty() && inputs[0].dataCount != nullptr && *inputs[0].dataCount > 0)
            chainedCount = std::max(chainedCount, inputs[0].dataEvents[0].numericValue + 1.0);
        emitSceneTokenAtom(outputs[0], chainedCount);
        for (size_t i = 0; i < n; ++i) {
            outputs[1].audioOrCv[i] = v;
            outputs[2].audioOrCv[i] = px;
        }
        const bool pressed = sharedInputBank_ ? sharedInputBank_->zonePressed(desc_.zoneIndex) : false;
        const bool risingPress = (pressed && !prevPressed_)
            || (desc_.type == core::scene::ZoneType::Button && v > 0.5f && prevVal_ <= 0.5f);
        prevPressed_ = pressed;
        prevVal_ = v;
        if (outputs[3].dataCount) {
            if (risingPress && !outputs[3].dataEvents.empty()) {
                outputs[3].dataEvents[0] = core::DataAtom{core::DataAtom::Kind::Bang, 1.0, 0u};
                *outputs[3].dataCount = 1;
            } else {
                *outputs[3].dataCount = 0;
            }
        }
    }

private:
    core::scene::ZoneDesc desc_{};
    std::atomic<float> val_{0.5f};
    bool prevPressed_ = false;
    float prevVal_ = 0.0f;
};

// 4. scene.script — Retained-mode imperative script on dedicated background thread w/ 2s watchdog (5.81)
class SceneScriptNode final : public SceneGraphNodeBase {
public:
    SceneScriptNode() : worker_(2000)
    {
        setProgramSource("canvas(1);\nc.rect(20, 20, \"calc(50%w - 20)\", 40, \"hero\");\nout(1, 0.75);\n");
    }
    const char* getTypeId() const noexcept override { return "scene.script"; }
    std::span<const core::PortDescriptor> getPorts() const noexcept override
    {
        static constexpr core::PortDescriptor kP[] = {
            {"inCv",    core::SignalType::CV,          false},
            {"objects", core::SignalType::SceneObject, true},
            {"out1",    core::SignalType::CV,          true},
            {"out2",    core::SignalType::CV,          true},
            {"midiOut", core::SignalType::Midi,        true},
        };
        return kP;
    }
    void prepare(double, size_t) override {}
    void reset() noexcept override {}
    void setParameter(uint32_t, float) noexcept override {}

    bool setProgramSource(std::string_view source, std::string* errOut = nullptr) override
    {
        std::string copy;
        {
            std::lock_guard<std::mutex> lock(srcMutex_);
            source_ = std::string(source);
            copy = source_;
        }
        worker_.submitScript(copy, 0.0, 2000);
        if (errOut) *errOut = worker_.lastError();
        return true;
    }
    [[nodiscard]] std::string_view getProgramSource() const noexcept override
    {
        std::lock_guard<std::mutex> lock(srcMutex_);
        return source_;
    }
    [[nodiscard]] std::string lastCompileDiagnostic() const override { return worker_.lastError(); }
    [[nodiscard]] core::scene::SceneScriptWorker* asScriptWorker() noexcept override { return &worker_; }

    void processSubBlock(const core::ProcessContext& ctx, std::span<const core::PortView> inputs, std::span<core::PortView> outputs) noexcept override
    {
        if (!inputs.empty() && !inputs[0].audioOrCv.empty())
            worker_.setCvInput(0, sanitizeSceneFloat(inputs[0].audioOrCv[0]));

        const size_t n = std::min(ctx.numSamples, core::kSubBlockSize);
        if (!outputs.empty())
            emitSceneTokenAtom(outputs[0], 8101.0);
        const float o1 = sanitizeSceneFloat(worker_.readOutput(1));
        const float o2 = sanitizeSceneFloat(worker_.readOutput(2));
        if (outputs.size() >= 3) {
            for (size_t i = 0; i < n; ++i) {
                if (i < outputs[1].audioOrCv.size()) outputs[1].audioOrCv[i] = o1;
                if (i < outputs[2].audioOrCv.size()) outputs[2].audioOrCv[i] = o2;
            }
        }
        if (outputs.size() >= 4 && outputs[3].midiCount != nullptr && !outputs[3].midiEvents.empty()) {
            std::array<core::scene::ScriptNoteEvent, 32> buf{};
            const size_t drained = worker_.drainMidiNotesNoexcept(buf);
            size_t count = *outputs[3].midiCount;
            const size_t cap = outputs[3].midiEvents.size();
            for (size_t i = 0; i < drained && count < cap; ++i) {
                outputs[3].midiEvents[count++] = core::MidiEvent{
                    buf[i].status,
                    static_cast<uint8_t>(buf[i].note & 0x7fu),
                    static_cast<uint8_t>(buf[i].velocity & 0x7fu),
                    0u
                };
            }
            *outputs[3].midiCount = count;
        }
    }

private:
    core::scene::SceneScriptWorker worker_;
    mutable std::mutex srcMutex_;
    std::string source_;
};

// Reusable 2D primitive/text/svg/wave/image node implementation (5.82 - 5.86)
class Scene2DPrimitiveNode final : public SceneGraphNodeBase {
public:
    Scene2DPrimitiveNode(std::string typeId, core::scene::Scene2DPrimKind kind, bool withCvMod = false)
        : typeId_(std::move(typeId)), withCvMod_(withCvMod)
    {
        desc_.kind = kind;
        if (kind == core::scene::Scene2DPrimKind::PathSvg)
            setProgramSource("M 0 0 L 100 0 L 100 100 L 0 100 Z");
        else if (kind == core::scene::Scene2DPrimKind::Text)
            setProgramSource("PLUGIT SCENE");
    }

    const char* getTypeId() const noexcept override { return typeId_.c_str(); }
    std::span<const core::PortDescriptor> getPorts() const noexcept override
    {
        if (desc_.kind == core::scene::Scene2DPrimKind::Wave) {
            static constexpr core::PortDescriptor kWavePorts[] = {
                {"audioIn",   core::SignalType::Audio,       false},
                {"objectOut", core::SignalType::SceneObject, true},
            };
            return kWavePorts;
        }
        if (withCvMod_) {
            static constexpr core::PortDescriptor kModPorts[] = {
                {"inObj",     core::SignalType::SceneObject, false},
                {"cvA",       core::SignalType::CV,          false},
                {"cvB",       core::SignalType::CV,          false},
                {"objectOut", core::SignalType::SceneObject, true},
            };
            return kModPorts;
        }
        static constexpr core::PortDescriptor kStdPorts[] = {
            {"inObj",     core::SignalType::SceneObject, false},
            {"objectOut", core::SignalType::SceneObject, true},
        };
        return kStdPorts;
    }

    std::span<const core::ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr core::ParameterDescriptor kParams[] = {
            {"x",       "X",        0.0f, 1.0f, 0.5f, 1.0f, ""},
            {"y",       "Y",        0.0f, 1.0f, 0.5f, 1.0f, ""},
            {"w",       "Width",    0.01f, 1.0f, 0.25f, 1.0f, ""},
            {"h",       "Height",   0.01f, 1.0f, 0.25f, 1.0f, ""},
            {"rotDeg",  "Rotation", -360.0f, 360.0f, 0.0f, 1.0f, "deg"},
            {"trail",   "Trail",    0.0f, 10.0f, 0.0f, 1.0f, "s"},
            {"blend",   "Blend",    0.0f, 3.0f, 0.0f, 1.0f, "", "Normal|Add|Multiply|Screen", 1.0f},
        };
        return kParams;
    }

    void prepare(double, size_t) override {}
    void reset() noexcept override {}
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) desc_.x = v;
        else if (idx == 1) desc_.y = v;
        else if (idx == 2) desc_.w = v;
        else if (idx == 3) desc_.h = v;
        else if (idx == 4) desc_.rotationDeg = v;
        else if (idx == 5) desc_.trailSeconds = std::clamp(v, 0.0f, 10.0f);
        else if (idx == 6) desc_.blendMode = static_cast<core::scene::SceneBlendMode>(std::clamp(static_cast<int>(v), 0, 3));
    }

    bool setProgramSource(std::string_view source, std::string* errOut = nullptr) override
    {
        (void)errOut;
        desc_.textOrSvgOrPath = std::string(source);
        if (desc_.kind == core::scene::Scene2DPrimKind::PathSvg)
            svgCache_ = core::scene::SvgPathTessellator::tessellate(source);
        return true;
    }
    [[nodiscard]] std::string_view getProgramSource() const noexcept override { return desc_.textOrSvgOrPath; }
    [[nodiscard]] const core::scene::Scene2DNodeDesc* asScene2DDesc() const noexcept override { return &desc_; }

    void processSubBlock(const core::ProcessContext& ctx, std::span<const core::PortView> inputs, std::span<core::PortView> outputs) noexcept override
    {
        if (desc_.kind == core::scene::Scene2DPrimKind::Wave && !inputs.empty() && !inputs[0].audioOrCv.empty()) {
            const size_t n = std::min(ctx.numSamples, core::kSubBlockSize);
            float peak = 0.0f;
            for (size_t i = 0; i < n; ++i)
                peak = std::max(peak, std::abs(inputs[0].audioOrCv[i]));
            lastWavePeak_.store(peak, std::memory_order_relaxed);
        }
        emitSceneTokenAtom(outputs.back(), static_cast<double>(static_cast<uint32_t>(desc_.kind) + 100u));
    }

private:
    std::string typeId_;
    bool withCvMod_ = false;
    core::scene::Scene2DNodeDesc desc_{};
    core::scene::SvgTessellationResult svgCache_{};
    std::atomic<float> lastWavePeak_{0.0f};
};

} // namespace

// Selective registration implementations for Wave 1 (15 Scene 2D nodes)
#define PLUGIT_DEFINE_SCENE2D_REG(fnName, typeStr, enumVal, cvFlag) \
void fnName(NodeRegistry& registry) { \
    registry.registerNode({typeStr, typeStr, "Scene 2D", \
        std::vector<core::PortDescriptor>(Scene2DPrimitiveNode(typeStr, enumVal, cvFlag).getPorts().begin(), Scene2DPrimitiveNode(typeStr, enumVal, cvFlag).getPorts().end()), \
        std::vector<core::ParameterDescriptor>(Scene2DPrimitiveNode(typeStr, enumVal, cvFlag).getParameters().begin(), Scene2DPrimitiveNode(typeStr, enumVal, cvFlag).getParameters().end())}, \
        []() { return std::make_unique<Scene2DPrimitiveNode>(typeStr, enumVal, cvFlag); }); \
}

void register_scene_root(NodeRegistry& registry) { registry.registerType<SceneRootNode>("Scene Root", "Scene"); }
void register_scene_shader_code(NodeRegistry& registry) { registry.registerType<SceneShaderCodeNode>("Shader Code", "Scene"); }
void register_scene_zone(NodeRegistry& registry) { registry.registerType<SceneZoneNode>("Scene Zone", "Scene"); }
void register_scene_script(NodeRegistry& registry) { registry.registerType<SceneScriptNode>("Scene Script", "Scene"); }
PLUGIT_DEFINE_SCENE2D_REG(register_scene_group, "scene.group", core::scene::Scene2DPrimKind::Group, false)
PLUGIT_DEFINE_SCENE2D_REG(register_scene_rect, "scene.rect", core::scene::Scene2DPrimKind::Rect, false)
PLUGIT_DEFINE_SCENE2D_REG(register_scene_circle, "scene.circle", core::scene::Scene2DPrimKind::Circle, false)
PLUGIT_DEFINE_SCENE2D_REG(register_scene_line, "scene.line", core::scene::Scene2DPrimKind::Line, false)
PLUGIT_DEFINE_SCENE2D_REG(register_scene_arc, "scene.arc", core::scene::Scene2DPrimKind::Arc, false)
PLUGIT_DEFINE_SCENE2D_REG(register_scene_polygon, "scene.polygon", core::scene::Scene2DPrimKind::Polygon, false)
PLUGIT_DEFINE_SCENE2D_REG(register_scene_object, "scene.object", core::scene::Scene2DPrimKind::ObjectJson, true)
PLUGIT_DEFINE_SCENE2D_REG(register_scene_path, "scene.path", core::scene::Scene2DPrimKind::PathSvg, false)
PLUGIT_DEFINE_SCENE2D_REG(register_scene_text, "scene.text", core::scene::Scene2DPrimKind::Text, false)
PLUGIT_DEFINE_SCENE2D_REG(register_scene_wave, "scene.wave", core::scene::Scene2DPrimKind::Wave, false)
PLUGIT_DEFINE_SCENE2D_REG(register_scene_image, "scene.image", core::scene::Scene2DPrimKind::Image, false)

void registerSceneNodes2D(NodeRegistry& r)
{
    register_scene_root(r);
    register_scene_shader_code(r);
    register_scene_zone(r);
    register_scene_script(r);
    register_scene_group(r);
    register_scene_rect(r);
    register_scene_circle(r);
    register_scene_line(r);
    register_scene_arc(r);
    register_scene_polygon(r);
    register_scene_object(r);
    register_scene_path(r);
    register_scene_text(r);
    register_scene_wave(r);
    register_scene_image(r);
}

} // namespace plugit::nodes
