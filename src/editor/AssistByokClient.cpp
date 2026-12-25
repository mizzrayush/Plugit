#include "plugit/editor/AssistByokClient.h"
#include "plugit/model/AiGenerationPolicy.h"
#include "plugit/model/McpDocsIndex.h"
#include "plugit/model/PatchValidator.h"
#include "plugit/nodes/CoreNodes.h"
#include <juce_events/juce_events.h>
#include <juce_graphics/juce_graphics.h>
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <sstream>

namespace plugit::editor {

namespace {

struct ByokPoolHolder {
    std::atomic<bool> shuttingDown{false};
    std::unique_ptr<juce::ThreadPool> pool{std::make_unique<juce::ThreadPool>(2)};
    ~ByokPoolHolder()
    {
        shuttingDown.store(true, std::memory_order_release);
        if (pool) {
            if (pool->removeAllJobs(true, 800))
                pool.reset();
            else
                pool.release();
        }
    }
};

ByokPoolHolder& sharedByokPoolHolder()
{
    static ByokPoolHolder kHolder;
    return kHolder;
}

juce::ThreadPool* sharedByokPool()
{
    auto& h = sharedByokPoolHolder();
    return h.shuttingDown.load(std::memory_order_acquire) ? nullptr : h.pool.get();
}

std::string stripMarkdownFences(std::string_view s)
{
    size_t a = 0;
    size_t b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    std::string_view v = s.substr(a, b - a);
    if (v.rfind("```", 0) == 0) {
        const size_t nl = v.find('\n');
        if (nl != std::string_view::npos) {
            v = v.substr(nl + 1);
            const size_t endFence = v.rfind("```");
            if (endFence != std::string_view::npos)
                v = v.substr(0, endFence);
        }
    }
    const size_t firstBrace = v.find('{');
    const size_t lastBrace = v.rfind('}');
    if (firstBrace != std::string_view::npos && lastBrace != std::string_view::npos && lastBrace > firstBrace)
        return std::string(v.substr(firstBrace, lastBrace - firstBrace + 1));
    return std::string(v);
}

/**
 * Repairs LLM-hallucinated unquoted value tokens right after ':' (such as GLSL/theme
 * symbols `u_textColor`/`u_plateColor`, C-style `0x...` hex ARGB ints, or `NaN`),
 * leaving string literals and genuine broken JSON syntax untouched.
 */
std::string sanitizeBareLlmJsonValues(std::string_view s)
{
    std::string out;
    out.reserve(s.size() + 32);

    bool inString = false;
    bool escaped = false;
    bool afterColon = false;

    for (size_t i = 0; i < s.size();) {
        const char ch = s[i];
        if (inString) {
            out.push_back(ch);
            if (escaped) {
                escaped = false;
            } else if (ch == '\\') {
                escaped = true;
            } else if (ch == '"') {
                inString = false;
            }
            ++i;
            continue;
        }

        if (ch == '"') {
            inString = true;
            afterColon = false;
            out.push_back(ch);
            ++i;
            continue;
        }
        if (ch == ':') {
            afterColon = true;
            out.push_back(ch);
            ++i;
            continue;
        }
        if (std::isspace(static_cast<unsigned char>(ch))) {
            out.push_back(ch);
            ++i;
            continue;
        }

        if (afterColon && ch != '{' && ch != '[' && ch != '}' && ch != ']' && ch != ',') {
            afterColon = false;
            size_t j = i;
            while (j < s.size()) {
                const char c = s[j];
                if (c == ',' || c == '}' || c == ']' || std::isspace(static_cast<unsigned char>(c)))
                    break;
                ++j;
            }
            const std::string_view tok = s.substr(i, j - i);
            if (tok.size() > 2 && tok[0] == '0' && (tok[1] == 'x' || tok[1] == 'X')) {
                bool allHex = true;
                for (size_t k = 2; k < tok.size(); ++k) {
                    if (!std::isxdigit(static_cast<unsigned char>(tok[k]))) { allHex = false; break; }
                }
                if (allHex && tok.size() <= 18) {
                    const uint64_t val = std::strtoull(std::string(tok).c_str(), nullptr, 16);
                    out += std::to_string(val);
                    i = j;
                    continue;
                }
            } else if (tok.size() > 2 && tok[0] == 'u' && tok[1] == '_') {
                std::string low(tok);
                for (char& lc : low) lc = static_cast<char>(std::tolower(static_cast<unsigned char>(lc)));
                if (low.find("text") != std::string::npos) out += "4294507260";
                else if (low.find("plate") != std::string::npos) out += "4279309854";
                else if (low.find("bg") != std::string::npos || low.find("back") != std::string::npos) out += "4278981140";
                else if (low.find("knob") != std::string::npos) out += "4292475173";
                else if (low.find("accent") != std::string::npos) out += "4289222135";
                else out += "4280472558";
                i = j;
                continue;
            } else if (tok == "NaN" || tok == "nan" || tok == "Infinity" || tok == "-Infinity") {
                out += "0.0";
                i = j;
                continue;
            }
            out.append(tok);
            i = j;
            continue;
        }

        if (ch != ',' && ch != '{' && ch != '[')
            afterColon = false;
        out.push_back(ch);
        ++i;
    }
    return out;
}

nlohmann::json parseWithBareTokenRepair(std::string_view raw)
{
    const std::string stripped = stripMarkdownFences(raw);
    try {
        return nlohmann::json::parse(stripped);
    } catch (const nlohmann::json::parse_error&) {
        const std::string repaired = sanitizeBareLlmJsonValues(stripped);
        if (repaired != stripped)
            return nlohmann::json::parse(repaired);
        throw;
    }
}

std::string buildSystemInstructions(
    const model::AssistExecutionOptions& options,
    std::string_view prompt,
    bool existingSceneUsesWebView = false)
{
    std::ostringstream sys;
    if (options.scope == model::AssistEditScope::UiAndShaderOnly) {
        if (existingSceneUsesWebView || model::AiGenerationPolicy::promptExplicitlyRequestsWebView(prompt)) {
            sys << "You are Plugit Studio UI & Shader Designer. Modify ONLY the visuals/UI of the open patch.\n"
                << "Output ONLY strictly valid JSON matching: "
                << "{\"partial\":true,\"scene\":{\"panelTitle\":\"...\",\"backgroundColor\":4279046684,"
                << "\"accentColor\":4280472558,\"lookMode\":\"...\",\"knobStyle\":\"...\",\"customFragmentShader\":\"...\","
                << "\"useWebViewUi\":false,\"webUiHtml\":\"...\",\"webUiCss\":\"...\",\"webUiJs\":\"...\"}}\n"
                << "CRITICAL: Preserve existing graph nodes, cables, and widget bindings.\n";
        } else {
            sys << "You are Plugit Studio UI & Shader Designer. Modify ONLY the visuals of the native open patch.\n"
                << "Output ONLY strictly valid JSON matching: "
                << "{\"partial\":true,\"scene\":{\"panelTitle\":\"...\",\"backgroundColor\":4278653710,"
                << "\"accentColor\":4279286145,\"lookMode\":\"...\",\"knobStyle\":\"...\",\"meterStyle\":\"needle_vu\","
                << "\"customFragmentShader\":\"...\",\"widgetUpdates\":[{\"id\":1,\"kind\":\"LevelMeter\",\"widgetStyle\":\"needle_vu\"}]}}\n"
                << "Do NOT output webUiHtml, webUiCss, webUiJs, or set useWebViewUi true. Preserve existing graph nodes, cables, and widget bindings.\n";
        }
    } else if (options.scope == model::AssistEditScope::BackendDspOnly) {
        sys << "You are Plugit Studio DSP & Backend Architect. Build or wire ONLY the DSP graph (nodes, cables, params, Datit scripts) for the existing UI in uiControls.\n"
            << "Output strictly valid JSON delta: {\"partial\":true,\"addNodes\":[...],\"addCables\":[...],"
            << "\"removeNodeIds\":[],\"paramUpdates\":[],\"widgetBindings\":[{\"id\":1,\"targetNodeId\":2,\"targetParamName\":\"mix\"}]}\n"
            << "Or supply {\"graph\":{\"nodes\":[...],\"cables\":[...]},\"widgetBindings\":[...]}.\n"
            << "CRITICAL: Scene/UI layout, colors, shaders, and WebView2 HTML/CSS are LOCKED by Plugit. Wire new DSP parameters onto existing uiControls IDs.\n";
    } else if (options.scope == model::AssistEditScope::ModifyCurrent) {
        sys << "You are Plugit Studio Patch Modifier. Output ONLY strictly valid JSON delta for the open patch:\n"
            << "{\"partial\":true,\"paramUpdates\":[{\"nodeId\":1,\"params\":{\"cutoff\":1200}}],"
            << "\"addNodes\":[],\"addCables\":[],\"removeNodeIds\":[],\"scene\":{}}\n"
            << "Or full PatchDocument JSON if restructuring completely. Preserve manual layout/wiring when tweaking.\n";
    } else {
        sys << "You are Plugit Studio AI Assistant. Output ONLY strictly valid JSON matching Plugit v1/v2 PatchDocument schema:\n"
            << "{\"schemaVersion\":1,\"meta\":{\"name\":\"...\",\"pluginRole\":\"instrument|effect\"},"
            << "\"graph\":{\"nodes\":[{\"id\":1,\"typeId\":\"...\",\"label\":\"...\",\"pos\":{\"x\":100,\"y\":100},\"params\":{}}],"
            << "\"cables\":[{\"id\":2,\"signalType\":\"Audio|CV|Midi|Data\",\"srcNodeId\":1,\"srcPort\":0,\"dstNodeId\":2,\"dstPort\":0}]},"
            << "\"scene\":{\"width\":920,\"height\":520,\"backgroundColor\":4279046684,\"accentColor\":4280472558,"
            << "\"panelTitle\":\"...\",\"widgets\":[]}}\n"
            << "CRITICAL RULES: Every audio-producing patch needs core.audio_out; synth polyphonic voices use core.midi_in -> mod.poly_module "
            << "(containing poly.voice_info + poly.audio_out); set util.gain gain=0 when driven by mod.adsr -> modCv.\n";
    }

    if (options.applyStyle && (options.activeStyle.styleFileFound || options.activeStyle.referenceAnalysis.valid)) {
        sys << "Active Style (" << options.activeStyle.folderName << "): look=" << options.activeStyle.lookMode
            << ", font=" << options.activeStyle.fontName << ", knobs=" << options.activeStyle.knobStyle
            << ", meters=" << options.activeStyle.meterStyle << ".\n";
        if (!options.activeStyle.rulesText.empty())
            sys << "Style Prose Rules:\n" << options.activeStyle.rulesText.substr(0, 6000) << "\n";
    }

    // Provide targeted built-in node specs matching the prompt to anchor real typeIds!
    nodes::NodeRegistry tmpReg;
    nodes::registerAllBuiltinNodes(tmpReg);
    const auto hits = model::McpDocsIndex::searchAll(tmpReg, prompt, "node", 12);
    if (!hits.empty()) {
        sys << "Relevant Built-in Node Specs:\n";
        for (const auto& h : hits) {
            const auto desc = model::McpDocsIndex::describeNode(tmpReg, h.id);
            sys << "- " << desc.typeId << " (ports: ";
            for (size_t i = 0; i < desc.ports.size() && i < 5; ++i)
                sys << (i > 0 ? ", " : "") << desc.ports[i];
            sys << ")\n";
        }
    }
    return sys.str();
}

nlohmann::json loadReferenceImagesJson(const model::AssistExecutionOptions& options)
{
    nlohmann::json arr = nlohmann::json::array();
    if (!options.applyStyle)
        return arr;

    std::vector<std::filesystem::path> paths = options.activeStyle.referenceAnalysis.sourceFiles;
    if (paths.empty() && !options.activeStyle.folderPath.empty())
        paths = model::ReferenceImageAnalyzer::findSortedReferenceImages(options.activeStyle.folderPath);

    for (const auto& p : paths) {
        if (arr.size() >= model::ReferenceImageAnalyzer::kMaxReferenceImages)
            break;
        std::string ext = p.extension().string();
        for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        std::string mime;
        if (ext == ".png") mime = "image/png";
        else if (ext == ".jpg" || ext == ".jpeg") mime = "image/jpeg";
        else continue;

        const juce::File f(p.string());
        if (!f.existsAsFile() || f.getSize() <= 0 || f.getSize() > 16 * 1024 * 1024)
            continue;

        // Decode & downscale oversized reference images to <= 1024px max edge cleanly
        const juce::Image img = juce::ImageFileFormat::loadFrom(f);
        if (img.isValid() && (img.getWidth() > 1024 || img.getHeight() > 1024)) {
            const float scale = 1024.0f / static_cast<float>(std::max(img.getWidth(), img.getHeight()));
            const int nw = std::max(1, static_cast<int>(std::round(static_cast<float>(img.getWidth()) * scale)));
            const int nh = std::max(1, static_cast<int>(std::round(static_cast<float>(img.getHeight()) * scale)));
            const juce::Image scaled = img.rescaled(nw, nh, juce::Graphics::highResamplingQuality);
            juce::MemoryOutputStream mos;
            bool encoded = false;
            if (mime == "image/jpeg") {
                juce::JPEGImageFormat jpg;
                jpg.setQuality(0.88f);
                encoded = jpg.writeImageToStream(scaled, mos);
            } else {
                juce::PNGImageFormat png;
                encoded = png.writeImageToStream(scaled, mos);
                mime = "image/png";
            }
            if (encoded && mos.getDataSize() > 0) {
                arr.push_back({
                    {"mimeType", mime},
                    {"base64", juce::Base64::toBase64(mos.getData(), mos.getDataSize()).toStdString()}
                });
                continue;
            }
        }

        if (f.getSize() <= 4 * 1024 * 1024) {
            juce::MemoryBlock mb;
            if (f.loadFileAsData(mb) && mb.getSize() > 0) {
                arr.push_back({
                    {"mimeType", mime},
                    {"base64", juce::Base64::toBase64(mb.getData(), mb.getSize()).toStdString()}
                });
            }
        }
    }
    return arr;
}

int resolveMaxTokensForEffort(std::string_view effort) noexcept
{
    if (effort == "Quick") return 2048;
    if (effort == "Crafted") return 8192;
    return 4096;
}

nlohmann::json extractHistoryArray(const std::vector<model::AssistHistoryItem>& items)
{
    nlohmann::json hArr = nlohmann::json::array();
    const size_t start = (items.size() > 6) ? (items.size() - 6) : 0;
    for (size_t i = start; i < items.size(); ++i) {
        if (!items[i].prompt.empty()) {
            hArr.push_back({
                {"prompt", items[i].prompt},
                {"summary", items[i].summary}
            });
        }
    }
    return hArr;
}

std::string readSseOrJsonStream(
    juce::InputStream& stream,
    const std::string& provider,
    const std::function<void(std::string)>& onProgress,
    const std::shared_ptr<std::atomic<bool>>& cancelFlag = nullptr)
{
    std::string rawAll;
    std::string sseTextAccum;
    bool sawSse = false;
    size_t nextProgressAt = 240;

    while (!stream.isExhausted()) {
        if (cancelFlag && cancelFlag->load(std::memory_order_acquire))
            break;
        const juce::String lineJ = stream.readNextLine();
        const std::string line = lineJ.toStdString();
        rawAll += line + "\n";

        if (line.rfind("data:", 0) == 0) {
            sawSse = true;
            std::string payloadStr = line.substr(5);
            while (!payloadStr.empty() && payloadStr[0] == ' ')
                payloadStr.erase(payloadStr.begin());
            if (payloadStr == "[DONE]")
                break;
            try {
                const auto ev = nlohmann::json::parse(payloadStr);
                if (ev.contains("choices") && ev["choices"].is_array() && !ev["choices"].empty()) {
                    const auto& c0 = ev["choices"][0];
                    if (c0.contains("delta") && c0["delta"].contains("content") && c0["delta"]["content"].is_string())
                        sseTextAccum += c0["delta"]["content"].get<std::string>();
                } else if (ev.contains("delta") && ev["delta"].is_object() && ev["delta"].contains("text") && ev["delta"]["text"].is_string()) {
                    sseTextAccum += ev["delta"]["text"].get<std::string>();
                }
            } catch (...) {}
        } else if (provider == "Ollama" && !line.empty() && line[0] == '{') {
            try {
                const auto ev = nlohmann::json::parse(line);
                if (ev.contains("message") && ev["message"].is_object() && ev["message"].contains("content")
                    && ev["message"]["content"].is_string() && ev.contains("done")) {
                    sawSse = true;
                    sseTextAccum += ev["message"]["content"].get<std::string>();
                    if (ev.value("done", false))
                        break;
                }
            } catch (...) {}
        }

        if (sawSse && onProgress && sseTextAccum.size() >= nextProgressAt) {
            nextProgressAt = sseTextAccum.size() + 240;
            onProgress("Streaming " + provider + " (" + std::to_string(sseTextAccum.size()) + " chars)...");
        }
    }

    return (sawSse && !sseTextAccum.empty()) ? sseTextAccum : rawAll;
}

ByokResponse executeByokHttp(
    const StudioPreferences& prefs,
    const nlohmann::json& structuredPayload,
    int timeoutMs,
    const std::function<void(std::string)>& onProgress = nullptr,
    const std::shared_ptr<std::atomic<bool>>& cancelFlag = nullptr)
{
    ByokResponse resp;
    resp.usedRemote = true;

    const std::string endpoint = AssistByokClient::resolveEndpoint(prefs);
    if (endpoint.empty()) {
        resp.diagnostic = "Empty BYOK endpoint URL.";
        return resp;
    }

    nlohmann::json refImgs = nlohmann::json::array();
    nlohmann::json historyArr = nlohmann::json::array();
    nlohmann::json textPayload = structuredPayload;
    if (textPayload.contains("referenceImages") && textPayload["referenceImages"].is_array()) {
        refImgs = textPayload["referenceImages"];
        textPayload.erase("referenceImages");
    }
    if (textPayload.contains("history") && textPayload["history"].is_array()) {
        historyArr = textPayload["history"];
        textPayload.erase("history");
    }
    const int maxTokens = resolveMaxTokensForEffort(structuredPayload.value("effort", "Standard"));
    const std::string scopeStr = structuredPayload.value("scope", "CreateNew");
    const model::AssistEditScope scopeEnum =
        (scopeStr == "UiAndShaderOnly") ? model::AssistEditScope::UiAndShaderOnly
        : ((scopeStr == "BackendDspOnly") ? model::AssistEditScope::BackendDspOnly
           : ((scopeStr == "ModifyCurrent") ? model::AssistEditScope::ModifyCurrent
              : model::AssistEditScope::CreateNew));
    const auto sampProfile = model::AiGenerationPolicy::samplingProfileFor(scopeEnum);
    const std::string userText = textPayload.dump();

    nlohmann::json httpBody;
    juce::String extraHeaders = "Content-Type: application/json\r\n";

    if (prefs.assistByokProvider == "Ollama") {
        nlohmann::json msgs = nlohmann::json::array({{{"role", "system"}, {"content", structuredPayload["system"]}}});
        for (const auto& h : historyArr) {
            msgs.push_back({{"role", "user"}, {"content", h.value("prompt", "")}});
            msgs.push_back({{"role", "assistant"}, {"content", h.value("summary", "Applied prior patch turn.")}});
        }
        nlohmann::json userMsg = {{"role", "user"}, {"content", userText}};
        if (!refImgs.empty()) {
            nlohmann::json b64List = nlohmann::json::array();
            for (const auto& im : refImgs)
                b64List.push_back(im.value("base64", ""));
            userMsg["images"] = std::move(b64List);
        }
        msgs.push_back(std::move(userMsg));
        httpBody = {
            {"model", prefs.assistByokModel.empty() ? "llama3.2" : prefs.assistByokModel},
            {"stream", onProgress != nullptr},
            {"format", "json"},
            {"options", {
                {"num_predict", maxTokens},
                {"temperature", sampProfile.temperature},
                {"top_p", sampProfile.topP},
                {"repeat_penalty", sampProfile.repeatPenalty}
            }},
            {"messages", std::move(msgs)}
        };
    } else if (prefs.assistByokProvider == "Anthropic") {
        extraHeaders += "x-api-key: " + juce::String(prefs.assistByokApiKey) + "\r\nanthropic-version: 2023-06-01\r\n";
        nlohmann::json msgs = nlohmann::json::array();
        for (const auto& h : historyArr) {
            msgs.push_back({{"role", "user"}, {"content", h.value("prompt", "")}});
            msgs.push_back({{"role", "assistant"}, {"content", h.value("summary", "Applied prior patch turn.")}});
        }
        nlohmann::json userMsg;
        if (refImgs.empty()) {
            userMsg = {{"role", "user"}, {"content", userText}};
        } else {
            nlohmann::json blocks = nlohmann::json::array();
            for (const auto& im : refImgs) {
                blocks.push_back({
                    {"type", "image"},
                    {"source", {{"type", "base64"}, {"media_type", im.value("mimeType", "image/png")}, {"data", im.value("base64", "")}}}
                });
            }
            blocks.push_back({{"type", "text"}, {"text", userText}});
            userMsg = {{"role", "user"}, {"content", std::move(blocks)}};
        }
        msgs.push_back(std::move(userMsg));
        httpBody = {
            {"model", prefs.assistByokModel.empty() ? "claude-sonnet-4-20250514" : prefs.assistByokModel},
            {"max_tokens", maxTokens},
            {"temperature", sampProfile.temperature},
            {"stream", onProgress != nullptr},
            {"system", structuredPayload["system"]},
            {"messages", std::move(msgs)}
        };
    } else if (prefs.assistByokProvider == "Gemini") {
        extraHeaders += "x-goog-api-key: " + juce::String(prefs.assistByokApiKey) + "\r\n";
        nlohmann::json contents = nlohmann::json::array();
        for (const auto& h : historyArr) {
            contents.push_back({{"role", "user"}, {"parts", {{{"text", h.value("prompt", "")}}}}});
            contents.push_back({{"role", "model"}, {"parts", {{{"text", h.value("summary", "Applied prior patch turn.")}}}}});
        }
        nlohmann::json parts = nlohmann::json::array({{{"text", userText}}});
        for (const auto& im : refImgs) {
            parts.push_back({{"inlineData", {{"mimeType", im.value("mimeType", "image/png")}, {"data", im.value("base64", "")}}}});
        }
        contents.push_back({{"role", "user"}, {"parts", std::move(parts)}});
        httpBody = {
            {"systemInstruction", {{"parts", {{{"text", structuredPayload["system"]}}}}}},
            {"contents", std::move(contents)},
            {"generationConfig", {
                {"responseMimeType", "application/json"},
                {"maxOutputTokens", maxTokens},
                {"temperature", sampProfile.temperature}
            }}
        };
    } else {
        // OpenAI / Custom OpenAI-compatible
        if (!prefs.assistByokApiKey.empty())
            extraHeaders += "Authorization: Bearer " + juce::String(prefs.assistByokApiKey) + "\r\n";
        nlohmann::json msgs = nlohmann::json::array({{{"role", "system"}, {"content", structuredPayload["system"]}}});
        for (const auto& h : historyArr) {
            msgs.push_back({{"role", "user"}, {"content", h.value("prompt", "")}});
            msgs.push_back({{"role", "assistant"}, {"content", h.value("summary", "Applied prior patch turn.")}});
        }
        nlohmann::json userMsg;
        if (refImgs.empty()) {
            userMsg = {{"role", "user"}, {"content", userText}};
        } else {
            nlohmann::json blocks = nlohmann::json::array({{{"type", "text"}, {"text", userText}}});
            for (const auto& im : refImgs) {
                blocks.push_back({
                    {"type", "image_url"},
                    {"image_url", {{"url", "data:" + im.value("mimeType", "image/png") + ";base64," + im.value("base64", "")}}}
                });
            }
            userMsg = {{"role", "user"}, {"content", std::move(blocks)}};
        }
        msgs.push_back(std::move(userMsg));
        httpBody = {
            {"model", prefs.assistByokModel.empty() ? "gpt-4o-mini" : prefs.assistByokModel},
            {"max_tokens", maxTokens},
            {"temperature", sampProfile.temperature},
            {"stream", onProgress != nullptr},
            {"response_format", {{"type", "json_object"}}},
            {"messages", std::move(msgs)}
        };
    }

    int statusCode = 0;
    const juce::URL url = juce::URL(juce::String(endpoint)).withPOSTData(juce::String(httpBody.dump()));
    auto stream = url.createInputStream(
        juce::URL::InputStreamOptions(juce::URL::ParameterHandling::inPostData)
            .withExtraHeaders(extraHeaders)
            .withConnectionTimeoutMs(timeoutMs)
            .withStatusCode(&statusCode));

    if (!stream) {
        resp.diagnostic = "BYOK endpoint unreachable (HTTP " + std::to_string(statusCode) + ").";
        return resp;
    }

    const std::string raw = readSseOrJsonStream(*stream, prefs.assistByokProvider, onProgress, cancelFlag);
    if (cancelFlag && cancelFlag->load(std::memory_order_acquire)) {
        resp.diagnostic = "Request cancelled.";
        return resp;
    }
    std::string parseErr;
    if (!AssistByokClient::extractCandidatePatchJson(raw, resp.candidatePatchJson, parseErr)) {
        resp.diagnostic = parseErr + " (HTTP " + std::to_string(statusCode) + ").";
        return resp;
    }

    resp.success = true;
    resp.diagnostic = "BYOK HTTP " + std::to_string(statusCode > 0 ? statusCode : 200) + " candidate parsed.";
    return resp;
}

} // namespace

bool AssistByokClient::isConfigured(const StudioPreferences& prefs) noexcept
{
    if (prefs.assistByokProvider.empty() || prefs.assistByokProvider == "Offline")
        return false;
    if (prefs.assistByokProvider == "Ollama")
        return !resolveEndpoint(prefs).empty();
    if (prefs.assistByokProvider == "Custom")
        return !prefs.assistByokEndpoint.empty();
    return !prefs.assistByokApiKey.empty() && !resolveEndpoint(prefs).empty();
}

std::string AssistByokClient::resolveEndpoint(const StudioPreferences& prefs)
{
    if (!prefs.assistByokEndpoint.empty())
        return prefs.assistByokEndpoint;
    if (prefs.assistByokProvider == "Ollama")
        return "http://127.0.0.1:11434/api/chat";
    if (prefs.assistByokProvider == "OpenAI")
        return "https://api.openai.com/v1/chat/completions";
    if (prefs.assistByokProvider == "Anthropic")
        return "https://api.anthropic.com/v1/messages";
    if (prefs.assistByokProvider == "Gemini") {
        const std::string mdl = prefs.assistByokModel.empty() ? "gemini-2.5-flash" : prefs.assistByokModel;
        return "https://generativelanguage.googleapis.com/v1beta/models/" + mdl + ":generateContent";
    }
    return {};
}

nlohmann::json AssistByokClient::buildStructuredRequestPayload(
    const StudioPreferences& prefs,
    std::string_view prompt,
    const model::PatchDocument& doc,
    const model::AssistExecutionOptions& options)
{
    const std::string effortStr = options.effort == model::AssistEffortTier::Quick ? "Quick"
        : (options.effort == model::AssistEffortTier::Crafted ? "Crafted" : "Standard");
    const std::string scopeStr = options.scope == model::AssistEditScope::UiAndShaderOnly ? "UiAndShaderOnly"
        : (options.scope == model::AssistEditScope::BackendDspOnly ? "BackendDspOnly"
           : (options.scope == model::AssistEditScope::ModifyCurrent ? "ModifyCurrent" : "CreateNew"));
    nlohmann::json payload{
        {"provider", prefs.assistByokProvider},
        {"model", prefs.assistByokModel.empty() ? "default" : prefs.assistByokModel},
        {"maxTokens", resolveMaxTokensForEffort(effortStr)},
        {"scope", scopeStr},
        {"system", buildSystemInstructions(options, prompt, doc.scene().useWebViewUi)},
        {"userPrompt", std::string(prompt)},
        {"effort", effortStr},
        {"history", extractHistoryArray(doc.assistHistory())},
        {"patchOutline", model::AssistEngine::buildStructuralOutline(doc)}
    };
    if (!options.attachedAudioDescriptor.empty())
        payload["attachedAudioRef"] = options.attachedAudioDescriptor;
    if (!options.conversationHistory.empty()) {
        nlohmann::json rt = nlohmann::json::array();
        const size_t start = options.conversationHistory.size() > 3 ? (options.conversationHistory.size() - 3) : 0;
        for (size_t i = start; i < options.conversationHistory.size(); ++i) {
            rt.push_back({{"prompt", options.conversationHistory[i].first},
                          {"summary", options.conversationHistory[i].second}});
        }
        payload["recentTurns"] = std::move(rt);
    }
    if (options.restrictToSelection && (!options.selectedNodeIds.empty() || !options.selectedWidgetIds.empty())) {
        nlohmann::json selScope;
        selScope["nodeIds"] = options.selectedNodeIds;
        selScope["widgetIds"] = options.selectedWidgetIds;
        nlohmann::json selNodes = nlohmann::json::array();
        for (uint64_t nid : options.selectedNodeIds) {
            if (const auto* n = doc.findNodeRecursive(nid))
                selNodes.push_back({{"id", n->id}, {"typeId", n->typeId}, {"label", n->label}});
        }
        if (!selNodes.empty()) selScope["nodes"] = std::move(selNodes);
        nlohmann::json selWidgets = nlohmann::json::array();
        for (uint64_t wid : options.selectedWidgetIds) {
            if (const auto* w = doc.scene().findWidget(wid))
                selWidgets.push_back({{"id", w->id}, {"kind", model::widgetKindToStr(w->kind)}, {"label", w->label}});
        }
        if (!selWidgets.empty()) selScope["widgets"] = std::move(selWidgets);
        payload["selectionScope"] = std::move(selScope);
    }
    auto imgs = loadReferenceImagesJson(options);
    if (!imgs.empty())
        payload["referenceImages"] = std::move(imgs);
    return payload;
}

bool AssistByokClient::extractCandidatePatchJson(
    std::string_view rawBody,
    nlohmann::json& outPatchJson,
    std::string& errOut)
{
    try {
        const auto acceptPatchObj = [&](const nlohmann::json& cand) -> bool {
            if (!cand.is_object())
                return false;
            if (cand.contains("graph") && cand["graph"].is_object() && cand["graph"].contains("nodes")) {
                outPatchJson = cand;
                if (!outPatchJson.contains("schemaVersion"))
                    outPatchJson["schemaVersion"] = 1;
                return true;
            }
            if (cand.contains("nodes") && cand["nodes"].is_array()) {
                outPatchJson = {
                    {"schemaVersion", cand.value("schemaVersion", 1)},
                    {"meta", cand.value("meta", nlohmann::json::object())},
                    {"graph", {
                        {"nodes", cand["nodes"]},
                        {"cables", cand.value("cables", nlohmann::json::array())}
                    }}
                };
                if (cand.contains("scene")) outPatchJson["scene"] = cand["scene"];
                return true;
            }
            if (cand.contains("scene") || cand.contains("paramUpdates") || cand.contains("addNodes")
                || cand.contains("removeNodeIds") || cand.contains("customFragmentShader")
                || cand.contains("shader") || cand.contains("webUiHtml") || cand.contains("webUiCss")
                || cand.contains("webUiJs")) {
                outPatchJson = cand;
                outPatchJson["partial"] = true;
                return true;
            }
            return false;
        };

        const auto parsed = parseWithBareTokenRepair(rawBody);
        if (acceptPatchObj(parsed))
            return true;

        std::string content;
        if (parsed.contains("choices") && parsed["choices"].is_array() && !parsed["choices"].empty())
            content = parsed["choices"][0]["message"].value("content", "");
        else if (parsed.contains("message") && parsed["message"].is_object())
            content = parsed["message"].value("content", "");
        else if (parsed.contains("content") && parsed["content"].is_array() && !parsed["content"].empty())
            content = parsed["content"][0].value("text", "");
        else if (parsed.contains("candidates") && parsed["candidates"].is_array() && !parsed["candidates"].empty()) {
            const auto& parts = parsed["candidates"][0]["content"]["parts"];
            if (parts.is_array() && !parts.empty())
                content = parts[0].value("text", "");
        }

        if (!content.empty()) {
            const auto inner = parseWithBareTokenRepair(content);
            if (acceptPatchObj(inner))
                return true;
        }
        errOut = "BYOK JSON missing valid PatchDocument graph.nodes";
    } catch (const std::exception& e) {
        errOut = std::string("BYOK parse failed: ") + e.what();
    }
    return false;
}

ByokResponse AssistByokClient::tryRequestPatchJson(
    const StudioPreferences& prefs,
    std::string_view prompt,
    const model::PatchDocument& doc,
    const model::AssistExecutionOptions& options)
{
    ByokResponse resp;
    if (!isConfigured(prefs)) {
        resp.usedRemote = false;
        resp.diagnostic = "Using built-in 100% offline Plugit Assist engine.";
        return resp;
    }
    const auto structured = buildStructuredRequestPayload(prefs, prompt, doc, options);
    return executeByokHttp(prefs, structured, 25000);
}

void AssistByokClient::requestPatchJsonAsync(
    StudioPreferences prefs,
    std::string prompt,
    nlohmann::json docSnapshotJson,
    nlohmann::json outlineJson,
    model::AssistExecutionOptions options,
    std::shared_ptr<std::atomic<bool>> cancelFlag,
    std::function<void(ByokResponse)> onComplete,
    std::function<void(std::string)> onProgress)
{
    const std::string effortStr = options.effort == model::AssistEffortTier::Quick ? "Quick"
        : (options.effort == model::AssistEffortTier::Crafted ? "Crafted" : "Standard");
    nlohmann::json histArr = nlohmann::json::array();
    if (docSnapshotJson.is_object() && docSnapshotJson.contains("assistHistory") && docSnapshotJson["assistHistory"].is_array()) {
        const auto& ah = docSnapshotJson["assistHistory"];
        const size_t start = (ah.size() > 6) ? (ah.size() - 6) : 0;
        for (size_t i = start; i < ah.size(); ++i) {
            if (ah[i].is_object() && !ah[i].value("prompt", "").empty()) {
                histArr.push_back({{"prompt", ah[i].value("prompt", "")}, {"summary", ah[i].value("summary", "")}});
            }
        }
    }

    const std::string scopeStr = options.scope == model::AssistEditScope::UiAndShaderOnly ? "UiAndShaderOnly"
        : (options.scope == model::AssistEditScope::BackendDspOnly ? "BackendDspOnly"
           : (options.scope == model::AssistEditScope::ModifyCurrent ? "ModifyCurrent" : "CreateNew"));
    const bool existingUsesWeb = docSnapshotJson.is_object()
        && docSnapshotJson.contains("scene") && docSnapshotJson["scene"].is_object()
        && docSnapshotJson["scene"].value("useWebViewUi", false);
    nlohmann::json structured = {
        {"provider", prefs.assistByokProvider},
        {"model", prefs.assistByokModel.empty() ? "default" : prefs.assistByokModel},
        {"maxTokens", resolveMaxTokensForEffort(effortStr)},
        {"scope", scopeStr},
        {"system", buildSystemInstructions(options, prompt, existingUsesWeb)},
        {"userPrompt", prompt},
        {"effort", effortStr},
        {"history", std::move(histArr)},
        {"patchOutline", std::move(outlineJson)}
    };
    auto imgs = loadReferenceImagesJson(options);
    if (!imgs.empty())
        structured["referenceImages"] = std::move(imgs);

    auto* pool = sharedByokPool();
    if (!pool) return;
    pool->addJob([prefs = std::move(prefs), structured = std::move(structured),
                  prompt = std::move(prompt), docSnapshotJson = std::move(docSnapshotJson),
                  options,
                  cancelFlag = std::move(cancelFlag), onComplete = std::move(onComplete),
                  onProgress = std::move(onProgress)]() mutable {
        if (cancelFlag && cancelFlag->load(std::memory_order_acquire))
            return;

        auto postProgress = [&](std::string msg) {
            if (!onProgress || sharedByokPoolHolder().shuttingDown.load(std::memory_order_acquire)
                || (cancelFlag && cancelFlag->load(std::memory_order_acquire))
                || juce::MessageManager::getInstanceWithoutCreating() == nullptr)
                return;
            juce::MessageManager::callAsync([m = std::move(msg), cancelFlag, cb = onProgress]() mutable {
                if (cancelFlag && cancelFlag->load(std::memory_order_acquire)) return;
                cb(std::move(m));
            });
        };

        ByokResponse r = isConfigured(prefs)
            ? executeByokHttp(prefs, structured, 30000, onProgress ? postProgress : std::function<void(std::string)>{}, cancelFlag)
            : ByokResponse{};

        // Validator-Retry loop: apply candidate against cloned snapshot (handles partial deltas properly)
        if (r.success && !(cancelFlag && cancelFlag->load(std::memory_order_acquire))) {
            nodes::NodeRegistry tmpReg;
            nodes::registerAllBuiltinNodes(tmpReg);
            model::PatchDocument candDoc;
            if (options.scope != model::AssistEditScope::CreateNew && docSnapshotJson.is_object())
                candDoc.fromJson(docSnapshotJson, tmpReg);
            auto dryOpts = options;
            dryOpts.dryRunDiffOnly = true;
            dryOpts.recordUndo = false;
            const auto turn = model::AssistEngine::applyExternalPatchJson(
                candDoc, r.candidatePatchJson, prompt, dryOpts, tmpReg);
            if (turn.validation.errorCount > 0 || !turn.validation.sanity.compiledOk) {
                postProgress("Validator-Retry (" + std::to_string(turn.validation.errorCount) + " errs)...");
                nlohmann::json retryPayload = structured;
                nlohmann::json retryHist = retryPayload.contains("history") ? retryPayload["history"] : nlohmann::json::array();
                retryHist.push_back({{"prompt", structured["userPrompt"]}, {"summary", r.candidatePatchJson.dump()}});
                retryPayload["history"] = std::move(retryHist);
                retryPayload["userPrompt"] = "Fix every PatchValidator error/warning below and return corrected valid JSON ONLY:\n"
                    + model::PatchValidator::formatCopyableReport(turn.validation);
                const ByokResponse r2 = executeByokHttp(prefs, retryPayload, 30000,
                                                        onProgress ? postProgress : std::function<void(std::string)>{}, cancelFlag);
                if (r2.success) {
                    r = r2;
                    r.diagnostic += " (validator-repaired)";
                }
            }
        }

        if (sharedByokPoolHolder().shuttingDown.load(std::memory_order_acquire)
            || (cancelFlag && cancelFlag->load(std::memory_order_acquire))
            || juce::MessageManager::getInstanceWithoutCreating() == nullptr)
            return;
        juce::MessageManager::callAsync([r = std::move(r), cancelFlag, cb = std::move(onComplete)]() mutable {
            if (cancelFlag && cancelFlag->load(std::memory_order_acquire))
                return;
            if (cb)
                cb(std::move(r));
        });
    });
}

void AssistByokClient::testEndpointAsync(
    StudioPreferences prefs,
    nlohmann::json probeOutlineJson,
    std::shared_ptr<std::atomic<bool>> cancelFlag,
    std::function<void(bool ok, std::string message)> onComplete)
{
    if (!isConfigured(prefs)) {
        if (onComplete) {
            if (prefs.assistByokProvider == "Offline") {
                nodes::NodeRegistry tmpReg;
                nodes::registerAllBuiltinNodes(tmpReg);
                onComplete(true, "Offline Deterministic Engine READY (" + std::to_string(tmpReg.count())
                                     + " nodes, 0 API keys required).");
            } else {
                onComplete(false, "Incomplete BYOK settings (missing API key or endpoint URL).");
            }
        }
        return;
    }

    const std::string endpoint = resolveEndpoint(prefs);
    if (endpoint.rfind("http://", 0) != 0 && endpoint.rfind("https://", 0) != 0) {
        if (onComplete)
            onComplete(false, "Invalid endpoint URL (must start with http:// or https://).");
        return;
    }

    model::AssistExecutionOptions opts;
    opts.effort = model::AssistEffortTier::Quick;
    const nlohmann::json structured = {
        {"provider", prefs.assistByokProvider},
        {"model", prefs.assistByokModel.empty() ? "default" : prefs.assistByokModel},
        {"system", "Reply strictly with JSON {\"schemaVersion\":1,\"graph\":{\"nodes\":[],\"cables\":[]}}."},
        {"userPrompt", "Connectivity probe"},
        {"effort", "Quick"},
        {"patchOutline", std::move(probeOutlineJson)}
    };

    auto* pool = sharedByokPool();
    if (!pool) return;
    pool->addJob([prefs = std::move(prefs), structured, cancelFlag = std::move(cancelFlag),
                  onComplete = std::move(onComplete)]() mutable {
        if (cancelFlag && cancelFlag->load(std::memory_order_acquire))
            return;
        const auto resp = executeByokHttp(prefs, structured, 4500);
        const bool ok = resp.success;
        const std::string msg = ok
            ? ("Connected to " + prefs.assistByokProvider + ": " + resp.diagnostic)
            : (prefs.assistByokProvider + " probe failed: " + resp.diagnostic);
        if (sharedByokPoolHolder().shuttingDown.load(std::memory_order_acquire)
            || (cancelFlag && cancelFlag->load(std::memory_order_acquire))
            || juce::MessageManager::getInstanceWithoutCreating() == nullptr)
            return;
        juce::MessageManager::callAsync([ok, msg, cancelFlag, cb = std::move(onComplete)]() {
            if (cancelFlag && cancelFlag->load(std::memory_order_acquire))
                return;
            if (cb)
                cb(ok, msg);
        });
    });
}

} // namespace plugit::editor
