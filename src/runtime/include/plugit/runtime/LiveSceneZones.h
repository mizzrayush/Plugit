#pragma once
#include <juce_graphics/juce_graphics.h>
#include "plugit/core/scene/PhysicsToAudioRing.h"
#include "plugit/core/scene/SceneGraphTypes.h"
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace plugit::runtime {

enum class ZoneHitShape : uint8_t { Rect = 0, Circle = 1, Ring = 2 };
enum class ZoneScaleMode : uint8_t { Linear = 0, Log = 1 };

struct SceneZoneRuntime {
    int id = 0; // Persistent auto-assigned ID across JSON edits
    std::string name{"Zone 1"};
    core::scene::ZoneType type = core::scene::ZoneType::Button;
    ZoneHitShape shape = ZoneHitShape::Rect;

    // Normalized bottom-left [0..1] coordinates matching Scene GL fragCoord / MouseX / MouseY
    float x = 0.4f;
    float y = 0.4f;
    float w = 0.2f;
    float h = 0.2f;

    float minVal = 0.0f;
    float maxVal = 1.0f;
    float defaultVal = 0.0f;
    float minValY = 0.0f;
    float maxValY = 1.0f;
    float defaultValY = 0.0f;
    float step = 0.0f;
    float sensitivity = 1.0f;
    bool vertical = true;
    std::string group;         // Radio group
    std::string glissandoGroup;// Momentary swipe glissando group
    float innerRatio = 0.6f;   // Ring hole ratio (pass-through inside center hole)
    ZoneScaleMode scale = ZoneScaleMode::Linear;
    ZoneScaleMode scaleY = ZoneScaleMode::Linear;
    std::string unit;
    int decimals = 2;
    std::string tooltip;

    // Live interactive runtime state (normalized 0..1)
    float normValue = 0.0f;
    float normValueY = 0.0f;
    bool hovered = false;
    bool pressed = false;
    float angleRad = 0.0f;

    [[nodiscard]] float plainValue() const noexcept;
    [[nodiscard]] float plainValueY() const noexcept;
    void setPlainValue(float plain) noexcept;
    void setPlainValueY(float plainY) noexcept;
    [[nodiscard]] bool containsBottomLeftNorm(float nx, float ny) const noexcept;
};

// Complete 32-Zone interactive state machine + Edit Zones geometry editor +
// Silent 'Set' parser + Glissando swipe + Lock-Free SceneInputStateBank bridge (5.78).
class LiveSceneZones {
public:
    static constexpr size_t kMaxZones = core::scene::kMaxSceneZones; // 32

    bool parseZonesJson(std::string_view jsonText, std::string& outError);
    void setFromZoneDescs(const std::vector<core::scene::ZoneDesc>& descs);
    [[nodiscard]] std::string toJsonString() const;

    // Updates stored value & visual without emitting change callback (prevents feedback echo loops).
    bool applySilentSet(std::string_view textOrJson);

    void setShowZones(bool show) noexcept { showZones_ = show; }
    [[nodiscard]] bool showZones() const noexcept { return showZones_; }

    void setEditZonesMode(bool edit) noexcept { editZonesMode_ = edit; selectedZoneIndex_ = -1; }
    [[nodiscard]] bool editZonesMode() const noexcept { return editZonesMode_; }
    [[nodiscard]] int selectedZoneIndex() const noexcept { return selectedZoneIndex_; }
    void selectZone(int idx) noexcept;

    [[nodiscard]] int hitTestBottomLeftNorm(float nx, float ny) const noexcept;

    // Interactive Play + Edit pointer handlers (screen coords converted to top-left bounds)
    bool onMouseMove(juce::Point<float> localPt, juce::Rectangle<float> bounds);
    bool onMouseDown(juce::Point<float> localPt, juce::Rectangle<float> bounds, bool rightClick);
    bool onMouseDrag(juce::Point<float> localPt, juce::Rectangle<float> bounds, bool shiftDown);
    void onMouseUp(bool cancelEscape = false);
    bool onMouseDoubleClick(juce::Point<float> localPt, juce::Rectangle<float> bounds);
    bool onMouseWheel(juce::Point<float> localPt, juce::Rectangle<float> bounds, float wheelDeltaY, bool shiftDown);
    void onPointerLostOrHidden();

    // Edit Zones mutations
    int addZone(core::scene::ZoneType type, float normBlX, float normBlY);
    int duplicateSelectedZone();
    bool deleteSelectedZone();
    bool bringSelectedToFront();
    bool sendSelectedToBack();
    void nudgeSelectedZone(float dxNorm, float dyNorm);

    void publishToBank(core::scene::SceneInputStateBank& bank) const noexcept;

    void paintZonesOverlay(
        juce::Graphics& g,
        juce::Rectangle<float> bounds,
        bool showOutlines,
        bool editMode,
        juce::Colour accent = juce::Colour(0xff22d3ee)) const;

    [[nodiscard]] const std::vector<SceneZoneRuntime>& zones() const noexcept { return zones_; }
    [[nodiscard]] const SceneZoneRuntime* findZoneByName(std::string_view name) const noexcept;
    [[nodiscard]] std::string hoveredTooltip() const;

    // Fires ONLY on user play edits (never on silent applySilentSet)
    std::function<void(int zoneIndex, const SceneZoneRuntime& zone)> onZoneEmitted;

private:
    enum class EditHandle : uint8_t { None = 0, Move, Left, Right, Top, Bottom, TL, TR, BL, BR };

    [[nodiscard]] float quantizeNorm(const SceneZoneRuntime& z, float norm, bool isY) const noexcept;
    void emitChange(int idx);
    void activateGlissandoAt(int targetIdx);
    void releasePressedButton(int idx);
    [[nodiscard]] EditHandle hitEditHandle(const SceneZoneRuntime& z, juce::Point<float> localPt, juce::Rectangle<float> bounds) const noexcept;

    std::vector<SceneZoneRuntime> zones_;
    bool showZones_ = false;
    bool editZonesMode_ = false;
    int activePlayIndex_ = -1;
    int selectedZoneIndex_ = -1;
    EditHandle activeEditHandle_ = EditHandle::None;
    juce::Point<float> dragStartLocal_{};
    float startValNorm_ = 0.0f;
    float startValNormY_ = 0.0f;
    float startAngleRad_ = 0.0f;
    SceneZoneRuntime dragStartZone_{};
};

} // namespace plugit::runtime
