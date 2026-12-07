#include "plugit/nodes/SceneNodes.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/SelectiveNodes.h"
#include "plugit/core/scene/GameWorldEngine.h"
#include <algorithm>
#include <array>
#include <cctype>
#include <cstdio>
#include <cstdlib>

namespace plugit::nodes {
namespace {

inline void emitGameData(core::PortView& dst, core::DataAtom::Kind kind, double val) noexcept
{
    if (dst.dataCount != nullptr && !dst.dataEvents.empty()) {
        dst.dataEvents[0] = core::DataAtom{kind, val, 0u};
        *dst.dataCount = 1;
    }
}

// 1. scene2d.world — 2D Level Engine (up to 8 levels, gravity, tiles) (5.117)
class Scene2DWorldNode final : public SceneGraphNodeBase {
public:
    const char* getTypeId() const noexcept override { return "scene2d.world"; }
    std::span<const core::PortDescriptor> getPorts() const noexcept override
    {
        static constexpr core::PortDescriptor kP[] = {
            {"layersIn", core::SignalType::SceneObject, false},
            {"worldOut", core::SignalType::SceneObject, true},
            {"levelOut", core::SignalType::CV,          true},
        };
        return kP;
    }
    std::span<const core::ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr core::ParameterDescriptor kP[] = {
            {"level",   "Active Level", 1.0f,  8.0f,  1.0f, 1.0f, "", "", 1.0f},
            {"gravity", "Gravity",      0.0f, 60.0f, 28.0f, 1.0f, "u/s2"},
        };
        return kP;
    }
    void prepare(double, size_t) override {}
    void reset() noexcept override {}
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) desc_.activeLevel = static_cast<uint32_t>(std::clamp(static_cast<int>(v), 1, 8));
        else if (idx == 1) desc_.gravity = std::clamp(v, 0.0f, 60.0f);
    }
    bool setProgramSource(std::string_view src, std::string*) override
    {
        desc_.tilemapSerialized = std::string(src);
        const size_t pipePos = desc_.tilemapSerialized.find('|');
        desc_.pieceMaskSerialized = (pipePos != std::string::npos) ? desc_.tilemapSerialized.substr(pipePos + 1) : "";
        return true;
    }
    [[nodiscard]] std::string_view getProgramSource() const noexcept override { return desc_.tilemapSerialized; }
    [[nodiscard]] const core::scene::World2DDesc* asWorld2D() const noexcept override { return &desc_; }
    void processSubBlock(const core::ProcessContext& ctx, std::span<const core::PortView>, std::span<core::PortView> outputs) noexcept override
    {
        emitGameData(outputs[0], core::DataAtom::Kind::Int, static_cast<double>(desc_.activeLevel));
        const size_t n = std::min(ctx.numSamples, core::kSubBlockSize);
        std::fill_n(outputs[1].audioOrCv.data(), n, static_cast<float>(desc_.activeLevel));
    }

private:
    core::scene::World2DDesc desc_{};
};

// 2. scene2d.background — 6-Layer Parallax Backdrop (5.117)
class Scene2DBackgroundNode final : public SceneGraphNodeBase {
public:
    const char* getTypeId() const noexcept override { return "scene2d.background"; }
    std::span<const core::PortDescriptor> getPorts() const noexcept override
    {
        static constexpr core::PortDescriptor kP[] = {
            {"camXIn", core::SignalType::CV,          false},
            {"bgOut",  core::SignalType::SceneObject, true},
        };
        return kP;
    }
    std::span<const core::ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr core::ParameterDescriptor kP[] = {
            {"layers", "Parallax Layers", 1.0f, 6.0f, 6.0f, 1.0f, "", "", 1.0f},
            {"scroll", "Scroll Speed",    0.0f, 4.0f, 1.0f, 1.0f, ""},
        };
        return kP;
    }
    void prepare(double, size_t) override {}
    void reset() noexcept override {}
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) layers_ = std::clamp(static_cast<int>(v), 1, 6);
        else if (idx == 1) scroll_ = v;
    }
    void processSubBlock(const core::ProcessContext&, std::span<const core::PortView>, std::span<core::PortView> outputs) noexcept override
    {
        emitGameData(outputs[0], core::DataAtom::Kind::Int, static_cast<double>(layers_));
    }

private:
    int layers_ = 6;
    float scroll_ = 1.0f;
};

// 3. scene2d.sprite — 16x16 / 32x32 Pixel Sprite (6 starter templates) (5.120)
class Scene2DSpriteNode final : public SceneGraphNodeBase {
public:
    Scene2DSpriteNode() { engine_.resize(16); engine_.loadTemplate("Hero"); syncCache(); }
    const char* getTypeId() const noexcept override { return "scene2d.sprite"; }
    std::span<const core::PortDescriptor> getPorts() const noexcept override
    {
        static constexpr core::PortDescriptor kP[] = {
            {"frameIn",   core::SignalType::CV,          false},
            {"spriteOut", core::SignalType::SceneObject, true},
        };
        return kP;
    }
    std::span<const core::ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr core::ParameterDescriptor kP[] = {
            {"grid",     "Grid Size", 0.0f, 1.0f, 0.0f, 1.0f, "", "16x16|32x32", 1.0f},
            {"template", "Template",  0.0f, 5.0f, 0.0f, 1.0f, "", "Hero|Knight|Wizard|Slime|Robot|Cat", 1.0f},
        };
        return kP;
    }
    void prepare(double, size_t) override { applyPendingUiUpdates(); }
    void reset() noexcept override {}
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) {
            const int g = (v >= 0.5f) ? 32 : 16;
            atomicGridSize_.store(static_cast<uint32_t>(g), std::memory_order_relaxed);
            pendingGridParam_.store(g, std::memory_order_release);
        } else if (idx == 1) {
            const int ti = std::clamp(static_cast<int>(v), 0, 5);
            pendingTemplateParam_.store(ti, std::memory_order_release);
        }
    }
    void applyPendingUiUpdates() override
    {
        static constexpr const char* kTmpl[] = {"Hero", "Knight", "Wizard", "Slime", "Robot", "Cat"};
        const int gp = pendingGridParam_.exchange(-1, std::memory_order_acq_rel);
        const int tp = pendingTemplateParam_.exchange(-1, std::memory_order_acq_rel);
        bool changed = false;
        if (gp > 0 && static_cast<uint32_t>(gp) != engine_.gridSize()) {
            engine_.resize(static_cast<uint32_t>(gp));
            engine_.loadTemplate(engine_.desc().templateKind);
            changed = true;
        }
        if (tp >= 0 && tp < 6) {
            engine_.loadTemplate(kTmpl[tp]);
            changed = true;
        }
        if (changed) {
            atomicGridSize_.store(engine_.gridSize(), std::memory_order_relaxed);
            syncCache();
        }
    }
    bool setProgramSource(std::string_view src, std::string* errOut = nullptr) override
    {
        if (src.empty()) {
            if (errOut) *errOut = "Empty sprite spec";
            return false;
        }
        const size_t c1 = src.find(':');
        if (c1 == std::string_view::npos) {
            engine_.loadTemplate(src);
            syncCache();
            return true;
        }
        const size_t c2 = src.find(':', c1 + 1);
        if (c2 == std::string_view::npos) {
            if (errOut) *errOut = "Expected gridSize:template:hex0,...";
            return false;
        }
        const uint32_t grid = (std::atoi(std::string(src.substr(0, c1)).c_str()) >= 24) ? 32u : 16u;
        const std::string tmpl(src.substr(c1 + 1, c2 - c1 - 1));
        engine_.resize(grid);
        if (!tmpl.empty()) engine_.mutableDesc().templateKind = tmpl;

        const bool isMultiFrame = (src.find(":F") != std::string_view::npos);
        std::string_view rest = src.substr(c2 + 1);
        if (rest.size() >= 3 && rest[0] == 'F' && rest[2] == ':')
            rest.remove_prefix(3);
        const size_t bar = rest.find('|');
        if (bar != std::string_view::npos)
            rest = rest.substr(0, bar);
        auto& px = engine_.mutableDesc().pixelsArgb;
        px.assign(static_cast<size_t>(grid) * grid, 0u);
        size_t idx = 0;
        while (!rest.empty() && idx < px.size()) {
            const size_t comma = rest.find(',');
            const std::string_view tok = (comma == std::string_view::npos) ? rest : rest.substr(0, comma);
            px[idx++] = static_cast<uint32_t>(std::strtoul(std::string(tok).c_str(), nullptr, 16));
            if (comma == std::string_view::npos) break;
            rest.remove_prefix(comma + 1);
        }
        if (isMultiFrame)
            serializedCache_ = std::string(src);
        else
            syncCache();
        pendingGridParam_.store(-1, std::memory_order_relaxed);
        pendingTemplateParam_.store(-1, std::memory_order_relaxed);
        atomicGridSize_.store(engine_.gridSize(), std::memory_order_relaxed);
        return true;
    }
    [[nodiscard]] std::string_view getProgramSource() const noexcept override { return serializedCache_; }
    [[nodiscard]] const core::scene::Sprite2DDesc* asSprite2D() const noexcept override { return &engine_.desc(); }
    void processSubBlock(const core::ProcessContext&, std::span<const core::PortView>, std::span<core::PortView> outputs) noexcept override
    {
        emitGameData(outputs[0], core::DataAtom::Kind::Int, static_cast<double>(atomicGridSize_.load(std::memory_order_relaxed)));
    }

private:
    void syncCache()
    {
        const auto& d = engine_.desc();
        std::string out = std::to_string(d.gridSize) + ":" + (d.templateKind.empty() ? "Hero" : d.templateKind) + ":";
        out.reserve(out.size() + d.pixelsArgb.size() * 9u);
        char buf[12]{};
        for (size_t i = 0; i < d.pixelsArgb.size(); ++i) {
            if (i > 0) out += ',';
            std::snprintf(buf, sizeof(buf), "%08x", d.pixelsArgb[i]);
            out += buf;
        }
        serializedCache_ = std::move(out);
    }

    core::scene::PixelSpriteEngine engine_;
    std::string serializedCache_;
    std::atomic<uint32_t> atomicGridSize_{16u};
    std::atomic<int> pendingGridParam_{-1};
    std::atomic<int> pendingTemplateParam_{-1};
};

// 4-7: 2D Character, Enemy, Item & Follow Camera (5.118-5.119)
class SimpleSceneGameNode final : public SceneGraphNodeBase {
public:
    SimpleSceneGameNode(std::string typeId, bool is3D)
        : typeId_(std::move(typeId)), is3D_(is3D)
    {
        if (typeId_ == "scene3d.world") {
            blockMap_.asciiLayout =
                "##########\n"
                "#P..o.E.G#\n"
                "#..=..^C.#\n"
                "##########\n";
        }
    }

    const char* getTypeId() const noexcept override { return typeId_.c_str(); }

    std::span<const core::PortDescriptor> getPorts() const noexcept override
    {
        static constexpr core::PortDescriptor kP[] = {
            {"moveX",     core::SignalType::CV,          false},
            {"jumpTrig",  core::SignalType::CV,          false},
            {"objectOut", core::SignalType::SceneObject, true},
            {"scoreOut",  core::SignalType::CV,          true},
            {"eventOut",  core::SignalType::Data,        true},
        };
        return kP;
    }

    std::span<const core::ParameterDescriptor> getParameters() const noexcept override
    {
        if (typeId_ == "scene3d.world") {
            static constexpr core::ParameterDescriptor kW3P[] = {
                {"tileSize", "Tile Size", 0.5f, 8.0f, 2.0f, 1.0f, "m"},
                {"ambient",  "Ambient",   0.0f, 2.0f, 0.6f, 1.0f, ""},
            };
            return kW3P;
        }
        if (typeId_ == "scene2d.character") {
            static constexpr core::ParameterDescriptor k2CP[] = {
                {"speed",  "Move Speed",  1.0f, 25.0f,  8.0f, 1.0f, "u/s"},
                {"jump",   "Jump Impulse", 4.0f, 25.0f, 11.5f, 1.0f, "u/s"},
                {"health", "Start HP",     1.0f, 10.0f,  5.0f, 1.0f, "", "", 1.0f},
            };
            return k2CP;
        }
        if (typeId_ == "scene2d.enemy") {
            static constexpr core::ParameterDescriptor k2EP[] = {
                {"speed",       "Patrol Speed", 0.5f, 15.0f, 2.8f, 1.0f, "u/s"},
                {"patrolRange", "Chase Range",  1.0f, 20.0f, 4.5f, 1.0f, "u"},
            };
            return k2EP;
        }
        if (typeId_ == "scene2d.item") {
            static constexpr core::ParameterDescriptor k2IP[] = {
                {"points",  "Score Points", 10.0f, 1000.0f, 100.0f, 1.0f, "", "", 10.0f},
                {"respawn", "Respawn Delay", 0.0f,   30.0f,   0.0f, 1.0f, "s"},
            };
            return k2IP;
        }
        if (typeId_ == "scene2d.camera") {
            static constexpr core::ParameterDescriptor k2CamP[] = {
                {"smooth", "Follow Smoothing", 0.1f, 20.0f, 8.0f, 1.0f, ""},
                {"zoom",   "Zoom",             0.5f,  4.0f, 1.0f, 1.0f, "x"},
            };
            return k2CamP;
        }
        if (typeId_ == "scene3d.character") {
            static constexpr core::ParameterDescriptor k3CP[] = {
                {"speed",   "Move Speed",  1.0f, 30.0f, 6.5f, 1.0f, "u/s"},
                {"camMode", "Camera Mode", 0.0f,  2.0f, 1.0f, 1.0f, "", "FirstPerson|ThirdPerson|FreeFly", 1.0f},
            };
            return k3CP;
        }
        if (typeId_ == "scene3d.enemy") {
            static constexpr core::ParameterDescriptor k3EP[] = {
                {"speed",        "Chase Speed",   0.2f, 15.0f,  2.2f, 1.0f, "u/s"},
                {"followRadius", "Follow Radius", 2.0f, 40.0f, 24.0f, 1.0f, "m"},
            };
            return k3EP;
        }
        if (typeId_ == "scene3d.item") {
            static constexpr core::ParameterDescriptor k3IP[] = {
                {"points",    "Score Points", 10.0f, 1000.0f, 100.0f, 1.0f, "", "", 10.0f},
                {"spinSpeed", "Spin Speed",    0.0f,  360.0f, 126.0f, 1.0f, "deg/s"},
            };
            return k3IP;
        }
        static constexpr core::ParameterDescriptor kP[] = {
            {"speed",   "Speed",   0.1f, 30.0f, 6.5f, 1.0f, "u/s"},
            {"camMode", "Mode",    0.0f,  2.0f, 1.0f, 1.0f, "", "ModeA|ModeB|ModeC", 1.0f},
        };
        return kP;
    }

    void prepare(double, size_t) override { reset(); }
    void reset() noexcept override
    {
        liveScore_.store(0.0f, std::memory_order_relaxed);
        hasPublishedScore_.store(false, std::memory_order_relaxed);
        pendingEventBits_.store(0u, std::memory_order_relaxed);
    }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) p0_ = v;
        else if (idx == 1) p1_ = v;
    }
    void publishGameState(float score, uint32_t eventBits) noexcept override
    {
        liveScore_.store(score, std::memory_order_relaxed);
        hasPublishedScore_.store(true, std::memory_order_relaxed);
        if (eventBits != 0u)
            pendingEventBits_.fetch_or(eventBits, std::memory_order_release);
    }

    bool setProgramSource(std::string_view src, std::string* errOut = nullptr) override
    {
        if (typeId_ != "scene3d.world")
            return false;
        if (src.empty()) {
            if (errOut) *errOut = "3D block world layout cannot be empty";
            return false;
        }
        blockMap_.asciiLayout = std::string(src);
        return true;
    }
    [[nodiscard]] std::string_view getProgramSource() const noexcept override
    {
        return (typeId_ == "scene3d.world") ? std::string_view(blockMap_.asciiLayout) : std::string_view{};
    }

    [[nodiscard]] const core::scene::World3DBlockMapDesc* asWorld3DBlockMap() const noexcept override
    {
        return (typeId_ == "scene3d.world") ? &blockMap_ : nullptr;
    }

    void processSubBlock(const core::ProcessContext& ctx, std::span<const core::PortView> inputs, std::span<core::PortView> outputs) noexcept override
    {
        const double token = is3D_ ? 4300.0 : 4200.0;
        emitGameData(outputs[0], core::DataAtom::Kind::Float, token + static_cast<double>(p0_));

        const float mv = inputs[0].audioOrCv[0] * p0_;
        const float scoreOutVal = hasPublishedScore_.load(std::memory_order_relaxed)
            ? liveScore_.load(std::memory_order_relaxed)
            : mv;
        const size_t n = std::min(ctx.numSamples, core::kSubBlockSize);
        std::fill_n(outputs[1].audioOrCv.data(), n, scoreOutVal);

        const uint32_t evBits = pendingEventBits_.exchange(0u, std::memory_order_acquire);
        if (outputs.size() > 2u && outputs[2].dataCount != nullptr) {
            if (evBits != 0u && !outputs[2].dataEvents.empty()) {
                outputs[2].dataEvents[0] = core::DataAtom{core::DataAtom::Kind::Bang, static_cast<double>(evBits), 0u};
                *outputs[2].dataCount = 1;
            } else {
                *outputs[2].dataCount = 0;
            }
        }
    }

private:
    std::string typeId_;
    bool is3D_ = false;
    float p0_ = 2.0f;
    float p1_ = 1.0f;
    std::atomic<float> liveScore_{0.0f};
    std::atomic<bool> hasPublishedScore_{false};
    std::atomic<uint32_t> pendingEventBits_{0u};
    core::scene::World3DBlockMapDesc blockMap_{};
};

void registerGameNode(NodeRegistry& r, const char* typeId, const char* displayName, bool is3D)
{
    SimpleSceneGameNode proto(typeId, is3D);
    const auto ports = proto.getPorts();
    const auto params = proto.getParameters();
    const std::string tid(typeId);
    r.registerNode(
        {tid, displayName, "Game Worlds",
         std::vector<core::PortDescriptor>(ports.begin(), ports.end()),
         std::vector<core::ParameterDescriptor>(params.begin(), params.end())},
        [tid, is3D]() { return std::make_unique<SimpleSceneGameNode>(tid, is3D); });
}

} // namespace

void register_scene2d_world(NodeRegistry& r) { r.registerType<Scene2DWorldNode>("2D Game World", "Game Worlds"); }
void register_scene2d_background(NodeRegistry& r) { r.registerType<Scene2DBackgroundNode>("2D Parallax Background", "Game Worlds"); }
void register_scene2d_sprite(NodeRegistry& r) { r.registerType<Scene2DSpriteNode>("2D Pixel Sprite", "Game Worlds"); }
void register_scene2d_character(NodeRegistry& r) { registerGameNode(r, "scene2d.character", "2D Character", false); }
void register_scene2d_enemy(NodeRegistry& r) { registerGameNode(r, "scene2d.enemy", "2D Enemy", false); }
void register_scene2d_item(NodeRegistry& r) { registerGameNode(r, "scene2d.item", "2D Collectible Item", false); }
void register_scene2d_camera(NodeRegistry& r) { registerGameNode(r, "scene2d.camera", "2D Follow Camera", false); }

void register_scene3d_world(NodeRegistry& r) { registerGameNode(r, "scene3d.world", "3D Block World", true); }
void register_scene3d_character(NodeRegistry& r) { registerGameNode(r, "scene3d.character", "3D Character", true); }
void register_scene3d_enemy(NodeRegistry& r) { registerGameNode(r, "scene3d.enemy", "3D Enemy", true); }
void register_scene3d_item(NodeRegistry& r) { registerGameNode(r, "scene3d.item", "3D Collectible Item", true); }

void registerSceneNodesGameWorlds(NodeRegistry& r)
{
    register_scene2d_world(r);
    register_scene2d_background(r);
    register_scene2d_sprite(r);
    register_scene2d_character(r);
    register_scene2d_enemy(r);
    register_scene2d_item(r);
    register_scene2d_camera(r);
    register_scene3d_world(r);
    register_scene3d_character(r);
    register_scene3d_enemy(r);
    register_scene3d_item(r);
}

} // namespace plugit::nodes
