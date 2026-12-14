#pragma once
#include <juce_graphics/juce_graphics.h>
#include "plugit/core/VisualTelemetry.h"
#include "plugit/core/scene/SceneScriptEngine.h"
#include "plugit/runtime/SceneSoftwareRasterizer.h"
#include <cstdint>

namespace plugit::runtime {

// Paints retained-mode ScriptCanvasState (all 14 ScriptElemKind types, Group reveal masking,
// and all 11 TileShape geometries w/ 4-bit auto-tile bevels), applies cached Gaussian blur to
// FrostedPanel docks, and hit-tests elements for JS events.
class ScriptCanvasRenderer {
public:
    static void applyFastGaussianBlur(juce::Image& img, int radiusPx) noexcept;

    [[nodiscard]] static Scene3DRenderPacket buildView3DPacket(
        const core::scene::ScriptElement& el,
        int width,
        int height);

    static void paintCanvas(
        juce::Graphics& g,
        juce::Rectangle<float> bounds,
        const core::scene::ScriptCanvasState& canvas,
        const core::VisualTelemetryFrame* tele = nullptr,
        bool fillBackground = true,
        const juce::Image* backdropImage = nullptr,
        bool gpuView3DActive = false,
        juce::Image* overlayCutoutTarget = nullptr,
        juce::AffineTransform cutoutToOverlayPx = {});

    [[nodiscard]] static uint64_t hitTestElement(
        const core::scene::ScriptCanvasState& canvas,
        juce::Point<float> localPt,
        juce::Rectangle<float> bounds) noexcept;
};

} // namespace plugit::runtime
