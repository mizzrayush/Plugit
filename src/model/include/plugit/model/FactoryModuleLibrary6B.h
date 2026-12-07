#pragma once
#include "plugit/model/ModulePackager.h"
#include "plugit/nodes/NodeRegistry.h"
#include <filesystem>
#include <string>
#include <vector>

namespace plugit::model {

struct FactoryModuleSpec {
    std::string id;
    std::string name;
    std::string category;
    std::string description;
    std::string primaryNodeTypeId;
    std::string secondaryNodeTypeId;
    std::vector<std::string> tags;
    bool isRackReady = true;
    std::string packId{"plugit_core_pack"};
    std::string packName{"Plugit 6B Pro Rack Pack"};
    int widthHp = 12;
    uint32_t accentColorArgb = 0xff22d3eeu;
    std::string glyphTag{"MOD"};
};

struct FactoryPackSpec {
    std::string packId;
    std::string packName;
    std::string category;
    std::string description;
    std::string author{"Plugit Factory"};
    std::string version{"6.4.0"};
    uint32_t accentColorArgb = 0xff22d3eeu;
    std::vector<std::string> tags;
    std::vector<std::string> moduleIds;
};

class FactoryModuleLibrary6B {
public:
    [[nodiscard]] static const std::vector<FactoryModuleSpec>& allSpecs();
    [[nodiscard]] static const std::vector<FactoryPackSpec>& allPacks();
    [[nodiscard]] static const FactoryModuleSpec* findSpec(std::string_view specId);
    [[nodiscard]] static const FactoryPackSpec* findPack(std::string_view packId);

    [[nodiscard]] static PackagedModuleEntry buildModuleEntry(
        std::string_view specId,
        const nodes::NodeRegistry& registry);

    [[nodiscard]] static ModulePackBundle buildFactoryPack(
        std::string_view packId,
        const nodes::NodeRegistry& registry);

    [[nodiscard]] static ModulePackBundle buildMasterFactoryPack(
        const nodes::NodeRegistry& registry);

    [[nodiscard]] static std::vector<ModulePresetArchive> factoryPresetsForSpec(
        std::string_view specId,
        const nodes::NodeRegistry& registry);

    [[nodiscard]] static bool exportFactoryLibraryToDirectory(
        const std::filesystem::path& targetRootDir,
        const nodes::NodeRegistry& registry,
        std::string* errOut = nullptr,
        const std::filesystem::path& presetsRootDir = {});
};

} // namespace plugit::model
