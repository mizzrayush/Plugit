#pragma once
#include <juce_core/juce_core.h>
#include "plugit/editor/StudioPreferences.h"
#include "plugit/model/AssistEngine.h"
#include <atomic>
#include <functional>
#include <memory>
#include <string>

namespace plugit::editor {

struct ByokResponse {
    bool usedRemote = false;
    bool success = false;
    nlohmann::json candidatePatchJson;
    std::string diagnostic;
};

class AssistByokClient {
public:
    [[nodiscard]] static bool isConfigured(const StudioPreferences& prefs) noexcept;

    [[nodiscard]] static std::string resolveEndpoint(const StudioPreferences& prefs);

    [[nodiscard]] static nlohmann::json buildStructuredRequestPayload(
        const StudioPreferences& prefs,
        std::string_view prompt,
        const model::PatchDocument& doc,
        const model::AssistExecutionOptions& options);

    // Extracts valid PatchDocument JSON from OpenAI/Anthropic/Gemini/Ollama/Custom or fenced markdown text
    [[nodiscard]] static bool extractCandidatePatchJson(std::string_view rawBody, nlohmann::json& outPatchJson, std::string& errOut);

    // Synchronous call (for headless tests & worker pool threads). Returns usedRemote=false cleanly when Offline.
    [[nodiscard]] static ByokResponse tryRequestPatchJson(
        const StudioPreferences& prefs,
        std::string_view prompt,
        const model::PatchDocument& doc,
        const model::AssistExecutionOptions& options);

    // Non-blocking async request onto background ThreadPool; delivers result safely on Message Thread.
    static void requestPatchJsonAsync(
        StudioPreferences prefs,
        std::string prompt,
        nlohmann::json docSnapshotJson,
        nlohmann::json outlineJson,
        model::AssistExecutionOptions options,
        std::shared_ptr<std::atomic<bool>> cancelFlag,
        std::function<void(ByokResponse)> onComplete,
        std::function<void(std::string)> onProgress = nullptr);

    // Non-blocking endpoint connectivity check (with API key header validation).
    static void testEndpointAsync(
        StudioPreferences prefs,
        nlohmann::json probeOutlineJson,
        std::shared_ptr<std::atomic<bool>> cancelFlag,
        std::function<void(bool ok, std::string message)> onComplete);
};

} // namespace plugit::editor
