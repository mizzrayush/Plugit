#include "plugit/export/ExportValidator.h"
#include "plugit/model/ExposedParameterBindings.h"
#include "plugit/nodes/Vst3HostNode.h"
#include <algorithm>
#include <cctype>
#include <set>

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
    std::vector<ExportValidationIssue>& issues,
    bool& outHasThirdPartyVst3)
{
    for (const auto& n : doc.nodes()) {
        outTypeIds.insert(n.typeId);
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
        if (n.subgraph)
            collectRecursiveNodes(*n.subgraph, outTypeIds, issues, outHasThirdPartyVst3);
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
            if (n.typeId == "core.audio_out") hasAudioOut = true;
            else if (n.typeId == "core.audio_out_bus") {
                int bIdx = 2;
                if (const auto it = n.params.find("busIndex"); it != n.params.end())
                    bIdx = std::clamp(static_cast<int>(std::round(it->second)), 1, 16);
                if (bIdx == 1)
                    hasAudioOut = true;
                maxAuxBusNeeded = std::max(maxAuxBusNeeded, bIdx - 1);
            }
            else if (n.typeId == "core.audio_in" || n.typeId == "core.sidechain_in") hasAudioIn = true;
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
    collectRecursiveNodes(doc, report.usedNodeTypeIds, report.issues, hasVst3);
    (void)hasVst3;

    if (request.formats.empty()) {
        report.issues.push_back({
            ExportValidationIssue::Severity::Error,
            "NO_FORMATS",
            "Select at least one export target format (Standalone, VST3, CLAP).",
            0,
        });
    }

    // ADR-013: AAX, AU / AUv3 and VST2 are not built by this Windows-only product.
    for (const auto fmt : request.formats) {
        if (isSupportedExportFormat(fmt))
            continue;
        report.issues.push_back({
            ExportValidationIssue::Severity::Error,
            unsupportedFormatCode(fmt),
            unsupportedFormatMessage(fmt),
            0,
        });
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

    report.valid = (report.errorCount() == 0);
    return report;
}

} // namespace plugit::exporter
