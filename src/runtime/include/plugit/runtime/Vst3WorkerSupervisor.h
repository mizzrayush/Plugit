#pragma once
#include "plugit/core/host/OsSharedMemory.h"
#include "plugit/core/host/Vst3CatalogTypes.h"
#include "plugit/core/host/Vst3IpcProtocol.h"
#include "plugit/model/PatchDocument.h"
#include "plugit/nodes/Vst3HostNode.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace plugit::runtime {

enum class HostedSessionStatus : uint8_t {
    Unloaded = 0,
    Booting = 1,
    Online = 2,
    HangDetected = 3,
    Crashed = 4,
    Recovering = 5,
    Error = 6
};

struct HostedSessionInfo {
    uint64_t nodeId = 0;
    HostedSessionStatus status = HostedSessionStatus::Unloaded;
    uint32_t workerPid = 0;
    uint32_t latencySamples = 0;
    uint32_t lastRoundTripUs = 0;
    float cpuPercent = 0.0f;
    uint32_t crashCount = 0;
    uint32_t hangCount = 0;
    uint32_t recoveryAttempts = 0;
    bool editorOpen = false;
    uint32_t editorWidth = 800;
    uint32_t editorHeight = 520;
    std::string pluginPath;
    std::string pluginName;
    std::string lastError;
};

// Message-Thread supervisor managing out-of-process PlugitHostWorker child processes,
// shared-memory IPC attachments, orphan reaper jobs, hang/crash recovery, and Base64 state chunks.
class Vst3WorkerSupervisor {
public:
    Vst3WorkerSupervisor();
    ~Vst3WorkerSupervisor();

    Vst3WorkerSupervisor(const Vst3WorkerSupervisor&) = delete;
    Vst3WorkerSupervisor& operator=(const Vst3WorkerSupervisor&) = delete;

    void setWorkerExecutablePath(std::string exePath);
    [[nodiscard]] const std::string& workerExecutablePath() const noexcept { return workerExePath_; }

    void setAutoRecoverOnCrash(bool enabled) noexcept { autoRecoverEnabled_ = enabled; }
    [[nodiscard]] bool autoRecoverOnCrash() const noexcept { return autoRecoverEnabled_; }

    void setDefaultIsolationMode(plugit::core::host::WorkerIsolationMode mode) noexcept
    {
        defaultIsolationMode_ = mode;
    }
    [[nodiscard]] plugit::core::host::WorkerIsolationMode defaultIsolationMode() const noexcept
    {
        return defaultIsolationMode_;
    }

    // Attaches or updates a Vst3HostNode onto an out-of-process worker.
    bool attachAndLoadNode(uint64_t nodeId,
                           nodes::Vst3HostNode* node,
                           const std::string& pluginPath,
                           double sampleRate,
                           int blockSize);

    // Reloads or swaps the plugin loaded inside an existing node slot.
    bool reloadNode(uint64_t nodeId, nodes::Vst3HostNode* node, double sampleRate, int blockSize);

    void detachNode(uint64_t nodeId);
    void shutdownAll();

    // Synchronizes supervisor sessions with PatchDocument `host.vst3` nodes.
    void syncWithPatchDocument(model::PatchDocument& doc, double sampleRate, int blockSize);

    // 30Hz Message-Thread poll: watches worker heartbeats, crashes, hangs, Editor In pins, and caches state chunks.
    void tick30Hz(model::PatchDocument& doc, double sampleRate, int blockSize);

    bool setProgram(uint64_t nodeId, int programIndex, nodes::Vst3HostNode* node);
    bool applyStateChunkBase64(uint64_t nodeId, const std::string& base64, nodes::Vst3HostNode* node);
    std::string captureStateChunkBase64(uint64_t nodeId, nodes::Vst3HostNode* node);
    void captureAllStateChunks(model::PatchDocument& doc);

    bool openNativeEditor(uint64_t nodeId, uint64_t parentHwnd);
    bool closeNativeEditor(uint64_t nodeId);
    bool resizeNativeEditor(uint64_t nodeId, uint32_t width, uint32_t height);
    std::string captureEditorThumbnailBase64(uint64_t nodeId, nodes::Vst3HostNode* node = nullptr);

    [[nodiscard]] HostedSessionInfo getSessionInfo(uint64_t nodeId) const;
    [[nodiscard]] std::vector<HostedSessionInfo> getAllSessionInfos() const;
    [[nodiscard]] size_t activeWorkerCount() const;

    // Optional callback fired when worker state or latency changes (e.g. triggers graph recompile for PDC).
    std::function<void(uint64_t nodeId)> onLatencyOrStatusChanged;

private:
    struct WorkerSession {
        uint64_t nodeId = 0;
        nodes::Vst3HostNode* nodePtr = nullptr;
        std::string shmName;
        std::string reqEventName;
        std::string doneEventName;
        plugit::core::host::OsSharedMemoryRegion shmRegion;
        plugit::core::host::OsNamedSignal reqSignal;
        plugit::core::host::OsNamedSignal doneSignal;
        plugit::core::host::OsProcessHandle process;
        plugit::core::host::SharedWorkerSessionMemory* mem = nullptr;

        std::string pluginPath;
        std::string pluginName;
        std::string lastGoodStateBase64;
        HostedSessionStatus status = HostedSessionStatus::Unloaded;
        uint32_t reportedLatency = 0;
        uint32_t crashCount = 0;
        uint32_t hangCount = 0;
        uint32_t recoveryAttempts = 0;
        uint64_t nextRecoveryAtMs = 0;
        uint64_t lastStateSnapshotMs = 0;
        std::string lastError;
        bool editorOpen = false;
        uint32_t editorWidth = 800;
        uint32_t editorHeight = 520;
        bool useSharedPool = false;
        uint32_t poolWorkerPid = 0;
    };

    struct SharedPoolHost {
        std::string mgrShmName;
        std::string mgrReqName;
        std::string mgrDoneName;
        plugit::core::host::OsSharedMemoryRegion mgrShmRegion;
        plugit::core::host::OsNamedSignal mgrReqSignal;
        plugit::core::host::OsNamedSignal mgrDoneSignal;
        plugit::core::host::OsProcessHandle process;
        plugit::core::host::SharedWorkerSessionMemory* mgrMem = nullptr;
        std::unordered_set<uint64_t> attachedNodeIds;
    };

    static std::string resolveDefaultWorkerExePath();
    bool ensureSharedPoolRunning();
    void shutdownSharedPool();
    [[nodiscard]] bool isSessionProcessAlive(const WorkerSession& s) const noexcept;
    [[nodiscard]] uint32_t sessionWorkerPid(const WorkerSession& s) const noexcept;
    bool spawnWorkerProcess(WorkerSession& s);
    void destroyWorkerProcess(WorkerSession& s, bool sendShutdownCmd);
    bool sendRawControlCommand(plugit::core::host::SharedWorkerSessionMemory* mem,
                               const plugit::core::host::OsProcessHandle& proc,
                               plugit::core::host::ControlCommandKind kind,
                               const std::string& payload,
                               std::string& outResponse,
                               uint32_t timeoutMs = 4000u);
    bool sendControlCommand(WorkerSession& s,
                            plugit::core::host::ControlCommandKind kind,
                            const std::string& payload,
                            std::string& outResponse,
                            uint32_t timeoutMs = 4000u);
    void restorePadlockedParameters(WorkerSession& s,
                                    const std::vector<std::pair<uint32_t, float>>& lockedValues);
    bool loadIntoExistingSession(WorkerSession& s, double sampleRate, int blockSize);

    plugit::core::host::OsOrphanReaperJob reaper_;
    std::string workerExePath_;
    bool autoRecoverEnabled_ = true;
    plugit::core::host::WorkerIsolationMode defaultIsolationMode_{
        plugit::core::host::WorkerIsolationMode::IsolatedPerPlugin};

    mutable std::mutex mutex_;
    std::unique_ptr<SharedPoolHost> sharedPool_;
    std::unordered_map<uint64_t, std::unique_ptr<WorkerSession>> sessions_;
};

} // namespace plugit::runtime
