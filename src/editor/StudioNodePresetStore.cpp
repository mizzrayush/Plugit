#include "plugit/editor/StudioPreferences.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <fstream>

namespace plugit::editor {

namespace {

juce::String safeSlug(const std::string& s)
{
    juce::String out = juce::String(s).replaceCharacters("./\\:*?\"<>| ", "___________");
    return out.isEmpty() ? "preset" : out;
}

void writePresetDiskFile(const juce::File& file, const std::string& typeId, const UserNodePreset& p)
{
    file.getParentDirectory().createDirectory();
    nlohmann::json pm = nlohmann::json::object();
    for (const auto& [k, v] : p.params)
        pm[k] = v;
    nlohmann::json root = {
        {"schemaVersion", 1},
        {"typeId", typeId},
        {"name", p.name},
        {"isFavorite", p.isFavorite},
        {"isDefaultForNode", p.isDefaultForNode},
        {"params", pm}
    };
    try {
        std::ofstream os(file.getFullPathName().toStdString());
        os << root.dump(2);
    } catch (...) {}
}

} // namespace

juce::File StudioPreferences::nodePresetFile(const std::string& typeId, const std::string& presetName) const
{
    return resolvedNodePresetsDir()
        .getChildFile(safeSlug(typeId))
        .getChildFile(safeSlug(presetName) + ".plugpreset");
}

void StudioPreferences::rescanDiskNodePresets()
{
    const auto rootDir = resolvedNodePresetsDir();
    if (!rootDir.isDirectory()) return;

    for (const auto& f : rootDir.findChildFiles(juce::File::findFiles, true, "*.plugpreset")) {
        try {
            std::ifstream is(f.getFullPathName().toStdString());
            nlohmann::json j;
            is >> j;
            if (!j.is_object()) continue;
            const std::string typeId = j.value("typeId", std::string{});
            const std::string name = j.value("name", f.getFileNameWithoutExtension().toStdString());
            if (typeId.empty() || name.empty()) continue;

            UserNodePreset p;
            p.name = name;
            p.isFavorite = j.value("isFavorite", false);
            p.isDefaultForNode = j.value("isDefaultForNode", false);
            if (j.contains("params") && j["params"].is_object()) {
                for (const auto& [pk, pv] : j["params"].items())
                    p.params[pk] = pv.get<float>();
            }

            auto& vec = nodePresets[typeId];
            bool updated = false;
            for (auto& existing : vec) {
                if (existing.name == p.name) {
                    existing = p;
                    updated = true;
                    break;
                }
            }
            if (!updated)
                vec.push_back(std::move(p));
        } catch (...) {}
    }
}

void StudioPreferences::saveNodePreset(
    const std::string& typeId, const std::string& presetName,
    std::unordered_map<std::string, float> params, bool setAsDefault)
{
    auto& vec = nodePresets[typeId];
    if (setAsDefault) {
        for (auto& existing : vec) {
            if (existing.isDefaultForNode) {
                existing.isDefaultForNode = false;
                writePresetDiskFile(nodePresetFile(typeId, existing.name), typeId, existing);
            }
        }
    }

    for (auto& existing : vec) {
        if (existing.name == presetName) {
            existing.params = std::move(params);
            if (setAsDefault) existing.isDefaultForNode = true;
            writePresetDiskFile(nodePresetFile(typeId, presetName), typeId, existing);
            save();
            return;
        }
    }

    UserNodePreset created{presetName, std::move(params), false, setAsDefault};
    writePresetDiskFile(nodePresetFile(typeId, presetName), typeId, created);
    vec.push_back(std::move(created));
    save();
}

std::vector<UserNodePreset> StudioPreferences::presetsForNode(const std::string& typeId) const
{
    if (const auto it = nodePresets.find(typeId); it != nodePresets.end())
        return it->second;
    return {};
}

std::optional<UserNodePreset> StudioPreferences::defaultPresetForNode(const std::string& typeId) const
{
    const auto it = nodePresets.find(typeId);
    if (it == nodePresets.end()) return std::nullopt;
    for (const auto& p : it->second) {
        if (p.isDefaultForNode)
            return p;
    }
    return std::nullopt;
}

bool StudioPreferences::renameNodePreset(const std::string& typeId, const std::string& oldName, const std::string& newName)
{
    if (newName.empty() || oldName == newName) return false;
    const auto it = nodePresets.find(typeId);
    if (it == nodePresets.end()) return false;
    for (auto& p : it->second) {
        if (p.name == oldName) {
            const auto oldFile = nodePresetFile(typeId, oldName);
            p.name = newName;
            writePresetDiskFile(nodePresetFile(typeId, newName), typeId, p);
            if (oldFile.existsAsFile() && oldFile != nodePresetFile(typeId, newName))
                oldFile.deleteFile();
            save();
            return true;
        }
    }
    return false;
}

bool StudioPreferences::deleteNodePreset(const std::string& typeId, const std::string& presetName)
{
    const auto it = nodePresets.find(typeId);
    if (it == nodePresets.end()) return false;
    auto& vec = it->second;
    const size_t before = vec.size();
    vec.erase(std::remove_if(vec.begin(), vec.end(), [&](const UserNodePreset& p) { return p.name == presetName; }), vec.end());
    if (vec.size() != before) {
        const auto f = nodePresetFile(typeId, presetName);
        if (f.existsAsFile()) f.deleteFile();
        save();
        return true;
    }
    return false;
}

bool StudioPreferences::toggleNodePresetFavorite(const std::string& typeId, const std::string& presetName)
{
    const auto it = nodePresets.find(typeId);
    if (it == nodePresets.end()) return false;
    for (auto& p : it->second) {
        if (p.name == presetName) {
            p.isFavorite = !p.isFavorite;
            writePresetDiskFile(nodePresetFile(typeId, presetName), typeId, p);
            save();
            return true;
        }
    }
    return false;
}

bool StudioPreferences::setNodePresetAsDefault(const std::string& typeId, const std::string& presetName)
{
    const auto it = nodePresets.find(typeId);
    if (it == nodePresets.end()) return false;
    bool found = false;
    for (auto& p : it->second) {
        const bool nowDef = (p.name == presetName);
        if (p.isDefaultForNode != nowDef) {
            p.isDefaultForNode = nowDef;
            writePresetDiskFile(nodePresetFile(typeId, p.name), typeId, p);
        }
        if (nowDef) found = true;
    }
    if (found) save();
    return found;
}

} // namespace plugit::editor
