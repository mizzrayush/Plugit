#include "plugit/core/host/OsSharedMemory.h"

#include <atomic>
#include <chrono>
#include <cstring>
#include <sstream>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <semaphore.h>
#include <signal.h>
#include <spawn.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
extern char** environ;
#endif

namespace plugit::core::host {

namespace {
std::atomic<uint64_t> gIpcIdCounter{1};

#ifdef _WIN32
std::wstring utf8ToWide(const std::string& utf8)
{
    if (utf8.empty()) return {};
    const int needed = MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), static_cast<int>(utf8.size()), nullptr, 0);
    if (needed <= 0) return std::wstring(utf8.begin(), utf8.end());
    std::wstring out(static_cast<size_t>(needed), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), static_cast<int>(utf8.size()), out.data(), needed);
    return out;
}

std::string quoteWin32Arg(const std::string& arg)
{
    if (arg.find_first_of(" \t\n\v\"") == std::string::npos && !arg.empty())
        return arg;
    std::string out = "\"";
    size_t backslashes = 0;
    for (char c : arg) {
        if (c == '\\') {
            ++backslashes;
        } else if (c == '"') {
            out.append(backslashes * 2 + 1, '\\');
            out.push_back('"');
            backslashes = 0;
        } else {
            out.append(backslashes, '\\');
            out.push_back(c);
            backslashes = 0;
        }
    }
    out.append(backslashes * 2, '\\');
    out.push_back('"');
    return out;
}
#endif
} // namespace

// ============================================================================
// OsSharedMemoryRegion
// ============================================================================

OsSharedMemoryRegion::~OsSharedMemoryRegion()
{
    close();
}

OsSharedMemoryRegion::OsSharedMemoryRegion(OsSharedMemoryRegion&& other) noexcept
    : name_(std::move(other.name_)),
      sizeBytes_(other.sizeBytes_),
      handle_(other.handle_),
      view_(other.view_),
      creator_(other.creator_)
{
    other.handle_ = nullptr;
    other.view_ = nullptr;
    other.sizeBytes_ = 0;
    other.creator_ = false;
}

OsSharedMemoryRegion& OsSharedMemoryRegion::operator=(OsSharedMemoryRegion&& other) noexcept
{
    if (this != &other) {
        close();
        name_ = std::move(other.name_);
        sizeBytes_ = other.sizeBytes_;
        handle_ = other.handle_;
        view_ = other.view_;
        creator_ = other.creator_;
        other.handle_ = nullptr;
        other.view_ = nullptr;
        other.sizeBytes_ = 0;
        other.creator_ = false;
    }
    return *this;
}

bool OsSharedMemoryRegion::create(const std::string& name, size_t sizeBytes)
{
    close();
    if (name.empty() || sizeBytes == 0) return false;
#ifdef _WIN32
    const std::wstring wname = utf8ToWide(name);
    const DWORD high = static_cast<DWORD>((static_cast<uint64_t>(sizeBytes) >> 32) & 0xffffffffull);
    const DWORD low  = static_cast<DWORD>(static_cast<uint64_t>(sizeBytes) & 0xffffffffull);
    HANDLE mapping = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, high, low, wname.c_str());
    if (!mapping) return false;
    void* ptr = MapViewOfFile(mapping, FILE_MAP_ALL_ACCESS, 0, 0, sizeBytes);
    if (!ptr) {
        CloseHandle(mapping);
        return false;
    }
    name_ = name;
    sizeBytes_ = sizeBytes;
    handle_ = mapping;
    view_ = ptr;
    creator_ = true;
    return true;
#else
    std::string posixName = (name.front() == '/') ? name : ("/" + name);
    int fd = shm_open(posixName.c_str(), O_CREAT | O_RDWR, 0600);
    if (fd < 0) return false;
    if (ftruncate(fd, static_cast<off_t>(sizeBytes)) != 0) {
        ::close(fd);
        shm_unlink(posixName.c_str());
        return false;
    }
    void* ptr = mmap(nullptr, sizeBytes, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    ::close(fd);
    if (ptr == MAP_FAILED) {
        shm_unlink(posixName.c_str());
        return false;
    }
    name_ = posixName;
    sizeBytes_ = sizeBytes;
    view_ = ptr;
    creator_ = true;
    return true;
#endif
}

bool OsSharedMemoryRegion::open(const std::string& name, size_t sizeBytes)
{
    close();
    if (name.empty() || sizeBytes == 0) return false;
#ifdef _WIN32
    const std::wstring wname = utf8ToWide(name);
    HANDLE mapping = OpenFileMappingW(FILE_MAP_ALL_ACCESS, FALSE, wname.c_str());
    if (!mapping) return false;
    void* ptr = MapViewOfFile(mapping, FILE_MAP_ALL_ACCESS, 0, 0, sizeBytes);
    if (!ptr) {
        CloseHandle(mapping);
        return false;
    }
    name_ = name;
    sizeBytes_ = sizeBytes;
    handle_ = mapping;
    view_ = ptr;
    creator_ = false;
    return true;
#else
    std::string posixName = (name.front() == '/') ? name : ("/" + name);
    int fd = shm_open(posixName.c_str(), O_RDWR, 0600);
    if (fd < 0) return false;
    void* ptr = mmap(nullptr, sizeBytes, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    ::close(fd);
    if (ptr == MAP_FAILED) return false;
    name_ = posixName;
    sizeBytes_ = sizeBytes;
    view_ = ptr;
    creator_ = false;
    return true;
#endif
}

void OsSharedMemoryRegion::close() noexcept
{
#ifdef _WIN32
    if (view_ != nullptr) {
        UnmapViewOfFile(view_);
        view_ = nullptr;
    }
    if (handle_ != nullptr) {
        CloseHandle(static_cast<HANDLE>(handle_));
        handle_ = nullptr;
    }
#else
    if (view_ != nullptr) {
        munmap(view_, sizeBytes_);
        view_ = nullptr;
    }
    if (creator_ && !name_.empty()) {
        shm_unlink(name_.c_str());
    }
#endif
    name_.clear();
    sizeBytes_ = 0;
    creator_ = false;
}

// ============================================================================
// OsNamedSignal
// ============================================================================

OsNamedSignal::~OsNamedSignal()
{
    close();
}

OsNamedSignal::OsNamedSignal(OsNamedSignal&& other) noexcept
    : name_(std::move(other.name_)), handle_(other.handle_)
{
    other.handle_ = nullptr;
}

OsNamedSignal& OsNamedSignal::operator=(OsNamedSignal&& other) noexcept
{
    if (this != &other) {
        close();
        name_ = std::move(other.name_);
        handle_ = other.handle_;
        other.handle_ = nullptr;
    }
    return *this;
}

bool OsNamedSignal::create(const std::string& name)
{
    close();
    if (name.empty()) return false;
#ifdef _WIN32
    const std::wstring wname = utf8ToWide(name);
    HANDLE ev = CreateEventW(nullptr, FALSE, FALSE, wname.c_str());
    if (!ev) return false;
    name_ = name;
    handle_ = ev;
    return true;
#else
    std::string posixName = (name.front() == '/') ? name : ("/" + name);
    sem_t* sem = sem_open(posixName.c_str(), O_CREAT, 0600, 0);
    if (sem == SEM_FAILED) return false;
    name_ = posixName;
    handle_ = sem;
    return true;
#endif
}

bool OsNamedSignal::open(const std::string& name)
{
    close();
    if (name.empty()) return false;
#ifdef _WIN32
    const std::wstring wname = utf8ToWide(name);
    HANDLE ev = OpenEventW(EVENT_MODIFY_STATE | SYNCHRONIZE, FALSE, wname.c_str());
    if (!ev) return false;
    name_ = name;
    handle_ = ev;
    return true;
#else
    std::string posixName = (name.front() == '/') ? name : ("/" + name);
    sem_t* sem = sem_open(posixName.c_str(), 0);
    if (sem == SEM_FAILED) return false;
    name_ = posixName;
    handle_ = sem;
    return true;
#endif
}

void OsNamedSignal::close() noexcept
{
#ifdef _WIN32
    if (handle_ != nullptr) {
        CloseHandle(static_cast<HANDLE>(handle_));
        handle_ = nullptr;
    }
#else
    if (handle_ != nullptr) {
        sem_close(static_cast<sem_t*>(handle_));
        handle_ = nullptr;
    }
#endif
    name_.clear();
}

void OsNamedSignal::signal() noexcept
{
#ifdef _WIN32
    if (handle_ != nullptr) {
        SetEvent(static_cast<HANDLE>(handle_));
    }
#else
    if (handle_ != nullptr) {
        sem_post(static_cast<sem_t*>(handle_));
    }
#endif
}

bool OsNamedSignal::waitForMs(uint32_t timeoutMs) noexcept
{
#ifdef _WIN32
    if (handle_ == nullptr) return false;
    return WaitForSingleObject(static_cast<HANDLE>(handle_), timeoutMs) == WAIT_OBJECT_0;
#else
    if (handle_ == nullptr) return false;
    struct timespec ts {};
    clock_gettime(CLOCK_REALTIME, &ts);
    ts.tv_sec += static_cast<time_t>(timeoutMs / 1000u);
    ts.tv_nsec += static_cast<long>((timeoutMs % 1000u) * 1000000L);
    if (ts.tv_nsec >= 1000000000L) {
        ts.tv_sec += 1;
        ts.tv_nsec -= 1000000000L;
    }
    while (sem_timedwait(static_cast<sem_t*>(handle_), &ts) != 0) {
        if (errno != EINTR) return false;
    }
    return true;
#endif
}

// ============================================================================
// OsOrphanReaperJob
// ============================================================================

OsOrphanReaperJob::~OsOrphanReaperJob()
{
    shutdown();
}

bool OsOrphanReaperJob::initialize()
{
#ifdef _WIN32
    if (jobHandle_ != nullptr) return true;
    HANDLE job = CreateJobObjectW(nullptr, nullptr);
    if (!job) return false;
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION info{};
    info.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (!SetInformationJobObject(job, JobObjectExtendedLimitInformation, &info, sizeof(info))) {
        CloseHandle(job);
        return false;
    }
    jobHandle_ = job;
    return true;
#else
    jobHandle_ = reinterpret_cast<void*>(1);
    return true;
#endif
}

void OsOrphanReaperJob::shutdown() noexcept
{
#ifdef _WIN32
    if (jobHandle_ != nullptr) {
        CloseHandle(static_cast<HANDLE>(jobHandle_));
        jobHandle_ = nullptr;
    }
#else
    jobHandle_ = nullptr;
#endif
}

bool OsOrphanReaperJob::attachProcess(void* nativeProcessHandle) noexcept
{
#ifdef _WIN32
    if (jobHandle_ == nullptr || nativeProcessHandle == nullptr) return false;
    return AssignProcessToJobObject(static_cast<HANDLE>(jobHandle_),
                                    static_cast<HANDLE>(nativeProcessHandle)) != FALSE;
#else
    (void)nativeProcessHandle;
    return true;
#endif
}

// ============================================================================
// OsProcessHandle
// ============================================================================

OsProcessHandle::~OsProcessHandle()
{
    close();
}

OsProcessHandle::OsProcessHandle(OsProcessHandle&& other) noexcept
    : processHandle_(other.processHandle_),
      threadHandle_(other.threadHandle_),
      readPipeHandle_(other.readPipeHandle_),
      pid_(other.pid_)
{
    other.processHandle_ = nullptr;
    other.threadHandle_ = nullptr;
    other.readPipeHandle_ = nullptr;
    other.pid_ = 0;
}

OsProcessHandle& OsProcessHandle::operator=(OsProcessHandle&& other) noexcept
{
    if (this != &other) {
        close();
        processHandle_ = other.processHandle_;
        threadHandle_ = other.threadHandle_;
        readPipeHandle_ = other.readPipeHandle_;
        pid_ = other.pid_;
        other.processHandle_ = nullptr;
        other.threadHandle_ = nullptr;
        other.readPipeHandle_ = nullptr;
        other.pid_ = 0;
    }
    return *this;
}

ProcessLaunchResult OsProcessHandle::launch(const std::string& executablePath,
                                            const std::vector<std::string>& args,
                                            OsOrphanReaperJob* reaper,
                                            bool captureStderr)
{
    close();
    ProcessLaunchResult res;
#ifdef _WIN32
    std::string cmdLine = quoteWin32Arg(executablePath);
    for (const auto& a : args) {
        cmdLine.push_back(' ');
        cmdLine += quoteWin32Arg(a);
    }
    std::wstring wCmd = utf8ToWide(cmdLine);

    HANDLE readPipe = nullptr;
    HANDLE writePipe = nullptr;
    if (captureStderr) {
        SECURITY_ATTRIBUTES sa{};
        sa.nLength = sizeof(sa);
        sa.bInheritHandle = TRUE;
        if (CreatePipe(&readPipe, &writePipe, &sa, 0)) {
            SetHandleInformation(readPipe, HANDLE_FLAG_INHERIT, 0);
        }
    }

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    if (writePipe != nullptr) {
        si.dwFlags = STARTF_USESTDHANDLES;
        si.hStdOutput = writePipe;
        si.hStdError = writePipe;
        si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    }

    PROCESS_INFORMATION pi{};
    const DWORD flags = CREATE_NO_WINDOW | (reaper != nullptr && reaper->isValid() ? CREATE_SUSPENDED : 0);
    const BOOL ok = CreateProcessW(nullptr, wCmd.data(), nullptr, nullptr,
                                   writePipe != nullptr ? TRUE : FALSE,
                                   flags, nullptr, nullptr, &si, &pi);
    if (writePipe != nullptr) CloseHandle(writePipe);

    if (!ok) {
        if (readPipe != nullptr) CloseHandle(readPipe);
        res.errorMessage = "CreateProcessW failed (" + std::to_string(GetLastError()) + ")";
        return res;
    }

    if (reaper != nullptr && reaper->isValid()) {
        (void)reaper->attachProcess(pi.hProcess);
        ResumeThread(pi.hThread);
    }

    processHandle_ = pi.hProcess;
    threadHandle_ = pi.hThread;
    readPipeHandle_ = readPipe;
    pid_ = static_cast<uint32_t>(pi.dwProcessId);
    res.launched = true;
    res.pid = pid_;
    return res;
#else
    (void)reaper;
    (void)captureStderr;
    std::vector<std::string> storage;
    storage.reserve(args.size() + 1);
    storage.push_back(executablePath);
    for (const auto& a : args) storage.push_back(a);
    std::vector<char*> argv;
    argv.reserve(storage.size() + 1);
    for (auto& s : storage) argv.push_back(s.data());
    argv.push_back(nullptr);
    pid_t childPid = 0;
    const int rc = posix_spawn(&childPid, executablePath.c_str(), nullptr, nullptr, argv.data(), environ);
    if (rc != 0) {
        res.errorMessage = std::string("posix_spawn failed: ") + std::strerror(rc);
        return res;
    }
    pid_ = static_cast<uint32_t>(childPid);
    processHandle_ = reinterpret_cast<void*>(static_cast<uintptr_t>(childPid));
    res.launched = true;
    res.pid = pid_;
    return res;
#endif
}

bool OsProcessHandle::isRunning() const noexcept
{
#ifdef _WIN32
    if (processHandle_ == nullptr) return false;
    DWORD exitCode = 0;
    if (!GetExitCodeProcess(static_cast<HANDLE>(processHandle_), &exitCode)) return false;
    return exitCode == STILL_ACTIVE;
#else
    if (pid_ == 0) return false;
    int status = 0;
    pid_t r = waitpid(static_cast<pid_t>(pid_), &status, WNOHANG);
    return r == 0;
#endif
}

bool OsProcessHandle::waitForExitMs(uint32_t timeoutMs, int32_t* outExitCode) noexcept
{
#ifdef _WIN32
    if (processHandle_ == nullptr) return true;
    DWORD waitRes = WaitForSingleObject(static_cast<HANDLE>(processHandle_), timeoutMs);
    if (waitRes != WAIT_OBJECT_0) return false;
    if (outExitCode != nullptr) {
        DWORD code = 0;
        GetExitCodeProcess(static_cast<HANDLE>(processHandle_), &code);
        *outExitCode = static_cast<int32_t>(code);
    }
    return true;
#else
    if (pid_ == 0) return true;
    const uint64_t deadline = monotonicNowMilliseconds() + timeoutMs;
    while (true) {
        int status = 0;
        pid_t r = waitpid(static_cast<pid_t>(pid_), &status, WNOHANG);
        if (r == static_cast<pid_t>(pid_)) {
            if (outExitCode != nullptr) {
                *outExitCode = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
            }
            return true;
        }
        if (monotonicNowMilliseconds() >= deadline) return false;
        usleep(1000);
    }
#endif
}

void OsProcessHandle::terminate(uint32_t exitCode) noexcept
{
#ifdef _WIN32
    if (processHandle_ != nullptr) {
        TerminateProcess(static_cast<HANDLE>(processHandle_), exitCode);
        WaitForSingleObject(static_cast<HANDLE>(processHandle_), 1000);
    }
#else
    (void)exitCode;
    if (pid_ != 0) {
        kill(static_cast<pid_t>(pid_), SIGKILL);
        int status = 0;
        waitpid(static_cast<pid_t>(pid_), &status, 0);
    }
#endif
}

void OsProcessHandle::close() noexcept
{
#ifdef _WIN32
    if (threadHandle_ != nullptr) {
        CloseHandle(static_cast<HANDLE>(threadHandle_));
        threadHandle_ = nullptr;
    }
    if (processHandle_ != nullptr) {
        CloseHandle(static_cast<HANDLE>(processHandle_));
        processHandle_ = nullptr;
    }
    if (readPipeHandle_ != nullptr) {
        CloseHandle(static_cast<HANDLE>(readPipeHandle_));
        readPipeHandle_ = nullptr;
    }
#else
    processHandle_ = nullptr;
#endif
    pid_ = 0;
}

std::string OsProcessHandle::readCapturedOutput()
{
#ifdef _WIN32
    if (readPipeHandle_ == nullptr) return {};
    std::string out;
    char buf[4096];
    DWORD avail = 0;
    while (PeekNamedPipe(static_cast<HANDLE>(readPipeHandle_), nullptr, 0, nullptr, &avail, nullptr) && avail > 0) {
        DWORD readBytes = 0;
        const DWORD toRead = avail < sizeof(buf) ? avail : static_cast<DWORD>(sizeof(buf));
        if (!ReadFile(static_cast<HANDLE>(readPipeHandle_), buf, toRead, &readBytes, nullptr) || readBytes == 0)
            break;
        out.append(buf, buf + readBytes);
    }
    return out;
#else
    return {};
#endif
}

// ============================================================================
// Monotonic clock & IPC channel naming
// ============================================================================

uint64_t monotonicNowMicroseconds() noexcept
{
#ifdef _WIN32
    static LARGE_INTEGER freq = [] {
        LARGE_INTEGER f{};
        QueryPerformanceFrequency(&f);
        return f;
    }();
    LARGE_INTEGER now{};
    QueryPerformanceCounter(&now);
    return static_cast<uint64_t>((now.QuadPart * 1000000ll) / (freq.QuadPart > 0 ? freq.QuadPart : 1));
#else
    const auto now = std::chrono::steady_clock::now().time_since_epoch();
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(now).count());
#endif
}

uint64_t monotonicNowMilliseconds() noexcept
{
    return monotonicNowMicroseconds() / 1000ull;
}

std::string generateIpcChannelId()
{
    const uint64_t seq = gIpcIdCounter.fetch_add(1, std::memory_order_relaxed);
    std::ostringstream oss;
#ifdef _WIN32
    oss << "PlugitVst3_" << GetCurrentProcessId() << "_" << seq << "_" << (monotonicNowMicroseconds() & 0xffffull);
#else
    oss << "plugit_vst3_" << getpid() << "_" << seq;
#endif
    return oss.str();
}

} // namespace plugit::core::host
