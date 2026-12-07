#pragma once
#include "plugit/core/scene/SceneMath.h"
#include <cstdint>
#include <string_view>
#include <vector>

namespace plugit::core::scene {

struct SvgSubpath {
    std::vector<Vec2> points;
    bool closed = false;
};

struct SvgTessellationResult {
    bool valid = false;
    std::vector<SvgSubpath> subpaths;
    std::vector<Vec2> triangleVertices; // Triangle soup in multiples of 3
    Vec2 boundsMin{0.0f, 0.0f};
    Vec2 boundsMax{0.0f, 0.0f};
};

// Pure C++20 SVG path parser & tessellator supporting M/L/H/V/C/S/Q/T/A/Z (5.83).
class SvgPathTessellator {
public:
    [[nodiscard]] static SvgTessellationResult tessellate(std::string_view d, float tolPx = 0.75f);
};

} // namespace plugit::core::scene
