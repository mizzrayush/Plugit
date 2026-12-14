#include "plugit/editor/CrashReporter.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <mutex>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dbghelp.h>
#endif

namespace plugit::editor {
namespace {

std::mutex g_crashMutex;
std::filesystem::path g_dumpDir;
std::atomic<bool> g_installed{false};

#ifdef _WIN32
LPTOP_LEVEL_EXCEPTION_FILTER g_prevFilter = nullptr;

using MiniDumpWriteDumpFn = BOOL(WINAPI*)(
    HANDLE, DWORD, HANDLE, MINIDUMP_TYPE,
    PMINIDUMP_EXCEPTION_INFORMATION,
    PMINIDUMP_USER_STREAM_INFORMATION,
    PMINIDUMP_CALLBACK_INFORMATION);

LONG WINAPI plugitUnhandledExceptionFilter(EXCEPTION_POINTERS* exInfo)
{
    if (g_installed.load(std::memory_order_acquire)) {
        std::filesystem::path dirCopy;
        {
            std::lock_guard<std::mutex> lock(g_crashMutex);
            dirCopy = g_dumpDir;
        }
        if (!dirCopy.empty())
            (void)CrashReporter::writeCrashDumpNow(exInfo, dirCopy, nullptr, nullptr);
    }
    return (g_prevFilter != nullptr) ? g_prevFilter(exInfo) : EXCEPTION_CONTINUE_SEARCH;
}
#endif

std::string makeTimestampFilename() noexcept
{
    const auto now = std::chrono::system_clock::now();
    const auto tt = std::chrono::system_clock::to_time_t(now);
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count() % 1000;
    std::tm tmBuf{};
#ifdef _WIN32
    localtime_s(&tmBuf, &tt);
#else
    localtime_r(&tt, &tmBuf);
#endif
    char buf[64]{};
    std::snprintf(buf, sizeof(buf), "plugit_crash_%04d%02d%02d_%02d%02d%02d_%03d.dmp",
                  tmBuf.tm_year + 1900, tmBuf.tm_mon + 1, tmBuf.tm_mday,
                  tmBuf.tm_hour, tmBuf.tm_min, tmBuf.tm_sec, static_cast<int>(ms));
    return std::string(buf);
}

} // namespace

bool CrashReporter::install(const std::filesystem::path& dumpDir) noexcept
{
    try {
        if (dumpDir.empty())
            return false;
        std::error_code ec;
        std::filesystem::create_directories(dumpDir, ec);
        if (ec)
            return false;

        std::lock_guard<std::mutex> lock(g_crashMutex);
        g_dumpDir = dumpDir;
#ifdef _WIN32
        if (!g_installed.load(std::memory_order_relaxed))
            g_prevFilter = SetUnhandledExceptionFilter(&plugitUnhandledExceptionFilter);
#endif
        g_installed.store(true, std::memory_order_release);
        return true;
    } catch (...) {
        return false;
    }
}

void CrashReporter::uninstall() noexcept
{
    try {
        std::lock_guard<std::mutex> lock(g_crashMutex);
#ifdef _WIN32
        if (g_installed.load(std::memory_order_relaxed)) {
            SetUnhandledExceptionFilter(g_prevFilter);
            g_prevFilter = nullptr;
        }
#endif
        g_installed.store(false, std::memory_order_release);
        g_dumpDir.clear();
    } catch (...) {}
}

bool CrashReporter::isInstalled() noexcept
{
    return g_installed.load(std::memory_order_acquire);
}

std::filesystem::path CrashReporter::configuredDumpDir()
{
    std::lock_guard<std::mutex> lock(g_crashMutex);
    return g_dumpDir;
}

bool CrashReporter::writeCrashDumpNow(void* exceptionPointers,
                                      const std::filesystem::path& dumpDir,
                                      std::filesystem::path* writtenPathOut,
                                      std::string* errOut) noexcept
{
    try {
        if (dumpDir.empty()) {
            if (errOut) *errOut = "Crash dump directory is empty.";
            return false;
        }
        std::error_code ec;
        std::filesystem::create_directories(dumpDir, ec);
        if (ec) {
            if (errOut) *errOut = "Failed to create crash dump directory: " + ec.message();
            return false;
        }

        const auto dumpPath = dumpDir / makeTimestampFilename();
#ifdef _WIN32
        HMODULE dbgHelp = LoadLibraryW(L"DbgHelp.dll");
        if (dbgHelp == nullptr) {
            if (errOut) *errOut = "Unable to load DbgHelp.dll";
            return false;
        }
        auto writeDump = reinterpret_cast<MiniDumpWriteDumpFn>(
            GetProcAddress(dbgHelp, "MiniDumpWriteDump"));
        if (writeDump == nullptr) {
            FreeLibrary(dbgHelp);
            if (errOut) *errOut = "MiniDumpWriteDump entry point not found in DbgHelp.dll";
            return false;
        }

        HANDLE hFile = CreateFileW(
            dumpPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (hFile == INVALID_HANDLE_VALUE) {
            FreeLibrary(dbgHelp);
            if (errOut) *errOut = "Failed to open minidump output file.";
            return false;
        }

        MINIDUMP_EXCEPTION_INFORMATION exParam{};
        MINIDUMP_EXCEPTION_INFORMATION* exParamPtr = nullptr;
        if (exceptionPointers != nullptr) {
            exParam.ThreadId = GetCurrentThreadId();
            exParam.ExceptionPointers = static_cast<EXCEPTION_POINTERS*>(exceptionPointers);
            exParam.ClientPointers = FALSE;
            exParamPtr = &exParam;
        }

        const BOOL ok = writeDump(
            GetCurrentProcess(), GetCurrentProcessId(), hFile,
            MiniDumpNormal, exParamPtr, nullptr, nullptr);
        CloseHandle(hFile);
        FreeLibrary(dbgHelp);
        if (!ok) {
            if (errOut) *errOut = "MiniDumpWriteDump failed.";
            return false;
        }
        if (writtenPathOut)
            *writtenPathOut = dumpPath;
        return true;
#else
        (void)exceptionPointers;
        (void)dumpPath;
        if (errOut) *errOut = "Windows minidump reporting is only available on Windows.";
        return false;
#endif
    } catch (...) {
        return false;
    }
}

std::vector<CrashDumpInfo> CrashReporter::listPendingCrashDumps(const std::filesystem::path& dumpDir)
{
    std::vector<CrashDumpInfo> out;
    std::error_code ec;
    if (dumpDir.empty() || !std::filesystem::exists(dumpDir, ec))
        return out;

    for (const auto& entry : std::filesystem::directory_iterator(dumpDir, ec)) {
        if (!entry.is_regular_file(ec))
            continue;
        if (entry.path().extension() != ".dmp")
            continue;
        const auto name = entry.path().filename().string();
        if (name.rfind("seen_", 0) == 0)
            continue;
        CrashDumpInfo info;
        info.filePath = entry.path();
        info.fileName = name;
        info.sizeBytes = entry.file_size(ec);
        out.push_back(std::move(info));
    }
    std::sort(out.begin(), out.end(), [](const CrashDumpInfo& a, const CrashDumpInfo& b) {
        return a.fileName > b.fileName;
    });
    return out;
}

void CrashReporter::markCrashDumpsSeen(const std::filesystem::path& dumpDir)
{
    std::error_code ec;
    for (const auto& item : listPendingCrashDumps(dumpDir)) {
        const auto dst = item.filePath.parent_path() / ("seen_" + item.fileName);
        std::filesystem::rename(item.filePath, dst, ec);
    }
}

} // namespace plugit::editor
