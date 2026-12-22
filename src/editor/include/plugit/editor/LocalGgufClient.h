#pragma once
#include "plugit/editor/AssistByokClient.h"
#include "plugit/editor/StudioPreferences.h"
#include "plugit/model/AssistEngine.h"
#include "plugit/model/PatchDocument.h"
#include <array>
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <string_view>

namespace plugit::editor {

enum class LocalLoraRole : uint8_t {
    None = 0,
    Dsp  = 1,
    Ui   = 2,
    Edit = 3,
    Game = 4
};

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

struct LoraAdapterInfo {
    LocalLoraRole role = LocalLoraRole::None;
    std::string roleKey;   // "dsp" | "ui" | "edit" | "game"
    std::string fileName;  // "lora_dsp.gguf", etc.
    GgufFileInfo fileInfo;
    bool ready = false;    // exists && validMagic && !isPlaceholder (tensorCount > 0 && size >= 64 KB)
};

struct MultiLoraSuiteStatus {
    std::filesystem::path loraDirectory;
    std::filesystem::path grammarPath;
    bool grammarReady = false;
    std::array<LoraAdapterInfo, 4> adapters{};
    int readyCount = 0;
    int placeholderCount = 0;
    bool twoStageCreateReady = false;
    std::string summaryText;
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
    [[nodiscard]] static std::filesystem::path resolveLoraDirectory(const StudioPreferences& prefs);
    [[nodiscard]] static std::filesystem::path resolveGrammarPath(const StudioPreferences& prefs);
    [[nodiscard]] static std::string loadGrammarTextOrFallback(const StudioPreferences& prefs);

    [[nodiscard]] static GgufFileInfo inspectModelFile(const std::filesystem::path& path);
    [[nodiscard]] static LoraAdapterInfo inspectLoraAdapterFile(LocalLoraRole role, const std::filesystem::path& path);
    [[nodiscard]] static MultiLoraSuiteStatus inspectMultiLoraSuite(const StudioPreferences& prefs);

    [[nodiscard]] static LocalLlmHardwareStatus probeHardwareStatus(const StudioPreferences& prefs);
    [[nodiscard]] static bool isRealModelReady(const StudioPreferences& prefs);

    [[nodiscard]] static LocalLoraRole selectLoraForRequest(
        const StudioPreferences& prefs,
        const model::AssistExecutionOptions& options,
        std::string_view prompt,
        const nlohmann::json& contextSliceJson,
        bool* outRunTwoStageCreate = nullptr);

    [[nodiscard]] static std::string buildLocalSystemInstructions(
        const model::AssistExecutionOptions& options,
        std::string_view prompt,
        bool existingSceneUsesWebView = false);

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
    static void unloadCachedModelAsync();
    [[nodiscard]] static bool isModelLoadedInMemory() noexcept;
    [[nodiscard]] static int computeIdleUnloadDelayMs(uint64_t availPhysMb, uint32_t memoryLoadPct) noexcept;
};

} // namespace plugit::editor
