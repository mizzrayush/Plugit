#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace plugit::core::host {

struct HostedParamDescriptor {
    uint32_t index = 0;
    uint32_t stableId = 0;
    std::string name;
    std::string label;
    float defaultNormalized = 0.0f;
    float currentNormalized = 0.0f;
    int numSteps = 0;
    bool isDiscrete = false;
    bool isBoolean = false;
    bool isReadOnly = false;
    bool isAutomatable = true;
};

struct HostedBusLayout {
    std::string name;
    int numChannels = 2;
    bool isInput = true;
    bool isMain = true;
};

struct HostedProgramInfo {
    int index = 0;
    std::string name;
};

struct ScannedVst3Plugin {
    std::string pluginUid;          // Unique class/file identifier for deduplication
    std::string name;
    std::string manufacturer;
    std::string category;
    std::string version;
    std::string filePath;
    int64_t fileMtimeUnixSec = 0;
    int64_t fileSizeBytes = 0;

    bool isInstrument = false;
    bool acceptsMidi = false;
    bool producesMidi = false;
    bool hasEditor = false;
    int numInputChannels = 2;
    int numOutputChannels = 2;
    int initialLatencySamples = 0;

    std::vector<HostedBusLayout> buses;
    std::vector<HostedParamDescriptor> parameters;
    std::vector<HostedProgramInfo> programs;
};

struct BlacklistedVst3Entry {
    std::string filePath;
    std::string pluginName;
    std::string reason;
    std::string lastErrorCode;
    int64_t failedAtUnixSec = 0;
    int failCount = 1;
    bool ignoredByUser = false;
};

struct Vst3CatalogData {
    int schemaVersion = 1;
    std::vector<ScannedVst3Plugin> plugins;
};

struct Vst3BlacklistData {
    int schemaVersion = 1;
    std::vector<BlacklistedVst3Entry> entries;
};

// Pure C++20 JSON & Base64 helpers (implementation uses nlohmann_json inside .cpp).
class Vst3CatalogStore {
public:
    [[nodiscard]] static std::string serializePluginMetadataJson(const ScannedVst3Plugin& plugin);
    [[nodiscard]] static std::string serializePluginListJson(const std::vector<ScannedVst3Plugin>& plugins);
    [[nodiscard]] static bool parsePluginMetadataJson(const std::string& jsonStr, ScannedVst3Plugin& outPlugin);
    [[nodiscard]] static bool parsePluginListJson(const std::string& jsonStr, std::vector<ScannedVst3Plugin>& outPlugins);

    [[nodiscard]] static std::string serializeCatalogJson(const Vst3CatalogData& catalog);
    [[nodiscard]] static bool parseCatalogJson(const std::string& jsonStr, Vst3CatalogData& outCatalog);

    [[nodiscard]] static std::string serializeBlacklistJson(const Vst3BlacklistData& blacklist);
    [[nodiscard]] static bool parseBlacklistJson(const std::string& jsonStr, Vst3BlacklistData& outBlacklist);

    [[nodiscard]] static bool loadCatalogFile(const std::string& filePath, Vst3CatalogData& outCatalog);
    [[nodiscard]] static bool saveCatalogFile(const std::string& filePath, const Vst3CatalogData& catalog);

    [[nodiscard]] static bool loadBlacklistFile(const std::string& filePath, Vst3BlacklistData& outBlacklist);
    [[nodiscard]] static bool saveBlacklistFile(const std::string& filePath, const Vst3BlacklistData& blacklist);

    [[nodiscard]] static std::string encodeBase64(const uint8_t* data, size_t size);
    [[nodiscard]] static bool decodeBase64(const std::string& encoded, std::vector<uint8_t>& outBytes);
};

} // namespace plugit::core::host
