#pragma once
#include "plugit/export/ExportTypes.h"
#include <atomic>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace plugit::exporter {

struct ExportProgressInfo {
    float progress = 0.0f;       // 0.0 .. 1.0
    std::string stage;           // "Validating", "Generating C++20", "Configuring CMake", "Compiling", "Linking", "Complete", "Cancelled", "Failed"
    std::string detail;          // Current step or file description
    int completedSteps = 0;
    int totalSteps = 0;
    std::string logLine;         // Newly streamed log line, if any
};

using ExportProgressCallback = std::function<void(const ExportProgressInfo&)>;

struct ExportBuildResult {
    bool success = false;
    bool cancelled = false;
    std::string errorMessage;
    std::string buildLog;
    ExportValidationReport report;
    GeneratedExportProject generated;
    std::filesystem::path buildDir;
    std::vector<std::filesystem::path> artifactPaths;
    std::filesystem::path issScriptPath;
    std::filesystem::path setupExePath;
    std::vector<std::string> packagingNotices;
};

class ExportBuilder {
public:
    [[nodiscard]] static std::filesystem::path detectSdkRoot(const std::filesystem::path& hint = {});
    [[nodiscard]] static std::filesystem::path detectDepsCache(const std::filesystem::path& sdkRoot);

    [[nodiscard]] static ExportBuildResult build(
        const model::PatchDocument& doc,
        const ExportRequest& request);

    [[nodiscard]] static ExportBuildResult build(
        const model::PatchDocument& doc,
        const ExportRequest& request,
        ExportProgressCallback onProgress,
        const std::atomic<bool>* cancelRequested = nullptr);

    static void parseBuildLogLine(std::string_view line, ExportProgressInfo& state);
};

} // namespace plugit::exporter
