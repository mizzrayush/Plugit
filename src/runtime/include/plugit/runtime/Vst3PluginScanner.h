#pragma once
#include "plugit/core/host/OsSharedMemory.h"
#include "plugit/core/host/Vst3CatalogTypes.h"

#include <atomic>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace plugit::runtime {

struct Vst3ScanProgress {
    bool scanning = false;
    int totalDiscovered = 0;
    int processedCount = 0;
    int newlyScanned = 0;
    int failedQuarantined = 0;
    std::string currentPluginName;
};

// Background VST3 scanner launching disposable PlugitHostWorker `--scan` subprocesses
// with timeout & crash quarantine, persisting `vst3_catalog.json` & `vst3_blacklist.json`.
class Vst3PluginScanner {
public:
    Vst3PluginScanner();
    ~Vst3PluginScanner();

    Vst3PluginScanner(const Vst3PluginScanner&) = delete;
    Vst3PluginScanner& operator=(const Vst3PluginScanner&) = delete;

    void setWorkerExecutablePath(std::string exePath);
    void setCatalogDirectory(std::string dirPath);
    void setSearchFolders(std::vector<std::string> folders);
    [[nodiscard]] std::vector<std::string> searchFolders() const;
    [[nodiscard]] static std::vector<std::string> defaultSystemVst3Folders();

    // Load cached catalog & blacklist immediately on startup without running worker scans.
    void loadCachedCatalogAndBlacklist();

    // Starts non-blocking background scan (`incremental = true` skips unchanged cached/blacklisted bundles).
    void startBackgroundScan(bool incremental = true);
    void cancelScan();

    // Synchronous scan helper (used by CLI & automated integration tests).
    void runScanSync(bool incremental = true);

    // Retry or ignore quarantined blacklist entries cleanly (`6.8`, `6.27`).
    bool retryBlacklistedPlugin(const std::string& filePath);
    void setBlacklistedIgnored(const std::string& filePath, bool ignored);
    void clearBlacklist();

    [[nodiscard]] Vst3ScanProgress progress() const;
    [[nodiscard]] plugit::core::host::Vst3CatalogData catalogSnapshot() const;
    [[nodiscard]] plugit::core::host::Vst3BlacklistData blacklistSnapshot() const;
    [[nodiscard]] std::vector<plugit::core::host::ScannedVst3Plugin> findCatalogMatches(const std::string& query) const;

    std::function<void()> onCatalogUpdated;

private:
    std::vector<std::string> discoverVst3Bundles(const std::vector<std::string>& folders) const;
    bool probeSinglePluginOutOfProcess(const std::string& vst3Path,
                                       plugit::core::host::ScannedVst3Plugin& outPlugin,
                                       std::string& outErrorReason,
                                       std::string& outErrorCode);
    bool probePluginBundleOutOfProcess(const std::string& vst3Path,
                                       std::vector<plugit::core::host::ScannedVst3Plugin>& outPlugins,
                                       std::string& outErrorReason,
                                       std::string& outErrorCode);
    void scanWorkerMain(bool incremental, std::vector<std::string> explicitTargets = {});
    void saveStateLocked() const;

    std::string workerExePath_;
    std::string catalogDir_;
    std::vector<std::string> searchFolders_;

    mutable std::mutex mutex_;
    plugit::core::host::Vst3CatalogData catalog_;
    plugit::core::host::Vst3BlacklistData blacklist_;
    Vst3ScanProgress progress_;

    std::atomic<bool> cancelRequested_{false};
    std::atomic<bool> scanningFlag_{false};
    std::thread scanThread_;
};

} // namespace plugit::runtime
