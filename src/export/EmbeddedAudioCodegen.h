#pragma once
#include <nlohmann/json.hpp>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <vector>

namespace plugit::exporter {

struct EmbeddedAudioAsset {
    std::string uri;
    std::vector<uint8_t> bytes;
};

inline constexpr std::size_t kMaxEmbeddedAudioAssetTotalBytes = 32ull * 1024ull * 1024ull;

[[nodiscard]] bool collectEmbeddedAudioAssets(
    nlohmann::json& graphObj,
    const std::filesystem::path& sdkRootDir,
    std::vector<EmbeddedAudioAsset>& outAssets,
    std::string& errOut,
    bool embedUserAudio = true);

[[nodiscard]] std::string renderEmbeddedAudioAssetsSection(std::span<const EmbeddedAudioAsset> assets);

} // namespace plugit::exporter
