#include "plugit/model/ModulePackager.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>
#include <sstream>

namespace plugit::model {

namespace {

std::string sanitizeSegmentMorph(std::string_view raw)
{
    std::string out;
    out.reserve(raw.size());
    for (unsigned char c : raw) {
        if (std::isalnum(c) || c == '-' || c == '_' || c == ' ')
            out.push_back(static_cast<char>(c));
        else if (c == '.' || c == '/')
            out.push_back('_');
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    if (out.empty()) out = "Default";
    return out;
}

bool isContainerEquivalent(std::string_view a, std::string_view b) noexcept
{
    auto isMod = [](std::string_view s) {
        return s == "mod.module" || s == "mod.poly_module" || s == "mod.parallel_module" || s == "mod.subgraph";
    };
    return a == b || (isMod(a) && isMod(b));
}

bool isDiscreteParamKey(const core::NodeProcessor* proc, std::string_view key, float val) noexcept
{
    if (proc) {
        for (const auto& pd : proc->getParameters()) {
            if (pd.id && key == pd.id)
                return pd.step >= 0.99f || pd.step == 1.0f;
        }
    }
    return key.find("mode") != std::string_view::npos
        || key.find("enable") != std::string_view::npos
        || key.find("Enable") != std::string_view::npos
        || key.find("type") != std::string_view::npos
        || key.find("voices") != std::string_view::npos
        || key.find("Priority") != std::string_view::npos
        || (val == 0.0f && key.find("bypass") != std::string_view::npos);
}

bool matchChildKey(size_t idx, const NodeModel& cn, std::string_view key) noexcept
{
    const size_t colon = key.find(':');
    if (colon == std::string_view::npos)
        return cn.typeId == key || cn.label == key;
    const auto idxPart = key.substr(0, colon);
    const auto typePart = key.substr(colon + 1);
    const std::string idxStr = std::to_string(idx);
    return (idxPart == idxStr && cn.typeId == typePart);
}

void scanAssetPathsInJson(const nlohmann::json& j, std::vector<std::filesystem::path>& out)
{
    if (j.is_object()) {
        for (const auto& [k, v] : j.items()) {
            if (v.is_string() && (k.find("Path") != std::string::npos || k.find("path") != std::string::npos
                || k.find("file") != std::string::npos || k == "image" || k == "wavetable")) {
                const std::string s = v.get<std::string>();
                if (!s.empty() && s.size() < 512)
                    out.emplace_back(s);
            } else if (v.is_object() || v.is_array()) {
                scanAssetPathsInJson(v, out);
            }
        }
    } else if (j.is_array()) {
        for (const auto& el : j) scanAssetPathsInJson(el, out);
    }
}

void collectNodeAssetsRecursive(const NodeModel& n, std::vector<std::filesystem::path>& paths)
{
    scanAssetPathsInJson(n.state, paths);
    if (n.processor) {
        const auto src = n.processor->getProgramSource();
        if (!src.empty()) {
            // Retain only inline path fields via state; subgraph scanned below
        }
    }
    if (n.subgraph) {
        for (const auto& cn : n.subgraph->nodes())
            collectNodeAssetsRecursive(cn, paths);
        for (const auto& w : n.subgraph->scene().widgets) {
            if (!w.imagePath.empty())
                paths.emplace_back(w.imagePath);
        }
        if (!n.subgraph->scene().backgroundImagePath.empty())
            paths.emplace_back(n.subgraph->scene().backgroundImagePath);
    }
}

} // namespace

bool ModulePackager::applyModulePreset(
    PatchDocument& ownerDoc,
    uint64_t targetNodeId,
    const ModulePresetArchive& preset,
    bool respectLocks,
    std::string* errOut)
{
    auto* targetNode = ownerDoc.findNodeRecursive(targetNodeId);
    if (!targetNode) {
        if (errOut) *errOut = "Target node not found.";
        return false;
    }
    if (!isContainerEquivalent(targetNode->typeId, preset.targetTypeId)) {
        if (errOut) {
            *errOut = "Preset targets '" + preset.targetTypeId + "' which is incompatible with '" + targetNode->typeId + "'.";
        }
        return false;
    }

    for (const auto& [k, v] : preset.params) {
        if (respectLocks && targetNode->isParamLocked(k))
            continue;
        ownerDoc.setNodeParam(targetNodeId, k, v, false);
    }

    if (preset.voices > 0 && (targetNode->typeId == "mod.poly_module" || targetNode->typeId == "mod.parallel_module")) {
        if (!respectLocks || !targetNode->isParamLocked("voices"))
            ownerDoc.setNodeParam(targetNodeId, "voices", static_cast<float>(preset.voices), false);
    }
    if (preset.notePriority >= 0 && targetNode->typeId == "mod.poly_module") {
        if (!respectLocks || !targetNode->isParamLocked("monoPriority"))
            ownerDoc.setNodeParam(targetNodeId, "monoPriority", static_cast<float>(preset.notePriority), false);
    }

    if (preset.customState.is_object() && !preset.customState.empty())
        targetNode->state = preset.customState;

    if (targetNode->subgraph && !preset.childParams.empty()) {
        auto& cNodes = targetNode->subgraph->nodes();
        for (const auto& [ck, pm] : preset.childParams) {
            bool matched = false;
            for (size_t i = 0; i < cNodes.size(); ++i) {
                if (matchChildKey(i, cNodes[i], ck)) {
                    for (const auto& [pk, pv] : pm) {
                        if (respectLocks && cNodes[i].isParamLocked(pk))
                            continue;
                        targetNode->subgraph->setNodeParam(cNodes[i].id, pk, pv, false);
                    }
                    matched = true;
                    break;
                }
            }
            if (!matched) {
                const size_t colon = ck.find(':');
                const std::string_view typeView = (colon != std::string_view::npos) ? std::string_view(ck).substr(colon + 1) : std::string_view(ck);
                for (const auto& cn : cNodes) {
                    if (cn.typeId == typeView) {
                        for (const auto& [pk, pv] : pm) {
                            if (!respectLocks || !cn.isParamLocked(pk))
                                targetNode->subgraph->setNodeParam(cn.id, pk, pv, false);
                        }
                        break;
                    }
                }
            }
        }
    }
    return true;
}

bool ModulePackager::morphModulePresets(
    PatchDocument& ownerDoc,
    uint64_t targetNodeId,
    const ModulePresetArchive& presetA,
    const ModulePresetArchive& presetB,
    float morphT,
    bool respectLocks)
{
    auto* targetNode = ownerDoc.findNodeRecursive(targetNodeId);
    if (!targetNode) return false;
    if (!isContainerEquivalent(targetNode->typeId, presetA.targetTypeId)
        || !isContainerEquivalent(targetNode->typeId, presetB.targetTypeId))
        return false;

    const float t = std::clamp(morphT, 0.0f, 1.0f);

    // Top-level parameter morph
    for (const auto& [k, va] : presetA.params) {
        if (respectLocks && targetNode->isParamLocked(k))
            continue;
        const auto itB = presetB.params.find(k);
        const float vb = (itB != presetB.params.end()) ? itB->second : va;
        const bool disc = isDiscreteParamKey(targetNode->processor.get(), k, va);
        const float v = disc ? (t >= 0.5f ? vb : va) : (va + (vb - va) * t);
        ownerDoc.setNodeParam(targetNodeId, k, v, false);
    }
    for (const auto& [k, vb] : presetB.params) {
        if (presetA.params.contains(k) || (respectLocks && targetNode->isParamLocked(k)))
            continue;
        ownerDoc.setNodeParam(targetNodeId, k, vb, false);
    }

    if (targetNode->subgraph) {
        auto& cNodes = targetNode->subgraph->nodes();
        for (size_t i = 0; i < cNodes.size(); ++i) {
            const auto& cn = cNodes[i];
            const std::string exactKey = std::to_string(i) + ":" + cn.typeId;
            const auto itA = presetA.childParams.find(exactKey);
            const auto itB = presetB.childParams.find(exactKey);
            if (itA == presetA.childParams.end() && itB == presetB.childParams.end())
                continue;
            const auto& mapA = (itA != presetA.childParams.end()) ? itA->second : itB->second;
            const auto& mapB = (itB != presetB.childParams.end()) ? itB->second : itA->second;
            for (const auto& [pk, va] : mapA) {
                if (respectLocks && cn.isParamLocked(pk))
                    continue;
                const auto pItB = mapB.find(pk);
                const float vb = (pItB != mapB.end()) ? pItB->second : va;
                const bool disc = isDiscreteParamKey(cn.processor.get(), pk, va);
                const float v = disc ? (t >= 0.5f ? vb : va) : (va + (vb - va) * t);
                targetNode->subgraph->setNodeParam(cn.id, pk, v, false);
            }
        }
    }
    return true;
}

bool ModulePackager::collectModuleAssets(
    const NodeModel& node,
    const std::filesystem::path& destFilesDir,
    std::vector<std::filesystem::path>& copiedFiles,
    std::string* errOut)
{
    copiedFiles.clear();
    std::vector<std::filesystem::path> refs;
    collectNodeAssetsRecursive(node, refs);
    if (refs.empty())
        return true;

    std::error_code ec;
    std::filesystem::create_directories(destFilesDir, ec);
    if (ec) {
        if (errOut) *errOut = ec.message();
        return false;
    }

    for (const auto& src : refs) {
        if (!std::filesystem::exists(src, ec) || !std::filesystem::is_regular_file(src, ec))
            continue;
        auto dst = destFilesDir / src.filename();
        int disamb = 1;
        while (std::filesystem::exists(dst, ec)) {
            dst = destFilesDir / (src.stem().string() + "_" + std::to_string(disamb++) + src.extension().string());
        }
        std::filesystem::copy_file(src, dst, std::filesystem::copy_options::overwrite_existing, ec);
        if (!ec)
            copiedFiles.push_back(dst);
    }
    return true;
}

DevicePresetArchive ModulePackager::captureDevicePresetFromScene(
    const PatchDocument& doc,
    const std::string& deviceId,
    const std::string& presetName,
    const std::string& category,
    const std::string& author)
{
    DevicePresetArchive arc;
    arc.formatVersion = 1;
    arc.deviceId = deviceId.empty() ? (doc.scene().deviceId.empty() ? doc.name() : doc.scene().deviceId) : deviceId;
    arc.presetName = presetName.empty() ? "Device Preset" : presetName;
    arc.category = category.empty() ? "Default" : category;
    arc.author = author.empty() ? "Plugit User" : author;
    for (const auto& w : doc.scene().widgets) {
        if (w.binding.targetNodeId != 0 && !w.binding.targetParamName.empty()) {
            if (const auto* nm = doc.findNodeRecursive(w.binding.targetNodeId)) {
                if (nm->isParamLocked(w.binding.targetParamName))
                    continue;
                if (const auto it = nm->params.find(w.binding.targetParamName); it != nm->params.end())
                    arc.controlValues[w.id] = it->second;
            }
        }
    }
    arc.panelWires = doc.scene().panelWires;
    return arc;
}

bool ModulePackager::applyDevicePresetToScene(
    PatchDocument& doc,
    const DevicePresetArchive& preset,
    bool recordUndo,
    std::string* errOut)
{
    const std::string activeDev = doc.scene().deviceId.empty() ? doc.name() : doc.scene().deviceId;
    if (!preset.deviceId.empty() && !activeDev.empty() && preset.deviceId != activeDev) {
        if (errOut) {
            *errOut = "Device preset belongs to '" + preset.deviceId + "' (cannot drop onto '" + activeDev + "').";
        }
        return false;
    }
    if (recordUndo)
        doc.commitHistoryCheckpoint("Load Device Preset: " + preset.presetName);

    for (const auto& [wid, val] : preset.controlValues) {
        if (const auto* w = doc.scene().findWidget(wid)) {
            if (const auto* nm = doc.findNodeRecursive(w->binding.targetNodeId); nm && nm->isParamLocked(w->binding.targetParamName))
                continue;
            doc.setNodeParam(w->binding.targetNodeId, w->binding.targetParamName, val, false);
        }
    }
    if (!preset.panelWires.empty())
        doc.scene().panelWires = preset.panelWires;
    doc.scene().activeDevicePresetName = preset.presetName;
    doc.scene().activeDevicePresetCategory = preset.category;
    doc.syncPanelJackConnectedStates();
    return true;
}

bool ModulePackager::saveDevicePreset(
    const DevicePresetArchive& preset,
    const std::filesystem::path& filePath,
    std::string* errOut)
{
    nlohmann::json cv = nlohmann::json::object();
    for (const auto& [wid, val] : preset.controlValues)
        cv[std::to_string(wid)] = val;
    nlohmann::json pw = nlohmann::json::array();
    for (const auto& w : preset.panelWires)
        pw.push_back({{"id", w.id}, {"srcWidgetId", w.srcWidgetId}, {"dstWidgetId", w.dstWidgetId}, {"signalType", w.signalType}});
    const std::string canon = preset.deviceId + "|" + preset.presetName + "|" + cv.dump() + "|" + pw.dump();
    const uint64_t hash = computePayloadHash(canon);

    nlohmann::json root{
        {"kind", "plugdevpreset"},
        {"formatVersion", 1},
        {"deviceId", preset.deviceId},
        {"presetName", preset.presetName},
        {"category", preset.category},
        {"author", preset.author},
        {"isFavorite", preset.isFavorite},
        {"isFactory", preset.isFactory},
        {"controlValues", std::move(cv)},
        {"panelWires", std::move(pw)},
        {"integrityHash", hash}
    };
    std::error_code ec;
    if (filePath.has_parent_path())
        std::filesystem::create_directories(filePath.parent_path(), ec);
    std::ofstream ofs(filePath, std::ios::binary | std::ios::trunc);
    if (!ofs) {
        if (errOut) *errOut = "Cannot write .plugdevpreset file";
        return false;
    }
    ofs << root.dump(2);
    return static_cast<bool>(ofs);
}

bool ModulePackager::loadDevicePreset(
    const std::filesystem::path& filePath,
    DevicePresetArchive& outPreset,
    std::string* errOut)
{
    std::ifstream ifs(filePath, std::ios::binary);
    if (!ifs) {
        if (errOut) *errOut = "Cannot open .plugdevpreset file";
        return false;
    }
    try {
        std::ostringstream ss;
        ss << ifs.rdbuf();
        const auto root = nlohmann::json::parse(ss.str());
        if (!root.is_object() || root.value("kind", "") != "plugdevpreset") {
            if (errOut) *errOut = "Invalid .plugdevpreset archive";
            return false;
        }
        outPreset.deviceId = root.value("deviceId", "");
        outPreset.presetName = root.value("presetName", "");
        outPreset.category = root.value("category", "Default");
        outPreset.author = root.value("author", "Plugit User");
        outPreset.isFavorite = root.value("isFavorite", false);
        outPreset.isFactory = root.value("isFactory", false);
        outPreset.integrityHash = root.value("integrityHash", uint64_t{0});
        outPreset.controlValues.clear();
        const auto cv = root.contains("controlValues") ? root["controlValues"] : nlohmann::json::object();
        for (const auto& [k, v] : cv.items()) {
            if (v.is_number()) outPreset.controlValues[std::stoull(k)] = v.get<float>();
        }
        outPreset.panelWires.clear();
        const auto pw = root.contains("panelWires") ? root["panelWires"] : nlohmann::json::array();
        for (const auto& jw : pw)
            outPreset.panelWires.push_back({jw.value("id", uint64_t{0}), jw.value("srcWidgetId", uint64_t{0}), jw.value("dstWidgetId", uint64_t{0}), jw.value("signalType", uint8_t{1})});

        const uint64_t actual = computePayloadHash(outPreset.deviceId + "|" + outPreset.presetName + "|" + cv.dump() + "|" + pw.dump());
        if (outPreset.integrityHash != 0 && outPreset.integrityHash != actual) {
            if (errOut) *errOut = "Device preset checksum mismatch (.plugdevpreset corrupted)";
            return false;
        }
        return !outPreset.presetName.empty();
    } catch (const std::exception& ex) {
        if (errOut) *errOut = std::string("Malformed .plugdevpreset JSON: ") + ex.what();
        return false;
    }
}

std::filesystem::path ModulePackager::resolveDevicePresetPath(
    const std::filesystem::path& libraryRoot,
    const std::string& deviceId,
    const std::string& category,
    const std::string& presetName)
{
    return libraryRoot / "Library" / "DevicePresets" / sanitizeSegmentMorph(deviceId)
        / sanitizeSegmentMorph(category) / (sanitizeSegmentMorph(presetName) + ".plugdevpreset");
}

std::vector<std::filesystem::path> ModulePackager::scanDevicePresets(
    const std::filesystem::path& libraryRoot,
    const std::string& deviceId)
{
    std::vector<std::filesystem::path> out;
    const auto base = libraryRoot / "Library" / "DevicePresets" / sanitizeSegmentMorph(deviceId);
    std::error_code ec;
    if (!std::filesystem::is_directory(base, ec))
        return out;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(base, ec)) {
        if (entry.is_regular_file() && entry.path().extension() == ".plugdevpreset")
            out.push_back(entry.path());
    }
    std::sort(out.begin(), out.end());
    return out;
}

} // namespace plugit::model
