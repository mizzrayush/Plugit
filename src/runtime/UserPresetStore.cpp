#include "plugit/runtime/UserPresetStore.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include <juce_core/juce_core.h>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <array>
#include <cctype>
#include <fstream>
#include <sstream>

namespace plugit::runtime {
namespace {

std::string sanitizeSegment(std::string_view raw, std::string_view fallback)
{
    std::string out;
    out.reserve(raw.size());
    for (unsigned char c : raw) {
        if (std::isalnum(c) || c == ' ' || c == '-' || c == '_')
            out.push_back(static_cast<char>(c));
    }
    while (!out.empty() && (out.front() == ' ' || out.front() == '.'))
        out.erase(out.begin());
    while (!out.empty() && (out.back() == ' ' || out.back() == '.'))
        out.pop_back();
    if (out.empty())
        out = std::string(fallback);
    return out;
}

bool isWindowsReservedStem(std::string_view stem) noexcept
{
    static constexpr std::array<const char*, 22> kReserved = {
        "CON", "PRN", "AUX", "NUL",
        "COM1", "COM2", "COM3", "COM4", "COM5", "COM6", "COM7", "COM8", "COM9",
        "LPT1", "LPT2", "LPT3", "LPT4", "LPT5", "LPT6", "LPT7", "LPT8", "LPT9"
    };
    std::string up;
    up.reserve(stem.size());
    for (unsigned char c : stem)
        up.push_back(static_cast<char>(std::toupper(c)));
    for (const char* r : kReserved) {
        if (up == r)
            return true;
    }
    return false;
}

} // namespace

std::filesystem::path UserPresetStore::defaultPresetDirectory(std::string_view vendorName, std::string_view pluginName)
{
    const auto appData = juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory);
    const std::string v = sanitizeSegment(vendorName, "Plugit");
    const std::string p = sanitizeSegment(pluginName, "PlugitPlugin");
    return std::filesystem::path(appData.getFullPathName().toStdString()) / v / p / "Presets";
}

bool UserPresetStore::sanitizePresetFilename(std::string_view rawName, std::string& sanitizedOut, std::string* errOut)
{
    if (rawName.find("..") != std::string_view::npos
        || rawName.find('/') != std::string_view::npos
        || rawName.find('\\') != std::string_view::npos
        || rawName.find(':') != std::string_view::npos)
    {
        if (errOut) *errOut = "Preset name contains forbidden path characters.";
        return false;
    }

    std::string clean;
    clean.reserve(rawName.size());
    for (unsigned char c : rawName) {
        if (c < 32 || c == '<' || c == '>' || c == '"' || c == '|' || c == '?' || c == '*') {
            if (errOut) *errOut = "Preset name contains invalid filename characters.";
            return false;
        }
        clean.push_back(static_cast<char>(c));
    }
    while (!clean.empty() && (clean.front() == ' ' || clean.front() == '.'))
        clean.erase(clean.begin());
    while (!clean.empty() && (clean.back() == ' ' || clean.back() == '.'))
        clean.pop_back();

    if (clean.empty()) {
        if (errOut) *errOut = "Preset name cannot be empty.";
        return false;
    }
    if (isWindowsReservedStem(clean)) {
        if (errOut) *errOut = "Preset name is a reserved Windows device name.";
        return false;
    }
    if (clean.size() > 96)
        clean.resize(96);

    sanitizedOut = std::move(clean);
    return true;
}

UserPresetStore::UserPresetStore(std::filesystem::path presetDir)
    : presetDir_(std::move(presetDir))
{
}

void UserPresetStore::setPresetDirectory(std::filesystem::path presetDir)
{
    presetDir_ = std::move(presetDir);
}

bool UserPresetStore::isContainedPath(const std::filesystem::path& p) const
{
    if (presetDir_.empty())
        return false;
    std::error_code ec;
    const auto base = std::filesystem::weakly_canonical(presetDir_, ec);
    const auto target = std::filesystem::weakly_canonical(p, ec);
    if (ec)
        return false;
    auto itB = base.begin();
    auto itT = target.begin();
    for (; itB != base.end(); ++itB, ++itT) {
        if (itT == target.end() || *itB != *itT)
            return false;
    }
    return itT != target.end();
}

std::vector<UserPresetEntry> UserPresetStore::list() const
{
    std::vector<UserPresetEntry> out;
    std::error_code ec;
    if (presetDir_.empty() || !std::filesystem::exists(presetDir_, ec))
        return out;

    for (const auto& it : std::filesystem::directory_iterator(presetDir_, ec)) {
        if (!it.is_regular_file(ec) || it.path().extension() != ".plugpreset")
            continue;
        UserPresetEntry entry;
        if (load(it.path(), entry, nullptr))
            out.push_back(std::move(entry));
    }
    std::sort(out.begin(), out.end(), [](const UserPresetEntry& a, const UserPresetEntry& b) {
        if (a.category != b.category)
            return a.category < b.category;
        return a.name < b.name;
    });
    return out;
}

bool UserPresetStore::save(const UserPresetEntry& entry, std::filesystem::path* outPath, std::string* errOut) const
{
    std::string stem;
    if (!sanitizePresetFilename(entry.name, stem, errOut))
        return false;

    std::error_code ec;
    std::filesystem::create_directories(presetDir_, ec);
    if (ec) {
        if (errOut) *errOut = "Cannot create presets directory: " + ec.message();
        return false;
    }

    const auto dest = presetDir_ / (stem + ".plugpreset");
    if (!isContainedPath(dest)) {
        if (errOut) *errOut = "Resolved preset path escapes preset root.";
        return false;
    }

    nlohmann::json jParams = nlohmann::json::array();
    for (const auto& [k, v] : entry.params)
        jParams.push_back({{"id", k}, {"norm", v}});

    nlohmann::json jWidgets = nlohmann::json::array();
    for (const auto& w : entry.widgets) {
        jWidgets.push_back({
            {"widgetId", w.widgetId},
            {"targetParamName", w.targetParamName},
            {"value", w.value},
            {"textValue", w.textValue},
            {"hasTextValue", w.hasTextValue},
        });
    }

    const nlohmann::json root = {
        {"version", 1},
        {"name", entry.name},
        {"category", entry.category.empty() ? "User" : entry.category},
        {"author", entry.author.empty() ? "User" : entry.author},
        {"tags", entry.tags},
        {"favorite", entry.favorite},
        {"params", jParams},
        {"widgets", jWidgets},
    };

    std::ofstream ofs(dest, std::ios::binary | std::ios::trunc);
    if (!ofs) {
        if (errOut) *errOut = "Failed to open preset file for writing.";
        return false;
    }
    ofs << root.dump(2);
    if (!ofs.good()) {
        if (errOut) *errOut = "Failed to write preset file.";
        return false;
    }
    if (outPath)
        *outPath = dest;
    return true;
}

bool UserPresetStore::load(const std::filesystem::path& path, UserPresetEntry& outEntry, std::string* errOut) const
{
    if (!isContainedPath(path)) {
        if (errOut) *errOut = "Preset path escapes configured preset directory.";
        return false;
    }
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs) {
        if (errOut) *errOut = "Cannot read preset file.";
        return false;
    }
    try {
        std::ostringstream ss;
        ss << ifs.rdbuf();
        const auto j = nlohmann::json::parse(ss.str());
        if (!j.is_object()) {
            if (errOut) *errOut = "Invalid preset JSON root.";
            return false;
        }
        UserPresetEntry e;
        e.filePath = path;
        e.id = path.string();
        e.name = j.value("name", path.stem().string());
        e.category = j.value("category", "User");
        e.author = j.value("author", "User");
        e.tags = j.value("tags", "");
        e.favorite = j.value("favorite", false);
        if (j.contains("params") && j["params"].is_array()) {
            for (const auto& jp : j["params"]) {
                const auto pid = jp.value("id", "");
                if (!pid.empty())
                    e.params.emplace_back(pid, jp.value("norm", 0.0));
            }
        }
        if (j.contains("widgets") && j["widgets"].is_array()) {
            for (const auto& jw : j["widgets"]) {
                UserPresetEntry::WidgetVal wv;
                wv.widgetId = jw.value("widgetId", uint64_t{0});
                wv.targetParamName = jw.value("targetParamName", "");
                wv.value = jw.value("value", 0.0);
                wv.textValue = jw.value("textValue", "");
                wv.hasTextValue = jw.value("hasTextValue", false);
                e.widgets.push_back(std::move(wv));
            }
        }
        outEntry = std::move(e);
        return true;
    } catch (const std::exception& ex) {
        if (errOut) *errOut = ex.what();
        return false;
    }
}

bool UserPresetStore::rename(const std::filesystem::path& path, const std::string& newName,
                             std::filesystem::path* outNewPath, std::string* errOut) const
{
    UserPresetEntry entry;
    if (!load(path, entry, errOut))
        return false;
    entry.name = newName;
    std::filesystem::path nextPath;
    if (!save(entry, &nextPath, errOut))
        return false;
    if (nextPath != path) {
        std::error_code ec;
        std::filesystem::remove(path, ec);
    }
    if (outNewPath)
        *outNewPath = nextPath;
    return true;
}

bool UserPresetStore::remove(const std::filesystem::path& path, std::string* errOut) const
{
    if (!isContainedPath(path)) {
        if (errOut) *errOut = "Cannot delete path outside preset directory.";
        return false;
    }
    std::error_code ec;
    const bool ok = std::filesystem::remove(path, ec);
    if (!ok && errOut)
        *errOut = ec ? ec.message() : "Preset file not found.";
    return ok;
}

bool UserPresetStore::setFavorite(const std::filesystem::path& path, bool fav, std::string* errOut) const
{
    UserPresetEntry entry;
    if (!load(path, entry, errOut))
        return false;
    entry.favorite = fav;
    return save(entry, nullptr, errOut);
}

bool UserPresetStore::revealFolder() const
{
    if (presetDir_.empty())
        return false;
    const juce::File dir(juce::String(presetDir_.string()));
    dir.createDirectory();
    dir.revealToUser();
    return dir.isDirectory();
}

UserPresetEntry UserPresetStore::captureFromProcessor(
    PlugitAudioProcessor& processor,
    const std::string& name,
    const std::string& category,
    const std::string& tags)
{
    UserPresetEntry out;
    out.name = name.empty() ? "User Preset" : name;
    out.category = category.empty() ? "User" : category;
    out.tags = tags;

    const auto& rParams = processor.runtimeParamsList();
    for (const auto* p : rParams) {
        if (p == nullptr)
            continue;
        out.params.emplace_back(p->paramID.toStdString(), static_cast<double>(p->convertTo0to1(p->get())));
    }

    std::lock_guard<std::mutex> lock(processor.modelMutex());
    const auto& doc = processor.patchDocument();
    out.author = doc.meta().author.empty() ? "User" : doc.meta().author;
    for (const auto& w : doc.scene().widgets) {
        auto captureAxis = [&](const model::ParameterBindingModel& b) {
            if (b.targetNodeId == 0 || b.targetParamName.empty())
                return;
            if (const auto* nm = doc.findNodeRecursive(b.targetNodeId)) {
                if (const auto it = nm->params.find(b.targetParamName); it != nm->params.end()) {
                    UserPresetEntry::WidgetVal wv;
                    wv.widgetId = w.id;
                    wv.targetParamName = b.targetParamName;
                    wv.value = static_cast<double>(it->second);
                    out.widgets.push_back(std::move(wv));
                }
            }
        };
        captureAxis(w.binding);
        if (w.kind == model::SceneWidgetKind::XYPad || w.kind == model::SceneWidgetKind::ShaderOrb
            || w.kind == model::SceneWidgetKind::RangeSlider) {
            captureAxis(w.bindingY);
        }
        if (w.kind == model::SceneWidgetKind::TextInput) {
            UserPresetEntry::WidgetVal wv;
            wv.widgetId = w.id;
            wv.textValue = w.label;
            wv.hasTextValue = true;
            out.widgets.push_back(std::move(wv));
        }
    }
    return out;
}

bool UserPresetStore::applyToProcessor(PlugitAudioProcessor& processor, const UserPresetEntry& entry, std::string* errOut)
{
    const auto& rParams = processor.runtimeParamsList();
    for (const auto& [pid, normVal] : entry.params) {
        const float norm = static_cast<float>(std::clamp(normVal, 0.0, 1.0));
        for (auto* p : rParams) {
            if (p != nullptr && p->paramID.toStdString() == pid) {
                p->beginChangeGesture();
                p->setValueNotifyingHost(norm);
                p->endChangeGesture();
                break;
            }
        }
    }

    {
        std::lock_guard<std::mutex> lock(processor.modelMutex());
        auto& doc = processor.patchDocument();
        doc.scene().activeDevicePresetName = entry.name;
        doc.scene().activeDevicePresetCategory = entry.category;

        for (const auto& wv : entry.widgets) {
            auto* w = doc.scene().findWidget(wv.widgetId);
            if (!w)
                continue;
            if (wv.hasTextValue)
                w->label = wv.textValue;
            if (!wv.targetParamName.empty()) {
                uint64_t nid = 0;
                if (w->binding.targetNodeId != 0 && w->binding.targetParamName == wv.targetParamName)
                    nid = w->binding.targetNodeId;
                else if (w->bindingY.targetNodeId != 0 && w->bindingY.targetParamName == wv.targetParamName)
                    nid = w->bindingY.targetNodeId;
                if (nid != 0)
                    doc.setNodeParam(nid, wv.targetParamName, static_cast<float>(wv.value), false);
            }
        }
    }
    processor.triggerParamResync();
    if (errOut)
        errOut->clear();
    return true;
}

} // namespace plugit::runtime
