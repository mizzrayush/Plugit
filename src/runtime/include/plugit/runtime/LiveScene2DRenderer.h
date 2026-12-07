#pragma once
#include <juce_graphics/juce_graphics.h>
#include "plugit/core/VisualTelemetry.h"
#include "plugit/core/scene/GameWorldEngine.h"
#include "plugit/core/scene/PhysicsToAudioRing.h"
#include "plugit/core/scene/SceneGraphTypes.h"
#include "plugit/model/PatchDocument.h"
#include <cstdint>
#include <string>
#include <unordered_map>

namespace plugit::runtime {

// Evaluates and renders wired 2D Scene primitives (Rect, Circle, Line, Arc, Polygon/Star,
// SVG Path, RTL/Tracked Text, Wave/256-Band Spectrum, Image, Group+Trails), all 7 Headless
// Controls (with custom replaceable Body/Pointer/Track/Fill/Thumb sub-trees), Scene Game Menu
// value items, and live Scene 2D Game Worlds onto juce::Graphics (5.82-5.87, 5.117-5.119).
class LiveScene2DRenderer {
public:
    struct GameMenuItem {
        enum class Kind : uint8_t { Action = 0, Range = 1, Choice = 2 };
        std::string label;
        Kind kind = Kind::Action;
        float minVal = 0.0f;
        float maxVal = 10.0f;
        float currentVal = 0.0f;
        std::vector<std::string> choices;
    };

    struct ControlHitRect {
        uint64_t nodeId = 0;
        std::string typeId;
        core::scene::SceneControlKind kind{};
        juce::Rectangle<float> rect;
        std::string menuSpec;
    };

    void clearCaches();

    [[nodiscard]] bool has2DOrGameContent(
        const model::PatchDocument& doc,
        uint64_t rootNodeId) const noexcept;

    void paintSubgraph(
        juce::Graphics& g,
        juce::Rectangle<float> bounds,
        const model::PatchDocument& doc,
        uint64_t rootNodeId,
        const core::VisualTelemetryFrame& tele,
        const core::scene::SceneInputStateBank* inputBank,
        float animPhaseSec,
        bool skip2DWorldPlaceholder = false,
        int gameMenuSelectedRow = 0,
        const std::vector<GameMenuItem>* gameMenuItemsOverride = nullptr);

    [[nodiscard]] const std::vector<ControlHitRect>& lastControlRects() const noexcept { return lastControls_; }

    [[nodiscard]] static std::vector<GameMenuItem> parseGameMenuSpec(std::string_view spec);

    // MNodes 'Copy as Script': converts a wired 2D/3D Scene subtree into scene(1) JS code (5.76).
    [[nodiscard]] static std::string copySubtreeAsScript(
        const model::PatchDocument& doc,
        uint64_t rootNodeId);

private:
    void paintObjectNode(
        juce::Graphics& g,
        juce::Rectangle<float> bounds,
        const model::PatchDocument& doc,
        uint64_t nodeId,
        const core::VisualTelemetryFrame& tele,
        const core::scene::SceneInputStateBank* inputBank,
        float animPhaseSec,
        int depth);

    void paintControlNode(
        juce::Graphics& g,
        juce::Rectangle<float> bounds,
        const model::PatchDocument& doc,
        const model::NodeModel& node,
        const core::scene::SceneControlDesc& ctrl,
        const core::VisualTelemetryFrame& tele,
        const core::scene::SceneInputStateBank* inputBank,
        float animPhaseSec,
        int depth);

    void paintWorld2DNode(
        juce::Graphics& g,
        juce::Rectangle<float> bounds,
        const core::scene::World2DDesc& w2,
        float animPhaseSec);

    [[nodiscard]] juce::Image loadCachedImage(const std::string& path);

    std::unordered_map<std::string, juce::Image> imageCache_;
    std::unordered_map<uint64_t, juce::Image> groupTrailBuffers_;
    std::vector<ControlHitRect> lastControls_;
    size_t regularControlCount_ = 0;
    bool skip2DWorldPlaceholder_ = false;
    int gameMenuSelectedRow_ = 0;
    const std::vector<GameMenuItem>* gameMenuItemsOverride_ = nullptr;
    core::scene::World2DSim world2dSim_;
    uint64_t configuredWorldHash_ = 0;
};

} // namespace plugit::runtime
