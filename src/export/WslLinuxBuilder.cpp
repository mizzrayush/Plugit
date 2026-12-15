#include "plugit/export/WslLinuxBuilder.h"
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <sstream>
#include <thread>
#include <vector>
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

std::string shellSingleQuote(std::string_view s)
{
    std::string out = "'";
    for (char c : s) {
        if (c == '\'')
            out += "'\"'\"'";
        else
            out.push_back(c);
    }
    out.push_back('\'');
    return out;
}

#ifdef _WIN32
int runWslShellCommand(
    const std::string& distro,
    const std::string& bashScript,
    const std::function<void(std::string_view)>& onLine,
    const std::atomic<bool>* cancelRequested,
    std::string& capturedOut,
    DWORD timeoutMs = 0)
{
    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;

    HANDLE readPipe = nullptr;
    HANDLE writePipe = nullptr;
    if (!CreatePipe(&readPipe, &writePipe, &sa, 0))
        return -1;
    SetHandleInformation(readPipe, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOA si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdOutput = writePipe;
    si.hStdError = writePipe;

    PROCESS_INFORMATION pi{};
    std::string cmd = "wsl.exe";
    if (!distro.empty())
        cmd += " -d \"" + distro + "\"";
    cmd += " -- sh -lc \"" + [&]() {
        std::string esc;
        esc.reserve(bashScript.size() + 16);
        for (char c : bashScript) {
            if (c == '\\' || c == '"')
                esc.push_back('\\');
            esc.push_back(c);
        }
        return esc;
    }() + "\"";

    std::vector<char> cmdMutable(cmd.begin(), cmd.end());
    cmdMutable.push_back('\0');

    const BOOL ok = CreateProcessA(
        nullptr,
        cmdMutable.data(),
        nullptr,
        nullptr,
        TRUE,
        CREATE_NO_WINDOW,
        nullptr,
        nullptr,
        &si,
        &pi);
    CloseHandle(writePipe);

    if (!ok) {
        CloseHandle(readPipe);
        return -1;
    }

    const ULONGLONG startTick = GetTickCount64();
    std::string lineBuf;
    char buf[2048]{};
    for (;;) {
        if (cancelRequested != nullptr && cancelRequested->load(std::memory_order_acquire)) {
            TerminateProcess(pi.hProcess, 130);
            break;
        }
        if (timeoutMs > 0 && (GetTickCount64() - startTick) > timeoutMs) {
            TerminateProcess(pi.hProcess, 124);
            break;
        }
        DWORD avail = 0;
        if (!PeekNamedPipe(readPipe, nullptr, 0, nullptr, &avail, nullptr))
            break;
        if (avail > 0) {
            DWORD bytesRead = 0;
            if (!ReadFile(readPipe, buf, sizeof(buf) - 1, &bytesRead, nullptr) || bytesRead == 0)
                break;
            capturedOut.append(buf, bytesRead);
            lineBuf.append(buf, bytesRead);
            size_t nl = 0;
            while ((nl = lineBuf.find('\n')) != std::string::npos) {
                std::string line = lineBuf.substr(0, nl);
                lineBuf.erase(0, nl + 1);
                if (!line.empty() && line.back() == '\r')
                    line.pop_back();
                if (onLine)
                    onLine(line);
            }
        } else {
            const DWORD waitRes = WaitForSingleObject(pi.hProcess, 40);
            if (waitRes == WAIT_OBJECT_0) {
                // Drain remaining bytes
                DWORD remAvail = 0;
                while (PeekNamedPipe(readPipe, nullptr, 0, nullptr, &remAvail, nullptr) && remAvail > 0) {
                    DWORD bytesRead = 0;
                    if (!ReadFile(readPipe, buf, sizeof(buf) - 1, &bytesRead, nullptr) || bytesRead == 0)
                        break;
                    capturedOut.append(buf, bytesRead);
                    lineBuf.append(buf, bytesRead);
                }
                break;
            }
        }
    }
    if (!lineBuf.empty() && onLine) {
        if (lineBuf.back() == '\r')
            lineBuf.pop_back();
        onLine(lineBuf);
    }

    DWORD exitCode = 1;
    GetExitCodeProcess(pi.hProcess, &exitCode);
    CloseHandle(readPipe);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return static_cast<int>(exitCode);
}
#endif

} // namespace

std::string WslToolchainProbe::installInstructions() const
{
    if (!wslAvailable) {
        return "WSL2 is not installed or no Linux distro is configured on this Windows PC.\n"
               "Install Ubuntu in PowerShell (Admin):  wsl --install -d Ubuntu\n"
               "Meanwhile, a portable Linux CMake source bundle (build_linux.sh + .github/workflows/build_plugin.yml) "
               "was generated so you can build on any Linux machine or GitHub Actions.";
    }
    std::ostringstream os;
    os << "WSL2 Linux build toolchain is incomplete"
       << (distroName.empty() ? "" : " in distro '" + distroName + "'") << ":\n";
    if (!hasCmake) os << "  - missing cmake\n";
    if (!hasCxxCompiler) os << "  - missing C++ compiler (g++ or clang++)\n";
    if (!hasLinuxAudioX11Libs) os << "  - missing ALSA / X11 / FreeType / OpenGL dev headers (pkg-config alsa freetype2 x11 gl)\n";
    os << "Install inside WSL2 Ubuntu:\n"
       << "  sudo apt-get update && sudo apt-get install -y build-essential cmake ninja-build pkg-config "
       << "libasound2-dev libjack-jackd2-dev libfreetype-dev libx11-dev libxext-dev libxrandr-dev "
       << "libxinerama-dev libxcursor-dev libxcomposite-dev libgl1-mesa-dev libglu1-mesa-dev libcurl4-openssl-dev";
    return os.str();
}

std::string WslLinuxBuilder::windowsToWslPath(const std::filesystem::path& winPath)
{
    std::string raw = winPath.generic_string();
    if (raw.empty())
        return {};

    // Convert UNC WSL paths (//wsl.localhost/Distro/home/... or //wsl$/Distro/...) to POSIX /home/...
    auto lowerPrefix = [](std::string s) {
        for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return s;
    };
    const std::string low = lowerPrefix(raw);
    if (low.rfind("//wsl.localhost/", 0) == 0 || low.rfind("//wsl$/", 0) == 0) {
        const size_t prefixLen = (low.rfind("//wsl.localhost/", 0) == 0) ? 16 : 7;
        const size_t slashPos = raw.find('/', prefixLen);
        if (slashPos != std::string::npos)
            return raw.substr(slashPos);
        return "/";
    }

    // Already POSIX path
    if (raw.front() == '/')
        return raw;

    // Standard Windows drive path C:/... -> /mnt/c/...
    if (raw.size() >= 2 && std::isalpha(static_cast<unsigned char>(raw[0])) && raw[1] == ':') {
        const char drive = static_cast<char>(std::tolower(static_cast<unsigned char>(raw[0])));
        std::string rest = raw.substr(2);
        if (rest.empty())
            rest = "/";
        else if (rest.front() != '/')
            rest.insert(rest.begin(), '/');
        return std::string("/mnt/") + drive + rest;
    }

    return raw;
}

WslToolchainProbe WslLinuxBuilder::probeToolchain(const std::string& distro)
{
    WslToolchainProbe probe;
    probe.distroName = distro;
#ifdef _WIN32
    // Avoid blocking if wsl.exe doesn't even exist on PATH or System32
    const char* sysRoot = std::getenv("SystemRoot");
    std::error_code ec;
    const auto sysWsl = sysRoot
        ? (std::filesystem::path(sysRoot) / "System32" / "wsl.exe")
        : std::filesystem::path("C:/Windows/System32/wsl.exe");
    if (!std::filesystem::exists(sysWsl, ec)) {
        probe.rawDetails = "wsl.exe not found in System32";
        return probe;
    }

    const std::string checkScript =
        "echo PLUGIT_WSL_OK=1; "
        "command -v cmake >/dev/null 2>&1 && echo PLUGIT_CMAKE=1; "
        "command -v ninja >/dev/null 2>&1 && echo PLUGIT_NINJA=1; "
        "(command -v g++ >/dev/null 2>&1 || command -v clang++ >/dev/null 2>&1) && echo PLUGIT_CXX=1; "
        "pkg-config --exists alsa freetype2 x11 gl >/dev/null 2>&1 && echo PLUGIT_LIBS=1; "
        "true";
    std::string out;
    const int rc = runWslShellCommand(distro, checkScript, {}, nullptr, out, 6000);
    probe.rawDetails = out;
    if (rc == 0 && out.find("PLUGIT_WSL_OK=1") != std::string::npos) {
        probe.wslAvailable = true;
        probe.hasCmake = (out.find("PLUGIT_CMAKE=1") != std::string::npos);
        probe.hasNinja = (out.find("PLUGIT_NINJA=1") != std::string::npos);
        probe.hasCxxCompiler = (out.find("PLUGIT_CXX=1") != std::string::npos);
        probe.hasLinuxAudioX11Libs = (out.find("PLUGIT_LIBS=1") != std::string::npos);
    }
#elif defined(__linux__)
    probe.wslAvailable = true;
    probe.hasCmake = (std::system("command -v cmake >/dev/null 2>&1") == 0);
    probe.hasNinja = (std::system("command -v ninja >/dev/null 2>&1") == 0);
    probe.hasCxxCompiler = (std::system("command -v g++ >/dev/null 2>&1 || command -v clang++ >/dev/null 2>&1") == 0);
    probe.hasLinuxAudioX11Libs = (std::system("pkg-config --exists alsa freetype2 x11 gl >/dev/null 2>&1") == 0);
#endif
    return probe;
}

std::string WslLinuxBuilder::buildCmakeShellCommand(
    const ExportValidationReport& report,
    const ExportRequest& request,
    const std::string& wslStagingDir,
    const std::string& wslBuildDir,
    const std::string& wslSdkDir,
    const std::string& wslDepsCacheDir)
{
    const std::string cfgType = request.buildType.empty() ? "RelWithDebInfo" : request.buildType;
    const auto jobs = std::max(2u, std::thread::hardware_concurrency());
    std::ostringstream sh;
    sh << "set -euo pipefail; "
       << "GEN_FLAG=''; "
       << "if command -v ninja >/dev/null 2>&1; then GEN_FLAG='-G Ninja'; fi; "
       << "cmake -S " << shellSingleQuote(wslStagingDir)
       << " -B " << shellSingleQuote(wslBuildDir)
       << " $GEN_FLAG"
       << " -DCMAKE_BUILD_TYPE=" << shellSingleQuote(cfgType)
       << " -DPLUGIT_SDK_DIR=" << shellSingleQuote(wslSdkDir);
    if (!wslDepsCacheDir.empty())
        sh << " -DPLUGIT_DEPS_CACHE=" << shellSingleQuote(wslDepsCacheDir);
    if (report.enableAra2)
        sh << " -DPLUGIT_ENABLE_ARA2=ON";
    sh << "; cmake --build " << shellSingleQuote(wslBuildDir)
       << " --parallel " << std::to_string(jobs);
    return sh.str();
}

ExportBuildResult WslLinuxBuilder::build(
    ExportBuildResult& result,
    const model::PatchDocument&,
    const ExportRequest& request,
    ExportProgressCallback onProgress,
    const std::atomic<bool>* cancelRequested)
{
    auto emit = [&](float p, const std::string& stage, const std::string& detail, const std::string& logLine = {}) {
        if (!onProgress)
            return;
        ExportProgressInfo info;
        info.progress = p;
        info.stage = stage;
        info.detail = detail;
        info.logLine = logLine;
        onProgress(info);
    };

    std::error_code ec;
    result.buildDir = result.generated.stagingDir / "build_linux";
    std::filesystem::create_directories(result.buildDir, ec);

    emit(0.10f, "Probing WSL2", "Checking WSL2 Linux toolchain (cmake, g++/clang++, ALSA/X11)...");
    const auto probe = probeToolchain(request.wslDistro);
    if (!probe.canCompile()) {
        result.success = false;
        result.errorMessage = probe.installInstructions();
        result.packagingNotices.push_back(
            "Portable Linux source bundle ready in: " + result.generated.stagingDir.string());
        emit(0.12f, "Failed", result.errorMessage, result.errorMessage);
        return result;
    }

    const std::string wslStaging = windowsToWslPath(result.generated.stagingDir);
    const std::string wslBuild = windowsToWslPath(result.buildDir);
    const std::string wslSdk = windowsToWslPath(request.sdkRootDir);
    const std::string wslDeps = request.depsCacheDir.empty()
        ? std::string{}
        : windowsToWslPath(request.depsCacheDir);
    const std::string cmd = buildCmakeShellCommand(
        result.report, request, wslStaging, wslBuild, wslSdk, wslDeps);

    emit(0.18f, "Configuring CMake (WSL2)", "Configuring Linux targets in WSL2...", cmd);

    int exitCode = -1;
    std::string capturedLog = cmd + "\n";
#ifdef _WIN32
    ExportProgressInfo progState;
    progState.progress = 0.18f;
    progState.stage = "Compiling (WSL2)";
    progState.detail = "Building Linux plugins via WSL2...";
    exitCode = runWslShellCommand(
        request.wslDistro,
        cmd,
        [&](std::string_view line) {
            ExportBuilder::parseBuildLogLine(line, progState);
            if (onProgress)
                onProgress(progState);
        },
        cancelRequested,
        capturedLog,
        0);
#elif defined(__linux__)
    exitCode = std::system(cmd.c_str());
#endif

    result.buildLog = capturedLog;
    {
        std::ofstream logOut(result.buildDir / "export_linux_build.log", std::ios::binary);
        if (logOut)
            logOut.write(capturedLog.data(), static_cast<std::streamsize>(capturedLog.size()));
    }

    if (cancelRequested != nullptr && cancelRequested->load(std::memory_order_acquire)) {
        result.cancelled = true;
        result.success = false;
        result.errorMessage = "Linux WSL2 export build cancelled by user.";
        emit(0.95f, "Cancelled", result.errorMessage);
        return result;
    }

    if (exitCode != 0) {
        result.success = false;
        result.errorMessage = "Linux WSL2 CMake build failed (exit code " + std::to_string(exitCode)
            + "). See " + (result.buildDir / "export_linux_build.log").string();
        emit(0.95f, "Failed", result.errorMessage);
        return result;
    }

    const std::string cfgType = request.buildType.empty() ? "RelWithDebInfo" : request.buildType;
    const auto artefactsRoot = result.buildDir / (result.report.pluginSlug + "_artefacts") / cfgType;
    if (std::filesystem::exists(artefactsRoot, ec)) {
        for (auto it = std::filesystem::recursive_directory_iterator(artefactsRoot, ec);
             it != std::filesystem::recursive_directory_iterator(); ++it)
        {
            const auto& p = it->path();
            const auto ext = p.extension().string();
            const bool isBundle = (ext == ".vst3" || ext == ".clap" || ext == ".lv2");
            const bool isStandaloneBin = (p.parent_path().filename() == "Standalone"
                                          && std::filesystem::is_regular_file(p, ec));
            if (isBundle || isStandaloneBin) {
                result.artifactPaths.push_back(p);
                if (isBundle && std::filesystem::is_directory(p, ec))
                    it.disable_recursion_pending();
            }
        }
    }

    result.success = !result.artifactPaths.empty();
    if (!result.success) {
        result.errorMessage = "WSL2 build finished with exit 0, but no Linux plugin binaries (.vst3/.clap/.lv2/Standalone) were found under "
            + artefactsRoot.string();
        emit(0.96f, "Failed", result.errorMessage);
        return result;
    }

    emit(1.0f, "Complete", "Linux WSL2 export complete (" + std::to_string(result.artifactPaths.size()) + " artifacts).");
    return result;
}

} // namespace plugit::exporter
