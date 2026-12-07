#pragma once
#include "plugit/nodes/NodeRegistry.h"
#include <filesystem>
#include <string>

namespace plugit::model {

struct FactoryLibraryInstallReport {
    bool alreadyCurrent = false;
    size_t packsWritten = 0;
    size_t modulesWritten = 0;
    size_t presetsWritten = 0;
    size_t coversWritten = 0;
};

/**
 * @brief Idempotent installer for the 8 curated Factory Module Packs (64 modules,
 *        256 .plugmprst presets, _pack.json manifests & _cover.png cover art).
 */
class FactoryLibraryInstaller {
public:
    static constexpr const char* kStampVersion = "6.4.2-unified-presets";

    [[nodiscard]] static bool isInstalledAndCurrent(const std::filesystem::path& modulesRootDir);

    [[nodiscard]] static bool installIfNeeded(
        const std::filesystem::path& modulesRootDir,
        const nodes::NodeRegistry& registry,
        FactoryLibraryInstallReport* outReport = nullptr,
        std::string* errOut = nullptr,
        const std::filesystem::path& presetsRootDir = {});

    [[nodiscard]] static bool forceReinstall(
        const std::filesystem::path& modulesRootDir,
        const nodes::NodeRegistry& registry,
        FactoryLibraryInstallReport* outReport = nullptr,
        std::string* errOut = nullptr,
        const std::filesystem::path& presetsRootDir = {});
};

} // namespace plugit::model
