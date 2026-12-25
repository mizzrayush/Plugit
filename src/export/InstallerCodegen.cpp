#include "plugit/export/InstallerCodegen.h"
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <sstream>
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

uint64_t fnv1a64Seeded(std::string_view text, uint64_t seed) noexcept
{
    uint64_t h = seed;
    for (unsigned char c : text) {
        h ^= static_cast<uint64_t>(c);
        h *= 1099511628211ull;
    }
    return h;
}

std::string normalizeWinPath(const std::filesystem::path& p)
{
    std::string s = p.lexically_normal().string();
    std::replace(s.begin(), s.end(), '/', '\\');
    return s;
}

std::string escapeIssQuoted(std::string_view in)
{
    std::string out;
    out.reserve(in.size() + 8);
    for (char ch : in) {
        if (ch == '"')
            out += "\"\"";
        else if (ch == '\r' || ch == '\n')
            out.push_back(' ');
        else
            out.push_back(ch);
    }
    return out;
}

bool containsFormat(const std::vector<ExportFormat>& formats, ExportFormat f) noexcept
{
    return std::find(formats.begin(), formats.end(), f) != formats.end();
}

std::filesystem::path findExecutableOnPath(const char* exeName)
{
    std::error_code ec;
    const char* pathEnv = std::getenv("PATH");
    if (pathEnv == nullptr)
        return {};
    std::stringstream ss(pathEnv);
    std::string dir;
#ifdef _WIN32
    constexpr char kSep = ';';
#else
    constexpr char kSep = ':';
#endif
    while (std::getline(ss, dir, kSep)) {
        if (dir.empty()) continue;
        const auto cand = std::filesystem::path(dir) / exeName;
        if (std::filesystem::is_regular_file(cand, ec))
            return cand;
    }
    return {};
}

#ifdef _WIN32
bool runHiddenProcess(const std::string& commandLine, int& outExitCode, std::string& outLog)
{
    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    HANDLE hRead = nullptr, hWrite = nullptr;
    if (!CreatePipe(&hRead, &hWrite, &sa, 0))
        return false;
    SetHandleInformation(hRead, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOA si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = hWrite;
    si.hStdError = hWrite;
    PROCESS_INFORMATION pi{};
    std::string cmd = "cmd.exe /C " + commandLine;
    const BOOL ok = CreateProcessA(
        nullptr, cmd.data(), nullptr, nullptr, TRUE,
        CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
    CloseHandle(hWrite);
    if (!ok) {
        CloseHandle(hRead);
        return false;
    }

    char buf[2048];
    DWORD bytesRead = 0;
    while (ReadFile(hRead, buf, sizeof(buf), &bytesRead, nullptr) && bytesRead > 0)
        outLog.append(buf, bytesRead);
    CloseHandle(hRead);

    WaitForSingleObject(pi.hProcess, 120000);
    DWORD exitCode = 1;
    GetExitCodeProcess(pi.hProcess, &exitCode);
    outExitCode = static_cast<int>(exitCode);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return true;
}
#endif

} // namespace

std::string InstallerCodegen::deriveDeterministicAppGuid(std::string_view bundleId)
{
    const std::string_view seed = bundleId.empty() ? std::string_view("com.plugit.patch") : bundleId;
    const uint64_t hi = fnv1a64Seeded(seed, 14695981039346656037ull);
    const uint64_t lo = fnv1a64Seeded(seed, 0x9e3779b97f4a7c15ull);

    const uint32_t d1 = static_cast<uint32_t>(hi >> 32);
    const uint16_t d2 = static_cast<uint16_t>((hi >> 16) & 0xFFFFu);
    const uint16_t d3 = static_cast<uint16_t>(((hi & 0x0FFFu) | 0x4000u));
    const uint16_t d4 = static_cast<uint16_t>((((lo >> 48) & 0x3FFFu) | 0x8000u));
    const uint64_t d5 = (lo & 0xFFFFFFFFFFFFull);

    std::ostringstream os;
    os << "{{"
       << std::uppercase << std::hex << std::setfill('0')
       << std::setw(8) << d1 << "-"
       << std::setw(4) << d2 << "-"
       << std::setw(4) << d3 << "-"
       << std::setw(4) << d4 << "-"
       << std::setw(12) << d5
       << "}}";
    return os.str();
}

std::string InstallerCodegen::renderIssScript(const InstallerRenderInput& input)
{
    const auto& cfg = input.report.resolvedConfig;
    const auto& ic = cfg.installerConfig;
    const std::string slug = input.report.pluginSlug.empty() ? "PlugitPlugin" : input.report.pluginSlug;
    const std::string name = cfg.pluginName.empty() ? "PlugitPlugin" : cfg.pluginName;
    const std::string company = cfg.companyName.empty() ? "Plugit" : cfg.companyName;
    const std::string version = cfg.version.empty() ? "1.0.0" : cfg.version;
    const std::filesystem::path artefactsDir = input.artefactsDir.empty()
        ? (std::filesystem::path("build") / (slug + "_artefacts") / "Release")
        : input.artefactsDir;
    const std::filesystem::path outDir = input.outputInstallerDir.empty()
        ? artefactsDir
        : input.outputInstallerDir;

    const bool hasVst3 = containsFormat(input.formats, ExportFormat::VST3);
    const bool hasClap = containsFormat(input.formats, ExportFormat::CLAP);
    const bool hasStandalone = containsFormat(input.formats, ExportFormat::Standalone);
    const bool hasSamples = !ic.samplePackPath.empty();

    std::ostringstream os;
    os << "; Generated by Plugit InstallerCodegen (Phase 7 Section Q)\n"
       << "[Setup]\n"
       << "AppId=" << deriveDeterministicAppGuid(cfg.bundleId) << "\n"
       << "AppName=" << escapeIssQuoted(name) << "\n"
       << "AppVersion=" << escapeIssQuoted(version) << "\n"
       << "AppVerName=" << escapeIssQuoted(name + " " + version) << "\n"
       << "AppPublisher=" << escapeIssQuoted(company) << "\n";
    if (!ic.publisherUrl.empty()) {
        os << "AppPublisherURL=" << escapeIssQuoted(ic.publisherUrl) << "\n"
           << "AppSupportURL=" << escapeIssQuoted(ic.publisherUrl) << "\n"
           << "AppUpdatesURL=" << escapeIssQuoted(ic.publisherUrl) << "\n";
    }
    os << "DefaultDirName={autopf64}\\" << escapeIssQuoted(company) << "\\" << escapeIssQuoted(name) << "\n"
       << "DefaultGroupName=" << escapeIssQuoted(company) << "\\" << escapeIssQuoted(name) << "\n"
       << "DisableProgramGroupPage=yes\n"
       << "ArchitecturesAllowed=x64compatible\n"
       << "ArchitecturesInstallIn64BitMode=x64compatible\n"
       << "PrivilegesRequired=admin\n"
       << "PrivilegesRequiredOverridesAllowed=dialog\n"
       << "OutputDir=" << escapeIssQuoted(normalizeWinPath(outDir)) << "\n"
       << "OutputBaseFilename=" << escapeIssQuoted(slug + "-" + version + "-Setup") << "\n"
       << "Compression=lzma2\n"
       << "SolidCompression=yes\n"
       << "WizardStyle=modern\n"
       << "UninstallDisplayName=" << escapeIssQuoted(name + " " + version) << "\n";
    if (!ic.eulaPath.empty())
        os << "LicenseFile=" << escapeIssQuoted(normalizeWinPath(ic.eulaPath)) << "\n";
    if (!ic.iconPath.empty())
        os << "SetupIconFile=" << escapeIssQuoted(normalizeWinPath(ic.iconPath)) << "\n";

    os << "\n[Languages]\n"
       << "Name: \"english\"; MessagesFile: \"compiler:Default.isl\"\n"
       << "\n[Types]\n"
       << "Name: \"full\"; Description: \"Full installation\"\n"
       << "Name: \"custom\"; Description: \"Custom installation\"; Flags: iscustom\n"
       << "\n[Components]\n";
    if (hasVst3)
        os << "Name: \"vst3\"; Description: \"VST3 Plugin (.vst3)\"; Types: full custom\n";
    if (hasClap)
        os << "Name: \"clap\"; Description: \"CLAP Plugin (.clap)\"; Types: full custom\n";
    if (hasStandalone)
        os << "Name: \"standalone\"; Description: \"Standalone Application (.exe)\"; Types: full custom\n";
    if (hasSamples)
        os << "Name: \"samples\"; Description: \"Sample Library (.plugsamplepack)\"; Types: full custom\n";

    const std::string vst3Dst = ic.vst3InstallDir.empty() ? "{commoncf64}\\VST3" : ic.vst3InstallDir;
    const std::string clapDst = ic.clapInstallDir.empty() ? "{commoncf64}\\CLAP" : ic.clapInstallDir;
    const std::string saDst = ic.standaloneInstallDir.empty() ? "{app}" : ic.standaloneInstallDir;

    os << "\n[Files]\n";
    if (hasVst3) {
        const auto srcVst3 = artefactsDir / "VST3" / (name + ".vst3");
        os << "Source: \"" << escapeIssQuoted(normalizeWinPath(srcVst3)) << "\\*\"; "
           << "DestDir: \"" << escapeIssQuoted(vst3Dst + "\\" + name + ".vst3") << "\"; "
           << "Components: vst3; Flags: ignoreversion recursesubdirs createallsubdirs\n";
    }
    if (hasClap) {
        const auto srcClap = artefactsDir / "CLAP" / (name + ".clap");
        os << "Source: \"" << escapeIssQuoted(normalizeWinPath(srcClap)) << "\"; "
           << "DestDir: \"" << escapeIssQuoted(clapDst) << "\"; "
           << "Components: clap; Flags: ignoreversion\n";
        if (input.report.usesOnnxRuntime) {
            const auto srcOnnx = artefactsDir / "CLAP" / "onnxruntime.dll";
            os << "Source: \"" << escapeIssQuoted(normalizeWinPath(srcOnnx)) << "\"; "
               << "DestDir: \"" << escapeIssQuoted(clapDst) << "\"; "
               << "Components: clap; Flags: onlyifdoesntexist uninsneveruninstall skipifsourcedoesntexist\n";
        }
    }
    if (hasStandalone) {
        const auto srcExe = artefactsDir / "Standalone" / (name + ".exe");
        os << "Source: \"" << escapeIssQuoted(normalizeWinPath(srcExe)) << "\"; "
           << "DestDir: \"" << escapeIssQuoted(saDst) << "\"; "
           << "Components: standalone; Flags: ignoreversion\n";
        if (input.report.usesOnnxRuntime) {
            const auto srcOnnx = artefactsDir / "Standalone" / "onnxruntime.dll";
            os << "Source: \"" << escapeIssQuoted(normalizeWinPath(srcOnnx)) << "\"; "
               << "DestDir: \"" << escapeIssQuoted(saDst) << "\"; "
               << "Components: standalone; Flags: ignoreversion skipifsourcedoesntexist\n";
        }
    }
    if (hasSamples) {
        os << "Source: \"" << escapeIssQuoted(normalizeWinPath(ic.samplePackPath)) << "\"; "
           << "DestDir: \"" << escapeIssQuoted("{commoncf64}\\Plugit\\Samples\\" + slug) << "\"; "
           << "Components: samples; Flags: ignoreversion\n";
    }

    if (hasStandalone) {
        os << "\n[Icons]\n"
           << "Name: \"{group}\\" << escapeIssQuoted(name) << "\"; "
           << "Filename: \"" << escapeIssQuoted(saDst + "\\" + name + ".exe") << "\"; "
           << "Components: standalone\n";
    }

    os << "\n[UninstallDelete]\n";
    if (hasVst3)
        os << "Type: filesandordirs; Name: \"" << escapeIssQuoted(vst3Dst + "\\" + name + ".vst3") << "\"\n";
    if (hasClap)
        os << "Type: files; Name: \"" << escapeIssQuoted(clapDst + "\\" + name + ".clap") << "\"\n";
    if (hasStandalone)
        os << "Type: files; Name: \"" << escapeIssQuoted(saDst + "\\" + name + ".exe") << "\"\n";
    return os.str();
}

bool InstallerCodegen::writeIssScript(
    const InstallerRenderInput& input,
    const std::filesystem::path& outIssPath,
    std::string* errOut)
{
    std::error_code ec;
    if (!outIssPath.parent_path().empty())
        std::filesystem::create_directories(outIssPath.parent_path(), ec);
    std::ofstream ofs(outIssPath, std::ios::binary | std::ios::trunc);
    if (!ofs.is_open()) {
        if (errOut) *errOut = "Cannot write Inno Setup script: " + outIssPath.string();
        return false;
    }
    ofs << renderIssScript(input);
    ofs.flush();
    if (!ofs.good()) {
        if (errOut) *errOut = "Failed flushing Inno Setup script: " + outIssPath.string();
        return false;
    }
    return true;
}

std::filesystem::path InstallerCodegen::detectIsccPath(const std::filesystem::path& overridePath)
{
    std::error_code ec;
    if (!overridePath.empty()) {
        return std::filesystem::is_regular_file(overridePath, ec) ? overridePath : std::filesystem::path{};
    }
    if (const auto fromPath = findExecutableOnPath("ISCC.exe"); !fromPath.empty())
        return fromPath;

    const char* pf86 = std::getenv("ProgramFiles(x86)");
    const char* pf64 = std::getenv("ProgramFiles");
    const char* localApp = std::getenv("LOCALAPPDATA");
    for (const char* base : {pf86, pf64}) {
        if (!base) continue;
        const auto cand = std::filesystem::path(base) / "Inno Setup 6" / "ISCC.exe";
        if (std::filesystem::is_regular_file(cand, ec))
            return cand;
    }
    if (localApp) {
        const auto cand = std::filesystem::path(localApp) / "Programs" / "Inno Setup 6" / "ISCC.exe";
        if (std::filesystem::is_regular_file(cand, ec))
            return cand;
    }
    return {};
}

std::filesystem::path InstallerCodegen::detectSignToolPath(const std::filesystem::path& overridePath)
{
    std::error_code ec;
    if (!overridePath.empty()) {
        return std::filesystem::is_regular_file(overridePath, ec) ? overridePath : std::filesystem::path{};
    }
    if (const auto fromPath = findExecutableOnPath("signtool.exe"); !fromPath.empty())
        return fromPath;

    const char* pf86 = std::getenv("ProgramFiles(x86)");
    if (pf86) {
        const auto kitsBin = std::filesystem::path(pf86) / "Windows Kits" / "10" / "bin";
        if (std::filesystem::is_directory(kitsBin, ec)) {
            std::filesystem::path best;
            for (const auto& entry : std::filesystem::directory_iterator(kitsBin, ec)) {
                if (!entry.is_directory()) continue;
                const auto cand = entry.path() / "x64" / "signtool.exe";
                if (std::filesystem::is_regular_file(cand, ec))
                    best = cand;
            }
            if (!best.empty())
                return best;
        }
    }
    return {};
}

std::string InstallerCodegen::buildSignCommand(
    const std::filesystem::path& signToolExe,
    const model::CodeSigningConfig& cfg,
    const std::filesystem::path& targetFile,
    std::string_view pfxPassword)
{
    const std::string tsUrl = cfg.timestampUrl.empty() ? "http://timestamp.digicert.com" : cfg.timestampUrl;
    std::ostringstream os;
    os << "\"" << signToolExe.string() << "\" sign /fd SHA256 "
       << "/tr \"" << tsUrl << "\" /td SHA256";
    if (!cfg.certThumbprint.empty()) {
        os << " /sha1 \"" << cfg.certThumbprint << "\"";
    } else if (!cfg.pfxPath.empty()) {
        os << " /f \"" << cfg.pfxPath << "\"";
        if (!pfxPassword.empty())
            os << " /p \"" << pfxPassword << "\"";
    }
    os << " \"" << targetFile.string() << "\"";
    return os.str();
}

std::string InstallerCodegen::redactSensitiveArgs(std::string_view text)
{
    std::string out;
    out.reserve(text.size());
    size_t i = 0;
    auto isFlagAt = [&](size_t pos, std::string_view flag) -> bool {
        if (pos + flag.size() > text.size())
            return false;
        for (size_t k = 0; k < flag.size(); ++k) {
            if (std::tolower(static_cast<unsigned char>(text[pos + k]))
                != std::tolower(static_cast<unsigned char>(flag[k])))
                return false;
        }
        const bool boundBefore = (pos == 0 || std::isspace(static_cast<unsigned char>(text[pos - 1])));
        const size_t after = pos + flag.size();
        const bool boundAfter = (after >= text.size() || std::isspace(static_cast<unsigned char>(text[after])) || text[after] == '=');
        return boundBefore && boundAfter;
    };

    while (i < text.size()) {
        size_t flagLen = 0;
        if (isFlagAt(i, "/p")) flagLen = 2;
        else if (isFlagAt(i, "-p")) flagLen = 2;
        else if (isFlagAt(i, "--sign-password")) flagLen = 15;
        else if (isFlagAt(i, "PLUGIT_SIGN_PFX_PASSWORD")) flagLen = 24;

        if (flagLen > 0) {
            out.append(text.substr(i, flagLen));
            i += flagLen;
            while (i < text.size() && (std::isspace(static_cast<unsigned char>(text[i])) || text[i] == '='))
                out.push_back(text[i++]);
            if (i < text.size() && text[i] == '"') {
                ++i;
                while (i < text.size() && text[i] != '"')
                    ++i;
                if (i < text.size() && text[i] == '"')
                    ++i;
                out += "\"[REDACTED]\"";
            } else {
                while (i < text.size() && !std::isspace(static_cast<unsigned char>(text[i])))
                    ++i;
                out += "[REDACTED]";
            }
            continue;
        }
        out.push_back(text[i++]);
    }
    return out;
}

ExternalToolRunResult InstallerCodegen::runIsccCompiler(
    const std::filesystem::path& issScriptPath,
    const std::filesystem::path& isccOverridePath,
    std::filesystem::path* detectedExeOut)
{
    ExternalToolRunResult res;
    std::error_code ec;
    if (!std::filesystem::is_regular_file(issScriptPath, ec)) {
        res.message = "Inno Setup script not found: " + issScriptPath.string();
        return res;
    }

    const auto iscc = detectIsccPath(isccOverridePath);
    if (detectedExeOut)
        *detectedExeOut = iscc;
    if (iscc.empty()) {
        res.toolMissing = true;
        res.message = "Inno Setup compiler (ISCC.exe) not found on PATH or standard install directories. "
                      "Install Inno Setup 6 or compile the generated script manually: " + issScriptPath.string();
        return res;
    }

#ifdef _WIN32
    int code = 1;
    std::string rawLog;
    const std::string cmd = "\"" + iscc.string() + "\" \"" + issScriptPath.string() + "\"";
    if (!runHiddenProcess(cmd, code, rawLog)) {
        res.message = "Failed to launch ISCC.exe.";
        return res;
    }
    res.redactedLog = redactSensitiveArgs(rawLog);
    res.success = (code == 0);
    res.message = res.success ? "Inno Setup compiled Setup.exe successfully."
                              : ("ISCC.exe exited with code " + std::to_string(code));
#else
    res.toolMissing = true;
    res.message = "ISCC.exe is Windows-only.";
#endif
    return res;
}

ExternalToolRunResult InstallerCodegen::runAuthenticodeSign(
    const model::CodeSigningConfig& cfg,
    const std::filesystem::path& targetFile,
    std::string_view pfxPassword,
    const std::filesystem::path& signToolOverridePath)
{
    ExternalToolRunResult res;
    if (!cfg.enabled) {
        res.message = "Code signing is disabled (default OFF).";
        return res;
    }
    if (cfg.certThumbprint.empty() && cfg.pfxPath.empty()) {
        res.message = "Code signing enabled without a certificate thumbprint or .pfx path.";
        return res;
    }
    std::error_code ec;
    if (!std::filesystem::exists(targetFile, ec)) {
        res.message = "Signing target does not exist: " + targetFile.string();
        return res;
    }
    const auto signTool = detectSignToolPath(signToolOverridePath);
    if (signTool.empty()) {
        res.toolMissing = true;
        res.message = "Windows SDK signtool.exe not found on PATH or Windows Kits\\10\\bin\\*\\x64.";
        return res;
    }

    const std::string cmd = buildSignCommand(signTool, cfg, targetFile, pfxPassword);
#ifdef _WIN32
    int code = 1;
    std::string rawLog;
    if (!runHiddenProcess(cmd, code, rawLog)) {
        res.redactedLog = redactSensitiveArgs(cmd);
        res.message = "Failed to launch signtool.exe.";
        return res;
    }
    res.redactedLog = redactSensitiveArgs(cmd + "\n" + rawLog);
    res.success = (code == 0);
    res.message = res.success ? ("Signed: " + targetFile.filename().string())
                              : ("signtool.exe exited with code " + std::to_string(code));
#else
    res.redactedLog = redactSensitiveArgs(cmd);
    res.toolMissing = true;
    res.message = "signtool.exe is Windows-only.";
#endif
    return res;
}

} // namespace plugit::exporter
