#include "plugit/model/ModulePackager.h"
#include <algorithm>
#include <fstream>
#include <sstream>

namespace plugit::model {

namespace {

std::string readTextFile(const std::filesystem::path& p, std::string* errOut)
{
    std::ifstream ifs(p, std::ios::binary);
    if (!ifs) {
        if (errOut) *errOut = "Cannot open file for reading: " + p.string();
        return {};
    }
    std::ostringstream oss;
    oss << ifs.rdbuf();
    return oss.str();
}

bool writeTextFile(const std::filesystem::path& p, const std::string& content, std::string* errOut)
{
    std::error_code ec;
    if (p.has_parent_path())
        std::filesystem::create_directories(p.parent_path(), ec);
    std::ofstream ofs(p, std::ios::binary | std::ios::trunc);
    if (!ofs) {
        if (errOut) *errOut = "Cannot open file for writing: " + p.string();
        return false;
    }
    ofs.write(content.data(), static_cast<std::streamsize>(content.size()));
    if (!ofs.good()) {
        if (errOut) *errOut = "Failed writing file: " + p.string();
        return false;
    }
    return true;
}

nlohmann::json metaToJson(const ModuleArchiveMetadata& m)
{
    nlohmann::json j{
        {"id", m.id},
        {"name", m.name},
        {"author", m.author},
        {"version", m.version},
        {"category", m.category},
        {"description", m.description},
        {"tags", m.tags},
        {"integrityHash", m.integrityHash}
    };
    if (m.itemKind != ModuleItemKind::Module)
        j["itemKind"] = static_cast<int>(m.itemKind);
    if (m.accentColorArgb != 0xff22d3eeu)
        j["accentColorArgb"] = m.accentColorArgb;
    if (m.widthHp != 12)
        j["widthHp"] = m.widthHp;
    if (!m.packId.empty())
        j["packId"] = m.packId;
    if (m.previewGlyph != "MOD" && !m.previewGlyph.empty())
        j["previewGlyph"] = m.previewGlyph;
    return j;
}

void metaFromJson(const nlohmann::json& j, ModuleArchiveMetadata& m)
{
    m.id = j.value("id", "");
    m.name = j.value("name", "");
    m.author = j.value("author", "Plugit User");
    m.version = j.value("version", "1.0.0");
    m.category = j.value("category", "Custom");
    m.description = j.value("description", "");
    m.integrityHash = j.value("integrityHash", uint64_t{0});
    m.itemKind = static_cast<ModuleItemKind>(std::clamp(j.value("itemKind", 0), 0, 2));
    m.accentColorArgb = j.value("accentColorArgb", uint32_t{0xff22d3eeu});
    m.widthHp = std::clamp(j.value("widthHp", 12), 2, 64);
    m.packId = j.value("packId", "");
    m.previewGlyph = j.value("previewGlyph", "MOD");
    m.tags.clear();
    if (j.contains("tags") && j["tags"].is_array()) {
        for (const auto& t : j["tags"]) {
            if (t.is_string()) m.tags.push_back(t.get<std::string>());
        }
    }
}

nlohmann::json serializeSubgraphNode(const NodeModel& n)
{
    nlohmann::json j{
        {"typeId", n.typeId},
        {"label", n.label},
        {"bypassed", n.bypassed},
        {"customAccentColor", n.customAccentColor},
        {"params", n.params},
        {"state", n.state},
        {"lockedParams", n.lockedParams},
        {"explicitVisiblePins", n.explicitVisiblePins}
    };
    if (n.processor) {
        const auto prog = n.processor->getProgramSource();
        if (!prog.empty()) j["programSource"] = std::string(prog);
    }
    if (n.subgraph) {
        nlohmann::json subJ = n.subgraph->toJson();
        if (subJ.contains("graph")) j["subgraph"] = std::move(subJ["graph"]);
        if (subJ.contains("scene")) j["subgraphScene"] = std::move(subJ["scene"]);
    }
    return j;
}

std::string canonicalModuleEnvelope(const ModuleArchiveMetadata& meta, const nlohmann::json& payload)
{
    auto m = meta;
    m.integrityHash = 0;
    return nlohmann::json{{"meta", metaToJson(m)}, {"payload", payload}}.dump();
}

} // namespace

uint64_t ModulePackager::computePayloadHash(const std::string& canonicalText) noexcept
{
    uint64_t h = 14695981039346656037ULL;
    for (unsigned char c : canonicalText) {
        h ^= static_cast<uint64_t>(c);
        h *= 1099511628211ULL;
    }
    return (h == 0) ? 1ULL : h;
}

PackagedModuleEntry ModulePackager::captureNodeAsModule(
    const NodeModel& node,
    const PatchDocument& ownerDoc,
    ModuleArchiveMetadata meta)
{
    (void)ownerDoc;
    PackagedModuleEntry entry;
    if (meta.id.empty()) meta.id = node.typeId + ".custom";
    if (meta.name.empty()) meta.name = node.label.empty() ? node.typeId : node.label;
    entry.nodePayloadJson = serializeSubgraphNode(node);
    meta.integrityHash = computePayloadHash(canonicalModuleEnvelope(meta, entry.nodePayloadJson));
    entry.meta = std::move(meta);
    return entry;
}

bool ModulePackager::saveSingleModule(
    const PackagedModuleEntry& entry,
    const std::filesystem::path& filePath,
    std::string* errOut)
{
    auto copy = entry;
    const std::string canon = canonicalModuleEnvelope(copy.meta, copy.nodePayloadJson);
    copy.meta.integrityHash = computePayloadHash(canon);
    nlohmann::json root{
        {"kind", "plugmod"},
        {"formatVersion", 1},
        {"meta", metaToJson(copy.meta)},
        {"payload", copy.nodePayloadJson}
    };
    return writeTextFile(filePath, root.dump(2), errOut);
}

bool ModulePackager::loadSingleModule(
    const std::filesystem::path& filePath,
    PackagedModuleEntry& outEntry,
    std::string* errOut)
{
    const std::string raw = readTextFile(filePath, errOut);
    if (raw.empty()) return false;
    try {
        const auto root = nlohmann::json::parse(raw);
        if (!root.is_object() || root.value("kind", "") != "plugmod" || !root.contains("payload") || !root["payload"].is_object()) {
            if (errOut) *errOut = "Invalid .plugmod archive header or missing payload";
            return false;
        }
        if (root.contains("meta") && root["meta"].is_object())
            metaFromJson(root["meta"], outEntry.meta);
        outEntry.nodePayloadJson = root["payload"];
        const uint64_t actualHash = computePayloadHash(canonicalModuleEnvelope(outEntry.meta, outEntry.nodePayloadJson));
        if (outEntry.meta.integrityHash != 0 && outEntry.meta.integrityHash != actualHash) {
            if (errOut) *errOut = "Module archive integrity checksum mismatch (.plugmod corrupted)";
            return false;
        }
        return true;
    } catch (const std::exception& ex) {
        if (errOut) *errOut = std::string("Malformed .plugmod JSON: ") + ex.what();
        return false;
    }
}

bool ModulePackager::saveModulePack(
    const ModulePackBundle& pack,
    const std::filesystem::path& filePath,
    std::string* errOut)
{
    nlohmann::json mods = nlohmann::json::array();
    std::string accStr;
    for (const auto& m : pack.modules) {
        auto copy = m;
        const std::string canon = canonicalModuleEnvelope(copy.meta, copy.nodePayloadJson);
        copy.meta.integrityHash = computePayloadHash(canon);
        accStr += canon;
        mods.push_back(nlohmann::json{{"meta", metaToJson(copy.meta)}, {"payload", copy.nodePayloadJson}});
    }
    auto packMeta = pack.packMeta;
    packMeta.integrityHash = computePayloadHash(accStr);
    nlohmann::json root{
        {"kind", "plugmodpack"},
        {"formatVersion", pack.formatVersion},
        {"meta", metaToJson(packMeta)},
        {"modules", std::move(mods)}
    };
    if (!pack.coverPngBase64.empty())
        root["coverPngBase64"] = pack.coverPngBase64;
    return writeTextFile(filePath, root.dump(2), errOut);
}

bool ModulePackager::loadModulePack(
    const std::filesystem::path& filePath,
    ModulePackBundle& outPack,
    std::string* errOut)
{
    const std::string raw = readTextFile(filePath, errOut);
    if (raw.empty()) return false;
    try {
        const auto root = nlohmann::json::parse(raw);
        if (!root.is_object() || root.value("kind", "") != "plugmodpack"
            || !root.contains("modules") || !root["modules"].is_array()) {
            if (errOut) *errOut = "Invalid .plugmodpack archive header or missing modules array";
            return false;
        }
        outPack.formatVersion = root.value("formatVersion", uint32_t{1});
        if (root.contains("meta") && root["meta"].is_object())
            metaFromJson(root["meta"], outPack.packMeta);
        outPack.coverPngBase64 = root.value("coverPngBase64", std::string{});
        outPack.modules.clear();
        std::string accStr;
        for (const auto& jm : root["modules"]) {
            if (!jm.is_object() || !jm.contains("payload") || !jm["payload"].is_object()) continue;
            PackagedModuleEntry e;
            if (jm.contains("meta") && jm["meta"].is_object()) metaFromJson(jm["meta"], e.meta);
            e.nodePayloadJson = jm["payload"];
            const std::string canon = canonicalModuleEnvelope(e.meta, e.nodePayloadJson);
            if (e.meta.integrityHash != 0 && e.meta.integrityHash != computePayloadHash(canon)) {
                if (errOut) *errOut = "Module pack entry checksum mismatch";
                return false;
            }
            accStr += canon;
            outPack.modules.push_back(std::move(e));
        }
        if (outPack.packMeta.integrityHash != 0 && outPack.packMeta.integrityHash != computePayloadHash(accStr)) {
            if (errOut) *errOut = "Module pack bundle integrity checksum mismatch";
            return false;
        }
        return true;
    } catch (const std::exception& ex) {
        if (errOut) *errOut = std::string("Malformed .plugmodpack JSON: ") + ex.what();
        return false;
    }
}

bool ModulePackager::saveModulePreset(
    const NodeModel& node,
    const std::string& presetName,
    const std::filesystem::path& filePath,
    std::string* errOut)
{
    return saveModulePresetExtended(node, presetName, "Plugit User", filePath, errOut);
}

bool ModulePackager::saveModulePresetExtended(
    const NodeModel& node,
    const std::string& presetName,
    const std::string& author,
    const std::filesystem::path& filePath,
    std::string* errOut)
{
    nlohmann::json paramsJ = node.params;
    nlohmann::json childParamsJ = nlohmann::json::object();
    if (node.subgraph) {
        const auto& cNodes = node.subgraph->nodes();
        for (size_t i = 0; i < cNodes.size(); ++i) {
            const auto& cn = cNodes[i];
            if (cn.params.empty()) continue;
            const std::string key = std::to_string(i) + ":" + cn.typeId;
            childParamsJ[key] = cn.params;
        }
    }
    const int voices = (node.params.count("voices") ? static_cast<int>(node.params.at("voices")) : 0);
    const int notePrio = (node.params.count("monoPriority") ? static_cast<int>(node.params.at("monoPriority")) : -1);

    std::string canonInput = node.typeId + "|" + paramsJ.dump() + "|" + node.state.dump();
    if (!childParamsJ.empty())
        canonInput += "|" + childParamsJ.dump();
    const uint64_t h = computePayloadHash(canonInput);
    nlohmann::json root{
        {"kind", "plugmprst"},
        {"formatVersion", childParamsJ.empty() ? 1 : 2},
        {"targetTypeId", node.typeId},
        {"presetName", presetName},
        {"author", author.empty() ? "Plugit User" : author},
        {"params", std::move(paramsJ)},
        {"customState", node.state},
        {"integrityHash", h}
    };
    if (!childParamsJ.empty())
        root["childParams"] = std::move(childParamsJ);
    if (voices > 0)
        root["voices"] = voices;
    if (notePrio >= 0)
        root["notePriority"] = notePrio;
    return writeTextFile(filePath, root.dump(2), errOut);
}

bool ModulePackager::loadModulePreset(
    const std::filesystem::path& filePath,
    ModulePresetArchive& outPreset,
    std::string* errOut)
{
    const std::string raw = readTextFile(filePath, errOut);
    if (raw.empty()) return false;
    try {
        const auto root = nlohmann::json::parse(raw);
        if (!root.is_object() || root.value("kind", "") != "plugmprst") {
            if (errOut) *errOut = "Invalid .plugmprst preset archive";
            return false;
        }
        outPreset.formatVersion = root.value("formatVersion", uint32_t{1});
        outPreset.targetTypeId = root.value("targetTypeId", "");
        outPreset.presetName = root.value("presetName", "");
        outPreset.author = root.value("author", "Plugit User");
        outPreset.integrityHash = root.value("integrityHash", uint64_t{0});
        outPreset.voices = root.value("voices", 0);
        outPreset.notePriority = root.value("notePriority", -1);
        outPreset.params.clear();
        nlohmann::json pJson = nlohmann::json::object();
        if (root.contains("params") && root["params"].is_object()) {
            pJson = root["params"];
            for (const auto& [k, v] : pJson.items()) {
                if (v.is_number()) outPreset.params[k] = v.get<float>();
            }
        }
        outPreset.customState = root.contains("customState") ? root["customState"] : nlohmann::json::object();
        outPreset.childParams.clear();
        nlohmann::json cpJson = nlohmann::json::object();
        if (root.contains("childParams") && root["childParams"].is_object()) {
            cpJson = root["childParams"];
            for (const auto& [ck, cv] : cpJson.items()) {
                if (!cv.is_object()) continue;
                std::unordered_map<std::string, float> pm;
                for (const auto& [pk, pv] : cv.items()) {
                    if (pv.is_number()) pm[pk] = pv.get<float>();
                }
                outPreset.childParams[ck] = std::move(pm);
            }
        }
        std::string canonInput = outPreset.targetTypeId + "|" + pJson.dump() + "|" + outPreset.customState.dump();
        if (!cpJson.empty())
            canonInput += "|" + cpJson.dump();
        const uint64_t actual = computePayloadHash(canonInput);
        if (outPreset.integrityHash != 0 && outPreset.integrityHash != actual) {
            if (errOut) *errOut = "Module preset checksum mismatch (.plugmprst corrupted)";
            return false;
        }
        return !outPreset.targetTypeId.empty();
    } catch (const std::exception& ex) {
        if (errOut) *errOut = std::string("Malformed .plugmprst JSON: ") + ex.what();
        return false;
    }
}

uint64_t ModulePackager::instantiatePackagedModule(
    PatchDocument& doc,
    const nodes::NodeRegistry& registry,
    const PackagedModuleEntry& entry,
    float x,
    float y,
    bool recordUndo)
{
    const auto& j = entry.nodePayloadJson;
    const std::string typeId = j.value("typeId", "");
    if (typeId.empty() || !registry.contains(typeId))
        return 0;

    const uint64_t nid = doc.addNode(registry, typeId, x, y, recordUndo);
    if (nid == 0)
        return 0;

    if (auto* nm = doc.findNode(nid)) {
        if (!entry.meta.name.empty())
            nm->label = entry.meta.name;
        else if (j.contains("label") && j["label"].is_string())
            nm->label = j["label"].get<std::string>();
        nm->bypassed = j.value("bypassed", false);
        nm->customAccentColor = j.value("customAccentColor", uint32_t{0});
        if (j.contains("state") && j["state"].is_object()) nm->state = j["state"];
        if (j.contains("subgraph") && j["subgraph"].is_object() && nm->subgraph) {
            nlohmann::json subWrapper{{"schemaVersion", 1}, {"graph", j["subgraph"]}};
            if (j.contains("subgraphScene") && j["subgraphScene"].is_object())
                subWrapper["scene"] = j["subgraphScene"];
            nm->subgraph->fromJson(subWrapper, registry);
            PatchDocument::syncMacroGroupPorts(*nm);
        }
        if (j.contains("programSource") && j["programSource"].is_string() && nm->processor)
            nm->processor->setProgramSource(j["programSource"].get<std::string>());
        if (j.contains("params") && j["params"].is_object()) {
            for (const auto& [pk, pv] : j["params"].items()) {
                if (pv.is_number()) doc.setNodeParam(nid, pk, pv.get<float>(), false);
            }
        }
    }
    return nid;
}

} // namespace plugit::model
