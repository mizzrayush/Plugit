#include "plugit/runtime/Vst3PluginScanner.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <filesystem>
#include <juce_core/juce_core.h>

namespace plugit::runtime {

using namespace plugit::core::host;

namespace {

std::string toLowerCopy(std::string s)
{
    for (char& c : s) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return s;
}

std::string normalizePathKey(const std::string& p)
{
    std::error_code ec;
    auto canonical = std::filesystem::weakly_canonical(std::filesystem::path(p), ec);
    std::string out = (!ec ? canonical.string() : p);
#ifdef _WIN32
    out = toLowerCopy(out);
#endif
    return out;
}

int64_t currentUnixSeconds() noexcept
{
    return static_cast<int64_t>(std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()).count());
}

} // namespace

Vst3PluginScanner::Vst3PluginScanner()
{
    const auto exeFile = juce::File::getSpecialLocation(juce::File::currentExecutableFile);
#ifdef _WIN32
    workerExePath_ = exeFile.getParentDirectory().getChildFile("PlugitHostWorker.exe").getFullPathName().toStdString();
#else
    workerExePath_ = exeFile.getParentDirectory().getChildFile("PlugitHostWorker").getFullPathName().toStdString();
#endif
    const auto appData = juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
                             .getChildFile("Plugit")
                             .getChildFile("Library");
    appData.createDirectory();
    catalogDir_ = appData.getFullPathName().toStdString();
    searchFolders_ = defaultSystemVst3Folders();
}

Vst3PluginScanner::~Vst3PluginScanner()
{
    cancelScan();
}

std::vector<std::string> Vst3PluginScanner::defaultSystemVst3Folders()
{
#ifdef _WIN32
    return {
        "C:\\Program Files\\Common Files\\VST3",
        juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
            .getChildFile("VST3").getFullPathName().toStdString()
    };
#elif defined(__APPLE__)
    return {
        "/Library/Audio/Plug-Ins/VST3",
        juce::File::getSpecialLocation(juce::File::userHomeDirectory)
            .getChildFile("Library/Audio/Plug-Ins/VST3").getFullPathName().toStdString()
    };
#else
    return {
        "/usr/lib/vst3",
        "/usr/local/lib/vst3",
        juce::File::getSpecialLocation(juce::File::userHomeDirectory)
            .getChildFile(".vst3").getFullPathName().toStdString()
    };
#endif
}

void Vst3PluginScanner::setWorkerExecutablePath(std::string exePath)
{
    std::lock_guard<std::mutex> lock(mutex_);
    workerExePath_ = std::move(exePath);
}

void Vst3PluginScanner::setCatalogDirectory(std::string dirPath)
{
    std::lock_guard<std::mutex> lock(mutex_);
    catalogDir_ = std::move(dirPath);
    std::error_code ec;
    std::filesystem::create_directories(catalogDir_, ec);
}

void Vst3PluginScanner::setSearchFolders(std::vector<std::string> folders)
{
    std::lock_guard<std::mutex> lock(mutex_);
    searchFolders_ = std::move(folders);
}

std::vector<std::string> Vst3PluginScanner::searchFolders() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return searchFolders_;
}

void Vst3PluginScanner::loadCachedCatalogAndBlacklist()
{
    std::lock_guard<std::mutex> lock(mutex_);
    const auto catFile = (std::filesystem::path(catalogDir_) / "vst3_catalog.json").string();
    const auto blFile  = (std::filesystem::path(catalogDir_) / "vst3_blacklist.json").string();
    (void)Vst3CatalogStore::loadCatalogFile(catFile, catalog_);
    (void)Vst3CatalogStore::loadBlacklistFile(blFile, blacklist_);
}

void Vst3PluginScanner::saveStateLocked() const
{
    std::error_code ec;
    std::filesystem::create_directories(catalogDir_, ec);
    const auto catFile = (std::filesystem::path(catalogDir_) / "vst3_catalog.json").string();
    const auto blFile  = (std::filesystem::path(catalogDir_) / "vst3_blacklist.json").string();
    (void)Vst3CatalogStore::saveCatalogFile(catFile, catalog_);
    (void)Vst3CatalogStore::saveBlacklistFile(blFile, blacklist_);
}

std::vector<std::string> Vst3PluginScanner::discoverVst3Bundles(const std::vector<std::string>& folders) const
{
    std::vector<std::string> bundles;
    std::vector<std::string> seen;

    for (const auto& root : folders) {
        if (root.empty()) continue;
        std::error_code ec;
        std::filesystem::path rootPath(root);
        if (!std::filesystem::exists(rootPath, ec)) continue;

        // Allow passing a direct `.vst3` bundle folder/file in searchFolders for testing convenience.
        if (toLowerCopy(rootPath.extension().string()) == ".vst3") {
            const std::string key = normalizePathKey(rootPath.string());
            if (std::find(seen.begin(), seen.end(), key) == seen.end()) {
                seen.push_back(key);
                bundles.push_back(rootPath.string());
            }
            continue;
        }

        for (auto it = std::filesystem::recursive_directory_iterator(
                 rootPath, std::filesystem::directory_options::skip_permission_denied, ec);
             it != std::filesystem::recursive_directory_iterator();
             it.increment(ec)) {
            if (ec) continue;
            const auto& p = it->path();
            if (toLowerCopy(p.extension().string()) == ".vst3") {
                const std::string key = normalizePathKey(p.string());
                if (std::find(seen.begin(), seen.end(), key) == seen.end()) {
                    seen.push_back(key);
                    bundles.push_back(p.string());
                }
                if (it->is_directory(ec)) {
                    it.disable_recursion_pending();
                }
            }
        }
    }
    std::sort(bundles.begin(), bundles.end());
    return bundles;
}

bool Vst3PluginScanner::probePluginBundleOutOfProcess(const std::string& vst3Path,
                                                        std::vector<ScannedVst3Plugin>& outPlugins,
                                                        std::string& outErrorReason,
                                                        std::string& outErrorCode)
{
    outPlugins.clear();
    std::string exePath;
    std::string catDir;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        exePath = workerExePath_;
        catDir = catalogDir_;
    }

    if (exePath.empty() || !std::filesystem::exists(exePath)) {
        outErrorCode = "WORKER_MISSING";
        outErrorReason = "PlugitHostWorker executable missing at: " + exePath;
        return false;
    }

    const std::string tempJson = (std::filesystem::path(catDir) / (generateIpcChannelId() + "_scan.json")).string();
    OsOrphanReaperJob tempReaper;
    (void)tempReaper.initialize();

    OsProcessHandle child;
    const auto res = child.launch(exePath, {"--scan", vst3Path, tempJson}, &tempReaper, true);
    if (!res.launched) {
        outErrorCode = "LAUNCH_FAILED";
        outErrorReason = res.errorMessage;
        return false;
    }

    int32_t exitCode = -1;
    const bool exited = child.waitForExitMs(12000u, &exitCode);
    const std::string childStderr = child.readCapturedOutput();
    if (!exited) {
        child.terminate(9);
        std::error_code ec;
        std::filesystem::remove(tempJson, ec);
        outErrorCode = "SCAN_TIMEOUT";
        outErrorReason = "Scan timed out (>12s) and was terminated out-of-process.";
        return false;
    }

    bool ok = false;
    if (exitCode == 0 && std::filesystem::exists(tempJson)) {
        std::error_code ec;
        const auto sz = std::filesystem::file_size(tempJson, ec);
        if (!ec && sz > 0) {
            std::FILE* fp = std::fopen(tempJson.c_str(), "rb");
            if (fp) {
                std::string jsonStr(sz, '\0');
                (void)std::fread(jsonStr.data(), 1, sz, fp);
                std::fclose(fp);
                ok = Vst3CatalogStore::parsePluginListJson(jsonStr, outPlugins);
            }
        }
    }

    std::error_code ec;
    std::filesystem::remove(tempJson, ec);

    if (!ok) {
        outErrorCode = (exitCode == 100 || exitCode < 0 || static_cast<uint32_t>(exitCode) >= 0xC0000000u)
                           ? "SCAN_CRASHED"
                           : ("EXIT_" + std::to_string(exitCode));
        outErrorReason = childStderr.empty()
                             ? ("Out-of-process scanner exited with code " + std::to_string(exitCode))
                             : childStderr;
        return false;
    }
    return true;
}

bool Vst3PluginScanner::probeSinglePluginOutOfProcess(const std::string& vst3Path,
                                                      ScannedVst3Plugin& outPlugin,
                                                      std::string& outErrorReason,
                                                      std::string& outErrorCode)
{
    std::vector<ScannedVst3Plugin> list;
    if (!probePluginBundleOutOfProcess(vst3Path, list, outErrorReason, outErrorCode) || list.empty())
        return false;
    outPlugin = std::move(list.front());
    return true;
}

void Vst3PluginScanner::scanWorkerMain(bool incremental, std::vector<std::string> explicitTargets)
{
    std::vector<std::string> folders;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        folders = searchFolders_;
        progress_ = Vst3ScanProgress{};
        progress_.scanning = true;
    }

    const std::vector<std::string> bundles = explicitTargets.empty()
                                                 ? discoverVst3Bundles(folders)
                                                 : explicitTargets;

    {
        std::lock_guard<std::mutex> lock(mutex_);
        progress_.totalDiscovered = static_cast<int>(bundles.size());
    }

    for (const auto& bundlePath : bundles) {
        if (cancelRequested_.load(std::memory_order_acquire)) break;

        const std::string key = normalizePathKey(bundlePath);
        const std::string stem = std::filesystem::path(bundlePath).stem().string();
        {
            std::lock_guard<std::mutex> lock(mutex_);
            progress_.currentPluginName = stem;
        }

        std::error_code ec;
        int64_t curMtime = 0;
        if (std::filesystem::exists(bundlePath, ec)) {
            curMtime = static_cast<int64_t>(std::chrono::duration_cast<std::chrono::seconds>(
                std::filesystem::last_write_time(bundlePath, ec).time_since_epoch()).count());
        }

        bool skip = false;
        if (incremental && explicitTargets.empty()) {
            std::lock_guard<std::mutex> lock(mutex_);
            for (const auto& cached : catalog_.plugins) {
                if (normalizePathKey(cached.filePath) == key && cached.fileMtimeUnixSec == curMtime) {
                    skip = true;
                    break;
                }
            }
            if (!skip) {
                for (const auto& bl : blacklist_.entries) {
                    if (normalizePathKey(bl.filePath) == key) {
                        skip = true;
                        break;
                    }
                }
            }
        }

        if (!skip) {
            std::vector<ScannedVst3Plugin> probedList;
            std::string errReason;
            std::string errCode;
            if (probePluginBundleOutOfProcess(bundlePath, probedList, errReason, errCode)) {
                std::lock_guard<std::mutex> lock(mutex_);
                catalog_.plugins.erase(
                    std::remove_if(catalog_.plugins.begin(), catalog_.plugins.end(),
                                   [&](const ScannedVst3Plugin& existing) {
                                       return normalizePathKey(existing.filePath) == key;
                                   }),
                    catalog_.plugins.end());
                for (auto& probed : probedList) {
                    probed.fileMtimeUnixSec = curMtime;
                    catalog_.plugins.push_back(std::move(probed));
                }

                blacklist_.entries.erase(
                    std::remove_if(blacklist_.entries.begin(), blacklist_.entries.end(),
                                   [&](const BlacklistedVst3Entry& e) {
                                       return normalizePathKey(e.filePath) == key;
                                   }),
                    blacklist_.entries.end());
                progress_.newlyScanned += static_cast<int>(probedList.size());
            } else {
                std::lock_guard<std::mutex> lock(mutex_);
                bool found = false;
                for (auto& bl : blacklist_.entries) {
                    if (normalizePathKey(bl.filePath) == key) {
                        bl.reason = errReason;
                        bl.lastErrorCode = errCode;
                        bl.failedAtUnixSec = currentUnixSeconds();
                        ++bl.failCount;
                        found = true;
                        break;
                    }
                }
                if (!found) {
                    BlacklistedVst3Entry bl;
                    bl.filePath = bundlePath;
                    bl.pluginName = stem;
                    bl.reason = errReason;
                    bl.lastErrorCode = errCode;
                    bl.failedAtUnixSec = currentUnixSeconds();
                    bl.failCount = 1;
                    blacklist_.entries.push_back(std::move(bl));
                }
                ++progress_.failedQuarantined;
            }
        }

        {
            std::lock_guard<std::mutex> lock(mutex_);
            ++progress_.processedCount;
            saveStateLocked();
        }
    }

    std::function<void()> cb;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        progress_.scanning = false;
        progress_.currentPluginName.clear();
        saveStateLocked();
        cb = onCatalogUpdated;
    }
    scanningFlag_.store(false, std::memory_order_release);
    if (cb) cb();
}

void Vst3PluginScanner::startBackgroundScan(bool incremental)
{
    cancelScan();
    cancelRequested_.store(false, std::memory_order_release);
    scanningFlag_.store(true, std::memory_order_release);
    scanThread_ = std::thread([this, incremental]() {
        scanWorkerMain(incremental);
    });
}

void Vst3PluginScanner::cancelScan()
{
    cancelRequested_.store(true, std::memory_order_release);
    if (scanThread_.joinable()) {
        scanThread_.join();
    }
    scanningFlag_.store(false, std::memory_order_release);
}

void Vst3PluginScanner::runScanSync(bool incremental)
{
    cancelScan();
    cancelRequested_.store(false, std::memory_order_release);
    scanningFlag_.store(true, std::memory_order_release);
    scanWorkerMain(incremental);
}

bool Vst3PluginScanner::retryBlacklistedPlugin(const std::string& filePath)
{
    if (filePath.empty()) return false;
    cancelScan();
    cancelRequested_.store(false, std::memory_order_release);
    scanningFlag_.store(true, std::memory_order_release);
    scanWorkerMain(false, {filePath});
    const auto bl = blacklistSnapshot();
    const std::string key = normalizePathKey(filePath);
    for (const auto& e : bl.entries) {
        if (normalizePathKey(e.filePath) == key) return false;
    }
    return true;
}

void Vst3PluginScanner::setBlacklistedIgnored(const std::string& filePath, bool ignored)
{
    std::lock_guard<std::mutex> lock(mutex_);
    const std::string key = normalizePathKey(filePath);
    for (auto& e : blacklist_.entries) {
        if (normalizePathKey(e.filePath) == key) {
            e.ignoredByUser = ignored;
        }
    }
    saveStateLocked();
}

void Vst3PluginScanner::clearBlacklist()
{
    std::lock_guard<std::mutex> lock(mutex_);
    blacklist_.entries.clear();
    saveStateLocked();
}

Vst3ScanProgress Vst3PluginScanner::progress() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return progress_;
}

Vst3CatalogData Vst3PluginScanner::catalogSnapshot() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return catalog_;
}

Vst3BlacklistData Vst3PluginScanner::blacklistSnapshot() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return blacklist_;
}

std::vector<ScannedVst3Plugin> Vst3PluginScanner::findCatalogMatches(const std::string& query) const
{
    std::lock_guard<std::mutex> lock(mutex_);
    const std::string q = toLowerCopy(query);
    std::vector<ScannedVst3Plugin> matches;
    for (const auto& pl : catalog_.plugins) {
        if (q.empty()
            || toLowerCopy(pl.name).find(q) != std::string::npos
            || toLowerCopy(pl.manufacturer).find(q) != std::string::npos
            || toLowerCopy(pl.category).find(q) != std::string::npos) {
            matches.push_back(pl);
        }
    }
    return matches;
}

} // namespace plugit::runtime
