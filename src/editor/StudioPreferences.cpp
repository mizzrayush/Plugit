#include "plugit/editor/StudioPreferences.h"
#include "plugit/editor/StudioTheme.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <chrono>
#include <fstream>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <wincred.h>
#pragma comment(lib, "Advapi32.lib")
#endif

namespace plugit::editor {

namespace {

#ifdef _WIN32
constexpr const wchar_t* kByokCredTarget = L"PlugitStudio/AssistByokApiKey";

void saveByokKeyToCredentialManager(const std::string& key)
{
    if (key.empty()) {
        CredDeleteW(kByokCredTarget, CRED_TYPE_GENERIC, 0);
        return;
    }
    CREDENTIALW cred{};
    cred.Type = CRED_TYPE_GENERIC;
    cred.TargetName = const_cast<LPWSTR>(kByokCredTarget);
    cred.CredentialBlobSize = static_cast<DWORD>(key.size());
    cred.CredentialBlob = reinterpret_cast<LPBYTE>(const_cast<char*>(key.data()));
    cred.Persist = CRED_PERSIST_LOCAL_MACHINE;
    cred.UserName = const_cast<LPWSTR>(L"PlugitStudioBYOK");
    CredWriteW(&cred, 0);
}

std::string loadByokKeyFromCredentialManager()
{
    PCREDENTIALW pCred = nullptr;
    if (!CredReadW(kByokCredTarget, CRED_TYPE_GENERIC, 0, &pCred) || pCred == nullptr)
        return {};
    std::string out;
    if (pCred->CredentialBlob != nullptr && pCred->CredentialBlobSize > 0)
        out.assign(reinterpret_cast<const char*>(pCred->CredentialBlob), pCred->CredentialBlobSize);
    CredFree(pCred);
    return out;
}
#endif

} // namespace

StudioPreferences::StudioPreferences()
{
    resetThemeToFactory();
    load();
    rescanDiskNodePresets();
}

void StudioPreferences::resetThemeToFactory()
{
    themeColors = StudioTheme::factoryDefaults();
    customSwatches = StudioTheme::factoryCustomSwatches();
    textContrast = 1.0f;
}

juce::File StudioPreferences::prefsFile()
{
    return juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
        .getChildFile("Plugit")
        .getChildFile("studio_prefs.json");
}

juce::File StudioPreferences::userPresetsDir()
{
    return libraryRootDir().getChildFile("Projects").getChildFile("User");
}

juce::File StudioPreferences::libraryRootDir()
{
    return juce::File::getSpecialLocation(juce::File::userDocumentsDirectory)
        .getChildFile("Plugit")
        .getChildFile("Library");
}

juce::File StudioPreferences::logsDir()
{
    return juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
        .getChildFile("Plugit")
        .getChildFile("Logs");
}

juce::File StudioPreferences::crashReportsDir()
{
    return juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
        .getChildFile("Plugit")
        .getChildFile("CrashReports");
}

juce::File StudioPreferences::resolvedProjectsDir() const
{
    return customFolderProjects.empty() ? libraryRootDir().getChildFile("Projects") : juce::File(customFolderProjects);
}

juce::File StudioPreferences::resolvedNodePresetsDir() const
{
    return customFolderNodePresets.empty() ? libraryRootDir().getChildFile("Node Presets") : juce::File(customFolderNodePresets);
}

juce::File StudioPreferences::resolvedSubgraphsDir() const
{
    return customFolderSubgraphs.empty() ? libraryRootDir().getChildFile("Subgraphs") : juce::File(customFolderSubgraphs);
}

juce::File StudioPreferences::resolvedModulesDir() const
{
    return customFolderModules.empty() ? libraryRootDir().getChildFile("Modules") : juce::File(customFolderModules);
}

juce::File StudioPreferences::resolvedFontsDir() const
{
    return customFolderFonts.empty() ? libraryRootDir().getChildFile("Fonts") : juce::File(customFolderFonts);
}

void StudioPreferences::resetToDefaults()
{
    skipWelcomeOnStartup = false;
    openInPerformDefault = false;
    startWithTemplate = "init_poly_sub";
    middleC4Convention = false;
    showTooltips = true;
    showCableTooltips = true;
    snapToGrid = true;
    snapNodesToCables = true;
    cablesOnTop = false;
    highlightSelectedCables = false;
    fadedCableOpacity = 0.22f;
    cableTension = 0.0f;
    cableRoutingMode = 0;
    scrollbarsOnCanvas = true;
    gridLinesMode = false;
    gridStep = 24;
    showMinimap = true;
    showGraphStats = true;
    showNodeCpu = false;
    showNodeLatency = false;
    showSplitFrontPanel = true;
    showRightInspector = true;
    showKeyboardBar = false;
    splitPanelHeight = 232;
    explorerWidth = 284;
    inspectorWidth = 308;
    uiScale = 1.0f;
    fontScale = 1.0f;
    highContrastMode = false;
    reducedMotion = false;
    screenReaderAnnouncements = true;
    detachedPanelX = -1;
    detachedPanelY = -1;
    detachedPanelW = 920;
    detachedPanelH = 560;
    detachedPanelInspectorOpen = false;
    keepVersionsOnSave = true;
    readableProjectFiles = false;
    codeEditorPath.clear();
    customFolderProjects.clear();
    customFolderNodePresets.clear();
    customFolderSubgraphs.clear();
    customFolderModules.clear();
    customFolderFonts.clear();
    panWithAltDrag = false;
    mouseWheelZooms = false;
    layersPaletteX = -1;
    layersPaletteY = -1;
    layersPaletteW = 248;
    layersPaletteH = 380;
    layersRowHeight = 26;
    datitDebounceMs = 220;
    defaultSdkDir.clear();
    defaultDepsDir.clear();
    phase7 = Phase7FeatureFlags{};
    customShortcuts.clear();
    resetThemeToFactory();
    save();
}

void StudioPreferences::load()
{
    const auto f = prefsFile();
    if (!f.existsAsFile()) return;
    try {
        std::ifstream is(f.getFullPathName().toStdString());
        nlohmann::json j;
        is >> j;
        if (!j.is_object()) return;

        skipWelcomeOnStartup = j.value("skipWelcomeOnStartup", false);
        openInPerformDefault = j.value("openInPerformDefault", false);
        startWithTemplate = j.value("startWithTemplate", std::string{"init_poly_sub"});
        middleC4Convention = j.value("middleC4Convention", false);
        showTooltips = j.value("showTooltips", true);
        showCableTooltips = j.value("showCableTooltips", true);
        snapToGrid = j.value("snapToGrid", true);
        snapNodesToCables = j.value("snapNodesToCables", true);
        cablesOnTop = j.value("cablesOnTop", false);
        highlightSelectedCables = j.value("highlightSelectedCables", false);
        fadedCableOpacity = std::clamp(j.value("fadedCableOpacity", 0.22f), 0.05f, 1.0f);
        cableTension = std::clamp(j.value("cableTension", 0.0f), 0.0f, 1.0f);
        cableRoutingMode = std::clamp(j.value("cableRoutingMode", 0), 0, 2);
        scrollbarsOnCanvas = j.value("scrollbarsOnCanvas", true);
        gridLinesMode = j.value("gridLinesMode", false);
        gridStep = std::clamp(j.value("gridStep", 24), 8, 64);
        showMinimap = j.value("showMinimap", true);
        showGraphStats = j.value("showGraphStats", true);
        showNodeCpu = j.value("showNodeCpu", false);
        showNodeLatency = j.value("showNodeLatency", false);
        showSplitFrontPanel = j.value("showSplitFrontPanel", true);
        showRightInspector = j.value("showRightInspector", true);
        showKeyboardBar = j.value("showKeyboardBar", false);
        splitPanelHeight = std::clamp(j.value("splitPanelHeight", 232), 110, 440);
        explorerWidth = std::clamp(j.value("explorerWidth", 284), 264, 420);
        inspectorWidth = std::clamp(j.value("inspectorWidth", 308), 288, 440);
        uiScale = std::clamp(j.value("uiScale", 1.0f), 0.90f, 2.0f);
        fontScale = std::clamp(j.value("fontScale", 1.0f), 0.85f, 1.50f);
        highContrastMode = j.value("highContrastMode", false);
        reducedMotion = j.value("reducedMotion", false);
        screenReaderAnnouncements = j.value("screenReaderAnnouncements", true);
        detachedPanelX = j.value("detachedPanelX", -1);
        detachedPanelY = j.value("detachedPanelY", -1);
        detachedPanelW = std::clamp(j.value("detachedPanelW", 920), 420, 3840);
        detachedPanelH = std::clamp(j.value("detachedPanelH", 560), 280, 2160);
        detachedPanelInspectorOpen = j.value("detachedPanelInspectorOpen", false);
        textContrast = std::clamp(j.value("textContrast", 1.0f), 0.2f, 1.0f);
        keepVersionsOnSave = j.value("keepVersionsOnSave", true);
        readableProjectFiles = j.value("readableProjectFiles", false);
        codeEditorPath = j.value("codeEditorPath", std::string{});
        customFolderProjects = j.value("customFolderProjects", std::string{});
        customFolderNodePresets = j.value("customFolderNodePresets", std::string{});
        customFolderSubgraphs = j.value("customFolderSubgraphs", std::string{});
        customFolderModules = j.value("customFolderModules", std::string{});
        customFolderFonts = j.value("customFolderFonts", std::string{});
        panWithAltDrag = j.value("panWithAltDrag", false);
        mouseWheelZooms = j.value("mouseWheelZooms", false);
        layersPaletteX = j.value("layersPaletteX", -1);
        layersPaletteY = j.value("layersPaletteY", -1);
        layersPaletteW = std::clamp(j.value("layersPaletteW", 248), 180, 420);
        layersPaletteH = std::clamp(j.value("layersPaletteH", 380), 200, 760);
        layersRowHeight = std::clamp(j.value("layersRowHeight", 26), 18, 48);
        datitDebounceMs = std::clamp(j.value("datitDebounceMs", 220), 60, 1000);
        defaultSdkDir = j.value("defaultSdkDir", std::string{});
        defaultDepsDir = j.value("defaultDepsDir", std::string{});
        vst3IsolationMode = std::clamp(j.value("vst3IsolationMode", 0), 0, 1);
        vst3AutoRecoverOnCrash = j.value("vst3AutoRecoverOnCrash", true);
        labMode = std::clamp(j.value("labMode", 0), 0, 6);
        labArchitecture = std::clamp(j.value("labArchitecture", 0), 0, 6);
        labVoicing = std::clamp(j.value("labVoicing", 0), 0, 2);
        labVoices = j.value("labVoices", 0);
        labGlide = std::clamp(j.value("labGlide", 0), 0, 2);
        labSource = std::clamp(j.value("labSource", 0), 0, 8);
        labFilterFamily = std::clamp(j.value("labFilterFamily", 0), 0, 8);
        labModSource = std::clamp(j.value("labModSource", 0), 0, 7);
        labLayerMode = std::clamp(j.value("labLayerMode", 0), 0, 4);
        labVelocityMod = j.value("labVelocityMod", true);
        labKeyTrack = j.value("labKeyTrack", true);
        labPerNoteDrift = j.value("labPerNoteDrift", true);
        labAutoPlayClock = j.value("labAutoPlayClock", false);
        labBlendFlavourTags = j.value("labBlendFlavourTags", true);
        labInstrumentComplexity = std::clamp(j.value("labInstrumentComplexity", 52), 1, 100);
        labFxComplexity = std::clamp(j.value("labFxComplexity", 48), 1, 100);
        labCreativity = std::clamp(j.value("labCreativity", 60), 1, 100);
        labPanelTheme = std::clamp(j.value("labPanelTheme", 0), 0, 1);
        labPanelSkin = std::clamp(j.value("labPanelSkin", 0), 0, 5);
        labPanelLayout = std::clamp(j.value("labPanelLayout", 0), 0, 4);
        labUseWebViewSkin = j.value("labUseWebViewSkin", false);
        labWrapFxInSubgraph = j.value("labWrapFxInSubgraph", false);
        labInstrumentFlavourTags.clear();
        if (j.contains("labInstrumentFlavourTags") && j["labInstrumentFlavourTags"].is_array()) {
            for (const auto& t : j["labInstrumentFlavourTags"]) if (t.is_string()) labInstrumentFlavourTags.push_back(t.get<std::string>());
        }
        labFxTags.clear();
        if (j.contains("labFxTags") && j["labFxTags"].is_array()) {
            for (const auto& t : j["labFxTags"]) if (t.is_string()) labFxTags.push_back(t.get<std::string>());
        }
        labExplicitFxStageIds.clear();
        if (j.contains("labExplicitFxStageIds") && j["labExplicitFxStageIds"].is_array()) {
            for (const auto& t : j["labExplicitFxStageIds"]) if (t.is_string()) labExplicitFxStageIds.push_back(t.get<std::string>());
        }
        labSeedHistory.clear();
        if (j.contains("labSeedHistory") && j["labSeedHistory"].is_array()) {
            for (const auto& h : j["labSeedHistory"]) {
                if (!h.is_object()) continue;
                LabSeedHistoryEntry e;
                e.seed = h.value("seed", 0u);
                e.title = h.value("title", std::string{});
                e.mode = std::clamp(h.value("mode", 0), 0, 6);
                e.recipeJson = h.value("recipeJson", std::string{});
                e.isFavorite = h.value("isFavorite", false);
                if (!e.recipeJson.empty())
                    labSeedHistory.push_back(std::move(e));
            }
        }
        userLabPresets.clear();
        if (j.contains("userLabPresets") && j["userLabPresets"].is_array()) {
            for (const auto& p : j["userLabPresets"]) {
                if (!p.is_object()) continue;
                UserLabPreset u;
                u.id = p.value("id", std::string{});
                u.name = p.value("name", std::string{});
                u.category = p.value("category", std::string{"Instrument"});
                u.recipeJson = p.value("recipeJson", std::string{});
                if (!u.id.empty() && !u.name.empty())
                    userLabPresets.push_back(std::move(u));
            }
        }
        assistStyleEnabled = j.value("assistStyleEnabled", false);
        assistStyleFolder = j.value("assistStyleFolder", std::string{});
        assistEffortTier = std::clamp(j.value("assistEffortTier", 1), 0, 2);
        assistByokProvider = j.value("assistByokProvider", std::string{"Offline"});
        assistByokEndpoint = j.value("assistByokEndpoint", std::string{});
        assistByokModel = j.value("assistByokModel", std::string{});
        const std::string legacyPlainKey = j.value("assistByokApiKey", std::string{});
#ifdef _WIN32
        assistByokApiKey = loadByokKeyFromCredentialManager();
        if (assistByokApiKey.empty() && !legacyPlainKey.empty()) {
            assistByokApiKey = legacyPlainKey;
            saveByokKeyToCredentialManager(assistByokApiKey);
        }
#else
        assistByokApiKey = legacyPlainKey;
#endif
        if (j.contains("assistEngineMode") && j["assistEngineMode"].is_string()) {
            assistEngineMode = j.value("assistEngineMode", std::string{"Deterministic"});
        } else if (assistByokProvider == "LocalGguf") {
            assistEngineMode = "Local";
        } else if (!assistByokProvider.empty() && assistByokProvider != "Offline") {
            assistEngineMode = "Cloud";
        } else {
            assistEngineMode = "Deterministic";
        }
        assistEditScope = std::clamp(j.value("assistEditScope", 0), 0, 3);
        assistLocalModelPath = j.value("assistLocalModelPath", std::string{});
        assistLocalLoraDir = j.value("assistLocalLoraDir", std::string{});
        assistLocalUseGrammar = j.value("assistLocalUseGrammar", true);
        assistLocalMultiLoraEnabled = j.value("assistLocalMultiLoraEnabled", true);
        assistLocalGpuMode = j.value("assistLocalGpuMode", std::string{"Auto"});
        assistLocalGpuLayers = std::clamp(j.value("assistLocalGpuLayers", 99), 0, 999);
        assistLocalThreads = std::clamp(j.value("assistLocalThreads", 0), 0, 128);
        assistLocalContextSize = std::clamp(j.value("assistLocalContextSize", 4096), 512, 32768);
        assistLocalMaxTokensOverride = std::clamp(j.value("assistLocalMaxTokensOverride", 0), 0, 12288);
        mcpLiveSyncEnabled = j.value("mcpLiveSyncEnabled", true);
        phase7.factoryPresetBank = j.value("phase7.factoryPresetBank", true);
        phase7.recorder = j.value("phase7.recorder", true);
        phase7.audioPlayer = j.value("phase7.audioPlayer", true);
        phase7.folderList = j.value("phase7.folderList", true);
        phase7.mpeOut = j.value("phase7.mpeOut", true);
        phase7.renderCli = j.value("phase7.renderCli", true);
        phase7.updateCheck = j.value("phase7.updateCheck", false);
        phase7.crashReporter = j.value("phase7.crashReporter", false);
        updateCheckUrl = j.value("updateCheckUrl", std::string{});
        crashDumpDir = j.value("crashDumpDir", std::string{});
        vst3SearchFolders.clear();
        if (j.contains("vst3SearchFolders") && j["vst3SearchFolders"].is_array()) {
            for (const auto& vf : j["vst3SearchFolders"]) {
                if (vf.is_string()) vst3SearchFolders.push_back(vf.get<std::string>());
            }
        }

        if (j.contains("themeColors") && j["themeColors"].is_array()) {
            const size_t n = std::min(themeColors.size(), j["themeColors"].size());
            for (size_t i = 0; i < n; ++i)
                themeColors[i] = j["themeColors"][i].get<uint32_t>();
        }
        if (j.contains("customSwatches") && j["customSwatches"].is_array()) {
            const size_t n = std::min(customSwatches.size(), j["customSwatches"].size());
            for (size_t i = 0; i < n; ++i)
                customSwatches[i] = j["customSwatches"][i].get<uint32_t>();
        }
        if (j.contains("customShortcuts") && j["customShortcuts"].is_object()) {
            customShortcuts.clear();
            for (const auto& [k, v] : j["customShortcuts"].items())
                if (v.is_string()) customShortcuts[k] = v.get<std::string>();
        }

        recentPatches.clear();
        if (j.contains("recentPatches") && j["recentPatches"].is_array()) {
            for (const auto& r : j["recentPatches"]) {
                RecentPatchItem item;
                item.isFactory = r.value("isFactory", false);
                item.idOrPath = r.value("idOrPath", std::string{});
                item.name = r.value("name", std::string{});
                item.category = r.value("category", std::string{});
                item.timestampSec = r.value("timestampSec", int64_t{0});
                if (!item.idOrPath.empty())
                    recentPatches.push_back(std::move(item));
            }
        }

        favoriteIds.clear();
        if (j.contains("favoriteIds") && j["favoriteIds"].is_array()) {
            for (const auto& fid : j["favoriteIds"])
                if (fid.is_string()) favoriteIds.insert(fid.get<std::string>());
        }

        favoriteNodeTypes.clear();
        if (j.contains("favoriteNodeTypes") && j["favoriteNodeTypes"].is_array()) {
            for (const auto& ft : j["favoriteNodeTypes"])
                if (ft.is_string()) favoriteNodeTypes.push_back(ft.get<std::string>());
        }
        recentNodeTypes.clear();
        if (j.contains("recentNodeTypes") && j["recentNodeTypes"].is_array()) {
            for (const auto& rt : j["recentNodeTypes"])
                if (rt.is_string()) recentNodeTypes.push_back(rt.get<std::string>());
        }
        userNodeTemplates.clear();
        if (j.contains("userNodeTemplates") && j["userNodeTemplates"].is_array()) {
            for (const auto& jt : j["userNodeTemplates"]) {
                if (!jt.is_object()) continue;
                UserNodeTemplate tmpl;
                tmpl.id = jt.value("id", std::string{});
                tmpl.name = jt.value("name", std::string{});
                tmpl.typeId = jt.value("typeId", std::string{});
                tmpl.accentColor = jt.value("accentColor", uint32_t{0});
                if (jt.contains("params") && jt["params"].is_object()) {
                    for (const auto& [pk, pv] : jt["params"].items()) {
                        if (pv.is_number()) tmpl.params[pk] = pv.get<float>();
                    }
                }
                if (!tmpl.typeId.empty() && !tmpl.name.empty())
                    userNodeTemplates.push_back(std::move(tmpl));
            }
        }
        presetCustomTags.clear();
        if (j.contains("presetCustomTags") && j["presetCustomTags"].is_object()) {
            for (const auto& [k, v] : j["presetCustomTags"].items()) {
                if (!v.is_array()) continue;
                std::vector<std::string> tags;
                for (const auto& t : v) if (t.is_string()) tags.push_back(t.get<std::string>());
                if (!tags.empty()) presetCustomTags[k] = std::move(tags);
            }
        }
        assistSavedPrompts.clear();
        if (j.contains("assistSavedPrompts") && j["assistSavedPrompts"].is_array()) {
            for (const auto& jp : j["assistSavedPrompts"]) {
                if (jp.is_object()) {
                    const auto title = jp.value("title", std::string{});
                    const auto text = jp.value("prompt", std::string{});
                    if (!title.empty() && !text.empty())
                        assistSavedPrompts.emplace_back(title, text);
                }
            }
        }

        nodePresets.clear();
        if (j.contains("nodePresets") && j["nodePresets"].is_object()) {
            for (const auto& [typeId, arr] : j["nodePresets"].items()) {
                if (!arr.is_array()) continue;
                auto& vec = nodePresets[typeId];
                for (const auto& jp : arr) {
                    UserNodePreset p;
                    p.name = jp.value("name", "Preset");
                    p.isFavorite = jp.value("isFavorite", false);
                    p.isDefaultForNode = jp.value("isDefaultForNode", false);
                    if (jp.contains("params") && jp["params"].is_object()) {
                        for (const auto& [pk, pv] : jp["params"].items())
                            p.params[pk] = pv.get<float>();
                    }
                    vec.push_back(std::move(p));
                }
            }
        }
    } catch (...) {}
}

void StudioPreferences::save() const
{
    if (suppressDiskSave)
        return;
    const auto f = prefsFile();
    f.getParentDirectory().createDirectory();

    nlohmann::json jRecent = nlohmann::json::array();
    for (const auto& r : recentPatches) {
        jRecent.push_back({
            {"isFactory", r.isFactory}, {"idOrPath", r.idOrPath},
            {"name", r.name}, {"category", r.category}, {"timestampSec", r.timestampSec},
        });
    }

    nlohmann::json jFavs = nlohmann::json::array();
    for (const auto& fId : favoriteIds) jFavs.push_back(fId);

    nlohmann::json jNodeTemplates = nlohmann::json::array();
    for (const auto& tmpl : userNodeTemplates) {
        nlohmann::json pm = nlohmann::json::object();
        for (const auto& [pk, pv] : tmpl.params) pm[pk] = pv;
        jNodeTemplates.push_back({
            {"id", tmpl.id},
            {"name", tmpl.name},
            {"typeId", tmpl.typeId},
            {"accentColor", tmpl.accentColor},
            {"params", std::move(pm)},
        });
    }

    nlohmann::json jNodePresets = nlohmann::json::object();
    for (const auto& [typeId, vec] : nodePresets) {
        nlohmann::json arr = nlohmann::json::array();
        for (const auto& p : vec) {
            nlohmann::json pm = nlohmann::json::object();
            for (const auto& [pk, pv] : p.params) pm[pk] = pv;
            arr.push_back({
                {"name", p.name}, {"isFavorite", p.isFavorite},
                {"isDefaultForNode", p.isDefaultForNode}, {"params", pm}
            });
        }
        jNodePresets[typeId] = std::move(arr);
    }

    nlohmann::json jTheme = nlohmann::json::array();
    for (uint32_t c : themeColors) jTheme.push_back(c);

    nlohmann::json jSwatches = nlohmann::json::array();
    for (uint32_t c : customSwatches) jSwatches.push_back(c);

    nlohmann::json jLabHistory = nlohmann::json::array();
    for (const auto& h : labSeedHistory) {
        jLabHistory.push_back({
            {"seed", h.seed}, {"title", h.title}, {"mode", h.mode},
            {"recipeJson", h.recipeJson}, {"isFavorite", h.isFavorite}
        });
    }
    nlohmann::json jUserLabPresets = nlohmann::json::array();
    for (const auto& p : userLabPresets) {
        jUserLabPresets.push_back({
            {"id", p.id}, {"name", p.name}, {"category", p.category}, {"recipeJson", p.recipeJson}
        });
    }

    nlohmann::json root = {
        {"skipWelcomeOnStartup", skipWelcomeOnStartup},
        {"openInPerformDefault", openInPerformDefault},
        {"startWithTemplate", startWithTemplate},
        {"middleC4Convention", middleC4Convention},
        {"showTooltips", showTooltips},
        {"showCableTooltips", showCableTooltips},
        {"snapToGrid", snapToGrid},
        {"snapNodesToCables", snapNodesToCables},
        {"cablesOnTop", cablesOnTop},
        {"highlightSelectedCables", highlightSelectedCables},
        {"fadedCableOpacity", fadedCableOpacity},
        {"cableTension", cableTension},
        {"cableRoutingMode", cableRoutingMode},
        {"scrollbarsOnCanvas", scrollbarsOnCanvas},
        {"gridLinesMode", gridLinesMode},
        {"gridStep", gridStep},
        {"showMinimap", showMinimap},
        {"showGraphStats", showGraphStats},
        {"showNodeCpu", showNodeCpu},
        {"showNodeLatency", showNodeLatency},
        {"showSplitFrontPanel", showSplitFrontPanel},
        {"showRightInspector", showRightInspector},
        {"showKeyboardBar", showKeyboardBar},
        {"splitPanelHeight", splitPanelHeight},
        {"explorerWidth", explorerWidth},
        {"inspectorWidth", inspectorWidth},
        {"uiScale", uiScale},
        {"fontScale", fontScale},
        {"highContrastMode", highContrastMode},
        {"reducedMotion", reducedMotion},
        {"screenReaderAnnouncements", screenReaderAnnouncements},
        {"detachedPanelX", detachedPanelX},
        {"detachedPanelY", detachedPanelY},
        {"detachedPanelW", detachedPanelW},
        {"detachedPanelH", detachedPanelH},
        {"detachedPanelInspectorOpen", detachedPanelInspectorOpen},
        {"textContrast", textContrast},
        {"keepVersionsOnSave", keepVersionsOnSave},
        {"readableProjectFiles", readableProjectFiles},
        {"codeEditorPath", codeEditorPath},
        {"customFolderProjects", customFolderProjects},
        {"customFolderNodePresets", customFolderNodePresets},
        {"customFolderSubgraphs", customFolderSubgraphs},
        {"customFolderModules", customFolderModules},
        {"customFolderFonts", customFolderFonts},
        {"panWithAltDrag", panWithAltDrag},
        {"mouseWheelZooms", mouseWheelZooms},
        {"layersPaletteX", layersPaletteX},
        {"layersPaletteY", layersPaletteY},
        {"layersPaletteW", layersPaletteW},
        {"layersPaletteH", layersPaletteH},
        {"layersRowHeight", layersRowHeight},
        {"datitDebounceMs", datitDebounceMs},
        {"defaultSdkDir", defaultSdkDir},
        {"defaultDepsDir", defaultDepsDir},
        {"vst3SearchFolders", vst3SearchFolders},
        {"vst3IsolationMode", vst3IsolationMode},
        {"vst3AutoRecoverOnCrash", vst3AutoRecoverOnCrash},
        {"labMode", labMode},
        {"labArchitecture", labArchitecture},
        {"labVoicing", labVoicing},
        {"labVoices", labVoices},
        {"labGlide", labGlide},
        {"labSource", labSource},
        {"labFilterFamily", labFilterFamily},
        {"labModSource", labModSource},
        {"labLayerMode", labLayerMode},
        {"labVelocityMod", labVelocityMod},
        {"labKeyTrack", labKeyTrack},
        {"labPerNoteDrift", labPerNoteDrift},
        {"labAutoPlayClock", labAutoPlayClock},
        {"labBlendFlavourTags", labBlendFlavourTags},
        {"labInstrumentFlavourTags", labInstrumentFlavourTags},
        {"labFxTags", labFxTags},
        {"labExplicitFxStageIds", labExplicitFxStageIds},
        {"labInstrumentComplexity", labInstrumentComplexity},
        {"labFxComplexity", labFxComplexity},
        {"labCreativity", labCreativity},
        {"labPanelTheme", labPanelTheme},
        {"labPanelSkin", labPanelSkin},
        {"labPanelLayout", labPanelLayout},
        {"labUseWebViewSkin", labUseWebViewSkin},
        {"labWrapFxInSubgraph", labWrapFxInSubgraph},
        {"labSeedHistory", jLabHistory},
        {"userLabPresets", jUserLabPresets},
        {"assistStyleEnabled", assistStyleEnabled},
        {"assistStyleFolder", assistStyleFolder},
        {"assistEffortTier", assistEffortTier},
        {"assistByokProvider", assistByokProvider},
        {"assistByokEndpoint", assistByokEndpoint},
        {"assistByokModel", assistByokModel},
        {"assistEngineMode", assistEngineMode},
        {"assistEditScope", assistEditScope},
        {"assistLocalModelPath", assistLocalModelPath},
        {"assistLocalLoraDir", assistLocalLoraDir},
        {"assistLocalUseGrammar", assistLocalUseGrammar},
        {"assistLocalMultiLoraEnabled", assistLocalMultiLoraEnabled},
        {"assistLocalGpuMode", assistLocalGpuMode},
        {"assistLocalGpuLayers", assistLocalGpuLayers},
        {"assistLocalThreads", assistLocalThreads},
        {"assistLocalContextSize", assistLocalContextSize},
        {"assistLocalMaxTokensOverride", assistLocalMaxTokensOverride},
#ifdef _WIN32
        {"assistByokApiKey", ""},
#else
        {"assistByokApiKey", assistByokApiKey},
#endif
        {"mcpLiveSyncEnabled", mcpLiveSyncEnabled},
        {"phase7.factoryPresetBank", phase7.factoryPresetBank},
        {"phase7.recorder", phase7.recorder},
        {"phase7.audioPlayer", phase7.audioPlayer},
        {"phase7.folderList", phase7.folderList},
        {"phase7.mpeOut", phase7.mpeOut},
        {"phase7.renderCli", phase7.renderCli},
        {"phase7.updateCheck", phase7.updateCheck},
        {"phase7.crashReporter", phase7.crashReporter},
        {"updateCheckUrl", updateCheckUrl},
        {"crashDumpDir", crashDumpDir},
        {"themeColors", jTheme},
        {"customSwatches", jSwatches},
        {"customShortcuts", customShortcuts},
        {"recentPatches", jRecent},
        {"favoriteIds", jFavs},
        {"favoriteNodeTypes", favoriteNodeTypes},
        {"recentNodeTypes", recentNodeTypes},
        {"userNodeTemplates", jNodeTemplates},
        {"presetCustomTags", presetCustomTags},
        {"assistSavedPrompts", [&]() {
            nlohmann::json ja = nlohmann::json::array();
            for (const auto& [t, p] : assistSavedPrompts)
                ja.push_back({{"title", t}, {"prompt", p}});
            return ja;
        }()},
        {"nodePresets", jNodePresets},
    };

    try {
#ifdef _WIN32
        saveByokKeyToCredentialManager(assistByokApiKey);
#endif
        std::ofstream os(f.getFullPathName().toStdString());
        os << root.dump(2);
    } catch (...) {}
}

void StudioPreferences::recordRecentPatch(
    bool isFactory, const std::string& idOrPath, const std::string& name, const std::string& category)
{
    if (idOrPath.empty()) return;
    recentPatches.erase(
        std::remove_if(recentPatches.begin(), recentPatches.end(),
                       [&](const RecentPatchItem& item) { return item.idOrPath == idOrPath; }),
        recentPatches.end());
    const auto nowSec = std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    recentPatches.insert(recentPatches.begin(), RecentPatchItem{isFactory, idOrPath, name, category, nowSec});
    if (recentPatches.size() > kMaxRecentPatches)
        recentPatches.resize(kMaxRecentPatches);
    save();
}

void StudioPreferences::clearRecentPatches()
{
    recentPatches.clear();
    save();
}

bool StudioPreferences::isFavorite(const std::string& idOrPath) const
{
    return favoriteIds.contains(idOrPath);
}

void StudioPreferences::toggleFavorite(const std::string& idOrPath)
{
    if (favoriteIds.contains(idOrPath)) favoriteIds.erase(idOrPath);
    else favoriteIds.insert(idOrPath);
    save();
}

void StudioPreferences::recordRecentNodeType(const std::string& typeId)
{
    if (typeId.empty()) return;
    recentNodeTypes.erase(
        std::remove(recentNodeTypes.begin(), recentNodeTypes.end(), typeId),
        recentNodeTypes.end());
    recentNodeTypes.insert(recentNodeTypes.begin(), typeId);
    if (recentNodeTypes.size() > 12)
        recentNodeTypes.resize(12);
    save();
}

bool StudioPreferences::isFavoriteNodeType(const std::string& typeId) const
{
    return std::find(favoriteNodeTypes.begin(), favoriteNodeTypes.end(), typeId) != favoriteNodeTypes.end();
}

void StudioPreferences::toggleFavoriteNodeType(const std::string& typeId)
{
    if (typeId.empty()) return;
    auto it = std::find(favoriteNodeTypes.begin(), favoriteNodeTypes.end(), typeId);
    if (it != favoriteNodeTypes.end())
        favoriteNodeTypes.erase(it);
    else
        favoriteNodeTypes.push_back(typeId);
    save();
}

void StudioPreferences::saveUserNodeTemplate(UserNodeTemplate tmpl)
{
    if (tmpl.typeId.empty() || tmpl.name.empty()) return;
    if (tmpl.id.empty()) {
        const auto nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch()).count();
        tmpl.id = "tmpl_" + std::to_string(nowMs);
    }
    auto it = std::find_if(userNodeTemplates.begin(), userNodeTemplates.end(),
        [&](const UserNodeTemplate& existing) { return existing.id == tmpl.id || existing.name == tmpl.name; });
    if (it != userNodeTemplates.end())
        *it = std::move(tmpl);
    else
        userNodeTemplates.push_back(std::move(tmpl));
    save();
}

bool StudioPreferences::deleteUserNodeTemplate(const std::string& idOrName)
{
    const auto oldSize = userNodeTemplates.size();
    userNodeTemplates.erase(
        std::remove_if(userNodeTemplates.begin(), userNodeTemplates.end(),
            [&](const UserNodeTemplate& t) { return t.id == idOrName || t.name == idOrName; }),
        userNodeTemplates.end());
    if (userNodeTemplates.size() != oldSize) {
        save();
        return true;
    }
    return false;
}

} // namespace plugit::editor
