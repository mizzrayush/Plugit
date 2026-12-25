#pragma once
#include "plugit/core/NodeProcessor.h"
#include "plugit/core/host/Vst3CatalogTypes.h"
#include "plugit/core/host/Vst3IpcProtocol.h"
#include "plugit/nodes/Vst3AudioBridge.h"

#include <array>
#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace plugit::nodes {

// Sandboxed third-party VST3 host node (`"host.vst3"`).
// Audio processing runs strictly lock-free over shared memory via Vst3AudioBridge;
// Message-Thread supervision spawns and manages PlugitHostWorker out of process.
class Vst3HostNode final : public plugit::core::NodeProcessor {
public:
    static constexpr uint32_t kMaxExposedParams = 32;
    static constexpr uint32_t kMaxPairedInPins = 16;
    static constexpr uint32_t kMaxReadOnlyOutPins = 8;

    Vst3HostNode();
    ~Vst3HostNode() override = default;

    [[nodiscard]] const char* getTypeId() const noexcept override { return "host.vst3"; }
    [[nodiscard]] std::span<const plugit::core::PortDescriptor> getPorts() const noexcept override;
    [[nodiscard]] std::span<const plugit::core::ParameterDescriptor> getParameters() const noexcept override;

    void prepare(double sampleRate, size_t maxSubBlockSize) override;
    void reset() noexcept override;
    void setParameter(uint32_t paramIndex, float value) noexcept override;

    void processSubBlock(const plugit::core::ProcessContext& ctx,
                         std::span<const plugit::core::PortView> inputs,
                         std::span<plugit::core::PortView> outputs) noexcept override;

    [[nodiscard]] bool readVisualTelemetry(plugit::core::NodeVisualTelemetry& out) const noexcept override;
    [[nodiscard]] uint32_t getLatencySamples() const noexcept override;

    // -------------------------------------------------------------------------
    // Message-Thread Configuration & State APIs (called by Supervisor / Editor)
    // -------------------------------------------------------------------------
    [[nodiscard]] std::shared_ptr<Vst3AudioBridge> audioBridge() const noexcept { return bridge_; }

    void applyCatalogMetadata(const plugit::core::host::ScannedVst3Plugin& meta);
    [[nodiscard]] const plugit::core::host::ScannedVst3Plugin& pluginMetadata() const noexcept { return metadata_; }

    void setPluginPath(std::string path);
    [[nodiscard]] const std::string& pluginPath() const noexcept { return pluginPath_; }

    void setPluginUid(std::string uid) { pluginUid_ = std::move(uid); }
    [[nodiscard]] const std::string& pluginUid() const noexcept { return pluginUid_; }

    void setPluginDisplayName(std::string name) { pluginDisplayName_ = std::move(name); }
    [[nodiscard]] const std::string& pluginDisplayName() const noexcept { return pluginDisplayName_; }

    void setStateChunkBase64(std::string b64) { stateChunkBase64_ = std::move(b64); }
    [[nodiscard]] const std::string& stateChunkBase64() const noexcept { return stateChunkBase64_; }

    void setEditorThumbnailBase64(std::string b64) { editorThumbnailBase64_ = std::move(b64); }
    [[nodiscard]] const std::string& editorThumbnailBase64() const noexcept { return editorThumbnailBase64_; }

    void setCurrentProgramIndex(int index) noexcept { currentProgramIndex_ = index; }
    [[nodiscard]] int currentProgramIndex() const noexcept { return currentProgramIndex_; }

    void setBypassTailMode(plugit::core::host::BypassTailMode mode) noexcept
    {
        bypassTailMode_.store(static_cast<uint8_t>(mode), std::memory_order_release);
    }
    [[nodiscard]] plugit::core::host::BypassTailMode bypassTailMode() const noexcept
    {
        return static_cast<plugit::core::host::BypassTailMode>(bypassTailMode_.load(std::memory_order_acquire));
    }

    void setUnusedOutputMode(plugit::core::host::UnusedOutputMode mode) noexcept
    {
        unusedOutputMode_.store(static_cast<uint8_t>(mode), std::memory_order_release);
    }
    [[nodiscard]] plugit::core::host::UnusedOutputMode unusedOutputMode() const noexcept
    {
        return static_cast<plugit::core::host::UnusedOutputMode>(unusedOutputMode_.load(std::memory_order_acquire));
    }

    void setWorkerIsolationMode(plugit::core::host::WorkerIsolationMode mode) noexcept
    {
        isolationMode_.store(static_cast<uint8_t>(mode), std::memory_order_release);
    }
    [[nodiscard]] plugit::core::host::WorkerIsolationMode workerIsolationMode() const noexcept
    {
        return static_cast<plugit::core::host::WorkerIsolationMode>(isolationMode_.load(std::memory_order_acquire));
    }

    // Per-parameter Padlock protection (presets & program changes skip locked slots, up to 1024 params).
    static constexpr uint32_t kMaxPadlockParams = 1024u;
    void setParamPadlocked(uint32_t pluginParamIdx, bool locked) noexcept;
    [[nodiscard]] bool isParamPadlocked(uint32_t pluginParamIdx) const noexcept;
    void setPadlockMask(uint64_t mask) noexcept { padlockMasks_[0].store(mask, std::memory_order_release); }
    [[nodiscard]] uint64_t padlockMask() const noexcept { return padlockMasks_[0].load(std::memory_order_acquire); }

    // Dynamic paired parameter input pins (up to 16) & Read-Only output pins (up to 8).
    void setPairedInputParamIndices(const std::vector<uint32_t>& indices);
    [[nodiscard]] const std::vector<uint32_t>& pairedInputParamIndices() const noexcept { return pairedInputIndicesVec_; }

    void setPairedReadOnlyParamIndices(const std::vector<uint32_t>& indices);
    [[nodiscard]] const std::vector<uint32_t>& pairedReadOnlyParamIndices() const noexcept { return pairedRoIndicesVec_; }

    void setReportedLatencySamples(uint32_t samples) noexcept
    {
        reportedLatencySamples_.store(samples, std::memory_order_release);
    }

    // Consume edge-triggered Data input (`Editor In` > 0.5) on Message Thread.
    [[nodiscard]] bool consumeEditorInEdge(bool& outRequestedOpen) noexcept;

    [[nodiscard]] float readParamValueSnapshot(uint32_t pluginParamIdx) const noexcept;

    // Persistable JSON metadata attached cleanly onto NodeModel / PatchDocument.
    [[nodiscard]] std::string serializeNodeCustomDataJson() const;
    bool applyNodeCustomDataJson(const std::string& jsonStr);

private:
    void rebuildDynamicPortsAndParams();

    std::shared_ptr<Vst3AudioBridge> bridge_;
    plugit::core::host::ScannedVst3Plugin metadata_;

    std::string pluginPath_;
    std::string pluginUid_;
    std::string pluginDisplayName_ = "VST3 Host";
    std::string stateChunkBase64_;
    std::string editorThumbnailBase64_;
    int currentProgramIndex_ = 0;

    std::atomic<uint8_t> bypassTailMode_{static_cast<uint8_t>(plugit::core::host::BypassTailMode::RingOut)};
    std::atomic<uint8_t> unusedOutputMode_{static_cast<uint8_t>(plugit::core::host::UnusedOutputMode::Silence)};
    std::atomic<uint8_t> isolationMode_{static_cast<uint8_t>(plugit::core::host::WorkerIsolationMode::IsolatedPerPlugin)};
    static constexpr size_t kPadlockWords = kMaxPadlockParams / 64u;
    std::array<std::atomic<uint64_t>, kPadlockWords> padlockMasks_{};
    std::atomic<uint32_t> reportedLatencySamples_{0};
    std::atomic<bool> bypassed_{false};

    // Lock-free paired pin index mirrors read on audio thread.
    std::array<uint32_t, kMaxPairedInPins> pairedInputIndices_{};
    std::atomic<uint32_t> pairedInputCount_{0};
    std::array<uint32_t, kMaxReadOnlyOutPins> pairedRoIndices_{};
    std::atomic<uint32_t> pairedRoCount_{0};

    std::vector<uint32_t> pairedInputIndicesVec_;
    std::vector<uint32_t> pairedRoIndicesVec_;

    // Dynamic storage rebuilt ONLY on Message Thread when plugin/pins change.
    std::vector<std::string> portNameStorage_;
    std::vector<plugit::core::PortDescriptor> ports_;
    std::vector<std::string> paramIdStorage_;
    std::vector<std::string> paramNameStorage_;
    std::vector<std::string> paramUnitStorage_;
    std::vector<plugit::core::ParameterDescriptor> params_;
    std::atomic<size_t> paramCount_{1};

    std::array<std::atomic<float>, kMaxExposedParams> paramValues_{};
    std::array<std::atomic<float>, plugit::core::host::kVst3MaxPairedParams> lastReadbackValues_{};

    std::atomic<bool> lastEditorInState_{false};
    std::atomic<bool> pendingEditorToggle_{false};
    std::atomic<bool> pendingEditorOpenVal_{false};
    std::atomic<float> lastOutputPeak_{0.0f};
};

} // namespace plugit::nodes
