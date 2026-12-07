#pragma once
#include "plugit/export/ExportTypes.h"

namespace plugit::exporter {

class ExportValidator {
public:
    [[nodiscard]] static ExportValidationReport validate(
        const model::PatchDocument& doc,
        const ExportRequest& request = {});

    [[nodiscard]] static std::string makePluginSlug(const std::string& pluginName);
    [[nodiscard]] static std::string deriveFourCharCode(const std::string& seed, bool requireUppercase);
};

} // namespace plugit::exporter
