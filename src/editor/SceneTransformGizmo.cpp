#include "plugit/editor/SceneTransformGizmo.h"
#include <algorithm>
#include <cmath>

namespace plugit::editor {
namespace {

[[nodiscard]] float distToSegment(juce::Point<float> p, juce::Point<float> a, juce::Point<float> b) noexcept
{
    const auto ab = b - a;
    const float len2 = ab.getDotProduct(ab);
    if (len2 < 1.0e-5f) return p.getDistanceFrom(a);
    const float t = std::clamp((p - a).getDotProduct(ab) / len2, 0.0f, 1.0f);
    return p.getDistanceFrom(a + ab * t);
}

} // namespace

SceneTransformGizmo::Axis SceneTransformGizmo::hitTest2D(
    juce::Point<float> originPx,
    juce::Point<float> mousePx,
    float handleLen) const noexcept
{
    const float dCenter = mousePx.getDistanceFrom(originPx);
    if (dCenter <= 9.0f) return Axis::Free;

    if (mode_ == Mode::Rotate) {
        if (std::abs(dCenter - handleLen * 0.85f) <= 9.0f)
            return Axis::Z;
        return Axis::None;
    }

    const juce::Point<float> tipX{originPx.x + handleLen, originPx.y};
    const juce::Point<float> tipY{originPx.x, originPx.y - handleLen};
    const juce::Point<float> tipZ{originPx.x - handleLen * 0.65f, originPx.y + handleLen * 0.52f};

    if (distToSegment(mousePx, originPx, tipX) <= 7.5f) return Axis::X;
    if (distToSegment(mousePx, originPx, tipY) <= 7.5f) return Axis::Y;
    if (distToSegment(mousePx, originPx, tipZ) <= 7.5f) return Axis::Z;
    return Axis::None;
}

core::scene::Transform3D SceneTransformGizmo::applyDragDelta(
    const core::scene::Transform3D& startTr,
    Axis axis,
    juce::Point<float> deltaPx,
    bool snapEnabled) const noexcept
{
    core::scene::Transform3D out = startTr;
    auto snap = [snapEnabled](float v, float grid) noexcept -> float {
        return snapEnabled ? std::round(v / grid) * grid : v;
    };

    if (mode_ == Mode::Translate) {
        const float dx = deltaPx.x * 0.02f;
        const float dy = -deltaPx.y * 0.02f;
        if (axis == Axis::X || axis == Axis::Free) out.position.x = snap(startTr.position.x + dx, 0.25f);
        if (axis == Axis::Y || axis == Axis::Free) out.position.y = snap(startTr.position.y + dy, 0.25f);
        if (axis == Axis::Z) out.position.z = snap(startTr.position.z + (deltaPx.y - deltaPx.x) * 0.02f, 0.25f);
    } else if (mode_ == Mode::Rotate) {
        if (axis == Axis::X) out.rotationDeg.x = snap(startTr.rotationDeg.x + deltaPx.y * 0.5f, 15.0f);
        else if (axis == Axis::Y) out.rotationDeg.y = snap(startTr.rotationDeg.y + deltaPx.x * 0.5f, 15.0f);
        else out.rotationDeg.z = snap(startTr.rotationDeg.z + (deltaPx.x - deltaPx.y) * 0.5f, 15.0f);
    } else {
        const float uniform = 1.0f + (deltaPx.x - deltaPx.y) * 0.01f;
        if (axis == Axis::X) out.scale.x = std::max(0.05f, snap(startTr.scale.x * (1.0f + deltaPx.x * 0.01f), 0.1f));
        else if (axis == Axis::Y) out.scale.y = std::max(0.05f, snap(startTr.scale.y * (1.0f - deltaPx.y * 0.01f), 0.1f));
        else if (axis == Axis::Z) out.scale.z = std::max(0.05f, snap(startTr.scale.z * (1.0f + deltaPx.y * 0.01f), 0.1f));
        else {
            out.scale.x = std::max(0.05f, snap(startTr.scale.x * uniform, 0.1f));
            out.scale.y = std::max(0.05f, snap(startTr.scale.y * uniform, 0.1f));
            out.scale.z = std::max(0.05f, snap(startTr.scale.z * uniform, 0.1f));
        }
    }
    return out;
}

void SceneTransformGizmo::paint2DOverlay(
    juce::Graphics& g,
    juce::Point<float> originPx,
    Mode mode,
    Axis highlightAxis,
    float handleLen)
{
    const auto colX = juce::Colour(highlightAxis == Axis::X ? 0xfffde047u : 0xffef4444u);
    const auto colY = juce::Colour(highlightAxis == Axis::Y ? 0xfffde047u : 0xff22c55eu);
    const auto colZ = juce::Colour(highlightAxis == Axis::Z ? 0xfffde047u : 0xff3b82f6u);
    const auto colC = juce::Colour(highlightAxis == Axis::Free ? 0xfffde047u : 0xffe2e8f0u);

    if (mode == Mode::Rotate) {
        const float r = handleLen * 0.85f;
        g.setColour(colZ.withAlpha(0.9f));
        g.drawEllipse(originPx.x - r, originPx.y - r, r * 2.0f, r * 2.0f, 2.0f);
        g.setColour(colC);
        g.fillEllipse(originPx.x - 4.0f, originPx.y - 4.0f, 8.0f, 8.0f);
        return;
    }

    const juce::Point<float> tipX{originPx.x + handleLen, originPx.y};
    const juce::Point<float> tipY{originPx.x, originPx.y - handleLen};
    const juce::Point<float> tipZ{originPx.x - handleLen * 0.65f, originPx.y + handleLen * 0.52f};

    auto drawAxis = [&](juce::Point<float> tip, juce::Colour col) {
        g.setColour(col);
        g.drawLine({originPx, tip}, 2.0f);
        if (mode == Mode::Scale) {
            g.fillRect(tip.x - 4.0f, tip.y - 4.0f, 8.0f, 8.0f);
        } else {
            g.fillEllipse(tip.x - 3.5f, tip.y - 3.5f, 7.0f, 7.0f);
        }
    };

    drawAxis(tipZ, colZ);
    drawAxis(tipY, colY);
    drawAxis(tipX, colX);
    g.setColour(colC);
    g.fillEllipse(originPx.x - 4.5f, originPx.y - 4.5f, 9.0f, 9.0f);
}

} // namespace plugit::editor
