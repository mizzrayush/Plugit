#pragma once
#include <filesystem>
#include <string>
#include <vector>

namespace plugit::editor {

struct CrashDumpInfo {
    std::filesystem::path filePath;
    std::string fileName;
    uint64_t sizeBytes = 0;
};

/**
 * @brief Opt-in Windows local crash minidump recorder (Phase 7.142).
 *
 * Guarantees:
 * - Off by default; never installs an unhandled exception filter unless explicitly opted in.
 * - Writes local MiniDumpWriteDump (.dmp) files only — NEVER uploads or phones home.
 */
class CrashReporter final {
public:
    static bool install(const std::filesystem::path& dumpDir) noexcept;
    static void uninstall() noexcept;
    [[nodiscard]] static bool isInstalled() noexcept;
    [[nodiscard]] static std::filesystem::path configuredDumpDir();

    // Writes one Windows minidump synchronously for an exception pointer (or nullptr for current context).
    static bool writeCrashDumpNow(void* exceptionPointers,
                                  const std::filesystem::path& dumpDir,
                                  std::filesystem::path* writtenPathOut = nullptr,
                                  std::string* errOut = nullptr) noexcept;

    [[nodiscard]] static std::vector<CrashDumpInfo> listPendingCrashDumps(const std::filesystem::path& dumpDir);
    static void markCrashDumpsSeen(const std::filesystem::path& dumpDir);
};

} // namespace plugit::editor
