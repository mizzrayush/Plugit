#pragma once
#include "plugit/export/ExportTypes.h"

namespace plugit::exporter {

struct CustomNodeCheckResult {
    bool valid = true;
    std::string detectedTypeId;
    std::string detectedDisplayName;
    std::filesystem::path resolvedSourcePath;
    std::vector<ExportValidationIssue> issues;
};

class ExportValidator {
public:
    [[nodiscard]] static ExportValidationReport validate(
        const model::PatchDocument& doc,
        const ExportRequest& request = {});

    [[nodiscard]] static std::string makePluginSlug(const std::string& pluginName);
    [[nodiscard]] static std::string deriveFourCharCode(const std::string& seed, bool requireUppercase);

    // Phase 7 Section P (7.209-7.213): shared Custom C++ Node SDK validation
    [[nodiscard]] static bool isValidCustomNodeTypeId(const std::string& typeId);
    [[nodiscard]] static bool isSafeCustomNodeSourcePath(const std::string& sourcePath);
    [[nodiscard]] static CustomNodeCheckResult validateCustomNodeSource(
        const model::CustomCppNodeSpec& spec,
        const std::filesystem::path& sdkRootDir = {});
};

} // namespace plugit::exporter
