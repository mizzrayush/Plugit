#pragma once
#include "plugit/model/PatchDocument.h"
#include <filesystem>
#include <string>
#include <vector>

namespace plugit::model {

struct PatchVersionEntry {
    std::string filename;
    std::string fullPath;
    std::string label; // Empty for auto-save, custom name for bookmarked versions
    bool isNamedBookmark = false;
    int64_t timestampSec = 0;
    size_t fileBytes = 0;
};

class PatchVersioning {
public:
    static constexpr size_t kMaxAutoSaves = 50;
    static constexpr size_t kMaxVersionFolderBytes = 256ull * 1024ull * 1024ull; // 256 MB cap

    [[nodiscard]] static std::filesystem::path versionsRootForProject(
        const std::filesystem::path& libraryRoot, const std::string& projectSlug);

    static bool saveVersionSnapshot(
        const std::filesystem::path& libraryRoot,
        const PatchDocument& doc,
        const std::string& bookmarkName = "",
        bool readableProjectFiles = true);

    [[nodiscard]] static std::vector<PatchVersionEntry> listVersions(
        const std::filesystem::path& libraryRoot, const std::string& projectSlug);

    static bool restoreVersion(
        const std::filesystem::path& versionFilePath,
        const std::filesystem::path& libraryRoot,
        PatchDocument& doc,
        const nodes::NodeRegistry& registry);

    // One-click Git init + .gitignore + initial commit (mirrors MNodes File -> Versions -> Connect to Git)
    static bool connectProjectFolderToGit(
        const std::filesystem::path& projectFolder,
        const std::string& projectName,
        std::string* logOut = nullptr);

    [[nodiscard]] static bool isGitRepo(const std::filesystem::path& folder);
    static bool commitGitSnapshot(const std::filesystem::path& folder, const std::string& message);
};

} // namespace plugit::model
