#pragma once
#include "plugit/export/ExportBuilder.h"
#include "plugit/export/ExportTypes.h"
#include <atomic>
#include <filesystem>
#include <string>

namespace plugit::exporter {

struct WslToolchainProbe {
    bool wslAvailable = false;
    bool hasCmake = false;
    bool hasNinja = false;
    bool hasCxxCompiler = false;
    bool hasLinuxAudioX11Libs = false;
    std::string distroName;
    std::string rawDetails;

    [[nodiscard]] bool canCompile() const noexcept
    {
        return wslAvailable && hasCmake && hasCxxCompiler && hasLinuxAudioX11Libs;
    }

    [[nodiscard]] std::string installInstructions() const;
};

class WslLinuxBuilder {
public:
    [[nodiscard]] static std::string windowsToWslPath(const std::filesystem::path& winPath);

    [[nodiscard]] static WslToolchainProbe probeToolchain(const std::string& distro = {});

    [[nodiscard]] static std::string buildCmakeShellCommand(
        const ExportValidationReport& report,
        const ExportRequest& request,
        const std::string& wslStagingDir,
        const std::string& wslBuildDir,
        const std::string& wslSdkDir,
        const std::string& wslDepsCacheDir);

    [[nodiscard]] static ExportBuildResult build(
        ExportBuildResult& result,
        const model::PatchDocument& doc,
        const ExportRequest& request,
        ExportProgressCallback onProgress,
        const std::atomic<bool>* cancelRequested);
};

} // namespace plugit::exporter
