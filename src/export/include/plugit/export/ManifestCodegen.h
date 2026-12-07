#pragma once
#include "plugit/export/ExportTypes.h"

namespace plugit::exporter {

class ManifestCodegen {
public:
    [[nodiscard]] static GeneratedExportProject generate(
        const model::PatchDocument& doc,
        const ExportValidationReport& report,
        const ExportRequest& request);

    [[nodiscard]] static std::string renderManifestHeader(const ExportValidationReport& report);
    [[nodiscard]] static std::string renderUsedNodesRegister(const ExportValidationReport& report, bool hasTranspiledDatit = false);
    [[nodiscard]] static std::string renderEmbeddedPatchData(const model::PatchDocument& doc);
    [[nodiscard]] static std::string renderEmbeddedPatchJsonString(const std::string& jsonDump);
    [[nodiscard]] static std::string renderEntryCpp();
    [[nodiscard]] static std::string renderCMakeLists(const ExportValidationReport& report, const ExportRequest& request, bool hasTranspiledDatit = false);
    [[nodiscard]] static std::string renderCiWorkflow(const ExportValidationReport& report);
};

} // namespace plugit::exporter
