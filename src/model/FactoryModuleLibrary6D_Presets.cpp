#include "plugit/model/FactoryModuleLibrary6B.h"
#include "plugit/model/PackCoverArtGenerator.h"
#include "plugit/model/PatchDocument.h"
#include <algorithm>
#include <array>

namespace plugit::model {

namespace {

ModulePresetArchive makeVariantPreset(
    const NodeModel& modNode,
    const std::string& presetName,
    float scaleBias,
    float highShift)
{
    ModulePresetArchive arc;
    arc.formatVersion = 2;
    arc.targetTypeId = modNode.typeId;
    arc.presetName = presetName;
    arc.author = "Plugit Factory";
    arc.params = modNode.params;
    if (modNode.processor && (std::abs(scaleBias) > 1e-4f || std::abs(highShift) > 1e-4f)) {
        const auto topPds = modNode.processor->getParameters();
        for (size_t pi = 0; pi < topPds.size(); ++pi) {
            const auto& pd = topPds[pi];
            if (!pd.id || pd.id[0] == '\0' || pd.step >= 0.99f) continue;
            const std::string pidStr(pd.id);
            float base = pd.defaultValue;
            if (const auto it = arc.params.find(pidStr); it != arc.params.end())
                base = it->second;
            const float span = pd.maxValue - pd.minValue;
            const float delta = (pi % 2 == 0) ? scaleBias : highShift;
            float next = base + span * delta;
            if (next > pd.maxValue || next < pd.minValue)
                next = base - span * delta;
            arc.params[pidStr] = std::clamp(next, pd.minValue, pd.maxValue);
        }
    }
    arc.customState = modNode.state;
    if (modNode.params.count("voices"))
        arc.voices = static_cast<int>(modNode.params.at("voices"));

    if (modNode.subgraph) {
        const auto& cNodes = modNode.subgraph->nodes();
        for (size_t i = 0; i < cNodes.size(); ++i) {
            const auto& cn = cNodes[i];
            if (!cn.processor) continue;
            const auto pds = cn.processor->getParameters();
            if (pds.empty()) continue;
            std::unordered_map<std::string, float> childMap;
            for (size_t pi = 0; pi < pds.size(); ++pi) {
                const auto& pd = pds[pi];
                if (!pd.id || pd.id[0] == '\0') continue;
                const std::string pidStr(pd.id);
                float base = pd.defaultValue;
                if (const auto it = cn.params.find(pidStr); it != cn.params.end())
                    base = it->second;
                if (pd.step >= 0.99f) {
                    childMap[pidStr] = base;
                    continue;
                }
                const float span = pd.maxValue - pd.minValue;
                const float delta = (pi % 2 == 0) ? scaleBias : highShift;
                childMap[pidStr] = std::clamp(base + span * delta, pd.minValue, pd.maxValue);
            }
            arc.childParams[std::to_string(i) + ":" + cn.typeId] = std::move(childMap);
        }
    }
    return arc;
}

} // namespace

std::vector<ModulePresetArchive> buildFactoryPresetsImpl(
    const FactoryModuleSpec& spec,
    const nodes::NodeRegistry& registry)
{
    std::vector<ModulePresetArchive> out;
    const auto entry = FactoryModuleLibrary6B::buildModuleEntry(spec.id, registry);
    PatchDocument tmpDoc;
    const uint64_t nid = ModulePackager::instantiatePackagedModule(tmpDoc, registry, entry, 100.0f, 100.0f, false);
    const auto* modNode = tmpDoc.findNode(nid);
    if (!modNode) return out;

    out.push_back(makeVariantPreset(*modNode, "Init Factory", 0.00f, 0.00f));
    out.push_back(makeVariantPreset(*modNode, "Warm Analog", -0.18f, 0.14f));
    out.push_back(makeVariantPreset(*modNode, "Wide Cosmic", 0.22f, -0.12f));
    out.push_back(makeVariantPreset(*modNode, "Aggressive Lead", 0.14f, 0.24f));
    return out;
}

ModulePackBundle FactoryModuleLibrary6B::buildFactoryPack(
    std::string_view packId,
    const nodes::NodeRegistry& registry)
{
    const auto* pSpec = findPack(packId);
    ModulePackBundle bundle;
    bundle.formatVersion = 1;
    if (!pSpec) return bundle;

    bundle.packMeta.id = pSpec->packId;
    bundle.packMeta.name = pSpec->packName;
    bundle.packMeta.author = pSpec->author;
    bundle.packMeta.version = pSpec->version;
    bundle.packMeta.category = pSpec->category;
    bundle.packMeta.description = pSpec->description;
    bundle.packMeta.tags = pSpec->tags;
    bundle.packMeta.accentColorArgb = pSpec->accentColorArgb;
    bundle.packMeta.itemKind = ModuleItemKind::Rack;

    for (const auto& mid : pSpec->moduleIds) {
        auto entry = buildModuleEntry(mid, registry);
        if (!entry.meta.id.empty())
            bundle.modules.push_back(std::move(entry));
    }
    bundle.coverPngBase64 = PackCoverArtGenerator::buildPackCoverBase64(pSpec->packId, pSpec->accentColorArgb);
    return bundle;
}

ModulePackBundle FactoryModuleLibrary6B::buildMasterFactoryPack(
    const nodes::NodeRegistry& registry)
{
    ModulePackBundle bundle;
    bundle.formatVersion = 1;
    bundle.packMeta.id = "plugit_factory_6d_master_pack";
    bundle.packMeta.name = "Plugit Studio Pro Master Rack Pack";
    bundle.packMeta.author = "Plugit Factory";
    bundle.packMeta.version = "6.4.0";
    bundle.packMeta.category = "Factory Suite";
    bundle.packMeta.description = "64 commercial modular building blocks spanning Synths, Drums, Spatial Reverbs, Tape FX, Mastering, Sequencers & Eurorack CV.";
    bundle.packMeta.tags = {"factory", "rack", "synth", "fx", "poly", "6d"};
    bundle.packMeta.itemKind = ModuleItemKind::Rack;

    const auto& specs = allSpecs();
    bundle.modules.reserve(specs.size());
    for (const auto& s : specs) {
        auto entry = buildModuleEntry(s.id, registry);
        if (!entry.meta.id.empty())
            bundle.modules.push_back(std::move(entry));
    }
    bundle.coverPngBase64 = PackCoverArtGenerator::buildPackCoverBase64("plugit_studio_pro_master", 0xff38bdf8u);
    return bundle;
}

bool FactoryModuleLibrary6B::exportFactoryLibraryToDirectory(
    const std::filesystem::path& targetRootDir,
    const nodes::NodeRegistry& registry,
    std::string* errOut,
    const std::filesystem::path& presetsRootDir)
{
    std::error_code ec;
    std::filesystem::create_directories(targetRootDir, ec);
    if (ec) {
        if (errOut) *errOut = ec.message();
        return false;
    }
    const auto effectivePresetRoot = presetsRootDir.empty() ? targetRootDir : presetsRootDir;
    std::filesystem::create_directories(effectivePresetRoot, ec);

    auto master = buildMasterFactoryPack(registry);
    if (!ModulePackager::saveModulePack(master, targetRootDir / "PlugitStudioProMaster.plugmodpack", errOut))
        return false;

    for (const auto& pk : allPacks()) {
        auto subPack = buildFactoryPack(pk.packId, registry);
        const std::string packFile = pk.packId + ".plugmodpack";
        if (!ModulePackager::saveModulePack(subPack, targetRootDir / packFile, errOut))
            return false;
        std::vector<std::filesystem::path> extracted;
        if (!ModulePackager::extractAllToRackModules(subPack, targetRootDir, true, extracted, errOut))
            return false;
    }

    // Export curated factory .plugmprst presets for every factory module (Init Factory, Warm Analog, Wide Cosmic)
    for (const auto& s : allSpecs()) {
        const auto presets = factoryPresetsForSpec(s.id, registry);
        PatchDocument tmpDoc;
        const auto modEntry = buildModuleEntry(s.id, registry);
        const uint64_t nid = ModulePackager::instantiatePackagedModule(tmpDoc, registry, modEntry, 100.0f, 100.0f, false);
        for (const auto& p : presets) {
            if (!ModulePackager::applyModulePreset(tmpDoc, nid, p, false, errOut))
                return false;
            if (const auto* nm = tmpDoc.findNode(nid)) {
                const auto pPath = ModulePackager::resolveModulePresetPath(effectivePresetRoot, true, s.name, p.presetName);
                if (!ModulePackager::saveModulePresetExtended(*nm, p.presetName, "Plugit Factory", pPath, errOut))
                    return false;
            }
        }
    }
    return true;
}

} // namespace plugit::model
