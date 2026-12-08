#pragma once
#include "plugit/model/PatchDocument.h"
#include "plugit/model/SceneModel.h"
#include <filesystem>
#include <nlohmann/json.hpp>
#include <string>
#include <vector>

namespace plugit::model {

struct LookPackEntry {
    std::string id;
    std::string name;
    std::string category;
    std::string description;
    bool isFactory = true;
    std::filesystem::path filePath;
    nlohmann::json lookJson;
};

class LookLibraryStore {
public:
    [[nodiscard]] static std::vector<LookPackEntry> builtinFactoryLooks();
    [[nodiscard]] static std::vector<LookPackEntry> collectAllLooks(const std::filesystem::path& userLooksDir);
    static bool saveUserLook(const std::filesystem::path& userLooksDir,
                             const std::string& name,
                             const std::string& category,
                             const std::string& description,
                             const PatchDocument& doc,
                             std::filesystem::path* savedPathOut = nullptr);
    static bool applyLookEntryToDocument(PatchDocument& doc, const LookPackEntry& entry, bool recordUndo = true);
    [[nodiscard]] static nlohmann::json makeFactoryLookJson(const std::string& id);
};

} // namespace plugit::model
