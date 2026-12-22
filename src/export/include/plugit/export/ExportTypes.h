#pragma once
#include "plugit/model/PatchDocument.h"
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace plugit::exporter {

enum class ExportTargetPlatform : uint8_t {
    Windows = 0,
    Linux = 1,
    MacOsSource = 2
};

inline const char* targetPlatformName(ExportTargetPlatform p) noexcept
{
    switch (p) {
    case ExportTargetPlatform::Windows:     return "windows";
    case ExportTargetPlatform::Linux:       return "linux";
    case ExportTargetPlatform::MacOsSource: return "macos-source";
    }
    return "windows";
}

inline const char* targetPlatformDisplayName(ExportTargetPlatform p) noexcept
{
    switch (p) {
    case ExportTargetPlatform::Windows:     return "Windows (EXE / VST3 / CLAP)";
    case ExportTargetPlatform::Linux:       return "Linux (WSL2 Build / Source)";
    case ExportTargetPlatform::MacOsSource: return "macOS Source Bundle (Mac / CI Only)";
    }
    return "Windows";
}

inline ExportTargetPlatform parseTargetPlatform(std::string_view raw) noexcept
{
    std::string norm;
    for (unsigned char c : raw) {
        if (!std::isspace(c) && c != '-' && c != '_')
            norm.push_back(static_cast<char>(std::tolower(c)));
    }
    if (norm == "linux" || norm == "wsl" || norm == "wsl2" || norm == "lv2")
        return ExportTargetPlatform::Linux;
    if (norm == "macossource" || norm == "macos" || norm == "mac" || norm == "osx" || norm == "darwin" || norm == "apple")
        return ExportTargetPlatform::MacOsSource;
    return ExportTargetPlatform::Windows;
}

// Formats supported by Direct Export. Legacy/proprietary formats (AAX, VST2)
// remain in the enum as rejected values so existing callers receive a clear error code.
enum class ExportFormat : uint8_t {
    Standalone = 0,
    VST3 = 1,
    CLAP = 2,
    AU = 3,
    AAX = 4,
    AUv3 = 5,
    VST2 = 6,
    LV2 = 7
};

constexpr bool isSupportedExportFormat(ExportFormat f, ExportTargetPlatform platform) noexcept
{
    switch (platform) {
    case ExportTargetPlatform::Windows:
        return f == ExportFormat::Standalone || f == ExportFormat::VST3 || f == ExportFormat::CLAP;
    case ExportTargetPlatform::Linux:
        return f == ExportFormat::Standalone || f == ExportFormat::VST3
            || f == ExportFormat::CLAP || f == ExportFormat::LV2;
    case ExportTargetPlatform::MacOsSource:
        return f == ExportFormat::Standalone || f == ExportFormat::VST3
            || f == ExportFormat::CLAP || f == ExportFormat::AU || f == ExportFormat::AUv3;
    }
    return false;
}

constexpr bool isSupportedExportFormat(ExportFormat f) noexcept
{
    return isSupportedExportFormat(f, ExportTargetPlatform::Windows);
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
    case ExportFormat::LV2:        return "LV2";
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
    case ExportFormat::LV2:  return "FORMAT_NOT_SUPPORTED_LV2";
    default:                 return "";
    }
}

inline const char* unsupportedFormatMessage(ExportFormat f, ExportTargetPlatform platform = ExportTargetPlatform::Windows) noexcept
{
    switch (f) {
    case ExportFormat::AU:
        return platform == ExportTargetPlatform::Linux
            ? "AU / .component export is macOS-only and not supported on Linux."
            : "AU / .component export is macOS-only and out of scope for the Windows-only product (ADR-013).";
    case ExportFormat::AAX:
        return "AAX export needs Avid Pro Tools wrapping and is out of scope (ADR-013).";
    case ExportFormat::AUv3:
        return platform == ExportTargetPlatform::Linux
            ? "AUv3 app-extension export is macOS/iOS-only and not supported on Linux."
            : "AUv3 app-extension export is macOS/iOS-only and out of scope (ADR-013).";
    case ExportFormat::VST2:
        return "VST2 is a legacy format that the product no longer builds (ADR-013).";
    case ExportFormat::LV2:
        return platform == ExportTargetPlatform::MacOsSource
            ? "LV2 export is targeted for Linux hosts; deselect LV2 or switch Target Platform to Linux."
            : "LV2 export is targeted for Linux hosts; switch Target Platform to Linux (ADR-013).";
    default:
        return "";
    }
}

inline std::vector<ExportFormat> defaultExportFormats(ExportTargetPlatform platform = ExportTargetPlatform::Windows)
{
    if (platform == ExportTargetPlatform::MacOsSource)
        return {ExportFormat::Standalone, ExportFormat::VST3, ExportFormat::CLAP, ExportFormat::AU};
    return {ExportFormat::Standalone, ExportFormat::VST3, ExportFormat::CLAP};
}

struct FormatSelection {
    std::vector<ExportFormat> formats = defaultExportFormats();
    std::vector<std::string> dropped; // Tokens removed by the ADR-013 migration or target filter
};

// Maps a stored or user-typed format list onto the supported set for the given
// target platform. Unsupported and unknown tokens are dropped cleanly.
inline FormatSelection parseFormatTokens(const std::vector<std::string>& tokens,
                                         ExportTargetPlatform platform)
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
        if (t == "standalone" || t == "exe" || t == "app") {
            add(ExportFormat::Standalone); sawKnown = true;
        } else if (t == "vst3") {
            add(ExportFormat::VST3); sawKnown = true;
        } else if (t == "clap") {
            add(ExportFormat::CLAP); sawKnown = true;
        } else if (t == "lv2") {
            if (isSupportedExportFormat(ExportFormat::LV2, platform)) {
                add(ExportFormat::LV2); sawKnown = true;
            } else {
                sel.dropped.push_back(raw);
            }
        } else if (t == "au" || t == ".component" || t == "component") {
            if (isSupportedExportFormat(ExportFormat::AU, platform)) {
                add(ExportFormat::AU); sawKnown = true;
            } else {
                sel.dropped.push_back(raw);
            }
        } else if (t == "auv3" || t == "au3" || t == "au_v3") {
            if (isSupportedExportFormat(ExportFormat::AUv3, platform)) {
                add(ExportFormat::AUv3); sawKnown = true;
            } else {
                sel.dropped.push_back(raw);
            }
        } else if (t == "aax" || t == "vst2" || t == "vst"
                   || t == "macos" || t == "mac" || t == "universal" || t == "macosuniversal") {
            sel.dropped.push_back(raw);
        } else {
            sel.dropped.push_back(raw);
        }
    }
    if (!sawKnown)
        sel.formats = defaultExportFormats(platform);
    return sel;
}

inline FormatSelection parseFormatTokens(const std::vector<std::string>& tokens)
{
    return parseFormatTokens(tokens, ExportTargetPlatform::Windows);
}

struct ExportRequest {
    std::filesystem::path outputDir;
    std::filesystem::path sdkRootDir;
    std::filesystem::path depsCacheDir; // Optional path to pre-populated _deps (offline fast build)
    ExportTargetPlatform targetPlatform = ExportTargetPlatform::Windows;
    std::vector<ExportFormat> formats = defaultExportFormats();
    std::string buildType{"RelWithDebInfo"};
    bool generateCiWorkflow = true;
    bool runPluginval = false;
    std::optional<model::ExportConfig> overrideConfig;
    // Phase 7 Section Q (7.217, 7.218): runtime-only credentials/tool overrides (never persisted in .plugit)
    std::string signingPfxPassword;
    std::filesystem::path isccOverridePath;
    std::filesystem::path signToolOverridePath;
    std::string wslDistro; // Optional WSL2 distro name when building Linux plugins on Windows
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
inline constexpr size_t kMaxRenderedManifestBytes = 2u * 1024u * 1024u;

struct ExportValidationReport {
    bool valid = false;
    bool useWebViewUi = false;
    bool enableAra2 = false;
    bool usesOnnxRuntime = false;
    ExportTargetPlatform targetPlatform = ExportTargetPlatform::Windows;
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
    std::filesystem::path buildScriptPath;
    std::filesystem::path portableReadmePath;
    std::filesystem::path issScriptPath;
    std::vector<std::filesystem::path> customNodePaths;
};

} // namespace plugit::exporter
