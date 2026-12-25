#include "plugit/model/AiGenerationPolicy.h"
#include "plugit/model/AssistEngine.h"
#include "plugit/model/SceneModel.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <string>
#include <unordered_map>
#include <unordered_set>

namespace plugit::model {

namespace {

bool parseFlexColorArgb(const nlohmann::json& j, uint32_t& outArgb)
{
    if (j.is_number_unsigned()) {
        outArgb = j.get<uint32_t>();
        return true;
    }
    if (j.is_number_integer()) {
        const auto v = j.get<int64_t>();
        if (v >= 0) {
            outArgb = static_cast<uint32_t>(v);
            return true;
        }
    }
    if (j.is_string()) {
        std::string s = j.get<std::string>();
        while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.erase(s.begin());
        while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
        if (s.rfind("#", 0) == 0)
            s = s.substr(1);
        else if (s.rfind("0x", 0) == 0 || s.rfind("0X", 0) == 0)
            s = s.substr(2);
        else
            return false;
        if (s.size() == 6) {
            const uint32_t rgb = static_cast<uint32_t>(std::strtoul(s.c_str(), nullptr, 16));
            outArgb = 0xff000000u | (rgb & 0x00ffffffu);
            return true;
        }
        if (s.size() == 8) {
            outArgb = static_cast<uint32_t>(std::strtoul(s.c_str(), nullptr, 16));
            return true;
        }
    }
    return false;
}

void normalizeColorFields(nlohmann::json& obj)
{
    if (!obj.is_object())
        return;
    for (const char* key : {"backgroundColor", "accentColor", "plateColor", "textColor", "knobsColor", "dockColor",
                            "tooltipBgColor", "tooltipTextColor", "bgColor"}) {
        if (obj.contains(key)) {
            uint32_t argb = 0;
            if (parseFlexColorArgb(obj[key], argb))
                obj[key] = argb;
        }
    }
}

uint64_t maxJsonId(const nlohmann::json& graphObj)
{
    uint64_t maxId = 100;
    auto scan = [&](auto&& self, const nlohmann::json& g) -> void {
        if (!g.is_object()) return;
        if (g.contains("nodes") && g["nodes"].is_array()) {
            for (const auto& n : g["nodes"]) {
                maxId = std::max(maxId, n.value<uint64_t>("id", 0));
                if (n.contains("subgraph") && n["subgraph"].is_object())
                    self(self, n["subgraph"]);
            }
        }
        if (g.contains("cables") && g["cables"].is_array()) {
            for (const auto& c : g["cables"])
                maxId = std::max(maxId, c.value<uint64_t>("id", 0));
        }
    };
    scan(scan, graphObj);
    return maxId;
}

bool applyParamUpdateRecursive(nlohmann::json& graphObj, uint64_t targetId, const nlohmann::json& paramsObj)
{
    if (!graphObj.is_object() || !graphObj.contains("nodes") || !graphObj["nodes"].is_array() || !paramsObj.is_object())
        return false;
    bool updated = false;
    for (auto& n : graphObj["nodes"]) {
        if (n.value<uint64_t>("id", 0) == targetId) {
            if (!n.contains("params") || !n["params"].is_object())
                n["params"] = nlohmann::json::object();
            for (auto it = paramsObj.begin(); it != paramsObj.end(); ++it) {
                if (it.value().is_number())
                    n["params"][it.key()] = it.value();
            }
            updated = true;
        }
        if (n.contains("subgraph") && n["subgraph"].is_object()) {
            if (applyParamUpdateRecursive(n["subgraph"], targetId, paramsObj))
                updated = true;
        }
    }
    return updated;
}

std::string toLowerCopy(std::string_view sv)
{
    std::string out(sv);
    for (char& ch : out)
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return out;
}

void applySingleBindingFields(
    nlohmann::json& dstBinding,
    const nlohmann::json& srcObj,
    const std::unordered_map<int64_t, uint64_t>& tempIdMap)
{
    if (!srcObj.is_object())
        return;
    if (!dstBinding.is_object())
        dstBinding = nlohmann::json::object();
    if (srcObj.contains("targetNodeId") && (srcObj["targetNodeId"].is_number_integer() || srcObj["targetNodeId"].is_number_unsigned())) {
        const int64_t raw = srcObj["targetNodeId"].get<int64_t>();
        uint64_t resolved = 0;
        if (auto it = tempIdMap.find(raw); it != tempIdMap.end())
            resolved = it->second;
        else if (raw > 0)
            resolved = static_cast<uint64_t>(raw);
        dstBinding["targetNodeId"] = resolved;
    }
    if (srcObj.contains("targetParamName") && srcObj["targetParamName"].is_string())
        dstBinding["targetParamName"] = srcObj["targetParamName"];
}

void applyBackendWidgetBindings(
    nlohmann::json& preservedScene,
    const nlohmann::json& candidate,
    const std::unordered_map<int64_t, uint64_t>& tempIdMap)
{
    if (!preservedScene.is_object() || !preservedScene.contains("widgets") || !preservedScene["widgets"].is_array()
        || !candidate.is_object())
        return;

    auto processBindingEntry = [&](const nlohmann::json& item) {
        if (!item.is_object())
            return;
        const uint64_t wid = item.value<uint64_t>("id", item.value<uint64_t>("widgetId", 0));
        const std::string lbl = toLowerCopy(item.value("label", std::string{}));
        for (auto& bw : preservedScene["widgets"]) {
            if (!bw.is_object()) continue;
            const bool match = (wid != 0 && bw.value<uint64_t>("id", 0) == wid)
                || (!lbl.empty() && toLowerCopy(bw.value("label", std::string{})) == lbl);
            if (!match) continue;

            const nlohmann::json& srcBind = (item.contains("binding") && item["binding"].is_object())
                ? item["binding"] : item;
            applySingleBindingFields(bw["binding"], srcBind, tempIdMap);

            if (item.contains("bindingY") && item["bindingY"].is_object())
                applySingleBindingFields(bw["bindingY"], item["bindingY"], tempIdMap);
            if (item.contains("scopeNodeId")
                && (item["scopeNodeId"].is_number_integer() || item["scopeNodeId"].is_number_unsigned())) {
                const int64_t raw = item["scopeNodeId"].get<int64_t>();
                if (auto it = tempIdMap.find(raw); it != tempIdMap.end())
                    bw["scopeNodeId"] = it->second;
                else if (raw > 0)
                    bw["scopeNodeId"] = static_cast<uint64_t>(raw);
            }
            break;
        }
    };

    if (candidate.contains("widgetBindings") && candidate["widgetBindings"].is_array()) {
        for (const auto& item : candidate["widgetBindings"])
            processBindingEntry(item);
    }
    if (candidate.contains("scene") && candidate["scene"].is_object()) {
        const auto& sc = candidate["scene"];
        if (sc.contains("widgetUpdates") && sc["widgetUpdates"].is_array()) {
            for (const auto& item : sc["widgetUpdates"])
                processBindingEntry(item);
        }
        if (sc.contains("widgets") && sc["widgets"].is_array()) {
            for (const auto& item : sc["widgets"])
                processBindingEntry(item);
        }
    }
}

[[nodiscard]] std::string toLowerAsciiLocal(std::string_view sv)
{
    std::string out(sv);
    for (char& ch : out)
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return out;
}

[[nodiscard]] bool parseHexRgb6(std::string_view sv, size_t pos, uint32_t& outArgb)
{
    if (pos + 6 > sv.size())
        return false;
    uint32_t rgb = 0;
    for (size_t i = 0; i < 6; ++i) {
        const unsigned char c = static_cast<unsigned char>(sv[pos + i]);
        uint32_t d = 0;
        if (c >= '0' && c <= '9') d = static_cast<uint32_t>(c - '0');
        else if (c >= 'a' && c <= 'f') d = 10u + static_cast<uint32_t>(c - 'a');
        else if (c >= 'A' && c <= 'F') d = 10u + static_cast<uint32_t>(c - 'A');
        else return false;
        rgb = (rgb << 4) | d;
    }
    outArgb = 0xFF000000u | rgb;
    return true;
}

[[nodiscard]] float argbLuminance(uint32_t argb) noexcept
{
    const float r = static_cast<float>((argb >> 16) & 0xFFu) / 255.0f;
    const float g = static_cast<float>((argb >> 8) & 0xFFu) / 255.0f;
    const float b = static_cast<float>(argb & 0xFFu) / 255.0f;
    return 0.2126f * r + 0.7152f * g + 0.0722f * b;
}

[[nodiscard]] float argbSaturation(uint32_t argb) noexcept
{
    const float r = static_cast<float>((argb >> 16) & 0xFFu) / 255.0f;
    const float g = static_cast<float>((argb >> 8) & 0xFFu) / 255.0f;
    const float b = static_cast<float>(argb & 0xFFu) / 255.0f;
    const float mx = std::max({r, g, b});
    const float mn = std::min({r, g, b});
    return (mx > 1.0e-5f) ? ((mx - mn) / mx) : 0.0f;
}

[[nodiscard]] uint32_t deriveDarkBgFromAccent(uint32_t accentArgb) noexcept
{
    const uint32_t r = static_cast<uint32_t>(std::lround(((accentArgb >> 16) & 0xFFu) * 0.12f));
    const uint32_t g = static_cast<uint32_t>(std::lround(((accentArgb >> 8) & 0xFFu) * 0.12f));
    const uint32_t b = static_cast<uint32_t>(std::lround((accentArgb & 0xFFu) * 0.12f));
    return 0xFF000000u | (std::min<uint32_t>(r, 40u) << 16) | (std::min<uint32_t>(g, 40u) << 8) | std::min<uint32_t>(b, 40u);
}

void applyWidgetUpdateEntry(nlohmann::json& widgetsArr, nlohmann::json wu)
{
    if (!wu.is_object() || !widgetsArr.is_array())
        return;
    normalizeColorFields(wu);
    if (wu.contains("style") && wu["style"].is_object())
        normalizeColorFields(wu["style"]);
    const uint64_t wid = wu.value<uint64_t>("id", 0);
    const std::string wLbl = wu.value("label", "");
    const std::string wLblLow = toLowerAsciiLocal(wLbl);
    const std::string wKind = wu.value("kind", "");

    auto mergeInto = [&](nlohmann::json& bw) {
        for (auto wit = wu.begin(); wit != wu.end(); ++wit) {
            if (wit.key() == "id") continue;
            if (wit.key() == "widgetStyle" && wit.value().is_string()) {
                if (!bw.contains("style") || !bw["style"].is_object())
                    bw["style"] = nlohmann::json::object();
                bw["style"]["widgetStyle"] = wit.value();
            } else {
                bw[wit.key()] = wit.value();
            }
        }
    };

    for (auto& bw : widgetsArr) {
        if (!bw.is_object()) continue;
        const uint64_t bwid = bw.value<uint64_t>("id", 0);
        if (wid != 0 && bwid == wid) {
            mergeInto(bw);
            return;
        }
    }
    if (!wLblLow.empty()) {
        for (auto& bw : widgetsArr) {
            if (!bw.is_object()) continue;
            if (toLowerAsciiLocal(bw.value("label", "")) == wLblLow) {
                mergeInto(bw);
                return;
            }
        }
    }
    if (wKind == "LevelMeter" || wKind == "AnalogVuDual") {
        for (auto& bw : widgetsArr) {
            if (!bw.is_object()) continue;
            const std::string bk = bw.value("kind", "");
            if (bk == "AnalogVuDual" || bk == "LevelMeter") {
                mergeInto(bw);
                return;
            }
        }
    }
}

nlohmann::json mergeCandidateDeltaIntoPatchJson(
    const PatchDocument& targetDoc,
    const nlohmann::json& delta,
    AssistEditScope scope,
    std::unordered_map<int64_t, uint64_t>* outTempIdMap = nullptr,
    std::string_view promptLabel = {})
{
    nlohmann::json base = targetDoc.toJson();
    if (delta.contains("meta") && delta["meta"].is_object()) {
        for (auto it = delta["meta"].begin(); it != delta["meta"].end(); ++it)
            base["meta"][it.key()] = it.value();
    }

    auto& baseGraph = base["graph"];
    if (!baseGraph.is_object())
        baseGraph = {{"nodes", nlohmann::json::array()}, {"cables", nlohmann::json::array()}};

    // In BackendDspOnly, allow replacing graph directly while keeping Scene 100% locked.
    if (scope == AssistEditScope::BackendDspOnly && delta.contains("graph") && delta["graph"].is_object()
        && delta["graph"].contains("nodes") && delta["graph"]["nodes"].is_array()) {
        baseGraph = delta["graph"];
    }

    // 1. Optional node removal (and dependent cables) — forbidden in UiAndShaderOnly;
    // mass deletion (>50% of >=4 nodes) blocked in ModifyCurrent unless explicitly requested.
    if (scope != AssistEditScope::UiAndShaderOnly
        && delta.contains("removeNodeIds") && delta["removeNodeIds"].is_array() && !delta["removeNodeIds"].empty()) {
        std::unordered_set<uint64_t> dropIds;
        for (const auto& idv : delta["removeNodeIds"]) {
            if (idv.is_number_unsigned() || idv.is_number_integer())
                dropIds.insert(idv.get<uint64_t>());
        }
        const size_t curCount = (baseGraph.contains("nodes") && baseGraph["nodes"].is_array())
            ? baseGraph["nodes"].size() : 0u;
        const bool blockMassDelete = (scope == AssistEditScope::ModifyCurrent)
            && curCount >= 4u
            && (dropIds.size() * 2u > curCount)
            && !AiGenerationPolicy::promptRequestsDestructiveClear(promptLabel);
        if (!blockMassDelete) {
            if (baseGraph.contains("nodes") && baseGraph["nodes"].is_array()) {
                nlohmann::json kept = nlohmann::json::array();
                for (auto& n : baseGraph["nodes"]) {
                    if (!dropIds.contains(n.value<uint64_t>("id", 0)))
                        kept.push_back(std::move(n));
                }
                baseGraph["nodes"] = std::move(kept);
            }
            if (baseGraph.contains("cables") && baseGraph["cables"].is_array()) {
                nlohmann::json keptC = nlohmann::json::array();
                for (auto& c : baseGraph["cables"]) {
                    const uint64_t sId = c.value<uint64_t>("srcNodeId", 0);
                    const uint64_t dId = c.value<uint64_t>("dstNodeId", 0);
                    if (!dropIds.contains(sId) && !dropIds.contains(dId))
                        keptC.push_back(std::move(c));
                }
                baseGraph["cables"] = std::move(keptC);
            }
        }
    }

    // 2. Targeted parameter updates — forbidden in UiAndShaderOnly
    if (scope != AssistEditScope::UiAndShaderOnly && delta.contains("paramUpdates")) {
        const auto& pu = delta["paramUpdates"];
        if (pu.is_array()) {
            for (const auto& item : pu) {
                if (!item.is_object()) continue;
                const uint64_t nid = item.value<uint64_t>("nodeId", item.value<uint64_t>("id", 0));
                if (nid != 0 && item.contains("params"))
                    applyParamUpdateRecursive(baseGraph, nid, item["params"]);
            }
        } else if (pu.is_object()) {
            for (auto it = pu.begin(); it != pu.end(); ++it) {
                const uint64_t nid = static_cast<uint64_t>(std::strtoull(it.key().c_str(), nullptr, 10));
                if (nid != 0 && it.value().is_object())
                    applyParamUpdateRecursive(baseGraph, nid, it.value());
            }
        }
    }

    // 3. Additive nodes & cables for ModifyCurrent / BackendDspOnly / CreateNew
    std::unordered_map<int64_t, uint64_t> tempIdMap;
    if (scope != AssistEditScope::UiAndShaderOnly) {
        uint64_t nextId = maxJsonId(baseGraph) + 1;
        if (delta.contains("addNodes") && delta["addNodes"].is_array()) {
            for (auto n : delta["addNodes"]) {
                if (!n.is_object()) continue;
                const int64_t rawId = n.value<int64_t>("id", 0);
                uint64_t assigned = (rawId > 0) ? static_cast<uint64_t>(rawId) : nextId++;
                if (rawId <= 0)
                    tempIdMap[rawId] = assigned;
                n["id"] = assigned;
                baseGraph["nodes"].push_back(std::move(n));
            }
        }
        if (delta.contains("addCables") && delta["addCables"].is_array()) {
            for (auto c : delta["addCables"]) {
                if (!c.is_object()) continue;
                if (c.value<int64_t>("id", 0) <= 0)
                    c["id"] = nextId++;
                const int64_t rs = c.value<int64_t>("srcNodeId", 0);
                const int64_t rd = c.value<int64_t>("dstNodeId", 0);
                if (tempIdMap.contains(rs)) c["srcNodeId"] = tempIdMap[rs];
                if (tempIdMap.contains(rd)) c["dstNodeId"] = tempIdMap[rd];
                baseGraph["cables"].push_back(std::move(c));
            }
        }
    }
    if (outTempIdMap != nullptr)
        *outTempIdMap = tempIdMap;

    // 4. Scene, Shader, WebView2 & Widget updates (STRICTLY LOCKED in BackendDspOnly)
    if (!base.contains("scene") || !base["scene"].is_object())
        base["scene"] = nlohmann::json::object();
    auto& baseScene = base["scene"];

    if (scope == AssistEditScope::BackendDspOnly) {
        applyBackendWidgetBindings(baseScene, delta, tempIdMap);
        return base;
    }

    const bool baseUsesWeb = baseScene.value("useWebViewUi", false);
    const bool allowWebView = baseUsesWeb || AiGenerationPolicy::promptExplicitlyRequestsWebView(promptLabel);
    const uint32_t origBg = baseScene.value<uint32_t>("backgroundColor", 0xff0d1117u);
    const uint32_t origAccent = baseScene.value<uint32_t>("accentColor", 0xff38bdf8u);
    bool strippedSpuriousWebView = false;
    bool suppliedNewCustomShader = false;

    if (delta.contains("scene") && delta["scene"].is_object()) {
        nlohmann::json s = delta["scene"];
        normalizeColorFields(s);
        if (!allowWebView) {
            for (const char* wk : {"webUiHtml", "webUiCss", "webUiJs"}) {
                if (s.contains(wk) && s[wk].is_string() && !s[wk].get<std::string>().empty())
                    strippedSpuriousWebView = true;
                s.erase(wk);
            }
            if (s.contains("useWebViewUi") && s["useWebViewUi"].is_boolean() && s["useWebViewUi"].get<bool>())
                strippedSpuriousWebView = true;
            s.erase("useWebViewUi");
            baseScene["useWebViewUi"] = false;
        }
        if (s.contains("customFragmentShader") && s["customFragmentShader"].is_string()
            && !s["customFragmentShader"].get<std::string>().empty()) {
            suppliedNewCustomShader = true;
        }
        for (auto it = s.begin(); it != s.end(); ++it) {
            if (it.key() == "widgetUpdates" || it.key() == "removeWidgetIds")
                continue;
            if (it.key() == "widgets" && it.value().is_array() && it.value().empty())
                continue; // Do not wipe existing widgets when partial scene omits/empties them accidentally
            if (it.key() == "widgets" && it.value().is_array()) {
                const size_t baseCount = (baseScene.contains("widgets") && baseScene["widgets"].is_array())
                    ? baseScene["widgets"].size() : 0u;
                const bool shrinkGuard = (scope == AssistEditScope::UiAndShaderOnly)
                    && baseCount >= 2u
                    && it.value().size() * 2u < baseCount
                    && !AiGenerationPolicy::promptRequestsDestructiveClear(promptLabel);
                if (shrinkGuard) {
                    for (const auto& wu : it.value())
                        applyWidgetUpdateEntry(baseScene["widgets"], wu);
                } else {
                    nlohmann::json normW = it.value();
                    for (auto& w : normW) {
                        normalizeColorFields(w);
                        if (w.contains("style") && w["style"].is_object())
                            normalizeColorFields(w["style"]);
                    }
                    baseScene["widgets"] = std::move(normW);
                }
            } else {
                baseScene[it.key()] = it.value();
            }
        }
        if (s.contains("removeWidgetIds") && s["removeWidgetIds"].is_array()
            && baseScene.contains("widgets") && baseScene["widgets"].is_array()) {
            std::unordered_set<uint64_t> dropWids;
            for (const auto& idv : s["removeWidgetIds"]) {
                if (idv.is_number_unsigned() || idv.is_number_integer())
                    dropWids.insert(idv.get<uint64_t>());
            }
            if (!dropWids.empty()) {
                nlohmann::json keptW = nlohmann::json::array();
                for (auto& bw : baseScene["widgets"]) {
                    if (!dropWids.contains(bw.value<uint64_t>("id", 0)))
                        keptW.push_back(std::move(bw));
                }
                baseScene["widgets"] = std::move(keptW);
            }
        }
        if (s.contains("widgetUpdates") && s["widgetUpdates"].is_array()
            && baseScene.contains("widgets") && baseScene["widgets"].is_array()) {
            for (const auto& wu : s["widgetUpdates"])
                applyWidgetUpdateEntry(baseScene["widgets"], wu);
        }
    }

    // Top-level convenience keys supported for compact shader / WebView2 responses
    if (delta.contains("customFragmentShader") && delta["customFragmentShader"].is_string()) {
        baseScene["customFragmentShader"] = delta["customFragmentShader"];
        baseScene["gpuShaderEnabled"] = true;
        if (!delta["customFragmentShader"].get<std::string>().empty())
            suppliedNewCustomShader = true;
    } else if (delta.contains("shader") && delta["shader"].is_string()) {
        baseScene["customFragmentShader"] = delta["shader"];
        baseScene["gpuShaderEnabled"] = true;
        if (!delta["shader"].get<std::string>().empty())
            suppliedNewCustomShader = true;
    }
    if (delta.contains("shaderPresetId") && delta["shaderPresetId"].is_string()) {
        baseScene["shaderPresetId"] = delta["shaderPresetId"];
        baseScene["gpuShaderEnabled"] = true;
    }
    if (allowWebView) {
        if (delta.contains("webUiHtml") && delta["webUiHtml"].is_string()) {
            baseScene["webUiHtml"] = delta["webUiHtml"];
            baseScene["useWebViewUi"] = true;
        }
        if (delta.contains("webUiCss") && delta["webUiCss"].is_string())
            baseScene["webUiCss"] = delta["webUiCss"];
        if (delta.contains("webUiJs") && delta["webUiJs"].is_string())
            baseScene["webUiJs"] = delta["webUiJs"];
        if (delta.contains("useWebViewUi") && delta["useWebViewUi"].is_boolean())
            baseScene["useWebViewUi"] = delta["useWebViewUi"];
    } else {
        for (const char* wk : {"webUiHtml", "webUiCss", "webUiJs"}) {
            if (delta.contains(wk) && delta[wk].is_string() && !delta[wk].get<std::string>().empty())
                strippedSpuriousWebView = true;
        }
        if (delta.contains("useWebViewUi") && delta["useWebViewUi"].is_boolean() && delta["useWebViewUi"].get<bool>())
            strippedSpuriousWebView = true;
        baseScene["useWebViewUi"] = false;
    }

    // Top-level color convenience keys
    nlohmann::json topColors = delta;
    normalizeColorFields(topColors);
    for (const char* ck : {"backgroundColor", "accentColor", "plateColor", "textColor", "knobsColor", "dockColor"}) {
        if (topColors.contains(ck) && topColors[ck].is_number_unsigned())
            baseScene[ck] = topColors[ck];
    }

    // Explicit prompt visual rescue for native UiAndShaderOnly edits (prevents stripped WebView stubs
    // or missed meter/theme directives from leaving the user staring at a blank/unchanged panel).
    if (scope == AssistEditScope::UiAndShaderOnly && !promptLabel.empty()) {
        const std::string pLow = toLowerAsciiLocal(promptLabel);
        // 1. Single-meter directive: AnalogVuDual -> LevelMeter
        const bool wantsSingleMeter =
            ((pLow.find("single") != std::string::npos || pLow.find("one ") != std::string::npos)
                && (pLow.find("meter") != std::string::npos || pLow.find("metre") != std::string::npos
                    || pLow.find("vu") != std::string::npos || pLow.find("levelmeter") != std::string::npos))
            || (pLow.find("replace") != std::string::npos
                && (pLow.find("analogvudual") != std::string::npos || pLow.find("levelmeter") != std::string::npos));
        if (wantsSingleMeter && baseScene.contains("widgets") && baseScene["widgets"].is_array()) {
            const std::string targetStyle =
                (pLow.find("seg_led") != std::string::npos || pLow.find("led") != std::string::npos)
                    ? std::string("seg_led")
                    : ((pLow.find("needle") != std::string::npos || pLow.find("vu") != std::string::npos
                        || pLow.find("analog") != std::string::npos)
                        ? std::string("needle_vu")
                        : std::string{});
            bool convertedAny = false;
            for (auto& bw : baseScene["widgets"]) {
                if (!bw.is_object()) continue;
                const std::string bwKind = bw.value("kind", "");
                const std::string existingStyle = (bw.contains("style") && bw["style"].is_object())
                    ? bw["style"].value("widgetStyle", "")
                    : std::string{};
                if (bwKind == "AnalogVuDual"
                    || (bwKind == "LevelMeter" && !targetStyle.empty() && existingStyle.empty()))
                {
                    bw["kind"] = "LevelMeter";
                    if (!targetStyle.empty()) {
                        if (!bw.contains("style") || !bw["style"].is_object())
                            bw["style"] = nlohmann::json::object();
                        bw["style"]["widgetStyle"] = targetStyle;
                    }
                    convertedAny = true;
                }
            }
            if (convertedAny && !targetStyle.empty())
                baseScene["meterStyle"] = targetStyle;
        }

        // 2. Explicit theme color directive if model missed accentColor (e.g. buried it in stripped CSS)
        const uint32_t curAccent = baseScene.value<uint32_t>("accentColor", origAccent);
        const uint32_t curBg = baseScene.value<uint32_t>("backgroundColor", origBg);
        if (curAccent == origAccent) {
            std::vector<uint32_t> hexColors;
            for (size_t i = 0; i < promptLabel.size(); ++i) {
                if (promptLabel[i] == '#') {
                    uint32_t argb = 0;
                    if (parseHexRgb6(promptLabel, i + 1, argb)) {
                        hexColors.push_back(argb);
                        i += 6;
                    }
                }
            }
            if (!hexColors.empty()) {
                uint32_t bestAcc = hexColors.front();
                float bestAccScore = argbLuminance(bestAcc) + argbSaturation(bestAcc) * 0.6f;
                uint32_t bestBg = hexColors.front();
                float minLum = argbLuminance(bestBg);
                for (uint32_t c : hexColors) {
                    const float sc = argbLuminance(c) + argbSaturation(c) * 0.6f;
                    if (sc > bestAccScore) {
                        bestAccScore = sc;
                        bestAcc = c;
                    }
                    const float lm = argbLuminance(c);
                    if (lm < minLum) {
                        minLum = lm;
                        bestBg = c;
                    }
                }
                baseScene["accentColor"] = bestAcc;
                if (curBg == origBg) {
                    baseScene["backgroundColor"] = (hexColors.size() >= 2 && bestBg != bestAcc)
                        ? bestBg
                        : deriveDarkBgFromAccent(bestAcc);
                }
            } else if (strippedSpuriousWebView) {
                uint32_t wordAcc = 0, wordBg = 0;
                if (pLow.find("emerald") != std::string::npos || pLow.find("green") != std::string::npos) {
                    wordAcc = 0xff10b981u; wordBg = 0xff07130eu;
                } else if (pLow.find("purple") != std::string::npos || pLow.find("violet") != std::string::npos) {
                    wordAcc = 0xffa855f7u; wordBg = 0xff0c0818u;
                } else if (pLow.find("amber") != std::string::npos || pLow.find("gold") != std::string::npos) {
                    wordAcc = 0xfff59e0bu; wordBg = 0xff141008u;
                } else if (pLow.find("red") != std::string::npos || pLow.find("crimson") != std::string::npos) {
                    wordAcc = 0xffef4444u; wordBg = 0xff14080au;
                } else if (pLow.find("blue") != std::string::npos || pLow.find("cyan") != std::string::npos) {
                    wordAcc = 0xff38bdf8u; wordBg = 0xff081018u;
                }
                if (wordAcc != 0) {
                    baseScene["accentColor"] = wordAcc;
                    if (curBg == origBg)
                        baseScene["backgroundColor"] = wordBg;
                }
            }
        }

        // 3. Stale hardcoded shader tint guard: if accentColor changed without a new shader,
        // clear any hardcoded non-u_accent custom shader so the new theme color actually shows.
        const uint32_t finalAccent = baseScene.value<uint32_t>("accentColor", origAccent);
        if (finalAccent != origAccent && !suppliedNewCustomShader
            && baseScene.contains("customFragmentShader") && baseScene["customFragmentShader"].is_string()) {
            const std::string& oldShader = baseScene["customFragmentShader"].get_ref<const std::string&>();
            if (!oldShader.empty() && oldShader.find("u_accent") == std::string::npos) {
                baseScene["customFragmentShader"] = "";
                baseScene["gpuShaderEnabled"] = true;
                baseScene["shaderPresetId"] = "obsidian_grid";
            }
        }
    }

    return base;
}

} // namespace

nlohmann::json AssistEngine::buildStructuralOutline(const PatchDocument& doc)
{
    auto outlineGraph = [](auto&& self, const PatchDocument& d) -> nlohmann::json {
        nlohmann::json nodesArr = nlohmann::json::array();
        for (const auto& n : d.nodes()) {
            nlohmann::json jn = {
                {"id", n.id},
                {"typeId", n.typeId},
                {"label", n.label},
                {"bypassed", n.bypassed},
                {"params", n.params}
            };
            std::string src;
            if (n.state.is_object()) {
                if (n.state.contains("source") && n.state["source"].is_string()) src = n.state["source"].get<std::string>();
                else if (n.state.contains("code") && n.state["code"].is_string()) src = n.state["code"].get<std::string>();
            }
            if (src.empty() && n.processor && !n.processor->getProgramSource().empty())
                src = std::string(n.processor->getProgramSource());
            if (!src.empty()) {
                if (src.size() > 1600) src.resize(1600);
                jn["source"] = std::move(src);
            }
            if (n.subgraph)
                jn["subgraph"] = self(self, *n.subgraph);
            nodesArr.push_back(std::move(jn));
        }

        nlohmann::json cablesArr = nlohmann::json::array();
        for (const auto& c : d.cables()) {
            cablesArr.push_back({
                {"id", c.id},
                {"signalType", static_cast<int>(c.signalType)},
                {"srcNodeId", c.srcNodeId}, {"srcPort", c.srcPort},
                {"dstNodeId", c.dstNodeId}, {"dstPort", c.dstPort}
            });
        }
        return nlohmann::json{{"nodes", std::move(nodesArr)}, {"cables", std::move(cablesArr)}};
    };

    const auto rootGraph = outlineGraph(outlineGraph, doc);

    nlohmann::json widgetsArr = nlohmann::json::array();
    for (const auto& w : doc.scene().widgets) {
        widgetsArr.push_back({
            {"id", w.id},
            {"kind", widgetKindToStr(w.kind)},
            {"label", w.label},
            {"targetNodeId", w.binding.targetNodeId},
            {"targetParamName", w.binding.targetParamName},
            {"dawSlotIndex", w.binding.dawSlotIndex}
        });
    }

    nlohmann::json out = {
        {"name", doc.name()},
        {"author", doc.meta().author},
        {"role", doc.meta().pluginRole},
        {"nodeCount", doc.nodes().size()},
        {"cableCount", doc.cables().size()},
        {"widgetCount", doc.scene().widgets.size()},
        {"statesCount", doc.scene().states.size()},
        {"panelTitle", doc.scene().panelTitle},
        {"lookMode", doc.scene().lookMode},
        {"knobStyle", doc.scene().knobStyle},
        {"meterStyle", doc.scene().meterStyle},
        {"fontName", doc.scene().fontName},
        {"hasWoodCheeks", doc.scene().hasWoodCheeks},
        {"backgroundColor", doc.scene().backgroundColor},
        {"accentColor", doc.scene().accentColor},
        {"nodes", rootGraph["nodes"]},
        {"cables", rootGraph["cables"]},
        {"widgets", std::move(widgetsArr)}
    };
    if (!doc.scene().customFragmentShader.empty())
        out["customFragmentShader"] = doc.scene().customFragmentShader.substr(0, 1600);
    return out;
}

nlohmann::json AssistEngine::buildPromptContextSlice(const PatchDocument& doc, AssistEditScope scope)
{
    if (scope == AssistEditScope::CreateNew) {
        return {
            {"mode", "create"},
            {"role", doc.meta().pluginRole}
        };
    }

    if (scope == AssistEditScope::UiAndShaderOnly) {
        const auto& sc = doc.scene();
        nlohmann::json widgetsArr = nlohmann::json::array();
        for (const auto& w : sc.widgets) {
            widgetsArr.push_back({
                {"id", w.id},
                {"kind", widgetKindToStr(w.kind)},
                {"label", w.label},
                {"bounds", {w.x, w.y, w.w, w.h}},
                {"targetNodeId", w.binding.targetNodeId},
                {"targetParamName", w.binding.targetParamName}
            });
        }
        nlohmann::json bindableArr = nlohmann::json::array();
        for (const auto& n : doc.nodes()) {
            if (n.params.empty()) continue;
            nlohmann::json pKeys = nlohmann::json::array();
            for (const auto& kv : n.params)
                pKeys.push_back(kv.first);
            bindableArr.push_back({
                {"nodeId", n.id},
                {"typeId", n.typeId},
                {"label", n.label},
                {"params", std::move(pKeys)}
            });
        }
        nlohmann::json sceneSlice = {
            {"width", sc.width},
            {"height", sc.height},
            {"panelTitle", sc.panelTitle},
            {"lookMode", sc.lookMode},
            {"knobStyle", sc.knobStyle},
            {"meterStyle", sc.meterStyle},
            {"fontName", sc.fontName},
            {"backgroundColor", sc.backgroundColor},
            {"accentColor", sc.accentColor},
            {"plateColor", sc.plateColor},
            {"textColor", sc.textColor},
            {"knobsColor", sc.knobsColor},
            {"hasWoodCheeks", sc.hasWoodCheeks},
            {"gpuShaderEnabled", sc.gpuShaderEnabled},
            {"shaderPresetId", sc.shaderPresetId},
            {"useWebViewUi", sc.useWebViewUi},
            {"widgets", std::move(widgetsArr)}
        };
        if (!sc.customFragmentShader.empty())
            sceneSlice["customFragmentShader"] = sc.customFragmentShader.substr(0, 3200);
        if (!sc.webUiHtml.empty())
            sceneSlice["webUiHtml"] = sc.webUiHtml.substr(0, 3200);
        if (!sc.webUiCss.empty())
            sceneSlice["webUiCss"] = sc.webUiCss.substr(0, 2400);
        if (!sc.webUiJs.empty())
            sceneSlice["webUiJs"] = sc.webUiJs.substr(0, 2400);

        return {
            {"mode", "ui_and_shader"},
            {"name", doc.name()},
            {"role", doc.meta().pluginRole},
            {"scene", std::move(sceneSlice)},
            {"bindableParams", std::move(bindableArr)}
        };
    }

    if (scope == AssistEditScope::BackendDspOnly) {
        auto out = buildStructuralOutline(doc);
        out["mode"] = "backend_dsp_only";
        out["uiLocked"] = true;
        out.erase("customFragmentShader");
        out.erase("lookMode");
        out.erase("knobStyle");
        out.erase("meterStyle");
        out.erase("fontName");
        out.erase("hasWoodCheeks");
        out.erase("backgroundColor");
        out.erase("accentColor");
        nlohmann::json uiControls = nlohmann::json::array();
        for (const auto& w : doc.scene().widgets) {
            uiControls.push_back({
                {"id", w.id},
                {"kind", widgetKindToStr(w.kind)},
                {"label", w.label},
                {"minVal", w.binding.minValue},
                {"maxVal", w.binding.maxValue},
                {"targetNodeId", w.binding.targetNodeId},
                {"targetParamName", w.binding.targetParamName}
            });
        }
        out["uiControls"] = std::move(uiControls);
        return out;
    }

    auto out = buildStructuralOutline(doc);
    out["mode"] = "modify";
    return out;
}

AssistDiffSummary AssistEngine::computeDiffSummary(
    const PatchDocument& beforeDoc,
    const PatchDocument& afterDoc,
    const nodes::NodeRegistry& /*registry*/)
{
    AssistDiffSummary diff;
    std::unordered_map<uint64_t, const NodeModel*> beforeMap;
    for (const auto& n : beforeDoc.nodes())
        beforeMap[n.id] = &n;
    std::unordered_set<uint64_t> afterIds;
    for (const auto& n : afterDoc.nodes()) {
        afterIds.insert(n.id);
        const auto it = beforeMap.find(n.id);
        if (it == beforeMap.end()) {
            ++diff.nodesAdded;
            diff.highlights.push_back("+ Node: " + n.typeId);
        } else if (it->second->typeId != n.typeId || it->second->params != n.params || it->second->bypassed != n.bypassed) {
            ++diff.nodesModified;
        }
    }
    for (const auto& n : beforeDoc.nodes()) {
        if (!afterIds.contains(n.id))
            ++diff.nodesRemoved;
    }

    if (afterDoc.cables().size() > beforeDoc.cables().size())
        diff.cablesAdded = afterDoc.cables().size() - beforeDoc.cables().size();
    if (afterDoc.scene().widgets.size() > beforeDoc.scene().widgets.size())
        diff.widgetsAdded = afterDoc.scene().widgets.size() - beforeDoc.scene().widgets.size();

    diff.widgetsStyled = afterDoc.scene().widgets.size();
    return diff;
}

namespace {

struct Rect2D {
    float x = 0.0f;
    float y = 0.0f;
    float w = 0.0f;
    float h = 0.0f;
};

bool rectsOverlap(const Rect2D& a, const Rect2D& b, float pad) noexcept
{
    return !(a.x + a.w + pad <= b.x
             || b.x + b.w + pad <= a.x
             || a.y + a.h + pad <= b.y
             || b.y + b.h + pad <= a.y);
}

bool isDecorativeOrBackdropWidget(const SceneWidgetModel& w, float panelArea) noexcept
{
    if (w.kind == SceneWidgetKind::Shape
        || w.kind == SceneWidgetKind::PolygonShadow
        || w.kind == SceneWidgetKind::Image
        || w.kind == SceneWidgetKind::Label)
    {
        return true;
    }
    if (w.kind == SceneWidgetKind::RackCanvas
        || w.kind == SceneWidgetKind::ShaderViewport
        || w.kind == SceneWidgetKind::Viewport3D
        || w.kind == SceneWidgetKind::ScriptCanvas)
    {
        return (w.w * w.h) >= (panelArea * 0.55f);
    }
    return false;
}

/**
 * Repairs LLM-hallucinated widget collisions and floating mid-panel keyboards on
 * full-panel generations without shifting controls in already-clean layouts.
 */
void reflowMisplacedSceneWidgetsAndBounds(SceneModel& sc)
{
    if (sc.widgets.empty())
        return;

    const float marginX = sc.hasWoodCheeks ? 22.0f : 18.0f;
    float panelW = std::clamp(std::max(sc.width, 920.0f), 600.0f, 2400.0f);
    const float initArea = panelW * std::max(sc.height, 520.0f);

    std::vector<size_t> kbIndices;
    std::vector<size_t> ctrlIndices;
    for (size_t i = 0; i < sc.widgets.size(); ++i) {
        auto& w = sc.widgets[i];
        if (!w.visible)
            continue;
        if (w.kind == SceneWidgetKind::Keyboard) {
            kbIndices.push_back(i);
        } else if (!isDecorativeOrBackdropWidget(w, initArea)) {
            w.x = std::max(marginX, w.x);
            w.y = std::max(14.0f, w.y);
            w.w = std::clamp(w.w, 28.0f, std::max(32.0f, panelW - marginX * 2.0f));
            ctrlIndices.push_back(i);
        }
    }

    // Determine whether any Keyboard overlaps an interactive control or sits badly clipped
    std::vector<bool> kbNeedsBottomSnap(kbIndices.size(), false);
    for (size_t ki = 0; ki < kbIndices.size(); ++ki) {
        const auto& kb = sc.widgets[kbIndices[ki]];
        const Rect2D kbRect{kb.x, kb.y, kb.w, kb.h};
        if (kb.x < marginX - 4.0f || kb.y < 14.0f) {
            kbNeedsBottomSnap[ki] = true;
            continue;
        }
        for (const size_t ci : ctrlIndices) {
            const auto& c = sc.widgets[ci];
            if (rectsOverlap(kbRect, {c.x, c.y, c.w, c.h}, -1.5f)) {
                kbNeedsBottomSnap[ki] = true;
                break;
            }
        }
    }

    // Reserve fixed non-colliding Keyboards (e.g. beside Pitch/Mod wheels) before placing controls
    std::vector<Rect2D> placedRects;
    placedRects.reserve(ctrlIndices.size() + kbIndices.size());
    for (size_t ki = 0; ki < kbIndices.size(); ++ki) {
        if (!kbNeedsBottomSnap[ki]) {
            const auto& kb = sc.widgets[kbIndices[ki]];
            placedRects.push_back({kb.x, kb.y, kb.w, kb.h});
        }
    }

    // De-overlap interactive controls only when an actual collision exists
    const float searchMaxW = std::max(panelW, 1180.0f);
    for (const size_t ci : ctrlIndices) {
        auto& c = sc.widgets[ci];
        Rect2D cur{c.x, c.y, c.w, c.h};
        bool collides = false;
        for (const auto& pr : placedRects) {
            if (rectsOverlap(cur, pr, -1.5f)) {
                collides = true;
                break;
            }
        }
        if (collides) {
            const float origX = c.x;
            const float origY = c.y;
            float bestX = origX;
            float bestY = origY;
            float bestScore = 1.0e18f;
            bool found = false;

            const float xLimit = std::max(marginX, searchMaxW - marginX - c.w);
            for (float cy = 16.0f; cy <= 920.0f; cy += 20.0f) {
                for (float cx = marginX; cx <= xLimit; cx += 16.0f) {
                    const Rect2D cand{cx, cy, c.w, c.h};
                    bool hit = false;
                    for (const auto& pr : placedRects) {
                        if (rectsOverlap(cand, pr, 8.0f)) {
                            hit = true;
                            break;
                        }
                    }
                    if (!hit) {
                        const float dx = cx - origX;
                        const float dy = cy - origY;
                        const float score = dx * dx + 1.6f * dy * dy + (cx > panelW - marginX - c.w ? 250000.0f : 0.0f);
                        if (score < bestScore) {
                            bestScore = score;
                            bestX = cx;
                            bestY = cy;
                            found = true;
                        }
                    }
                }
                if (found && cy > origY + 180.0f)
                    break;
            }
            if (found) {
                c.x = bestX;
                c.y = bestY;
                cur = {c.x, c.y, c.w, c.h};
            }
        }
        placedRects.push_back(cur);
    }

    // Snap colliding/misplaced Keyboards cleanly into an aligned bottom deck
    float maxCtrlBottom = 380.0f;
    float maxCtrlRight = 0.0f;
    for (const size_t ci : ctrlIndices) {
        const auto& c = sc.widgets[ci];
        maxCtrlBottom = std::max(maxCtrlBottom, c.y + c.h);
        maxCtrlRight = std::max(maxCtrlRight, c.x + c.w);
    }
    for (size_t ki = 0; ki < kbIndices.size(); ++ki) {
        auto& kb = sc.widgets[kbIndices[ki]];
        if (kbNeedsBottomSnap[ki]) {
            const float targetW = std::max({884.0f, panelW - marginX * 2.0f, maxCtrlRight - marginX});
            kb.x = marginX;
            kb.y = std::max(396.0f, maxCtrlBottom + 14.0f);
            kb.w = targetW;
            kb.h = std::clamp(kb.h, 88.0f, 110.0f);
            maxCtrlBottom = std::max(maxCtrlBottom, kb.y + kb.h);
        }
    }

    float maxRight = 0.0f;
    float maxBottom = 0.0f;
    for (const auto& w : sc.widgets) {
        maxRight = std::max(maxRight, w.x + w.w);
        maxBottom = std::max(maxBottom, w.y + w.h);
    }
    sc.width = std::clamp(std::max({sc.width, 920.0f, maxRight + marginX}), 600.0f, 2400.0f);
    sc.height = std::clamp(std::max({sc.height, 520.0f, maxBottom + 16.0f}), 320.0f, 1600.0f);

    float minKbY = sc.height;
    for (const size_t ki : kbIndices)
        minKbY = std::min(minKbY, sc.widgets[ki].y);
    for (auto& w : sc.widgets) {
        if (w.kind == SceneWidgetKind::Shape && w.x <= 26.0f && w.y <= 26.0f && w.w >= 400.0f && w.h >= 200.0f) {
            w.w = std::max(w.w, sc.width - w.x * 2.0f);
            if (!kbIndices.empty() && minKbY >= 340.0f && w.y + w.h > minKbY - 4.0f && w.h < 430.0f)
                w.h = std::max(200.0f, (minKbY - 8.0f) - w.y);
        } else if (w.kind == SceneWidgetKind::Keyboard && w.x <= 26.0f && w.y >= 320.0f && w.w >= 400.0f) {
            w.w = std::max(w.w, sc.width - w.x * 2.0f);
        }
    }
}

void coerceExpectedStringFields(nlohmann::json& obj, std::initializer_list<const char*> keys)
{
    if (!obj.is_object())
        return;
    for (const char* k : keys) {
        if (!obj.contains(k))
            continue;
        const auto& v = obj[k];
        if (v.is_string())
            continue;
        if (v.is_number_integer())
            obj[k] = std::to_string(v.get<int64_t>());
        else if (v.is_number_unsigned())
            obj[k] = std::to_string(v.get<uint64_t>());
        else if (v.is_number_float())
            obj[k] = std::to_string(v.get<double>());
        else if (v.is_boolean())
            obj[k] = v.get<bool>() ? "true" : "false";
        else
            obj.erase(k);
    }
}

bool parseFlexBool(const nlohmann::json& v, bool& outVal)
{
    if (v.is_boolean()) {
        outVal = v.get<bool>();
        return true;
    }
    if (v.is_number_integer()) {
        outVal = (v.get<int64_t>() != 0);
        return true;
    }
    if (v.is_number_unsigned()) {
        outVal = (v.get<uint64_t>() != 0);
        return true;
    }
    if (v.is_number_float()) {
        const double d = v.get<double>();
        if (!std::isfinite(d))
            return false;
        outVal = (std::abs(d) > 1e-6);
        return true;
    }
    if (v.is_string()) {
        std::string s = v.get<std::string>();
        while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.erase(s.begin());
        while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
        std::transform(s.begin(), s.end(), s.begin(),
                       [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
        if (s == "true" || s == "1" || s == "yes" || s == "on") {
            outVal = true;
            return true;
        }
        if (s == "false" || s == "0" || s == "no" || s == "off") {
            outVal = false;
            return true;
        }
    }
    return false;
}

bool jsonBoolFlag(const nlohmann::json& obj, const char* key, bool fallback)
{
    if (!obj.is_object() || !obj.contains(key))
        return fallback;
    bool parsed = fallback;
    return parseFlexBool(obj[key], parsed) ? parsed : fallback;
}

void coerceExpectedBoolFields(nlohmann::json& obj, std::initializer_list<const char*> keys)
{
    if (!obj.is_object())
        return;
    for (const char* k : keys) {
        if (!obj.contains(k))
            continue;
        auto& v = obj[k];
        if (v.is_boolean())
            continue;
        bool parsed = false;
        if (parseFlexBool(v, parsed))
            obj[k] = parsed;
        else
            obj.erase(k);
    }
}

bool parseFlexNumber(const std::string& raw, nlohmann::json& outJson)
{
    std::string s = raw;
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.erase(s.begin());
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
    if (s.empty())
        return false;

    const bool hasFloatHint = (s.find('.') != std::string::npos || s.find('e') != std::string::npos || s.find('E') != std::string::npos);
    if (!hasFloatHint) {
        try {
            size_t pos = 0;
            const int64_t iv = std::stoll(s, &pos);
            if (pos == s.size()) {
                outJson = iv;
                return true;
            }
        } catch (...) {
            // Fall through to double parsing
        }
    }
    try {
        size_t pos = 0;
        const double dv = std::stod(s, &pos);
        if (pos == s.size() && std::isfinite(dv)) {
            outJson = dv;
            return true;
        }
    } catch (...) {
        return false;
    }
    return false;
}

void coerceExpectedNumberFields(nlohmann::json& obj, std::initializer_list<const char*> keys)
{
    if (!obj.is_object())
        return;
    for (const char* k : keys) {
        if (!obj.contains(k))
            continue;
        const auto& v = obj[k];
        if (v.is_number())
            continue;
        if (v.is_boolean()) {
            obj[k] = v.get<bool>() ? 1.0 : 0.0;
        } else if (v.is_string()) {
            nlohmann::json parsed;
            if (parseFlexNumber(v.get<std::string>(), parsed))
                obj[k] = parsed;
            else
                obj.erase(k);
        } else {
            obj.erase(k);
        }
    }
}

void sanitizeCandidateSceneAndGraphFields(nlohmann::json& docObj)
{
    if (!docObj.is_object())
        return;

    if (docObj.contains("meta") && docObj["meta"].is_object())
        coerceExpectedStringFields(docObj["meta"], {"patchId", "name", "author", "category", "pluginRole"});

    if (docObj.contains("exportConfig") && docObj["exportConfig"].is_object()) {
        auto& ec = docObj["exportConfig"];
        coerceExpectedBoolFields(ec, {
            "isSynth", "needsMidiInput", "needsMidiOutput", "isMidiEffect",
            "supportsMidi2", "auxOutputStereoFallback", "exposeHqOversamplingHeader", "enableAra2"
        });
        if (ec.contains("installerConfig") && ec["installerConfig"].is_object())
            coerceExpectedBoolFields(ec["installerConfig"], {"generateIss", "buildSetupExe"});
        if (ec.contains("signingConfig") && ec["signingConfig"].is_object())
            coerceExpectedBoolFields(ec["signingConfig"], {"enabled"});
    }

    if (docObj.contains("scene") && docObj["scene"].is_object()) {
        auto& sc = docObj["scene"];
        normalizeColorFields(sc);
        coerceExpectedStringFields(sc, {
            "panelTitle", "skin", "shaderPresetId", "customFragmentShader", "backgroundImagePath",
            "deviceId", "activeDevicePresetName", "activeDevicePresetCategory", "fontName",
            "customFontName", "customFontDataBase64", "lookMode", "layoutStyle", "headerStyle",
            "knobStyle", "sliderStyle", "toggleStyle", "keyboardStyle", "meterStyle",
            "dockPosition", "webUiHtml", "webUiCss", "webUiJs", "backgroundImageDataBase64"
        });
        coerceExpectedBoolFields(sc, {
            "snapToGrid", "panelLocked", "gridInFront", "gpuShaderEnabled", "morphLockPositions",
            "showSectionPlates", "hasWoodCheeks", "noSectionBadges", "singleAccentOnly",
            "uppercaseLabels", "cornerScrews", "bevelChrome", "useWebViewUi"
        });
        coerceExpectedNumberFields(sc, {
            "width", "height", "gridSize", "cableAlpha", "backgroundImageMode",
            "activeStateIndex", "morphPadX", "morphPadY", "borderRadiusPx",
            "borderOpacity", "letterTracking", "dockSizePx"
        });
        if (sc.contains("widgets") && sc["widgets"].is_array()) {
            for (auto& w : sc["widgets"]) {
                if (!w.is_object())
                    continue;
                coerceExpectedStringFields(w, {"kind", "label", "tooltip", "imagePath"});
                coerceExpectedBoolFields(w, {"filmstripHorizontal"});
                coerceExpectedNumberFields(w, {"id", "scopeNodeId", "appearanceNodeId", "parentWidgetId", "filmstripFrames"});
                if (w.contains("bounds") && w["bounds"].is_object())
                    coerceExpectedNumberFields(w["bounds"], {"x", "y", "w", "h"});
                if (w.contains("layer") && w["layer"].is_object()) {
                    coerceExpectedBoolFields(w["layer"], {"visible", "locked"});
                    coerceExpectedNumberFields(w["layer"], {"parentGroupId"});
                }
                if (w.contains("knobMod") && w["knobMod"].is_object()) {
                    coerceExpectedBoolFields(w["knobMod"], {"modulationDisplay", "relativeDepth", "rangeWhileMoving"});
                    coerceExpectedNumberFields(w["knobMod"], {"modAmount"});
                }
                if (w.contains("jack") && w["jack"].is_object()) {
                    coerceExpectedBoolFields(w["jack"], {"isOutput", "multipleCables", "normalledCv"});
                    coerceExpectedNumberFields(w["jack"], {"signalType", "cableAlpha", "connAlpha"});
                }
                if (w.contains("style") && w["style"].is_object()) {
                    normalizeColorFields(w["style"]);
                    coerceExpectedStringFields(w["style"], {
                        "tabLabels", "widgetStyle", "itemsList", "shaderPresetId",
                        "customFragmentShader", "stepperFormat", "pickParamName"
                    });
                    coerceExpectedBoolFields(w["style"], {"snapGrid"});
                    coerceExpectedNumberFields(w["style"], {
                        "fontSize", "cornerRadius", "shadowBlur", "gridDiv", "tabGroupIndex",
                        "tabPageIndex", "tabOrder", "stepCount", "ringCount", "pickParamNodeId"
                    });
                }
                if (w.contains("shape") && w["shape"].is_object()) {
                    coerceExpectedNumberFields(w["shape"], {
                        "shapeType", "polygonSides", "strokeWidth", "arcStartDeg",
                        "arcEndDeg", "shadowOffsetX", "shadowOffsetY"
                    });
                }
                for (const char* bk : {"binding", "bindingY"}) {
                    if (w.contains(bk) && w[bk].is_object()) {
                        coerceExpectedStringFields(w[bk], {
                            "targetParamName", "exposedParamId", "unit", "prefix", "suffix", "choiceLabels"
                        });
                        coerceExpectedBoolFields(w[bk], {"polyModulatable"});
                        coerceExpectedNumberFields(w[bk], {
                            "targetNodeId", "min", "max", "defaultValue", "default", "skew", "dawSlot"
                        });
                    }
                }
            }
        }
        if (sc.contains("layerGroups") && sc["layerGroups"].is_array()) {
            for (auto& lg : sc["layerGroups"]) {
                if (!lg.is_object())
                    continue;
                coerceExpectedBoolFields(lg, {"visible", "locked"});
                coerceExpectedNumberFields(lg, {"id", "parentGroupId"});
                if (lg.contains("bounds") && lg["bounds"].is_object())
                    coerceExpectedNumberFields(lg["bounds"], {"x", "y", "w", "h"});
            }
        }
    }

    auto sanitizeGraph = [&](auto& self, nlohmann::json& g) -> void {
        if (!g.is_object())
            return;
        coerceExpectedNumberFields(g, {"masterAudioOutNodeId"});
        if (g.contains("nodes") && g["nodes"].is_array()) {
            for (auto& n : g["nodes"]) {
                if (!n.is_object())
                    continue;
                coerceExpectedStringFields(n, {"typeId", "label"});
                coerceExpectedBoolFields(n, {"bypassed", "hiddenUnconnected"});
                coerceExpectedNumberFields(n, {"id", "viewMode", "customHeight"});
                if (n.contains("pos") && n["pos"].is_object())
                    coerceExpectedNumberFields(n["pos"], {"x", "y"});
                if (n.contains("params") && n["params"].is_object()) {
                    std::vector<std::string> badParamKeys;
                    for (auto it = n["params"].begin(); it != n["params"].end(); ++it) {
                        if (it.value().is_number())
                            continue;
                        if (it.value().is_boolean()) {
                            it.value() = it.value().get<bool>() ? 1.0 : 0.0;
                            continue;
                        }
                        if (it.value().is_string()) {
                            nlohmann::json parsed;
                            if (parseFlexNumber(it.value().get<std::string>(), parsed)) {
                                it.value() = parsed.get<double>();
                                continue;
                            }
                        }
                        badParamKeys.push_back(it.key());
                    }
                    for (const auto& bk : badParamKeys)
                        n["params"].erase(bk);
                }
                if (n.contains("subgraph") && n["subgraph"].is_object())
                    self(self, n["subgraph"]);
            }
        }
        if (g.contains("cables") && g["cables"].is_array()) {
            for (auto& c : g["cables"]) {
                if (c.is_object()) {
                    coerceExpectedStringFields(c, {"signalType"});
                    coerceExpectedNumberFields(c, {"id", "srcNodeId", "srcPort", "dstNodeId", "dstPort"});
                }
            }
        }
    };
    if (docObj.contains("graph") && docObj["graph"].is_object())
        sanitizeGraph(sanitizeGraph, docObj["graph"]);
}

} // namespace

AssistTurnRecord AssistEngine::applyExternalPatchJson(
    PatchDocument& targetDoc,
    const nlohmann::json& candidatePatchJson,
    std::string_view promptLabel,
    const AssistExecutionOptions& options,
    const nodes::NodeRegistry& registry)
{
    AssistTurnRecord rec;
    rec.userPrompt = std::string(promptLabel);
    rec.effort = options.effort;
    rec.parsed = parsePrompt(promptLabel, &targetDoc);

    PatchDocument beforeClone;
    beforeClone.fromJson(targetDoc.toJson(), registry);

    if (!candidatePatchJson.is_object()) {
        rec.validation.valid = false;
        rec.summaryMarkdown = "Candidate payload is not a JSON object.";
        return rec;
    }
    if (candidatePatchJson.contains("graph")) {
        const auto& gj = candidatePatchJson["graph"];
        if (!gj.is_object()
            || (gj.contains("nodes") && !gj["nodes"].is_array())
            || (gj.contains("cables") && !gj["cables"].is_array()))
        {
            rec.validation.valid = false;
            rec.validation.diagnostics.push_back({ValidationSeverity::Error, "JSON_SCHEMA", 0, 0, 0, {}, "Invalid graph schema", false});
            rec.summaryMarkdown = "Candidate 'graph' field has invalid schema types.";
            return rec;
        }
    }

    const nlohmann::json beforeJson = beforeClone.toJson();
    PatchDocument candidate;
    std::string parseErr;
    const bool hasFullGraph = candidatePatchJson.is_object()
        && candidatePatchJson.contains("graph") && candidatePatchJson["graph"].is_object()
        && candidatePatchJson["graph"].contains("nodes") && candidatePatchJson["graph"]["nodes"].is_array()
        && !jsonBoolFlag(candidatePatchJson, "partial", false);

    const bool isPartialDelta = !hasFullGraph
        || (options.scope == AssistEditScope::UiAndShaderOnly && !jsonBoolFlag(candidatePatchJson, "replaceAll", false))
        || (options.scope == AssistEditScope::BackendDspOnly);

    if (isPartialDelta) {
        static constexpr const char* kValidDeltaKeys[] = {
            "graph", "meta", "addNodes", "addCables", "removeNodeIds", "paramUpdates",
            "widgetBindings", "scene", "customFragmentShader", "shader", "shaderPresetId",
            "webUiHtml", "webUiCss", "webUiJs", "useWebViewUi", "backgroundColor",
            "accentColor", "plateColor", "textColor", "knobsColor", "dockColor"
        };
        bool hasKnownKey = false;
        for (const char* k : kValidDeltaKeys) {
            if (candidatePatchJson.contains(k)) {
                hasKnownKey = true;
                break;
            }
        }
        if (!hasKnownKey) {
            rec.validation.valid = false;
            rec.summaryMarkdown = "Candidate JSON contained no recognized Plugit patch keys.";
            return rec;
        }
    }

    std::unordered_map<int64_t, uint64_t> tempIdMap;
    nlohmann::json resolvedJson;
    try {
        resolvedJson = isPartialDelta
            ? mergeCandidateDeltaIntoPatchJson(targetDoc, candidatePatchJson, options.scope, &tempIdMap, promptLabel)
            : [&]() {
                  nlohmann::json cp = candidatePatchJson;
                  if (cp.contains("scene") && cp["scene"].is_object())
                      normalizeColorFields(cp["scene"]);
                  return cp;
              }();
    } catch (const std::exception& e) {
        rec.validation.valid = false;
        rec.validation.diagnostics.push_back({ValidationSeverity::Error, "JSON_MERGE", 0, 0, 0, {}, e.what(), false});
        rec.summaryMarkdown = std::string("Candidate JSON merge failed safely: ") + e.what();
        return rec;
    } catch (...) {
        rec.validation.valid = false;
        rec.validation.diagnostics.push_back({ValidationSeverity::Error, "JSON_MERGE", 0, 0, 0, {}, "Unknown merge exception", false});
        rec.summaryMarkdown = "Candidate JSON merge failed safely due to an unexpected error.";
        return rec;
    }

    // Double-lock UI preservation in BackendDspOnly mode (even if candidate contained full scene overrides)
    if (options.scope == AssistEditScope::BackendDspOnly && beforeJson.contains("scene")) {
        resolvedJson["scene"] = beforeJson["scene"];
        applyBackendWidgetBindings(resolvedJson["scene"], candidatePatchJson, tempIdMap);
    }
    // Double-lock Graph preservation in UiAndShaderOnly mode (even if candidate contained graph mutations)
    if (options.scope == AssistEditScope::UiAndShaderOnly && beforeJson.contains("graph")) {
        resolvedJson["graph"] = beforeJson["graph"];
    }

    // Hard Sel-mode isolation lock: unselected widgets/nodes cannot be modified or deleted.
    if (options.restrictToSelection && (!options.selectedNodeIds.empty() || !options.selectedWidgetIds.empty())) {
        if (!options.selectedWidgetIds.empty() && beforeJson.contains("scene") && beforeJson["scene"].is_object()) {
            const std::unordered_set<uint64_t> selW(options.selectedWidgetIds.begin(), options.selectedWidgetIds.end());
            const auto& beforeSc = beforeJson["scene"];
            if (!resolvedJson.contains("scene") || !resolvedJson["scene"].is_object())
                resolvedJson["scene"] = beforeSc;
            auto& outSc = resolvedJson["scene"];
            for (const char* k : {"useWebViewUi", "width", "height"}) {
                if (beforeSc.contains(k))
                    outSc[k] = beforeSc[k];
            }
            std::unordered_map<uint64_t, nlohmann::json> updatedById;
            if (outSc.contains("widgets") && outSc["widgets"].is_array()) {
                for (const auto& wj : outSc["widgets"]) {
                    if (wj.is_object() && wj.contains("id") && wj["id"].is_number_integer() && wj["id"].get<int64_t>() > 0)
                        updatedById[wj["id"].get<uint64_t>()] = wj;
                }
            }
            nlohmann::json lockedWidgets = nlohmann::json::array();
            if (beforeSc.contains("widgets") && beforeSc["widgets"].is_array()) {
                for (const auto& bw : beforeSc["widgets"]) {
                    const uint64_t wid = (bw.is_object() && bw.contains("id") && bw["id"].is_number_integer() && bw["id"].get<int64_t>() > 0)
                        ? bw["id"].get<uint64_t>() : 0;
                    if (wid != 0 && selW.contains(wid)) {
                        if (const auto it = updatedById.find(wid); it != updatedById.end())
                            lockedWidgets.push_back(it->second);
                        else
                            lockedWidgets.push_back(bw);
                    } else {
                        lockedWidgets.push_back(bw);
                    }
                }
            }
            outSc["widgets"] = std::move(lockedWidgets);
            if (options.selectedNodeIds.empty() && beforeJson.contains("graph"))
                resolvedJson["graph"] = beforeJson["graph"];
        }
        if (!options.selectedNodeIds.empty() && beforeJson.contains("graph") && beforeJson["graph"].is_object()) {
            const std::unordered_set<uint64_t> selN(options.selectedNodeIds.begin(), options.selectedNodeIds.end());
            const auto& beforeGr = beforeJson["graph"];
            if (!resolvedJson.contains("graph") || !resolvedJson["graph"].is_object())
                resolvedJson["graph"] = beforeGr;
            auto& outGr = resolvedJson["graph"];
            std::unordered_map<uint64_t, nlohmann::json> updatedNodes;
            std::unordered_set<uint64_t> beforeNodeIds;
            if (beforeGr.contains("nodes") && beforeGr["nodes"].is_array()) {
                for (const auto& bn : beforeGr["nodes"]) {
                    if (bn.is_object() && bn.contains("id") && bn["id"].is_number_integer() && bn["id"].get<int64_t>() > 0)
                        beforeNodeIds.insert(bn["id"].get<uint64_t>());
                }
            }
            std::vector<nlohmann::json> newNodes;
            if (outGr.contains("nodes") && outGr["nodes"].is_array()) {
                for (const auto& nj : outGr["nodes"]) {
                    if (!nj.is_object()) continue;
                    const uint64_t nid = (nj.contains("id") && nj["id"].is_number_integer() && nj["id"].get<int64_t>() > 0)
                        ? nj["id"].get<uint64_t>() : 0;
                    if (nid != 0 && beforeNodeIds.contains(nid))
                        updatedNodes[nid] = nj;
                    else
                        newNodes.push_back(nj);
                }
            }
            nlohmann::json lockedNodes = nlohmann::json::array();
            if (beforeGr.contains("nodes") && beforeGr["nodes"].is_array()) {
                for (const auto& bn : beforeGr["nodes"]) {
                    const uint64_t nid = (bn.is_object() && bn.contains("id") && bn["id"].is_number_integer() && bn["id"].get<int64_t>() > 0)
                        ? bn["id"].get<uint64_t>() : 0;
                    if (nid != 0 && selN.contains(nid)) {
                        if (const auto it = updatedNodes.find(nid); it != updatedNodes.end())
                            lockedNodes.push_back(it->second);
                        else
                            lockedNodes.push_back(bn);
                    } else {
                        lockedNodes.push_back(bn);
                    }
                }
            }
            for (auto& nn : newNodes)
                lockedNodes.push_back(std::move(nn));
            outGr["nodes"] = std::move(lockedNodes);
            if (options.selectedWidgetIds.empty() && beforeJson.contains("scene"))
                resolvedJson["scene"] = beforeJson["scene"];
        }
    }

    auto canonicalizeAndDeduplicateGraph = [&](auto& self, nlohmann::json& graphObj) -> void {
        if (!graphObj.is_object() || !graphObj.contains("nodes") || !graphObj["nodes"].is_array())
            return;

        uint64_t maxNodeId = 0;
        for (auto& jn : graphObj["nodes"]) {
            if (!jn.is_object())
                continue;
            const std::string rawType = jn.value("typeId", "");
            if (!rawType.empty() && !registry.find(rawType)) {
                const std::string mapped = PatchValidator::resolveBestTypeId(rawType, registry);
                if (!mapped.empty())
                    jn["typeId"] = mapped;
            }
            if (jn.contains("id") && jn["id"].is_number_integer()) {
                const int64_t rawId = jn["id"].get<int64_t>();
                if (rawId > 0)
                    maxNodeId = std::max(maxNodeId, static_cast<uint64_t>(rawId));
            }
            if (jn.contains("subgraph") && jn["subgraph"].is_object())
                self(self, jn["subgraph"]);
        }

        std::unordered_set<uint64_t> seenNodeIds;
        std::unordered_map<uint64_t, std::string> primaryTypeById;
        std::unordered_map<uint64_t, std::vector<std::pair<uint64_t, std::string>>> reassignedByOldId;
        for (auto& jn : graphObj["nodes"]) {
            if (!jn.is_object())
                continue;
            uint64_t nid = 0;
            if (jn.contains("id") && jn["id"].is_number_integer()) {
                const int64_t rawId = jn["id"].get<int64_t>();
                if (rawId > 0)
                    nid = static_cast<uint64_t>(rawId);
            }
            const std::string tid = jn.value("typeId", "");
            if (nid != 0 && !seenNodeIds.contains(nid)) {
                seenNodeIds.insert(nid);
                primaryTypeById[nid] = tid;
            } else {
                const uint64_t newId = ++maxNodeId;
                jn["id"] = newId;
                seenNodeIds.insert(newId);
                if (nid != 0)
                    reassignedByOldId[nid].emplace_back(newId, tid);
            }
        }

        if (graphObj.contains("cables") && graphObj["cables"].is_array()) {
            auto portMatches = [&](const std::string& tid, uint32_t portIdx, bool isOutput, const std::string& sig) -> bool {
                const auto* meta = registry.find(tid);
                if (!meta)
                    return false;
                uint32_t idx = 0;
                for (const auto& p : meta->ports) {
                    if (p.isOutput != isOutput)
                        continue;
                    if (idx == portIdx) {
                        if (sig == "Audio") return p.type == core::SignalType::Audio;
                        if (sig == "CV") return p.type == core::SignalType::CV;
                        if (sig == "Midi") return p.type == core::SignalType::Midi;
                        if (sig == "Data") return p.type == core::SignalType::Data;
                        return true;
                    }
                    ++idx;
                }
                return false;
            };

            uint64_t maxCableId = 0;
            for (const auto& jc : graphObj["cables"]) {
                if (jc.is_object() && jc.contains("id") && jc["id"].is_number_integer()) {
                    const int64_t cid = jc["id"].get<int64_t>();
                    if (cid > 0)
                        maxCableId = std::max(maxCableId, static_cast<uint64_t>(cid));
                }
            }
            std::unordered_set<uint64_t> seenCableIds;
            for (auto& jc : graphObj["cables"]) {
                if (!jc.is_object())
                    continue;
                uint64_t cid = 0;
                if (jc.contains("id") && jc["id"].is_number_integer() && jc["id"].get<int64_t>() > 0)
                    cid = jc["id"].get<uint64_t>();
                if (cid == 0 || !seenCableIds.insert(cid).second) {
                    cid = ++maxCableId;
                    jc["id"] = cid;
                    seenCableIds.insert(cid);
                }

                if (reassignedByOldId.empty())
                    continue;
                const std::string sig = (jc.contains("signalType") && jc["signalType"].is_string())
                    ? jc["signalType"].get<std::string>() : std::string("Audio");
                if (jc.contains("srcNodeId") && jc["srcNodeId"].is_number_integer()) {
                    const uint64_t oldSrc = static_cast<uint64_t>(std::max<int64_t>(0, jc["srcNodeId"].get<int64_t>()));
                    const uint32_t sp = jc.value("srcPort", uint32_t{0});
                    if (const auto it = reassignedByOldId.find(oldSrc); it != reassignedByOldId.end()) {
                        if (!portMatches(primaryTypeById[oldSrc], sp, true, sig)) {
                            for (const auto& [candId, candType] : it->second) {
                                if (portMatches(candType, sp, true, sig)) {
                                    jc["srcNodeId"] = candId;
                                    break;
                                }
                            }
                        }
                    }
                }
                if (jc.contains("dstNodeId") && jc["dstNodeId"].is_number_integer()) {
                    const uint64_t oldDst = static_cast<uint64_t>(std::max<int64_t>(0, jc["dstNodeId"].get<int64_t>()));
                    const uint32_t dp = jc.value("dstPort", uint32_t{0});
                    if (const auto it = reassignedByOldId.find(oldDst); it != reassignedByOldId.end()) {
                        if (!portMatches(primaryTypeById[oldDst], dp, false, sig)) {
                            for (const auto& [candId, candType] : it->second) {
                                if (portMatches(candType, dp, false, sig)) {
                                    jc["dstNodeId"] = candId;
                                    break;
                                }
                            }
                        }
                    }
                }
            }
        }
    };
    sanitizeCandidateSceneAndGraphFields(resolvedJson);
    if (resolvedJson.contains("graph") && resolvedJson["graph"].is_object())
        canonicalizeAndDeduplicateGraph(canonicalizeAndDeduplicateGraph, resolvedJson["graph"]);

    std::vector<PatchDiagnosticItem> policyDiagnostics;
    if (resolvedJson.contains("graph") && resolvedJson["graph"].is_object())
        AiGenerationPolicy::enforceGraphAndAudioSafetyLimits(resolvedJson["graph"], registry);

    if (resolvedJson.contains("scene") && resolvedJson["scene"].is_object()) {
        auto& scJson = resolvedJson["scene"];
        if (scJson.contains("customFragmentShader") && scJson["customFragmentShader"].is_string()) {
            const std::string& glsl = scJson["customFragmentShader"].get_ref<const std::string&>();
            if (!glsl.empty()) {
                std::string shaderReason;
                if (!AiGenerationPolicy::validateGlslFragmentShaderSafety(glsl, &shaderReason)) {
                    scJson["customFragmentShader"] = "";
                    scJson["gpuShaderEnabled"] = true;
                    scJson["shaderPresetId"] = "obsidian_grid";
                    policyDiagnostics.push_back({ValidationSeverity::Info, "AI_SHADER_GUARD", 0, 0, 0, {},
                                                 "Replaced unsafe GLSL shader with obsidian_grid: " + shaderReason, true});
                }
            }
        }
        if (scJson.value("useWebViewUi", false)) {
            std::vector<std::string> webWarnings;
            const bool webOk = AiGenerationPolicy::sanitizeOfflineWebUiPayload(scJson, &webWarnings);
            for (auto& ww : webWarnings) {
                policyDiagnostics.push_back({ValidationSeverity::Info, webOk ? "AI_WEBVIEW_SANITIZED" : "AI_WEBVIEW_STUB_DISABLED",
                                             0, 0, 0, {}, std::move(ww), true});
            }
        }
        AiGenerationPolicy::enforceColorAndContrastRules(scJson);
        AiGenerationPolicy::enforceSceneAndWidgetLimits(
            scJson, registry, resolvedJson.contains("graph") ? &resolvedJson["graph"] : nullptr);
    }

    bool loaded = false;
    try {
        loaded = candidate.fromJson(resolvedJson, registry, &parseErr);
    } catch (const std::exception& e) {
        loaded = false;
        parseErr = e.what();
    }
    if (!loaded) {
        rec.validation.valid = false;
        rec.validation.diagnostics.push_back({ValidationSeverity::Error, "JSON_PARSE", 0, 0, 0, {}, parseErr, false});
        rec.summaryMarkdown = "Candidate patch JSON failed schema load: " + parseErr;
        return rec;
    }

    // Repair clipped scene bounds, overlapping controls, and mid-panel floating keyboards cleanly
    const bool widgetsReplacedOrGrew = isPartialDelta
        && (candidate.scene().widgets.size() > beforeClone.scene().widgets.size()
            || (candidatePatchJson.contains("scene") && candidatePatchJson["scene"].is_object()
                && candidatePatchJson["scene"].contains("widgets")
                && candidatePatchJson["scene"]["widgets"].is_array()
                && candidatePatchJson["scene"]["widgets"].size() >= beforeClone.scene().widgets.size()));
    if ((!isPartialDelta || widgetsReplacedOrGrew) && !candidate.scene().widgets.empty())
        reflowMisplacedSceneWidgetsAndBounds(candidate.scene());

    rec.validation = PatchValidator::validateAndRepair(candidate, registry, true, 3);
    for (auto& pd : policyDiagnostics)
        rec.validation.diagnostics.push_back(std::move(pd));
    rec.diff = computeDiffSummary(beforeClone, candidate, registry);

    if (!rec.validation.sanity.compiledOk) {
        rec.validation.valid = false;
        rec.summaryMarkdown = "Candidate patch failed audio graph compile check: "
            + (rec.validation.sanity.compileError.empty() ? std::string("graph could not compile") : rec.validation.sanity.compileError);
        return rec;
    }

    if (!options.dryRunDiffOnly) {
        if (options.recordUndo)
            targetDoc.commitHistoryCheckpoint("Assist AI: " + std::string(promptLabel));
        targetDoc.fromJson(candidate.toJson(), registry);
        rec.appliedToDocument = true;
    }
    rec.summaryMarkdown = std::string(isPartialDelta ? "Applied targeted AI edit (" : "Applied AI patch (")
        + std::to_string(candidate.nodes().size()) + " nodes, repaired "
        + std::to_string(rec.validation.autoFixedCount) + " items).";
    return rec;
}

} // namespace plugit::model
