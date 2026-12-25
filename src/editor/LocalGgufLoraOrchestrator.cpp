#include "plugit/editor/LocalGgufLoraOrchestrator.h"
#include "plugit/model/AiGenerationPolicy.h"
#include "plugit/nodes/CoreNodes.h"
#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <unordered_map>
#include <vector>

namespace plugit::editor {

namespace {

std::string toLowerAscii(std::string_view s)
{
    std::string out(s);
    for (char& ch : out)
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return out;
}

bool containsWordCI(std::string_view hayLower, std::string_view needleLower) noexcept
{
    return hayLower.find(needleLower) != std::string_view::npos;
}

std::filesystem::path utf8Path(std::string_view s)
{
    if (s.empty())
        return {};
    return std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(s.data()),
                                                reinterpret_cast<const char8_t*>(s.data() + s.size())));
}

std::string pathUtf8(const std::filesystem::path& p)
{
    const auto u8 = p.u8string();
    return std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
}

void collectBindableNodesRecursive(
    const nlohmann::json& graphObj,
    const nodes::NodeRegistry& reg,
    nlohmann::json& outArray)
{
    if (!graphObj.is_object() || !graphObj.contains("nodes") || !graphObj["nodes"].is_array())
        return;

    for (const auto& n : graphObj["nodes"]) {
        if (!n.is_object())
            continue;
        if (outArray.size() >= 18)
            return;

        const int64_t nid = n.value("id", static_cast<int64_t>(0));
        const std::string tid = n.value("typeId", std::string{});
        const std::string lbl = n.value("label", tid);

        nlohmann::json pKeys = nlohmann::json::array();
        if (const auto* meta = reg.find(tid)) {
            for (const auto& p : meta->parameters) {
                if (p.id && *p.id != '\0')
                    pKeys.push_back(p.id);
                if (pKeys.size() >= 8)
                    break;
            }
        }
        if (pKeys.empty() && n.contains("params") && n["params"].is_object()) {
            for (const auto& kv : n["params"].items()) {
                pKeys.push_back(kv.key());
                if (pKeys.size() >= 8)
                    break;
            }
        }
        if (!pKeys.empty() && nid > 0 && tid != "core.midi_in" && tid != "poly.voice_info" && tid != "poly.audio_out") {
            outArray.push_back({
                {"nodeId", nid},
                {"typeId", tid},
                {"label", lbl},
                {"params", std::move(pKeys)}
            });
        }
        if (n.contains("subgraph") && n["subgraph"].is_object())
            collectBindableNodesRecursive(n["subgraph"], reg, outArray);
    }
}

std::string derivePatchTitleFromPrompt(std::string_view prompt)
{
    const size_t q1 = prompt.find('\'');
    if (q1 != std::string_view::npos) {
        const size_t q2 = prompt.find('\'', q1 + 1);
        if (q2 != std::string_view::npos && q2 > q1 + 1 && (q2 - q1) <= 36)
            return std::string(prompt.substr(q1 + 1, q2 - q1 - 1));
    }
    return "Plugit AI Patch";
}

} // namespace

const char* LocalGgufLoraOrchestrator::roleKey(LocalLoraRole role) noexcept
{
    switch (role) {
        case LocalLoraRole::Dsp:  return "dsp";
        case LocalLoraRole::Ui:   return "ui";
        case LocalLoraRole::Edit: return "edit";
        case LocalLoraRole::Game: return "game";
        case LocalLoraRole::None: default: return "base";
    }
}

const char* LocalGgufLoraOrchestrator::loraFileName(LocalLoraRole role) noexcept
{
    switch (role) {
        case LocalLoraRole::Dsp:  return "lora_dsp.gguf";
        case LocalLoraRole::Ui:   return "lora_ui.gguf";
        case LocalLoraRole::Edit: return "lora_edit.gguf";
        case LocalLoraRole::Game: return "lora_game.gguf";
        case LocalLoraRole::None: default: return "";
    }
}

const char* LocalGgufLoraOrchestrator::embeddedJsonGbnf() noexcept
{
    return
        "root   ::= object\n"
        "value  ::= object | array | string | number | (\"true\" | \"false\" | \"null\") ws\n"
        "object ::= \"{\" ws ( string \":\" ws value (\",\" ws string \":\" ws value)* )? \"}\" ws\n"
        "array  ::= \"[\" ws ( value (\",\" ws value)* )? \"]\" ws\n"
        "string ::= \"\\\"\" ( [^\"\\\\\\x7F\\x00-\\x1F] | \"\\\\\" ([\"\\\\/bfnrt] | \"u\" [0-9a-fA-F]{4}) )* \"\\\"\" ws\n"
        "number ::= (\"-\"? ([0-9] | [1-9] [0-9]{0,15})) (\".\" [0-9]+)? ([eE] [-+]? [0-9] [1-9]{0,15})? ws\n"
        "ws ::= | \" \" | \"\\n\" [ \\t]{0,20}\n";
}

bool LocalGgufLoraOrchestrator::isGameCreatePrompt(
    std::string_view prompt,
    const nlohmann::json& contextSliceJson)
{
    if (contextSliceJson.is_object() && contextSliceJson.value("role", "") == "game")
        return true;

    const std::string p = toLowerAscii(prompt);
    const bool hasGameCue = containsWordCI(p, "game") || containsWordCI(p, "pinball")
        || containsWordCI(p, "platformer") || containsWordCI(p, "arcade")
        || containsWordCI(p, "jolt") || containsWordCI(p, "collectible")
        || containsWordCI(p, "wasd") || containsWordCI(p, "3d world")
        || containsWordCI(p, "2d game") || containsWordCI(p, "3d physics");
    if (!hasGameCue)
        return false;

    const bool explicitSynthOnly = containsWordCI(p, "polysynth") || containsWordCI(p, "synthesizer")
        || containsWordCI(p, "reverb fx");
    return !explicitSynthOnly || containsWordCI(p, "no synth") || containsWordCI(p, "no instrument")
        || containsWordCI(p, "without any synth") || containsWordCI(p, "zero synth");
}

std::filesystem::path LocalGgufClient::resolveLoraDirectory(const StudioPreferences& prefs)
{
    std::error_code ec;
    if (!prefs.assistLocalLoraDir.empty()) {
        const auto p = utf8Path(prefs.assistLocalLoraDir);
        if (std::filesystem::exists(p, ec) && std::filesystem::is_directory(p, ec))
            return p;
    }
    const auto modelPath = resolveModelPath(prefs);
    if (!modelPath.empty() && !modelPath.parent_path().empty()) {
        const auto dir = modelPath.parent_path();
        if (std::filesystem::exists(dir, ec) && std::filesystem::is_directory(dir, ec))
            return dir;
    }
    return defaultModelPath().parent_path();
}

std::filesystem::path LocalGgufClient::resolveGrammarPath(const StudioPreferences& prefs)
{
    std::vector<std::filesystem::path> candidates;
    const auto loraDir = resolveLoraDirectory(prefs);
    if (!loraDir.empty())
        candidates.push_back(loraDir / "plugit_json.gbnf");

    const auto defDir = defaultModelPath().parent_path();
    if (!defDir.empty())
        candidates.push_back(defDir / "plugit_json.gbnf");

#ifdef PLUGIT_REPO_ROOT
    if constexpr (sizeof(PLUGIT_REPO_ROOT) > 1) {
        candidates.push_back(utf8Path(PLUGIT_REPO_ROOT) / "assets" / "models" / "plugit_json.gbnf");
        candidates.push_back(utf8Path(PLUGIT_REPO_ROOT) / "model_training" / "grammars" / "plugit_json.gbnf");
    }
#endif

    std::error_code ec;
    for (const auto& c : candidates) {
        if (!c.empty() && std::filesystem::exists(c, ec) && std::filesystem::is_regular_file(c, ec))
            return c;
    }
    return loraDir.empty() ? std::filesystem::path("plugit_json.gbnf") : (loraDir / "plugit_json.gbnf");
}

std::string LocalGgufClient::loadGrammarTextOrFallback(const StudioPreferences& prefs)
{
    const auto gp = resolveGrammarPath(prefs);
    std::error_code ec;
    if (!gp.empty() && std::filesystem::exists(gp, ec) && std::filesystem::is_regular_file(gp, ec)) {
        std::ifstream ifs(gp);
        if (ifs) {
            std::ostringstream ss;
            ss << ifs.rdbuf();
            const std::string content = ss.str();
            if (!content.empty())
                return content;
        }
    }
    return LocalGgufLoraOrchestrator::embeddedJsonGbnf();
}

LoraAdapterInfo LocalGgufClient::inspectLoraAdapterFile(LocalLoraRole role, const std::filesystem::path& path)
{
    LoraAdapterInfo out;
    out.role = role;
    out.roleKey = LocalGgufLoraOrchestrator::roleKey(role);
    out.fileName = LocalGgufLoraOrchestrator::loraFileName(role);
    out.fileInfo = inspectModelFile(path);

    // For LoRA adapters, real Q8_0/F16 r=64 adapters are >= 64 KB with tensorCount > 0;
    // inspectModelFile marks < 1 MB as isPlaceholder, so inspect LoRA thresholds explicitly here.
    constexpr uint64_t kMinRealLoraBytes = 64ull * 1024ull;
    const bool realLora = out.fileInfo.exists
        && out.fileInfo.validMagic
        && out.fileInfo.tensorCount > 0
        && out.fileInfo.sizeBytes >= kMinRealLoraBytes;

    out.fileInfo.isPlaceholder = out.fileInfo.exists && out.fileInfo.validMagic && !realLora;
    out.ready = realLora;

    if (!out.fileInfo.exists) {
        out.fileInfo.diagnostic = out.fileName + " missing";
    } else if (!out.fileInfo.validMagic) {
        out.fileInfo.diagnostic = out.fileName + " invalid GGUF magic";
    } else if (out.fileInfo.isPlaceholder) {
        out.fileInfo.diagnostic = out.fileName + " dummy placeholder (" + std::to_string(out.fileInfo.sizeBytes) + " B)";
    } else {
        out.fileInfo.diagnostic = out.fileName + " ready ("
            + std::to_string(out.fileInfo.sizeBytes / (1024ull * 1024ull)) + " MB, "
            + std::to_string(out.fileInfo.tensorCount) + " tensors)";
    }
    return out;
}

MultiLoraSuiteStatus LocalGgufClient::inspectMultiLoraSuite(const StudioPreferences& prefs)
{
    MultiLoraSuiteStatus st;
    st.loraDirectory = resolveLoraDirectory(prefs);
    st.grammarPath = resolveGrammarPath(prefs);

    std::error_code ec;
    st.grammarReady = !st.grammarPath.empty()
        && std::filesystem::exists(st.grammarPath, ec)
        && std::filesystem::is_regular_file(st.grammarPath, ec);

    constexpr LocalLoraRole kRoles[4] = {
        LocalLoraRole::Dsp, LocalLoraRole::Ui, LocalLoraRole::Edit, LocalLoraRole::Game
    };
    std::vector<std::string> readyNames;
    for (size_t i = 0; i < 4; ++i) {
        const auto role = kRoles[i];
        const auto path = st.loraDirectory / LocalGgufLoraOrchestrator::loraFileName(role);
        st.adapters[i] = inspectLoraAdapterFile(role, path);
        if (st.adapters[i].ready) {
            ++st.readyCount;
            readyNames.push_back(st.adapters[i].roleKey);
        } else if (st.adapters[i].fileInfo.isPlaceholder) {
            ++st.placeholderCount;
        }
    }

    st.twoStageCreateReady = st.adapters[0].ready && st.adapters[1].ready;

    std::ostringstream os;
    if (st.readyCount == 4) {
        os << "LoRAs: 4/4 active (dsp+ui 2-stage, edit, game)";
    } else if (st.readyCount > 0) {
        os << "LoRAs: " << st.readyCount << "/4 active (";
        for (size_t i = 0; i < readyNames.size(); ++i)
            os << (i > 0 ? "," : "") << readyNames[i];
        os << ")";
        if (st.placeholderCount > 0)
            os << ", " << st.placeholderCount << " dummy";
    } else if (st.placeholderCount > 0) {
        os << "LoRAs: " << st.placeholderCount << "/4 dummy placeholders (single-pass base)";
    } else {
        os << "LoRAs: 0/4 found in " << pathUtf8(st.loraDirectory);
    }
    os << (prefs.assistLocalUseGrammar ? " | GBNF: On" : " | GBNF: Off");
    st.summaryText = os.str();
    return st;
}

LocalLoraRole LocalGgufClient::selectLoraForRequest(
    const StudioPreferences& prefs,
    const model::AssistExecutionOptions& options,
    std::string_view prompt,
    const nlohmann::json& contextSliceJson,
    bool* outRunTwoStageCreate)
{
    if (outRunTwoStageCreate)
        *outRunTwoStageCreate = false;
    if (!prefs.assistLocalMultiLoraEnabled)
        return LocalLoraRole::None;

    const auto suite = inspectMultiLoraSuite(prefs);
    switch (options.scope) {
        case model::AssistEditScope::UiAndShaderOnly:
            return suite.adapters[1].ready ? LocalLoraRole::Ui : LocalLoraRole::None;
        case model::AssistEditScope::ModifyCurrent:
            return suite.adapters[2].ready ? LocalLoraRole::Edit : LocalLoraRole::None;
        case model::AssistEditScope::BackendDspOnly:
            return suite.adapters[0].ready ? LocalLoraRole::Dsp : LocalLoraRole::None;
        case model::AssistEditScope::CreateNew:
        default: {
            if (LocalGgufLoraOrchestrator::isGameCreatePrompt(prompt, contextSliceJson))
                return suite.adapters[3].ready ? LocalLoraRole::Game : LocalLoraRole::None;
            if (suite.twoStageCreateReady) {
                if (outRunTwoStageCreate)
                    *outRunTwoStageCreate = true;
                return LocalLoraRole::Dsp; // Pass 1 runs DSP LoRA, Pass 2 runs UI LoRA
            }
            return LocalLoraRole::None;
        }
    }
}

nlohmann::json LocalGgufLoraOrchestrator::buildStage1DspContextSlice(
    std::string_view prompt,
    const nlohmann::json& baseCreateContext)
{
    std::string role = baseCreateContext.is_object() ? baseCreateContext.value("role", "instrument") : "instrument";
    const std::string pLow = toLowerAscii(prompt);
    if (role == "instrument"
        && (containsWordCI(pLow, "reverb") || containsWordCI(pLow, "delay") || containsWordCI(pLow, "chorus")
            || containsWordCI(pLow, "saturat") || containsWordCI(pLow, "fx ") || containsWordCI(pLow, "effect"))
        && !containsWordCI(pLow, "synth") && !containsWordCI(pLow, "pad")
        && !containsWordCI(pLow, "keys") && !containsWordCI(pLow, "lead") && !containsWordCI(pLow, "bass")) {
        role = "effect";
    }

    return {
        {"mode", "backend_dsp_only"},
        {"uiLocked", false},
        {"name", derivePatchTitleFromPrompt(prompt)},
        {"role", role},
        {"panelTitle", derivePatchTitleFromPrompt(prompt)},
        {"nodes", nlohmann::json::array()},
        {"cables", nlohmann::json::array()},
        {"uiControls", nlohmann::json::array()}
    };
}

nlohmann::json LocalGgufLoraOrchestrator::buildStage2UiContextSlice(
    std::string_view prompt,
    const nlohmann::json& dspResultJson,
    const model::AssistExecutionOptions& options)
{
    nodes::NodeRegistry reg;
    nodes::registerAllBuiltinNodes(reg);

    nlohmann::json bindableArr = nlohmann::json::array();
    if (dspResultJson.contains("graph") && dspResultJson["graph"].is_object())
        collectBindableNodesRecursive(dspResultJson["graph"], reg, bindableArr);

    std::string pluginRole = (options.scope == model::AssistEditScope::CreateNew) ? "instrument" : "effect";
    const std::string pLow = toLowerAscii(prompt);
    if (containsWordCI(pLow, "effect") && !containsWordCI(pLow, "synth"))
        pluginRole = "effect";
    if (dspResultJson.contains("meta") && dspResultJson["meta"].is_object()) {
        pluginRole = dspResultJson["meta"].value("pluginRole", pluginRole);
    } else if (dspResultJson.contains("graph") && dspResultJson["graph"].is_object()
               && dspResultJson["graph"].contains("nodes") && dspResultJson["graph"]["nodes"].is_array()) {
        bool hasAudioIn = false;
        bool hasMidiOrPoly = false;
        for (const auto& n : dspResultJson["graph"]["nodes"]) {
            if (!n.is_object()) continue;
            const std::string tid = n.value("typeId", "");
            if (tid == "core.audio_in") hasAudioIn = true;
            if (tid == "core.midi_in" || tid == "mod.poly_module" || tid == "core.poly_container")
                hasMidiOrPoly = true;
        }
        if (hasAudioIn && !hasMidiOrPoly)
            pluginRole = "effect";
    }

    const std::string title = derivePatchTitleFromPrompt(prompt);
    return {
        {"mode", "ui_and_shader"},
        {"name", title},
        {"role", pluginRole},
        {"scene", {
            {"width", 920},
            {"height", 520},
            {"panelTitle", title},
            {"lookMode", "Night"},
            {"knobStyle", "standard"},
            {"meterStyle", "bar"},
            {"backgroundColor", 4279046684u},
            {"accentColor", 4280472558u},
            {"widgets", nlohmann::json::array()}
        }},
        {"bindableParams", std::move(bindableArr)}
    };
}

std::string LocalGgufLoraOrchestrator::buildStage2UiPrompt(
    std::string_view userPrompt,
    const nlohmann::json& stage2UiCtx)
{
    if (model::AiGenerationPolicy::promptExplicitlyRequestsWebView(userPrompt)) {
        return "build an offline HTML/CSS/JS WebView2 commercial plugin UI for: " + std::string(userPrompt);
    }

    const std::string role = stage2UiCtx.is_object() ? stage2UiCtx.value("role", "instrument") : "instrument";
    if (role == "effect") {
        return "design a commercial stereo FX rack panel with OpenGL 330 shader, bound controls and live visualizer (no keyboard) for: "
            + std::string(userPrompt);
    }
    return "design a commercial VST front panel with OpenGL 330 shader, bound controls, live visualizer and aligned bottom keyboard for: "
        + std::string(userPrompt);
}

bool LocalGgufLoraOrchestrator::mergeTwoStageCreateResults(
    std::string_view prompt,
    const nlohmann::json& dspResultJson,
    const nlohmann::json& uiResultJson,
    const model::AssistExecutionOptions& /*options*/,
    nlohmann::json& outFullPatchJson,
    std::string& outError)
{
    if (!dspResultJson.is_object() || !dspResultJson.contains("graph") || !dspResultJson["graph"].is_object()) {
        outError = "Stage 1 (DSP LoRA) output lacked valid 'graph' object.";
        return false;
    }

    const std::string title = derivePatchTitleFromPrompt(prompt);
    std::string role = "instrument";
    if (dspResultJson.contains("meta") && dspResultJson["meta"].is_object())
        role = dspResultJson["meta"].value("pluginRole", role);
    else if (dspResultJson["graph"].contains("nodes") && dspResultJson["graph"]["nodes"].is_array()) {
        bool hasAudioIn = false;
        bool hasMidiOrPoly = false;
        for (const auto& n : dspResultJson["graph"]["nodes"]) {
            if (!n.is_object()) continue;
            const std::string tid = n.value("typeId", "");
            if (tid == "core.audio_in") hasAudioIn = true;
            if (tid == "core.midi_in" || tid == "mod.poly_module" || tid == "core.poly_container")
                hasMidiOrPoly = true;
        }
        if (hasAudioIn && !hasMidiOrPoly)
            role = "effect";
    }

    nlohmann::json sceneObj = {
        {"width", 920},
        {"height", 520},
        {"panelTitle", title},
        {"backgroundColor", 4279046684u},
        {"accentColor", 4280472558u},
        {"widgets", nlohmann::json::array()}
    };
    if (uiResultJson.is_object()) {
        const nlohmann::json* srcScene = uiResultJson.contains("scene") && uiResultJson["scene"].is_object()
            ? &uiResultJson["scene"]
            : ((uiResultJson.contains("widgets") || uiResultJson.contains("customFragmentShader") || uiResultJson.contains("webUiHtml"))
                ? &uiResultJson
                : nullptr);
        if (srcScene != nullptr) {
            for (const auto& kv : srcScene->items())
                sceneObj[kv.key()] = kv.value();
        }
    }
    if (!model::AiGenerationPolicy::promptExplicitlyRequestsWebView(prompt)) {
        sceneObj.erase("webUiHtml");
        sceneObj.erase("webUiCss");
        sceneObj.erase("webUiJs");
        sceneObj["useWebViewUi"] = false;
    }

    // Preserve explicit widgetBindings returned by Pass 1 if Pass 2 left any control unbound
    if (dspResultJson.contains("widgetBindings") && dspResultJson["widgetBindings"].is_array()
        && sceneObj.contains("widgets") && sceneObj["widgets"].is_array()) {
        std::unordered_map<int64_t, std::pair<int64_t, std::string>> bindById;
        for (const auto& b : dspResultJson["widgetBindings"]) {
            if (!b.is_object()) continue;
            const int64_t wid = b.value("id", static_cast<int64_t>(0));
            const int64_t nid = b.value("targetNodeId", static_cast<int64_t>(0));
            const std::string pn = b.value("targetParamName", std::string{});
            if (wid > 0 && nid > 0 && !pn.empty())
                bindById[wid] = {nid, pn};
        }
        for (auto& w : sceneObj["widgets"]) {
            if (!w.is_object()) continue;
            const int64_t wid = w.value("id", static_cast<int64_t>(0));
            const bool alreadyBound = w.contains("binding") && w["binding"].is_object()
                && w["binding"].value("targetNodeId", static_cast<int64_t>(0)) > 0;
            if (!alreadyBound) {
                if (const auto it = bindById.find(wid); it != bindById.end()) {
                    w["binding"] = {
                        {"targetNodeId", it->second.first},
                        {"targetParamName", it->second.second}
                    };
                }
            }
        }
    }

    // Safety net: if Stage 2 returned a restyle-only scene (0 widgets and no WebView2 HTML),
    // synthesize a clean zero-overlap 920x520 commercial layout bound to Pass 1 DSP params
    // while keeping all Stage 2 visual/shader/palette choices intact.
    const bool hasWebView = sceneObj.contains("useWebViewUi") && sceneObj["useWebViewUi"].is_boolean()
        && sceneObj["useWebViewUi"].get<bool>()
        && sceneObj.contains("webUiHtml") && sceneObj["webUiHtml"].is_string()
        && !sceneObj["webUiHtml"].get<std::string>().empty();
    const bool widgetsEmpty = !sceneObj.contains("widgets") || !sceneObj["widgets"].is_array()
        || sceneObj["widgets"].empty();

    if (!hasWebView && widgetsEmpty) {
        nodes::NodeRegistry reg;
        nodes::registerAllBuiltinNodes(reg);

        struct BindCand {
            int64_t nodeId = 0;
            std::string paramName;
            std::string label;
            float minVal = 0.0f;
            float maxVal = 1.0f;
            float defaultVal = 0.5f;
            float skew = 1.0f;
            std::string unit;
            int priority = 999;
        };

        static constexpr const char* kPriorityOrder[] = {
            "cutoffHz", "resonance", "drive", "morph", "detune", "detuneCents",
            "ratio", "index", "attack", "decay", "release", "timeMs", "feedback",
            "mix", "size", "shimmer", "depth", "wow", "inputGainDb", "outputGainDb",
            "frameSize", "width", "tiltDb", "level"
        };
        auto paramPriority = [](std::string_view pid) -> int {
            for (size_t i = 0; i < std::size(kPriorityOrder); ++i) {
                if (pid == kPriorityOrder[i])
                    return static_cast<int>(i);
            }
            return 999;
        };

        std::vector<BindCand> primaryCands;
        std::vector<BindCand> polyFallbackCands;
        int64_t onnxNodeId = 0;
        int64_t scopeNodeId = 0;
        int scopeRank = 99;

        auto scanGraph = [&](auto& self, const nlohmann::json& g) -> void {
            if (!g.is_object() || !g.contains("nodes") || !g["nodes"].is_array())
                return;
            for (const auto& n : g["nodes"]) {
                if (!n.is_object()) continue;
                const int64_t nid = n.value("id", static_cast<int64_t>(0));
                const std::string tid = n.value("typeId", std::string{});

                if (nid > 0 && tid == "ml.onnx_runtime" && onnxNodeId == 0) {
                    onnxNodeId = nid;
                    scopeNodeId = nid;
                    scopeRank = 0;
                } else if (nid > 0 && scopeRank > 1 && tid.rfind("flt.", 0) == 0) {
                    scopeNodeId = nid;
                    scopeRank = 1;
                } else if (nid > 0 && scopeRank > 2 && tid.rfind("fx.", 0) == 0) {
                    scopeNodeId = nid;
                    scopeRank = 2;
                } else if (nid > 0 && scopeRank > 3 && tid != "core.midi_in" && tid != "core.audio_in"
                           && tid != "core.audio_out" && tid != "poly.voice_info" && tid != "poly.audio_out") {
                    scopeNodeId = nid;
                    scopeRank = 3;
                }

                const bool isSkipped = (nid <= 0 || tid == "core.audio_out" || tid == "core.midi_in"
                                        || tid == "core.audio_in" || tid == "poly.voice_info"
                                        || tid == "poly.audio_out");
                if (!isSkipped) {
                    auto& dst = (tid == "mod.poly_module" || tid == "core.poly_container")
                        ? polyFallbackCands : primaryCands;
                    if (const auto* meta = reg.find(tid)) {
                        for (const auto& p : meta->parameters) {
                            if (!p.id || *p.id == '\0') continue;
                            BindCand bc;
                            bc.nodeId = nid;
                            bc.paramName = p.id;
                            bc.label = (p.displayName && *p.displayName != '\0') ? p.displayName : p.id;
                            bc.minVal = p.minValue;
                            bc.maxVal = p.maxValue;
                            bc.defaultVal = p.defaultValue;
                            bc.skew = p.skew;
                            bc.unit = p.unit ? p.unit : "";
                            bc.priority = paramPriority(bc.paramName);
                            if (n.contains("params") && n["params"].is_object() && n["params"].contains(bc.paramName)
                                && n["params"][bc.paramName].is_number()) {
                                bc.defaultVal = std::clamp(n["params"][bc.paramName].get<float>(), bc.minVal, bc.maxVal);
                            }
                            dst.push_back(std::move(bc));
                        }
                    }
                }
                if (n.contains("subgraph") && n["subgraph"].is_object())
                    self(self, n["subgraph"]);
            }
        };
        scanGraph(scanGraph, dspResultJson["graph"]);

        std::stable_sort(primaryCands.begin(), primaryCands.end(),
                         [](const BindCand& a, const BindCand& b) { return a.priority < b.priority; });
        std::stable_sort(polyFallbackCands.begin(), polyFallbackCands.end(),
                         [](const BindCand& a, const BindCand& b) { return a.priority < b.priority; });

        std::vector<BindCand> picked;
        for (const auto& c : primaryCands) {
            if (picked.size() >= 8) break;
            picked.push_back(c);
        }
        if (picked.size() < 4) {
            for (const auto& c : polyFallbackCands) {
                if (picked.size() >= 8) break;
                picked.push_back(c);
            }
        }

        auto makeWidget = [](int64_t id, const char* kind, const std::string& label, int x, int y, int w, int h) {
            return nlohmann::json{
                {"id", id},
                {"kind", kind},
                {"label", label},
                {"bounds", {{"x", x}, {"y", y}, {"w", w}, {"h", h}}}
            };
        };
        auto makeBoundKnob = [&](int64_t id, const BindCand& bc, int x, int y, int w, int h) {
            nlohmann::json wj = makeWidget(id, "RotaryKnob", bc.label, x, y, w, h);
            wj["binding"] = {
                {"targetNodeId", bc.nodeId},
                {"targetParamName", bc.paramName},
                {"min", bc.minVal},
                {"max", bc.maxVal},
                {"defaultValue", bc.defaultVal},
                {"skew", bc.skew},
                {"unit", bc.unit}
            };
            return wj;
        };

        const std::string panelTitle = sceneObj.contains("panelTitle") && sceneObj["panelTitle"].is_string()
            ? sceneObj["panelTitle"].get<std::string>() : title;

        nlohmann::json ws = nlohmann::json::array();
        if (onnxNodeId > 0) {
            ws.push_back(makeWidget(1, "Label", panelTitle, 20, 12, 380, 28));
            ws.push_back(makeWidget(2, "LedReadout", "ONNX READY", 720, 10, 180, 32));
            auto fd = makeWidget(3, "FileDrop", "Drop .onnx Model", 24, 58, 320, 152);
            fd["scopeNodeId"] = onnxNodeId;
            ws.push_back(std::move(fd));
            auto sp = makeWidget(4, "SpectrumAnalyzer", "Neural Output FFT", 362, 58, 534, 152);
            sp["scopeNodeId"] = onnxNodeId;
            ws.push_back(std::move(sp));
            const size_t count = std::min<size_t>(5, picked.size());
            for (size_t i = 0; i < count; ++i)
                ws.push_back(makeBoundKnob(10 + static_cast<int64_t>(i), picked[i], 24 + static_cast<int>(i) * 174, 236, 156, 152));
            ws.push_back(makeWidget(16, "AnalogVuDual", "I/O Level", 24, 404, 872, 96));
        } else if (role == "effect") {
            ws.push_back(makeWidget(1, "Label", panelTitle, 20, 12, 360, 28));
            ws.push_back(makeWidget(2, "PresetManager", "Presets", 680, 10, 220, 30));
            auto sp = makeWidget(3, "SpectrumAnalyzer", "Master Spectrum", 20, 52, 600, 210);
            if (scopeNodeId > 0) sp["scopeNodeId"] = scopeNodeId;
            ws.push_back(std::move(sp));
            ws.push_back(makeWidget(4, "AnalogVuDual", "True VU", 636, 52, 264, 210));
            const size_t count = std::min<size_t>(6, picked.size());
            for (size_t i = 0; i < count; ++i)
                ws.push_back(makeBoundKnob(10 + static_cast<int64_t>(i), picked[i], 20 + static_cast<int>(i) * 148, 286, 138, 198));
        } else {
            ws.push_back(makeWidget(1, "Label", panelTitle, 20, 10, 320, 28));
            ws.push_back(makeWidget(2, "PresetManager", "Presets", 670, 10, 230, 30));
            ws.push_back(makeWidget(3, "ShaderViewport", "Live Display", 20, 48, 360, 186));
            auto sp = makeWidget(4, "SpectrumAnalyzer", "Spectrum", 20, 244, 360, 148);
            if (scopeNodeId > 0) sp["scopeNodeId"] = scopeNodeId;
            ws.push_back(std::move(sp));
            const size_t count = std::min<size_t>(8, picked.size());
            for (size_t i = 0; i < count; ++i) {
                const int col = static_cast<int>(i % 4);
                const int row = static_cast<int>(i / 4);
                ws.push_back(makeBoundKnob(10 + static_cast<int64_t>(i), picked[i],
                                           404 + col * 124, (row == 0 ? 58 : 178), 114, 104));
            }
            ws.push_back(makeWidget(18, "AnalogVuDual", "Output VU", 404, 294, 486, 98));
            ws.push_back(makeWidget(20, "Keyboard", "Keys", 20, 406, 880, 98));
        }
        sceneObj["widgets"] = std::move(ws);
    }

    outFullPatchJson = {
        {"schemaVersion", 1},
        {"meta", {
            {"name", title},
            {"author", "Plugit AI (Multi-LoRA)"},
            {"category", role == "effect" ? "Effect" : "Synth"},
            {"pluginRole", role}
        }},
        {"graph", dspResultJson["graph"]},
        {"scene", std::move(sceneObj)}
    };
    return true;
}

} // namespace plugit::editor
