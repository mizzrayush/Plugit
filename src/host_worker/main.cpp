#include "WorkerAudioLoop.h"
#include "WorkerControlServer.h"
#include "WorkerScanMode.h"
#include "plugit/core/host/OsSharedMemory.h"
#include "plugit/core/host/Vst3IpcProtocol.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <crtdbg.h>
#endif

namespace {

using namespace plugit::core::host;

struct CrashSlotRef {
    SharedWorkerSessionMemory* shm = nullptr;
    OsNamedSignal* doneSig = nullptr;
};

SharedWorkerSessionMemory* gSessionShmForCrashHandler = nullptr;
OsNamedSignal* gDoneSignalForCrashHandler = nullptr;
std::vector<CrashSlotRef> gPoolCrashSlots;

uint32_t currentWorkerPid() noexcept
{
#ifdef _WIN32
    return static_cast<uint32_t>(GetCurrentProcessId());
#else
    return 0u;
#endif
}

bool isHostProcessAlive(uint32_t pid) noexcept
{
    if (pid == 0) return true;
#ifdef _WIN32
    HANDLE h = OpenProcess(SYNCHRONIZE, FALSE, static_cast<DWORD>(pid));
    if (!h) return false;
    const DWORD r = WaitForSingleObject(h, 0);
    CloseHandle(h);
    return r == WAIT_TIMEOUT;
#else
    return true;
#endif
}

void configureSilentCrashHandling()
{
#ifdef _WIN32
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
#ifdef _DEBUG
    _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE);
    _CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
    _CrtSetReportMode(_CRT_ERROR, _CRTDBG_MODE_FILE);
    _CrtSetReportFile(_CRT_ERROR, _CRTDBG_FILE_STDERR);
#endif
    SetUnhandledExceptionFilter([](EXCEPTION_POINTERS*) -> LONG {
        auto stamp = [](SharedWorkerSessionMemory* mem, OsNamedSignal* sig) {
            if (mem != nullptr) {
                mem->audio.header.workerState.store(
                    static_cast<uint32_t>(WorkerState::Crashed), std::memory_order_release);
                mem->control.responseStatus.store(
                    static_cast<uint32_t>(ControlResponseStatus::Crashed), std::memory_order_release);
            }
            if (sig != nullptr) {
                sig->signal();
            }
        };
        stamp(gSessionShmForCrashHandler, gDoneSignalForCrashHandler);
        for (const auto& s : gPoolCrashSlots) {
            stamp(s.shm, s.doneSig);
        }
        TerminateProcess(GetCurrentProcess(), 0xC0000005u);
        return EXCEPTION_EXECUTE_HANDLER;
    });
#endif
}

// Hosts N independent VST3 plugin sessions inside a single SharedWorkerPool process.
class PoolHostController final : private juce::Timer {
public:
    PoolHostController(SharedWorkerSessionMemory* mgrShm, uint32_t watchPid)
        : mgrShm_(mgrShm), watchPid_(watchPid)
    {
        mgrShm_->audio.header.workerPid.store(currentWorkerPid(), std::memory_order_release);
        mgrShm_->audio.header.heartbeatEpochMs.store(monotonicNowMilliseconds(), std::memory_order_release);
        mgrShm_->audio.header.workerState.store(static_cast<uint32_t>(WorkerState::Ready), std::memory_order_release);
        startTimer(20);
    }

    ~PoolHostController() override
    {
        stopAllSlots();
    }

    void stopAllSlots()
    {
        stopTimer();
        for (auto& [key, slot] : slots_) {
            if (slot) {
                if (slot->control) slot->control->stop();
                if (slot->audioLoop) slot->audioLoop->stop();
            }
        }
        gPoolCrashSlots.clear();
        slots_.clear();
    }

private:
    struct HostedSlot {
        OsSharedMemoryRegion shmRegion;
        OsNamedSignal reqSignal;
        OsNamedSignal doneSignal;
        SharedWorkerSessionMemory* shm = nullptr;
        std::unique_ptr<plugit::host_worker::WorkerAudioLoop> audioLoop;
        std::unique_ptr<plugit::host_worker::WorkerControlServer> control;
    };

    void rebuildCrashRefs()
    {
        gPoolCrashSlots.clear();
        gPoolCrashSlots.reserve(slots_.size());
        for (const auto& [k, sl] : slots_) {
            if (sl) gPoolCrashSlots.push_back(CrashSlotRef{sl->shm, &sl->doneSignal});
        }
    }

    bool attachSlot(const std::string& payload)
    {
        std::vector<std::string> parts;
        std::stringstream ss(payload);
        std::string item;
        while (std::getline(ss, item, '|')) {
            parts.push_back(item);
        }
        if (parts.size() < 3) return false;
        const std::string& shmName = parts[0];
        const std::string& reqName = parts[1];
        const std::string& doneName = parts[2];

        detachSlot(shmName);

        auto slot = std::make_unique<HostedSlot>();
        if (!slot->shmRegion.open(shmName, sizeof(SharedWorkerSessionMemory))) return false;
        if (!slot->reqSignal.open(reqName) || !slot->doneSignal.open(doneName)) return false;

        slot->shm = slot->shmRegion.as<SharedWorkerSessionMemory>();
        slot->shm->audio.header.magic = kVst3IpcMagic;
        slot->shm->audio.header.version = kVst3IpcVersion;
        slot->shm->audio.header.workerPid.store(currentWorkerPid(), std::memory_order_release);

        slot->audioLoop = std::make_unique<plugit::host_worker::WorkerAudioLoop>(
            &slot->shm->audio, &slot->reqSignal, &slot->doneSignal);
        slot->control = std::make_unique<plugit::host_worker::WorkerControlServer>(
            slot->shm, slot->audioLoop.get(), 0u);

        slot->audioLoop->start();
        slot->control->start();

        slots_[shmName] = std::move(slot);
        rebuildCrashRefs();
        return true;
    }

    void detachSlot(const std::string& shmName)
    {
        auto it = slots_.find(shmName);
        if (it == slots_.end()) return;
        if (it->second) {
            if (it->second->control) it->second->control->stop();
            if (it->second->audioLoop) it->second->audioLoop->stop();
        }
        slots_.erase(it);
        rebuildCrashRefs();
    }

    void timerCallback() override
    {
        if (mgrShm_ == nullptr) return;
        mgrShm_->audio.header.heartbeatEpochMs.store(monotonicNowMilliseconds(), std::memory_order_release);

        if (!isHostProcessAlive(watchPid_)) {
            stopAllSlots();
            juce::MessageManager::getInstance()->stopDispatchLoop();
            return;
        }

        const uint32_t seq = mgrShm_->control.commandSeq.load(std::memory_order_acquire);
        if (seq <= lastSeq_) return;
        lastSeq_ = seq;

        const auto kind = static_cast<ControlCommandKind>(
            mgrShm_->control.commandKind.load(std::memory_order_acquire));
        const uint32_t reqLen = std::min(mgrShm_->control.requestBytes.load(std::memory_order_acquire),
                                         kVst3MaxControlPayload - 1);
        const std::string payload(mgrShm_->control.requestPayload, mgrShm_->control.requestPayload + reqLen);

        bool ok = true;
        if (kind == ControlCommandKind::AttachPoolSlot) {
            ok = attachSlot(payload);
        } else if (kind == ControlCommandKind::DetachPoolSlot) {
            detachSlot(payload);
        } else if (kind == ControlCommandKind::Shutdown) {
            mgrShm_->audio.header.workerState.store(
                static_cast<uint32_t>(WorkerState::ShuttingDown), std::memory_order_release);
            mgrShm_->control.responseStatus.store(
                static_cast<uint32_t>(ControlResponseStatus::Ok), std::memory_order_release);
            mgrShm_->control.ackSeq.store(seq, std::memory_order_release);
            stopAllSlots();
            juce::MessageManager::getInstance()->stopDispatchLoop();
            return;
        }

        mgrShm_->control.responseStatus.store(
            static_cast<uint32_t>(ok ? ControlResponseStatus::Ok : ControlResponseStatus::Failed),
            std::memory_order_release);
        mgrShm_->control.ackSeq.store(seq, std::memory_order_release);
    }

    SharedWorkerSessionMemory* mgrShm_ = nullptr;
    uint32_t watchPid_ = 0;
    uint32_t lastSeq_ = 0;
    std::unordered_map<std::string, std::unique_ptr<HostedSlot>> slots_;
};

} // namespace

int main(int argc, char* argv[])
{
    configureSilentCrashHandling();

    if (argc < 2) {
        std::cerr << "Usage:\n"
                  << "  PlugitHostWorker --scan <vst3_path> [out_json_path]\n"
                  << "  PlugitHostWorker --session <shm_name> <req_sig> <done_sig> [--watch-pid <pid>]\n"
                  << "  PlugitHostWorker --pool <mgr_shm> <mgr_req> <mgr_done> [--watch-pid <pid>]\n";
        return 1;
    }

    const std::string mode = argv[1];
    juce::ScopedJuceInitialiser_GUI juceInit;

    if (mode == "--scan") {
        if (argc < 3) {
            std::cerr << "Missing <vst3_path> for --scan\n";
            return 1;
        }
        const std::string vst3Path = argv[2];
        const std::string outJson = (argc >= 4) ? argv[3] : "";
        return plugit::host_worker::runPluginScanMode(vst3Path, outJson);
    }

    if (mode == "--session" || mode == "--pool") {
        if (argc < 5) {
            std::cerr << "Missing IPC arguments for " << mode << "\n";
            return 1;
        }
        const std::string shmName = argv[2];
        const std::string reqName = argv[3];
        const std::string doneName = argv[4];

        uint32_t watchPid = 0;
        for (int i = 5; i + 1 < argc; ++i) {
            if (std::strcmp(argv[i], "--watch-pid") == 0) {
                watchPid = static_cast<uint32_t>(std::strtoul(argv[i + 1], nullptr, 10));
            }
        }

        using namespace plugit::core::host;
        OsSharedMemoryRegion shmRegion;
        if (!shmRegion.open(shmName, sizeof(SharedWorkerSessionMemory))) {
            std::cerr << "Failed to open shared memory: " << shmName << "\n";
            return 2;
        }

        OsNamedSignal reqSignal;
        OsNamedSignal doneSignal;
        if (!reqSignal.open(reqName) || !doneSignal.open(doneName)) {
            std::cerr << "Failed to open IPC signals\n";
            return 3;
        }

        auto* shm = shmRegion.as<SharedWorkerSessionMemory>();
        gSessionShmForCrashHandler = shm;
        gDoneSignalForCrashHandler = &doneSignal;

        shm->audio.header.workerPid.store(currentWorkerPid(), std::memory_order_release);
        shm->audio.header.magic = kVst3IpcMagic;
        shm->audio.header.version = kVst3IpcVersion;

        if (mode == "--pool") {
            PoolHostController poolController(shm, watchPid);
            juce::MessageManager::getInstance()->runDispatchLoop();
            poolController.stopAllSlots();
            gPoolCrashSlots.clear();
            gSessionShmForCrashHandler = nullptr;
            gDoneSignalForCrashHandler = nullptr;
            return 0;
        }

        plugit::host_worker::WorkerAudioLoop audioLoop(&shm->audio, &reqSignal, &doneSignal);
        plugit::host_worker::WorkerControlServer controlServer(shm, &audioLoop, watchPid);

        audioLoop.start();
        controlServer.start();

        juce::MessageManager::getInstance()->runDispatchLoop();

        controlServer.stop();
        audioLoop.stop();
        gSessionShmForCrashHandler = nullptr;
        gDoneSignalForCrashHandler = nullptr;
        return 0;
    }

    std::cerr << "Unknown mode: " << mode << "\n";
    return 1;
}
