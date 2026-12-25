#include "plugit/export/ExportValidator.h"
#include "plugit/model/ExposedParameterBindings.h"
#include "plugit/nodes/Vst3HostNode.h"
#include <algorithm>
#include <array>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <set>
#include <string_view>

namespace plugit::exporter {

namespace {

bool isValidFourCharCode(const std::string& code, bool requireUpper)
{
    if (code.size() != 4)
        return false;
    bool hasUpper = false;
    for (unsigned char c : code) {
        if (!std::isalnum(c))
            return false;
        if (std::isupper(c))
            hasUpper = true;
    }
    return !requireUpper || hasUpper;
}

void collectRecursiveNodes(
    const model::PatchDocument& doc,
    std::set<std::string>& outTypeIds,
    std::set<uint64_t>& outPolyNodeIds,
    bool insidePolySubgraph,
    std::vector<ExportValidationIssue>& issues,
    bool& outHasThirdPartyVst3)
{
    for (const auto& n : doc.nodes()) {
        outTypeIds.insert(n.typeId);
        if (insidePolySubgraph)
            outPolyNodeIds.insert(n.id);
        if (n.typeId == "host.vst3") {
            outHasThirdPartyVst3 = true;
            std::string hostedName = n.label;
            if (const auto* vh = dynamic_cast<const nodes::Vst3HostNode*>(n.processor.get())) {
                if (!vh->pluginDisplayName().empty()) hostedName = vh->pluginDisplayName();
            }
            if (n.state.is_object() && n.state.contains("vst3") && n.state["vst3"].is_object()) {
                const auto pn = n.state["vst3"].value("pluginName", std::string{});
                if (!pn.empty()) hostedName = pn;
            }
            issues.push_back(ExportValidationIssue{
                ExportValidationIssue::Severity::Error,
                "UNSUPPORTED_HOSTED_VST3",
                "Hosted third-party VST3 node '" + hostedName
                    + "' cannot be statically bundled inside Direct Export binaries. "
                      "Replace it with built-in/Datit DSP nodes or export the native Plugit subgraph instead.",
                n.id,
            });
        }
        if (n.state.is_object()) {
            for (const auto& [k, v] : n.state.items()) {
                if (v.is_string()) {
                    const auto s = v.get<std::string>();
                    if (s.find(":\\") != std::string::npos || (!s.empty() && s.front() == '/')) {
                        issues.push_back(ExportValidationIssue{
                            ExportValidationIssue::Severity::Warning,
                            "ABSOLUTE_ASSET_PATH",
                            "Node state field '" + k + "' references an absolute host path (" + s + ") that may not be portable.",
                            n.id,
                        });
                    }
                }
            }
        }
        if (n.subgraph) {
            const bool childIsPoly = insidePolySubgraph
                || n.typeId == "core.poly_container"
                || n.typeId == "mod.poly_module";
            collectRecursiveNodes(*n.subgraph, outTypeIds, outPolyNodeIds, childIsPoly, issues, outHasThirdPartyVst3);
        }
    }
}

} // namespace

std::string ExportValidator::makePluginSlug(const std::string& pluginName)
{
    // Single slug implementation shared with Factory Preset capture (7.17).
    return model::makeParamSlug(pluginName);
}

std::string ExportValidator::deriveFourCharCode(const std::string& seed, bool requireUppercase)
{
    uint32_t h = 2166136261u;
    for (unsigned char c : seed) {
        h ^= c;
        h *= 16777619u;
    }
    static constexpr char kUpper[] = "ABCDEFGHJKLMNPQRSTUVWXYZ";
    static constexpr char kAlphaNum[] = "abcdefghijklmnopqrstuvwxyz0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ";
    std::string code(4, 'A');
    code[0] = kUpper[h % (sizeof(kUpper) - 1)];
    code[1] = kAlphaNum[(h >> 5) % (sizeof(kAlphaNum) - 1)];
    code[2] = kAlphaNum[(h >> 11) % (sizeof(kAlphaNum) - 1)];
    code[3] = kAlphaNum[(h >> 17) % (sizeof(kAlphaNum) - 1)];
    if (!requireUppercase)
        code[0] = static_cast<char>(std::tolower(static_cast<unsigned char>(code[0])));
    return code;
}

ExportValidationReport ExportValidator::validate(
    const model::PatchDocument& doc,
    const ExportRequest& request)
{
    ExportValidationReport report;
    report.useWebViewUi = doc.scene().useWebViewUi;
    report.targetPlatform = request.targetPlatform;
    report.resolvedConfig = request.overrideConfig.value_or(doc.exportConfig());
    if (report.resolvedConfig.pluginName.empty())
        report.resolvedConfig.pluginName = doc.name().empty() ? "PlugitPlugin" : doc.name();
    if (report.resolvedConfig.companyName.empty())
        report.resolvedConfig.companyName = "Plugit";

    report.pluginSlug = makePluginSlug(report.resolvedConfig.pluginName);
    if (report.resolvedConfig.bundleId.empty())
        report.resolvedConfig.bundleId = "com.plugit." + report.pluginSlug;

    if (!isValidFourCharCode(report.resolvedConfig.manufacturerCode, true)) {
        report.issues.push_back({
            ExportValidationIssue::Severity::Warning,
            "INVALID_MFR_CODE",
            "Manufacturer code adjusted to valid 4-char code with uppercase letter.",
            0,
        });
        report.resolvedConfig.manufacturerCode = deriveFourCharCode(report.resolvedConfig.companyName, true);
    }

    if (!isValidFourCharCode(report.resolvedConfig.pluginCode, false) || report.resolvedConfig.pluginCode == "PlgP") {
        report.resolvedConfig.pluginCode = deriveFourCharCode(report.resolvedConfig.pluginName, true);
    }

    if (doc.nodes().empty()) {
        report.issues.push_back({
            ExportValidationIssue::Severity::Error,
            "EMPTY_GRAPH",
            "Cannot export an empty patch graph.",
            0,
        });
    }

    bool hasAudioOut = false;
    bool hasAudioIn = false;
    bool hasMidiIn = false;
    bool hasMidiOut = false;
    bool hasMpeOut = false;
    bool hasScript = false;
    int maxAuxBusNeeded = std::clamp(report.resolvedConfig.auxOutputBusCount, 0, 15);

    auto scanIoNodes = [&](auto& self, const model::PatchDocument& d) -> void {
        for (const auto& n : d.nodes()) {
            if (n.typeId == "core.audio_out" || n.typeId == "core.surround_out") hasAudioOut = true;
            else if (n.typeId == "core.audio_out_bus") {
                int bIdx = 2;
                if (const auto it = n.params.find("busIndex"); it != n.params.end())
                    bIdx = std::clamp(static_cast<int>(std::round(it->second)), 1, 16);
                if (bIdx == 1)
                    hasAudioOut = true;
                maxAuxBusNeeded = std::max(maxAuxBusNeeded, bIdx - 1);
            }
            else if (n.typeId == "core.audio_in" || n.typeId == "core.surround_in" || n.typeId == "core.sidechain_in") hasAudioIn = true;
            else if (n.typeId == "core.midi_in" || n.typeId == "core.midi_cc_in") hasMidiIn = true;
            else if (n.typeId == "core.midi_out") hasMidiOut = true;
            else if (n.typeId == "midi.mpe_out") { hasMidiOut = true; hasMpeOut = true; }
            else if (n.typeId == "scene.script") hasScript = true;
            if (n.subgraph)
                self(self, *n.subgraph);
        }
    };
    scanIoNodes(scanIoNodes, doc);
    report.resolvedConfig.auxOutputBusCount = std::clamp(maxAuxBusNeeded, 0, 15);

    if (hasMidiOut || hasScript)
        report.resolvedConfig.needsMidiOutput = true;
    if (hasMpeOut)
        report.resolvedConfig.supportsMidi2 = true;
    if ((hasMidiIn || hasMpeOut) && hasMidiOut && !hasAudioOut) {
        report.resolvedConfig.isMidiEffect = true;
        report.resolvedConfig.isSynth = false;
    }

    if (!hasAudioOut && !report.resolvedConfig.isMidiEffect) {
        report.issues.push_back({
            ExportValidationIssue::Severity::Error,
            "MISSING_AUDIO_OUT",
            "Root graph must contain a core.audio_out node.",
            0,
        });
    }

    if (!report.resolvedConfig.isSynth && !report.resolvedConfig.isMidiEffect && !hasAudioIn) {
        report.issues.push_back({
            ExportValidationIssue::Severity::Warning,
            "FX_MISSING_AUDIO_IN",
            "Effect plugin has no core.audio_in node; host audio input will not enter the graph.",
            0,
        });
    }

    if (report.resolvedConfig.isSynth && report.resolvedConfig.needsMidiInput && !hasMidiIn) {
        report.issues.push_back({
            ExportValidationIssue::Severity::Warning,
            "SYNTH_MISSING_MIDI_IN",
            "Synth plugin expects MIDI input but has no core.midi_in node.",
            0,
        });
    }

    bool hasVst3 = false;
    std::set<uint64_t> polyNodeIds;
    collectRecursiveNodes(doc, report.usedNodeTypeIds, polyNodeIds, false, report.issues, hasVst3);
    (void)hasVst3;

    bool hasAraNodes = false;
    bool hasOnnxNodes = false;
    for (const auto& tid : report.usedNodeTypeIds) {
        if (tid.rfind("ara.", 0) == 0)
            hasAraNodes = true;
        if (tid == "ml.onnx_runtime")
            hasOnnxNodes = true;
    }
    report.usesOnnxRuntime = hasOnnxNodes;
    report.enableAra2 = report.resolvedConfig.enableAra2 || hasAraNodes;
    report.resolvedConfig.enableAra2 = report.enableAra2;
    report.araFactoryId = !report.resolvedConfig.araFactoryId.empty()
        ? report.resolvedConfig.araFactoryId
        : (report.resolvedConfig.bundleId + ".ara2.factory");
    report.araDocumentArchiveId = !report.resolvedConfig.araDocumentArchiveId.empty()
        ? report.resolvedConfig.araDocumentArchiveId
        : (report.resolvedConfig.bundleId + ".ara2.archive");
    if (report.enableAra2) {
        const bool hasVst3Format = std::find(request.formats.begin(), request.formats.end(), ExportFormat::VST3) != request.formats.end();
        if (!hasVst3Format) {
            report.issues.push_back({
                ExportValidationIssue::Severity::Warning,
                "ARA2_REQUIRES_VST3",
                "ARA2 timeline host integration requires exporting VST3 alongside Standalone/CLAP.",
                0,
            });
        }
    }

    if (request.formats.empty()) {
        report.issues.push_back({
            ExportValidationIssue::Severity::Error,
            "NO_FORMATS",
            "Select at least one export target format.",
            0,
        });
    }

    // Validate formats against the requested target platform.
    // Windows obeys ADR-013 (Standalone, VST3, CLAP); Linux adds LV2; macOS source adds AU/AUv3.
    for (const auto fmt : request.formats) {
        if (isSupportedExportFormat(fmt, request.targetPlatform))
            continue;
        report.issues.push_back({
            ExportValidationIssue::Severity::Error,
            unsupportedFormatCode(fmt),
            unsupportedFormatMessage(fmt, request.targetPlatform),
            0,
        });
    }

    if (request.targetPlatform == ExportTargetPlatform::MacOsSource) {
        report.issues.push_back({
            ExportValidationIssue::Severity::Warning,
            "MACOS_CANNOT_COMPILE_ON_WINDOWS",
            "macOS plugins (AU / AUv3 / VST3 / CLAP / .app) cannot be compiled on a Windows PC. "
            "Exporting generates a portable C++20/CMake source bundle with build_macos.sh and "
            "GitHub Actions CI (macos-latest) to compile on a Mac or macOS CI runner.",
            0,
        });
        if (report.useWebViewUi) {
            report.issues.push_back({
                ExportValidationIssue::Severity::Warning,
                "MACOS_WEBVIEW_UNSUPPORTED",
                "Patch uses Windows WebView2 HTML UI; macOS source bundle sets PLUGIT_ENABLE_WEBVIEW2=OFF "
                "and renders native shader/2D/3D GPU UI fallback unless WKWebView is integrated manually.",
                0,
            });
        }
        if (report.usesOnnxRuntime) {
            report.issues.push_back({
                ExportValidationIssue::Severity::Warning,
                "ONNX_RUNTIME_WINDOWS_ONLY",
                "Patch uses ml.onnx_runtime; prebuilt ONNX Runtime is Windows-only (ADR-013), so macOS source exports "
                "set PLUGIT_ENABLE_ONNX=OFF and run the node in passthrough mode.",
                0,
            });
        }
        if (report.resolvedConfig.installerConfig.generateIss
            || report.resolvedConfig.installerConfig.buildSetupExe
            || report.resolvedConfig.signingConfig.enabled) {
            report.issues.push_back({
                ExportValidationIssue::Severity::Warning,
                "WINDOWS_PACKAGING_IGNORED",
                "Windows Inno Setup (.iss) and Authenticode signing settings are skipped for macOS source exports.",
                0,
            });
        }
    } else if (request.targetPlatform == ExportTargetPlatform::Linux) {
        if (report.useWebViewUi) {
            report.issues.push_back({
                ExportValidationIssue::Severity::Warning,
                "LINUX_WEBVIEW_UNSUPPORTED",
                "Patch uses Windows WebView2 HTML UI; Linux exports set PLUGIT_ENABLE_WEBVIEW2=OFF "
                "and fall back to native GPU/JUCE UI rendering.",
                0,
            });
        }
        if (report.usesOnnxRuntime) {
            report.issues.push_back({
                ExportValidationIssue::Severity::Warning,
                "ONNX_RUNTIME_WINDOWS_ONLY",
                "Patch uses ml.onnx_runtime; prebuilt ONNX Runtime is Windows-only (ADR-013), so Linux exports "
                "set PLUGIT_ENABLE_ONNX=OFF and run the node in passthrough mode.",
                0,
            });
        }
        if (report.resolvedConfig.installerConfig.generateIss
            || report.resolvedConfig.installerConfig.buildSetupExe
            || report.resolvedConfig.signingConfig.enabled) {
            report.issues.push_back({
                ExportValidationIssue::Severity::Warning,
                "WINDOWS_PACKAGING_IGNORED",
                "Windows Inno Setup (.iss) and Authenticode signing settings are skipped for Linux exports.",
                0,
            });
        }
    }

    // Collect & validate unique exposed parameters from Scene widgets + legacy
    // bindings through the shared model helper (7.17), so the manifest and
    // Factory Preset capture always see the same stable exposedParamIds.
    const auto collected = model::collectExposedParameterBindings(doc);
    for (const auto& note : collected.notes) {
        report.issues.push_back({
            ExportValidationIssue::Severity::Warning,
            note.code,
            note.message,
            note.nodeId,
        });
    }
    report.exposedParameters = collected.parameters;
    for (auto& b : report.exposedParameters)
        b.polyModulatable = b.polyModulatable || polyNodeIds.contains(b.targetNodeId);

    // Phase 7 (7.36 / 7.37): resolve the factory bank before the manifest step,
    // validate it, and surface every FACTORY_PRESET_* code as a readable row.
    report.factoryBank = doc.exportFactoryBank().exportedSubset();
    for (const auto& bankIssue : model::FactoryPresetBankValidator::validate(report.factoryBank)) {
        report.issues.push_back({
            ExportValidationIssue::Severity::Error,
            bankIssue.codeName(),
            bankIssue.presetId.empty()
                ? bankIssue.message
                : (bankIssue.message + " (preset '" + bankIssue.presetId + "')"),
            0,
        });
    }

    // Phase 7 Section P (7.209-7.211): Validate attached Custom C++ SDK nodes
    for (const auto& cs : doc.customCppNodes()) {
        auto check = validateCustomNodeSource(cs, request.sdkRootDir);
        for (auto& iss : check.issues)
            report.issues.push_back(std::move(iss));
        model::CustomCppNodeSpec resolved = cs;
        if (resolved.typeId.empty())
            resolved.typeId = check.detectedTypeId;
        if (resolved.displayName.empty())
            resolved.displayName = check.detectedDisplayName;
        if (!check.resolvedSourcePath.empty())
            resolved.sourcePath = check.resolvedSourcePath.string();
        report.customCppNodes.push_back(std::move(resolved));
    }

    report.valid = (report.errorCount() == 0);
    return report;
}

namespace {

std::string trimCopy(std::string_view sv)
{
    size_t b = 0;
    while (b < sv.size() && std::isspace(static_cast<unsigned char>(sv[b]))) ++b;
    size_t e = sv.size();
    while (e > b && std::isspace(static_cast<unsigned char>(sv[e - 1]))) --e;
    return std::string(sv.substr(b, e - b));
}

bool extractMacroParenArgs(const std::string& src, std::string_view macroName, std::string& outArgs)
{
    const size_t pos = src.find(macroName);
    if (pos == std::string::npos)
        return false;
    size_t openP = src.find('(', pos + macroName.size());
    if (openP == std::string::npos)
        return false;
    int depth = 0;
    bool inQuote = false;
    char quoteChar = '\0';
    for (size_t i = openP; i < src.size(); ++i) {
        const char ch = src[i];
        if (inQuote) {
            if (ch == '\\' && i + 1 < src.size()) { ++i; continue; }
            if (ch == quoteChar) inQuote = false;
            continue;
        }
        if (ch == '"' || ch == '\'') { inQuote = true; quoteChar = ch; continue; }
        if (ch == '(') ++depth;
        else if (ch == ')') {
            --depth;
            if (depth == 0) {
                outArgs = src.substr(openP + 1, i - openP - 1);
                return true;
            }
        }
    }
    return false;
}

std::vector<std::string> splitMacroArgs(const std::string& rawArgs)
{
    std::vector<std::string> parts;
    std::string cur;
    bool inQuote = false;
    int depth = 0;
    for (size_t i = 0; i < rawArgs.size(); ++i) {
        const char ch = rawArgs[i];
        if (inQuote) {
            cur.push_back(ch);
            if (ch == '\\' && i + 1 < rawArgs.size()) cur.push_back(rawArgs[++i]);
            else if (ch == '"') inQuote = false;
            continue;
        }
        if (ch == '"') { inQuote = true; cur.push_back(ch); continue; }
        if (ch == '(') { ++depth; cur.push_back(ch); continue; }
        if (ch == ')') { depth = std::max(0, depth - 1); cur.push_back(ch); continue; }
        if (ch == ',' && depth == 0) {
            parts.push_back(trimCopy(cur));
            cur.clear();
            continue;
        }
        cur.push_back(ch);
    }
    if (!cur.empty() || !parts.empty())
        parts.push_back(trimCopy(cur));
    return parts;
}

std::string unquoteToken(std::string tok)
{
    tok = trimCopy(tok);
    if (tok.size() >= 2 && tok.front() == '"' && tok.back() == '"')
        return tok.substr(1, tok.size() - 2);
    return {};
}

bool containsJuceHeaderInclude(const std::string& src)
{
    std::string lower;
    lower.reserve(src.size());
    for (unsigned char c : src)
        lower.push_back(static_cast<char>(std::tolower(c)));
    return lower.find("#include <juce_") != std::string::npos
        || lower.find("#include \"juce_") != std::string::npos
        || lower.find("#include<juce_") != std::string::npos
        || lower.find("#include\"juce_") != std::string::npos;
}

} // namespace

bool ExportValidator::isValidCustomNodeTypeId(const std::string& typeId)
{
    if (typeId.size() < 3 || typeId.front() == '.' || typeId.back() == '.')
        return false;
    if (typeId.find('.') == std::string::npos)
        return false;
    for (unsigned char c : typeId) {
        if (std::isspace(c) || c == '/' || c == '\\')
            return false;
    }
    static constexpr std::array<std::string_view, 16> kReservedPrefixes = {
        "core.", "gen.", "osc.", "flt.", "fx.", "mod.", "midi.", "cv.",
        "util.", "io.", "poly.", "bus.", "ui.", "scene.", "host.", "datit."
    };
    std::string lower;
    lower.reserve(typeId.size());
    for (unsigned char c : typeId)
        lower.push_back(static_cast<char>(std::tolower(c)));
    for (const auto pfx : kReservedPrefixes) {
        if (lower.starts_with(pfx))
            return false;
    }
    return true;
}

bool ExportValidator::isSafeCustomNodeSourcePath(const std::string& sourcePath)
{
    if (sourcePath.empty())
        return false;
    const std::filesystem::path p(sourcePath);
    for (const auto& part : p) {
        if (part == "..")
            return false;
    }
    auto ext = p.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return ext == ".cpp" || ext == ".cc" || ext == ".cxx";
}

CustomNodeCheckResult ExportValidator::validateCustomNodeSource(
    const model::CustomCppNodeSpec& spec,
    const std::filesystem::path& sdkRootDir)
{
    CustomNodeCheckResult res;
    if (!spec.typeId.empty() && !isValidCustomNodeTypeId(spec.typeId)) {
        res.issues.push_back({
            ExportValidationIssue::Severity::Error,
            "CUSTOM_NODE_RESERVED_PREFIX",
            "Custom C++ node typeId '" + spec.typeId
                + "' is invalid or uses a reserved Plugit prefix (use e.g. 'com.yourname.mynode').",
            0,
        });
    }

    if (!isSafeCustomNodeSourcePath(spec.sourcePath)) {
        res.issues.push_back({
            ExportValidationIssue::Severity::Error,
            "CUSTOM_NODE_UNSAFE_PATH",
            "Custom C++ node path '" + spec.sourcePath
                + "' is unsafe or unsupported (must be a clean .cpp/.cc/.cxx path without '..').",
            0,
        });
        res.valid = false;
        return res;
    }

    std::error_code ec;
    std::filesystem::path candidate(spec.sourcePath);
    if (!std::filesystem::is_regular_file(candidate, ec) && !sdkRootDir.empty() && candidate.is_relative()) {
        const auto relCandidate = sdkRootDir / candidate;
        if (std::filesystem::is_regular_file(relCandidate, ec))
            candidate = relCandidate;
    }
    if (!std::filesystem::is_regular_file(candidate, ec)) {
        res.issues.push_back({
            ExportValidationIssue::Severity::Error,
            "CUSTOM_NODE_SOURCE_MISSING",
            "Custom C++ node source file not found: '" + spec.sourcePath + "'.",
            0,
        });
        res.valid = false;
        return res;
    }
    res.resolvedSourcePath = std::filesystem::weakly_canonical(candidate, ec);
    if (res.resolvedSourcePath.empty())
        res.resolvedSourcePath = candidate;

    std::ifstream ifs(res.resolvedSourcePath, std::ios::binary);
    if (!ifs.is_open()) {
        res.issues.push_back({
            ExportValidationIssue::Severity::Error,
            "CUSTOM_NODE_SOURCE_MISSING",
            "Unable to open custom C++ node source file: '" + res.resolvedSourcePath.string() + "'.",
            0,
        });
        res.valid = false;
        return res;
    }
    const std::string src((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());

    if (spec.abiVersion != 1) {
        res.issues.push_back({
            ExportValidationIssue::Severity::Error,
            "CUSTOM_NODE_ABI_MISMATCH",
            "Unsupported Custom C++ Node SDK abiVersion " + std::to_string(spec.abiVersion) + " (expected 1).",
            0,
        });
    }

    const bool isUiExtension =
        src.find("PLUGIT_REGISTER_CUSTOM_NODE_UI") != std::string::npos
        || src.find("PlugitNodeUiSdk.h") != std::string::npos;

    std::string abiArg;
    if (!isUiExtension && !extractMacroParenArgs(src, "PLUGIT_NODE_SDK_DECLARE_ABI", abiArg)) {
        res.issues.push_back({
            ExportValidationIssue::Severity::Error,
            "CUSTOM_NODE_ABI_MISMATCH",
            "Missing PLUGIT_NODE_SDK_DECLARE_ABI(1) declaration in '" + candidate.filename().string() + "'.",
            0,
        });
    } else if (!abiArg.empty()) {
        const std::string trimmed = trimCopy(abiArg);
        bool abiOk = (trimmed == "PLUGIT_NODE_SDK_API_VERSION");
        if (!abiOk) {
            try {
                size_t consumed = 0;
                const int parsedVer = std::stoi(trimmed, &consumed);
                abiOk = (consumed == trimmed.size() && parsedVer == 1);
            } catch (...) {
                abiOk = false;
            }
        }
        if (!abiOk) {
            res.issues.push_back({
                ExportValidationIssue::Severity::Error,
                "CUSTOM_NODE_ABI_MISMATCH",
                "SDK ABI mismatch in '" + candidate.filename().string() + "': declared '" + trimmed + "', expected 1.",
                0,
            });
        }
    }

    std::string regArgsRaw;
    if (!extractMacroParenArgs(src, "PLUGIT_REGISTER_CUSTOM_NODE", regArgsRaw) && !isUiExtension) {
        res.issues.push_back({
            ExportValidationIssue::Severity::Error,
            "CUSTOM_NODE_ABI_MISMATCH",
            "Missing PLUGIT_REGISTER_CUSTOM_NODE(Class, TypeId, DisplayName, Category) in '" + candidate.filename().string() + "'.",
            0,
        });
    } else if (!regArgsRaw.empty()) {
        const auto args = splitMacroArgs(regArgsRaw);
        if (args.size() >= 2)
            res.detectedTypeId = unquoteToken(args[1]);
        if (args.size() >= 3)
            res.detectedDisplayName = unquoteToken(args[2]);
        if (res.detectedTypeId.empty()) {
            res.issues.push_back({
                ExportValidationIssue::Severity::Error,
                "CUSTOM_NODE_RESERVED_PREFIX",
                "PLUGIT_REGISTER_CUSTOM_NODE in '" + candidate.filename().string() + "' must supply a quoted TypeId string literal.",
                0,
            });
        } else if (!isValidCustomNodeTypeId(res.detectedTypeId)) {
            res.issues.push_back({
                ExportValidationIssue::Severity::Error,
                "CUSTOM_NODE_RESERVED_PREFIX",
                "Custom C++ node typeId '" + res.detectedTypeId
                    + "' is invalid or uses a reserved Plugit prefix (use e.g. 'com.yourname.mynode').",
                0,
            });
        } else if (!spec.typeId.empty() && spec.typeId != res.detectedTypeId) {
            res.issues.push_back({
                ExportValidationIssue::Severity::Error,
                "CUSTOM_NODE_ABI_MISMATCH",
                "Custom C++ node typeId '" + spec.typeId + "' disagrees with macro TypeId '" + res.detectedTypeId + "'.",
                0,
            });
        }
    } else if (isUiExtension) {
        std::string uiArgsRaw;
        if (extractMacroParenArgs(src, "PLUGIT_REGISTER_CUSTOM_NODE_UI", uiArgsRaw)) {
            const auto args = splitMacroArgs(uiArgsRaw);
            if (args.size() >= 2)
                res.detectedTypeId = unquoteToken(args[1]);
        }
    }

    if (containsJuceHeaderInclude(src) && !isUiExtension) {
        res.issues.push_back({
            ExportValidationIssue::Severity::Error,
            "CUSTOM_NODE_ABI_MISMATCH",
            "Custom C++ node '" + candidate.filename().string()
                + "' must be pure C++20 and must not include JUCE headers (<juce_*>).",
            0,
        });
    }

    if (src.find("malloc(") != std::string::npos
        || src.find("std::mutex") != std::string::npos
        || src.find("std::condition_variable") != std::string::npos) {
        res.issues.push_back({
            ExportValidationIssue::Severity::Warning,
            "CUSTOM_NODE_RT_HAZARD",
            "Custom C++ node '" + candidate.filename().string()
                + "' references malloc/mutex; verify it never runs on the real-time audio thread.",
            0,
        });
    }

    for (const auto& iss : res.issues) {
        if (iss.severity == ExportValidationIssue::Severity::Error) {
            res.valid = false;
            break;
        }
    }
    return res;
}

} // namespace plugit::exporter
