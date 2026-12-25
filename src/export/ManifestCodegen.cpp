#include "plugit/export/ManifestCodegen.h"
#include "EmbeddedAudioCodegen.h"
#include "plugit/export/InstallerCodegen.h"
#include "plugit/export/PortableExportGen.h"
#include "plugit/core/datit/DatitCppTranspiler.h"
#include "plugit/nodes/SelectiveNodes.h"
#include <algorithm>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <sstream>

namespace plugit::exporter {

namespace {

std::string escapeCppString(const std::string& in)
{
    std::string out;
    out.reserve(in.size() + 8);
    for (unsigned char c : in) {
        switch (c) {
        case '\\': out += "\\\\"; break;
        case '"':  out += "\\\""; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:   out.push_back(static_cast<char>(c)); break;
        }
    }
    return out;
}

std::string cmakePath(const std::filesystem::path& p)
{
    return p.generic_string();
}

std::string formatDoubleLiteral(double v)
{
    if (!std::isfinite(v))
        return "0.0";
    std::ostringstream os;
    os << std::setprecision(17) << v;
    std::string s = os.str();
    if (s.find('.') == std::string::npos && s.find('e') == std::string::npos && s.find('E') == std::string::npos)
        s += ".0";
    return s;
}

std::string formatFloatLiteral(float v)
{
    if (!std::isfinite(v))
        return "0.0f";
    std::ostringstream os;
    os << std::setprecision(9) << v;
    std::string s = os.str();
    if (s.find('.') == std::string::npos && s.find('e') == std::string::npos && s.find('E') == std::string::npos)
        s += ".0";
    s += "f";
    return s;
}

bool writeTextFile(const std::filesystem::path& path, const std::string& content, std::string& errOut)
{
    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    if (!ofs) {
        errOut = "Failed to write generated file: " + path.string();
        return false;
    }
    ofs << content;
    if (!ofs.good()) {
        errOut = "Write error on generated file: " + path.string();
        return false;
    }
    return true;
}

} // namespace

std::string ManifestCodegen::renderManifestHeader(const ExportValidationReport& report)
{
    bool anyPolyMod = false;
    for (const auto& p : report.exposedParameters) {
        if (p.polyModulatable) {
            anyPolyMod = true;
            break;
        }
    }

    const auto& cfg = report.resolvedConfig;
    std::ostringstream os;
    os << "#pragma once\n"
       << "#include <array>\n"
       << "#include <cstddef>\n"
       << "#include <cstdint>\n"
       << "#include <span>\n\n"
       << "namespace plugit::generated {\n\n"
       << "inline constexpr const char* kPluginName = \"" << escapeCppString(cfg.pluginName) << "\";\n"
       << "inline constexpr const char* kCompanyName = \"" << escapeCppString(cfg.companyName) << "\";\n"
       << "inline constexpr const char* kBundleId = \"" << escapeCppString(cfg.bundleId) << "\";\n"
       << "inline constexpr const char* kManufacturerCode = \"" << escapeCppString(cfg.manufacturerCode) << "\";\n"
       << "inline constexpr const char* kPluginCode = \"" << escapeCppString(cfg.pluginCode) << "\";\n"
       << "inline constexpr const char* kVersion = \"" << escapeCppString(cfg.version) << "\";\n"
       << "inline constexpr bool kIsSynth = " << (cfg.isSynth ? "true" : "false") << ";\n"
       << "inline constexpr bool kNeedsMidiInput = " << (cfg.needsMidiInput ? "true" : "false") << ";\n"
       << "inline constexpr bool kNeedsMidiOutput = " << (cfg.needsMidiOutput ? "true" : "false") << ";\n"
       << "inline constexpr bool kIsMidiEffect = " << (cfg.isMidiEffect ? "true" : "false") << ";\n"
       << "inline constexpr bool kSupportsMidi2 = " << (cfg.supportsMidi2 ? "true" : "false") << ";\n"
       << "inline constexpr const char* kRuntimeAssetPolicy = \"" << escapeCppString(cfg.runtimeAssetPolicy) << "\";\n"
       << "inline constexpr int kAuxOutputBusCount = " << std::clamp(cfg.auxOutputBusCount, 0, 15) << ";\n"
       << "inline constexpr bool kAuxOutputStereoFallback = " << (cfg.auxOutputStereoFallback ? "true" : "false") << ";\n"
       << "inline constexpr int kRealtimeOversampling = " << cfg.realtimeOversampling << ";\n"
       << "inline constexpr int kOfflineOversampling = " << cfg.offlineOversampling << ";\n"
       << "inline constexpr bool kExposeHqOversamplingHeader = " << (cfg.exposeHqOversamplingHeader ? "true" : "false") << ";\n"
       << "inline constexpr bool kEnableNetworking = " << (cfg.enableNetworking ? "true" : "false") << ";\n"
       << "inline constexpr bool kLicensingUiEnabled = " << (cfg.licensingUi.enabled ? "true" : "false") << ";\n"
       << "inline constexpr const char* kLicensingVendorName = \"" << escapeCppString(cfg.licensingUi.vendorName) << "\";\n"
       << "inline constexpr const char* kLicensingPurchaseUrl = \"" << escapeCppString(cfg.licensingUi.purchaseUrl) << "\";\n"
       << "inline constexpr const char* kLicensingActivationUrl = \"" << escapeCppString(cfg.licensingUi.activationEndpointUrl) << "\";\n"
       << "inline constexpr int kLicensingTrialDays = " << std::clamp(cfg.licensingUi.trialDays, 0, 365) << ";\n"
       << "inline constexpr bool kLicensingAllowOfflineKey = " << (cfg.licensingUi.allowOfflineKeyFile ? "true" : "false") << ";\n"
       << "inline constexpr bool kSupportsClapPolyMod = " << (anyPolyMod ? "true" : "false") << ";\n"
       << "inline constexpr bool kEnableAra2 = " << (report.enableAra2 ? "true" : "false") << ";\n"
       << "inline constexpr const char* kAraFactoryId = \"" << escapeCppString(report.araFactoryId) << "\";\n"
       << "inline constexpr const char* kAraDocumentArchiveId = \"" << escapeCppString(report.araDocumentArchiveId) << "\";\n\n"
       << "struct ExposedParamSpec {\n"
       << "    const char* id;\n"
       << "    const char* displayName;\n"
       << "    uint64_t targetNodeId;\n"
       << "    const char* targetParamName;\n"
       << "    float minValue;\n"
       << "    float maxValue;\n"
       << "    float defaultValue;\n"
       << "    float skew;\n"
       << "    const char* unit;\n"
       << "    float step;\n"
       << "    const char* choiceLabels;\n"
       << "    bool polyModulatable;\n"
       << "};\n\n";

    const size_t n = report.exposedParameters.size();
    os << "inline constexpr std::array<ExposedParamSpec, " << n << "> kExposedParameters = {{\n";
    for (const auto& p : report.exposedParameters) {
        os << "    {\"" << escapeCppString(p.exposedParamId) << "\", "
           << "\"" << escapeCppString(p.label) << "\", "
           << p.targetNodeId << "ULL, "
           << "\"" << escapeCppString(p.targetParamName) << "\", "
           << formatFloatLiteral(p.minValue) << ", "
           << formatFloatLiteral(p.maxValue) << ", "
           << formatFloatLiteral(p.defaultValue) << ", "
           << formatFloatLiteral(p.skew) << ", "
           << "\"" << escapeCppString(p.unit) << "\", "
           << formatFloatLiteral(p.step) << ", "
           << "\"" << escapeCppString(p.choiceLabels) << "\", "
           << (p.polyModulatable ? "true" : "false") << "},\n";
    }
    os << "}};\n\n"
       << "inline std::span<const ExposedParamSpec> getExposedParameters() noexcept\n"
       << "{\n"
       << "    return kExposedParameters;\n"
       << "}\n\n";

    // ---- Factory preset bank (7.31 - 7.33, 7.81) -------------------------
    // The exported plugin keeps one fixed graph, so a preset is a list of
    // exposed parameter ids plus normalized values and front-panel widget
    // state (ADR-014). Names and categories are escaped; no absolute path
    // is ever emitted.
    const auto& bank = report.factoryBank;
    os << "struct FactoryPresetParamSpec {\n"
       << "    const char* exposedId;\n"
       << "    double normalizedValue;\n"
       << "};\n\n"
       << "struct FactoryPresetWidgetSpec {\n"
       << "    std::uint64_t widgetId;\n"
       << "    const char* targetParamName;\n"
       << "    double value;\n"
       << "    const char* textValue;\n"
       << "    bool hasTextValue;\n"
       << "};\n\n"
       << "struct FactoryPresetSpecGenerated {\n"
       << "    const char* id;\n"
       << "    const char* name;\n"
       << "    const char* category;\n"
       << "    const char* author;\n"
       << "    const FactoryPresetParamSpec* params;\n"
       << "    std::size_t paramCount;\n"
       << "    const FactoryPresetWidgetSpec* widgets;\n"
       << "    std::size_t widgetCount;\n"
       << "};\n\n";

    for (size_t i = 0; i < bank.size(); ++i) {
        const auto& preset = bank.presets()[i];
        os << "inline constexpr std::array<FactoryPresetParamSpec, " << preset.params.size()
           << "> kFactoryPresetParams_" << i << " = {{\n";
        for (const auto& pv : preset.params) {
            os << "    {\"" << escapeCppString(pv.exposedId) << "\", "
               << formatDoubleLiteral(pv.normalizedValue) << "},\n";
        }
        os << "}};\n\n";

        if (!preset.widgets.empty()) {
            os << "inline constexpr std::array<FactoryPresetWidgetSpec, " << preset.widgets.size()
               << "> kFactoryPresetWidgets_" << i << " = {{\n";
            for (const auto& wv : preset.widgets) {
                os << "    {" << wv.widgetId << "ULL, "
                   << "\"" << escapeCppString(wv.targetParamName) << "\", "
                   << formatDoubleLiteral(wv.value) << ", "
                   << "\"" << escapeCppString(wv.textValue) << "\", "
                   << (wv.hasTextValue ? "true" : "false") << "},\n";
            }
            os << "}};\n\n";
        }
    }

    os << "inline constexpr std::array<FactoryPresetSpecGenerated, " << bank.size()
       << "> kFactoryPresets = {{\n";
    for (size_t i = 0; i < bank.size(); ++i) {
        const auto& preset = bank.presets()[i];
        os << "    {\"" << escapeCppString(preset.id) << "\", "
           << "\"" << escapeCppString(preset.name) << "\", "
           << "\"" << escapeCppString(preset.category) << "\", "
           << "\"" << escapeCppString(preset.author) << "\", "
           << "kFactoryPresetParams_" << i << ".data(), "
           << preset.params.size() << ", ";
        if (preset.widgets.empty())
            os << "nullptr, 0},\n";
        else
            os << "kFactoryPresetWidgets_" << i << ".data(), " << preset.widgets.size() << "},\n";
    }
    os << "}};\n"
       << "inline constexpr std::size_t kFactoryPresetCount = " << bank.size() << ";\n"
       << "inline constexpr int kDefaultFactoryPresetIndex = " << bank.defaultPresetIndex() << ";\n"
       << "inline constexpr bool kFactoryPresetHasBank = " << (bank.empty() ? "false" : "true") << ";\n\n"
       << "} // namespace plugit::generated\n";
    return os.str();
}

std::string ManifestCodegen::renderUsedNodesRegister(const ExportValidationReport& report, bool hasTranspiledDatit)
{
    const bool hasCustomNodes = !report.customCppNodes.empty();
    std::ostringstream os;
    os << "#include \"plugit/nodes/SelectiveNodes.h\"\n";
    if (hasCustomNodes)
        os << "#include \"plugit_sdk/PlugitNodeSdk.h\"\n";
    os << "\nnamespace plugit::generated {\n";
    if (hasTranspiledDatit)
        os << "void registerTranspiledDatitNodes(plugit::nodes::NodeRegistry& registry);\n";
    os << "\nvoid registerUsedPlugitNodes(plugit::nodes::NodeRegistry& registry)\n"
       << "{\n";
    for (const auto& typeId : report.usedNodeTypeIds) {
        const bool isCustom = std::any_of(
            report.customCppNodes.begin(), report.customCppNodes.end(),
            [&](const model::CustomCppNodeSpec& cn) { return cn.typeId == typeId; });
        if (!isCustom)
            os << "    plugit::nodes::" << nodes::typeIdToRegisterSymbol(typeId) << "(registry);\n";
    }
    if (hasTranspiledDatit)
        os << "    registerTranspiledDatitNodes(registry);\n";
    if (hasCustomNodes)
        os << "    plugit::sdk::CustomNodeRegistrar::registerAll(registry);\n";
    os << "}\n\n"
       << "} // namespace plugit::generated\n";
    return os.str();
}

std::string renderEmbeddedPatchDataImpl(const std::string& json,
                                        std::span<const EmbeddedAudioAsset> audioAssets)
{
    std::ostringstream os;
    os << "#include <array>\n"
       << "#include <cstddef>\n"
       << "#include <cstdint>\n"
       << "#include <span>\n"
       << "#include <string_view>\n\n"
       << "namespace plugit::generated {\n\n"
       << "inline constexpr uint8_t kEmbeddedPatchBytes[" << json.size() << "] = {\n";

    os << std::hex << std::setfill('0');
    for (size_t i = 0; i < json.size(); ++i) {
        if (i % 16 == 0)
            os << "    ";
        os << "0x" << std::setw(2) << static_cast<unsigned>(static_cast<unsigned char>(json[i]));
        if (i + 1 < json.size())
            os << ", ";
        if (i % 16 == 15 || i + 1 == json.size())
            os << "\n";
    }
    os << std::dec
       << "};\n\n"
       << "std::string_view getEmbeddedPatchJson() noexcept\n"
       << "{\n"
       << "    return {reinterpret_cast<const char*>(kEmbeddedPatchBytes), sizeof(kEmbeddedPatchBytes)};\n"
       << "}\n"
       << renderEmbeddedAudioAssetsSection(audioAssets)
       << "} // namespace plugit::generated\n";
    return os.str();
}

std::string ManifestCodegen::renderEmbeddedPatchJsonString(const std::string& json)
{
    return renderEmbeddedPatchDataImpl(json, {});
}

std::string ManifestCodegen::renderEmbeddedPatchData(const model::PatchDocument& doc)
{
    return renderEmbeddedPatchJsonString(doc.toJson().dump());
}

std::string ManifestCodegen::renderEntryCpp()
{
    return R"(#include "ExportManifest.h"
#include "plugit/core/dsp/AudioFileDecoder.h"
#include "plugit/nodes/NodeRegistry.h"
#include "plugit/runtime/JuceAudioCodecBridge.h"
#include "plugit/runtime/PlugitExportedProcessor.h"
#include "plugit/runtime/PlugitAraDocumentController.h"
#if defined(PLUGIT_CUSTOM_LICENSING) && PLUGIT_CUSTOM_LICENSING
#include "plugit/runtime/PlugitLicensingHooks.h"
#endif
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <utility>

namespace plugit::generated {
struct EmbeddedAudioAssetSpan {
    const char* uri;
    const std::uint8_t* data;
    std::size_t size;
};
void registerUsedPlugitNodes(plugit::nodes::NodeRegistry& registry);
std::string_view getEmbeddedPatchJson() noexcept;
std::span<const EmbeddedAudioAssetSpan> getEmbeddedAudioAssets() noexcept;
} // namespace plugit::generated

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    plugit::runtime::registerJuceAudioCodecs();
    for (const auto& asset : plugit::generated::getEmbeddedAudioAssets()) {
        plugit::core::dsp::EmbeddedAudioRegistry::registerAsset(
            asset.uri, std::span<const std::uint8_t>(asset.data, asset.size));
    }
    plugit::runtime::ExportedPluginSpec spec;
    spec.pluginName = plugit::generated::kPluginName;
    spec.companyName = plugit::generated::kCompanyName;
    spec.bundleId = plugit::generated::kBundleId;
    spec.version = plugit::generated::kVersion;
#if defined(PLUGIT_CUSTOM_LICENSING) && PLUGIT_CUSTOM_LICENSING
    spec.onLicenseLoadFn = [](const char* pName, const char* cName, const char* bId, const char* ver) noexcept -> bool {
        plugit::runtime::licensing::LicenseContext ctx{
            pName ? pName : "",
            cName ? cName : "",
            bId ? bId : "",
            ver ? ver : "1.0.0"
        };
        plugit::runtime::licensing::LicenseState st{};
        return plugit::runtime::licensing::invokeOnLoad(ctx, st) && st.authorized;
    };
#endif
    spec.isSynth = plugit::generated::kIsSynth;
    spec.acceptsMidi = plugit::generated::kNeedsMidiInput;
    spec.producesMidi = plugit::generated::kNeedsMidiOutput;
    spec.isMidiEffect = plugit::generated::kIsMidiEffect;
    spec.auxOutputBusCount = plugit::generated::kAuxOutputBusCount;
    spec.auxOutputStereoFallback = plugit::generated::kAuxOutputStereoFallback;
    spec.supportsMidi2 = plugit::generated::kSupportsMidi2;
    spec.runtimeAssetPolicy = plugit::generated::kRuntimeAssetPolicy;
    spec.realtimeOversampling = plugit::generated::kRealtimeOversampling;
    spec.offlineOversampling = plugit::generated::kOfflineOversampling;
    spec.exposeHqOversamplingHeader = plugit::generated::kExposeHqOversamplingHeader;
    spec.enableNetworking = plugit::generated::kEnableNetworking;
    spec.licensingUi.enabled = plugit::generated::kLicensingUiEnabled;
    spec.licensingUi.vendorName = plugit::generated::kLicensingVendorName;
    spec.licensingUi.purchaseUrl = plugit::generated::kLicensingPurchaseUrl;
    spec.licensingUi.activationEndpointUrl = plugit::generated::kLicensingActivationUrl;
    spec.licensingUi.trialDays = plugit::generated::kLicensingTrialDays;
    spec.licensingUi.allowOfflineKeyFile = plugit::generated::kLicensingAllowOfflineKey;
    spec.patchJson = plugit::generated::getEmbeddedPatchJson();
    spec.registerNodesFn = &plugit::generated::registerUsedPlugitNodes;
    for (const auto& p : plugit::generated::getExposedParameters()) {
        spec.parameters.push_back(plugit::runtime::ExportedParamDesc{
            p.id, p.displayName, p.targetNodeId, p.targetParamName,
            p.minValue, p.maxValue, p.defaultValue, p.skew, p.unit, p.step, p.choiceLabels, p.polyModulatable,
        });
    }
    for (const auto& preset : plugit::generated::kFactoryPresets) {
        plugit::runtime::ExportedPresetDesc desc;
        desc.id = preset.id;
        desc.name = preset.name;
        desc.category = preset.category;
        desc.author = preset.author;
        desc.values.reserve(preset.paramCount);
        for (std::size_t i = 0; i < preset.paramCount; ++i)
            desc.values.push_back({preset.params[i].exposedId, preset.params[i].normalizedValue});
        desc.widgets.reserve(preset.widgetCount);
        for (std::size_t i = 0; i < preset.widgetCount; ++i) {
            const auto& w = preset.widgets[i];
            desc.widgets.push_back({w.widgetId, w.targetParamName, w.value, w.textValue, w.hasTextValue});
        }
        spec.presets.push_back(std::move(desc));
    }
    spec.defaultPresetIndex = plugit::generated::kDefaultFactoryPresetIndex;
#if defined(JucePlugin_Enable_ARA) && JucePlugin_Enable_ARA
    return new plugit::runtime::PlugitAraExportedProcessor(std::move(spec));
#else
    return new plugit::runtime::PlugitExportedProcessor(std::move(spec));
#endif
}

#if defined(JucePlugin_Enable_ARA) && JucePlugin_Enable_ARA
const ARA::ARAFactory* JUCE_CALLTYPE createARAFactory()
{
    return juce::ARADocumentControllerSpecialisation::createARAFactory<plugit::runtime::PlugitAraDocumentController>();
}
#endif
)";
}

std::string ManifestCodegen::renderCMakeLists(const ExportValidationReport& report, const ExportRequest& request, bool hasTranspiledDatit)
{
    if (request.targetPlatform != ExportTargetPlatform::Windows)
        return PortableExportGen::renderPortableCMakeLists(report, request, hasTranspiledDatit);

    const auto& cfg = report.resolvedConfig;
    const auto& slug = report.pluginSlug;

    // ADR-013: only these three formats are emitted on Windows. AU, AAX, AUv3 and
    // VST2 never reach the generated CMakeLists.txt.
    bool wantStandalone = false, wantVst3 = false, wantClap = false;
    for (const auto fmt : request.formats) {
        switch (fmt) {
        case ExportFormat::Standalone: wantStandalone = true; break;
        case ExportFormat::VST3:       wantVst3 = true; break;
        case ExportFormat::CLAP:       wantClap = true; break;
        default: break; // Rejected earlier by ExportValidator.
        }
    }

    std::string targetFormats;
    if (wantStandalone) targetFormats += " Standalone";
    if (wantVst3)       targetFormats += " VST3";
    if (wantClap)       targetFormats += " CLAP";
    if (targetFormats.empty()) targetFormats = " Standalone";

    std::string juceFormats;
    if (wantStandalone) juceFormats += " Standalone";
    if (wantVst3)       juceFormats += " VST3";

    auto escapeCmake = [](std::string_view s) {
        std::string out;
        out.reserve(s.size());
        for (char c : s) {
            if (c == '\\' || c == '"' || c == '$') out.push_back('\\');
            if (c == '\r' || c == '\n') out.push_back(' ');
            else out.push_back(c);
        }
        return out;
    };
    auto sanitizeCmakeVersion = [](const std::string& v) -> std::string {
        std::string out;
        for (char c : v) {
            if ((c >= '0' && c <= '9') || c == '.') out.push_back(c);
            else break;
        }
        if (out.empty() || out.front() == '.' || out.back() == '.') return "1.0.0";
        return out;
    };
    const std::string safeVer = sanitizeCmakeVersion(cfg.version);

    std::ostringstream os;
    os << "cmake_minimum_required(VERSION 3.22)\n"
       << "project(" << slug << " VERSION " << safeVer << " LANGUAGES C CXX)\n\n"
       << "set(CMAKE_CXX_STANDARD 20)\n"
       << "set(CMAKE_CXX_STANDARD_REQUIRED ON)\n"
       << "set(CMAKE_CXX_EXTENSIONS OFF)\n\n"
       << "set(PLUGIT_BUILD_STUDIO OFF CACHE BOOL \"\" FORCE)\n"
       << "set(PLUGIT_BUILD_TESTS OFF CACHE BOOL \"\" FORCE)\n\n";

    if (!request.depsCacheDir.empty()) {
        const auto cache = request.depsCacheDir;
        os << "set(FETCHCONTENT_SOURCE_DIR_JUCE \"" << cmakePath(cache / "juce-src") << "\" CACHE PATH \"\" FORCE)\n"
           << "set(FETCHCONTENT_SOURCE_DIR_CLAP_JUCE_EXTENSIONS \"" << cmakePath(cache / "clap_juce_extensions-src") << "\" CACHE PATH \"\" FORCE)\n"
           << "set(FETCHCONTENT_SOURCE_DIR_NLOHMANN_JSON \"" << cmakePath(cache / "nlohmann_json-src") << "\" CACHE PATH \"\" FORCE)\n";
        std::error_code ec;
        if (std::filesystem::exists(cache / "joltphysics-src", ec)) {
            os << "set(FETCHCONTENT_SOURCE_DIR_JOLTPHYSICS \"" << cmakePath(cache / "joltphysics-src") << "\" CACHE PATH \"\" FORCE)\n";
        }
        if (std::filesystem::exists(cache / "quickjs-src", ec)) {
            os << "set(FETCHCONTENT_SOURCE_DIR_QUICKJS \"" << cmakePath(cache / "quickjs-src") << "\" CACHE PATH \"\" FORCE)\n";
        }
        if (std::filesystem::exists(cache / "signalsmith_linear-src", ec)) {
            os << "set(FETCHCONTENT_SOURCE_DIR_SIGNALSMITH_LINEAR \"" << cmakePath(cache / "signalsmith_linear-src") << "\" CACHE PATH \"\" FORCE)\n";
            os << "set(FETCHCONTENT_SOURCE_DIR_SIGNALSMITH-LINEAR \"" << cmakePath(cache / "signalsmith_linear-src") << "\" CACHE PATH \"\" FORCE)\n";
        }
        if (std::filesystem::exists(cache / "signalsmith_stretch-src", ec)) {
            os << "set(FETCHCONTENT_SOURCE_DIR_SIGNALSMITH_STRETCH \"" << cmakePath(cache / "signalsmith_stretch-src") << "\" CACHE PATH \"\" FORCE)\n";
        }
        if (std::filesystem::exists(cache / "rtneural-src", ec)) {
            os << "set(FETCHCONTENT_SOURCE_DIR_RTNEURAL \"" << cmakePath(cache / "rtneural-src") << "\" CACHE PATH \"\" FORCE)\n";
        }
        if (std::filesystem::exists(cache / "ara_sdk-src", ec)) {
            os << "set(FETCHCONTENT_SOURCE_DIR_ARA_SDK \"" << cmakePath(cache / "ara_sdk-src") << "\" CACHE PATH \"\" FORCE)\n";
        }
        if (std::filesystem::exists(cache / "onnxruntime-src", ec)) {
            os << "set(FETCHCONTENT_SOURCE_DIR_ONNXRUNTIME \"" << cmakePath(cache / "onnxruntime-src") << "\" CACHE PATH \"\" FORCE)\n";
        }
        os << "\n";
    }

    const std::string sdkPath = request.sdkRootDir.empty() ? "${PLUGIT_SDK_DIR}" : cmakePath(request.sdkRootDir);
    const char* clapFeatures = cfg.isMidiEffect ? "note-effect utility"
                             : (cfg.isSynth ? "instrument synthesizer" : "audio-effect");

    os << "set(PLUGIT_ENABLE_WEBVIEW2 " << (report.useWebViewUi ? "ON" : "OFF") << " CACHE BOOL \"\" FORCE)\n"
       << "set(PLUGIT_ENABLE_ARA2 " << (report.enableAra2 ? "ON" : "OFF") << " CACHE BOOL \"\" FORCE)\n"
       << "set(PLUGIT_ENABLE_ONNX " << (report.usesOnnxRuntime ? "ON" : "OFF") << " CACHE BOOL \"\" FORCE)\n"
       << "set(PLUGIT_EXPORT_NETWORKING " << (cfg.enableNetworking ? "ON" : "OFF") << " CACHE BOOL \"\" FORCE)\n"
       << "option(PLUGIT_CUSTOM_LICENSING \"Enable custom maker licensing hooks\" " << (cfg.licensingUi.enabled ? "ON" : "OFF") << ")\n"
       << "set(PLUGIT_SDK_DIR \"" << sdkPath << "\" CACHE PATH \"Path to Plugit SDK root\")\n"
       << "add_subdirectory(\"${PLUGIT_SDK_DIR}\" plugit_sdk EXCLUDE_FROM_ALL)\n\n"
       << "set(TARGET_FORMATS" << targetFormats << ")\n"
       << "set(JUCE_FORMATS" << juceFormats << ")\n\n"
       << "juce_add_plugin(" << slug << "\n"
       << "    COMPANY_NAME             \"" << escapeCmake(cfg.companyName) << "\"\n"
       << "    BUNDLE_ID                \"" << escapeCmake(cfg.bundleId) << "\"\n"
       << "    PLUGIN_NAME              \"" << escapeCmake(cfg.pluginName) << "\"\n"
       << "    PRODUCT_NAME             \"" << escapeCmake(cfg.pluginName) << "\"\n"
       << "    PLUGIN_MANUFACTURER_CODE " << cfg.manufacturerCode << "\n"
       << "    PLUGIN_CODE              " << cfg.pluginCode << "\n"
       << "    IS_SYNTH                 " << (cfg.isSynth ? "TRUE" : "FALSE") << "\n"
       << "    NEEDS_MIDI_INPUT         " << (cfg.needsMidiInput ? "TRUE" : "FALSE") << "\n"
       << "    NEEDS_MIDI_OUTPUT        " << ((cfg.needsMidiOutput || cfg.isMidiEffect) ? "TRUE" : "FALSE") << "\n"
       << "    PRODUCES_MIDI_OUT        " << ((cfg.needsMidiOutput || cfg.isMidiEffect) ? "TRUE" : "FALSE") << "\n"
       << "    IS_MIDI_EFFECT           " << (cfg.isMidiEffect ? "TRUE" : "FALSE") << "\n"
       << "    EDITOR_WANTS_KEYBOARD_FOCUS " << ((cfg.isSynth || cfg.isMidiEffect) ? "TRUE" : "FALSE") << "\n"
       << (report.useWebViewUi ? "    NEEDS_WEBVIEW2           TRUE\n" : "");
    if (report.enableAra2) {
        os << "    IS_ARA_EFFECT            TRUE\n"
           << "    ARA_FACTORY_ID           \"" << escapeCppString(report.araFactoryId) << "\"\n"
           << "    ARA_DOCUMENT_ARCHIVE_ID  \"" << escapeCppString(report.araDocumentArchiveId) << "\"\n"
           << "    ARA_ANALYSIS_TYPES       NOTES TEMPO CHORDS\n"
           << "    ARA_TRANSFORMATION_FLAGS TIMESTRETCHING\n";
    }
    os << "    COPY_PLUGIN_AFTER_BUILD  FALSE\n"
       << "    FORMATS                  ${JUCE_FORMATS}\n"
       << ")\n\n";

    if (wantClap) {
        os << "clap_juce_extensions_plugin(\n"
           << "    TARGET        " << slug << "\n"
           << "    CLAP_ID       \"" << cfg.bundleId << "\"\n"
           << "    CLAP_FEATURES " << clapFeatures << "\n"
           << ")\n\n";
    }

    os << "target_sources(" << slug << " PRIVATE\n"
       << "    ExportedPluginEntry.cpp\n"
       << "    UsedNodesRegister.cpp\n"
       << "    EmbeddedPatchData.cpp\n";
    if (hasTranspiledDatit)
        os << "    TranspiledDatitNodes.cpp\n";
    os << ")\n\n";

    if (!report.customCppNodes.empty()) {
        os << "add_library(" << slug << "_custom_nodes OBJECT\n";
        for (size_t ci = 0; ci < report.customCppNodes.size(); ++ci) {
            const auto& cn = report.customCppNodes[ci];
            const auto fname = std::filesystem::path(cn.sourcePath).filename().string();
            if (!fname.empty())
                os << "    custom_nodes/" << std::to_string(ci) << "_" << fname << "\n";
        }
        os << ")\n"
           << "target_include_directories(" << slug << "_custom_nodes PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} \"${PLUGIT_SDK_DIR}/sdk/include\" \"${PLUGIT_SDK_DIR}/src/runtime/include\")\n"
           << "target_link_libraries(" << slug << "_custom_nodes PRIVATE plugit_nodes plugit_core juce::juce_gui_basics)\n"
           << "foreach(_fmt_target " << slug << "_Standalone " << slug << "_VST3 " << slug << "_CLAP)\n"
           << "    if(TARGET ${_fmt_target})\n"
           << "        target_sources(${_fmt_target} PRIVATE $<TARGET_OBJECTS:" << slug << "_custom_nodes>)\n"
           << "    endif()\n"
           << "endforeach()\n\n";
    }

    if (report.usesOnnxRuntime) {
        os << "foreach(_fmt_target " << slug << "_Standalone " << slug << "_VST3 " << slug << "_CLAP)\n"
           << "    if(TARGET ${_fmt_target} AND PLUGIT_HAS_ONNX)\n"
           << "        plugit_copy_onnxruntime(${_fmt_target})\n"
           << "    endif()\n"
           << "endforeach()\n\n";
    }

    os << "target_include_directories(" << slug << " PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}";
    if (!report.customCppNodes.empty())
        os << " \"${PLUGIT_SDK_DIR}/sdk/include\"";
    os << ")\n"
       << "target_compile_definitions(" << slug << " PRIVATE\n"
       << (report.useWebViewUi ? "    PLUGIT_EXPORT_WEBVIEW=1\n" : "    JUCE_WEB_BROWSER=0\n")
       << (cfg.enableNetworking ? "    JUCE_USE_CURL=1\n    PLUGIT_EXPORT_NETWORKING=1\n" : "    JUCE_USE_CURL=0\n")
       << "    JUCE_VST3_CAN_REPLACE_VST2=0\n"
       << "    JUCE_DISPLAY_SPLASH_SCREEN=0\n"
       << ")\n\n"
       << "target_link_libraries(" << slug << " PRIVATE\n"
       << "    plugit_runtime\n"
       << "    juce::juce_recommended_config_flags\n"
       << "    juce::juce_recommended_warning_flags\n"
       << ")\n\n"
       << "if(PLUGIT_CUSTOM_LICENSING)\n"
       << "    target_compile_definitions(" << slug << " PRIVATE PLUGIT_CUSTOM_LICENSING=1" << (cfg.licensingUi.enabled ? " PLUGIT_ENABLE_LICENSING_UI=1" : "") << ")\n"
       << "endif()\n";
    return os.str();
}

std::string ManifestCodegen::renderCiWorkflow(const ExportValidationReport& report)
{
    const auto& slug = report.pluginSlug;
    std::ostringstream os;
    os << "name: Build " << slug << "\n\n"
       << "on:\n  workflow_dispatch:\n  push:\n    branches: [main]\n\n"
       << "jobs:\n"
       << "  build:\n"
       << "    runs-on: windows-latest\n"
       << "    steps:\n"
       << "      - uses: actions/checkout@v4\n"
       << "      - name: Setup MSVC (x64)\n"
       << "        uses: ilammy/msvc-dev-cmd@v1\n"
       << "        with:\n"
       << "          arch: amd64\n"
       << "      - name: Configure (Windows)\n"
       << "        run: cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DPLUGIT_SDK_DIR=\"${{ env.PLUGIT_SDK_DIR }}\"\n"
       << "      - name: Build\n"
       << "        run: cmake --build build --parallel 2\n"
       << "      - name: Upload Artifacts\n"
       << "        uses: actions/upload-artifact@v4\n"
       << "        with:\n"
       << "          name: " << slug << "-windows\n"
       << "          path: build/" << slug << "_artefacts/\n";
    return os.str();
}

GeneratedExportProject ManifestCodegen::generate(
    const model::PatchDocument& doc,
    const ExportValidationReport& report,
    const ExportRequest& request)
{
    GeneratedExportProject out;
    if (!report.valid) {
        out.errorMessage = "Cannot generate project from invalid ExportValidationReport";
        return out;
    }

    std::error_code ec;
    out.stagingDir = request.outputDir / report.pluginSlug / "build_src";

    // 7.34: fail before CMake when the manifest outgrows the cap, and leave no
    // staging directory behind.
    const std::string manifestText = renderManifestHeader(report);
    if (manifestText.size() > kMaxRenderedManifestBytes) {
        std::error_code removeEc;
        std::filesystem::remove_all(out.stagingDir, removeEc);
        out.errorMessage = "Generated ExportManifest.h is " + std::to_string(manifestText.size())
            + " bytes, above the " + std::to_string(kMaxRenderedManifestBytes)
            + "-byte cap. Remove duplicate factory presets or shorten their names.";
        return out;
    }

    std::filesystem::create_directories(out.stagingDir, ec);
    if (ec) {
        out.errorMessage = "Failed to create staging directory: " + ec.message();
        return out;
    }

    nlohmann::json patchedJson = doc.toJson();
    // 7.35: the bank lives in the manifest only. Strip it from the embedded
    // patch JSON so the export carries one copy.
    patchedJson.erase("exportFactoryBank");
    struct TxEntry { std::string cls; std::string typeId; std::string cpp; };
    std::vector<TxEntry> txEntries;

    auto visitGraph = [&](auto& self, nlohmann::json& graphObj) -> void {
        if (!graphObj.is_object() || !graphObj.contains("nodes") || !graphObj["nodes"].is_array())
            return;
        for (auto& jn : graphObj["nodes"]) {
            if (jn.value("typeId", "") == "datit.vm"
                && jn.contains("state") && jn["state"].is_object()
                && jn["state"].contains("source") && jn["state"]["source"].is_string())
            {
                const uint64_t nid = jn.value("id", uint64_t{0});
                const std::string src = jn["state"]["source"].get<std::string>();
                const std::string cls = "DatitTxNode_" + std::to_string(nid);
                const std::string txId = "datit.tx." + std::to_string(nid);
                core::datit::TranspileOptions opts{cls, "plugit::generated", txId, false};
                const auto tx = core::datit::DatitCppTranspiler::transpileSource(src, opts);
                if (tx.success) {
                    txEntries.push_back(TxEntry{cls, txId, tx.cppCode});
                    jn["typeId"] = txId;
                }
            }
            if (jn.contains("subgraph") && jn["subgraph"].is_object())
                self(self, jn["subgraph"]);
        }
    };
    std::vector<EmbeddedAudioAsset> embeddedAudio;
    const bool embedAudio = (report.resolvedConfig.runtimeAssetPolicy != "user_supplied");
    if (patchedJson.contains("graph")) {
        if (!collectEmbeddedAudioAssets(patchedJson["graph"], request.sdkRootDir, embeddedAudio, out.errorMessage, embedAudio))
            return out;
        visitGraph(visitGraph, patchedJson["graph"]);
    }

    const bool hasTranspiled = !txEntries.empty();
    if (hasTranspiled) {
        out.transpiledDatitPath = out.stagingDir / "TranspiledDatitNodes.cpp";
        std::ostringstream txOs;
        txOs << "#include \"plugit/core/NodeProcessor.h\"\n"
             << "#include \"plugit/core/datit/DatitSharedData.h\"\n"
             << "#include \"plugit/core/datit/DatitVmDsp.h\"\n"
             << "#include \"plugit/core/dsp/SpectralStftRunner.h\"\n"
             << "#include \"plugit/nodes/NodeRegistry.h\"\n"
             << "#include <algorithm>\n#include <array>\n#include <atomic>\n#include <cmath>\n#include <cstdint>\n#include <memory>\n#include <tuple>\n\n";
        for (const auto& e : txEntries)
            txOs << e.cpp << "\n";
        txOs << "namespace plugit::generated {\n\n"
             << "void registerTranspiledDatitNodes(plugit::nodes::NodeRegistry& registry)\n{\n";
        for (const auto& e : txEntries) {
            txOs << "    registry.registerType<" << e.cls << ">(\"" << e.cls << "\", \"Datit\");\n";
        }
        txOs << "}\n\n} // namespace plugit::generated\n";
        if (!writeTextFile(out.transpiledDatitPath, txOs.str(), out.errorMessage)) return out;
    }

    if (!report.customCppNodes.empty()) {
        const auto customDir = out.stagingDir / "custom_nodes";
        std::filesystem::create_directories(customDir, ec);
        if (ec) {
            out.errorMessage = "Failed to create custom_nodes staging directory: " + ec.message();
            return out;
        }
        for (size_t ci = 0; ci < report.customCppNodes.size(); ++ci) {
            const auto& cn = report.customCppNodes[ci];
            const std::filesystem::path srcFile(cn.sourcePath);
            if (!std::filesystem::is_regular_file(srcFile, ec)) {
                out.errorMessage = "Custom C++ node source missing during staging: " + cn.sourcePath;
                return out;
            }
            const auto dstFile = customDir / (std::to_string(ci) + "_" + srcFile.filename().string());
            std::filesystem::copy_file(srcFile, dstFile, std::filesystem::copy_options::overwrite_existing, ec);
            if (ec) {
                out.errorMessage = "Failed copying custom C++ node source '" + srcFile.string() + "': " + ec.message();
                return out;
            }
            out.customNodePaths.push_back(dstFile);
        }
    }

    out.manifestHeaderPath = out.stagingDir / "ExportManifest.h";
    out.nodesRegisterPath  = out.stagingDir / "UsedNodesRegister.cpp";
    out.patchDataPath      = out.stagingDir / "EmbeddedPatchData.cpp";
    out.entryCppPath       = out.stagingDir / "ExportedPluginEntry.cpp";
    out.cmakeListsPath     = out.stagingDir / "CMakeLists.txt";

    if (!writeTextFile(out.manifestHeaderPath, manifestText, out.errorMessage)) return out;
    if (!writeTextFile(out.nodesRegisterPath,  renderUsedNodesRegister(report, hasTranspiled), out.errorMessage)) return out;
    if (!writeTextFile(out.patchDataPath,      renderEmbeddedPatchDataImpl(patchedJson.dump(), embeddedAudio), out.errorMessage)) return out;
    if (!writeTextFile(out.entryCppPath,       renderEntryCpp(), out.errorMessage)) return out;
    if (!writeTextFile(out.cmakeListsPath,     renderCMakeLists(report, request, hasTranspiled), out.errorMessage)) return out;

    if (request.generateCiWorkflow) {
        const auto wfDir = out.stagingDir / ".github" / "workflows";
        std::filesystem::create_directories(wfDir, ec);
        if (!ec) {
            out.ciWorkflowPath = wfDir / "build_plugin.yml";
            const std::string wfText = (request.targetPlatform == ExportTargetPlatform::Windows)
                ? renderCiWorkflow(report)
                : PortableExportGen::renderPortableCiWorkflow(report, request.targetPlatform);
            if (!writeTextFile(out.ciWorkflowPath, wfText, out.errorMessage)) return out;
        }
    }

    if (request.targetPlatform != ExportTargetPlatform::Windows) {
        const char* scriptName = (request.targetPlatform == ExportTargetPlatform::MacOsSource)
            ? "build_macos.sh"
            : "build_linux.sh";
        out.buildScriptPath = out.stagingDir / scriptName;
        if (!writeTextFile(out.buildScriptPath, PortableExportGen::renderBuildScript(report, request), out.errorMessage))
            return out;
        std::filesystem::permissions(
            out.buildScriptPath,
            std::filesystem::perms::owner_exec | std::filesystem::perms::group_exec | std::filesystem::perms::others_exec,
            std::filesystem::perm_options::add,
            ec);

        out.portableReadmePath = out.stagingDir / "PORTABLE_BUILD_README.txt";
        if (!writeTextFile(out.portableReadmePath, PortableExportGen::renderPortableReadme(report, request), out.errorMessage))
            return out;
    }

    if (request.targetPlatform == ExportTargetPlatform::Windows
        && (report.resolvedConfig.installerConfig.generateIss || report.resolvedConfig.installerConfig.buildSetupExe)) {
        InstallerRenderInput ir;
        ir.report = report;
        ir.formats = request.formats;
        ir.artefactsDir = out.stagingDir / "build" / (report.pluginSlug + "_artefacts") / request.buildType;
        ir.outputInstallerDir = out.stagingDir / "installer";
        const auto ver = report.resolvedConfig.version.empty() ? std::string("1.0.0") : report.resolvedConfig.version;
        out.issScriptPath = out.stagingDir / (report.pluginSlug + "-" + ver + ".iss");
        if (!InstallerCodegen::writeIssScript(ir, out.issScriptPath, &out.errorMessage))
            return out;
    }

    out.success = true;
    return out;
}

} // namespace plugit::exporter
