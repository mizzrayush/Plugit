#include "plugit/editor/AssistByokClient.h"
#include "plugit/model/McpDocsIndex.h"
#include "plugit/nodes/CoreNodes.h"
#include <juce_events/juce_events.h>
#include <algorithm>
#include <sstream>

namespace plugit::editor {

namespace {

juce::ThreadPool& sharedByokPool()
{
    static juce::ThreadPool kPool(2);
    return kPool;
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

std::string buildSystemInstructions(const model::AssistExecutionOptions& options, std::string_view prompt)
{
    std::ostringstream sys;
    sys << "You are Plugit Studio AI Assistant. Output ONLY strictly valid JSON matching Plugit v1/v2 PatchDocument schema:\n"
        << "{\"schemaVersion\":1,\"meta\":{\"name\":\"...\",\"pluginRole\":\"instrument|effect\"},"
        << "\"graph\":{\"nodes\":[{\"id\":1,\"typeId\":\"...\",\"label\":\"...\",\"pos\":{\"x\":100,\"y\":100},\"params\":{}}],"
        << "\"cables\":[{\"id\":2,\"signalType\":\"Audio|CV|Midi|Data\",\"srcNodeId\":1,\"srcPort\":0,\"dstNodeId\":2,\"dstPort\":0}]},"
        << "\"scene\":{\"width\":920,\"height\":520,\"backgroundColor\":4279046684,\"accentColor\":4280472558,"
        << "\"panelTitle\":\"...\",\"widgets\":[]}}\n"
        << "CRITICAL RULES: Every audio-producing patch needs core.audio_out; synth polyphonic voices use core.midi_in -> mod.poly_module "
        << "(containing poly.voice_info + poly.audio_out); set util.gain gain=0 when driven by mod.adsr -> modCv.\n";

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
        if (!f.existsAsFile() || f.getSize() <= 0 || f.getSize() > 4 * 1024 * 1024)
            continue;
        juce::MemoryBlock mb;
        if (f.loadFileAsData(mb) && mb.getSize() > 0) {
            arr.push_back({
                {"mimeType", mime},
                {"base64", juce::Base64::toBase64(mb.getData(), mb.getSize()).toStdString()}
            });
        }
    }
    return arr;
}

ByokResponse executeByokHttp(
    const StudioPreferences& prefs,
    const nlohmann::json& structuredPayload,
    int timeoutMs)
{
    ByokResponse resp;
    resp.usedRemote = true;

    const std::string endpoint = AssistByokClient::resolveEndpoint(prefs);
    if (endpoint.empty()) {
        resp.diagnostic = "Empty BYOK endpoint URL.";
        return resp;
    }

    nlohmann::json refImgs = nlohmann::json::array();
    nlohmann::json textPayload = structuredPayload;
    if (textPayload.contains("referenceImages") && textPayload["referenceImages"].is_array()) {
        refImgs = textPayload["referenceImages"];
        textPayload.erase("referenceImages");
    }
    const std::string userText = textPayload.dump();

    nlohmann::json httpBody;
    juce::String extraHeaders = "Content-Type: application/json\r\n";

    if (prefs.assistByokProvider == "Ollama") {
        nlohmann::json userMsg = {{"role", "user"}, {"content", userText}};
        if (!refImgs.empty()) {
            nlohmann::json b64List = nlohmann::json::array();
            for (const auto& im : refImgs)
                b64List.push_back(im.value("base64", ""));
            userMsg["images"] = std::move(b64List);
        }
        httpBody = {
            {"model", prefs.assistByokModel.empty() ? "llama3.2" : prefs.assistByokModel},
            {"stream", false},
            {"format", "json"},
            {"messages", {
                {{"role", "system"}, {"content", structuredPayload["system"]}},
                std::move(userMsg)
            }}
        };
    } else if (prefs.assistByokProvider == "Anthropic") {
        extraHeaders += "x-api-key: " + juce::String(prefs.assistByokApiKey) + "\r\nanthropic-version: 2023-06-01\r\n";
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
        httpBody = {
            {"model", prefs.assistByokModel.empty() ? "claude-sonnet-4-20250514" : prefs.assistByokModel},
            {"max_tokens", 4096},
            {"system", structuredPayload["system"]},
            {"messages", {std::move(userMsg)}}
        };
    } else if (prefs.assistByokProvider == "Gemini") {
        extraHeaders += "x-goog-api-key: " + juce::String(prefs.assistByokApiKey) + "\r\n";
        nlohmann::json parts = nlohmann::json::array({{{"text", userText}}});
        for (const auto& im : refImgs) {
            parts.push_back({{"inlineData", {{"mimeType", im.value("mimeType", "image/png")}, {"data", im.value("base64", "")}}}});
        }
        httpBody = {
            {"systemInstruction", {{"parts", {{{"text", structuredPayload["system"]}}}}}},
            {"contents", {{{"role", "user"}, {"parts", std::move(parts)}}}},
            {"generationConfig", {{"responseMimeType", "application/json"}}}
        };
    } else {
        // OpenAI / Custom OpenAI-compatible
        if (!prefs.assistByokApiKey.empty())
            extraHeaders += "Authorization: Bearer " + juce::String(prefs.assistByokApiKey) + "\r\n";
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
        httpBody = {
            {"model", prefs.assistByokModel.empty() ? "gpt-4o-mini" : prefs.assistByokModel},
            {"response_format", {{"type", "json_object"}}},
            {"messages", {
                {{"role", "system"}, {"content", structuredPayload["system"]}},
                std::move(userMsg)
            }}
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
        resp.diagnostic = "BYOK endpoint unreachable (HTTP " + std::to_string(statusCode) + "); fell back to offline Assist.";
        return resp;
    }

    const std::string raw = stream->readEntireStreamAsString().toStdString();
    std::string parseErr;
    if (!AssistByokClient::extractCandidatePatchJson(raw, resp.candidatePatchJson, parseErr)) {
        resp.diagnostic = parseErr + " (HTTP " + std::to_string(statusCode) + "); fell back to offline Assist.";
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
    nlohmann::json payload{
        {"provider", prefs.assistByokProvider},
        {"model", prefs.assistByokModel.empty() ? "default" : prefs.assistByokModel},
        {"system", buildSystemInstructions(options, prompt)},
        {"userPrompt", std::string(prompt)},
        {"effort", options.effort == model::AssistEffortTier::Quick ? "Quick"
                   : (options.effort == model::AssistEffortTier::Crafted ? "Crafted" : "Standard")},
        {"patchOutline", model::AssistEngine::buildStructuralOutline(doc)}
    };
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
            return false;
        };

        const auto parsed = nlohmann::json::parse(stripMarkdownFences(rawBody));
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
            const auto inner = nlohmann::json::parse(stripMarkdownFences(content));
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
    nlohmann::json /*docSnapshotJson*/,
    nlohmann::json outlineJson,
    model::AssistExecutionOptions options,
    std::shared_ptr<std::atomic<bool>> cancelFlag,
    std::function<void(ByokResponse)> onComplete)
{
    nlohmann::json structured = {
        {"provider", prefs.assistByokProvider},
        {"model", prefs.assistByokModel.empty() ? "default" : prefs.assistByokModel},
        {"system", buildSystemInstructions(options, prompt)},
        {"userPrompt", prompt},
        {"effort", options.effort == model::AssistEffortTier::Quick ? "Quick"
                   : (options.effort == model::AssistEffortTier::Crafted ? "Crafted" : "Standard")},
        {"patchOutline", std::move(outlineJson)}
    };
    auto imgs = loadReferenceImagesJson(options);
    if (!imgs.empty())
        structured["referenceImages"] = std::move(imgs);

    sharedByokPool().addJob([prefs = std::move(prefs), structured = std::move(structured), cancelFlag = std::move(cancelFlag),
                             onComplete = std::move(onComplete)]() mutable {
        if (cancelFlag && cancelFlag->load(std::memory_order_acquire))
            return;
        ByokResponse r = isConfigured(prefs) ? executeByokHttp(prefs, structured, 30000) : ByokResponse{};
        if (cancelFlag && cancelFlag->load(std::memory_order_acquire))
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
        if (onComplete)
            onComplete(prefs.assistByokProvider == "Offline",
                       prefs.assistByokProvider == "Offline"
                           ? "Offline Deterministic Engine READY (599 nodes, 0 API keys required)."
                           : "Incomplete BYOK settings (missing API key or endpoint URL).");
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

    sharedByokPool().addJob([prefs = std::move(prefs), structured, cancelFlag = std::move(cancelFlag),
                             onComplete = std::move(onComplete)]() mutable {
        if (cancelFlag && cancelFlag->load(std::memory_order_acquire))
            return;
        const auto resp = executeByokHttp(prefs, structured, 4500);
        const bool ok = resp.success;
        const std::string msg = ok
            ? ("Connected to " + prefs.assistByokProvider + ": " + resp.diagnostic)
            : (prefs.assistByokProvider + " probe failed: " + resp.diagnostic);
        if (cancelFlag && cancelFlag->load(std::memory_order_acquire))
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
