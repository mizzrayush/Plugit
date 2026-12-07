#pragma once
#include "plugit/core/scene/SceneMath.h"
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace plugit::core::scene {

enum class BuiltinHdrPreset : uint8_t {
    StudioSoftbox = 0,
    SunsetHorizon = 1,
    MidnightNeon = 2,
    AlpineOvercast = 3,
    Count = 4
};

struct HdrImage {
    int width = 0;
    int height = 0;
    std::vector<float> rgb; // Linear HDR RGB floats: width * height * 3

    [[nodiscard]] bool valid() const noexcept
    {
        return width > 0 && height > 0
            && rgb.size() == static_cast<size_t>(width) * static_cast<size_t>(height) * 3u;
    }

    [[nodiscard]] Vec3 pixelAt(int x, int y) const noexcept;
    void setPixel(int x, int y, Vec3 c) noexcept;
};

struct IblPrecomputeBundle {
    HdrImage environment;
    HdrImage diffuseIrradiance;
    std::vector<HdrImage> prefilteredSpecularMips;
    int brdfLutSize = 0;
    std::vector<float> brdfLutRg; // 2 * brdfLutSize * brdfLutSize RG floats

    [[nodiscard]] bool valid() const noexcept
    {
        return environment.valid()
            && diffuseIrradiance.valid()
            && !prefilteredSpecularMips.empty()
            && brdfLutSize > 0
            && brdfLutRg.size() == static_cast<size_t>(brdfLutSize) * static_cast<size_t>(brdfLutSize) * 2u;
    }

    [[nodiscard]] Vec2 sampleBrdfLut(float ndotv, float roughness) const noexcept;
};

// Pure C++20 Radiance .hdr (RGBE + adaptive RLE) parser/encoder & Split-Sum GGX IBL builder (5.102).
// Compiles headlessly with zero JUCE or GPU dependencies inside plugit_core.
class HdrEnvironmentLoader {
public:
    [[nodiscard]] static bool loadRadianceHdrFromBytes(
        std::span<const uint8_t> bytes,
        HdrImage& out,
        std::string* outError = nullptr);

    [[nodiscard]] static bool loadRadianceHdrFromFile(
        const std::string& path,
        HdrImage& out,
        std::string* outError = nullptr);

    [[nodiscard]] static std::vector<uint8_t> encodeRadianceHdrRle(const HdrImage& img);

    [[nodiscard]] static HdrImage generateBuiltinPreset(
        BuiltinHdrPreset preset,
        int width = 128,
        int height = 64);

    [[nodiscard]] static Vec3 sampleEquirectangular(
        const HdrImage& img,
        Vec3 dir,
        float rotationDeg = 0.0f) noexcept;

    [[nodiscard]] static HdrImage computeDiffuseIrradianceMap(
        const HdrImage& env,
        int outW = 32,
        int outH = 16);

    [[nodiscard]] static std::vector<HdrImage> computePrefilteredSpecularChain(
        const HdrImage& env,
        int baseW = 64,
        int baseH = 32,
        int mipLevels = 5);

    [[nodiscard]] static std::vector<float> computeBrdfIntegrationLut(int size = 64);

    [[nodiscard]] static IblPrecomputeBundle buildIblBundle(
        const HdrImage& env,
        int irrW = 32,
        int irrH = 16,
        int specBaseW = 64,
        int specBaseH = 32,
        int mipLevels = 5,
        int brdfSize = 64);
};

} // namespace plugit::core::scene
