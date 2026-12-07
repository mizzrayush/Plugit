#pragma once
#include "plugit/model/PatchDocument.h"
#include "plugit/nodes/NodeRegistry.h"
#include <filesystem>
#include <string>
#include <vector>

namespace plugit::model {

enum class ModuleArchiveKind : uint8_t {
    SingleModule = 0, // .plugmod
    ModulePack = 1,   // .plugmodpack
    ModulePreset = 2, // .plugmprst
    DevicePreset = 3  // .plugdevpreset
};

enum class ModuleItemKind : uint8_t {
    Module = 0,
    Rack = 1,
    Subgraph = 2
};

struct ModuleArchiveMetadata {
    std::string id;
    std::string name;
    std::string author{"Plugit User"};
    std::string version{"1.0.0"};
    std::string category{"Custom"};
    std::string description;
    std::vector<std::string> tags;
    uint64_t integrityHash = 0;
    ModuleItemKind itemKind = ModuleItemKind::Module;
    uint32_t accentColorArgb = 0xff22d3eeu;
    int widthHp = 12;
    std::string packId;
    std::string previewGlyph{"MOD"};
};

struct PackagedModuleEntry {
    ModuleArchiveMetadata meta;
    nlohmann::json nodePayloadJson = nlohmann::json::object();
};

struct ModulePackBundle {
    uint32_t formatVersion = 1;
    ModuleArchiveMetadata packMeta;
    std::vector<PackagedModuleEntry> modules;
    std::string coverPngBase64;
};

struct ModulePresetArchive {
    uint32_t formatVersion = 1;
    std::string targetTypeId;
    std::string presetName;
    std::string author{"Plugit User"};
    std::unordered_map<std::string, float> params;
    nlohmann::json customState = nlohmann::json::object();
    uint64_t integrityHash = 0;
    std::unordered_map<std::string, std::unordered_map<std::string, float>> childParams;
    int voices = 0;
    int notePriority = -1;
};

struct DevicePresetArchive {
    uint32_t formatVersion = 1;
    std::string deviceId;
    std::string presetName;
    std::string category{"Default"};
    std::string author{"Plugit User"};
    bool isFavorite = false;
    bool isFactory = false;
    std::unordered_map<uint64_t, float> controlValues;
    std::vector<PanelJackWire> panelWires;
    uint64_t integrityHash = 0;
};

class ModulePackager {
public:
    [[nodiscard]] static uint64_t computePayloadHash(const std::string& canonicalText) noexcept;

    [[nodiscard]] static PackagedModuleEntry captureNodeAsModule(
        const NodeModel& node,
        const PatchDocument& ownerDoc,
        ModuleArchiveMetadata meta);

    [[nodiscard]] static bool saveSingleModule(
        const PackagedModuleEntry& entry,
        const std::filesystem::path& filePath,
        std::string* errOut = nullptr);

    [[nodiscard]] static bool loadSingleModule(
        const std::filesystem::path& filePath,
        PackagedModuleEntry& outEntry,
        std::string* errOut = nullptr);

    [[nodiscard]] static bool saveModulePack(
        const ModulePackBundle& pack,
        const std::filesystem::path& filePath,
        std::string* errOut = nullptr);

    [[nodiscard]] static bool loadModulePack(
        const std::filesystem::path& filePath,
        ModulePackBundle& outPack,
        std::string* errOut = nullptr);

    [[nodiscard]] static bool saveModulePreset(
        const NodeModel& node,
        const std::string& presetName,
        const std::filesystem::path& filePath,
        std::string* errOut = nullptr);

    [[nodiscard]] static bool saveModulePresetExtended(
        const NodeModel& node,
        const std::string& presetName,
        const std::string& author,
        const std::filesystem::path& filePath,
        std::string* errOut = nullptr);

    [[nodiscard]] static bool loadModulePreset(
        const std::filesystem::path& filePath,
        ModulePresetArchive& outPreset,
        std::string* errOut = nullptr);

    [[nodiscard]] static bool applyModulePreset(
        PatchDocument& ownerDoc,
        uint64_t targetNodeId,
        const ModulePresetArchive& preset,
        bool respectLocks = true,
        std::string* errOut = nullptr);

    [[nodiscard]] static bool morphModulePresets(
        PatchDocument& ownerDoc,
        uint64_t targetNodeId,
        const ModulePresetArchive& presetA,
        const ModulePresetArchive& presetB,
        float morphT,
        bool respectLocks = true);

    /** Bilinear 4-corner (A=TL, B=TR, C=BL, D=BR) state morph over a module subgraph. */
    [[nodiscard]] static bool morphModulePresetsQuad(
        PatchDocument& ownerDoc,
        uint64_t targetNodeId,
        const ModulePresetArchive& cornerA,
        const ModulePresetArchive& cornerB,
        const ModulePresetArchive& cornerC,
        const ModulePresetArchive& cornerD,
        float morphX,
        float morphY,
        bool respectLocks = true);

    [[nodiscard]] static bool collectModuleAssets(
        const NodeModel& node,
        const std::filesystem::path& destFilesDir,
        std::vector<std::filesystem::path>& copiedFiles,
        std::string* errOut = nullptr);

    [[nodiscard]] static DevicePresetArchive captureDevicePresetFromScene(
        const PatchDocument& doc,
        const std::string& deviceId,
        const std::string& presetName,
        const std::string& category = "Default",
        const std::string& author = "Plugit User");

    [[nodiscard]] static bool applyDevicePresetToScene(
        PatchDocument& doc,
        const DevicePresetArchive& preset,
        bool recordUndo = true,
        std::string* errOut = nullptr);

    [[nodiscard]] static bool saveDevicePreset(
        const DevicePresetArchive& preset,
        const std::filesystem::path& filePath,
        std::string* errOut = nullptr);

    [[nodiscard]] static bool loadDevicePreset(
        const std::filesystem::path& filePath,
        DevicePresetArchive& outPreset,
        std::string* errOut = nullptr);

    [[nodiscard]] static std::filesystem::path resolveDevicePresetPath(
        const std::filesystem::path& libraryRoot,
        const std::string& deviceId,
        const std::string& category,
        const std::string& presetName);

    [[nodiscard]] static std::vector<std::filesystem::path> scanDevicePresets(
        const std::filesystem::path& libraryRoot,
        const std::string& deviceId);

    [[nodiscard]] static uint64_t instantiatePackagedModule(
        PatchDocument& doc,
        const nodes::NodeRegistry& registry,
        const PackagedModuleEntry& entry,
        float x,
        float y,
        bool recordUndo = true);

    // Phase 6B Extended Pack Manifests (_pack.json), Clean Reinstall, Bulk Rack Extract & Preset Filing (.plugmprst)
    struct PackManifest {
        std::string packId;
        std::string packName;
        std::string version{"1.0.0"};
        std::string author{"Plugit User"};
        std::vector<std::string> tags;
        std::vector<std::string> moduleFiles;
        bool isRackPack = false;
        std::string description;
        std::string coverPngBase64;
    };

    [[nodiscard]] static bool validatePackThreshold(const ModulePackBundle& pack) noexcept;
    [[nodiscard]] static bool savePackManifest(
        const PackManifest& manifest,
        const std::filesystem::path& packDir,
        std::string* errOut = nullptr);
    [[nodiscard]] static bool loadPackManifest(
        const std::filesystem::path& packDir,
        PackManifest& outManifest,
        std::string* errOut = nullptr);

    [[nodiscard]] static bool extractAllToRackModules(
        const ModulePackBundle& pack,
        const std::filesystem::path& targetRootDir,
        bool replaceExisting,
        std::vector<std::filesystem::path>& outFiles,
        std::string* errOut = nullptr);

    [[nodiscard]] static std::filesystem::path resolveModulePresetPath(
        const std::filesystem::path& libraryRoot,
        bool isFactory,
        const std::string& moduleTitle,
        const std::string& presetName);

    [[nodiscard]] static std::vector<std::filesystem::path> scanModulePresetsForTitle(
        const std::filesystem::path& libraryRoot,
        const std::string& moduleTitle);
};

} // namespace plugit::model
