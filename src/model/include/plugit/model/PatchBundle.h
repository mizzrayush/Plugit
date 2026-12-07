#pragma once
#include "plugit/model/PatchDocument.h"
#include <cstddef>
#include <filesystem>
#include <string>

namespace plugit::model {

struct BundleExportResult {
    bool ok = false;
    size_t assetsBundled = 0;
    size_t missingAssets = 0;
    size_t totalAssetBytes = 0;
    std::string error;
};

struct BundleImportResult {
    bool ok = false;
    size_t assetsExtracted = 0;
    std::string error;
};

/**
 * @brief Collect-all-and-export (.plugitbundle) serializer and extractor.
 *        Embeds referenced .wav/.aiff/.flac/.scl/.png/.jpg/.hdr/.obj/.gltf/.js/.glsl
 *        node & widget assets as deduplicated Base64 entries and rewrites paths cleanly on import.
 */
class PatchBundle {
public:
    [[nodiscard]] static BundleExportResult exportBundle(
        const PatchDocument& doc,
        const std::filesystem::path& destFile);

    [[nodiscard]] static BundleImportResult importBundle(
        const std::filesystem::path& bundleFile,
        const std::filesystem::path& extractAssetDir,
        PatchDocument& outDoc,
        const nodes::NodeRegistry& registry);
};

} // namespace plugit::model
