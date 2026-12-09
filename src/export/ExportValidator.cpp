#include "plugit/export/ExportValidator.h"
#include "plugit/nodes/Vst3HostNode.h"
#include <algorithm>
#include <cctype>
#include <unordered_set>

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
    std::string slug;
    slug.reserve(pluginName.size());
    for (unsigned char c : pluginName) {
        if (std::isalnum(c))
            slug.push_back(static_cast<char>(c));
        else if ((c == ' ' || c == '-' || c == '_') && !slug.empty() && slug.back() != '_')
            slug.push_back('_');
    }
    while (!slug.empty() && slug.back() == '_')
        slug.pop_back();
    if (slug.empty() || std::isdigit(static_cast<unsigned char>(slug.front())))
        slug = "Plugit_" + slug;
    return slug;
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
    bool hasScript = false;

    auto scanIoNodes = [&](auto& self, const model::PatchDocument& d) -> void {
        for (const auto& n : d.nodes()) {
            if (n.typeId == "core.audio_out") hasAudioOut = true;
            else if (n.typeId == "core.audio_in" || n.typeId == "core.sidechain_in") hasAudioIn = true;
            else if (n.typeId == "core.midi_in" || n.typeId == "core.midi_cc_in") hasMidiIn = true;
            else if (n.typeId == "core.midi_out") hasMidiOut = true;
            else if (n.typeId == "scene.script") hasScript = true;
            if (n.subgraph)
                self(self, *n.subgraph);
        }
    };
    scanIoNodes(scanIoNodes, doc);

    if (hasMidiOut || hasScript)
        report.resolvedConfig.needsMidiOutput = true;
    if (hasMidiIn && hasMidiOut && !hasAudioOut) {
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

    // Collect & validate unique exposed parameters from Scene widgets + legacy bindings
    std::unordered_set<std::string> usedParamIds;
    auto tryAddBinding = [&](model::ParameterBindingModel b) {
        if (b.targetNodeId == 0 || b.targetParamName.empty())
            return;
        const auto* targetNode = doc.findNodeRecursive(b.targetNodeId);
        if (!targetNode || !targetNode->processor) {
            report.issues.push_back({
                ExportValidationIssue::Severity::Warning,
                "ORPHAN_PARAM_BINDING",
                "Parameter binding '" + b.label + "' references missing node.",
                b.targetNodeId,
            });
            return;
        }
        bool foundParam = false;
        float nodeStep = 0.0f;
        for (const auto& pd : targetNode->processor->getParameters()) {
            if (b.targetParamName == pd.id) {
                foundParam = true;
                nodeStep = pd.step;
                break;
            }
        }
        if (!foundParam)
            return;

        if (b.minValue >= b.maxValue)
            b.maxValue = b.minValue + 1.0f;
        if (b.step <= 0.0f && nodeStep > 0.0f)
            b.step = nodeStep;
        b.step = std::max(0.0f, b.step);
        b.defaultValue = std::clamp(b.defaultValue, b.minValue, b.maxValue);
        if (b.label.empty())
            b.label = b.targetParamName;
        if (b.exposedParamId.empty())
            b.exposedParamId = makePluginSlug(b.label);

        if (usedParamIds.contains(b.exposedParamId)) {
            const std::string base = b.exposedParamId;
            int suffix = 2;
            while (usedParamIds.contains(base + "_" + std::to_string(suffix)))
                ++suffix;
            b.exposedParamId = base + "_" + std::to_string(suffix);
            report.issues.push_back({
                ExportValidationIssue::Severity::Warning,
                "DUPLICATE_PARAM_ID",
                "Duplicate exposedParamId '" + base + "' disambiguated to '" + b.exposedParamId + "'.",
                b.targetNodeId,
            });
        }
        usedParamIds.insert(b.exposedParamId);
        report.exposedParameters.push_back(std::move(b));
    };

    bool hasExplicitDawSlots = false;
    for (const auto& w : doc.scene().widgets) {
        if ((w.binding.targetNodeId != 0 && w.binding.dawSlotIndex >= 0)
            || ((w.kind == model::SceneWidgetKind::XYPad || w.kind == model::SceneWidgetKind::ShaderOrb)
                && w.bindingY.targetNodeId != 0 && w.bindingY.dawSlotIndex >= 0)) {
            hasExplicitDawSlots = true;
            break;
        }
    }

    if (hasExplicitDawSlots) {
        struct SlottedBinding {
            int32_t slot = 0;
            size_t order = 0;
            model::ParameterBindingModel binding;
        };
        std::vector<SlottedBinding> slotted;
        size_t ord = 0;
        for (const auto& w : doc.scene().widgets) {
            if (w.binding.targetNodeId != 0 && w.binding.dawSlotIndex >= 0)
                slotted.push_back({w.binding.dawSlotIndex, ord++, w.binding});
            if ((w.kind == model::SceneWidgetKind::XYPad || w.kind == model::SceneWidgetKind::ShaderOrb)
                && w.bindingY.targetNodeId != 0 && w.bindingY.dawSlotIndex >= 0)
                slotted.push_back({w.bindingY.dawSlotIndex, ord++, w.bindingY});
        }
        std::stable_sort(slotted.begin(), slotted.end(), [](const auto& a, const auto& b) {
            return (a.slot != b.slot) ? (a.slot < b.slot) : (a.order < b.order);
        });
        for (const auto& s : slotted)
            tryAddBinding(s.binding);
    } else {
        for (const auto& w : doc.scene().widgets) {
            if (w.binding.targetNodeId != 0)
                tryAddBinding(w.binding);
            if ((w.kind == model::SceneWidgetKind::XYPad || w.kind == model::SceneWidgetKind::ShaderOrb)
                && w.bindingY.targetNodeId != 0)
                tryAddBinding(w.bindingY);
        }
    }
    for (const auto& b : doc.bindings()) {
        if (!hasExplicitDawSlots || b.dawSlotIndex >= 0)
            tryAddBinding(b);
    }

    report.valid = (report.errorCount() == 0);
    return report;
}

} // namespace plugit::exporter
