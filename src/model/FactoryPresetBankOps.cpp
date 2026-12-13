#include "plugit/model/FactoryPresetCapture.h"
#include "plugit/model/ExposedParameterBindings.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <fstream>
#include <sstream>
#include <unordered_set>

// Phase 7 Section B (tasks 7.28 / 7.29): stale-value detection and bulk
// import. Message thread only; no audio-thread work.

namespace plugit::model {

namespace {

std::string readTextFile(const std::filesystem::path& p)
{
    std::ifstream ifs(p, std::ios::binary);
    if (!ifs)
        return {};
    std::ostringstream oss;
    oss << ifs.rdbuf();
    return oss.str();
}

bool hasSupportedExtension(const std::filesystem::path& p)
{
    const auto ext = p.extension().string();
    return ext == kFactoryPresetBankExtension || ext == ".plugmprst" || ext == ".plugpreset";
}

// One file -> zero or more presets. `.plugfactorybank` files carry a whole
// bank; the per-preset extensions carry one object, either with the
// `plugit.factorypreset` schema marker or as a bare `{ id, name, ... }`.
bool readPresetsFromFile(const std::filesystem::path& path, std::vector<FactoryPresetSpec>& out,
                         std::string& error)
{
    const std::string text = readTextFile(path);
    if (text.empty()) {
        error = "empty or unreadable file";
        return false;
    }

    nlohmann::json root;
    try {
        root = nlohmann::json::parse(text);
    } catch (const std::exception& e) {
        error = std::string("malformed JSON: ") + e.what();
        return false;
    }
    if (!root.is_object()) {
        error = "root is not a JSON object";
        return false;
    }

    if (root.contains("schema") && root["schema"].is_string()
        && root["schema"].get<std::string>() == kFactoryPresetBankSchema) {
        FactoryPresetBank nested;
        std::string parseErr;
        if (!FactoryPresetBankCodec::parse(text, nested, &parseErr)) {
            error = parseErr;
            return false;
        }
        for (const auto& p : nested.presets())
            out.push_back(p);
        return true;
    }

    if (root.contains("schema") && root["schema"].is_string()
        && root["schema"].get<std::string>() != "plugit.factorypreset") {
        error = "unsupported schema '" + root["schema"].get<std::string>() + "'";
        return false;
    }

    FactoryPresetSpec spec;
    try {
        if (root.contains("preset") && root["preset"].is_object())
            root = root["preset"];
        spec.id = root.value("id", std::string{});
        spec.name = root.value("name", std::string{});
        spec.category = root.value("category", std::string{"Init"});
        spec.author = root.value("author", std::string{"Plugit Factory"});
        spec.includeInExport = root.value("includeInExport", true);
        if (root.contains("params") && root["params"].is_array()) {
            for (const auto& jp : root["params"]) {
                if (!jp.is_object() || !jp.contains("exposedId") || !jp.contains("normalizedValue"))
                    continue;
                spec.params.push_back({jp["exposedId"].get<std::string>(),
                                       jp["normalizedValue"].get<double>()});
            }
        }
        if (root.contains("widgets") && root["widgets"].is_array()) {
            for (const auto& jw : root["widgets"]) {
                if (!jw.is_object() || !jw.contains("widgetId"))
                    continue;
                FactoryPresetWidgetValue wv;
                wv.widgetId = jw["widgetId"].get<uint64_t>();
                wv.targetParamName = jw.value("targetParamName", std::string{});
                wv.value = jw.value("value", 0.0);
                if (jw.contains("textValue") && jw["textValue"].is_string()) {
                    wv.hasTextValue = true;
                    wv.textValue = jw["textValue"].get<std::string>();
                }
                spec.widgets.push_back(std::move(wv));
            }
        }
    } catch (const std::exception& e) {
        error = std::string("wrong field type: ") + e.what();
        return false;
    }

    if (spec.id.empty() || spec.name.empty()) {
        error = "file has no preset id or name";
        return false;
    }
    out.push_back(std::move(spec));
    return true;
}

} // namespace

FactoryPresetStaleReport findStaleFactoryPresetValues(const FactoryPresetBank& bank, const PatchDocument& doc)
{
    FactoryPresetStaleReport report;

    std::unordered_set<std::string> exposedIds;
    for (const auto& b : collectExposedParameterBindings(doc).parameters)
        exposedIds.insert(b.exposedParamId);

    std::unordered_set<uint64_t> widgetIds;
    for (const auto& w : doc.scene().widgets)
        widgetIds.insert(w.id);

    std::unordered_set<std::string> seenPresets;
    for (const auto& preset : bank.presets()) {
        bool presetStale = false;
        for (const auto& pv : preset.params) {
            if (!exposedIds.contains(pv.exposedId)) {
                ++report.staleParamValues;
                report.staleExposedIds.push_back(pv.exposedId);
                presetStale = true;
            }
        }
        for (const auto& wv : preset.widgets) {
            if (!widgetIds.contains(wv.widgetId)) {
                ++report.staleWidgetValues;
                report.staleWidgetIds.push_back(wv.widgetId);
                presetStale = true;
            }
        }
        if (presetStale && seenPresets.insert(preset.id).second)
            report.presetIds.push_back(preset.id);
    }
    return report;
}

size_t dropStaleFactoryPresetValues(FactoryPresetBank& bank, const PatchDocument& doc)
{
    std::unordered_set<std::string> exposedIds;
    for (const auto& b : collectExposedParameterBindings(doc).parameters)
        exposedIds.insert(b.exposedParamId);

    std::unordered_set<uint64_t> widgetIds;
    for (const auto& w : doc.scene().widgets)
        widgetIds.insert(w.id);

    size_t dropped = 0;
    for (auto& preset : bank.presets()) {
        const size_t before = preset.params.size() + preset.widgets.size();
        preset.params.erase(std::remove_if(preset.params.begin(), preset.params.end(),
                                           [&](const FactoryPresetParamValue& v) {
                                               return !exposedIds.contains(v.exposedId);
                                           }),
                            preset.params.end());
        preset.widgets.erase(std::remove_if(preset.widgets.begin(), preset.widgets.end(),
                                            [&](const FactoryPresetWidgetValue& v) {
                                                return !widgetIds.contains(v.widgetId);
                                            }),
                             preset.widgets.end());
        dropped += before - (preset.params.size() + preset.widgets.size());
    }
    return dropped;
}

FactoryPresetImportReport importFactoryPresetsFromFolder(
    const std::filesystem::path& folder, FactoryPresetBank& outBank, bool dedupeByName)
{
    FactoryPresetImportReport report;

    std::vector<std::filesystem::path> files;
    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator(folder, ec)) {
        if (entry.is_regular_file() && hasSupportedExtension(entry.path()))
            files.push_back(entry.path());
    }
    if (ec) {
        report.skipped = 1;
        report.lines.push_back("Cannot read folder '" + folder.string() + "': " + ec.message());
        return report;
    }
    std::sort(files.begin(), files.end()); // folder order, deterministic

    for (const auto& file : files) {
        ++report.filesRead;
        std::vector<FactoryPresetSpec> presets;
        std::string error;
        if (!readPresetsFromFile(file, presets, error)) {
            ++report.skipped;
            report.lines.push_back("Skipped '" + file.filename().string() + "': " + error + ".");
            continue;
        }
        for (auto& preset : presets) {
            if (dedupeByName && outBank.indexOfName(preset.name) >= 0) {
                ++report.skipped;
                report.lines.push_back("Skipped '" + file.filename().string() + "': preset name '"
                                       + preset.name + "' already exists.");
                continue;
            }
            // Two files may share an id; make the import safe instead of
            // failing the whole folder.
            if (outBank.findById(preset.id) != nullptr) {
                const std::string base = preset.id;
                int suffix = 2;
                while (outBank.findById(preset.id + "_" + std::to_string(suffix)) != nullptr)
                    ++suffix;
                preset.id = base + "_" + std::to_string(suffix);
            }
            std::string addErr;
            if (!outBank.addPreset(std::move(preset), &addErr)) {
                ++report.skipped;
                report.lines.push_back("Skipped '" + file.filename().string() + "': " + addErr);
                continue;
            }
            ++report.imported;
        }
    }
    return report;
}

} // namespace plugit::model
