#pragma once
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace plugit::model {

/**
 * @brief Pure C++20 procedural RGBA vector-rasterized cover artwork generator + valid PNG encoder.
 * Produces deterministic 96x96 RGBA _cover.png archives & Base64 data URIs for every factory
 * and user module pack with zero third-party or GUI image library dependencies.
 */
class PackCoverArtGenerator {
public:
    static constexpr uint32_t kDefaultWidth = 96;
    static constexpr uint32_t kDefaultHeight = 96;

    [[nodiscard]] static std::vector<uint8_t> renderPackCoverRgba(
        std::string_view packId,
        uint32_t accentColorArgb,
        uint32_t width = kDefaultWidth,
        uint32_t height = kDefaultHeight);

    [[nodiscard]] static std::vector<uint8_t> encodeRgbaPng(
        uint32_t width,
        uint32_t height,
        const std::vector<uint8_t>& rgba);

    [[nodiscard]] static std::string toBase64(const std::vector<uint8_t>& bytes);

    [[nodiscard]] static std::vector<uint8_t> fromBase64(std::string_view b64);

    [[nodiscard]] static std::string buildPackCoverBase64(
        std::string_view packId,
        uint32_t accentColorArgb);

    [[nodiscard]] static bool writePackCoverPngFile(
        const std::filesystem::path& filePath,
        std::string_view packId,
        uint32_t accentColorArgb,
        std::string* errOut = nullptr);
};

} // namespace plugit::model
