#include "plugit/model/AiGenerationPolicy.h"
#include "plugit/model/AssistEngine.h"
#include "plugit/nodes/NodeRegistry.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <regex>
#include <unordered_map>
#include <unordered_set>

namespace plugit::model {

namespace {

[[nodiscard]] std::string toLowerAscii(std::string_view sv)
{
    std::string out(sv);
    for (char& ch : out)
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return out;
}

[[nodiscard]] float argbLuminance(uint32_t argb) noexcept
{
    const float r = static_cast<float>((argb >> 16) & 0xFFu) / 255.0f;
    const float g = static_cast<float>((argb >> 8) & 0xFFu) / 255.0f;
    const float b = static_cast<float>(argb & 0xFFu) / 255.0f;
    return 0.2126f * r + 0.7152f * g + 0.0722f * b;
}

[[nodiscard]] std::string stripGlslComments(std::string_view src)
{
    std::string out;
    out.reserve(src.size());
    bool inLine = false;
    bool inBlock = false;
    for (size_t i = 0; i < src.size(); ++i) {
        const char c = src[i];
        const char next = (i + 1 < src.size()) ? src[i + 1] : '\0';
        if (inLine) {
            if (c == '\n') {
                inLine = false;
                out.push_back(c);
            }
            continue;
        }
        if (inBlock) {
            if (c == '*' && next == '/') {
                inBlock = false;
                ++i;
            }
            continue;
        }
        if (c == '/' && next == '/') {
            inLine = true;
            ++i;
            continue;
        }
        if (c == '/' && next == '*') {
            inBlock = true;
            ++i;
            continue;
        }
        out.push_back(c);
    }
    return out;
}

[[nodiscard]] bool isIdentChar(char c) noexcept
{
    return std::isalnum(static_cast<unsigned char>(c)) || c == '_';
}

[[nodiscard]] bool matchesKeywordAt(std::string_view s, size_t pos, std::string_view kw) noexcept
{
    if (pos + kw.size() > s.size())
        return false;
    if (s.compare(pos, kw.size(), kw) != 0)
        return false;
    if (pos > 0 && isIdentChar(s[pos - 1]))
        return false;
    if (pos + kw.size() < s.size() && isIdentChar(s[pos + kw.size()]))
        return false;
    return true;
}

[[nodiscard]] int parseMaxNumericLiteral(std::string_view sv) noexcept
{
    int best = 0;
    size_t i = 0;
    while (i < sv.size()) {
        if (std::isdigit(static_cast<unsigned char>(sv[i]))) {
            long long v = 0;
            while (i < sv.size() && std::isdigit(static_cast<unsigned char>(sv[i]))) {
                v = std::min<long long>(1000000000LL, v * 10 + (sv[i] - '0'));
                ++i;
            }
            best = std::max(best, static_cast<int>(std::min<long long>(v, 1000000)));
        } else {
            ++i;
        }
    }
    return best;
}

[[nodiscard]] bool isValidWidgetKindName(std::string_view k) noexcept
{
    static constexpr std::string_view kValid[] = {
        "RotaryKnob", "SliderH", "SliderV", "ToggleButton", "MomentaryButton",
        "ComboBox", "XYPad", "LevelMeter", "ScopeDisplay", "SpectrumAnalyzer",
        "MseEditor", "EnvelopeView", "Keyboard", "ChordStrip", "StepLaneGrid",
        "PatchJack", "Label", "Shape", "Image", "TextInput", "PresetManager",
        "States", "StateMorpher", "LoopRing", "ShaderOrb", "RackCanvas",
        "FileDrop", "PolygonShadow", "SampleView", "ValueSlider", "RangeSlider",
        "XYDot", "XyDot", "RadioGroup", "TabBar", "ModWheel", "PitchWheel",
        "ShaderViewport", "Viewport3D", "ScriptCanvas", "RadialStepSequencer",
        "Stepper", "LedReadout", "AnalogVuDual", "TapeReelMeter", "FilmStrip",
        "AraTimelineEditor", "DynamicEq", "CustomNativeView"
    };
    for (auto v : kValid) {
        if (k == v)
            return true;
    }
    return false;
}

[[nodiscard]] std::string remapWidgetKindName(std::string_view raw)
{
    if (isValidWidgetKindName(raw))
        return std::string(raw);
    const std::string low = toLowerAscii(raw);
    if (low.find("knob") != std::string::npos || low.find("dial") != std::string::npos || low.find("rotary") != std::string::npos)
        return "RotaryKnob";
    if (low.find("meter") != std::string::npos || low.find("vu") != std::string::npos || low.find("peak") != std::string::npos)
        return "LevelMeter";
    if (low.find("piano") != std::string::npos || low.find("key") != std::string::npos)
        return "Keyboard";
    if (low.find("toggle") != std::string::npos || low.find("switch") != std::string::npos || low.find("button") != std::string::npos)
        return "ToggleButton";
    if (low.find("fader") != std::string::npos || low.find("vslider") != std::string::npos)
        return "SliderV";
    if (low.find("slider") != std::string::npos || low.find("hslider") != std::string::npos)
        return "SliderH";
    if (low.find("scope") != std::string::npos || low.find("wave") != std::string::npos)
        return "ScopeDisplay";
    if (low.find("spec") != std::string::npos || low.find("fft") != std::string::npos)
        return "SpectrumAnalyzer";
    if (low.find("combo") != std::string::npos || low.find("drop") != std::string::npos || low.find("select") != std::string::npos)
        return "ComboBox";
    if (low.find("xy") != std::string::npos)
        return "XYPad";
    if (low.find("label") != std::string::npos || low.find("text") != std::string::npos)
        return "Label";
    if (low.find("env") != std::string::npos || low.find("adsr") != std::string::npos)
        return "EnvelopeView";
    return "RotaryKnob";
}

void indexNodeTypesRecursive(const nlohmann::json& graphObj,
                             std::unordered_map<uint64_t, std::string>& outMap,
                             int depth)
{
    if (depth > AiGenerationLimits::kMaxSubgraphDepth || !graphObj.is_object())
        return;
    if (!graphObj.contains("nodes") || !graphObj["nodes"].is_array())
        return;
    for (const auto& n : graphObj["nodes"]) {
        if (!n.is_object())
            continue;
        const uint64_t nid = n.value<uint64_t>("id", 0);
        const std::string tid = n.value("typeId", "");
        if (nid != 0 && !tid.empty())
            outMap[nid] = tid;
        if (n.contains("subgraph") && n["subgraph"].is_object())
            indexNodeTypesRecursive(n["subgraph"], outMap, depth + 1);
    }
}

void enforceGraphRecursive(nlohmann::json& graphObj,
                           const nodes::NodeRegistry& registry,
                           int depth)
{
    if (depth > AiGenerationLimits::kMaxSubgraphDepth || !graphObj.is_object())
        return;

    if (graphObj.contains("nodes") && graphObj["nodes"].is_array()) {
        auto& nodesArr = graphObj["nodes"];
        if (nodesArr.size() > AiGenerationLimits::kMaxAiNodes) {
            nlohmann::json trimmed = nlohmann::json::array();
            // Reserve space for essential output sinks so trimming never drops audio_out
            std::vector<nlohmann::json> mustKeep;
            std::vector<nlohmann::json> others;
            for (const auto& n : nodesArr) {
                const std::string tid = n.is_object() ? n.value("typeId", "") : std::string{};
                if (tid == "core.audio_out" || tid == "poly.audio_out" || tid == "core.midi_in" || tid == "core.audio_in")
                    mustKeep.push_back(n);
                else
                    others.push_back(n);
            }
            for (auto& mk : mustKeep) {
                if (trimmed.size() < AiGenerationLimits::kMaxAiNodes)
                    trimmed.push_back(std::move(mk));
            }
            for (auto& ot : others) {
                if (trimmed.size() < AiGenerationLimits::kMaxAiNodes)
                    trimmed.push_back(std::move(ot));
            }
            nodesArr = std::move(trimmed);
        }

        for (auto& n : nodesArr) {
            if (!n.is_object())
                continue;

            // Clamp node coordinates to safe canvas range
            if (n.contains("pos") && n["pos"].is_object()) {
                auto& pos = n["pos"];
                if (pos.contains("x") && pos["x"].is_number()) {
                    const double vx = pos["x"].get<double>();
                    pos["x"] = std::isfinite(vx)
                        ? std::clamp(static_cast<float>(vx), -AiGenerationLimits::kMaxNodeCoordAbs, AiGenerationLimits::kMaxNodeCoordAbs)
                        : 100.0f;
                }
                if (pos.contains("y") && pos["y"].is_number()) {
                    const double vy = pos["y"].get<double>();
                    pos["y"] = std::isfinite(vy)
                        ? std::clamp(static_cast<float>(vy), -AiGenerationLimits::kMaxNodeCoordAbs, AiGenerationLimits::kMaxNodeCoordAbs)
                        : 100.0f;
                }
            }

            // Cap Datit VM source payload size
            const std::string tid = n.value("typeId", "");
            if (tid == "datit.vm" && n.contains("state") && n["state"].is_object()) {
                for (const char* sk : {"source", "code"}) {
                    if (n["state"].contains(sk) && n["state"][sk].is_string()) {
                        auto s = n["state"][sk].get<std::string>();
                        if (s.size() > AiGenerationLimits::kMaxDatitSourceBytes) {
                            s.resize(AiGenerationLimits::kMaxDatitSourceBytes);
                            n["state"][sk] = std::move(s);
                        }
                    }
                }
            }

            // Sanitize parameter values against registry bounds
            if (n.contains("params") && n["params"].is_object()) {
                const auto* meta = registry.find(tid);
                if (meta != nullptr) {
                    for (const auto& pd : meta->parameters) {
                        if (!n["params"].contains(pd.id))
                            continue;
                        const auto& pv = n["params"][pd.id];
                        if (!pv.is_number())
                            continue;
                        const double d = pv.get<double>();
                        if (!std::isfinite(d))
                            n["params"][pd.id] = pd.defaultValue;
                        else
                            n["params"][pd.id] = std::clamp(static_cast<float>(d), pd.minValue, pd.maxValue);
                    }
                } else {
                    for (auto it = n["params"].begin(); it != n["params"].end(); ++it) {
                        if (it.value().is_number() && !std::isfinite(it.value().get<double>()))
                            it.value() = 0.0f;
                    }
                }
            }

            if (n.contains("subgraph") && n["subgraph"].is_object())
                enforceGraphRecursive(n["subgraph"], registry, depth + 1);
        }
    }

    if (graphObj.contains("cables") && graphObj["cables"].is_array()) {
        if (graphObj["cables"].size() > AiGenerationLimits::kMaxAiCables) {
            nlohmann::json trimmedC = nlohmann::json::array();
            for (size_t i = 0; i < AiGenerationLimits::kMaxAiCables; ++i)
                trimmedC.push_back(std::move(graphObj["cables"][i]));
            graphObj["cables"] = std::move(trimmedC);
        }
    }
}

void neutralizeExternalUrls(std::string& text, std::vector<std::string>* warningsOut, std::string_view label)
{
    static const std::regex kScriptSrcRe(
        R"(<script[^>]*\bsrc\s*=\s*["']https?://[^"']+["'][^>]*>\s*</script>)",
        std::regex::icase);
    static const std::regex kLinkHrefRe(
        R"(<link[^>]*\bhref\s*=\s*["']https?://[^"']+["'][^>]*>)",
        std::regex::icase);
    static const std::regex kCssImportRe(
        R"(@import\s+(?:url\(\s*)?["']?https?://[^"')]+["']?\s*\)?\s*;)",
        std::regex::icase);
    static const std::regex kCssUrlRe(
        R"(url\(\s*["']?https?://[^"')]+["']?\s*\))",
        std::regex::icase);

    bool changed = false;
    auto applyRe = [&](const std::regex& re, const char* repl) {
        std::string next = std::regex_replace(text, re, repl);
        if (next != text) {
            text = std::move(next);
            changed = true;
        }
    };
    applyRe(kScriptSrcRe, "<!-- external script blocked for offline mode -->");
    applyRe(kLinkHrefRe, "<!-- external stylesheet blocked for offline mode -->");
    applyRe(kCssImportRe, "/* external @import blocked for offline mode */");
    applyRe(kCssUrlRe, "none");

    if (changed && warningsOut != nullptr)
        warningsOut->push_back(std::string("Stripped external HTTP(S) URLs from ") + std::string(label) + " for offline safety.");
}

} // namespace

AiSamplingProfile AiGenerationPolicy::samplingProfileFor(
    AssistEditScope scope,
    int maxTokensOverride) noexcept
{
    AiSamplingProfile p;
    if (scope == AssistEditScope::BackendDspOnly || scope == AssistEditScope::ModifyCurrent) {
        p.temperature = 0.15f;
        p.topP = 0.80f;
        p.minP = 0.05f;
        p.topK = 20;
        p.penaltyLastN = 64;
        p.repeatPenalty = 1.08f;
        p.freqPenalty = 0.02f;
    } else {
        p.temperature = 0.25f;
        p.topP = 0.85f;
        p.minP = 0.05f;
        p.topK = 24;
        p.penaltyLastN = 64;
        p.repeatPenalty = 1.10f;
        p.freqPenalty = 0.02f;
    }
    p.maxPassSeconds = (maxTokensOverride >= 6144) ? 300 : 180;
    return p;
}

bool AiGenerationPolicy::promptExplicitlyRequestsWebView(std::string_view prompt)
{
    const std::string low = toLowerAscii(prompt);
    static constexpr std::string_view kKeys[] = {
        "webview", "html", "web ui", "web skin", "css", "javascript ui", "js ui", "browser ui", "dom"
    };
    for (auto k : kKeys) {
        if (low.find(k) != std::string::npos)
            return true;
    }
    return false;
}

bool AiGenerationPolicy::promptRequestsDestructiveClear(std::string_view prompt)
{
    const std::string low = toLowerAscii(prompt);
    static constexpr std::string_view kKeys[] = {
        "clear panel", "remove all", "delete all", "replace all", "from scratch", "rebuild", "start over"
    };
    for (auto k : kKeys) {
        if (low.find(k) != std::string::npos)
            return true;
    }
    return false;
}

bool AiGenerationPolicy::detectDegenerateRepetition(std::string_view text, std::string* reasonOut)
{
    if (text.size() >= 48) {
        const char last = text.back();
        bool allSame = true;
        for (size_t i = text.size() - 48; i < text.size(); ++i) {
            if (text[i] != last) {
                allSame = false;
                break;
            }
        }
        if (allSame) {
            if (reasonOut)
                *reasonOut = "48+ repeated identical characters";
            return true;
        }
    }

    constexpr size_t kMinPeriod = 12;
    constexpr size_t kMaxPeriod = 96;
    constexpr size_t kMinRepeats = 6;
    for (size_t p = kMinPeriod; p <= kMaxPeriod; ++p) {
        if (text.size() < p * kMinRepeats)
            break;
        const std::string_view unit = text.substr(text.size() - p, p);
        bool repeated = true;
        for (size_t r = 1; r < kMinRepeats; ++r) {
            const std::string_view seg = text.substr(text.size() - p * (r + 1), p);
            if (seg != unit) {
                repeated = false;
                break;
            }
        }
        if (repeated) {
            if (reasonOut)
                *reasonOut = "repeated " + std::to_string(p) + "-byte sequence x" + std::to_string(kMinRepeats);
            return true;
        }
    }
    return false;
}

bool AiGenerationPolicy::validateGlslFragmentShaderSafety(std::string_view glsl, std::string* reasonOut)
{
    auto fail = [&](std::string msg) -> bool {
        if (reasonOut)
            *reasonOut = std::move(msg);
        return false;
    };

    if (glsl.empty())
        return fail("empty GLSL fragment shader");
    if (glsl.size() > AiGenerationLimits::kMaxGlslBytes)
        return fail("GLSL exceeds 32 KB limit");
    if (glsl.find('\0') != std::string_view::npos)
        return fail("GLSL contains embedded NUL byte");

    const std::string clean = stripGlslComments(glsl);
    if (clean.find("main") == std::string::npos)
        return fail("GLSL missing main()/mainImage()");

    std::vector<int> loopBoundStack;
    std::vector<int> braceLoopDepthMark;
    int braceDepth = 0;

    for (size_t i = 0; i < clean.size(); ++i) {
        const char c = clean[i];
        if (c == '{') {
            ++braceDepth;
            continue;
        }
        if (c == '}') {
            braceDepth = std::max(0, braceDepth - 1);
            while (!braceLoopDepthMark.empty() && braceLoopDepthMark.back() > braceDepth) {
                braceLoopDepthMark.pop_back();
                if (!loopBoundStack.empty())
                    loopBoundStack.pop_back();
            }
            continue;
        }
        if (matchesKeywordAt(clean, i, "while")) {
            size_t j = i + 5;
            while (j < clean.size() && std::isspace(static_cast<unsigned char>(clean[j]))) ++j;
            if (j < clean.size() && clean[j] == '(')
                return fail("while loops are forbidden in GLSL fragment shaders");
        }
        if (matchesKeywordAt(clean, i, "do")) {
            size_t j = i + 2;
            while (j < clean.size() && std::isspace(static_cast<unsigned char>(clean[j]))) ++j;
            if (j < clean.size() && clean[j] == '{')
                return fail("do-while loops are forbidden in GLSL fragment shaders");
        }
        if (matchesKeywordAt(clean, i, "for")) {
            size_t j = i + 3;
            while (j < clean.size() && std::isspace(static_cast<unsigned char>(clean[j]))) ++j;
            if (j >= clean.size() || clean[j] != '(')
                continue;
            const size_t openP = j;
            int pDepth = 0;
            size_t closeP = std::string::npos;
            for (size_t k = openP; k < clean.size(); ++k) {
                if (clean[k] == '(') ++pDepth;
                else if (clean[k] == ')') {
                    if (--pDepth == 0) { closeP = k; break; }
                }
            }
            if (closeP == std::string::npos)
                return fail("unterminated for() loop header");
            const std::string_view header = std::string_view(clean).substr(openP + 1, closeP - openP - 1);
            const size_t s1 = header.find(';');
            const size_t s2 = (s1 != std::string_view::npos) ? header.find(';', s1 + 1) : std::string_view::npos;
            if (s1 == std::string_view::npos || s2 == std::string_view::npos)
                return fail("malformed for() header");
            std::string_view cond = header.substr(s1 + 1, s2 - s1 - 1);
            while (!cond.empty() && std::isspace(static_cast<unsigned char>(cond.front()))) cond.remove_prefix(1);
            while (!cond.empty() && std::isspace(static_cast<unsigned char>(cond.back()))) cond.remove_suffix(1);
            if (cond.empty())
                return fail("unbounded for(;;) loop is forbidden");

            const int bound = std::max(1, parseMaxNumericLiteral(cond));
            if (bound > AiGenerationLimits::kMaxGlslLoopBound)
                return fail("GLSL loop bound exceeds " + std::to_string(AiGenerationLimits::kMaxGlslLoopBound));

            const int nextDepth = static_cast<int>(loopBoundStack.size()) + 1;
            if (nextDepth > AiGenerationLimits::kMaxGlslLoopDepth)
                return fail("GLSL loop nesting depth exceeds " + std::to_string(AiGenerationLimits::kMaxGlslLoopDepth));

            long long product = bound;
            for (int b : loopBoundStack)
                product = std::min<long long>(1000000LL, product * std::max(1, b));
            if (product > AiGenerationLimits::kMaxGlslNestedLoopProduct)
                return fail("nested GLSL loop iteration product exceeds " + std::to_string(AiGenerationLimits::kMaxGlslNestedLoopProduct));

            loopBoundStack.push_back(bound);
            braceLoopDepthMark.push_back(braceDepth + 1);
            i = closeP;
        }
    }
    return true;
}

bool AiGenerationPolicy::sanitizeOfflineWebUiPayload(
    nlohmann::json& sceneObj,
    std::vector<std::string>* warningsOut)
{
    if (!sceneObj.is_object())
        return false;

    auto capField = [&](const char* key, size_t maxBytes) {
        if (sceneObj.contains(key) && sceneObj[key].is_string()) {
            auto s = sceneObj[key].get<std::string>();
            if (s.size() > maxBytes) {
                s.resize(maxBytes);
                if (warningsOut)
                    warningsOut->push_back(std::string("Truncated ") + key + " to offline safety cap.");
            }
            neutralizeExternalUrls(s, warningsOut, key);
            sceneObj[key] = std::move(s);
        }
    };

    capField("webUiHtml", AiGenerationLimits::kMaxWebUiHtmlBytes);
    capField("webUiCss", AiGenerationLimits::kMaxWebUiCssBytes);
    capField("webUiJs", AiGenerationLimits::kMaxWebUiJsBytes);

    size_t nonWsHtml = 0;
    if (sceneObj.contains("webUiHtml") && sceneObj["webUiHtml"].is_string()) {
        for (char c : sceneObj["webUiHtml"].get_ref<const std::string&>()) {
            if (!std::isspace(static_cast<unsigned char>(c)))
                ++nonWsHtml;
        }
    }
    if (nonWsHtml < AiGenerationLimits::kMinValidWebUiHtmlNonWsChars) {
        sceneObj["useWebViewUi"] = false;
        if (warningsOut)
            warningsOut->push_back("Disabled WebView2 because webUiHtml was empty or a minimal stub.");
        return false;
    }
    return true;
}

void AiGenerationPolicy::enforceColorAndContrastRules(nlohmann::json& sceneObj)
{
    if (!sceneObj.is_object())
        return;

    for (const char* ck : {"backgroundColor", "accentColor", "plateColor", "textColor", "knobsColor", "dockColor"}) {
        if (sceneObj.contains(ck) && sceneObj[ck].is_number_unsigned()) {
            const uint32_t c = sceneObj[ck].get<uint32_t>();
            if ((c & 0xFF000000u) == 0u)
                sceneObj[ck] = 0xFF000000u | (c & 0x00FFFFFFu);
        }
    }

    if (sceneObj.contains("backgroundColor") && sceneObj["backgroundColor"].is_number_unsigned()
        && sceneObj.contains("textColor") && sceneObj["textColor"].is_number_unsigned()) {
        const float bgLum = argbLuminance(sceneObj["backgroundColor"].get<uint32_t>());
        const float txtLum = argbLuminance(sceneObj["textColor"].get<uint32_t>());
        if (std::abs(txtLum - bgLum) < 0.22f)
            sceneObj["textColor"] = (bgLum < 0.5f) ? 0xFFF1F5F9u : 0xFF0F172Au;
    }
}

void AiGenerationPolicy::enforceSceneAndWidgetLimits(
    nlohmann::json& sceneObj,
    const nodes::NodeRegistry& registry,
    const nlohmann::json* graphObj)
{
    if (!sceneObj.is_object())
        return;

    if (sceneObj.contains("width") && sceneObj["width"].is_number()) {
        const double w = sceneObj["width"].get<double>();
        sceneObj["width"] = std::isfinite(w)
            ? std::clamp(static_cast<float>(w), AiGenerationLimits::kMinPanelWidth, AiGenerationLimits::kMaxPanelWidth)
            : 920.0f;
    }
    if (sceneObj.contains("height") && sceneObj["height"].is_number()) {
        const double h = sceneObj["height"].get<double>();
        sceneObj["height"] = std::isfinite(h)
            ? std::clamp(static_cast<float>(h), AiGenerationLimits::kMinPanelHeight, AiGenerationLimits::kMaxPanelHeight)
            : 520.0f;
    }
    if (sceneObj.contains("borderOpacity") && sceneObj["borderOpacity"].is_number()) {
        const double v = sceneObj["borderOpacity"].get<double>();
        sceneObj["borderOpacity"] = std::isfinite(v) ? std::clamp(static_cast<float>(v), 0.0f, 1.0f) : 0.35f;
    }
    if (sceneObj.contains("borderRadiusPx") && sceneObj["borderRadiusPx"].is_number()) {
        const double v = sceneObj["borderRadiusPx"].get<double>();
        sceneObj["borderRadiusPx"] = std::isfinite(v) ? std::clamp(static_cast<float>(v), 0.0f, 32.0f) : 8.0f;
    }

    if (!sceneObj.contains("widgets") || !sceneObj["widgets"].is_array())
        return;

    auto& widgets = sceneObj["widgets"];
    if (widgets.size() > AiGenerationLimits::kMaxAiWidgets) {
        nlohmann::json trimmed = nlohmann::json::array();
        for (size_t i = 0; i < AiGenerationLimits::kMaxAiWidgets; ++i)
            trimmed.push_back(std::move(widgets[i]));
        widgets = std::move(trimmed);
    }

    std::unordered_map<uint64_t, std::string> nodeTypes;
    if (graphObj != nullptr)
        indexNodeTypesRecursive(*graphObj, nodeTypes, 0);

    for (auto& w : widgets) {
        if (!w.is_object())
            continue;
        if (w.contains("kind") && w["kind"].is_string())
            w["kind"] = remapWidgetKindName(w["kind"].get<std::string>());

        if (w.contains("bounds") && w["bounds"].is_object()) {
            auto& b = w["bounds"];
            if (b.contains("x") && b["x"].is_number())
                b["x"] = std::isfinite(b["x"].get<double>()) ? std::clamp(b["x"].get<float>(), 0.0f, AiGenerationLimits::kMaxPanelWidth) : 16.0f;
            if (b.contains("y") && b["y"].is_number())
                b["y"] = std::isfinite(b["y"].get<double>()) ? std::clamp(b["y"].get<float>(), 0.0f, AiGenerationLimits::kMaxPanelHeight) : 16.0f;
            if (b.contains("w") && b["w"].is_number())
                b["w"] = std::isfinite(b["w"].get<double>()) ? std::clamp(b["w"].get<float>(), AiGenerationLimits::kMinWidgetWidth, AiGenerationLimits::kMaxPanelWidth) : 80.0f;
            if (b.contains("h") && b["h"].is_number())
                b["h"] = std::isfinite(b["h"].get<double>()) ? std::clamp(b["h"].get<float>(), AiGenerationLimits::kMinWidgetHeight, AiGenerationLimits::kMaxPanelHeight) : 64.0f;
        }
        if (w.contains("x") && w["x"].is_number())
            w["x"] = std::isfinite(w["x"].get<double>()) ? std::clamp(w["x"].get<float>(), 0.0f, AiGenerationLimits::kMaxPanelWidth) : 16.0f;
        if (w.contains("y") && w["y"].is_number())
            w["y"] = std::isfinite(w["y"].get<double>()) ? std::clamp(w["y"].get<float>(), 0.0f, AiGenerationLimits::kMaxPanelHeight) : 16.0f;
        if (w.contains("w") && w["w"].is_number())
            w["w"] = std::isfinite(w["w"].get<double>()) ? std::clamp(w["w"].get<float>(), AiGenerationLimits::kMinWidgetWidth, AiGenerationLimits::kMaxPanelWidth) : 80.0f;
        if (w.contains("h") && w["h"].is_number())
            w["h"] = std::isfinite(w["h"].get<double>()) ? std::clamp(w["h"].get<float>(), AiGenerationLimits::kMinWidgetHeight, AiGenerationLimits::kMaxPanelHeight) : 64.0f;
        if (w.contains("style") && w["style"].is_object() && w["style"].contains("cornerRadius") && w["style"]["cornerRadius"].is_number()) {
            const double cr = w["style"]["cornerRadius"].get<double>();
            w["style"]["cornerRadius"] = std::isfinite(cr) ? std::clamp(static_cast<float>(cr), 0.0f, 32.0f) : 6.0f;
        }

        if (w.contains("binding") && w["binding"].is_object()) {
            auto& bnd = w["binding"];
            const uint64_t nid = bnd.value<uint64_t>("targetNodeId", 0);
            const std::string pName = bnd.value("targetParamName", "");
            if (auto it = nodeTypes.find(nid); it != nodeTypes.end() && !pName.empty()) {
                if (const auto* meta = registry.find(it->second)) {
                    for (const auto& pd : meta->parameters) {
                        if (pName == pd.id) {
                            float minV = (bnd.contains("min") && bnd["min"].is_number() && std::isfinite(bnd["min"].get<double>()))
                                ? bnd["min"].get<float>()
                                : ((bnd.contains("minValue") && bnd["minValue"].is_number() && std::isfinite(bnd["minValue"].get<double>()))
                                   ? bnd["minValue"].get<float>() : pd.minValue);
                            float maxV = (bnd.contains("max") && bnd["max"].is_number() && std::isfinite(bnd["max"].get<double>()))
                                ? bnd["max"].get<float>()
                                : ((bnd.contains("maxValue") && bnd["maxValue"].is_number() && std::isfinite(bnd["maxValue"].get<double>()))
                                   ? bnd["maxValue"].get<float>() : pd.maxValue);
                            if (minV >= maxV) {
                                minV = pd.minValue;
                                maxV = pd.maxValue;
                            }
                            bnd["min"] = minV;
                            bnd["max"] = maxV;
                            bnd.erase("minValue");
                            bnd.erase("maxValue");
                            if (bnd.contains("defaultValue") && bnd["defaultValue"].is_number()) {
                                const double dv = bnd["defaultValue"].get<double>();
                                bnd["defaultValue"] = std::isfinite(dv)
                                    ? std::clamp(static_cast<float>(dv), minV, maxV)
                                    : std::clamp(pd.defaultValue, minV, maxV);
                            }
                            if (bnd.contains("skew") && bnd["skew"].is_number()) {
                                const double sk = bnd["skew"].get<double>();
                                bnd["skew"] = std::isfinite(sk) ? std::clamp(static_cast<float>(sk), 0.1f, 10.0f) : 1.0f;
                            }
                            break;
                        }
                    }
                }
            }
        }
    }
}

void AiGenerationPolicy::enforceGraphAndAudioSafetyLimits(
    nlohmann::json& graphObj,
    const nodes::NodeRegistry& registry)
{
    enforceGraphRecursive(graphObj, registry, 0);
}

nlohmann::json AiGenerationPolicy::compactContextSliceForBudget(
    const nlohmann::json& slice,
    size_t maxChars)
{
    if (!slice.is_object() || slice.dump().size() <= maxChars)
        return slice;

    nlohmann::json out = slice;

    auto trimStr = [](nlohmann::json& obj, const char* key, size_t limit) {
        if (obj.is_object() && obj.contains(key) && obj[key].is_string()) {
            const auto& ref = obj[key].get_ref<const std::string&>();
            if (ref.size() > limit)
                obj[key] = ref.substr(0, limit);
        }
    };

    // Pass 1: trim large shader / web UI strings
    if (out.contains("scene") && out["scene"].is_object()) {
        trimStr(out["scene"], "customFragmentShader", 800);
        trimStr(out["scene"], "webUiHtml", 800);
        trimStr(out["scene"], "webUiCss", 600);
        trimStr(out["scene"], "webUiJs", 600);
    }
    trimStr(out, "customFragmentShader", 800);
    if (out.dump().size() <= maxChars)
        return out;

    // Pass 2: trim Datit source strings inside nodes
    if (out.contains("nodes") && out["nodes"].is_array()) {
        for (auto& n : out["nodes"]) {
            trimStr(n, "source", 400);
            if (n.contains("subgraph") && n["subgraph"].is_object() && n["subgraph"].contains("nodes") && n["subgraph"]["nodes"].is_array()) {
                for (auto& sn : n["subgraph"]["nodes"])
                    trimStr(sn, "source", 250);
            }
        }
    }
    if (out.dump().size() <= maxChars)
        return out;

    // Pass 3: drop bulky shader/web strings entirely
    if (out.contains("scene") && out["scene"].is_object()) {
        for (const char* k : {"customFragmentShader", "webUiHtml", "webUiCss", "webUiJs"})
            out["scene"].erase(k);
    }
    out.erase("customFragmentShader");
    if (out.dump().size() <= maxChars)
        return out;

    // Pass 4: cap array counts progressively until under budget
    auto capArray = [&](nlohmann::json& obj, const char* key, size_t maxItems) {
        if (obj.is_object() && obj.contains(key) && obj[key].is_array() && obj[key].size() > maxItems) {
            nlohmann::json t = nlohmann::json::array();
            for (size_t i = 0; i < maxItems; ++i)
                t.push_back(obj[key][i]);
            obj[key] = std::move(t);
        }
    };
    for (const size_t cap : {size_t{24}, size_t{16}, size_t{10}, size_t{6}}) {
        capArray(out, "bindableParams", cap);
        capArray(out, "cables", cap * 2);
        capArray(out, "nodes", cap);
        if (out.contains("scene") && out["scene"].is_object())
            capArray(out["scene"], "widgets", cap);
        if (out.dump().size() <= maxChars)
            return out;
    }
    return out;
}

} // namespace plugit::model
