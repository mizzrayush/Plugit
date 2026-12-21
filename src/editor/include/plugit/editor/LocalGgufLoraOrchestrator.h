#pragma once
#include "plugit/editor/LocalGgufClient.h"
#include <nlohmann/json.hpp>
#include <string>
#include <string_view>

namespace plugit::editor {

class LocalGgufLoraOrchestrator {
public:
    [[nodiscard]] static const char* roleKey(LocalLoraRole role) noexcept;
    [[nodiscard]] static const char* loraFileName(LocalLoraRole role) noexcept;
    [[nodiscard]] static const char* embeddedJsonGbnf() noexcept;

    [[nodiscard]] static bool isGameCreatePrompt(
        std::string_view prompt,
        const nlohmann::json& contextSliceJson);

    [[nodiscard]] static nlohmann::json buildStage1DspContextSlice(
        std::string_view prompt,
        const nlohmann::json& baseCreateContext);

    [[nodiscard]] static nlohmann::json buildStage2UiContextSlice(
        std::string_view prompt,
        const nlohmann::json& dspResultJson,
        const model::AssistExecutionOptions& options);

    [[nodiscard]] static std::string buildStage2UiPrompt(
        std::string_view userPrompt,
        const nlohmann::json& stage2UiCtx);

    [[nodiscard]] static bool mergeTwoStageCreateResults(
        std::string_view prompt,
        const nlohmann::json& dspResultJson,
        const nlohmann::json& uiResultJson,
        const model::AssistExecutionOptions& options,
        nlohmann::json& outFullPatchJson,
        std::string& outError);
};

} // namespace plugit::editor
