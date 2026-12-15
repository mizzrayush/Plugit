#pragma once
#include "plugit/model/PatchDocument.h"
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace plugit::exporter {

// ADR-013: Plugit is a Windows-only product. Only Standalone, VST3 and CLAP are
// built. AU, AAX, AUv3 and VST2 stay in the enum as rejected values so that a
// caller gets a named error code instead of a silent drop.
enum class ExportFormat : uint8_t {
    Standalone = 0,
    VST3 = 1,
    CLAP = 2,
    AU = 3,
    AAX = 4,
    AUv3 = 5,
    VST2 = 6
};

constexpr bool isSupportedExportFormat(ExportFormat f) noexcept
{
    return f == ExportFormat::Standalone || f == ExportFormat::VST3 || f == ExportFormat::CLAP;
}

inline const char* exportFormatName(ExportFormat f) noexcept
{
    switch (f) {
    case ExportFormat::Standalone: return "Standalone";
    case ExportFormat::VST3:       return "VST3";
    case ExportFormat::CLAP:       return "CLAP";
    case ExportFormat::AU:         return "AU";
    case ExportFormat::AAX:        return "AAX";
    case ExportFormat::AUv3:       return "AUv3";
    case ExportFormat::VST2:       return "VST2";
    }
    return "Unknown";
}

inline const char* unsupportedFormatCode(ExportFormat f) noexcept
{
    switch (f) {
    case ExportFormat::AU:   return "FORMAT_NOT_SUPPORTED_AU";
    case ExportFormat::AAX:  return "FORMAT_NOT_SUPPORTED_AAX";
    case ExportFormat::AUv3: return "FORMAT_NOT_SUPPORTED_AUv3";
    case ExportFormat::VST2: return "FORMAT_NOT_SUPPORTED_VST2";
    default:                 return "";
    }
}

inline const char* unsupportedFormatMessage(ExportFormat f) noexcept
{
    switch (f) {
    case ExportFormat::AU:
        return "AU / .component export is macOS-only and out of scope for the Windows-only product (ADR-013).";
    case ExportFormat::AAX:
        return "AAX export needs Avid Pro Tools wrapping and is out of scope (ADR-013).";
    case ExportFormat::AUv3:
        return "AUv3 app-extension export is macOS/iOS-only and out of scope (ADR-013).";
    case ExportFormat::VST2:
        return "VST2 is a legacy format that the product no longer builds (ADR-013).";
    default:
        return "";
    }
}

inline std::vector<ExportFormat> defaultExportFormats()
{
    return {ExportFormat::Standalone, ExportFormat::VST3, ExportFormat::CLAP};
}

struct FormatSelection {
    std::vector<ExportFormat> formats = defaultExportFormats();
    std::vector<std::string> dropped; // Tokens removed by the ADR-013 migration
};

// Maps a stored or user-typed format list onto the ADR-013 set. Unsupported and
// unknown tokens are dropped and reported once by name, never as an error.
inline FormatSelection parseFormatTokens(const std::vector<std::string>& tokens)
{
    FormatSelection sel;
    sel.formats.clear();
    auto normalise = [](std::string s) {
        std::string out;
        for (unsigned char c : s)
            if (!std::isspace(c))
                out.push_back(static_cast<char>(std::tolower(c)));
        return out;
    };
    auto add = [&sel](ExportFormat f) {
        if (std::find(sel.formats.begin(), sel.formats.end(), f) == sel.formats.end())
            sel.formats.push_back(f);
    };
    bool sawKnown = false;
    for (const auto& raw : tokens) {
        const auto t = normalise(raw);
        if (t.empty())
            continue;
        if (t == "standalone" || t == "exe")               { add(ExportFormat::Standalone); sawKnown = true; }
        else if (t == "vst3")                              { add(ExportFormat::VST3); sawKnown = true; }
        else if (t == "clap")                              { add(ExportFormat::CLAP); sawKnown = true; }
        else if (t == "au" || t == "auv3" || t == "au3" || t == "au_v3" || t == ".component") {
            sel.dropped.push_back(raw);
        }
        else if (t == "aax") { sel.dropped.push_back(raw); }
        else if (t == "vst2" || t == "vst") { sel.dropped.push_back(raw); }
        else if (t == "macos" || t == "mac" || t == "universal" || t == "macosuniversal") {
            sel.dropped.push_back(raw);
        }
        else {
            sel.dropped.push_back(raw);
        }
    }
    if (!sawKnown)
        sel.formats = defaultExportFormats();
    return sel;
}

struct ExportRequest {
    std::filesystem::path outputDir;
    std::filesystem::path sdkRootDir;
    std::filesystem::path depsCacheDir; // Optional path to pre-populated _deps (offline fast build)
    std::vector<ExportFormat> formats = defaultExportFormats();
    std::string buildType{"RelWithDebInfo"};
    bool generateCiWorkflow = true;
    bool runPluginval = false;
    std::optional<model::ExportConfig> overrideConfig;
    // Phase 7 Section Q (7.217, 7.218): runtime-only credentials/tool overrides (never persisted in .plugit)
    std::string signingPfxPassword;
    std::filesystem::path isccOverridePath;
    std::filesystem::path signToolOverridePath;
};

struct ExportValidationIssue {
    enum class Severity : uint8_t { Warning = 0, Error = 1 };
    Severity severity = Severity::Error;
    std::string code;
    std::string message;
    uint64_t nodeId = 0;
};

// Phase 7 (7.34): a generated `ExportManifest.h` that grows past this cap means
// the factory bank was not de-duplicated. Fail before CMake instead of writing
// a header the compiler will choke on.
inline constexpr size_t kMaxRenderedManifestBytes = 512u * 1024u;

struct ExportValidationReport {
    bool valid = false;
    bool useWebViewUi = false;
    bool enableAra2 = false;
    std::string araFactoryId;
    std::string araDocumentArchiveId;
    std::string pluginSlug;
    model::ExportConfig resolvedConfig{};
    std::set<std::string> usedNodeTypeIds;
    std::vector<model::ParameterBindingModel> exposedParameters;
    // Phase 7 (7.36): the resolved `Include in Export` subset, already sorted by
    // `order` then `id`, so codegen only renders what the validator accepted.
    model::FactoryPresetBank factoryBank;
    std::vector<model::CustomCppNodeSpec> customCppNodes;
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
    std::filesystem::path issScriptPath;
    std::vector<std::filesystem::path> customNodePaths;
};

} // namespace plugit::exporter
