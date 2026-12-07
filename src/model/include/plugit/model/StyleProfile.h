#pragma once
#include <array>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace plugit::model {

struct ReferenceStyleAnalysis {
    bool valid = false;
    size_t imagesAnalyzed = 0;
    std::vector<std::filesystem::path> sourceFiles; // First <= 4 sorted PNG/JPG/BMP/PPM files
    std::vector<uint32_t> dominantColorsArgb;       // Up to 6 k-means centroids (most prominent first)
    uint32_t suggestedBackgroundArgb = 0xff10141cu;
    uint32_t suggestedPlateArgb = 0xff18202cu;
    uint32_t suggestedAccentArgb = 0xff22d3eeu;
    uint32_t suggestedSecondaryAccentArgb = 0xfff59e0bu;
    uint32_t suggestedTextArgb = 0xffe6edf3u;
    float averageLuminance = 0.2f;                  // 0..1
    float saturationRichness = 0.4f;                // 0..1
    float materialMetallicity = 0.35f;              // 0=matte flat .. 1=glossy metallic gradient
    float visualDensity = 0.5f;                     // 0=minimalist sparse .. 1=dense rack/controls
};

struct StyleProfile {
    static constexpr size_t kMaxRulesChars = 6000;

    std::string folderName;
    std::filesystem::path folderPath;
    bool folderExists = false;
    bool styleFileFound = false;
    bool rulesTruncated = false;

    // Plain header-first key/value tokens (parsed before first non-key line; NO YAML --- fences)
    uint32_t backgroundColor = 0xff0d1117u;
    uint32_t platesColor = 0xff161b22u;
    uint32_t textColor = 0xffe6edf3u;
    uint32_t secondaryTextColor = 0xff8b9bb0u;
    uint32_t lightColor = 0xff22d3eeu;              // Accent / LED glow / light emission
    uint32_t knobsColor = 0xff38bdf8u;
    uint32_t bordersColor = 0xff293b4fu;
    std::string fontName{"Inter"};
    std::string lookMode{"Night"};                  // "Night" | "Day" | "Warm" | "Flat" | "Glass" | "software" | "vector" | "hardware"
    std::string knobStyle{"standard"};              // "standard" | "brushed_cap" | "minimal" | "hardware_dial"
    std::string meterStyle{"bar"};                  // "bar" | "needle_vu" | "seg_led"
    std::string rulesText;                          // <= 6,000 chars plain prose (HTML comments stripped)
    bool hasExplicitBackground = false;
    bool hasExplicitPlates = false;
    bool hasExplicitText = false;
    bool hasExplicitLight = false;
    bool hasExplicitKnobs = false;
    bool hasExplicitLook = false;
    bool hasWoodCheeks = false;
    bool noSectionBadges = false;
    bool singleAccentOnly = false;
    bool uppercaseLabels = false;
    bool preferShortLabels = false;
    bool preferLimiter = false;
    int maxKnobsPerSection = 0;                     // 0 = unconstrained; >0 parsed from "at most N knobs..."

    ReferenceStyleAnalysis referenceAnalysis{};
    std::vector<std::string> warnings;
};

struct BuiltinStyleExample {
    std::string id;
    std::string displayName;
    std::string description;
    std::string styleMarkdownContent;
};

class StyleProfileParser {
public:
    [[nodiscard]] static const std::vector<BuiltinStyleExample>& builtInExamples();

    [[nodiscard]] static StyleProfile parseStyleMarkdown(
        std::string_view markdown,
        std::filesystem::path sourceFolder = {});

    [[nodiscard]] static StyleProfile loadFromStyleFolder(
        const std::filesystem::path& styleFolder);

    static bool createStyleFolderWithExample(
        const std::filesystem::path& targetFolder,
        std::string_view exampleId,
        std::string* errOut = nullptr);

    // Strip <!-- ... --> comments and normalize hex tokens (#RGB / #RRGGBB / #AARRGGBB / named colors)
    [[nodiscard]] static std::string stripHtmlComments(std::string_view text);
    [[nodiscard]] static bool tryParseColorHexOrName(std::string_view token, uint32_t& outArgb) noexcept;
    static void deriveHarmoniousColors(StyleProfile& profile) noexcept;
};

class ReferenceImageAnalyzer {
public:
    static constexpr size_t kMaxReferenceImages = 4;

    // Scans <styleFolder>/references/ picking first 4 sorted PNG/JPG/JPEG/BMP/PPM images (ignores examples/).
    [[nodiscard]] static std::vector<std::filesystem::path> findSortedReferenceImages(
        const std::filesystem::path& styleFolder);

    // Runs deterministic K-Means palette, luminance, sheen, and density analysis over RGBA8 images (pure C++20).
    struct RgbaImageSpan {
        const uint8_t* rgbaPixels = nullptr; // Row-major R,G,B,A bytes
        uint32_t width = 0;
        uint32_t height = 0;
    };

    [[nodiscard]] static ReferenceStyleAnalysis analyzeRgbaImages(
        const std::vector<RgbaImageSpan>& images,
        std::vector<std::filesystem::path> sourcePaths = {});

    // Pure-C++ disk loader supporting PPM/BMP/uncompressed PNG chunks (used headless without JUCE;
    // Editor uses ReferenceImageDecoder via JUCE for JPEG + zlib compressed PNG then calls analyzeRgbaImages()).
    [[nodiscard]] static ReferenceStyleAnalysis analyzeFolderHeadless(
        const std::filesystem::path& styleFolder);
};

} // namespace plugit::model
