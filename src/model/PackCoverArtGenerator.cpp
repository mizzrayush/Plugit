#include "plugit/model/PackCoverArtGenerator.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <fstream>

namespace plugit::model {
namespace {

constexpr float kPiCover = 3.14159265358979323846f;

void writeBe32(std::vector<uint8_t>& dst, uint32_t v)
{
    dst.push_back(static_cast<uint8_t>((v >> 24) & 0xffu));
    dst.push_back(static_cast<uint8_t>((v >> 16) & 0xffu));
    dst.push_back(static_cast<uint8_t>((v >> 8) & 0xffu));
    dst.push_back(static_cast<uint8_t>(v & 0xffu));
}

uint32_t crc32Update(uint32_t crc, const uint8_t* data, size_t len) noexcept
{
    crc = ~crc;
    for (size_t i = 0; i < len; ++i) {
        crc ^= data[i];
        for (int b = 0; b < 8; ++b)
            crc = (crc >> 1) ^ ((crc & 1u) ? 0xedb88320u : 0u);
    }
    return ~crc;
}

uint32_t adler32Compute(const std::vector<uint8_t>& data) noexcept
{
    uint32_t s1 = 1u;
    uint32_t s2 = 0u;
    for (uint8_t b : data) {
        s1 = (s1 + b) % 65521u;
        s2 = (s2 + s1) % 65521u;
    }
    return (s2 << 16) | s1;
}

void appendPngChunk(std::vector<uint8_t>& png, const char tag[4], const std::vector<uint8_t>& payload)
{
    writeBe32(png, static_cast<uint32_t>(payload.size()));
    const size_t tagPos = png.size();
    png.push_back(static_cast<uint8_t>(tag[0]));
    png.push_back(static_cast<uint8_t>(tag[1]));
    png.push_back(static_cast<uint8_t>(tag[2]));
    png.push_back(static_cast<uint8_t>(tag[3]));
    png.insert(png.end(), payload.begin(), payload.end());
    const uint32_t crc = crc32Update(0u, png.data() + tagPos, png.size() - tagPos);
    writeBe32(png, crc);
}

void blendPixel(
    std::vector<uint8_t>& rgba,
    int w, int h,
    int x, int y,
    uint8_t r, uint8_t g, uint8_t b, float alpha) noexcept
{
    if (x < 0 || y < 0 || x >= w || y >= h || alpha <= 0.0f)
        return;
    const float a = std::clamp(alpha, 0.0f, 1.0f);
    const size_t idx = (static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)) * 4u;
    rgba[idx + 0] = static_cast<uint8_t>(std::clamp(static_cast<float>(rgba[idx + 0]) * (1.0f - a) + static_cast<float>(r) * a, 0.0f, 255.0f));
    rgba[idx + 1] = static_cast<uint8_t>(std::clamp(static_cast<float>(rgba[idx + 1]) * (1.0f - a) + static_cast<float>(g) * a, 0.0f, 255.0f));
    rgba[idx + 2] = static_cast<uint8_t>(std::clamp(static_cast<float>(rgba[idx + 2]) * (1.0f - a) + static_cast<float>(b) * a, 0.0f, 255.0f));
    rgba[idx + 3] = 255u;
}

void drawDisc(
    std::vector<uint8_t>& rgba,
    int w, int h,
    float cx, float cy, float radius,
    uint8_t r, uint8_t g, uint8_t b, float alpha) noexcept
{
    const int x0 = std::max(0, static_cast<int>(std::floor(cx - radius - 1.5f)));
    const int x1 = std::min(w - 1, static_cast<int>(std::ceil(cx + radius + 1.5f)));
    const int y0 = std::max(0, static_cast<int>(std::floor(cy - radius - 1.5f)));
    const int y1 = std::min(h - 1, static_cast<int>(std::ceil(cy + radius + 1.5f)));
    for (int py = y0; py <= y1; ++py) {
        for (int px = x0; px <= x1; ++px) {
            const float d = std::hypot(static_cast<float>(px) - cx, static_cast<float>(py) - cy);
            const float cov = std::clamp(radius + 0.6f - d, 0.0f, 1.0f);
            if (cov > 0.0f)
                blendPixel(rgba, w, h, px, py, r, g, b, alpha * cov);
        }
    }
}

void drawRing(
    std::vector<uint8_t>& rgba,
    int w, int h,
    float cx, float cy, float radius, float thickness,
    uint8_t r, uint8_t g, uint8_t b, float alpha) noexcept
{
    const int x0 = std::max(0, static_cast<int>(std::floor(cx - radius - thickness - 1.5f)));
    const int x1 = std::min(w - 1, static_cast<int>(std::ceil(cx + radius + thickness + 1.5f)));
    const int y0 = std::max(0, static_cast<int>(std::floor(cy - radius - thickness - 1.5f)));
    const int y1 = std::min(h - 1, static_cast<int>(std::ceil(cy + radius + thickness + 1.5f)));
    const float halfT = thickness * 0.5f;
    for (int py = y0; py <= y1; ++py) {
        for (int px = x0; px <= x1; ++px) {
            const float dist = std::abs(std::hypot(static_cast<float>(px) - cx, static_cast<float>(py) - cy) - radius);
            const float cov = std::clamp(halfT + 0.7f - dist, 0.0f, 1.0f);
            if (cov > 0.0f)
                blendPixel(rgba, w, h, px, py, r, g, b, alpha * cov);
        }
    }
}

void drawSegment(
    std::vector<uint8_t>& rgba,
    int w, int h,
    float x0, float y0, float x1, float y1, float thickness,
    uint8_t r, uint8_t g, uint8_t b, float alpha) noexcept
{
    const float len = std::hypot(x1 - x0, y1 - y0);
    const int steps = std::max(1, static_cast<int>(std::ceil(len * 1.4f)));
    for (int i = 0; i <= steps; ++i) {
        const float u = static_cast<float>(i) / static_cast<float>(steps);
        drawDisc(rgba, w, h, x0 + (x1 - x0) * u, y0 + (y1 - y0) * u, thickness * 0.5f, r, g, b, alpha);
    }
}

} // namespace

std::vector<uint8_t> PackCoverArtGenerator::renderPackCoverRgba(
    std::string_view packId,
    uint32_t accentColorArgb,
    uint32_t width,
    uint32_t height)
{
    const int w = static_cast<int>(std::max<uint32_t>(16, width));
    const int h = static_cast<int>(std::max<uint32_t>(16, height));
    std::vector<uint8_t> rgba(static_cast<size_t>(w) * static_cast<size_t>(h) * 4u, 255u);

    const uint8_t ar = static_cast<uint8_t>((accentColorArgb >> 16) & 0xffu);
    const uint8_t ag = static_cast<uint8_t>((accentColorArgb >> 8) & 0xffu);
    const uint8_t ab = static_cast<uint8_t>(accentColorArgb & 0xffu);

    const float cx = static_cast<float>(w) * 0.5f;
    const float cy = static_cast<float>(h) * 0.5f;
    const float maxR = std::hypot(cx, cy);

    // Rich dark brushed gradient backdrop with subtle radial spotlight in pack accent
    for (int y = 0; y < h; ++y) {
        const float ny = static_cast<float>(y) / static_cast<float>(h);
        for (int x = 0; x < w; ++x) {
            const float d = std::hypot(static_cast<float>(x) - cx, static_cast<float>(y) - cy) / maxR;
            const float glow = std::pow(std::clamp(1.0f - d * 1.15f, 0.0f, 1.0f), 2.0f) * 0.34f;
            const float baseV = 11.0f + (1.0f - ny) * 10.0f;
            const size_t idx = (static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)) * 4u;
            rgba[idx + 0] = static_cast<uint8_t>(std::clamp(baseV + static_cast<float>(ar) * glow, 0.0f, 255.0f));
            rgba[idx + 1] = static_cast<uint8_t>(std::clamp(baseV * 1.15f + static_cast<float>(ag) * glow, 0.0f, 255.0f));
            rgba[idx + 2] = static_cast<uint8_t>(std::clamp(baseV * 1.38f + static_cast<float>(ab) * glow, 0.0f, 255.0f));
            rgba[idx + 3] = 255u;
        }
    }

    // Fine architectural grid lines + rounded outer accent bezel
    for (int g = w / 6; g < w; g += std::max(1, w / 6)) {
        for (int p = 2; p < h - 2; ++p) {
            blendPixel(rgba, w, h, g, p, ar, ag, ab, 0.08f);
            blendPixel(rgba, w, h, p, g, ar, ag, ab, 0.08f);
        }
    }

    const float scale = static_cast<float>(std::min(w, h)) / 96.0f;
    if (packId == "pack_synths") {
        // Multi-harmonic wave ribbons
        for (int x = 10; x < w - 10; ++x) {
            const float u = static_cast<float>(x - 10) / static_cast<float>(std::max(1, w - 20));
            const float y1 = cy - std::sin(u * 2.0f * kPiCover) * 18.0f * scale;
            const float y2 = cy - (std::sin(u * 4.0f * kPiCover) * 10.0f + std::cos(u * 6.0f * kPiCover) * 6.0f) * scale;
            drawDisc(rgba, w, h, static_cast<float>(x), y1, 1.8f * scale, ar, ag, ab, 0.92f);
            drawDisc(rgba, w, h, static_cast<float>(x), y2, 1.3f * scale, 240, 248, 255, 0.72f);
        }
    } else if (packId == "pack_physical_drums") {
        drawRing(rgba, w, h, cx, cy, 30.0f * scale, 2.0f * scale, ar, ag, ab, 0.85f);
        drawRing(rgba, w, h, cx, cy, 20.0f * scale, 1.6f * scale, 255, 255, 255, 0.65f);
        drawRing(rgba, w, h, cx, cy, 10.0f * scale, 1.4f * scale, ar, ag, ab, 0.92f);
        drawDisc(rgba, w, h, cx, cy, 4.0f * scale, 255, 230, 180, 0.95f);
    } else if (packId == "pack_spatial") {
        // Constellation diamond + bloom halo
        const float rad = 26.0f * scale;
        for (int i = 0; i < 6; ++i) {
            const float a0 = static_cast<float>(i) * (kPiCover / 3.0f);
            const float a1 = static_cast<float>((i + 2) % 6) * (kPiCover / 3.0f);
            drawSegment(rgba, w, h,
                        cx + std::cos(a0) * rad, cy + std::sin(a0) * rad,
                        cx + std::cos(a1) * rad, cy + std::sin(a1) * rad,
                        1.4f * scale, ar, ag, ab, 0.70f);
            drawDisc(rgba, w, h, cx + std::cos(a0) * rad, cy + std::sin(a0) * rad, 3.2f * scale, 235, 248, 255, 0.92f);
        }
    } else if (packId == "pack_tape_delays") {
        const float r = 13.5f * scale;
        const float ySpool = cy - 4.0f * scale;
        drawRing(rgba, w, h, cx - 18.0f * scale, ySpool, r, 2.2f * scale, ar, ag, ab, 0.90f);
        drawRing(rgba, w, h, cx + 18.0f * scale, ySpool, r, 2.2f * scale, ar, ag, ab, 0.90f);
        drawSegment(rgba, w, h, cx - 18.0f * scale, ySpool + r, cx + 18.0f * scale, ySpool + r, 2.0f * scale, 250, 230, 170, 0.85f);
    } else if (packId == "pack_spectral_sat") {
        for (int b = 0; b < 8; ++b) {
            const float bx = 14.0f * scale + static_cast<float>(b) * 9.5f * scale;
            const float bh = (14.0f + ((b * 17) % 30)) * scale;
            drawSegment(rgba, w, h, bx, cy + 20.0f * scale, bx, cy + 20.0f * scale - bh, 4.2f * scale, ar, ag, ab, 0.88f);
        }
    } else if (packId == "pack_mastering") {
        drawRing(rgba, w, h, cx, cy + 12.0f * scale, 28.0f * scale, 2.2f * scale, ar, ag, ab, 0.78f);
        drawSegment(rgba, w, h, cx, cy + 12.0f * scale, cx + 18.0f * scale, cy - 12.0f * scale, 2.2f * scale, 255, 240, 180, 0.95f);
        drawDisc(rgba, w, h, cx, cy + 12.0f * scale, 4.2f * scale, ar, ag, ab, 0.95f);
    } else if (packId == "pack_sequencers") {
        const float r = 25.0f * scale;
        drawRing(rgba, w, h, cx, cy, r, 1.5f * scale, ar, ag, ab, 0.55f);
        for (int s = 0; s < 8; ++s) {
            const float ang = static_cast<float>(s) * (kPiCover * 0.25f);
            const bool active = (s % 2 == 0) || (s == 3);
            drawDisc(rgba, w, h, cx + std::cos(ang) * r, cy + std::sin(ang) * r,
                     (active ? 4.0f : 2.2f) * scale, active ? 255 : ar, active ? 255 : ag, active ? 255 : ab, 0.94f);
        }
    } else {
        // Eurorack modular patch matrix motif
        for (int r = 0; r < 3; ++r) {
            for (int c = 0; c < 3; ++c) {
                const float gx = 24.0f * scale + static_cast<float>(c) * 24.0f * scale;
                const float gy = 24.0f * scale + static_cast<float>(r) * 24.0f * scale;
                drawDisc(rgba, w, h, gx, gy, 3.2f * scale, ar, ag, ab, 0.85f);
            }
        }
        drawSegment(rgba, w, h, 24.0f * scale, 24.0f * scale, 72.0f * scale, 48.0f * scale, 2.2f * scale, 255, 240, 190, 0.92f);
        drawSegment(rgba, w, h, 48.0f * scale, 24.0f * scale, 72.0f * scale, 72.0f * scale, 2.2f * scale, ar, ag, ab, 0.92f);
    }

    return rgba;
}

std::vector<uint8_t> PackCoverArtGenerator::encodeRgbaPng(
    uint32_t width,
    uint32_t height,
    const std::vector<uint8_t>& rgba)
{
    if (width == 0 || height == 0 || rgba.size() < static_cast<size_t>(width) * static_cast<size_t>(height) * 4u)
        return {};

    // Build raw scanlines with filter type 0 per row
    const size_t stride = static_cast<size_t>(width) * 4u;
    std::vector<uint8_t> raw;
    raw.reserve(static_cast<size_t>(height) * (stride + 1u));
    for (uint32_t y = 0; y < height; ++y) {
        raw.push_back(0u);
        const size_t rowStart = static_cast<size_t>(y) * stride;
        raw.insert(raw.end(), rgba.begin() + static_cast<std::ptrdiff_t>(rowStart),
                   rgba.begin() + static_cast<std::ptrdiff_t>(rowStart + stride));
    }

    // Wrap raw scanlines in valid stored-block zlib stream
    std::vector<uint8_t> zlib;
    zlib.reserve(raw.size() + 64u);
    zlib.push_back(0x78u);
    zlib.push_back(0x01u);
    size_t offset = 0;
    while (offset < raw.size()) {
        const size_t chunk = std::min<size_t>(65535u, raw.size() - offset);
        const bool isLast = (offset + chunk >= raw.size());
        zlib.push_back(isLast ? 0x01u : 0x00u);
        const uint16_t len = static_cast<uint16_t>(chunk);
        const uint16_t nlen = static_cast<uint16_t>(~len);
        zlib.push_back(static_cast<uint8_t>(len & 0xffu));
        zlib.push_back(static_cast<uint8_t>((len >> 8) & 0xffu));
        zlib.push_back(static_cast<uint8_t>(nlen & 0xffu));
        zlib.push_back(static_cast<uint8_t>((nlen >> 8) & 0xffu));
        zlib.insert(zlib.end(), raw.begin() + static_cast<std::ptrdiff_t>(offset),
                    raw.begin() + static_cast<std::ptrdiff_t>(offset + chunk));
        offset += chunk;
    }
    writeBe32(zlib, adler32Compute(raw));

    std::vector<uint8_t> png = {0x89u, 'P', 'N', 'G', 0x0du, 0x0au, 0x1au, 0x0au};
    std::vector<uint8_t> ihdr;
    writeBe32(ihdr, width);
    writeBe32(ihdr, height);
    ihdr.push_back(8u);  // bit depth
    ihdr.push_back(6u);  // RGBA color type
    ihdr.push_back(0u);  // compression
    ihdr.push_back(0u);  // filter
    ihdr.push_back(0u);  // interlace
    appendPngChunk(png, "IHDR", ihdr);
    appendPngChunk(png, "IDAT", zlib);
    appendPngChunk(png, "IEND", {});
    return png;
}

std::string PackCoverArtGenerator::toBase64(const std::vector<uint8_t>& bytes)
{
    static constexpr char kTbl[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve(((bytes.size() + 2u) / 3u) * 4u);
    for (size_t i = 0; i < bytes.size(); i += 3u) {
        const uint32_t b0 = bytes[i];
        const uint32_t b1 = (i + 1u < bytes.size()) ? bytes[i + 1u] : 0u;
        const uint32_t b2 = (i + 2u < bytes.size()) ? bytes[i + 2u] : 0u;
        const uint32_t triple = (b0 << 16) | (b1 << 8) | b2;
        out.push_back(kTbl[(triple >> 18) & 0x3fu]);
        out.push_back(kTbl[(triple >> 12) & 0x3fu]);
        out.push_back((i + 1u < bytes.size()) ? kTbl[(triple >> 6) & 0x3fu] : '=');
        out.push_back((i + 2u < bytes.size()) ? kTbl[triple & 0x3fu] : '=');
    }
    return out;
}

std::vector<uint8_t> PackCoverArtGenerator::fromBase64(std::string_view b64)
{
    auto valOf = [](unsigned char c) noexcept -> int {
        if (c >= 'A' && c <= 'Z') return c - 'A';
        if (c >= 'a' && c <= 'z') return 26 + (c - 'a');
        if (c >= '0' && c <= '9') return 52 + (c - '0');
        if (c == '+') return 62;
        if (c == '/') return 63;
        return -1;
    };
    std::vector<uint8_t> out;
    out.reserve((b64.size() * 3u) / 4u);
    uint32_t acc = 0u;
    int bits = -8;
    for (unsigned char c : b64) {
        if (c == '=') break;
        const int v = valOf(c);
        if (v < 0) continue;
        acc = (acc << 6) | static_cast<uint32_t>(v);
        bits += 6;
        if (bits >= 0) {
            out.push_back(static_cast<uint8_t>((acc >> bits) & 0xffu));
            bits -= 8;
        }
    }
    return out;
}

std::string PackCoverArtGenerator::buildPackCoverBase64(std::string_view packId, uint32_t accentColorArgb)
{
    const auto rgba = renderPackCoverRgba(packId, accentColorArgb, kDefaultWidth, kDefaultHeight);
    return toBase64(encodeRgbaPng(kDefaultWidth, kDefaultHeight, rgba));
}

bool PackCoverArtGenerator::writePackCoverPngFile(
    const std::filesystem::path& filePath,
    std::string_view packId,
    uint32_t accentColorArgb,
    std::string* errOut)
{
    const auto rgba = renderPackCoverRgba(packId, accentColorArgb, kDefaultWidth, kDefaultHeight);
    const auto png = encodeRgbaPng(kDefaultWidth, kDefaultHeight, rgba);
    if (png.empty()) {
        if (errOut) *errOut = "Failed to encode pack PNG artwork";
        return false;
    }
    std::error_code ec;
    std::filesystem::create_directories(filePath.parent_path(), ec);
    std::ofstream ofs(filePath, std::ios::binary | std::ios::trunc);
    if (!ofs) {
        if (errOut) *errOut = "Cannot open _cover.png for writing";
        return false;
    }
    ofs.write(reinterpret_cast<const char*>(png.data()), static_cast<std::streamsize>(png.size()));
    return static_cast<bool>(ofs);
}

} // namespace plugit::model
