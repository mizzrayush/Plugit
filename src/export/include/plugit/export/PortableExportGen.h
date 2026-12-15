#pragma once
#include "plugit/export/ExportTypes.h"
#include <string>

namespace plugit::exporter {

class PortableExportGen {
public:
    [[nodiscard]] static std::string renderPortableCMakeLists(
        const ExportValidationReport& report,
        const ExportRequest& request,
        bool hasTranspiledDatit = false);

    [[nodiscard]] static std::string renderBuildScript(
        const ExportValidationReport& report,
        const ExportRequest& request);

    [[nodiscard]] static std::string renderPortableCiWorkflow(
        const ExportValidationReport& report,
        ExportTargetPlatform platform);

    [[nodiscard]] static std::string renderPortableReadme(
        const ExportValidationReport& report,
        const ExportRequest& request);

    [[nodiscard]] static std::string makeLv2Uri(
        const model::ExportConfig& cfg,
        const std::string& slug);
};

} // namespace plugit::exporter
