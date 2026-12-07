#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "plugit/core/scene/SceneMath.h"

namespace plugit::editor {

// Edit-Mode 2D/3D Transform Gizmo (Translate W, Rotate E, Scale R) with axis hit-testing,
// snap-to-grid, and crisp color-coded vector rendering over selected Scene objects (5.123).
class SceneTransformGizmo {
public:
    enum class Mode : uint8_t { Translate = 0, Rotate = 1, Scale = 2 };
    enum class Axis : uint8_t { None = 0, X = 1, Y = 2, Z = 3, Free = 4 };

    void setMode(Mode m) noexcept { mode_ = m; }
    [[nodiscard]] Mode mode() const noexcept { return mode_; }

    void setActiveAxis(Axis a) noexcept { activeAxis_ = a; }
    [[nodiscard]] Axis activeAxis() const noexcept { return activeAxis_; }

    [[nodiscard]] Axis hitTest2D(
        juce::Point<float> originPx,
        juce::Point<float> mousePx,
        float handleLen = 44.0f) const noexcept;

    [[nodiscard]] core::scene::Transform3D applyDragDelta(
        const core::scene::Transform3D& startTr,
        Axis axis,
        juce::Point<float> deltaPx,
        bool snapEnabled = false) const noexcept;

    static void paint2DOverlay(
        juce::Graphics& g,
        juce::Point<float> originPx,
        Mode mode,
        Axis highlightAxis,
        float handleLen = 44.0f);

private:
    Mode mode_ = Mode::Translate;
    Axis activeAxis_ = Axis::None;
};

} // namespace plugit::editor
