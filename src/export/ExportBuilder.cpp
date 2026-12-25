#include "plugit/export/ExportBuilder.h"
#include "plugit/export/ExportValidator.h"
#include "plugit/export/InstallerCodegen.h"
#include "plugit/export/ManifestCodegen.h"
#include "plugit/export/WslLinuxBuilder.h"
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <thread>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace plugit::exporter {

namespace {

std::string readFileIfExists(const std::filesystem::path& p)
{
    std::ifstream ifs(p, std::ios::binary);
    if (!ifs)
        return {};
    return std::string((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
}

#ifdef _WIN32
std::filesystem::path findVsVars64()
{
    std::error_code ec;
    const char* pf86 = std::getenv("ProgramFiles(x86)");
    const char* pf64 = std::getenv("ProgramFiles");

    if (pf86) {
        const auto vswhere = std::filesystem::path(pf86) / "Microsoft Visual Studio" / "Installer" / "vswhere.exe";
        if (std::filesystem::exists(vswhere, ec)) {
            static std::atomic<uint64_t> tmpSeq{0};
            const auto tmpOut = std::filesystem::temp_directory_path()
                / ("plugit_vs_path_" + std::to_string(std::hash<std::thread::id>{}(std::this_thread::get_id()))
                   + "_" + std::to_string(tmpSeq.fetch_add(1, std::memory_order_relaxed)) + ".txt");
            const std::string cmd = "\"\"" + vswhere.string()
                                  + "\" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath > \""
                                  + tmpOut.string() + "\"\"";
            std::system(cmd.c_str());

            std::string installPath = readFileIfExists(tmpOut);
            std::filesystem::remove(tmpOut, ec);
            while (!installPath.empty() && (installPath.back() == '\r' || installPath.back() == '\n' || installPath.back() == ' '))
                installPath.pop_back();
            if (!installPath.empty()) {
                const auto vcvars = std::filesystem::path(installPath) / "VC" / "Auxiliary" / "Build" / "vcvars64.bat";
                if (std::filesystem::exists(vcvars, ec))
                    return vcvars;
            }
        }
    }

    for (const char* root : {pf86, pf64}) {
        if (!root) continue;
        for (const char* year : {"18", "2022", "17", "2019"}) {
            for (const char* edition : {"BuildTools", "Community", "Professional", "Enterprise"}) {
                const auto candidate = std::filesystem::path(root) / "Microsoft Visual Studio" / year / edition / "VC" / "Auxiliary" / "Build" / "vcvars64.bat";
                if (std::filesystem::exists(candidate, ec))
                    return candidate;
            }
        }
    }
    return {};
}
#endif

} // namespace

std::filesystem::path ExportBuilder::detectSdkRoot(const std::filesystem::path& hint)
{
    std::vector<std::filesystem::path> seeds;
    if (!hint.empty())
        seeds.push_back(hint);
    if (const char* envSdk = std::getenv("PLUGIT_SDK_DIR")) {
        if (*envSdk != '\0')
            seeds.push_back(std::filesystem::path(envSdk));
    }
    std::error_code ec;
    seeds.push_back(std::filesystem::current_path(ec));
#ifdef _WIN32
    wchar_t exeBuf[MAX_PATH]{};
    const DWORD nLen = GetModuleFileNameW(nullptr, exeBuf, MAX_PATH);
    if (nLen > 0 && nLen < MAX_PATH) {
        const auto exeDir = std::filesystem::path(exeBuf).parent_path();
        seeds.push_back(exeDir);
        seeds.push_back(exeDir.parent_path());
    }
#endif

    auto isSdkDir = [&ec](const std::filesystem::path& p) {
        return !p.empty()
            && std::filesystem::exists(p / "CMakeLists.txt", ec)
            && std::filesystem::exists(p / "src" / "runtime" / "CMakeLists.txt", ec);
    };

    for (auto cur : seeds) {
        for (int depth = 0; depth < 8 && !cur.empty(); ++depth) {
            if (isSdkDir(cur))
                return cur;
            // Support installed standalone layout: {app}/plugit_sdk or {app}/bin -> {app}/plugit_sdk
            if (isSdkDir(cur / "plugit_sdk"))
                return cur / "plugit_sdk";
            const auto parent = cur.parent_path();
            if (parent == cur) break;
            cur = parent;
        }
    }
    return {};
}

std::filesystem::path ExportBuilder::detectDepsCache(const std::filesystem::path& sdkRoot)
{
    if (sdkRoot.empty())
        return {};
    std::error_code ec;
    if (std::filesystem::exists(sdkRoot / "_deps" / "juce-src", ec))
        return sdkRoot / "_deps";
    if (std::filesystem::exists(sdkRoot.parent_path() / "_deps" / "juce-src", ec))
        return sdkRoot.parent_path() / "_deps";
    for (const char* preset : {"win-release", "win-debug", "release", "default"}) {
        const auto candidate = sdkRoot / "build" / preset / "_deps";
        if (std::filesystem::exists(candidate / "juce-src", ec))
            return candidate;
    }
    return {};
}

void ExportBuilder::parseBuildLogLine(std::string_view rawLine, ExportProgressInfo& state)
{
    while (!rawLine.empty() && (rawLine.back() == '\r' || rawLine.back() == '\n'))
        rawLine.remove_suffix(1);
    state.logLine.assign(rawLine);

    if (rawLine.empty())
        return;

    if (rawLine.front() == '[') {
        size_t pos = 1;
        int cur = 0;
        int tot = 0;
        bool hasCur = false;
        while (pos < rawLine.size() && std::isdigit(static_cast<unsigned char>(rawLine[pos]))) {
            cur = cur * 10 + (rawLine[pos] - '0');
            hasCur = true;
            ++pos;
        }
        if (hasCur && pos < rawLine.size() && rawLine[pos] == '/') {
            ++pos;
            bool hasTot = false;
            while (pos < rawLine.size() && std::isdigit(static_cast<unsigned char>(rawLine[pos]))) {
                tot = tot * 10 + (rawLine[pos] - '0');
                hasTot = true;
                ++pos;
            }
            if (hasTot && pos < rawLine.size() && rawLine[pos] == ']' && tot > 0 && cur >= 0 && cur <= tot) {
                state.completedSteps = cur;
                state.totalSteps = tot;
                const float frac = static_cast<float>(cur) / static_cast<float>(tot);
                state.progress = std::max(state.progress, 0.25f + 0.69f * frac);

                std::string_view desc = rawLine.substr(pos + 1);
                while (!desc.empty() && desc.front() == ' ')
                    desc.remove_prefix(1);
                const bool isLink = (desc.find("Linking ") != std::string_view::npos
                                     || desc.find("shared module") != std::string_view::npos
                                     || desc.find("executable") != std::string_view::npos);
                state.stage = isLink ? "Linking" : "Compiling";

                std::string shortDesc(desc);
                if (shortDesc.size() > 64) {
                    const size_t slash = shortDesc.find_last_of("/\\");
                    if (slash != std::string::npos && slash + 1 < shortDesc.size())
                        shortDesc = (isLink ? "Linking " : "Building ") + shortDesc.substr(slash + 1);
                    else
                        shortDesc = shortDesc.substr(0, 61) + "...";
                }
                state.detail = "[" + std::to_string(cur) + "/" + std::to_string(tot) + "] " + shortDesc;
                return;
            }
        }
    }

    if (rawLine.find("Configuring juceaide") != std::string_view::npos) {
        state.stage = "Configuring CMake";
        state.progress = std::max(state.progress, 0.13f);
        state.detail = "Configuring juceaide...";
    } else if (rawLine.find("Building juceaide") != std::string_view::npos) {
        state.stage = "Configuring CMake";
        state.progress = std::max(state.progress, 0.17f);
        state.detail = "Building juceaide helper...";
    } else if (rawLine.find("Building CLAP") != std::string_view::npos) {
        state.stage = "Configuring CMake";
        state.progress = std::max(state.progress, 0.21f);
        state.detail = "Configuring CLAP/VST3 targets...";
    } else if (rawLine.find("Configuring done") != std::string_view::npos) {
        state.stage = "Configuring CMake";
        state.progress = std::max(state.progress, 0.24f);
        state.detail = "CMake configuration complete";
    } else if (rawLine.find("creating ") != std::string_view::npos
               && rawLine.find("moduleinfo.json") != std::string_view::npos) {
        state.stage = "Linking";
        state.progress = std::max(state.progress, 0.96f);
        state.detail = "Generating VST3 moduleinfo.json...";
    }
}

ExportBuildResult ExportBuilder::build(const model::PatchDocument& doc, const ExportRequest& rawRequest)
{
    return build(doc, rawRequest, {}, nullptr);
}

ExportBuildResult ExportBuilder::build(
    const model::PatchDocument& doc,
    const ExportRequest& rawRequest,
    ExportProgressCallback onProgress,
    const std::atomic<bool>* cancelRequested)
{
    ExportBuildResult result;
    ExportProgressInfo progressState;
    auto emit = [&](float prog, const char* stage, const std::string& detail, const std::string& logLine = {}) {
        progressState.progress = std::max(progressState.progress, prog);
        progressState.stage = stage;
        progressState.detail = detail;
        progressState.logLine = logLine;
        if (onProgress)
            onProgress(progressState);
    };
    auto isCancelled = [&]() -> bool {
        return cancelRequested != nullptr && cancelRequested->load(std::memory_order_acquire);
    };

    emit(0.02f, "Validating", "Validating patch graph, nodes & parameters...");
    ExportRequest request = rawRequest;
    if (request.sdkRootDir.empty())
        request.sdkRootDir = detectSdkRoot();
    if (request.depsCacheDir.empty() && !request.sdkRootDir.empty())
        request.depsCacheDir = detectDepsCache(request.sdkRootDir);

    result.report = ExportValidator::validate(doc, request);
    if (!result.report.valid) {
        result.errorMessage = "Export validation failed";
        emit(progressState.progress, "Failed", result.errorMessage);
        return result;
    }
    if (isCancelled()) {
        result.cancelled = true;
        result.errorMessage = "Export cancelled by user.";
        emit(progressState.progress, "Cancelled", result.errorMessage);
        return result;
    }

    emit(0.07f, "Generating C++20", "Generating ExportManifest.h & embedded patch...");
    result.generated = ManifestCodegen::generate(doc, result.report, request);
    if (!result.generated.success) {
        result.errorMessage = result.generated.errorMessage;
        emit(progressState.progress, "Failed", result.errorMessage);
        return result;
    }
    if (isCancelled()) {
        result.cancelled = true;
        result.errorMessage = "Export cancelled by user.";
        emit(progressState.progress, "Cancelled", result.errorMessage);
        return result;
    }

    if (request.targetPlatform == ExportTargetPlatform::MacOsSource) {
#ifndef __APPLE__
        result.buildDir = result.generated.stagingDir;
        result.success = false;
        result.errorMessage =
            "macOS plugins (AU / AUv3 / VST3 / CLAP / .app) cannot be compiled locally on a Windows PC. "
            "Portable C++20/CMake source, build_macos.sh, and GitHub Actions workflow (.github/workflows/build_plugin.yml) "
            "were generated in: " + result.generated.stagingDir.string();
        result.packagingNotices.push_back(result.errorMessage);
        emit(progressState.progress, "Failed", result.errorMessage, result.errorMessage);
        return result;
#endif
    } else if (request.targetPlatform == ExportTargetPlatform::Linux) {
        return WslLinuxBuilder::build(result, doc, request, onProgress, cancelRequested);
    }

    std::error_code ec;
    result.buildDir = request.outputDir / result.report.pluginSlug / "build_bin";
    std::filesystem::create_directories(result.buildDir, ec);
    const auto logPath = result.buildDir / "export_build.log";
    emit(0.10f, "Configuring CMake", "Starting CMake + Ninja toolchain...");

    int exitCode = -1;
#ifdef _WIN32
    const auto batPath = result.buildDir / "run_export_build.bat";
    {
        std::ofstream bat(batPath, std::ios::binary | std::ios::trunc);
        bat << "@echo off\r\n";
        const auto vcvars = findVsVars64();
        if (!vcvars.empty())
            bat << "call \"" << vcvars.string() << "\" > nul\r\n";
        bat << "cmake -S \"" << result.generated.stagingDir.string() << "\" -B \"" << result.buildDir.string()
            << "\" -G Ninja -DCMAKE_BUILD_TYPE=" << request.buildType
            << " -DCMAKE_C_COMPILER=cl.exe -DCMAKE_CXX_COMPILER=cl.exe\r\n"
            << "if errorlevel 1 exit /b %errorlevel%\r\n"
            << "cmake --build \"" << result.buildDir.string() << "\" --parallel\r\n";
    }

    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    HANDLE hRead = nullptr;
    HANDLE hWrite = nullptr;
    if (!CreatePipe(&hRead, &hWrite, &sa, 0)) {
        result.errorMessage = "Failed to create build output pipe.";
        emit(progressState.progress, "Failed", result.errorMessage);
        return result;
    }
    SetHandleInformation(hRead, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOA si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = hWrite;
    si.hStdError = hWrite;
    PROCESS_INFORMATION pi{};
    std::string cmdLine = "cmd.exe /c \"\"" + batPath.string() + "\"\"";

    const BOOL okSpawn = CreateProcessA(
        nullptr, cmdLine.data(), nullptr, nullptr, TRUE,
        CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
    CloseHandle(hWrite);
    hWrite = nullptr;

    if (!okSpawn) {
        CloseHandle(hRead);
        result.errorMessage = "Failed to launch CMake/Ninja build process.";
        emit(progressState.progress, "Failed", result.errorMessage);
        return result;
    }

    std::ofstream logFile(logPath, std::ios::binary | std::ios::trunc);
    std::string pendingLine;
    char buf[4096];

    auto processChunk = [&](const char* data, DWORD bytes) {
        if (bytes == 0) return;
        if (logFile)
            logFile.write(data, bytes);
        result.buildLog.append(data, bytes);
        pendingLine.append(data, bytes);

        size_t nl = 0;
        while ((nl = pendingLine.find('\n')) != std::string::npos) {
            std::string line = pendingLine.substr(0, nl);
            pendingLine.erase(0, nl + 1);
            parseBuildLogLine(line, progressState);
            if (onProgress)
                onProgress(progressState);
        }
    };

    for (;;) {
        DWORD avail = 0;
        while (PeekNamedPipe(hRead, nullptr, 0, nullptr, &avail, nullptr) && avail > 0) {
            DWORD bytesRead = 0;
            if (!ReadFile(hRead, buf, std::min<DWORD>(avail, sizeof(buf)), &bytesRead, nullptr) || bytesRead == 0)
                break;
            processChunk(buf, bytesRead);
        }

        if (isCancelled()) {
            std::string killCmd = "taskkill /T /F /PID " + std::to_string(pi.dwProcessId);
            STARTUPINFOA ksi{};
            ksi.cb = sizeof(ksi);
            PROCESS_INFORMATION kpi{};
            if (CreateProcessA(nullptr, killCmd.data(), nullptr, nullptr, FALSE,
                               CREATE_NO_WINDOW, nullptr, nullptr, &ksi, &kpi))
            {
                WaitForSingleObject(kpi.hProcess, 3000);
                CloseHandle(kpi.hProcess);
                CloseHandle(kpi.hThread);
            }
            TerminateProcess(pi.hProcess, 1);
            WaitForSingleObject(pi.hProcess, 2000);
            CloseHandle(pi.hProcess);
            CloseHandle(pi.hThread);
            CloseHandle(hRead);
            result.cancelled = true;
            result.errorMessage = "Export cancelled by user.";
            emit(progressState.progress, "Cancelled", result.errorMessage);
            return result;
        }

        const DWORD waitRes = WaitForSingleObject(pi.hProcess, 20);
        if (waitRes != WAIT_TIMEOUT) {
            // Drain any remaining buffered pipe output after process termination
            while (PeekNamedPipe(hRead, nullptr, 0, nullptr, &avail, nullptr) && avail > 0) {
                DWORD bytesRead = 0;
                if (!ReadFile(hRead, buf, std::min<DWORD>(avail, sizeof(buf)), &bytesRead, nullptr) || bytesRead == 0)
                    break;
                processChunk(buf, bytesRead);
            }
            break;
        }
    }

    if (!pendingLine.empty()) {
        parseBuildLogLine(pendingLine, progressState);
        if (onProgress)
            onProgress(progressState);
    }

    DWORD winExit = 1;
    GetExitCodeProcess(pi.hProcess, &winExit);
    exitCode = static_cast<int>(winExit);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    CloseHandle(hRead);
#else
    const std::string cmd = "cmake -S \"" + result.generated.stagingDir.string() + "\" -B \"" + result.buildDir.string()
                          + "\" -G Ninja -DCMAKE_BUILD_TYPE=" + request.buildType
                          + " > \"" + logPath.string() + "\" 2>&1 && cmake --build \"" + result.buildDir.string()
                          + "\" --parallel >> \"" + logPath.string() + "\" 2>&1";
    exitCode = std::system(cmd.c_str());
    result.buildLog = readFileIfExists(logPath);
#endif

    if (exitCode != 0) {
        result.errorMessage = "CMake/Ninja export build failed with exit code " + std::to_string(exitCode);
        emit(progressState.progress, "Failed", result.errorMessage);
        return result;
    }

    const auto artefactsRoot = result.buildDir / (result.report.pluginSlug + "_artefacts") / request.buildType;
    if (std::filesystem::exists(artefactsRoot, ec)) {
        for (const auto& entry : std::filesystem::directory_iterator(artefactsRoot, ec)) {
            if (!entry.is_directory()) continue;
            for (const auto& sub : std::filesystem::directory_iterator(entry.path(), ec)) {
                const auto ext = sub.path().extension().string();
                if (ext == ".exe" || ext == ".vst3" || ext == ".clap") {
                    result.artifactPaths.push_back(sub.path());
                }
            }
        }
    }

    result.success = !result.artifactPaths.empty();
    if (!result.success) {
        result.errorMessage = "Build succeeded but no plugin artifacts were found under " + artefactsRoot.string();
        emit(progressState.progress, "Failed", result.errorMessage);
        return result;
    }

    const auto& ic = result.report.resolvedConfig.installerConfig;
    const auto& sc = result.report.resolvedConfig.signingConfig;

    auto signTargetArtifact = [&](const std::filesystem::path& artPath) {
        std::filesystem::path signTarget = artPath;
        if (artPath.extension() == ".vst3" && std::filesystem::is_directory(artPath, ec)) {
            const auto inner = artPath / "Contents" / "x86_64-win" / artPath.filename();
            if (std::filesystem::is_regular_file(inner, ec))
                signTarget = inner;
        }
        const auto signRes = InstallerCodegen::runAuthenticodeSign(
            sc, signTarget, request.signingPfxPassword, request.signToolOverridePath);
        if (!signRes.redactedLog.empty()) {
            result.buildLog += "\n" + signRes.redactedLog;
            emit(0.95f, "Signing", signRes.message);
        }
        if (!signRes.success && !signRes.message.empty())
            result.packagingNotices.push_back(signRes.message);
    };

    if (sc.enabled) {
        emit(0.93f, "Signing", "Running Authenticode signing on artifacts...");
        for (const auto& art : result.artifactPaths)
            signTargetArtifact(art);
    }

    if (ic.generateIss || ic.buildSetupExe) {
        InstallerRenderInput ir;
        ir.report = result.report;
        ir.formats = request.formats;
        ir.artefactsDir = artefactsRoot;
        ir.outputInstallerDir = artefactsRoot;
        const std::string ver = result.report.resolvedConfig.version.empty()
            ? "1.0.0" : result.report.resolvedConfig.version;
        const auto issOut = result.buildDir / (result.report.pluginSlug + "-" + ver + ".iss");
        std::string issErr;
        if (InstallerCodegen::writeIssScript(ir, issOut, &issErr)) {
            result.issScriptPath = issOut;
            result.packagingNotices.push_back("Generated Inno Setup script: " + issOut.string());
        } else if (!issErr.empty()) {
            result.packagingNotices.push_back(issErr);
        }

        if (ic.buildSetupExe && !result.issScriptPath.empty()) {
            emit(0.96f, "Packaging", "Compiling Windows Setup.exe (ISCC.exe)...");
            const auto isccRes = InstallerCodegen::runIsccCompiler(
                result.issScriptPath, request.isccOverridePath);
            if (!isccRes.redactedLog.empty())
                result.buildLog += "\n" + isccRes.redactedLog;
            if (!isccRes.message.empty())
                result.packagingNotices.push_back(isccRes.message);
            if (isccRes.success) {
                const auto setupExe = artefactsRoot / (result.report.pluginSlug + "-" + ver + "-Setup.exe");
                if (std::filesystem::is_regular_file(setupExe, ec)) {
                    result.setupExePath = setupExe;
                    result.artifactPaths.push_back(setupExe);
                    if (sc.enabled)
                        signTargetArtifact(setupExe);
                }
            }
        }
    }

    emit(1.0f, "Complete", "Built " + std::to_string(result.artifactPaths.size()) + " artifact(s)");
    return result;
}

} // namespace plugit::exporter
