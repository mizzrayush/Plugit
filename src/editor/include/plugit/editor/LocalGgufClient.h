#pragma once
#include "plugit/editor/AssistByokClient.h"
#include "plugit/editor/StudioPreferences.h"
#include "plugit/model/AssistEngine.h"
#include "plugit/model/PatchDocument.h"
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <string_view>

namespace plugit::editor {

struct GgufFileInfo {
    bool exists = false;
    bool validMagic = false;
    bool isPlaceholder = false;
    uint64_t sizeBytes = 0;
    uint32_t version = 0;
    uint64_t tensorCount = 0;
    uint64_t kvCount = 0;
    std::string resolvedPath;
    std::string diagnostic;
};

struct LocalLlmHardwareStatus {
    bool compiledWithLlama = false;
    bool compiledWithGpuOffload = false;
    std::string gpuBackend{"CPU"};
    std::string detectedGpuName{"Unknown / Software"};
    uint64_t detectedGpuVramMb = 0;
    int cpuThreads = 4;
    int effectiveGpuLayers = 0;
    bool willUseGpu = false;
    std::string summaryText;
};

class LocalGgufClient {
public:
    [[nodiscard]] static std::filesystem::path defaultModelPath();
    [[nodiscard]] static std::filesystem::path resolveModelPath(const StudioPreferences& prefs);
    [[nodiscard]] static GgufFileInfo inspectModelFile(const std::filesystem::path& path);
    [[nodiscard]] static LocalLlmHardwareStatus probeHardwareStatus(const StudioPreferences& prefs);
    [[nodiscard]] static bool isRealModelReady(const StudioPreferences& prefs);

    [[nodiscard]] static std::string buildLocalSystemInstructions(
        const model::AssistExecutionOptions& options,
        std::string_view prompt);

    [[nodiscard]] static bool hasCompleteTopLevelJsonObject(std::string_view text);

    [[nodiscard]] static int resolveMaxGenerationTokens(
        const StudioPreferences& prefs,
        const model::AssistExecutionOptions& options) noexcept;

    static void requestPatchJsonAsync(
        StudioPreferences prefs,
        std::string prompt,
        nlohmann::json docSnapshotJson,
        nlohmann::json contextSliceJson,
        model::AssistExecutionOptions options,
        std::shared_ptr<std::atomic<bool>> cancelFlag,
        std::function<void(ByokResponse)> onComplete,
        std::function<void(std::string)> onProgress = {});

    static void unloadCachedModel();
};

} // namespace plugit::editor
