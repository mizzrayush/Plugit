#include "plugit/model/PatchDocument.h"
#include "plugit/nodes/DatitVmNode.h"
#include "plugit/nodes/Vst3HostNode.h"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <unordered_set>

namespace plugit::model {

namespace {

const char* signalTypeToStr(core::SignalType t) noexcept
{
    switch (t) {
    case core::SignalType::Audio:         return "Audio";
    case core::SignalType::CV:            return "CV";
    case core::SignalType::Midi:          return "Midi";
    case core::SignalType::Data:          return "Data";
    case core::SignalType::SceneObject:   return "SceneObject";
    case core::SignalType::SceneMaterial: return "SceneMaterial";
    case core::SignalType::SceneSurface:  return "SceneSurface";
    }
    return "Audio";
}

bool strToSignalType(const std::string& s, core::SignalType& out) noexcept
{
    if (s == "Audio")         { out = core::SignalType::Audio; return true; }
    if (s == "CV")            { out = core::SignalType::CV; return true; }
    if (s == "Midi")          { out = core::SignalType::Midi; return true; }
    if (s == "Data")          { out = core::SignalType::Data; return true; }
    if (s == "SceneObject")   { out = core::SignalType::SceneObject; return true; }
    if (s == "SceneMaterial") { out = core::SignalType::SceneMaterial; return true; }
    if (s == "SceneSurface")  { out = core::SignalType::SceneSurface; return true; }
    return false;
}

nlohmann::json bindingToJson(const ParameterBindingModel& b)
{
    return {
        {"targetNodeId", b.targetNodeId},
        {"targetParamName", b.targetParamName},
        {"exposedParamId", b.exposedParamId},
        {"dawSlotIndex", b.dawSlotIndex},
        {"min", b.minValue},
        {"max", b.maxValue},
        {"defaultValue", b.defaultValue},
        {"skew", b.skew},
        {"unit", b.unit},
        {"prefix", b.prefix},
        {"suffix", b.suffix},
        {"step", b.step},
        {"choiceLabels", b.choiceLabels},
        {"polyModulatable", b.polyModulatable},
    };
}

ParameterBindingModel bindingFromJson(const nlohmann::json& jb, uint64_t widgetId, const std::string& label)
{
    ParameterBindingModel b;
    b.widgetId = widgetId;
    b.label = label;
    b.targetNodeId = jb.value("targetNodeId", uint64_t{0});
    b.targetParamName = jb.value("targetParamName", "");
    b.exposedParamId = jb.value("exposedParamId", "");
    b.dawSlotIndex = jb.value("dawSlotIndex", int32_t{-1});
    b.minValue = jb.value("min", 0.0f);
    b.maxValue = jb.value("max", 1.0f);
    b.defaultValue = jb.value("defaultValue", 0.5f);
    b.skew = jb.value("skew", 1.0f);
    b.unit = jb.value("unit", "");
    b.prefix = jb.value("prefix", "");
    b.suffix = jb.value("suffix", "");
    b.step = jb.value("step", 0.0f);
    b.choiceLabels = jb.value("choiceLabels", "");
    b.polyModulatable = jb.value("polyModulatable", false);
    return b;
}

} // namespace

nlohmann::json PatchDocument::toJson() const
{
    std::vector<const NodeModel*> sortedNodes;
    sortedNodes.reserve(nodes_.size());
    for (const auto& n : nodes_) sortedNodes.push_back(&n);
    std::sort(sortedNodes.begin(), sortedNodes.end(), [](const auto* a, const auto* b) { return a->id < b->id; });

    nlohmann::json jNodes = nlohmann::json::array();
    for (const auto* n : sortedNodes) {
        nlohmann::json jParams = nlohmann::json::object();
        std::vector<std::pair<std::string, float>> sortedParams(n->params.begin(), n->params.end());
        std::sort(sortedParams.begin(), sortedParams.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        for (const auto& [k, v] : sortedParams)
            jParams[k] = v;

        nlohmann::json nodeState = n->state;
        if (n->processor && !n->processor->getProgramSource().empty()) {
            if (!nodeState.is_object()) nodeState = nlohmann::json::object();
            if (!nodeState.contains("source"))
                nodeState["source"] = std::string(n->processor->getProgramSource());
        }
        if (const auto* vh = dynamic_cast<const nodes::Vst3HostNode*>(n->processor.get())) {
            try {
                if (!nodeState.is_object()) nodeState = nlohmann::json::object();
                nodeState["vst3"] = nlohmann::json::parse(vh->serializeNodeCustomDataJson());
            } catch (...) {
            }
        }

        nlohmann::json jNode = {
            {"id", n->id},
            {"typeId", n->typeId},
            {"label", n->label},
            {"pos", {{"x", n->x}, {"y", n->y}}},
            {"bypassed", n->bypassed},
            {"customAccentColor", n->customAccentColor},
            {"viewMode", static_cast<int>(n->viewMode)},
            {"customHeight", n->customHeight},
            {"hiddenUnconnected", n->hiddenUnconnected},
            {"explicitVisiblePins", n->explicitVisiblePins},
            {"lockedParams", n->lockedParams},
            {"params", jParams},
            {"state", nodeState},
        };
        if (n->subgraph) {
            jNode["subgraph"] = n->subgraph->toJson()["graph"];
        }
        jNodes.push_back(std::move(jNode));
    }

    std::vector<CableModel> sortedCables = cables_;
    std::sort(sortedCables.begin(), sortedCables.end(), [](const auto& a, const auto& b) { return a.id < b.id; });
    nlohmann::json jCables = nlohmann::json::array();
    for (const auto& c : sortedCables) {
        nlohmann::json jJoints = nlohmann::json::array();
        for (const auto& jnt : c.joints) {
            jJoints.push_back({{"id", jnt.id}, {"x", jnt.x}, {"y", jnt.y}, {"isBranchRing", jnt.isBranchRing}});
        }
        jCables.push_back({
            {"id", c.id},
            {"signalType", signalTypeToStr(c.signalType)},
            {"srcNodeId", c.srcNodeId},
            {"srcPort", c.srcPort},
            {"dstNodeId", c.dstNodeId},
            {"dstPort", c.dstPort},
            {"joints", jJoints},
        });
    }

    nlohmann::json jTies = nlohmann::json::array();
    for (const auto& t : cableTies_) {
        jTies.push_back({
            {"id", t.id},
            {"vertical", t.vertical},
            {"x", t.x},
            {"y", t.y},
            {"cableIds", t.cableIds},
        });
    }

    nlohmann::json jWidgets = nlohmann::json::array();
    for (const auto& w : scene_.widgets) {
        nlohmann::json jw = {
            {"id", w.id},
            {"kind", widgetKindToStr(w.kind)},
            {"label", w.label},
            {"tooltip", w.tooltip},
            {"bounds", {{"x", w.x}, {"y", w.y}, {"w", w.w}, {"h", w.h}}},
            {"layer", {{"visible", w.visible}, {"locked", w.locked}, {"parentGroupId", w.parentGroupId}}},
            {"knobMod", {
                {"modulationDisplay", w.modulationDisplay},
                {"relativeDepth", w.knobRelativeDepth},
                {"rangeWhileMoving", w.knobRangeWhileMoving},
                {"modAmount", w.knobModAmount},
            }},
            {"jack", {
                {"signalType", w.jackSignalType},
                {"isOutput", w.jackOutput},
                {"multipleCables", w.jackMultipleCables},
                {"normalledCv", w.jackNormalledCv},
                {"stereoPairGroup", w.stereoPairGroup},
                {"stereoChannel", w.stereoChannel},
                {"cableAlpha", w.jackCableAlpha},
                {"connAlpha", w.jackConnAlpha},
            }},
            {"style", {
                {"accentColor", w.accentColor},
                {"bgColor", w.bgColor},
                {"textColor", w.textColor},
                {"fontSize", w.fontSize},
                {"cornerRadius", w.cornerRadius},
                {"shadowBlur", w.shadowBlur},
                {"gridDiv", w.gridDiv},
                {"snapGrid", w.snapGrid},
                {"tabGroupIndex", w.tabGroupIndex},
                {"tabPageIndex", w.tabPageIndex},
                {"tabLabels", w.tabLabels},
                {"tabOrder", w.tabOrder},
                {"widgetStyle", w.widgetStyle},
                {"itemsList", w.itemsList},
                {"shaderPresetId", w.shaderPresetId},
                {"customFragmentShader", w.customFragmentShader},
                {"stepCount", w.stepCount},
                {"ringCount", w.ringCount},
                {"stepperFormat", w.stepperFormat},
                {"pickParamNodeId", w.pickParamNodeId},
                {"pickParamName", w.pickParamName},
                {"anchorLeft", w.anchorLeft},
                {"anchorRight", w.anchorRight},
                {"anchorTop", w.anchorTop},
                {"anchorBottom", w.anchorBottom},
                {"bgGradientEndColor", w.bgGradientEndColor},
                {"audioReactiveTarget", w.audioReactiveTarget},
            }},
            {"scopeNodeId", w.scopeNodeId},
            {"appearanceNodeId", w.appearanceNodeId},
            {"parentWidgetId", w.parentWidgetId},
            {"imagePath", w.imagePath},
            {"filmstripFrames", w.filmstripFrames},
            {"filmstripHorizontal", w.filmstripHorizontal},
            {"shape", {
                {"shapeType", w.shapeType}, {"polygonSides", w.polygonSides}, {"strokeWidth", w.strokeWidth},
                {"arcStartDeg", w.arcStartDeg}, {"arcEndDeg", w.arcEndDeg},
                {"shadowOffsetX", w.shadowOffsetX}, {"shadowOffsetY", w.shadowOffsetY}
            }},
            {"binding", bindingToJson(w.binding)},
        };
        if (w.kind == SceneWidgetKind::RackCanvas)
            jw["rackState"] = w.rackState.toJson();
        if (w.kind == SceneWidgetKind::XYPad || w.kind == SceneWidgetKind::ShaderOrb || w.kind == SceneWidgetKind::RangeSlider)
            jw["bindingY"] = bindingToJson(w.bindingY);
        jWidgets.push_back(std::move(jw));
    }

    nlohmann::json jLayers = nlohmann::json::array();
    for (const auto& lg : scene_.layerGroups) {
        jLayers.push_back({
            {"id", lg.id}, {"name", lg.name}, {"parentGroupId", lg.parentGroupId},
            {"visible", lg.visible}, {"locked", lg.locked},
            {"bounds", {{"x", lg.x}, {"y", lg.y}, {"w", lg.w}, {"h", lg.h}}},
        });
    }

    nlohmann::json jPanelWires = nlohmann::json::array();
    for (const auto& pw : scene_.panelWires) {
        jPanelWires.push_back({
            {"id", pw.id}, {"srcWidgetId", pw.srcWidgetId}, {"dstWidgetId", pw.dstWidgetId}, {"signalType", pw.signalType}
        });
    }

    nlohmann::json jStates = nlohmann::json::array();
    for (const auto& st : scene_.states) {
        nlohmann::json wVals = nlohmann::json::object();
        for (const auto& [k, v] : st.widgetValues) wVals[std::to_string(k)] = v;
        nlohmann::json lVis = nlohmann::json::object();
        for (const auto& [k, v] : st.layerVisibility) lVis[std::to_string(k)] = v;
        nlohmann::json sWires = nlohmann::json::array();
        for (const auto& pw : st.panelWires) {
            sWires.push_back({{"id", pw.id}, {"srcWidgetId", pw.srcWidgetId}, {"dstWidgetId", pw.dstWidgetId}, {"signalType", pw.signalType}});
        }
        jStates.push_back({{"name", st.name}, {"widgetValues", wVals}, {"layerVisibility", lVis}, {"panelWires", sWires},
                           {"statePosX", st.statePosX}, {"statePosY", st.statePosY}});
    }

    nlohmann::json jLegacyBindings = nlohmann::json::array();
    for (const auto& b : bindings_) {
        jLegacyBindings.push_back({
            {"id", b.widgetId},
            {"label", b.label},
            {"binding", bindingToJson(b)},
        });
    }

    nlohmann::json jFrames = nlohmann::json::array();
    for (const auto& f : frames_) {
        jFrames.push_back({
            {"id", f.id},
            {"title", f.title},
            {"comment", f.comment},
            {"bounds", {{"x", f.x}, {"y", f.y}, {"w", f.w}, {"h", f.h}}},
            {"accentColor", f.accentColor},
        });
    }

    nlohmann::json jExportCfg = {
        {"pluginName", exportConfig_.pluginName},
        {"companyName", exportConfig_.companyName},
        {"bundleId", exportConfig_.bundleId},
        {"manufacturerCode", exportConfig_.manufacturerCode},
        {"pluginCode", exportConfig_.pluginCode},
        {"version", exportConfig_.version},
        {"isSynth", exportConfig_.isSynth},
        {"needsMidiInput", exportConfig_.needsMidiInput},
        {"needsMidiOutput", exportConfig_.needsMidiOutput},
        {"isMidiEffect", exportConfig_.isMidiEffect},
        {"supportsMidi2", exportConfig_.supportsMidi2},
        {"runtimeAssetPolicy", exportConfig_.runtimeAssetPolicy},
        {"auxOutputBusCount", exportConfig_.auxOutputBusCount},
        {"auxOutputStereoFallback", exportConfig_.auxOutputStereoFallback},
        {"realtimeOversampling", exportConfig_.realtimeOversampling},
        {"offlineOversampling", exportConfig_.offlineOversampling},
        {"exposeHqOversamplingHeader", exportConfig_.exposeHqOversamplingHeader},
        {"enableAra2", exportConfig_.enableAra2},
        {"enableNetworking", exportConfig_.enableNetworking},
        {"araFactoryId", exportConfig_.araFactoryId},
        {"araDocumentArchiveId", exportConfig_.araDocumentArchiveId},
        {"targetPlatform", exportConfig_.targetPlatform},
        {"formats", exportConfig_.exportFormats},
    };
    if (!exportConfig_.installerConfig.isDefault()) {
        const auto& ic = exportConfig_.installerConfig;
        jExportCfg["installerConfig"] = {
            {"generateIss", ic.generateIss},
            {"buildSetupExe", ic.buildSetupExe},
            {"publisherUrl", ic.publisherUrl},
            {"eulaPath", ic.eulaPath},
            {"iconPath", ic.iconPath},
            {"vst3InstallDir", ic.vst3InstallDir},
            {"clapInstallDir", ic.clapInstallDir},
            {"standaloneInstallDir", ic.standaloneInstallDir},
            {"samplePackPath", ic.samplePackPath},
        };
    }
    if (!exportConfig_.signingConfig.isDefault()) {
        const auto& sc = exportConfig_.signingConfig;
        jExportCfg["signingConfig"] = {
            {"enabled", sc.enabled},
            {"certThumbprint", sc.certThumbprint},
            {"pfxPath", sc.pfxPath},
            {"timestampUrl", sc.timestampUrl},
        };
    }
    if (!exportConfig_.licensingUi.isDefault()) {
        const auto& lc = exportConfig_.licensingUi;
        jExportCfg["licensingUi"] = {
            {"enabled", lc.enabled},
            {"vendorName", lc.vendorName},
            {"purchaseUrl", lc.purchaseUrl},
            {"activationEndpointUrl", lc.activationEndpointUrl},
            {"trialDays", lc.trialDays},
            {"allowOfflineKeyFile", lc.allowOfflineKeyFile},
        };
    }

    auto root = nlohmann::json{
        {"schemaVersion", kCurrentPatchSchemaVersion},
        {"meta", {
            {"patchId", meta_.patchId},
            {"name", meta_.name},
            {"author", meta_.author},
            {"category", meta_.category},
            {"pluginRole", meta_.pluginRole},
            {"tags", meta_.tags},
        }},
        {"exportConfig", std::move(jExportCfg)},
        {"exportFactoryBank", [&]() -> nlohmann::json {
            // Absent for patches that never authored a bank, so older files stay
            // byte-identical. The embedded export patch strips this key again
            // (7.35) - the bank lives in the manifest only.
            if (exportFactoryBank_.empty()
                && exportFactoryBank_.defaultPresetIndex() == kDefaultPresetIndexHostWins)
                return nullptr;
            return nlohmann::json::parse(FactoryPresetBankCodec::serialize(exportFactoryBank_), nullptr, false);
        }()},
        {"graph", {
            {"masterAudioOutNodeId", masterOutNodeId_},
            {"nodes", jNodes},
            {"cables", jCables},
            {"cableTies", jTies},
            {"groupFrames", jFrames},
        }},
        {"scene", {
            {"width", scene_.width},
            {"height", scene_.height},
            {"backgroundColor", scene_.backgroundColor},
            {"accentColor", scene_.accentColor},
            {"panelTitle", scene_.panelTitle},
            {"snapToGrid", scene_.snapToGrid},
            {"gridSize", scene_.gridSize},
            {"panelLocked", scene_.panelLocked},
            {"gridInFront", scene_.gridInFront},
            {"cableAlpha", scene_.cableAlpha},
            {"skin", skinPresetToStr(scene_.skin)},
            {"gpuShaderEnabled", scene_.gpuShaderEnabled},
            {"shaderPresetId", scene_.shaderPresetId},
            {"customFragmentShader", scene_.customFragmentShader},
            {"backgroundImagePath", scene_.backgroundImagePath},
            {"backgroundImageMode", scene_.backgroundImageMode},
            {"tooltipBgColor", scene_.tooltipBgColor},
            {"tooltipTextColor", scene_.tooltipTextColor},
            {"activeStateIndex", scene_.activeStateIndex},
            {"morphLockPositions", scene_.morphLockPositions},
            {"morphPadX", scene_.morphPadX},
            {"morphPadY", scene_.morphPadY},
            {"deviceId", scene_.deviceId},
            {"activeDevicePresetName", scene_.activeDevicePresetName},
            {"activeDevicePresetCategory", scene_.activeDevicePresetCategory},
            {"fontName", scene_.fontName},
            {"customFontName", scene_.customFontName},
            {"customFontDataBase64", scene_.customFontDataBase64},
            {"lookMode", scene_.lookMode},
            {"layoutStyle", scene_.layoutStyle},
            {"showSectionPlates", scene_.showSectionPlates},
            {"borderRadiusPx", scene_.borderRadiusPx},
            {"headerStyle", scene_.headerStyle},
            {"borderOpacity", scene_.borderOpacity},
            {"letterTracking", scene_.letterTracking},
            {"knobStyle", scene_.knobStyle},
            {"sliderStyle", scene_.sliderStyle},
            {"toggleStyle", scene_.toggleStyle},
            {"keyboardStyle", scene_.keyboardStyle},
            {"meterStyle", scene_.meterStyle},
            {"dockPosition", scene_.dockPosition},
            {"dockSizePx", scene_.dockSizePx},
            {"dockColor", scene_.dockColor},
            {"plateColor", scene_.plateColor},
            {"textColor", scene_.textColor},
            {"knobsColor", scene_.knobsColor},
            {"hasWoodCheeks", scene_.hasWoodCheeks},
            {"noSectionBadges", scene_.noSectionBadges},
            {"singleAccentOnly", scene_.singleAccentOnly},
            {"uppercaseLabels", scene_.uppercaseLabels},
            {"cornerScrews", scene_.cornerScrews},
            {"bevelChrome", scene_.bevelChrome},
            {"responsiveLayout", scene_.responsiveLayout},
            {"showPerformUtilityBar", scene_.showPerformUtilityBar},
            {"useWebViewUi", scene_.useWebViewUi},
            {"webUiHtml", scene_.webUiHtml},
            {"webUiCss", scene_.webUiCss},
            {"webUiJs", scene_.webUiJs},
            {"backgroundImageDataBase64", scene_.backgroundImageDataBase64},
            {"shaderUniformBindings", [&]() {
                nlohmann::json ja = nlohmann::json::array();
                for (const auto& u : scene_.shaderUniformBindings) {
                    ja.push_back({
                        {"uniformIndex", u.uniformIndex},
                        {"targetNodeId", u.targetNodeId},
                        {"targetParamName", u.targetParamName},
                        {"minValue", u.minValue},
                        {"maxValue", u.maxValue},
                        {"skew", u.skew},
                    });
                }
                return ja;
            }()},
            {"widgets", jWidgets},
            {"layerGroups", jLayers},
            {"panelWires", jPanelWires},
            {"states", jStates},
            {"legacyBindings", jLegacyBindings},
        }},
        {"assistHistory", [&]() {
            nlohmann::json ja = nlohmann::json::array();
            for (const auto& ah : assistHistory_) {
                ja.push_back({
                    {"turnId", ah.turnId},
                    {"prompt", ah.prompt},
                    {"effort", ah.effort},
                    {"styleName", ah.styleName},
                    {"summary", ah.summary},
                    {"diagnosticsCopy", ah.diagnosticsCopy},
                    {"rmsLevel", ah.rmsLevel},
                    {"nodesAdded", ah.nodesAdded},
                    {"cablesAdded", ah.cablesAdded},
                    {"applied", ah.applied},
                    {"elapsedMs", ah.elapsedMs},
                });
            }
            return ja;
        }()},
        {"uiState", {
            {"modulesFold", modulesDrawerFoldState_},
        }},
    };
    {
        bool anyBookmark = false;
        for (const auto& bm : canvasBookmarks_)
            if (bm.valid) { anyBookmark = true; break; }
        if (anyBookmark) {
            nlohmann::json jBm = nlohmann::json::array();
            for (const auto& bm : canvasBookmarks_) {
                jBm.push_back({
                    {"name", bm.name},
                    {"panX", bm.panX},
                    {"panY", bm.panY},
                    {"zoom", bm.zoom},
                    {"valid", bm.valid},
                });
            }
            root["canvasBookmarks"] = std::move(jBm);
        }
    }
    if (!customCppNodes_.empty()) {
        nlohmann::json jCustom = nlohmann::json::array();
        for (const auto& cn : customCppNodes_) {
            jCustom.push_back({
                {"typeId", cn.typeId},
                {"displayName", cn.displayName},
                {"sourcePath", cn.sourcePath},
                {"abiVersion", cn.abiVersion},
            });
        }
        root["customCppNodes"] = std::move(jCustom);
    }
    if (!araState_.isEmpty())
        root["araState"] = araState_.toJson();
    return root;
}

bool PatchDocument::fromJson(const nlohmann::json& j, const nodes::NodeRegistry& registry, std::string* errOut)
{
    if (!j.is_object()) {
        if (errOut) *errOut = "Root patch JSON must be an object";
        return false;
    }
    uint32_t ver = 0;
    if (j.contains("schemaVersion") && j["schemaVersion"].is_number_unsigned())
        ver = j["schemaVersion"].get<uint32_t>();
    else if (j.contains("schemaVersion") && j["schemaVersion"].is_number_integer() && j["schemaVersion"].get<int64_t>() >= 0)
        ver = static_cast<uint32_t>(j["schemaVersion"].get<int64_t>());
    if (ver != 1 && ver != 2) {
        if (errOut) *errOut = "Unsupported or missing schemaVersion";
        return false;
    }
    if (!j.contains("graph") || !j["graph"].is_object()) {
        if (errOut) *errOut = "Missing graph object";
        return false;
    }

    try {
    std::unordered_map<uint64_t, NodeModel> oldById;
    for (auto& oldNode : nodes_)
        oldById.emplace(oldNode.id, std::move(oldNode));
    nodes_.clear();
    cables_.clear();
    cableTies_.clear();
    frames_.clear();
    bindings_.clear();
    scene_.widgets.clear();
    scene_.layerGroups.clear();
    scene_.panelWires.clear();
    scene_.states.clear();
    assistHistory_.clear();
    modulesDrawerFoldState_.clear();
    customCppNodes_.clear();
    araState_.clear();
    canvasBookmarks_.fill(CanvasBookmark{});
    if (j.contains("canvasBookmarks") && j["canvasBookmarks"].is_array()) {
        const auto& jBm = j["canvasBookmarks"];
        const size_t n = std::min(canvasBookmarks_.size(), jBm.size());
        for (size_t i = 0; i < n; ++i) {
            if (!jBm[i].is_object()) continue;
            CanvasBookmark bm;
            bm.name = jBm[i].value("name", "");
            bm.panX = jBm[i].value("panX", 0.0f);
            bm.panY = jBm[i].value("panY", 0.0f);
            bm.zoom = std::clamp(jBm[i].value("zoom", 0.85f), 0.2f, 3.0f);
            bm.valid = jBm[i].value("valid", false);
            canvasBookmarks_[i] = std::move(bm);
        }
    }
    if (j.contains("araState") && j["araState"].is_object())
        araState_.fromJson(j["araState"]);

    if (j.contains("meta") && j["meta"].is_object()) {
        const auto& m = j["meta"];
        meta_.patchId = m.value("patchId", "");
        meta_.name = m.value("name", "Untitled Patch");
        meta_.author = m.value("author", "User");
        meta_.category = m.value("category", "Init");
        meta_.pluginRole = m.value("pluginRole", "instrument");
        meta_.tags.clear();
        if (m.contains("tags") && m["tags"].is_array()) {
            for (const auto& t : m["tags"]) {
                if (t.is_string()) meta_.tags.push_back(t.get<std::string>());
            }
        }
    }

    if (j.contains("exportConfig") && j["exportConfig"].is_object()) {
        const auto& e = j["exportConfig"];
        exportConfig_.pluginName = e.value("pluginName", "PlugitPatch");
        exportConfig_.companyName = e.value("companyName", "Plugit");
        exportConfig_.bundleId = e.value("bundleId", "com.plugit.patch");
        exportConfig_.manufacturerCode = e.value("manufacturerCode", "Plgt");
        exportConfig_.pluginCode = e.value("pluginCode", "PlgP");
        exportConfig_.version = e.value("version", "1.0.0");
        exportConfig_.isSynth = e.value("isSynth", true);
        exportConfig_.needsMidiInput = e.value("needsMidiInput", true);
        exportConfig_.needsMidiOutput = e.value("needsMidiOutput", false);
        exportConfig_.isMidiEffect = e.value("isMidiEffect", false);
        exportConfig_.supportsMidi2 = e.value("supportsMidi2", false);
        exportConfig_.runtimeAssetPolicy = e.value("runtimeAssetPolicy", std::string("embed"));
        if (exportConfig_.runtimeAssetPolicy != "user_supplied")
            exportConfig_.runtimeAssetPolicy = "embed";
        exportConfig_.auxOutputBusCount = std::clamp(e.value("auxOutputBusCount", 0), 0, 15);
        exportConfig_.auxOutputStereoFallback = e.value("auxOutputStereoFallback", true);
        auto clampOs = [](int v) -> int {
            if (v >= 8) return 8;
            if (v >= 4) return 4;
            if (v >= 2) return 2;
            return 1;
        };
        exportConfig_.realtimeOversampling = clampOs(e.value("realtimeOversampling", 1));
        exportConfig_.offlineOversampling = clampOs(e.value("offlineOversampling", 1));
        exportConfig_.exposeHqOversamplingHeader = e.value("exposeHqOversamplingHeader", false);
        exportConfig_.enableAra2 = e.value("enableAra2", false);
        exportConfig_.enableNetworking = e.value("enableNetworking", false);
        exportConfig_.araFactoryId = e.value("araFactoryId", std::string{});
        exportConfig_.araDocumentArchiveId = e.value("araDocumentArchiveId", std::string{});
        exportConfig_.targetPlatform = e.value("targetPlatform", std::string("windows"));
        if (exportConfig_.targetPlatform != "linux"
            && exportConfig_.targetPlatform != "macos-source"
            && exportConfig_.targetPlatform != "macos_source"
            && exportConfig_.targetPlatform != "macos") {
            exportConfig_.targetPlatform = "windows";
        } else if (exportConfig_.targetPlatform == "macos_source" || exportConfig_.targetPlatform == "macos") {
            exportConfig_.targetPlatform = "macos-source";
        }
        exportConfig_.exportFormats.clear();
        if (e.contains("formats") && e["formats"].is_array()) {
            for (const auto& f : e["formats"])
                if (f.is_string())
                    exportConfig_.exportFormats.push_back(f.get<std::string>());
        }
        if (exportConfig_.exportFormats.empty())
            exportConfig_.exportFormats = {"Standalone", "VST3", "CLAP"};

        exportConfig_.installerConfig = WindowsInstallerConfig{};
        if (e.contains("installerConfig") && e["installerConfig"].is_object()) {
            const auto& ic = e["installerConfig"];
            exportConfig_.installerConfig.generateIss = ic.value("generateIss", false);
            exportConfig_.installerConfig.buildSetupExe = ic.value("buildSetupExe", false);
            exportConfig_.installerConfig.publisherUrl = ic.value("publisherUrl", std::string{});
            exportConfig_.installerConfig.eulaPath = ic.value("eulaPath", std::string{});
            exportConfig_.installerConfig.iconPath = ic.value("iconPath", std::string{});
            exportConfig_.installerConfig.vst3InstallDir = ic.value("vst3InstallDir", std::string("{commoncf64}\\VST3"));
            exportConfig_.installerConfig.clapInstallDir = ic.value("clapInstallDir", std::string("{commoncf64}\\CLAP"));
            exportConfig_.installerConfig.standaloneInstallDir = ic.value("standaloneInstallDir", std::string("{autopf64}\\Plugit"));
            exportConfig_.installerConfig.samplePackPath = ic.value("samplePackPath", std::string{});
        }

        exportConfig_.signingConfig = CodeSigningConfig{};
        if (e.contains("signingConfig") && e["signingConfig"].is_object()) {
            const auto& sc = e["signingConfig"];
            exportConfig_.signingConfig.enabled = sc.value("enabled", false);
            exportConfig_.signingConfig.certThumbprint = sc.value("certThumbprint", std::string{});
            exportConfig_.signingConfig.pfxPath = sc.value("pfxPath", std::string{});
            exportConfig_.signingConfig.timestampUrl = sc.value("timestampUrl", std::string("http://timestamp.digicert.com"));
        }

        exportConfig_.licensingUi = LicensingUiConfig{};
        if (e.contains("licensingUi") && e["licensingUi"].is_object()) {
            const auto& lc = e["licensingUi"];
            exportConfig_.licensingUi.enabled = lc.value("enabled", false);
            exportConfig_.licensingUi.vendorName = lc.value("vendorName", std::string{});
            exportConfig_.licensingUi.purchaseUrl = lc.value("purchaseUrl", std::string{});
            exportConfig_.licensingUi.activationEndpointUrl = lc.value("activationEndpointUrl", std::string{});
            exportConfig_.licensingUi.trialDays = std::clamp(lc.value("trialDays", 14), 0, 365);
            exportConfig_.licensingUi.allowOfflineKeyFile = lc.value("allowOfflineKeyFile", true);
        }
    }

    exportFactoryBank_.clear();
    if (j.contains("exportFactoryBank") && j["exportFactoryBank"].is_object())
    {
        FactoryPresetBank loadedBank;
        std::string bankErr;
        if (FactoryPresetBankCodec::parse(j["exportFactoryBank"].dump(), loadedBank, &bankErr))
            exportFactoryBank_ = std::move(loadedBank);
    }

    if (j.contains("customCppNodes") && j["customCppNodes"].is_array()) {
        for (const auto& jc : j["customCppNodes"]) {
            if (!jc.is_object()) continue;
            CustomCppNodeSpec spec;
            spec.typeId = jc.value("typeId", std::string{});
            spec.displayName = jc.value("displayName", std::string{});
            spec.sourcePath = jc.value("sourcePath", std::string{});
            spec.abiVersion = jc.value("abiVersion", 1);
            if (!spec.sourcePath.empty() || !spec.typeId.empty())
                customCppNodes_.push_back(std::move(spec));
        }
    }

    const auto& g = j["graph"];
    masterOutNodeId_ = g.value("masterAudioOutNodeId", uint64_t{0});
    uint64_t maxId = 0;

    if (g.contains("nodes") && g["nodes"].is_array()) {
        for (const auto& jn : g["nodes"]) {
            NodeModel nm;
            nm.id = jn.value("id", uint64_t{0});
            nm.typeId = jn.value("typeId", "");
            nm.label = jn.value("label", nm.typeId);
            nm.bypassed = jn.value("bypassed", false);
            nm.customAccentColor = jn.value("customAccentColor", uint32_t{0});
            nm.viewMode = static_cast<NodeViewMode>(std::clamp(jn.value("viewMode", 0), 0, 2));
            nm.customHeight = jn.value("customHeight", 0.0f);
            nm.hiddenUnconnected = jn.value("hiddenUnconnected", false);
            if (jn.contains("explicitVisiblePins") && jn["explicitVisiblePins"].is_array()) {
                for (const auto& ep : jn["explicitVisiblePins"])
                    if (ep.is_string()) nm.explicitVisiblePins.push_back(ep.get<std::string>());
            }
            if (jn.contains("lockedParams") && jn["lockedParams"].is_array()) {
                for (const auto& lp : jn["lockedParams"])
                    if (lp.is_string()) nm.lockedParams.push_back(lp.get<std::string>());
            }
            if (jn.contains("pos") && jn["pos"].is_object()) {
                nm.x = jn["pos"].value("x", 0.0f);
                nm.y = jn["pos"].value("y", 0.0f);
            }
            if (jn.contains("params") && jn["params"].is_object()) {
                for (const auto& [k, v] : jn["params"].items())
                    nm.params[k] = v.get<float>();
            }
            if (jn.contains("state"))
                nm.state = jn["state"];
            if (nm.state.is_object()) {
                if (!nm.state.contains("source") && nm.state.contains("code") && nm.state["code"].is_string())
                    nm.state["source"] = nm.state["code"];
            }

            auto oldIt = oldById.find(nm.id);
            if (oldIt != oldById.end() && oldIt->second.typeId == nm.typeId && oldIt->second.processor) {
                nm.processor = std::move(oldIt->second.processor);
                nm.voicePools = std::move(oldIt->second.voicePools);
                nm.subgraph = std::move(oldIt->second.subgraph);
            } else {
                nm.processor = registry.create(nm.typeId);
            }
            if (nm.processor && nm.state.is_object() && nm.state.contains("source") && nm.state["source"].is_string()) {
                nm.processor->setProgramSource(nm.state["source"].get<std::string>());
            }

            if (!nm.processor) {
                if (errOut) *errOut = "Unknown node typeId: " + nm.typeId;
                for (auto& [oid, on] : oldById) retireAllNodeProcessors(on);
                return false;
            }

            if (jn.contains("subgraph") && jn["subgraph"].is_object()) {
                if (!nm.subgraph)
                    nm.subgraph = std::make_unique<PatchDocument>();
                nlohmann::json subWrapper = {
                    {"schemaVersion", 1},
                    {"graph", jn["subgraph"]},
                };
                if (!nm.subgraph->fromJson(subWrapper, registry, errOut)) {
                    for (auto& [oid, on] : oldById) retireAllNodeProcessors(on);
                    return false;
                }
                for (auto& rn : nm.subgraph->takePendingRetiredNodes())
                    pendingRetiredNodes_.push_back(std::move(rn));
                for (auto& rr : nm.subgraph->takePendingRetiredResources())
                    pendingRetiredResources_.push_back(std::move(rr));
            }

            applyParamsToProcessor(nm, *nm.processor);
            if ((nm.typeId == "core.macro_group" || nm.typeId == "mod.module") && nm.subgraph)
                syncMacroGroupPorts(nm);
            if (nm.state.is_object() && nm.state.contains("source") && nm.state["source"].is_string()) {
                std::string progErr;
                nm.processor->setProgramSource(nm.state["source"].get<std::string>(), &progErr);
                if (auto* vm = dynamic_cast<nodes::DatitVmNode*>(nm.processor.get())) {
                    if (nm.state.contains("lastFeedPath") && nm.state["lastFeedPath"].is_string()) {
                        const std::string feedPath = nm.state["lastFeedPath"].get<std::string>();
                        std::error_code ec;
                        if (!feedPath.empty() && std::filesystem::exists(feedPath, ec)) {
                            const int fIdx = std::max(0, nm.state.value("lastFeedIndex", 0));
                            vm->triggerFeedFile(static_cast<uint32_t>(fIdx), feedPath, false);
                        }
                    }
                }
            } else if (nm.state.is_object() && nm.state.contains("sfzText") && nm.state["sfzText"].is_string()
                       && !nm.state["sfzText"].get<std::string>().empty()) {
                std::string sfzErr;
                const auto sfzRaw = nm.state["sfzText"].get<std::string>();
                const auto sfzUri = (sfzRaw.rfind("sfz:", 0) == 0) ? sfzRaw : ("sfz:" + sfzRaw);
                nm.processor->setProgramSource(sfzUri, &sfzErr);
            } else if (nm.state.is_object() && nm.state.contains("assetPath") && nm.state["assetPath"].is_string()) {
                std::string assetErr;
                nm.processor->setProgramSource(nm.state["assetPath"].get<std::string>(), &assetErr);
            }
            if (auto* vh = dynamic_cast<nodes::Vst3HostNode*>(nm.processor.get())) {
                if (nm.state.is_object() && nm.state.contains("vst3")) {
                    vh->applyNodeCustomDataJson(nm.state["vst3"].dump());
                }
                for (const auto& lp : nm.lockedParams) {
                    if (lp.rfind("vst3_p", 0) == 0) {
                        const uint32_t idx = static_cast<uint32_t>(std::strtoul(lp.c_str() + 6, nullptr, 10));
                        vh->setParamPadlocked(idx, true);
                    }
                }
            }
            maxId = std::max(maxId, nm.id);
            nodes_.push_back(std::move(nm));
        }
    }

    for (auto& [oid, on] : oldById)
        retireAllNodeProcessors(on);

    if (g.contains("cables") && g["cables"].is_array()) {
        for (const auto& jc : g["cables"]) {
            CableModel cm;
            cm.id = jc.value("id", uint64_t{0});
            if (!strToSignalType(jc.value("signalType", "Audio"), cm.signalType))
                continue;
            cm.srcNodeId = jc.value("srcNodeId", uint64_t{0});
            cm.srcPort = jc.value("srcPort", uint32_t{0});
            cm.dstNodeId = jc.value("dstNodeId", uint64_t{0});
            cm.dstPort = jc.value("dstPort", uint32_t{0});
            if (jc.contains("joints") && jc["joints"].is_array()) {
                for (const auto& jj : jc["joints"]) {
                    CableJoint cj;
                    cj.id = jj.value("id", uint64_t{0});
                    cj.x = jj.value("x", 0.0f);
                    cj.y = jj.value("y", 0.0f);
                    cj.isBranchRing = jj.value("isBranchRing", false);
                    maxId = std::max(maxId, cj.id);
                    cm.joints.push_back(cj);
                }
            }
            maxId = std::max(maxId, cm.id);
            cables_.push_back(std::move(cm));
        }
    }

    if (g.contains("cableTies") && g["cableTies"].is_array()) {
        for (const auto& jt : g["cableTies"]) {
            CableTieModel ct;
            ct.id = jt.value("id", uint64_t{0});
            ct.vertical = jt.value("vertical", true);
            ct.x = jt.value("x", 0.0f);
            ct.y = jt.value("y", 0.0f);
            if (jt.contains("cableIds") && jt["cableIds"].is_array()) {
                for (const auto& cid : jt["cableIds"])
                    ct.cableIds.push_back(cid.get<uint64_t>());
            }
            maxId = std::max(maxId, ct.id);
            cableTies_.push_back(std::move(ct));
        }
    }

    if (g.contains("groupFrames") && g["groupFrames"].is_array()) {
        for (const auto& jf : g["groupFrames"]) {
            GraphGroupFrame f;
            f.id = jf.value("id", uint64_t{0});
            f.title = jf.value("title", "Section");
            f.comment = jf.value("comment", "");
            if (jf.contains("bounds") && jf["bounds"].is_object()) {
                f.x = jf["bounds"].value("x", 0.0f);
                f.y = jf["bounds"].value("y", 0.0f);
                f.w = jf["bounds"].value("w", 360.0f);
                f.h = jf["bounds"].value("h", 240.0f);
            }
            f.accentColor = jf.value("accentColor", uint32_t{0xff22d3eeu});
            maxId = std::max(maxId, f.id);
            frames_.push_back(std::move(f));
        }
    }

    if (j.contains("scene") && j["scene"].is_object()) {
        const auto& js = j["scene"];
        scene_.width = js.value("width", 920.0f);
        scene_.height = js.value("height", 520.0f);
        scene_.backgroundColor = js.value("backgroundColor", uint32_t{0xff12151cu});
        scene_.accentColor = js.value("accentColor", uint32_t{0xff38bdf8u});
        scene_.panelTitle = js.value("panelTitle", meta_.name);
        scene_.snapToGrid = js.value("snapToGrid", true);
        scene_.gridSize = js.value("gridSize", 16);
        scene_.panelLocked = js.value("panelLocked", false);
        scene_.gridInFront = js.value("gridInFront", false);
        scene_.cableAlpha = js.value("cableAlpha", 0.72f);
        scene_.skin = strToSkinPreset(js.value("skin", "ObsidianCyan"));
        scene_.gpuShaderEnabled = js.value("gpuShaderEnabled", true);
        scene_.shaderPresetId = js.value("shaderPresetId", "obsidian_grid");
        scene_.customFragmentShader = js.value("customFragmentShader", "");
        scene_.backgroundImagePath = js.value("backgroundImagePath", "");
        scene_.backgroundImageMode = js.value("backgroundImageMode", 0);
        scene_.tooltipBgColor = js.value("tooltipBgColor", uint32_t{0xe80a1017u});
        scene_.tooltipTextColor = js.value("tooltipTextColor", uint32_t{0xffffffffu});
        scene_.activeStateIndex = js.value("activeStateIndex", 0);
        scene_.morphLockPositions = js.value("morphLockPositions", false);
        scene_.morphPadX = js.value("morphPadX", 0.5f);
        scene_.morphPadY = js.value("morphPadY", 0.5f);
        scene_.deviceId = js.value("deviceId", "");
        scene_.activeDevicePresetName = js.value("activeDevicePresetName", "Init");
        scene_.activeDevicePresetCategory = js.value("activeDevicePresetCategory", "Default");
        scene_.fontName = js.value("fontName", "Inter");
        scene_.customFontName = js.value("customFontName", "");
        scene_.customFontDataBase64 = js.value("customFontDataBase64", "");
        scene_.lookMode = js.value("lookMode", "Night");
        scene_.layoutStyle = js.value("layoutStyle", "boxed_rack");
        scene_.showSectionPlates = js.value("showSectionPlates", true);
        scene_.borderRadiusPx = js.value("borderRadiusPx", 8.0f);
        scene_.headerStyle = js.value("headerStyle", "studio_full");
        scene_.borderOpacity = js.value("borderOpacity", 0.16f);
        scene_.letterTracking = js.value("letterTracking", 0.0f);
        scene_.knobStyle = js.value("knobStyle", "standard");
        scene_.sliderStyle = js.value("sliderStyle", "standard");
        scene_.toggleStyle = js.value("toggleStyle", "standard");
        scene_.keyboardStyle = js.value("keyboardStyle", "standard");
        scene_.meterStyle = js.value("meterStyle", "bar");
        scene_.dockPosition = js.value("dockPosition", "none");
        scene_.dockSizePx = js.value("dockSizePx", 110.0f);
        scene_.dockColor = js.value("dockColor", uint32_t{0xd80b1016u});
        scene_.plateColor = js.value("plateColor", uint32_t{0xa8121926u});
        scene_.textColor = js.value("textColor", uint32_t{0xfff0f6fcu});
        scene_.knobsColor = js.value("knobsColor", uint32_t{0xff38bdf8u});
        scene_.hasWoodCheeks = js.value("hasWoodCheeks", false);
        scene_.noSectionBadges = js.value("noSectionBadges", false);
        scene_.singleAccentOnly = js.value("singleAccentOnly", false);
        scene_.uppercaseLabels = js.value("uppercaseLabels", false);
        scene_.cornerScrews = js.value("cornerScrews", false);
        scene_.bevelChrome = js.value("bevelChrome", false);
        scene_.responsiveLayout = js.value("responsiveLayout", false);
        scene_.showPerformUtilityBar = js.value("showPerformUtilityBar", false);
        scene_.useWebViewUi = js.value("useWebViewUi", false);
        scene_.webUiHtml = js.value("webUiHtml", "");
        scene_.webUiCss = js.value("webUiCss", "");
        scene_.webUiJs = js.value("webUiJs", "");
        scene_.backgroundImageDataBase64 = js.value("backgroundImageDataBase64", "");
        scene_.shaderUniformBindings.clear();
        if (js.contains("shaderUniformBindings") && js["shaderUniformBindings"].is_array()) {
            for (const auto& ju : js["shaderUniformBindings"]) {
                ShaderUniformBinding u;
                u.uniformIndex = ju.value("uniformIndex", uint32_t{0});
                u.targetNodeId = ju.value("targetNodeId", uint64_t{0});
                u.targetParamName = ju.value("targetParamName", "");
                u.minValue = ju.value("minValue", 0.0f);
                u.maxValue = ju.value("maxValue", 1.0f);
                u.skew = ju.value("skew", 1.0f);
                scene_.shaderUniformBindings.push_back(std::move(u));
            }
        }

        if (js.contains("widgets") && js["widgets"].is_array()) {
            for (const auto& jw : js["widgets"]) {
                if (jw.contains("kind")) {
                    SceneWidgetModel w;
                    w.id = jw.value("id", uint64_t{0});
                    w.kind = strToWidgetKind(jw.value("kind", "RotaryKnob"));
                    w.label = jw.value("label", "Knob");
                    w.tooltip = jw.value("tooltip", "");
                    w.scopeNodeId = jw.value("scopeNodeId", uint64_t{0});
                    w.appearanceNodeId = jw.value("appearanceNodeId", uint64_t{0});
                    if (jw.contains("bounds") && jw["bounds"].is_object()) {
                        w.x = jw["bounds"].value("x", 0.0f);
                        w.y = jw["bounds"].value("y", 0.0f);
                        w.w = jw["bounds"].value("w", 88.0f);
                        w.h = jw["bounds"].value("h", 104.0f);
                    }
                    if (jw.contains("layer") && jw["layer"].is_object()) {
                        w.visible = jw["layer"].value("visible", true);
                        w.locked = jw["layer"].value("locked", false);
                        w.parentGroupId = jw["layer"].value("parentGroupId", uint64_t{0});
                    }
                    if (jw.contains("knobMod") && jw["knobMod"].is_object()) {
                        w.modulationDisplay = jw["knobMod"].value("modulationDisplay", false);
                        w.knobRelativeDepth = jw["knobMod"].value("relativeDepth", false);
                        w.knobRangeWhileMoving = jw["knobMod"].value("rangeWhileMoving", false);
                        w.knobModAmount = jw["knobMod"].value("modAmount", 0.5f);
                    }
                    if (jw.contains("jack") && jw["jack"].is_object()) {
                        w.jackSignalType = jw["jack"].value("signalType", uint8_t{1});
                        w.jackOutput = jw["jack"].value("isOutput", false);
                        w.jackMultipleCables = jw["jack"].value("multipleCables", false);
                        w.jackNormalledCv = jw["jack"].value("normalledCv", true);
                        w.stereoPairGroup = jw["jack"].value("stereoPairGroup", "");
                        w.stereoChannel = jw["jack"].value("stereoChannel", "");
                        w.jackCableAlpha = jw["jack"].value("cableAlpha", 1.0f);
                        w.jackConnAlpha = jw["jack"].value("connAlpha", 1.0f);
                    }
                    if (jw.contains("style") && jw["style"].is_object()) {
                        w.accentColor = jw["style"].value("accentColor", uint32_t{0xff38bdf8u});
                        w.bgColor = jw["style"].value("bgColor", uint32_t{0xff1c222eu});
                        w.textColor = jw["style"].value("textColor", uint32_t{0xfff0f6fcu});
                        w.fontSize = jw["style"].value("fontSize", 13.0f);
                        w.cornerRadius = jw["style"].value("cornerRadius", 8.0f);
                        w.shadowBlur = jw["style"].value("shadowBlur", 0.0f);
                        w.gridDiv = jw["style"].value("gridDiv", 4);
                        w.snapGrid = jw["style"].value("snapGrid", true);
                        w.tabGroupIndex = jw["style"].value("tabGroupIndex", -1);
                        w.tabPageIndex = jw["style"].value("tabPageIndex", 0);
                        w.tabLabels = jw["style"].value("tabLabels", "REVERB|DELAY|TONE");
                        w.tabOrder = jw["style"].value("tabOrder", 0);
                        w.widgetStyle = jw["style"].value("widgetStyle", "");
                        w.itemsList = jw["style"].value("itemsList", "Cmaj9|Am9|Fmaj9|Dm7|G6/9|Em7|C6|Fmaj9");
                        w.shaderPresetId = jw["style"].value("shaderPresetId", "");
                        w.customFragmentShader = jw["style"].value("customFragmentShader", "");
                        w.stepCount = jw["style"].value("stepCount", 16);
                        w.ringCount = jw["style"].value("ringCount", 6);
                        w.stepperFormat = jw["style"].value("stepperFormat", "< {val} >");
                        w.pickParamNodeId = jw["style"].value("pickParamNodeId", uint64_t{0});
                        w.pickParamName = jw["style"].value("pickParamName", "");
                        w.anchorLeft = jw["style"].value("anchorLeft", true);
                        w.anchorRight = jw["style"].value("anchorRight", false);
                        w.anchorTop = jw["style"].value("anchorTop", true);
                        w.anchorBottom = jw["style"].value("anchorBottom", false);
                        w.bgGradientEndColor = jw["style"].value("bgGradientEndColor", uint32_t{0});
                        w.audioReactiveTarget = jw["style"].value("audioReactiveTarget", "");
                    }
                    if (jw.contains("binding") && jw["binding"].is_object())
                        w.binding = bindingFromJson(jw["binding"], w.id, w.label);
                    if (jw.contains("bindingY") && jw["bindingY"].is_object())
                        w.bindingY = bindingFromJson(jw["bindingY"], w.id, w.label);
                    w.parentWidgetId = jw.value("parentWidgetId", uint64_t{0});
                    w.imagePath = jw.value("imagePath", "");
                    w.filmstripFrames = jw.value("filmstripFrames", 32);
                    w.filmstripHorizontal = jw.value("filmstripHorizontal", false);
                    if (jw.contains("shape") && jw["shape"].is_object()) {
                        const auto& jsh = jw["shape"];
                        w.shapeType = jsh.value("shapeType", 0);
                        w.polygonSides = jsh.value("polygonSides", 6);
                        w.strokeWidth = jsh.value("strokeWidth", 1.5f);
                        w.arcStartDeg = jsh.value("arcStartDeg", -135.0f);
                        w.arcEndDeg = jsh.value("arcEndDeg", 135.0f);
                        w.shadowOffsetX = jsh.value("shadowOffsetX", 4.0f);
                        w.shadowOffsetY = jsh.value("shadowOffsetY", 6.0f);
                    }
                    if (jw.contains("rackState") && jw["rackState"].is_object())
                        w.rackState.fromJson(jw["rackState"]);
                    maxId = std::max(maxId, w.id);
                    scene_.widgets.push_back(std::move(w));
                } else if (jw.contains("binding") && jw["binding"].is_object()) {
                    const uint64_t wid = jw.value("id", uint64_t{0});
                    maxId = std::max(maxId, wid);
                    bindings_.push_back(bindingFromJson(jw["binding"], wid, jw.value("label", "")));
                }
            }
        }
        if (js.contains("layerGroups") && js["layerGroups"].is_array()) {
            for (const auto& jlg : js["layerGroups"]) {
                SceneLayerGroup lg;
                lg.id = jlg.value("id", uint64_t{0});
                lg.name = jlg.value("name", "Group");
                lg.parentGroupId = jlg.value("parentGroupId", uint64_t{0});
                lg.visible = jlg.value("visible", true);
                lg.locked = jlg.value("locked", false);
                if (jlg.contains("bounds") && jlg["bounds"].is_object()) {
                    lg.x = jlg["bounds"].value("x", 0.0f);
                    lg.y = jlg["bounds"].value("y", 0.0f);
                    lg.w = jlg["bounds"].value("w", 240.0f);
                    lg.h = jlg["bounds"].value("h", 180.0f);
                }
                maxId = std::max(maxId, lg.id);
                scene_.layerGroups.push_back(std::move(lg));
            }
        }
        if (js.contains("panelWires") && js["panelWires"].is_array()) {
            for (const auto& jpw : js["panelWires"]) {
                PanelJackWire pw;
                pw.id = jpw.value("id", uint64_t{0});
                pw.srcWidgetId = jpw.value("srcWidgetId", uint64_t{0});
                pw.dstWidgetId = jpw.value("dstWidgetId", uint64_t{0});
                pw.signalType = jpw.value("signalType", uint8_t{1});
                maxId = std::max(maxId, pw.id);
                scene_.panelWires.push_back(pw);
            }
        }
        if (js.contains("states") && js["states"].is_array()) {
            for (const auto& jst : js["states"]) {
                StatesSnapshot st;
                st.name = jst.value("name", "State");
                if (jst.contains("widgetValues") && jst["widgetValues"].is_object()) {
                    for (const auto& [k, v] : jst["widgetValues"].items()) {
                        if (!v.is_number()) continue;
                        try { st.widgetValues[std::stoull(k)] = v.get<float>(); } catch (...) {}
                    }
                }
                if (jst.contains("layerVisibility") && jst["layerVisibility"].is_object()) {
                    for (const auto& [k, v] : jst["layerVisibility"].items()) {
                        if (!v.is_boolean()) continue;
                        try { st.layerVisibility[std::stoull(k)] = v.get<bool>(); } catch (...) {}
                    }
                }
                if (jst.contains("panelWires") && jst["panelWires"].is_array()) {
                    for (const auto& jpw : jst["panelWires"])
                        st.panelWires.push_back({jpw.value("id", uint64_t{0}), jpw.value("srcWidgetId", uint64_t{0}), jpw.value("dstWidgetId", uint64_t{0}), jpw.value("signalType", uint8_t{1})});
                }
                st.statePosX = jst.value("statePosX", 0.5f);
                st.statePosY = jst.value("statePosY", 0.5f);
                scene_.states.push_back(std::move(st));
            }
        }
        if (js.contains("legacyBindings") && js["legacyBindings"].is_array()) {
            for (const auto& jb : js["legacyBindings"]) {
                if (!jb.contains("binding") || !jb["binding"].is_object()) continue;
                const uint64_t wid = jb.value("id", uint64_t{0});
                maxId = std::max(maxId, wid);
                bindings_.push_back(bindingFromJson(jb["binding"], wid, jb.value("label", "")));
            }
        }
    }

    if (j.contains("assistHistory") && j["assistHistory"].is_array()) {
        for (const auto& ja : j["assistHistory"]) {
            if (!ja.is_object()) continue;
            AssistHistoryItem item;
            item.turnId = ja.value("turnId", uint64_t{0});
            item.prompt = ja.value("prompt", "");
            item.effort = ja.value("effort", 1);
            item.styleName = ja.value("styleName", "Default Studio");
            item.summary = ja.value("summary", "");
            item.diagnosticsCopy = ja.value("diagnosticsCopy", "");
            item.rmsLevel = ja.value("rmsLevel", 0.0f);
            item.nodesAdded = ja.value("nodesAdded", size_t{0});
            item.cablesAdded = ja.value("cablesAdded", size_t{0});
            item.applied = ja.value("applied", false);
            item.elapsedMs = ja.value("elapsedMs", 0.0);
            assistHistory_.push_back(std::move(item));
        }
    }

    if (j.contains("uiState") && j["uiState"].is_object()) {
        const auto& ui = j["uiState"];
        if (ui.contains("modulesFold") && ui["modulesFold"].is_object()) {
            for (const auto& [fk, fv] : ui["modulesFold"].items()) {
                if (fv.is_boolean()) modulesDrawerFoldState_[fk] = fv.get<bool>();
            }
        }
    }

    nextId_ = maxId + 1;
    markSaved();
    return true;
    } catch (const std::exception& e) {
        if (errOut) *errOut = std::string("Patch JSON parse error: ") + e.what();
        return false;
    } catch (...) {
        if (errOut) *errOut = "Patch JSON parse error";
        return false;
    }
}

nlohmann::json PatchDocument::exportSelectionJson(std::span<const uint64_t> nodeIds) const
{
    std::unordered_set<uint64_t> idSet(nodeIds.begin(), nodeIds.end());
    nlohmann::json jNodes = nlohmann::json::array();
    for (const auto& n : nodes_) {
        if (!idSet.contains(n.id))
            continue;
        nlohmann::json jParams = nlohmann::json::object();
        for (const auto& [k, v] : n.params)
            jParams[k] = v;
        nlohmann::json jn = {
            {"id", n.id},
            {"typeId", n.typeId},
            {"label", n.label},
            {"pos", {{"x", n.x}, {"y", n.y}}},
            {"bypassed", n.bypassed},
            {"params", jParams},
        };
        if (n.subgraph)
            jn["subgraph"] = n.subgraph->toJson()["graph"];
        jNodes.push_back(std::move(jn));
    }

    nlohmann::json jCables = nlohmann::json::array();
    for (const auto& c : cables_) {
        if (idSet.contains(c.srcNodeId) && idSet.contains(c.dstNodeId)) {
            jCables.push_back({
                {"signalType", static_cast<int>(c.signalType)},
                {"srcNodeId", c.srcNodeId},
                {"srcPort", c.srcPort},
                {"dstNodeId", c.dstNodeId},
                {"dstPort", c.dstPort},
            });
        }
    }

    nlohmann::json jFrames = nlohmann::json::array();
    for (const auto& f : frames_) {
        jFrames.push_back({
            {"id", f.id},
            {"title", f.title},
            {"comment", f.comment},
            {"bounds", {{"x", f.x}, {"y", f.y}, {"w", f.w}, {"h", f.h}}},
            {"accentColor", f.accentColor},
        });
    }

    // Preserve Front Panel widgets & Layer Groups bound to copied nodes (Phase 5.10)
    nlohmann::json jBoundWidgets = nlohmann::json::array();
    std::unordered_set<uint64_t> copiedGroupIds;
    for (const auto& w : scene_.widgets) {
        if (idSet.contains(w.binding.targetNodeId) || idSet.contains(w.scopeNodeId) || idSet.contains(w.appearanceNodeId)) {
            if (w.parentGroupId != 0)
                copiedGroupIds.insert(w.parentGroupId);
            jBoundWidgets.push_back({
                {"id", w.id}, {"kind", widgetKindToStr(w.kind)}, {"label", w.label}, {"tooltip", w.tooltip},
                {"x", w.x}, {"y", w.y}, {"w", w.w}, {"h", w.h},
                {"visible", w.visible}, {"locked", w.locked}, {"parentGroupId", w.parentGroupId},
                {"accentColor", w.accentColor}, {"bgColor", w.bgColor}, {"textColor", w.textColor},
                {"cornerRadius", w.cornerRadius}, {"fontSize", w.fontSize},
                {"scopeNodeId", w.scopeNodeId}, {"appearanceNodeId", w.appearanceNodeId},
                {"binding", bindingToJson(w.binding)},
            });
        }
    }
    nlohmann::json jBoundGroups = nlohmann::json::array();
    for (const auto& lg : scene_.layerGroups) {
        if (copiedGroupIds.contains(lg.id)) {
            jBoundGroups.push_back({{"id", lg.id}, {"name", lg.name}, {"visible", lg.visible}, {"locked", lg.locked}, {"x", lg.x}, {"y", lg.y}, {"w", lg.w}, {"h", lg.h}});
        }
    }

    return nlohmann::json{
        {"plugitClipboard", 1}, {"nodes", jNodes}, {"cables", jCables},
        {"widgets", jBoundWidgets}, {"layerGroups", jBoundGroups}
    };
}

std::vector<uint64_t> PatchDocument::importSelectionJson(
    const nlohmann::json& selection, const nodes::NodeRegistry& registry,
    float offsetX, float offsetY, bool recordUndo)
{
    std::vector<uint64_t> spawnedIds;
    if (!selection.is_object() || selection.value("plugitClipboard", 0) != 1)
        return spawnedIds;
    if (!selection.contains("nodes") || !selection["nodes"].is_array() || selection["nodes"].empty())
        return spawnedIds;

    if (recordUndo)
        pushUndoSnapshot("Paste Selection");

    std::unordered_map<uint64_t, uint64_t> oldToNewId;
    for (const auto& jn : selection["nodes"]) {
        const uint64_t oldId = jn.value("id", uint64_t{0});
        const std::string typeId = jn.value("typeId", "");
        float x = 0.0f, y = 0.0f;
        if (jn.contains("pos") && jn["pos"].is_object()) {
            x = jn["pos"].value("x", 0.0f) + offsetX;
            y = jn["pos"].value("y", 0.0f) + offsetY;
        }
        const uint64_t newId = addNode(registry, typeId, x, y, false);
        if (newId == 0)
            continue;

        if (auto* nm = findNode(newId)) {
            nm->bypassed = jn.value("bypassed", false);
            if (jn.contains("subgraph") && jn["subgraph"].is_object() && nm->subgraph) {
                nlohmann::json subWrapper = {{"schemaVersion", 1}, {"graph", jn["subgraph"]}};
                nm->subgraph->fromJson(subWrapper, registry);
                if (nm->typeId == "core.macro_group" || nm->typeId == "mod.module")
                    syncMacroGroupPorts(*nm);
            }
            if (jn.contains("params") && jn["params"].is_object()) {
                for (const auto& [k, v] : jn["params"].items())
                    setNodeParam(newId, k, v.get<float>(), false);
            }
        }
        oldToNewId[oldId] = newId;
        spawnedIds.push_back(newId);
    }

    if (selection.contains("cables") && selection["cables"].is_array()) {
        for (const auto& jc : selection["cables"]) {
            const auto srcIt = oldToNewId.find(jc.value("srcNodeId", uint64_t{0}));
            const auto dstIt = oldToNewId.find(jc.value("dstNodeId", uint64_t{0}));
            if (srcIt == oldToNewId.end() || dstIt == oldToNewId.end())
                continue;
            const auto sig = static_cast<core::SignalType>(jc.value("signalType", 0));
            addCable(sig, srcIt->second, jc.value("srcPort", uint32_t{0}),
                     dstIt->second, jc.value("dstPort", uint32_t{0}), false);
        }
    }

    // Reconstruct cloned Front Panel Layer Groups & bound Widgets shifted by +offset (+24px default)
    std::unordered_map<uint64_t, uint64_t> oldGroupToNew;
    if (selection.contains("layerGroups") && selection["layerGroups"].is_array()) {
        for (const auto& jg : selection["layerGroups"]) {
            const uint64_t ogId = jg.value("id", uint64_t{0});
            SceneLayerGroup ng;
            ng.id = nextId_++;
            ng.name = jg.value("name", "Group") + " Copy";
            ng.visible = jg.value("visible", true);
            ng.locked = jg.value("locked", false);
            ng.x = jg.value("x", 0.0f) + offsetX;
            ng.y = jg.value("y", 0.0f) + offsetY;
            ng.w = jg.value("w", 120.0f);
            ng.h = jg.value("h", 120.0f);
            scene_.layerGroups.push_back(ng);
            oldGroupToNew[ogId] = ng.id;
        }
    }
    if (selection.contains("widgets") && selection["widgets"].is_array()) {
        for (const auto& jw : selection["widgets"]) {
            SceneWidgetModel nw;
            nw.id = nextId_++;
            nw.kind = strToWidgetKind(jw.value("kind", "RotaryKnob"));
            nw.label = jw.value("label", "Knob");
            nw.tooltip = jw.value("tooltip", "");
            nw.x = jw.value("x", 32.0f) + offsetX;
            nw.y = jw.value("y", 64.0f) + offsetY;
            nw.w = jw.value("w", 88.0f);
            nw.h = jw.value("h", 104.0f);
            nw.visible = jw.value("visible", true);
            nw.locked = jw.value("locked", false);
            const uint64_t oldGid = jw.value("parentGroupId", uint64_t{0});
            nw.parentGroupId = oldGroupToNew.contains(oldGid) ? oldGroupToNew[oldGid] : 0;
            nw.accentColor = jw.value("accentColor", uint32_t{0xff38bdf8u});
            nw.bgColor = jw.value("bgColor", uint32_t{0xff1c222eu});
            nw.textColor = jw.value("textColor", uint32_t{0xfff0f6fcu});
            nw.cornerRadius = jw.value("cornerRadius", 8.0f);
            nw.fontSize = jw.value("fontSize", 13.0f);
            const uint64_t oldScope = jw.value("scopeNodeId", uint64_t{0});
            const uint64_t oldApp = jw.value("appearanceNodeId", uint64_t{0});
            nw.scopeNodeId = oldToNewId.contains(oldScope) ? oldToNewId[oldScope] : 0;
            nw.appearanceNodeId = oldToNewId.contains(oldApp) ? oldToNewId[oldApp] : 0;
            if (jw.contains("binding") && jw["binding"].is_object()) {
                nw.binding = bindingFromJson(jw["binding"], nw.id, nw.label);
                if (oldToNewId.contains(nw.binding.targetNodeId))
                    nw.binding.targetNodeId = oldToNewId[nw.binding.targetNodeId];
            }
            scene_.widgets.push_back(std::move(nw));
        }
    }
    return spawnedIds;
}

bool PatchDocument::saveToFile(const std::string& filePath, std::string* errOut) const
{
    try {
        std::ofstream ofs(filePath, std::ios::binary | std::ios::trunc);
        if (!ofs) {
            if (errOut) *errOut = "Cannot open file for writing: " + filePath;
            return false;
        }
        ofs << toJson().dump(2);
        const bool ok = ofs.good();
        if (ok)
            markSaved();
        return ok;
    } catch (const std::exception& ex) {
        std::string fieldInfo;
        try {
            const auto docJ = toJson();
            auto findBad = [&](auto& self, const nlohmann::json& v, const std::string& path) -> void {
                if (!fieldInfo.empty()) return;
                if (v.is_string()) {
                    try { (void) v.dump(); }
                    catch (...) { fieldInfo = " [field=" + path + "]"; }
                } else if (v.is_object()) {
                    for (auto it = v.begin(); it != v.end(); ++it)
                        self(self, it.value(), path.empty() ? it.key() : (path + "." + it.key()));
                } else if (v.is_array()) {
                    for (size_t i = 0; i < v.size(); ++i)
                        self(self, v[i], path + "[" + std::to_string(i) + "]");
                }
            };
            findBad(findBad, docJ, "");
        } catch (...) {}
        if (errOut) *errOut = std::string(ex.what()) + fieldInfo;
        return false;
    }
}

bool PatchDocument::loadFromFile(const std::string& filePath, const nodes::NodeRegistry& registry, std::string* errOut)
{
    try {
        std::ifstream ifs(filePath, std::ios::binary);
        if (!ifs) {
            if (errOut) *errOut = "Cannot open file: " + filePath;
            return false;
        }
        const nlohmann::json j = nlohmann::json::parse(ifs);
        return fromJson(j, registry, errOut);
    } catch (const std::exception& ex) {
        if (errOut) *errOut = ex.what();
        return false;
    }
}

bool PatchDocument::undo(const nodes::NodeRegistry& registry)
{
    if (undoStack_.empty())
        return false;
    auto entry = std::move(undoStack_.back());
    undoStack_.pop_back();
    redoStack_.push_back(UndoEntry{entry.description, toJson()});
    return fromJson(entry.snapshot, registry);
}

bool PatchDocument::redo(const nodes::NodeRegistry& registry)
{
    if (redoStack_.empty())
        return false;
    auto entry = std::move(redoStack_.back());
    redoStack_.pop_back();
    undoStack_.push_back(UndoEntry{entry.description, toJson()});
    return fromJson(entry.snapshot, registry);
}

std::vector<std::string> PatchDocument::redoDescriptions() const
{
    std::vector<std::string> out;
    out.reserve(redoStack_.size());
    for (auto it = redoStack_.rbegin(); it != redoStack_.rend(); ++it)
        out.push_back(it->description);
    return out;
}

bool PatchDocument::redoTo(size_t redoIndex, const nodes::NodeRegistry& registry)
{
    if (redoIndex >= redoStack_.size())
        return false;
    bool ok = true;
    for (size_t i = 0; i <= redoIndex && !redoStack_.empty(); ++i)
        ok = redo(registry) && ok;
    return ok;
}

} // namespace plugit::model
