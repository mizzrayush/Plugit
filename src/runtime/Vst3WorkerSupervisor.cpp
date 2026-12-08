#include "plugit/runtime/Vst3WorkerSupervisor.h"

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <juce_core/juce_core.h>
#include <thread>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace plugit::runtime {

using namespace plugit::core::host;

namespace {

uint32_t currentHostPid() noexcept
{
#ifdef _WIN32
    return static_cast<uint32_t>(GetCurrentProcessId());
#else
    return static_cast<uint32_t>(getpid());
#endif
}

} // namespace

Vst3WorkerSupervisor::Vst3WorkerSupervisor()
    : workerExePath_(resolveDefaultWorkerExePath())
{
    (void)reaper_.initialize();
}

Vst3WorkerSupervisor::~Vst3WorkerSupervisor()
{
    shutdownAll();
    reaper_.shutdown();
}

std::string Vst3WorkerSupervisor::resolveDefaultWorkerExePath()
{
    const auto exeFile = juce::File::getSpecialLocation(juce::File::currentExecutableFile);
    const auto dir = exeFile.getParentDirectory();
#ifdef _WIN32
    const auto sibling = dir.getChildFile("PlugitHostWorker.exe");
    if (sibling.existsAsFile()) return sibling.getFullPathName().toStdString();
    const auto workerSub = dir.getParentDirectory().getParentDirectory().getChildFile("src")
                               .getChildFile("host_worker").getChildFile("PlugitHostWorker.exe");
    if (workerSub.existsAsFile()) return workerSub.getFullPathName().toStdString();
    return sibling.getFullPathName().toStdString();
#else
    const auto sibling = dir.getChildFile("PlugitHostWorker");
    return sibling.getFullPathName().toStdString();
#endif
}

void Vst3WorkerSupervisor::setWorkerExecutablePath(std::string exePath)
{
    std::lock_guard<std::mutex> lock(mutex_);
    workerExePath_ = std::move(exePath);
}

bool Vst3WorkerSupervisor::ensureSharedPoolRunning()
{
    if (sharedPool_ && sharedPool_->process.isRunning() && sharedPool_->mgrMem != nullptr) {
        return true;
    }
    shutdownSharedPool();

    if (workerExePath_.empty() || !std::filesystem::exists(workerExePath_)) {
        return false;
    }

    auto pool = std::make_unique<SharedPoolHost>();
    const std::string chId = generateIpcChannelId() + "_pool";
    pool->mgrShmName = chId + "_shm";
    pool->mgrReqName = chId + "_req";
    pool->mgrDoneName = chId + "_done";

    if (!pool->mgrShmRegion.create(pool->mgrShmName, sizeof(SharedWorkerSessionMemory))) return false;
    if (!pool->mgrReqSignal.create(pool->mgrReqName) || !pool->mgrDoneSignal.create(pool->mgrDoneName)) return false;

    pool->mgrMem = pool->mgrShmRegion.as<SharedWorkerSessionMemory>();
    std::memset(pool->mgrMem, 0, sizeof(SharedWorkerSessionMemory));
    pool->mgrMem->audio.header.magic = kVst3IpcMagic;
    pool->mgrMem->audio.header.version = kVst3IpcVersion;
    pool->mgrMem->audio.header.workerState.store(static_cast<uint32_t>(WorkerState::Booting), std::memory_order_release);
    pool->mgrMem->audio.header.heartbeatEpochMs.store(monotonicNowMilliseconds(), std::memory_order_release);

    std::vector<std::string> args = {
        "--pool",
        pool->mgrShmName,
        pool->mgrReqName,
        pool->mgrDoneName,
        "--watch-pid",
        std::to_string(currentHostPid())
    };
    const auto launch = pool->process.launch(workerExePath_, args, &reaper_, false);
    if (!launch.launched) return false;

    const uint64_t deadline = monotonicNowMilliseconds() + 3500ull;
    while (monotonicNowMilliseconds() < deadline) {
        if (!pool->process.isRunning()) return false;
        const auto st = static_cast<WorkerState>(
            pool->mgrMem->audio.header.workerState.load(std::memory_order_acquire));
        if (st == WorkerState::Ready) {
            sharedPool_ = std::move(pool);
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    pool->process.terminate(0);
    return false;
}

void Vst3WorkerSupervisor::shutdownSharedPool()
{
    if (!sharedPool_) return;
    if (sharedPool_->mgrMem != nullptr && sharedPool_->process.isRunning()) {
        std::string resp;
        (void)sendRawControlCommand(sharedPool_->mgrMem, sharedPool_->process,
                                    ControlCommandKind::Shutdown, "", resp, 400);
        (void)sharedPool_->process.waitForExitMs(500);
    }
    if (sharedPool_->process.isRunning()) {
        sharedPool_->process.terminate(0);
    }
    sharedPool_->process.close();
    sharedPool_->mgrMem = nullptr;
    sharedPool_->mgrShmRegion.close();
    sharedPool_->mgrReqSignal.close();
    sharedPool_->mgrDoneSignal.close();
    sharedPool_.reset();
}

bool Vst3WorkerSupervisor::isSessionProcessAlive(const WorkerSession& s) const noexcept
{
    if (s.useSharedPool) {
        return sharedPool_ && sharedPool_->process.isRunning()
               && s.poolWorkerPid != 0 && s.poolWorkerPid == sharedPool_->process.pid();
    }
    return s.process.isRunning();
}

uint32_t Vst3WorkerSupervisor::sessionWorkerPid(const WorkerSession& s) const noexcept
{
    return s.useSharedPool ? s.poolWorkerPid : s.process.pid();
}

bool Vst3WorkerSupervisor::spawnWorkerProcess(WorkerSession& s)
{
    destroyWorkerProcess(s, false);

    if (workerExePath_.empty() || !std::filesystem::exists(workerExePath_)) {
        s.status = HostedSessionStatus::Error;
        s.lastError = "PlugitHostWorker executable not found: " + workerExePath_;
        return false;
    }

    const std::string chId = generateIpcChannelId();
    s.shmName = chId + "_shm";
    s.reqEventName = chId + "_req";
    s.doneEventName = chId + "_done";

    if (!s.shmRegion.create(s.shmName, sizeof(SharedWorkerSessionMemory))) {
        s.status = HostedSessionStatus::Error;
        s.lastError = "Failed to create shared memory region";
        return false;
    }
    if (!s.reqSignal.create(s.reqEventName) || !s.doneSignal.create(s.doneEventName)) {
        s.shmRegion.close();
        s.reqSignal.close();
        s.doneSignal.close();
        s.status = HostedSessionStatus::Error;
        s.lastError = "Failed to create IPC named events";
        return false;
    }

    s.mem = s.shmRegion.as<SharedWorkerSessionMemory>();
    std::memset(s.mem, 0, sizeof(SharedWorkerSessionMemory));
    s.mem->audio.header.magic = kVst3IpcMagic;
    s.mem->audio.header.version = kVst3IpcVersion;
    s.mem->audio.header.workerState.store(static_cast<uint32_t>(WorkerState::Booting), std::memory_order_release);
    s.mem->audio.header.heartbeatEpochMs.store(monotonicNowMilliseconds(), std::memory_order_release);

    if (s.useSharedPool) {
        if (!ensureSharedPoolRunning()) {
            s.shmRegion.close();
            s.reqSignal.close();
            s.doneSignal.close();
            s.mem = nullptr;
            s.status = HostedSessionStatus::Error;
            s.lastError = "Failed to boot SharedWorkerPool PlugitHostWorker";
            return false;
        }
        std::string resp;
        const std::string attachPayload = s.shmName + "|" + s.reqEventName + "|" + s.doneEventName;
        if (!sendRawControlCommand(sharedPool_->mgrMem, sharedPool_->process,
                                   ControlCommandKind::AttachPoolSlot, attachPayload, resp, 3500)) {
            s.shmRegion.close();
            s.reqSignal.close();
            s.doneSignal.close();
            s.mem = nullptr;
            s.status = HostedSessionStatus::Error;
            s.lastError = "SharedWorkerPool rejected AttachPoolSlot";
            return false;
        }
        s.poolWorkerPid = sharedPool_->process.pid();
        sharedPool_->attachedNodeIds.insert(s.nodeId);
        s.status = HostedSessionStatus::Booting;
        return true;
    }

    s.poolWorkerPid = 0;
    std::vector<std::string> args = {
        "--session",
        s.shmName,
        s.reqEventName,
        s.doneEventName,
        "--watch-pid",
        std::to_string(currentHostPid())
    };

    const auto launch = s.process.launch(workerExePath_, args, &reaper_, false);
    if (!launch.launched) {
        s.shmRegion.close();
        s.reqSignal.close();
        s.doneSignal.close();
        s.mem = nullptr;
        s.status = HostedSessionStatus::Error;
        s.lastError = launch.errorMessage;
        return false;
    }

    // Wait up to 3500ms for child worker to initialize JUCE + enter Ready state.
    const uint64_t deadline = monotonicNowMilliseconds() + 3500ull;
    while (monotonicNowMilliseconds() < deadline) {
        if (!s.process.isRunning()) {
            s.status = HostedSessionStatus::Crashed;
            s.lastError = "PlugitHostWorker exited during startup";
            return false;
        }
        const auto st = static_cast<WorkerState>(
            s.mem->audio.header.workerState.load(std::memory_order_acquire));
        if (st == WorkerState::Ready) {
            s.status = HostedSessionStatus::Booting;
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }

    s.status = HostedSessionStatus::Error;
    s.lastError = "Timed out waiting for PlugitHostWorker boot handshake";
    return false;
}

void Vst3WorkerSupervisor::destroyWorkerProcess(WorkerSession& s, bool sendShutdownCmd)
{
    if (s.nodePtr && s.nodePtr->audioBridge()) {
        s.nodePtr->audioBridge()->detachSession();
    }
    if (s.useSharedPool) {
        if (sendShutdownCmd && sharedPool_ && sharedPool_->process.isRunning()
            && sharedPool_->mgrMem != nullptr && !s.shmName.empty()) {
            std::string resp;
            (void)sendRawControlCommand(sharedPool_->mgrMem, sharedPool_->process,
                                        ControlCommandKind::DetachPoolSlot, s.shmName, resp, 600);
        }
        if (sharedPool_) {
            sharedPool_->attachedNodeIds.erase(s.nodeId);
        }
        s.poolWorkerPid = 0;
    } else {
        if (sendShutdownCmd && s.mem != nullptr && s.process.isRunning()) {
            std::string resp;
            (void)sendRawControlCommand(s.mem, s.process, ControlCommandKind::Shutdown, "", resp, 400);
            (void)s.process.waitForExitMs(500);
        }
        if (s.process.isRunning()) {
            s.process.terminate(0);
        }
        s.process.close();
    }
    s.mem = nullptr;
    s.shmRegion.close();
    s.reqSignal.close();
    s.doneSignal.close();
}

bool Vst3WorkerSupervisor::sendRawControlCommand(SharedWorkerSessionMemory* mem,
                                                 const OsProcessHandle& proc,
                                                 ControlCommandKind kind,
                                                 const std::string& payload,
                                                 std::string& outResponse,
                                                 uint32_t timeoutMs)
{
    outResponse.clear();
    if (mem == nullptr || !proc.isRunning()) return false;

    auto& ctl = mem->control;
    std::string txPayload = payload;
    if (txPayload.size() >= kVst3MaxControlPayload - 1) {
        const auto spillFile = juce::File::getSpecialLocation(juce::File::tempDirectory)
            .getChildFile("plugit_vst3_set_" + juce::String(juce::Random::getSystemRandom().nextInt64()) + ".b64");
        if (spillFile.replaceWithText(juce::String(txPayload)))
            txPayload = "@file:" + spillFile.getFullPathName().toStdString();
    }
    const uint32_t bytes = static_cast<uint32_t>(std::min(txPayload.size(), static_cast<size_t>(kVst3MaxControlPayload - 1)));
    if (bytes > 0) std::memcpy(ctl.requestPayload, txPayload.data(), bytes);
    ctl.requestPayload[bytes] = '\0';
    ctl.requestBytes.store(bytes, std::memory_order_release);
    ctl.commandKind.store(static_cast<uint32_t>(kind), std::memory_order_release);
    ctl.responseStatus.store(static_cast<uint32_t>(ControlResponseStatus::Pending), std::memory_order_release);

    const uint32_t seq = ctl.commandSeq.load(std::memory_order_relaxed) + 1u;
    ctl.commandSeq.store(seq, std::memory_order_release);

    const uint64_t deadline = monotonicNowMilliseconds() + timeoutMs;
    while (monotonicNowMilliseconds() < deadline) {
        if (!proc.isRunning()) return false;
        if (ctl.ackSeq.load(std::memory_order_acquire) >= seq) {
            const uint32_t respLen = std::min(ctl.responseBytes.load(std::memory_order_acquire),
                                              kVst3MaxControlPayload - 1);
            if (respLen > 0) {
                outResponse.assign(ctl.responsePayload, ctl.responsePayload + respLen);
                if (outResponse.rfind("@file:", 0) == 0) {
                    const juce::File spillFile(juce::String(outResponse.substr(6)));
                    if (spillFile.existsAsFile()) {
                        outResponse = spillFile.loadFileAsString().toStdString();
                        spillFile.deleteFile();
                    }
                }
            }
            const auto status = static_cast<ControlResponseStatus>(
                ctl.responseStatus.load(std::memory_order_acquire));
            return status == ControlResponseStatus::Ok;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return false;
}

bool Vst3WorkerSupervisor::sendControlCommand(WorkerSession& s,
                                              ControlCommandKind kind,
                                              const std::string& payload,
                                              std::string& outResponse,
                                              uint32_t timeoutMs)
{
    const auto& proc = (s.useSharedPool && sharedPool_) ? sharedPool_->process : s.process;
    return sendRawControlCommand(s.mem, proc, kind, payload, outResponse, timeoutMs);
}

void Vst3WorkerSupervisor::restorePadlockedParameters(WorkerSession& s,
                                                      const std::vector<std::pair<uint32_t, float>>& lockedValues)
{
    if (!s.nodePtr || s.mem == nullptr || lockedValues.empty()) return;
    std::string resp;
    for (const auto& [paramIdx, val] : lockedValues) {
        s.mem->control.paramIndex.store(paramIdx, std::memory_order_release);
        s.mem->control.paramValue.store(val, std::memory_order_release);
        (void)sendControlCommand(s, ControlCommandKind::SetParameter, "", resp, 1000);
        s.nodePtr->setParameter(paramIdx + 1u, val);
    }
}

bool Vst3WorkerSupervisor::loadIntoExistingSession(WorkerSession& s, double sampleRate, int blockSize)
{
    if (s.mem == nullptr || s.pluginPath.empty()) return false;

    s.mem->control.requestedSampleRate.store(sampleRate > 0.0 ? sampleRate : 48000.0, std::memory_order_release);
    s.mem->control.requestedBlockSize.store(static_cast<uint32_t>(std::max(1, blockSize)), std::memory_order_release);

    std::string metaJson;
    if (!sendControlCommand(s, ControlCommandKind::LoadPlugin, s.pluginPath, metaJson, 8000)) {
        s.status = HostedSessionStatus::Error;
        s.lastError = metaJson.empty() ? ("Failed to load VST3: " + s.pluginPath) : metaJson;
        return false;
    }

    ScannedVst3Plugin meta;
    if (Vst3CatalogStore::parsePluginMetadataJson(metaJson, meta)) {
        s.pluginName = meta.name;
        s.reportedLatency = static_cast<uint32_t>(std::max(0, meta.initialLatencySamples));
        if (s.nodePtr) {
            s.nodePtr->applyCatalogMetadata(meta);
        }
    }

    if (s.nodePtr && !s.nodePtr->stateChunkBase64().empty()) {
        std::string resp;
        (void)sendControlCommand(s, ControlCommandKind::SetStateChunk, s.nodePtr->stateChunkBase64(), resp, 4000);
        s.lastGoodStateBase64 = s.nodePtr->stateChunkBase64();
    } else if (s.nodePtr && s.nodePtr->currentProgramIndex() > 0) {
        std::string resp;
        s.mem->control.programIndex.store(s.nodePtr->currentProgramIndex(), std::memory_order_release);
        (void)sendControlCommand(s, ControlCommandKind::SetProgram, "", resp, 2000);
    }

    s.reportedLatency = s.mem->control.reportedLatencySamples.load(std::memory_order_acquire);
    s.lastStateSnapshotMs = monotonicNowMilliseconds();
    if (s.nodePtr) {
        s.nodePtr->setReportedLatencySamples(s.reportedLatency);
        if (auto bridge = s.nodePtr->audioBridge()) {
            bridge->attachSession(&s.mem->audio, &s.reqSignal, &s.doneSignal);
        }
    }

    s.status = HostedSessionStatus::Online;
    s.lastError.clear();
    if (s.nodePtr && s.mem->control.hasNativeEditor.load(std::memory_order_acquire) != 0u) {
        std::string thumbB64;
        if (sendControlCommand(s, ControlCommandKind::CaptureEditorThumbnail, "", thumbB64, 2500) && !thumbB64.empty())
            s.nodePtr->setEditorThumbnailBase64(thumbB64);
    }
    return true;
}

bool Vst3WorkerSupervisor::attachAndLoadNode(uint64_t nodeId,
                                             nodes::Vst3HostNode* node,
                                             const std::string& pluginPath,
                                             double sampleRate,
                                             int blockSize)
{
    if (nodeId == 0 || node == nullptr || pluginPath.empty()) return false;

    std::function<void(uint64_t)> cb;
    bool loaded = false;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        auto& ptr = sessions_[nodeId];
        if (!ptr) ptr = std::make_unique<WorkerSession>();
        auto& s = *ptr;
        s.nodeId = nodeId;
        s.nodePtr = node;
        s.pluginPath = pluginPath;
        node->setPluginPath(pluginPath);

        const bool wantPool = (defaultIsolationMode_ == WorkerIsolationMode::SharedWorkerPool
                               || node->workerIsolationMode() == WorkerIsolationMode::SharedWorkerPool);
        if (s.mem != nullptr && s.useSharedPool != wantPool) {
            destroyWorkerProcess(s, true);
        }
        s.useSharedPool = wantPool;

        if (!isSessionProcessAlive(s) || s.mem == nullptr) {
            if (!spawnWorkerProcess(s)) return false;
        }
        loaded = loadIntoExistingSession(s, sampleRate, blockSize);
        cb = onLatencyOrStatusChanged;
    }
    if (cb) cb(nodeId);
    return loaded;
}

bool Vst3WorkerSupervisor::reloadNode(uint64_t nodeId,
                                      nodes::Vst3HostNode* node,
                                      double sampleRate,
                                      int blockSize)
{
    if (!node) return false;
    std::string path = node->pluginPath();
    if (path.empty()) {
        auto info = getSessionInfo(nodeId);
        path = info.pluginPath;
    }
    if (path.empty()) return false;
    return attachAndLoadNode(nodeId, node, path, sampleRate, blockSize);
}

void Vst3WorkerSupervisor::detachNode(uint64_t nodeId)
{
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = sessions_.find(nodeId);
    if (it == sessions_.end()) return;
    destroyWorkerProcess(*it->second, true);
    sessions_.erase(it);
}

void Vst3WorkerSupervisor::shutdownAll()
{
    std::lock_guard<std::mutex> lock(mutex_);
    for (auto& [id, s] : sessions_) {
        if (s) destroyWorkerProcess(*s, true);
    }
    sessions_.clear();
    shutdownSharedPool();
}

void Vst3WorkerSupervisor::syncWithPatchDocument(model::PatchDocument& doc, double sampleRate, int blockSize)
{
    std::unordered_map<uint64_t, nodes::Vst3HostNode*> activeNodes;
    std::function<void(model::PatchDocument&)> collectVst3 = [&](model::PatchDocument& d) {
        for (auto& n : d.nodes()) {
            if (n.typeId == "host.vst3") {
                if (auto* vh = dynamic_cast<nodes::Vst3HostNode*>(n.processor.get()))
                    activeNodes[n.id] = vh;
            }
            if (n.subgraph)
                collectVst3(*n.subgraph);
        }
    };
    collectVst3(doc);

    std::vector<uint64_t> toDetach;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        for (const auto& [id, s] : sessions_) {
            if (activeNodes.find(id) == activeNodes.end()) {
                toDetach.push_back(id);
            }
        }
    }
    for (uint64_t id : toDetach) {
        detachNode(id);
    }

    for (auto& [nodeId, vh] : activeNodes) {
        bool needsAttach = false;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            auto it = sessions_.find(nodeId);
            if (it == sessions_.end()) {
                needsAttach = !vh->pluginPath().empty();
            } else {
                it->second->nodePtr = vh;
                if (!vh->pluginPath().empty() && it->second->pluginPath != vh->pluginPath()) {
                    needsAttach = true;
                } else if (it->second->mem != nullptr && isSessionProcessAlive(*it->second)) {
                    const double curSr = it->second->mem->control.requestedSampleRate.load(std::memory_order_relaxed);
                    if (std::abs(curSr - sampleRate) > 0.5) {
                        it->second->mem->control.requestedSampleRate.store(sampleRate, std::memory_order_release);
                        it->second->mem->control.requestedBlockSize.store(
                            static_cast<uint32_t>(std::max(1, blockSize)), std::memory_order_release);
                        std::string resp;
                        (void)sendControlCommand(*it->second, ControlCommandKind::ConfigureAudio, "", resp, 2000);
                    }
                }
            }
        }
        if (needsAttach) {
            (void)attachAndLoadNode(nodeId, vh, vh->pluginPath(), sampleRate, blockSize);
        }
    }
}

void Vst3WorkerSupervisor::tick30Hz(model::PatchDocument& doc, double sampleRate, int blockSize)
{
    std::vector<std::pair<uint64_t, nodes::Vst3HostNode*>> editorOpens;
    std::vector<std::pair<uint64_t, nodes::Vst3HostNode*>> editorCloses;
    std::vector<uint64_t> latencyChanges;
    std::function<void(uint64_t)> cb;

    const uint64_t nowMs = monotonicNowMilliseconds();

    {
        std::lock_guard<std::mutex> lock(mutex_);
        cb = onLatencyOrStatusChanged;

        for (auto& [nodeId, sPtr] : sessions_) {
            if (!sPtr || !sPtr->nodePtr) continue;
            auto& s = *sPtr;

            // Check Data `Editor In` pin edges from audio thread.
            bool reqOpen = false;
            if (s.nodePtr->consumeEditorInEdge(reqOpen)) {
                if (reqOpen) editorOpens.emplace_back(nodeId, s.nodePtr);
                else editorCloses.emplace_back(nodeId, s.nodePtr);
            }

            if (s.mem != nullptr) {
                s.editorOpen = s.mem->control.editorOpen.load(std::memory_order_relaxed) != 0;
                s.editorWidth = s.mem->control.editorWidth.load(std::memory_order_relaxed);
                s.editorHeight = s.mem->control.editorHeight.load(std::memory_order_relaxed);

                const uint32_t liveLat = s.mem->audio.header.latencySamples.load(std::memory_order_acquire);
                if (liveLat != s.reportedLatency && s.status == HostedSessionStatus::Online) {
                    s.reportedLatency = liveLat;
                    s.nodePtr->setReportedLatencySamples(liveLat);
                    latencyChanges.push_back(nodeId);
                }
            }

            const bool alive = isSessionProcessAlive(s);
            const auto bridgeTelem = s.nodePtr->audioBridge()
                                         ? s.nodePtr->audioBridge()->readTelemetry()
                                         : nodes::BridgeTelemetrySnapshot{};
            const auto headerState = s.mem
                                         ? static_cast<WorkerState>(
                                               s.mem->audio.header.workerState.load(std::memory_order_acquire))
                                         : WorkerState::Booting;
            const bool ipcHang = bridgeTelem.hangTripped || headerState == WorkerState::HangDetected;
            const bool ipcCrash = !alive || bridgeTelem.crashTripped || headerState == WorkerState::Crashed;

            // Apply any async-captured chunk or skip blocking tick30Hz IPC (>5s cadence, non-blocking fallback)
            if (s.mem != nullptr && s.status == HostedSessionStatus::Online && !ipcCrash && !ipcHang
                && headerState == WorkerState::Ready && (nowMs - s.lastStateSnapshotMs) >= 5000ull
                && s.mem->control.ackSeq.load(std::memory_order_acquire) == s.mem->control.commandSeq.load(std::memory_order_acquire))
            {
                std::string b64;
                if (sendControlCommand(s, ControlCommandKind::GetStateChunk, "", b64, 30)) {
                    s.lastGoodStateBase64 = b64;
                    s.nodePtr->setStateChunkBase64(b64);
                }
                s.lastStateSnapshotMs = nowMs;
            }

            if ((ipcCrash || ipcHang) && s.status == HostedSessionStatus::Online) {
                if (ipcCrash) {
                    ++s.crashCount;
                    s.status = HostedSessionStatus::Crashed;
                    s.lastError = "Hosted VST3 worker process crashed and was isolated cleanly.";
                } else {
                    ++s.hangCount;
                    s.status = HostedSessionStatus::HangDetected;
                    s.lastError = "Audio callback exceeded real-time watchdog deadline; isolated.";
                }
                const uint32_t backoffShift = std::min<uint32_t>(s.recoveryAttempts, 4u);
                s.nextRecoveryAtMs = nowMs + (150ull << backoffShift);
                destroyWorkerProcess(s, false);
                latencyChanges.push_back(nodeId);
            } else if ((s.status == HostedSessionStatus::Crashed || s.status == HostedSessionStatus::HangDetected)
                       && autoRecoverEnabled_ && s.recoveryAttempts < 6u && nowMs >= s.nextRecoveryAtMs) {
                s.status = HostedSessionStatus::Recovering;
                ++s.recoveryAttempts;
                if (s.nodePtr && !s.lastGoodStateBase64.empty()) {
                    s.nodePtr->setStateChunkBase64(s.lastGoodStateBase64);
                }
                if (spawnWorkerProcess(s) && loadIntoExistingSession(s, sampleRate, blockSize)) {
                    latencyChanges.push_back(nodeId);
                } else {
                    const uint32_t backoffShift = std::min<uint32_t>(s.recoveryAttempts, 4u);
                    s.nextRecoveryAtMs = nowMs + (200ull << backoffShift);
                }
            }
        }
    }

    (void)doc;
    for (const auto& [id, ptr] : editorOpens) (void)openNativeEditor(id, 0);
    for (const auto& [id, ptr] : editorCloses) (void)closeNativeEditor(id);
    if (cb) {
        for (uint64_t id : latencyChanges) cb(id);
    }
}

bool Vst3WorkerSupervisor::setProgram(uint64_t nodeId, int programIndex, nodes::Vst3HostNode* node)
{
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = sessions_.find(nodeId);
    if (it == sessions_.end() || !it->second || it->second->mem == nullptr) return false;
    auto& s = *it->second;
    s.nodePtr = node ? node : s.nodePtr;

    // Preserve Padlocked parameters across program change (`6.19`, up to 1024 params).
    std::vector<std::pair<uint32_t, float>> locked;
    if (s.nodePtr) {
        for (uint32_t p = 0; p < nodes::Vst3HostNode::kMaxPadlockParams; ++p) {
            if (s.nodePtr->isParamPadlocked(p)) {
                locked.emplace_back(p, s.nodePtr->readParamValueSnapshot(p));
            }
        }
    }

    s.mem->control.programIndex.store(programIndex, std::memory_order_release);
    std::string resp;
    if (!sendControlCommand(s, ControlCommandKind::SetProgram, "", resp, 3000)) return false;

    if (s.nodePtr) s.nodePtr->setCurrentProgramIndex(programIndex);
    restorePadlockedParameters(s, locked);

    const uint32_t lat = s.mem->control.reportedLatencySamples.load(std::memory_order_acquire);
    s.reportedLatency = lat;
    if (s.nodePtr) s.nodePtr->setReportedLatencySamples(lat);

    std::string chunk;
    if (sendControlCommand(s, ControlCommandKind::GetStateChunk, "", chunk, 1500)) {
        s.lastGoodStateBase64 = chunk;
        if (s.nodePtr) s.nodePtr->setStateChunkBase64(chunk);
    }

    if (onLatencyOrStatusChanged) onLatencyOrStatusChanged(nodeId);
    return true;
}

bool Vst3WorkerSupervisor::applyStateChunkBase64(uint64_t nodeId, const std::string& base64, nodes::Vst3HostNode* node)
{
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = sessions_.find(nodeId);
    if (it == sessions_.end() || !it->second || it->second->mem == nullptr) return false;
    auto& s = *it->second;
    s.nodePtr = node ? node : s.nodePtr;

    std::vector<std::pair<uint32_t, float>> locked;
    if (s.nodePtr) {
        const uint64_t mask = s.nodePtr->padlockMask();
        for (uint32_t p = 0; p < 64u; ++p) {
            if ((mask & (1ull << p)) != 0ull) {
                locked.emplace_back(p, s.nodePtr->readParamValueSnapshot(p));
            }
        }
    }

    std::string resp;
    if (!sendControlCommand(s, ControlCommandKind::SetStateChunk, base64, resp, 3000)) return false;

    restorePadlockedParameters(s, locked);
    s.lastGoodStateBase64 = base64;
    if (s.nodePtr) {
        s.nodePtr->setStateChunkBase64(base64);
        const uint32_t lat = s.mem->control.reportedLatencySamples.load(std::memory_order_acquire);
        s.reportedLatency = lat;
        s.nodePtr->setReportedLatencySamples(lat);
    }
    return true;
}

std::string Vst3WorkerSupervisor::captureStateChunkBase64(uint64_t nodeId, nodes::Vst3HostNode* node)
{
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = sessions_.find(nodeId);
    if (it == sessions_.end() || !it->second || it->second->mem == nullptr) {
        return node ? node->stateChunkBase64() : std::string{};
    }
    auto& s = *it->second;
    std::string b64;
    if (sendControlCommand(s, ControlCommandKind::GetStateChunk, "", b64, 2000)) {
        s.lastGoodStateBase64 = b64;
        if (node) node->setStateChunkBase64(b64);
        return b64;
    }
    return !s.lastGoodStateBase64.empty() ? s.lastGoodStateBase64
                                          : (node ? node->stateChunkBase64() : std::string{});
}

void Vst3WorkerSupervisor::captureAllStateChunks(model::PatchDocument& doc)
{
    std::function<void(model::PatchDocument&)> captureRec = [&](model::PatchDocument& d) {
        for (auto& n : d.nodes()) {
            if (n.typeId == "host.vst3") {
                if (auto* vh = dynamic_cast<nodes::Vst3HostNode*>(n.processor.get()))
                    (void)captureStateChunkBase64(n.id, vh);
            }
            if (n.subgraph)
                captureRec(*n.subgraph);
        }
    };
    captureRec(doc);
}

bool Vst3WorkerSupervisor::openNativeEditor(uint64_t nodeId, uint64_t parentHwnd)
{
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = sessions_.find(nodeId);
    if (it == sessions_.end() || !it->second || it->second->mem == nullptr) return false;
    auto& s = *it->second;
    s.mem->control.parentHwnd.store(parentHwnd, std::memory_order_release);
    std::string resp;
    const bool ok = sendControlCommand(s, ControlCommandKind::OpenEditorWindow, "", resp, 4000);
    s.editorOpen = ok;
    if (ok) {
        s.editorWidth = s.mem->control.editorWidth.load(std::memory_order_acquire);
        s.editorHeight = s.mem->control.editorHeight.load(std::memory_order_acquire);
        if (s.nodePtr) {
            std::string thumbB64;
            if (sendControlCommand(s, ControlCommandKind::CaptureEditorThumbnail, "", thumbB64, 1500) && !thumbB64.empty())
                s.nodePtr->setEditorThumbnailBase64(thumbB64);
        }
    }
    return ok;
}

bool Vst3WorkerSupervisor::closeNativeEditor(uint64_t nodeId)
{
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = sessions_.find(nodeId);
    if (it == sessions_.end() || !it->second || it->second->mem == nullptr) return false;
    if (it->second->nodePtr && it->second->editorOpen) {
        std::string thumbB64;
        if (sendControlCommand(*it->second, ControlCommandKind::CaptureEditorThumbnail, "", thumbB64, 1500) && !thumbB64.empty())
            it->second->nodePtr->setEditorThumbnailBase64(thumbB64);
    }
    std::string resp;
    const bool ok = sendControlCommand(*it->second, ControlCommandKind::CloseEditorWindow, "", resp, 2000);
    it->second->editorOpen = false;
    return ok;
}

std::string Vst3WorkerSupervisor::captureEditorThumbnailBase64(uint64_t nodeId, nodes::Vst3HostNode* node)
{
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = sessions_.find(nodeId);
    if (it == sessions_.end() || !it->second || it->second->mem == nullptr)
        return node ? node->editorThumbnailBase64() : std::string{};
    auto& s = *it->second;
    nodes::Vst3HostNode* target = node ? node : s.nodePtr;
    std::string b64;
    if (sendControlCommand(s, ControlCommandKind::CaptureEditorThumbnail, "", b64, 2500) && !b64.empty()) {
        if (target) target->setEditorThumbnailBase64(b64);
        return b64;
    }
    return target ? target->editorThumbnailBase64() : std::string{};
}

bool Vst3WorkerSupervisor::resizeNativeEditor(uint64_t nodeId, uint32_t width, uint32_t height)
{
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = sessions_.find(nodeId);
    if (it == sessions_.end() || !it->second || it->second->mem == nullptr) return false;
    it->second->mem->control.editorWidth.store(width, std::memory_order_release);
    it->second->mem->control.editorHeight.store(height, std::memory_order_release);
    std::string resp;
    return sendControlCommand(*it->second, ControlCommandKind::ResizeEditor, "", resp, 1500);
}

HostedSessionInfo Vst3WorkerSupervisor::getSessionInfo(uint64_t nodeId) const
{
    std::lock_guard<std::mutex> lock(mutex_);
    HostedSessionInfo info;
    info.nodeId = nodeId;
    auto it = sessions_.find(nodeId);
    if (it == sessions_.end() || !it->second) return info;

    const auto& s = *it->second;
    info.status = s.status;
    info.workerPid = sessionWorkerPid(s);
    info.latencySamples = s.reportedLatency;
    info.crashCount = s.crashCount;
    info.hangCount = s.hangCount;
    info.recoveryAttempts = s.recoveryAttempts;
    info.pluginPath = s.pluginPath;
    info.pluginName = s.pluginName;
    info.lastError = s.lastError;
    info.editorOpen = s.editorOpen;
    info.editorWidth = s.editorWidth;
    info.editorHeight = s.editorHeight;

    if (s.nodePtr && s.nodePtr->audioBridge()) {
        const auto t = s.nodePtr->audioBridge()->readTelemetry();
        info.lastRoundTripUs = t.lastRoundTripUs;
        info.cpuPercent = t.estimatedCpuFraction * 100.0f;
        if (t.latencySamples > 0) info.latencySamples = t.latencySamples;
    }
    return info;
}

std::vector<HostedSessionInfo> Vst3WorkerSupervisor::getAllSessionInfos() const
{
    std::vector<HostedSessionInfo> out;
    std::lock_guard<std::mutex> lock(mutex_);
    out.reserve(sessions_.size());
    for (const auto& [id, sPtr] : sessions_) {
        if (!sPtr) continue;
        HostedSessionInfo info;
        info.nodeId = id;
        info.status = sPtr->status;
        info.workerPid = sessionWorkerPid(*sPtr);
        info.latencySamples = sPtr->reportedLatency;
        info.crashCount = sPtr->crashCount;
        info.hangCount = sPtr->hangCount;
        info.recoveryAttempts = sPtr->recoveryAttempts;
        info.pluginPath = sPtr->pluginPath;
        info.pluginName = sPtr->pluginName;
        info.lastError = sPtr->lastError;
        info.editorOpen = sPtr->editorOpen;
        info.editorWidth = sPtr->editorWidth;
        info.editorHeight = sPtr->editorHeight;
        if (sPtr->nodePtr && sPtr->nodePtr->audioBridge()) {
            const auto t = sPtr->nodePtr->audioBridge()->readTelemetry();
            info.lastRoundTripUs = t.lastRoundTripUs;
            info.cpuPercent = t.estimatedCpuFraction * 100.0f;
        }
        out.push_back(std::move(info));
    }
    return out;
}

size_t Vst3WorkerSupervisor::activeWorkerCount() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    size_t cnt = 0;
    for (const auto& [id, s] : sessions_) {
        if (s && !s->useSharedPool && s->process.isRunning()) ++cnt;
    }
    if (sharedPool_ && sharedPool_->process.isRunning()) ++cnt;
    return cnt;
}

} // namespace plugit::runtime
