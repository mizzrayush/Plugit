#pragma once
#include "plugit/export/ExportTypes.h"
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace plugit::exporter {

struct InstallerRenderInput {
    ExportValidationReport report;
    std::vector<ExportFormat> formats = defaultExportFormats();
    std::filesystem::path artefactsDir;
    std::filesystem::path outputInstallerDir;
};

struct ExternalToolRunResult {
    bool success = false;
    bool toolMissing = false;
    std::filesystem::path outputArtifact;
    std::string message;
    std::string redactedLog;
};

// Phase 7 Section Q (7.216-7.218): Deterministic Windows Inno Setup .iss codegen,
// ISCC.exe compilation, and opt-in Authenticode signtool.exe wrapper.
class InstallerCodegen {
public:
    [[nodiscard]] static std::string deriveDeterministicAppGuid(std::string_view bundleId);
    [[nodiscard]] static std::string renderIssScript(const InstallerRenderInput& input);

    [[nodiscard]] static bool writeIssScript(
        const InstallerRenderInput& input,
        const std::filesystem::path& outIssPath,
        std::string* errOut = nullptr);

    [[nodiscard]] static std::filesystem::path detectIsccPath(const std::filesystem::path& overridePath = {});
    [[nodiscard]] static std::filesystem::path detectSignToolPath(const std::filesystem::path& overridePath = {});

    [[nodiscard]] static std::string buildSignCommand(
        const std::filesystem::path& signToolExe,
        const model::CodeSigningConfig& cfg,
        const std::filesystem::path& targetFile,
        std::string_view pfxPassword = {});

    [[nodiscard]] static std::string redactSensitiveArgs(std::string_view text);

    [[nodiscard]] static ExternalToolRunResult runIsccCompiler(
        const std::filesystem::path& issScriptPath,
        const std::filesystem::path& isccOverridePath = {},
        std::filesystem::path* detectedExeOut = nullptr);

    [[nodiscard]] static ExternalToolRunResult runAuthenticodeSign(
        const model::CodeSigningConfig& cfg,
        const std::filesystem::path& targetFile,
        std::string_view pfxPassword = {},
        const std::filesystem::path& signToolOverridePath = {});
};

} // namespace plugit::exporter
