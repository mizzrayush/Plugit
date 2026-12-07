#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace plugit::core::host {

// Cross-platform shared memory region backed by CreateFileMappingW (Windows)
// or shm_open/mmap (POSIX). Pure C++20, zero JUCE dependency.
class OsSharedMemoryRegion {
public:
    OsSharedMemoryRegion() = default;
    ~OsSharedMemoryRegion();

    OsSharedMemoryRegion(const OsSharedMemoryRegion&) = delete;
    OsSharedMemoryRegion& operator=(const OsSharedMemoryRegion&) = delete;

    OsSharedMemoryRegion(OsSharedMemoryRegion&& other) noexcept;
    OsSharedMemoryRegion& operator=(OsSharedMemoryRegion&& other) noexcept;

    [[nodiscard]] bool create(const std::string& name, size_t sizeBytes);
    [[nodiscard]] bool open(const std::string& name, size_t sizeBytes);
    void close() noexcept;

    [[nodiscard]] bool isValid() const noexcept { return view_ != nullptr; }
    [[nodiscard]] void* data() noexcept { return view_; }
    [[nodiscard]] const void* data() const noexcept { return view_; }
    [[nodiscard]] size_t sizeBytes() const noexcept { return sizeBytes_; }
    [[nodiscard]] const std::string& name() const noexcept { return name_; }

    template <typename T>
    [[nodiscard]] T* as() noexcept {
        return (view_ != nullptr && sizeBytes_ >= sizeof(T)) ? static_cast<T*>(view_) : nullptr;
    }

    template <typename T>
    [[nodiscard]] const T* as() const noexcept {
        return (view_ != nullptr && sizeBytes_ >= sizeof(T)) ? static_cast<const T*>(view_) : nullptr;
    }

private:
    std::string name_;
    size_t sizeBytes_ = 0;
    void* handle_ = nullptr;
    void* view_ = nullptr;
    bool creator_ = false;
};

// Cross-platform named auto-reset event/signal used to wake the out-of-process
// audio worker or notify audio completion with zero spinning.
class OsNamedSignal {
public:
    OsNamedSignal() = default;
    ~OsNamedSignal();

    OsNamedSignal(const OsNamedSignal&) = delete;
    OsNamedSignal& operator=(const OsNamedSignal&) = delete;

    OsNamedSignal(OsNamedSignal&& other) noexcept;
    OsNamedSignal& operator=(OsNamedSignal&& other) noexcept;

    [[nodiscard]] bool create(const std::string& name);
    [[nodiscard]] bool open(const std::string& name);
    void close() noexcept;

    [[nodiscard]] bool isValid() const noexcept { return handle_ != nullptr; }
    void signal() noexcept;
    [[nodiscard]] bool waitForMs(uint32_t timeoutMs) noexcept;
    [[nodiscard]] const std::string& name() const noexcept { return name_; }

private:
    std::string name_;
    void* handle_ = nullptr;
};

// Windows Job Object (KILL_ON_JOB_CLOSE) / POSIX process-group orphan reaper.
// Ensures child PlugitHostWorker processes terminate instantaneously if the
// host DAW or PlugitStudio crashes.
class OsOrphanReaperJob {
public:
    OsOrphanReaperJob() = default;
    ~OsOrphanReaperJob();

    OsOrphanReaperJob(const OsOrphanReaperJob&) = delete;
    OsOrphanReaperJob& operator=(const OsOrphanReaperJob&) = delete;

    [[nodiscard]] bool initialize();
    void shutdown() noexcept;
    [[nodiscard]] bool attachProcess(void* nativeProcessHandle) noexcept;
    [[nodiscard]] bool isValid() const noexcept { return jobHandle_ != nullptr; }

private:
    void* jobHandle_ = nullptr;
};

// Thin RAII child process wrapper for PlugitHostWorker spawning, liveness probing,
// exit-code inspection, and crash-safe termination.
struct ProcessLaunchResult {
    bool launched = false;
    uint32_t pid = 0;
    std::string errorMessage;
};

class OsProcessHandle {
public:
    OsProcessHandle() = default;
    ~OsProcessHandle();

    OsProcessHandle(const OsProcessHandle&) = delete;
    OsProcessHandle& operator=(const OsProcessHandle&) = delete;

    OsProcessHandle(OsProcessHandle&& other) noexcept;
    OsProcessHandle& operator=(OsProcessHandle&& other) noexcept;

    [[nodiscard]] ProcessLaunchResult launch(const std::string& executablePath,
                                             const std::vector<std::string>& args,
                                             OsOrphanReaperJob* reaper = nullptr,
                                             bool captureStderr = false);

    [[nodiscard]] bool isRunning() const noexcept;
    [[nodiscard]] bool waitForExitMs(uint32_t timeoutMs, int32_t* outExitCode = nullptr) noexcept;
    void terminate(uint32_t exitCode = 1) noexcept;
    void close() noexcept;

    [[nodiscard]] uint32_t pid() const noexcept { return pid_; }
    [[nodiscard]] std::string readCapturedOutput();

private:
    void* processHandle_ = nullptr;
    void* threadHandle_ = nullptr;
    void* readPipeHandle_ = nullptr;
    uint32_t pid_ = 0;
};

// Monotonic high-resolution clock utilities (audio-thread safe on modern Windows QPC).
[[nodiscard]] uint64_t monotonicNowMicroseconds() noexcept;
[[nodiscard]] uint64_t monotonicNowMilliseconds() noexcept;
[[nodiscard]] std::string generateIpcChannelId();

} // namespace plugit::core::host
