#include "plugit/core/scene/HdrEnvironmentLoader.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>

namespace plugit::core::scene {
namespace {

constexpr float kTwoPi = 6.28318530717958647692f;

[[nodiscard]] Vec3 rgbeToLinear(uint8_t r, uint8_t g, uint8_t b, uint8_t e) noexcept
{
    if (e == 0u)
        return {0.0f, 0.0f, 0.0f};
    const float f = std::ldexp(1.0f, static_cast<int>(e) - 136);
    return {
        (static_cast<float>(r) + 0.5f) * f,
        (static_cast<float>(g) + 0.5f) * f,
        (static_cast<float>(b) + 0.5f) * f
    };
}

void linearToRgbe(Vec3 c, uint8_t out[4]) noexcept
{
    const float v = std::max({std::max(0.0f, c.x), std::max(0.0f, c.y), std::max(0.0f, c.z)});
    if (v < 1.0e-32f) {
        out[0] = out[1] = out[2] = out[3] = 0u;
        return;
    }
    int expVal = 0;
    const float mantissa = std::frexp(v, &expVal);
    const float scale = (mantissa * 256.0f) / v;
    auto clampByte = [](float x) noexcept -> uint8_t {
        return static_cast<uint8_t>(std::clamp(static_cast<int>(std::floor(x)), 0, 255));
    };
    out[0] = clampByte(std::max(0.0f, c.x) * scale);
    out[1] = clampByte(std::max(0.0f, c.y) * scale);
    out[2] = clampByte(std::max(0.0f, c.z) * scale);
    out[3] = static_cast<uint8_t>(std::clamp(expVal + 128, 0, 255));
}

[[nodiscard]] Vec3 uvToEquirectDir(float u, float v) noexcept
{
    const float phi = (u - 0.5f) * kTwoPi;
    const float theta = (1.0f - v) * kPiF; // v = 0 bottom (-Y), v = 1 top (+Y)
    const float sinT = std::sin(theta);
    return {
        sinT * std::sin(phi),
        std::cos(theta),
        sinT * std::cos(phi)
    };
}

void dirToEquirectUv(Vec3 d, float rotationDeg, float& outU, float& outV) noexcept
{
    const Vec3 n = d.normalized();
    float u = std::atan2(n.x, n.z) / kTwoPi + 0.5f + (rotationDeg / 360.0f);
    u = u - std::floor(u);
    const float v = 1.0f - std::acos(std::clamp(n.y, -1.0f, 1.0f)) / kPiF;
    outU = std::clamp(u, 0.0f, 1.0f);
    outV = std::clamp(v, 0.0f, 1.0f);
}

[[nodiscard]] float radicalInverseVdc(uint32_t bits) noexcept
{
    bits = (bits << 16u) | (bits >> 16u);
    bits = ((bits & 0x55555555u) << 1u) | ((bits & 0xAAAAAAAAu) >> 1u);
    bits = ((bits & 0x33333333u) << 2u) | ((bits & 0xCCCCCCCCu) >> 2u);
    bits = ((bits & 0x0F0F0F0Fu) << 4u) | ((bits & 0xF0F0F0F0u) >> 4u);
    bits = ((bits & 0x00FF00FFu) << 8u) | ((bits & 0xFF00FF00u) >> 8u);
    return static_cast<float>(bits) * 2.3283064365386963e-10f;
}

[[nodiscard]] Vec2 hammersley(uint32_t i, uint32_t n) noexcept
{
    return {static_cast<float>(i) / static_cast<float>(std::max(1u, n)), radicalInverseVdc(i)};
}

[[nodiscard]] Vec3 importanceSampleGgx(Vec2 xi, Vec3 n, float roughness) noexcept
{
    const float a = std::max(0.02f, roughness * roughness);
    const float phi = kTwoPi * xi.x;
    const float cosTheta = std::sqrt(std::max(0.0f, (1.0f - xi.y) / (1.0f + (a * a - 1.0f) * xi.y)));
    const float sinTheta = std::sqrt(std::max(0.0f, 1.0f - cosTheta * cosTheta));

    const Vec3 hLocal{std::cos(phi) * sinTheta, std::sin(phi) * sinTheta, cosTheta};
    const Vec3 up = (std::abs(n.z) < 0.999f) ? Vec3{0.0f, 0.0f, 1.0f} : Vec3{1.0f, 0.0f, 0.0f};
    const Vec3 tangent = Vec3::cross(up, n).normalized();
    const Vec3 bitangent = Vec3::cross(n, tangent);
    return (tangent * hLocal.x + bitangent * hLocal.y + n * hLocal.z).normalized();
}

[[nodiscard]] float geometrySchlickGgxIbl(float nDotV, float roughness) noexcept
{
    const float k = (roughness * roughness) * 0.5f;
    return nDotV / std::max(1.0e-5f, nDotV * (1.0f - k) + k);
}

[[nodiscard]] float geometrySmithIbl(float nDotV, float nDotL, float roughness) noexcept
{
    return geometrySchlickGgxIbl(nDotV, roughness) * geometrySchlickGgxIbl(nDotL, roughness);
}

} // namespace

Vec3 HdrImage::pixelAt(int x, int y) const noexcept
{
    if (!valid())
        return {};
    int wx = x % width;
    if (wx < 0) wx += width;
    const int cy = std::clamp(y, 0, height - 1);
    const size_t idx = (static_cast<size_t>(cy) * static_cast<size_t>(width) + static_cast<size_t>(wx)) * 3u;
    return {rgb[idx], rgb[idx + 1u], rgb[idx + 2u]};
}

void HdrImage::setPixel(int x, int y, Vec3 c) noexcept
{
    if (x < 0 || x >= width || y < 0 || y >= height)
        return;
    const size_t idx = (static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x)) * 3u;
    if (idx + 2u >= rgb.size())
        return;
    rgb[idx] = std::isfinite(c.x) ? std::max(0.0f, c.x) : 0.0f;
    rgb[idx + 1u] = std::isfinite(c.y) ? std::max(0.0f, c.y) : 0.0f;
    rgb[idx + 2u] = std::isfinite(c.z) ? std::max(0.0f, c.z) : 0.0f;
}

Vec2 IblPrecomputeBundle::sampleBrdfLut(float ndotv, float roughness) const noexcept
{
    if (brdfLutSize <= 0 || brdfLutRg.size() < static_cast<size_t>(brdfLutSize * brdfLutSize * 2))
        return {1.0f, 0.0f};
    const float u = std::clamp(ndotv, 0.0f, 1.0f) * static_cast<float>(brdfLutSize - 1);
    const float v = std::clamp(roughness, 0.0f, 1.0f) * static_cast<float>(brdfLutSize - 1);
    const int x0 = std::clamp(static_cast<int>(std::floor(u)), 0, brdfLutSize - 1);
    const int y0 = std::clamp(static_cast<int>(std::floor(v)), 0, brdfLutSize - 1);
    const int x1 = std::min(x0 + 1, brdfLutSize - 1);
    const int y1 = std::min(y0 + 1, brdfLutSize - 1);
    const float fx = u - static_cast<float>(x0);
    const float fy = v - static_cast<float>(y0);

    auto at = [&](int x, int y) noexcept -> Vec2 {
        const size_t idx = (static_cast<size_t>(y) * static_cast<size_t>(brdfLutSize) + static_cast<size_t>(x)) * 2u;
        return {brdfLutRg[idx], brdfLutRg[idx + 1u]};
    };
    const Vec2 a = at(x0, y0);
    const Vec2 b = at(x1, y0);
    const Vec2 c = at(x0, y1);
    const Vec2 d = at(x1, y1);
    return {
        (a.x * (1.0f - fx) + b.x * fx) * (1.0f - fy) + (c.x * (1.0f - fx) + d.x * fx) * fy,
        (a.y * (1.0f - fx) + b.y * fx) * (1.0f - fy) + (c.y * (1.0f - fx) + d.y * fx) * fy
    };
}

bool HdrEnvironmentLoader::loadRadianceHdrFromBytes(
    std::span<const uint8_t> bytes,
    HdrImage& out,
    std::string* outError)
{
    auto fail = [&](std::string msg) -> bool {
        if (outError) *outError = std::move(msg);
        return false;
    };
    if (bytes.size() < 16)
        return fail("HDR buffer too small.");

    size_t pos = 0;
    auto readLine = [&]() -> std::string {
        std::string line;
        while (pos < bytes.size()) {
            const char ch = static_cast<char>(bytes[pos++]);
            if (ch == '\n') break;
            if (ch != '\r') line.push_back(ch);
        }
        return line;
    };

    const std::string magic = readLine();
    if (magic.rfind("#?RADIANCE", 0) != 0 && magic.rfind("#?RGBE", 0) != 0)
        return fail("Missing #?RADIANCE or #?RGBE header.");

    bool formatOk = false;
    while (pos < bytes.size()) {
        const std::string line = readLine();
        if (line.empty()) break;
        if (line.find("FORMAT=32-bit_rle_rgbe") != std::string::npos)
            formatOk = true;
    }
    if (!formatOk && pos >= bytes.size())
        return fail("Truncated HDR header.");

    const std::string resLine = readLine();
    int w = 0, h = 0;
    bool flipY = false;
    {
        std::istringstream iss(resLine);
        std::string axisY, axisX;
        int valY = 0, valX = 0;
        if (!(iss >> axisY >> valY >> axisX >> valX))
            return fail("Malformed HDR resolution string.");
        if ((axisY == "-Y" || axisY == "+Y") && (axisX == "+X" || axisX == "-X")) {
            h = valY;
            w = valX;
            flipY = (axisY == "-Y");
        } else {
            return fail("Unsupported HDR axis orientation.");
        }
    }
    if (w <= 0 || h <= 0 || w > 16384 || h > 8192)
        return fail("HDR dimensions out of valid range.");

    HdrImage img;
    img.width = w;
    img.height = h;
    img.rgb.assign(static_cast<size_t>(w) * static_cast<size_t>(h) * 3u, 0.0f);

    std::vector<uint8_t> scanline(static_cast<size_t>(w) * 4u, 0u);
    for (int row = 0; row < h; ++row) {
        if (pos + 4 > bytes.size())
            return fail("Unexpected EOF inside HDR scanlines.");

        const uint8_t b0 = bytes[pos];
        const uint8_t b1 = bytes[pos + 1];
        const uint8_t b2 = bytes[pos + 2];
        const uint8_t b3 = bytes[pos + 3];

        const bool isNewRle = (b0 == 2u && b1 == 2u && (b2 & 0x80u) == 0u && w >= 8 && w <= 32767);
        if (isNewRle) {
            const int encodedWidth = (static_cast<int>(b2) << 8) | static_cast<int>(b3);
            if (encodedWidth != w)
                return fail("HDR RLE scanline width mismatch.");
            pos += 4;
            for (int ch = 0; ch < 4; ++ch) {
                int x = 0;
                while (x < w) {
                    if (pos >= bytes.size())
                        return fail("Unexpected EOF inside HDR RLE channel run.");
                    const uint8_t code = bytes[pos++];
                    if (code > 128u) {
                        const int count = static_cast<int>(code & 0x7fu);
                        if (pos >= bytes.size() || x + count > w)
                            return fail("Invalid HDR RLE repeat run.");
                        const uint8_t val = bytes[pos++];
                        for (int k = 0; k < count; ++k)
                            scanline[static_cast<size_t>(x++) * 4u + static_cast<size_t>(ch)] = val;
                    } else {
                        const int count = static_cast<int>(code);
                        if (count == 0 || pos + static_cast<size_t>(count) > bytes.size() || x + count > w)
                            return fail("Invalid HDR RLE literal run.");
                        for (int k = 0; k < count; ++k)
                            scanline[static_cast<size_t>(x++) * 4u + static_cast<size_t>(ch)] = bytes[pos++];
                    }
                }
            }
        } else {
            if (pos + static_cast<size_t>(w) * 4u > bytes.size())
                return fail("Unexpected EOF inside flat HDR scanline.");
            std::memcpy(scanline.data(), bytes.data() + pos, static_cast<size_t>(w) * 4u);
            pos += static_cast<size_t>(w) * 4u;
        }

        const int dstY = flipY ? (h - 1 - row) : row;
        for (int x = 0; x < w; ++x) {
            const size_t sIdx = static_cast<size_t>(x) * 4u;
            const Vec3 lin = rgbeToLinear(
                scanline[sIdx], scanline[sIdx + 1u], scanline[sIdx + 2u], scanline[sIdx + 3u]);
            img.setPixel(x, dstY, lin);
        }
    }

    out = std::move(img);
    return true;
}

bool HdrEnvironmentLoader::loadRadianceHdrFromFile(
    const std::string& path,
    HdrImage& out,
    std::string* outError)
{
    std::ifstream ifs(path, std::ios::binary | std::ios::ate);
    if (!ifs.is_open()) {
        if (outError) *outError = "Cannot open HDR file: " + path;
        return false;
    }
    const auto sz = ifs.tellg();
    if (sz <= 0 || sz > 64 * 1024 * 1024) {
        if (outError) *outError = "Invalid HDR file size.";
        return false;
    }
    std::vector<uint8_t> bytes(static_cast<size_t>(sz));
    ifs.seekg(0, std::ios::beg);
    ifs.read(reinterpret_cast<char*>(bytes.data()), sz);
    return loadRadianceHdrFromBytes(bytes, out, outError);
}

std::vector<uint8_t> HdrEnvironmentLoader::encodeRadianceHdrRle(const HdrImage& img)
{
    std::vector<uint8_t> out;
    if (!img.valid())
        return out;

    const std::string hdr = "#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y "
        + std::to_string(img.height) + " +X " + std::to_string(img.width) + "\n";
    out.insert(out.end(), hdr.begin(), hdr.end());

    const int w = img.width;
    const int h = img.height;
    const bool useRle = (w >= 8 && w <= 32767);
    std::vector<uint8_t> rowRgbe(static_cast<size_t>(w) * 4u);

    for (int row = 0; row < h; ++row) {
        const int srcY = h - 1 - row; // -Y top-down convention
        for (int x = 0; x < w; ++x)
            linearToRgbe(img.pixelAt(x, srcY), &rowRgbe[static_cast<size_t>(x) * 4u]);

        if (!useRle) {
            out.insert(out.end(), rowRgbe.begin(), rowRgbe.end());
            continue;
        }

        out.push_back(2u);
        out.push_back(2u);
        out.push_back(static_cast<uint8_t>((w >> 8) & 0xff));
        out.push_back(static_cast<uint8_t>(w & 0xff));

        for (int ch = 0; ch < 4; ++ch) {
            int cur = 0;
            while (cur < w) {
                int runLen = 1;
                const uint8_t first = rowRgbe[static_cast<size_t>(cur) * 4u + static_cast<size_t>(ch)];
                while (cur + runLen < w && runLen < 127
                       && rowRgbe[static_cast<size_t>(cur + runLen) * 4u + static_cast<size_t>(ch)] == first)
                {
                    ++runLen;
                }
                if (runLen >= 4) {
                    out.push_back(static_cast<uint8_t>(128 + runLen));
                    out.push_back(first);
                    cur += runLen;
                } else {
                    int litStart = cur;
                    int litLen = 0;
                    while (cur + litLen < w && litLen < 127) {
                        const uint8_t v = rowRgbe[static_cast<size_t>(cur + litLen) * 4u + static_cast<size_t>(ch)];
                        int ahead = 1;
                        while (cur + litLen + ahead < w && ahead < 4
                               && rowRgbe[static_cast<size_t>(cur + litLen + ahead) * 4u + static_cast<size_t>(ch)] == v)
                        {
                            ++ahead;
                        }
                        if (ahead >= 4 && litLen > 0)
                            break;
                        ++litLen;
                    }
                    out.push_back(static_cast<uint8_t>(litLen));
                    for (int k = 0; k < litLen; ++k)
                        out.push_back(rowRgbe[static_cast<size_t>(litStart + k) * 4u + static_cast<size_t>(ch)]);
                    cur += litLen;
                }
            }
        }
    }
    return out;
}

HdrImage HdrEnvironmentLoader::generateBuiltinPreset(BuiltinHdrPreset preset, int width, int height)
{
    HdrImage img;
    img.width = std::clamp(width, 16, 1024);
    img.height = std::clamp(height, 8, 512);
    img.rgb.assign(static_cast<size_t>(img.width) * static_cast<size_t>(img.height) * 3u, 0.0f);

    for (int y = 0; y < img.height; ++y) {
        const float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(img.height);
        for (int x = 0; x < img.width; ++x) {
            const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(img.width);
            const Vec3 d = uvToEquirectDir(u, v).normalized();
            Vec3 col{0.15f, 0.18f, 0.22f};

            switch (preset) {
            case BuiltinHdrPreset::StudioSoftbox: {
                const float upMix = std::clamp(d.y * 0.5f + 0.5f, 0.0f, 1.0f);
                col = Vec3::lerp({0.07f, 0.08f, 0.11f}, {0.32f, 0.38f, 0.48f}, upMix);
                // Warm key softbox (top-right-front)
                const float keyDot = std::max(0.0f, Vec3::dot(d, Vec3{0.58f, 0.68f, 0.45f}.normalized()));
                col = col + Vec3{5.8f, 5.2f, 4.4f} * std::pow(keyDot, 18.0f);
                // Cool cyan rim softbox (left-back)
                const float rimDot = std::max(0.0f, Vec3::dot(d, Vec3{-0.75f, 0.35f, -0.56f}.normalized()));
                col = col + Vec3{1.4f, 3.8f, 6.2f} * std::pow(rimDot, 14.0f);
                // Overhead strip panel
                if (d.y > 0.72f && std::abs(d.x) < 0.45f)
                    col = col + Vec3{3.2f, 3.3f, 3.5f};
                break;
            }
            case BuiltinHdrPreset::SunsetHorizon: {
                const float hor = std::exp(-std::abs(d.y) * 5.0f);
                const Vec3 sky = Vec3::lerp({0.25f, 0.35f, 0.65f}, {1.65f, 0.68f, 0.28f}, hor);
                const Vec3 gnd{0.08f, 0.06f, 0.07f};
                col = (d.y >= 0.0f) ? sky : Vec3::lerp(sky, gnd, std::clamp(-d.y * 4.0f, 0.0f, 1.0f));
                const Vec3 sunDir = Vec3{0.62f, 0.16f, -0.77f}.normalized();
                const float sDot = std::max(0.0f, Vec3::dot(d, sunDir));
                col = col + Vec3{14.0f, 7.2f, 2.5f} * std::pow(sDot, 42.0f)
                          + Vec3{2.2f, 1.0f, 0.4f} * std::pow(sDot, 5.0f);
                break;
            }
            case BuiltinHdrPreset::MidnightNeon: {
                col = Vec3::lerp({0.02f, 0.025f, 0.055f}, {0.06f, 0.08f, 0.18f}, std::clamp(d.y * 0.5f + 0.5f, 0.0f, 1.0f));
                const float mag = std::max(0.0f, Vec3::dot(d, Vec3{0.72f, 0.25f, 0.64f}.normalized()));
                const float cyn = std::max(0.0f, Vec3::dot(d, Vec3{-0.76f, 0.40f, 0.51f}.normalized()));
                col = col + Vec3{7.5f, 0.8f, 5.2f} * std::pow(mag, 16.0f)
                          + Vec3{0.4f, 6.4f, 8.2f} * std::pow(cyn, 16.0f);
                break;
            }
            case BuiltinHdrPreset::AlpineOvercast:
            default: {
                const float zenith = std::clamp(d.y * 0.5f + 0.5f, 0.0f, 1.0f);
                col = Vec3::lerp({0.22f, 0.24f, 0.26f}, {1.15f, 1.24f, 1.38f}, zenith);
                const float softSun = std::max(0.0f, Vec3::dot(d, Vec3{0.35f, 0.82f, 0.45f}.normalized()));
                col = col + Vec3{1.8f, 1.75f, 1.65f} * std::pow(softSun, 6.0f);
                break;
            }
            }
            img.setPixel(x, y, col);
        }
    }
    return img;
}

Vec3 HdrEnvironmentLoader::sampleEquirectangular(const HdrImage& img, Vec3 dir, float rotationDeg) noexcept
{
    if (!img.valid())
        return {0.2f, 0.22f, 0.26f};

    float u = 0.0f, v = 0.0f;
    dirToEquirectUv(dir, rotationDeg, u, v);
    const float fxFull = u * static_cast<float>(img.width);
    const float fyFull = v * static_cast<float>(img.height - 1);
    const int x0 = static_cast<int>(std::floor(fxFull));
    const int y0 = std::clamp(static_cast<int>(std::floor(fyFull)), 0, img.height - 1);
    const int x1 = x0 + 1;
    const int y1 = std::min(y0 + 1, img.height - 1);
    const float fx = fxFull - static_cast<float>(x0);
    const float fy = fyFull - static_cast<float>(y0);

    const Vec3 p00 = img.pixelAt(x0, y0);
    const Vec3 p10 = img.pixelAt(x1, y0);
    const Vec3 p01 = img.pixelAt(x0, y1);
    const Vec3 p11 = img.pixelAt(x1, y1);
    return Vec3::lerp(Vec3::lerp(p00, p10, fx), Vec3::lerp(p01, p11, fx), fy);
}

HdrImage HdrEnvironmentLoader::computeDiffuseIrradianceMap(const HdrImage& env, int outW, int outH)
{
    HdrImage irr;
    irr.width = std::clamp(outW, 8, 128);
    irr.height = std::clamp(outH, 4, 64);
    irr.rgb.assign(static_cast<size_t>(irr.width) * static_cast<size_t>(irr.height) * 3u, 0.0f);
    if (!env.valid())
        return irr;

    constexpr int kPhiSteps = 16;
    constexpr int kThetaSteps = 8;
    for (int y = 0; y < irr.height; ++y) {
        const float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(irr.height);
        for (int x = 0; x < irr.width; ++x) {
            const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(irr.width);
            const Vec3 n = uvToEquirectDir(u, v).normalized();
            const Vec3 up = (std::abs(n.y) < 0.999f) ? Vec3{0.0f, 1.0f, 0.0f} : Vec3{1.0f, 0.0f, 0.0f};
            const Vec3 right = Vec3::cross(up, n).normalized();
            const Vec3 orthoUp = Vec3::cross(n, right);

            Vec3 sum{0.0f, 0.0f, 0.0f};
            float totalWeight = 0.0f;
            for (int p = 0; p < kPhiSteps; ++p) {
                const float phi = (static_cast<float>(p) + 0.5f) / static_cast<float>(kPhiSteps) * kTwoPi;
                const float cp = std::cos(phi);
                const float sp = std::sin(phi);
                for (int t = 0; t < kThetaSteps; ++t) {
                    const float theta = (static_cast<float>(t) + 0.5f) / static_cast<float>(kThetaSteps) * (kPiF * 0.5f);
                    const float st = std::sin(theta);
                    const float ct = std::cos(theta);
                    const Vec3 sampleVec = (right * (st * cp) + orthoUp * (st * sp) + n * ct).normalized();
                    const float w = ct * st;
                    sum = sum + sampleEquirectangular(env, sampleVec) * w;
                    totalWeight += w;
                }
            }
            irr.setPixel(x, y, (totalWeight > 1.0e-5f) ? (sum * (kPiF / (totalWeight * 3.14159265f))) : Vec3{});
        }
    }
    return irr;
}

std::vector<HdrImage> HdrEnvironmentLoader::computePrefilteredSpecularChain(
    const HdrImage& env,
    int baseW,
    int baseH,
    int mipLevels)
{
    const int levels = std::clamp(mipLevels, 1, 6);
    std::vector<HdrImage> mips;
    mips.reserve(static_cast<size_t>(levels));

    for (int m = 0; m < levels; ++m) {
        const float roughness = (levels > 1)
            ? static_cast<float>(m) / static_cast<float>(levels - 1) : 0.0f;
        const int mw = std::max(8, baseW >> m);
        const int mh = std::max(4, baseH >> m);
        HdrImage mip;
        mip.width = mw;
        mip.height = mh;
        mip.rgb.assign(static_cast<size_t>(mw) * static_cast<size_t>(mh) * 3u, 0.0f);

        const uint32_t sampleCount = (m == 0) ? 1u : 24u;
        for (int y = 0; y < mh; ++y) {
            const float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(mh);
            for (int x = 0; x < mw; ++x) {
                const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(mw);
                const Vec3 r = uvToEquirectDir(u, v).normalized();
                if (m == 0) {
                    mip.setPixel(x, y, sampleEquirectangular(env, r));
                    continue;
                }
                Vec3 prefiltered{0.0f, 0.0f, 0.0f};
                float totalW = 0.0f;
                for (uint32_t s = 0; s < sampleCount; ++s) {
                    const Vec2 xi = hammersley(s, sampleCount);
                    const Vec3 h = importanceSampleGgx(xi, r, roughness);
                    const Vec3 l = (h * (2.0f * Vec3::dot(r, h)) - r).normalized();
                    const float nDotL = std::max(Vec3::dot(r, l), 0.0f);
                    if (nDotL > 0.0f) {
                        prefiltered = prefiltered + sampleEquirectangular(env, l) * nDotL;
                        totalW += nDotL;
                    }
                }
                mip.setPixel(x, y, (totalW > 1.0e-5f) ? (prefiltered * (1.0f / totalW)) : Vec3{});
            }
        }
        mips.push_back(std::move(mip));
    }
    return mips;
}

std::vector<float> HdrEnvironmentLoader::computeBrdfIntegrationLut(int size)
{
    const int s = std::clamp(size, 16, 256);
    std::vector<float> lut(static_cast<size_t>(s) * static_cast<size_t>(s) * 2u, 0.0f);
    constexpr uint32_t kSamples = 32u;

    for (int y = 0; y < s; ++y) {
        const float roughness = std::max(0.02f, (static_cast<float>(y) + 0.5f) / static_cast<float>(s));
        for (int x = 0; x < s; ++x) {
            const float nDotV = std::max(0.02f, (static_cast<float>(x) + 0.5f) / static_cast<float>(s));
            const Vec3 v{std::sqrt(std::max(0.0f, 1.0f - nDotV * nDotV)), 0.0f, nDotV};
            const Vec3 n{0.0f, 0.0f, 1.0f};

            float a = 0.0f, b = 0.0f;
            for (uint32_t i = 0; i < kSamples; ++i) {
                const Vec2 xi = hammersley(i, kSamples);
                const Vec3 h = importanceSampleGgx(xi, n, roughness);
                const Vec3 l = (h * (2.0f * Vec3::dot(v, h)) - v).normalized();
                const float nDotL = std::max(l.z, 0.0f);
                const float nDotH = std::max(h.z, 0.0f);
                const float vDotH = std::max(Vec3::dot(v, h), 0.0f);
                if (nDotL > 0.0f && nDotH > 1.0e-5f) {
                    const float g = geometrySmithIbl(nDotV, nDotL, roughness);
                    const float gVis = (g * vDotH) / std::max(1.0e-5f, nDotH * nDotV);
                    const float fc = std::pow(std::clamp(1.0f - vDotH, 0.0f, 1.0f), 5.0f);
                    a += (1.0f - fc) * gVis;
                    b += fc * gVis;
                }
            }
            const size_t idx = (static_cast<size_t>(y) * static_cast<size_t>(s) + static_cast<size_t>(x)) * 2u;
            lut[idx] = std::clamp(a / static_cast<float>(kSamples), 0.0f, 1.0f);
            lut[idx + 1u] = std::clamp(b / static_cast<float>(kSamples), 0.0f, 1.0f);
        }
    }
    return lut;
}

IblPrecomputeBundle HdrEnvironmentLoader::buildIblBundle(
    const HdrImage& env,
    int irrW,
    int irrH,
    int specBaseW,
    int specBaseH,
    int mipLevels,
    int brdfSize)
{
    IblPrecomputeBundle bundle;
    bundle.environment = env;
    bundle.diffuseIrradiance = computeDiffuseIrradianceMap(bundle.environment, irrW, irrH);
    bundle.prefilteredSpecularMips = computePrefilteredSpecularChain(bundle.environment, specBaseW, specBaseH, mipLevels);
    bundle.brdfLutSize = std::clamp(brdfSize, 16, 256);
    bundle.brdfLutRg = computeBrdfIntegrationLut(bundle.brdfLutSize);
    return bundle;
}

} // namespace plugit::core::scene
