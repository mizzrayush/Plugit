#pragma once
#include "plugit/export/ExportBuilder.h"
#include "plugit/nodes/NodeRegistry.h"
#include <filesystem>
#include <string>
#include <vector>

namespace plugit::exporter {

struct BatchSuiteEntryReport {
    std::filesystem::path patchPath;
    std::string pluginName;
    bool valid = false;
    bool generated = false;
    std::string message;
};

struct BatchSuiteResult {
    bool success = false;
    size_t validCount = 0;
    size_t generatedCount = 0;
    std::filesystem::path suiteIssPath;
    std::vector<BatchSuiteEntryReport> entries;
    std::string errorMessage;
};

/**
 * @brief Validates a batch of `.plugit` patches, generates per-plugin export projects,
 *        and emits a unified multi-plugin Inno Setup suite `.iss` installer script.
 */
class BatchSuiteExporter {
public:
    [[nodiscard]] static BatchSuiteResult exportSuite(
        const std::vector<std::filesystem::path>& patchFiles,
        const std::filesystem::path& outputRootDir,
        const std::string& suiteName,
        const std::string& companyName,
        const nodes::NodeRegistry& registry,
        const std::filesystem::path& sdkRootDir = {},
        const std::filesystem::path& depsRootDir = {});
};

} // namespace plugit::exporter
