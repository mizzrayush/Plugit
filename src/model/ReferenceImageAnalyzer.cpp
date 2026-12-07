#include "plugit/model/StyleProfile.h"
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <fstream>
#include <limits>
#include <sstream>

namespace plugit::model {

namespace detail {
bool decodeHeadlessPngRgba(const std::vector<uint8_t>& bytes, uint32_t& outW, uint32_t& outH, std::vector<uint8_t>& outRgba);
bool decodeHeadlessJpegRgba(const std::vector<uint8_t>& bytes, uint32_t& outW, uint32_t& outH, std::vector<uint8_t>& outRgba);
} // namespace detail

namespace {

std::string toLowerAscii(std::string s)
{
    for (char& c : s)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool isImageExt(std::string ext)
{
    ext = toLowerAscii(std::move(ext));
    return ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".bmp" || ext == ".ppm";
}

struct OwnedImage {
    uint32_t w = 0;
    uint32_t h = 0;
    std::vector<uint8_t> rgba;
};

// Minimal pure-C++ headless decoder for PPM (P3/P6) & uncompressed 24/32-bit BMP (zero JUCE dependency)
bool tryLoadHeadlessImage(const std::filesystem::path& path, OwnedImage& out)
{
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs.is_open())
        return false;
    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
    if (bytes.size() < 12)
        return false;

    // 1. BMP ("BM")
    if (bytes[0] == 'B' && bytes[1] == 'M' && bytes.size() >= 54) {
        auto rd32 = [&](size_t o) -> uint32_t {
            return static_cast<uint32_t>(bytes[o])
                 | (static_cast<uint32_t>(bytes[o + 1]) << 8)
                 | (static_cast<uint32_t>(bytes[o + 2]) << 16)
                 | (static_cast<uint32_t>(bytes[o + 3]) << 24);
        };
        auto rd16 = [&](size_t o) -> uint16_t {
            return static_cast<uint16_t>(bytes[o] | (bytes[o + 1] << 8));
        };
        const uint32_t dataOffset = rd32(10);
        const int32_t w = static_cast<int32_t>(rd32(18));
        const int32_t hSigned = static_cast<int32_t>(rd32(22));
        const uint16_t bpp = rd16(28);
        const uint32_t comp = rd32(30);
        const uint32_t h = static_cast<uint32_t>(std::abs(hSigned));
        if (w <= 0 || h == 0 || w > 4096 || h > 4096 || comp != 0 || (bpp != 24 && bpp != 32))
            return false;
        const size_t ch = bpp / 8;
        const size_t stride = ((static_cast<size_t>(w) * bpp + 31) / 32) * 4;
        if (dataOffset + stride * h > bytes.size())
            return false;
        out.w = static_cast<uint32_t>(w);
        out.h = h;
        out.rgba.resize(static_cast<size_t>(w) * h * 4);
        const bool bottomUp = (hSigned > 0);
        for (uint32_t y = 0; y < h; ++y) {
            const uint32_t srcY = bottomUp ? (h - 1 - y) : y;
            const uint8_t* rowPtr = bytes.data() + dataOffset + srcY * stride;
            for (uint32_t x = 0; x < static_cast<uint32_t>(w); ++x) {
                const size_t di = (static_cast<size_t>(y) * out.w + x) * 4;
                out.rgba[di + 0] = rowPtr[x * ch + 2];
                out.rgba[di + 1] = rowPtr[x * ch + 1];
                out.rgba[di + 2] = rowPtr[x * ch + 0];
                out.rgba[di + 3] = (ch == 4) ? rowPtr[x * ch + 3] : 255;
            }
        }
        return true;
    }

    // 2. PPM ("P3" ASCII or "P6" binary)
    if (bytes[0] == 'P' && (bytes[1] == '3' || bytes[1] == '6')) {
        const bool binary = (bytes[1] == '6');
        std::string hdr(reinterpret_cast<const char*>(bytes.data()), std::min<size_t>(bytes.size(), 512));
        std::istringstream iss(hdr);
        std::string magic;
        uint32_t w = 0, h = 0, maxVal = 0;
        iss >> magic >> w >> h >> maxVal;
        if (w == 0 || h == 0 || w > 4096 || h > 4096 || maxVal == 0 || maxVal > 255)
            return false;
        out.w = w;
        out.h = h;
        out.rgba.resize(static_cast<size_t>(w) * h * 4);
        if (binary) {
            const auto pos = iss.tellg();
            size_t off = (pos > 0) ? static_cast<size_t>(pos) + 1 : 0;
            if (off == 0 || off + static_cast<size_t>(w) * h * 3 > bytes.size())
                return false;
            for (size_t i = 0; i < static_cast<size_t>(w) * h; ++i) {
                out.rgba[i * 4 + 0] = bytes[off + i * 3 + 0];
                out.rgba[i * 4 + 1] = bytes[off + i * 3 + 1];
                out.rgba[i * 4 + 2] = bytes[off + i * 3 + 2];
                out.rgba[i * 4 + 3] = 255;
            }
            return true;
        } else {
            std::string fullText(reinterpret_cast<const char*>(bytes.data()), bytes.size());
            std::istringstream fullIss(fullText);
            fullIss >> magic >> w >> h >> maxVal;
            for (size_t i = 0; i < static_cast<size_t>(w) * h; ++i) {
                int r = 0, g = 0, b = 0;
                if (!(fullIss >> r >> g >> b))
                    return false;
                out.rgba[i * 4 + 0] = static_cast<uint8_t>(std::clamp(r, 0, 255));
                out.rgba[i * 4 + 1] = static_cast<uint8_t>(std::clamp(g, 0, 255));
                out.rgba[i * 4 + 2] = static_cast<uint8_t>(std::clamp(b, 0, 255));
                out.rgba[i * 4 + 3] = 255;
            }
            return true;
        }
    }

    // 3. Pure-C++20 PNG & Baseline JPEG decoders (enables real PNG/JPG refs in headless plugit-mcp!)
    if (bytes.size() >= 8 && bytes[0] == 0x89u && bytes[1] == 'P' && bytes[2] == 'N' && bytes[3] == 'G') {
        if (detail::decodeHeadlessPngRgba(bytes, out.w, out.h, out.rgba))
            return true;
    }
    if (bytes.size() >= 4 && bytes[0] == 0xFFu && bytes[1] == 0xD8u) {
        if (detail::decodeHeadlessJpegRgba(bytes, out.w, out.h, out.rgba))
            return true;
    }
    return false;
}

float rgbLuminance(float r, float g, float b) noexcept
{
    return (0.2126f * r + 0.7152f * g + 0.0722f * b) / 255.0f;
}

float rgbSaturation(float r, float g, float b) noexcept
{
    const float mx = std::max({r, g, b});
    const float mn = std::min({r, g, b});
    return (mx > 1.0f) ? (mx - mn) / mx : 0.0f;
}

uint32_t packArgb(float r, float g, float b) noexcept
{
    return 0xff000000u
         | (static_cast<uint32_t>(std::clamp(std::round(r), 0.0f, 255.0f)) << 16)
         | (static_cast<uint32_t>(std::clamp(std::round(g), 0.0f, 255.0f)) << 8)
         |  static_cast<uint32_t>(std::clamp(std::round(b), 0.0f, 255.0f));
}

} // namespace

std::vector<std::filesystem::path> ReferenceImageAnalyzer::findSortedReferenceImages(
    const std::filesystem::path& styleFolder)
{
    std::vector<std::filesystem::path> files;
    std::error_code ec;
    const auto refsDir = styleFolder / "references";
    if (!std::filesystem::exists(refsDir, ec) || !std::filesystem::is_directory(refsDir, ec))
        return files;

    for (const auto& entry : std::filesystem::directory_iterator(refsDir, ec)) {
        if (!entry.is_regular_file(ec))
            continue;
        if (isImageExt(entry.path().extension().string()))
            files.push_back(entry.path());
    }

    std::sort(files.begin(), files.end(), [](const std::filesystem::path& a, const std::filesystem::path& b) {
        return toLowerAscii(a.filename().string()) < toLowerAscii(b.filename().string());
    });
    if (files.size() > kMaxReferenceImages)
        files.resize(kMaxReferenceImages);
    return files;
}

ReferenceStyleAnalysis ReferenceImageAnalyzer::analyzeRgbaImages(
    const std::vector<RgbaImageSpan>& images,
    std::vector<std::filesystem::path> sourcePaths)
{
    ReferenceStyleAnalysis out;
    out.sourceFiles = std::move(sourcePaths);

    struct Sample { float r, g, b; };
    std::vector<Sample> samples;
    samples.reserve(4096);

    double lumSum = 0.0;
    double satSum = 0.0;
    double sharpEdges = 0.0;
    double softGradients = 0.0;
    size_t gradSamples = 0;
    size_t validImages = 0;

    for (const auto& img : images) {
        if (!img.rgbaPixels || img.width == 0 || img.height == 0)
            continue;
        ++validImages;
        const uint32_t stepX = std::max(1u, img.width / 32u);
        const uint32_t stepY = std::max(1u, img.height / 32u);
        for (uint32_t y = 0; y < img.height; y += stepY) {
            for (uint32_t x = 0; x < img.width; x += stepX) {
                const size_t idx = (static_cast<size_t>(y) * img.width + x) * 4;
                if (img.rgbaPixels[idx + 3] < 24)
                    continue;
                const float r = img.rgbaPixels[idx + 0];
                const float g = img.rgbaPixels[idx + 1];
                const float b = img.rgbaPixels[idx + 2];
                samples.push_back({r, g, b});
                lumSum += rgbLuminance(r, g, b);
                satSum += rgbSaturation(r, g, b);

                if (x + stepX < img.width) {
                    const size_t rIdx = (static_cast<size_t>(y) * img.width + (x + stepX)) * 4;
                    const float dl = std::abs(rgbLuminance(r, g, b) - rgbLuminance(
                        img.rgbaPixels[rIdx], img.rgbaPixels[rIdx + 1], img.rgbaPixels[rIdx + 2]));
                    ++gradSamples;
                    if (dl > 0.14f) sharpEdges += 1.0;
                    else if (dl > 0.015f) softGradients += 1.0;
                }
            }
        }
    }

    out.imagesAnalyzed = validImages;
    if (samples.empty())
        return out;

    out.valid = true;
    out.averageLuminance = static_cast<float>(lumSum / static_cast<double>(samples.size()));
    out.saturationRichness = static_cast<float>(satSum / static_cast<double>(samples.size()));
    if (gradSamples > 0) {
        out.visualDensity = std::clamp(static_cast<float>(sharpEdges / static_cast<double>(gradSamples)) * 2.5f, 0.1f, 1.0f);
        out.materialMetallicity = std::clamp(static_cast<float>(softGradients / static_cast<double>(gradSamples)) * 1.6f, 0.05f, 1.0f);
    }

    // Deterministic 6-centroid K-Means initialized via evenly spaced luminance percentiles
    constexpr size_t K = 6;
    std::array<Sample, K> centroids{};
    std::array<size_t, K> counts{};
    for (size_t k = 0; k < K; ++k) {
        const size_t pick = (samples.size() * (k * 2 + 1)) / (2 * K);
        centroids[k] = samples[std::min(pick, samples.size() - 1)];
    }

    std::vector<size_t> assign(samples.size(), 0);
    for (int iter = 0; iter < 10; ++iter) {
        std::array<Sample, K> accum{};
        counts.fill(0);
        for (size_t i = 0; i < samples.size(); ++i) {
            float bestD = std::numeric_limits<float>::max();
            size_t bestK = 0;
            for (size_t k = 0; k < K; ++k) {
                const float dr = samples[i].r - centroids[k].r;
                const float dg = samples[i].g - centroids[k].g;
                const float db = samples[i].b - centroids[k].b;
                const float d = dr * dr + dg * dg + db * db;
                if (d < bestD) { bestD = d; bestK = k; }
            }
            assign[i] = bestK;
            accum[bestK].r += samples[i].r;
            accum[bestK].g += samples[i].g;
            accum[bestK].b += samples[i].b;
            ++counts[bestK];
        }
        for (size_t k = 0; k < K; ++k) {
            if (counts[k] > 0) {
                const float inv = 1.0f / static_cast<float>(counts[k]);
                centroids[k] = {accum[k].r * inv, accum[k].g * inv, accum[k].b * inv};
            }
        }
    }

    struct WeightedCluster {
        uint32_t argb = 0;
        size_t count = 0;
        float lum = 0.0f;
        float sat = 0.0f;
    };
    std::vector<WeightedCluster> ranked;
    for (size_t k = 0; k < K; ++k) {
        if (counts[k] == 0)
            continue;
        ranked.push_back({
            packArgb(centroids[k].r, centroids[k].g, centroids[k].b),
            counts[k],
            rgbLuminance(centroids[k].r, centroids[k].g, centroids[k].b),
            rgbSaturation(centroids[k].r, centroids[k].g, centroids[k].b)
        });
    }
    std::sort(ranked.begin(), ranked.end(), [](const auto& a, const auto& b) { return a.count > b.count; });

    for (const auto& c : ranked)
        out.dominantColorsArgb.push_back(c.argb);

    if (!ranked.empty()) {
        out.suggestedBackgroundArgb = ranked.front().argb;
        const bool isDark = ranked.front().lum < 0.5f;
        out.suggestedTextArgb = isDark ? 0xffeef2f6u : 0xff0f172au;
        out.suggestedPlateArgb = ranked.size() > 1 ? ranked[1].argb : ranked[0].argb;

        // Pick most vibrant cluster for primary accent
        const auto bestSat = std::max_element(ranked.begin(), ranked.end(),
            [](const auto& a, const auto& b) { return a.sat < b.sat; });
        out.suggestedAccentArgb = bestSat->argb;
        out.suggestedSecondaryAccentArgb = (ranked.size() > 2 && ranked[2].argb != out.suggestedAccentArgb)
            ? ranked[2].argb : out.suggestedAccentArgb;
    }

    return out;
}

ReferenceStyleAnalysis ReferenceImageAnalyzer::analyzeFolderHeadless(const std::filesystem::path& styleFolder)
{
    auto paths = findSortedReferenceImages(styleFolder);
    if (paths.empty())
        return {};

    std::vector<OwnedImage> decoded;
    decoded.reserve(paths.size());
    std::vector<RgbaImageSpan> spans;
    for (const auto& p : paths) {
        OwnedImage img;
        if (tryLoadHeadlessImage(p, img)) {
            decoded.push_back(std::move(img));
            spans.push_back({decoded.back().rgba.data(), decoded.back().w, decoded.back().h});
        }
    }
    if (spans.empty())
        return {};
    return analyzeRgbaImages(spans, std::move(paths));
}

} // namespace plugit::model
