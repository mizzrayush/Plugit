#include "plugit/model/PatchVersioning.h"
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace plugit::model {

namespace {

std::string sanitizeSlug(const std::string& raw)
{
    std::string s;
    s.reserve(raw.size());
    for (char c : raw) {
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_')
            s.push_back(c);
        else if (c == ' ')
            s.push_back('_');
    }
    return s.empty() ? "Untitled_Patch" : s;
}

int runGitCommand(const std::filesystem::path& folder, const std::vector<std::string>& gitArgs)
{
#ifdef _WIN32
    std::string cmd = "git -C \"" + folder.string() + "\"";
    for (const auto& a : gitArgs) {
        cmd += " \"";
        for (char c : a) {
            if (c == '"') cmd += "\\\"";
            else cmd.push_back(c);
        }
        cmd += "\"";
    }
    STARTUPINFOA si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    std::vector<char> mutableCmd(cmd.begin(), cmd.end());
    mutableCmd.push_back('\0');
    if (!CreateProcessA(nullptr, mutableCmd.data(), nullptr, nullptr, FALSE,
                        CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi))
    {
        return -1;
    }
    const DWORD waitRc = WaitForSingleObject(pi.hProcess, 8000);
    DWORD exitCode = 1;
    if (waitRc == WAIT_TIMEOUT) {
        TerminateProcess(pi.hProcess, 1);
        exitCode = 1;
    } else {
        GetExitCodeProcess(pi.hProcess, &exitCode);
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return static_cast<int>(exitCode);
#else
    std::vector<std::string> storage = {"git", "-C", folder.string()};
    storage.insert(storage.end(), gitArgs.begin(), gitArgs.end());
    std::vector<char*> argv;
    argv.reserve(storage.size() + 1);
    for (auto& s : storage) argv.push_back(s.data());
    argv.push_back(nullptr);
    const pid_t pid = fork();
    if (pid < 0) return -1;
    if (pid == 0) {
        execvp("git", argv.data());
        _exit(127);
    }
    int status = 0;
    if (waitpid(pid, &status, 0) < 0) return -1;
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
#endif
}

} // namespace

std::filesystem::path PatchVersioning::versionsRootForProject(
    const std::filesystem::path& libraryRoot, const std::string& projectSlug)
{
    return libraryRoot / "Versions" / sanitizeSlug(projectSlug);
}

bool PatchVersioning::saveVersionSnapshot(
    const std::filesystem::path& libraryRoot,
    const PatchDocument& doc,
    const std::string& bookmarkName,
    bool readableProjectFiles)
{
    std::error_code ec;
    const auto dir = versionsRootForProject(libraryRoot, doc.name());
    std::filesystem::create_directories(dir, ec);
    if (ec)
        return false;

    const auto nowSec = std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    const bool isNamed = !bookmarkName.empty();
    const std::string prefix = isNamed ? ("named_" + sanitizeSlug(bookmarkName) + "_") : "auto_";
    auto targetFile = dir / (prefix + std::to_string(nowSec) + ".plugit");
    for (int seq = 1; std::filesystem::exists(targetFile, ec) && seq < 1000; ++seq) {
        targetFile = dir / (prefix + std::to_string(nowSec) + "_" + std::to_string(seq) + ".plugit");
    }

    std::ofstream ofs(targetFile, std::ios::binary | std::ios::trunc);
    if (!ofs)
        return false;
    ofs << doc.toJson().dump(readableProjectFiles ? 2 : -1);
    ofs.close();

    // Enforce max 50 auto-saves + < 256 MB total folder retention (never prune named bookmarks unless over 256MB)
    std::vector<std::filesystem::directory_entry> autos;
    size_t totalBytes = 0;
    for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
        if (!entry.is_regular_file())
            continue;
        totalBytes += entry.file_size(ec);
        if (entry.path().filename().string().rfind("auto_", 0) == 0)
            autos.push_back(entry);
    }
    std::sort(autos.begin(), autos.end(), [](const auto& a, const auto& b) {
        return a.path().filename().string() < b.path().filename().string();
    });
    while (autos.size() > kMaxAutoSaves || (totalBytes > kMaxVersionFolderBytes && !autos.empty())) {
        totalBytes -= autos.front().file_size(ec);
        std::filesystem::remove(autos.front().path(), ec);
        autos.erase(autos.begin());
    }
    return true;
}

std::vector<PatchVersionEntry> PatchVersioning::listVersions(
    const std::filesystem::path& libraryRoot, const std::string& projectSlug)
{
    std::vector<PatchVersionEntry> out;
    std::error_code ec;
    const auto dir = versionsRootForProject(libraryRoot, projectSlug);
    if (!std::filesystem::exists(dir, ec))
        return out;

    for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
        if (!entry.is_regular_file() || entry.path().extension() != ".plugit")
            continue;
        const std::string fn = entry.path().filename().string();
        PatchVersionEntry ve;
        ve.filename = fn;
        ve.fullPath = entry.path().string();
        ve.fileBytes = static_cast<size_t>(entry.file_size(ec));
        ve.isNamedBookmark = (fn.rfind("named_", 0) == 0);
        if (ve.isNamedBookmark) {
            const size_t lastUs = fn.rfind('_');
            if (lastUs > 6)
                ve.label = fn.substr(6, lastUs - 6);
        }
        const auto mtime = entry.last_write_time(ec);
        ve.timestampSec = static_cast<int64_t>(mtime.time_since_epoch().count());
        out.push_back(std::move(ve));
    }
    std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) {
        return a.filename > b.filename;
    });
    return out;
}

bool PatchVersioning::restoreVersion(
    const std::filesystem::path& versionFilePath,
    const std::filesystem::path& libraryRoot,
    PatchDocument& doc,
    const nodes::NodeRegistry& registry)
{
    saveVersionSnapshot(libraryRoot, doc, "", true); // Safety snapshot before restore!
    return doc.loadFromFile(versionFilePath.string(), registry);
}

bool PatchVersioning::connectProjectFolderToGit(
    const std::filesystem::path& projectFolder,
    const std::string& projectName,
    std::string* logOut)
{
    std::error_code ec;
    const auto norm = projectFolder.lexically_normal();
    const auto fn = norm.filename().string();
    auto isDisallowedRoot = [&]() {
        if (projectFolder.empty() || norm == norm.root_path() || fn.empty())
            return true;
        if (fn == "Desktop" || fn == "Documents" || fn == "Downloads" || fn == "Users" || fn == "OneDrive") {
            const auto par = norm.parent_path();
            if (par.parent_path().filename() == "Users"
                || par.filename() == "OneDrive"
                || par == norm.root_path())
                return true;
        }
        if (const char* od = std::getenv("OneDrive")) {
            const auto odNorm = std::filesystem::path(od).lexically_normal();
            if (norm == odNorm
                || norm == (odNorm / "Desktop").lexically_normal()
                || norm == (odNorm / "Documents").lexically_normal())
                return true;
        }
        if (const char* up = std::getenv("USERPROFILE")) {
            const auto homeNorm = std::filesystem::path(up).lexically_normal();
            if (norm == homeNorm || norm == (homeNorm / "Desktop").lexically_normal()
                || norm == (homeNorm / "Documents").lexically_normal()
                || norm == (homeNorm / "Downloads").lexically_normal()
                || norm == (homeNorm / "OneDrive").lexically_normal()
                || norm == (homeNorm / "OneDrive" / "Desktop").lexically_normal()
                || norm == (homeNorm / "OneDrive" / "Documents").lexically_normal())
                return true;
        }
        return false;
    };
    if (isDisallowedRoot()) {
        if (logOut) *logOut = "Refused git init on unsafe root/home/Desktop folder; select a dedicated project folder.";
        return false;
    }

    std::filesystem::create_directories(norm, ec);
    if (ec) {
        if (logOut) *logOut = "Failed to access project folder.";
        return false;
    }

    const auto gitIgnore = norm / ".gitignore";
    if (!std::filesystem::exists(gitIgnore, ec)) {
        std::ofstream gi(gitIgnore);
        gi << "# Plugit automatic VCS ignore\n"
              "*.png\n"
              "*.jpg\n"
              "ShaderCache/\n";
    }

    const int initRc = runGitCommand(norm, {"init"});
    const int addRc = runGitCommand(norm, {"add", "."});
    const std::string msg = sanitizeSlug(projectName) + ": added to Git";
    const int commitRc = runGitCommand(norm, {"commit", "-m", msg});
    if (logOut)
        *logOut = (initRc == 0) ? "Git repository connected cleanly." : "Git executable unavailable.";
    (void)addRc;
    (void)commitRc;
    return initRc == 0;
}

bool PatchVersioning::isGitRepo(const std::filesystem::path& folder)
{
    std::error_code ec;
    auto cur = folder;
    for (int depth = 0; depth < 6 && !cur.empty(); ++depth) {
        if (std::filesystem::exists(cur / ".git", ec))
            return true;
        const auto parent = cur.parent_path();
        if (parent == cur) break;
        cur = parent;
    }
    return false;
}

bool PatchVersioning::commitGitSnapshot(const std::filesystem::path& folder, const std::string& message)
{
    if (!isGitRepo(folder))
        return false;
    const std::string quotedDir = "\"" + folder.string() + "\"";
    std::string cleanMsg = message;
    for (char& ch : cleanMsg) {
        if (ch == '"' || ch == '\n' || ch == '\r') ch = ' ';
    }
    if (cleanMsg.empty()) cleanMsg = "Save Plugit patch";
    const int addRc = runGitCommand(folder, {"add", "."});
    const int commitRc = runGitCommand(folder, {"commit", "-m", cleanMsg});
    return addRc == 0 && commitRc == 0;
}

} // namespace plugit::model
