#pragma once
#include "plugit/model/PatchDocument.h"
#include <cstdint>
#include <filesystem>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace plugit::exporter {

enum class ExportFormat : uint8_t {
    Standalone = 0,
    VST3 = 1,
    CLAP = 2,
    AU = 3
};

struct ExportRequest {
    std::filesystem::path outputDir;
    std::filesystem::path sdkRootDir;
    std::filesystem::path depsCacheDir; // Optional path to pre-populated _deps (offline fast build)
    std::vector<ExportFormat> formats{ExportFormat::Standalone, ExportFormat::VST3, ExportFormat::CLAP};
    std::string buildType{"RelWithDebInfo"};
    bool generateCiWorkflow = true;
    bool runPluginval = false;
    std::optional<model::ExportConfig> overrideConfig;
};

struct ExportValidationIssue {
    enum class Severity : uint8_t { Warning = 0, Error = 1 };
    Severity severity = Severity::Error;
    std::string code;
    std::string message;
    uint64_t nodeId = 0;
};

struct ExportValidationReport {
    bool valid = false;
    std::string pluginSlug;
    model::ExportConfig resolvedConfig{};
    std::set<std::string> usedNodeTypeIds;
    std::vector<model::ParameterBindingModel> exposedParameters;
    std::vector<ExportValidationIssue> issues;

    [[nodiscard]] size_t errorCount() const noexcept
    {
        size_t cnt = 0;
        for (const auto& i : issues)
            if (i.severity == ExportValidationIssue::Severity::Error) ++cnt;
        return cnt;
    }

    [[nodiscard]] size_t warningCount() const noexcept
    {
        size_t cnt = 0;
        for (const auto& i : issues)
            if (i.severity == ExportValidationIssue::Severity::Warning) ++cnt;
        return cnt;
    }
};

struct GeneratedExportProject {
    bool success = false;
    std::string errorMessage;
    std::filesystem::path stagingDir;
    std::filesystem::path manifestHeaderPath;
    std::filesystem::path nodesRegisterPath;
    std::filesystem::path patchDataPath;
    std::filesystem::path entryCppPath;
    std::filesystem::path transpiledDatitPath;
    std::filesystem::path cmakeListsPath;
    std::filesystem::path ciWorkflowPath;
};

} // namespace plugit::exporter
