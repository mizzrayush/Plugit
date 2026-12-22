#pragma once
#include <cstddef>
#include <cstdint>
#include <nlohmann/json.hpp>
#include <string>
#include <string_view>
#include <vector>

namespace plugit::nodes {
class NodeRegistry;
}

namespace plugit::model {

enum class AssistEditScope : uint8_t;

struct AiGenerationLimits {
    static constexpr size_t kMaxAiNodes = 128;
    static constexpr size_t kMaxAiCables = 256;
    static constexpr size_t kMaxAiWidgets = 64;
    static constexpr size_t kMaxGlslBytes = 32768;
    static constexpr int kMaxGlslLoopBound = 128;
    static constexpr int kMaxGlslNestedLoopProduct = 192;
    static constexpr int kMaxGlslLoopDepth = 3;
    static constexpr size_t kMaxWebUiHtmlBytes = 65536;
    static constexpr size_t kMaxWebUiCssBytes = 32768;
    static constexpr size_t kMaxWebUiJsBytes = 49152;
    static constexpr size_t kMinValidWebUiHtmlNonWsChars = 24;
    static constexpr size_t kMaxDatitSourceBytes = 16384;
    static constexpr size_t kMaxLocalContextSliceChars = 9000;
    static constexpr int kMaxSubgraphDepth = 4;
    static constexpr float kMaxNodeCoordAbs = 4000.0f;
    static constexpr float kMinPanelWidth = 600.0f;
    static constexpr float kMaxPanelWidth = 2400.0f;
    static constexpr float kMinPanelHeight = 320.0f;
    static constexpr float kMaxPanelHeight = 1600.0f;
    static constexpr float kMinWidgetWidth = 24.0f;
    static constexpr float kMinWidgetHeight = 18.0f;
};

struct AiSamplingProfile {
    float temperature = 0.20f;
    float topP = 0.80f;
    float minP = 0.05f;
    int topK = 24;
    int penaltyLastN = 64;
    float repeatPenalty = 1.08f;
    float freqPenalty = 0.02f;
    int maxPassSeconds = 180;
};

class AiGenerationPolicy {
public:
    [[nodiscard]] static AiSamplingProfile samplingProfileFor(
        AssistEditScope scope,
        int maxTokensOverride = 0) noexcept;

    [[nodiscard]] static bool promptExplicitlyRequestsWebView(std::string_view prompt);
    [[nodiscard]] static bool promptRequestsDestructiveClear(std::string_view prompt);

    [[nodiscard]] static bool detectDegenerateRepetition(
        std::string_view text,
        std::string* reasonOut = nullptr);

    [[nodiscard]] static bool validateGlslFragmentShaderSafety(
        std::string_view glsl,
        std::string* reasonOut = nullptr);

    // Returns false and forces sceneObj["useWebViewUi"] = false if HTML is missing/stub.
    static bool sanitizeOfflineWebUiPayload(
        nlohmann::json& sceneObj,
        std::vector<std::string>* warningsOut = nullptr);

    static void enforceColorAndContrastRules(nlohmann::json& sceneObj);

    static void enforceSceneAndWidgetLimits(
        nlohmann::json& sceneObj,
        const nodes::NodeRegistry& registry,
        const nlohmann::json* graphObj = nullptr);

    static void enforceGraphAndAudioSafetyLimits(
        nlohmann::json& graphObj,
        const nodes::NodeRegistry& registry);

    [[nodiscard]] static nlohmann::json compactContextSliceForBudget(
        const nlohmann::json& slice,
        size_t maxChars = AiGenerationLimits::kMaxLocalContextSliceChars);
};

} // namespace plugit::model
