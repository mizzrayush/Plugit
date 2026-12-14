#pragma once
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace plugit::runtime {

class PlugitAudioProcessor;

struct UserPresetEntry {
    std::string id; // Canonical file stem or full file path
    std::filesystem::path filePath;
    std::string name;
    std::string category{"User"};
    std::string author{"User"};
    std::string tags;
    bool favorite = false;
    std::vector<std::pair<std::string, double>> params;
    struct WidgetVal {
        uint64_t widgetId = 0;
        std::string targetParamName;
        double value = 0.0;
        std::string textValue;
        bool hasTextValue = false;
    };
    std::vector<WidgetVal> widgets;
};

/**
 * @brief Per-vendor `.plugpreset` storage & CRUD for Studio Perform and Exported plugins (7.145, 7.146).
 * Default root: `%APPDATA%/<Vendor>/<Plugin>/Presets`.
 */
class UserPresetStore final {
public:
    static std::filesystem::path defaultPresetDirectory(std::string_view vendorName, std::string_view pluginName);
    static bool sanitizePresetFilename(std::string_view rawName, std::string& sanitizedOut, std::string* errOut = nullptr);

    explicit UserPresetStore(std::filesystem::path presetDir);

    void setPresetDirectory(std::filesystem::path presetDir);
    [[nodiscard]] const std::filesystem::path& presetDirectory() const noexcept { return presetDir_; }

    [[nodiscard]] std::vector<UserPresetEntry> list() const;
    bool save(const UserPresetEntry& entry, std::filesystem::path* outPath = nullptr, std::string* errOut = nullptr) const;
    bool load(const std::filesystem::path& path, UserPresetEntry& outEntry, std::string* errOut = nullptr) const;
    bool rename(const std::filesystem::path& path, const std::string& newName, std::filesystem::path* outNewPath = nullptr, std::string* errOut = nullptr) const;
    bool remove(const std::filesystem::path& path, std::string* errOut = nullptr) const;
    bool setFavorite(const std::filesystem::path& path, bool fav, std::string* errOut = nullptr) const;
    bool revealFolder() const;

    static UserPresetEntry captureFromProcessor(PlugitAudioProcessor& processor,
                                                const std::string& name,
                                                const std::string& category = "User",
                                                const std::string& tags = "");
    static bool applyToProcessor(PlugitAudioProcessor& processor,
                                 const UserPresetEntry& entry,
                                 std::string* errOut = nullptr);

private:
    bool isContainedPath(const std::filesystem::path& p) const;

    std::filesystem::path presetDir_;
};

} // namespace plugit::runtime
