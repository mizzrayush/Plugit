#include "plugit/core/host/Vst3CatalogTypes.h"

#include <array>
#include <fstream>
#include <nlohmann/json.hpp>
#include <sstream>

namespace plugit::core::host {

using json = nlohmann::json;

namespace {
json paramToJson(const HostedParamDescriptor& p)
{
    return json{
        {"index", p.index},
        {"stableId", p.stableId},
        {"name", p.name},
        {"label", p.label},
        {"defaultNormalized", p.defaultNormalized},
        {"currentNormalized", p.currentNormalized},
        {"numSteps", p.numSteps},
        {"isDiscrete", p.isDiscrete},
        {"isBoolean", p.isBoolean},
        {"isReadOnly", p.isReadOnly},
        {"isAutomatable", p.isAutomatable}
    };
}

HostedParamDescriptor jsonToParam(const json& j)
{
    HostedParamDescriptor p;
    p.index = j.value("index", 0u);
    p.stableId = j.value("stableId", p.index);
    p.name = j.value("name", std::string{});
    p.label = j.value("label", std::string{});
    p.defaultNormalized = j.value("defaultNormalized", 0.0f);
    p.currentNormalized = j.value("currentNormalized", p.defaultNormalized);
    p.numSteps = j.value("numSteps", 0);
    p.isDiscrete = j.value("isDiscrete", false);
    p.isBoolean = j.value("isBoolean", false);
    p.isReadOnly = j.value("isReadOnly", false);
    p.isAutomatable = j.value("isAutomatable", true);
    return p;
}

json pluginToJson(const ScannedVst3Plugin& pl)
{
    json buses = json::array();
    for (const auto& b : pl.buses) {
        buses.push_back(json{
            {"name", b.name},
            {"numChannels", b.numChannels},
            {"isInput", b.isInput},
            {"isMain", b.isMain}
        });
    }
    json params = json::array();
    for (const auto& p : pl.parameters) {
        params.push_back(paramToJson(p));
    }
    json progs = json::array();
    for (const auto& pr : pl.programs) {
        progs.push_back(json{{"index", pr.index}, {"name", pr.name}});
    }

    return json{
        {"pluginUid", pl.pluginUid},
        {"name", pl.name},
        {"manufacturer", pl.manufacturer},
        {"category", pl.category},
        {"version", pl.version},
        {"filePath", pl.filePath},
        {"fileMtimeUnixSec", pl.fileMtimeUnixSec},
        {"fileSizeBytes", pl.fileSizeBytes},
        {"isInstrument", pl.isInstrument},
        {"acceptsMidi", pl.acceptsMidi},
        {"producesMidi", pl.producesMidi},
        {"hasEditor", pl.hasEditor},
        {"numInputChannels", pl.numInputChannels},
        {"numOutputChannels", pl.numOutputChannels},
        {"initialLatencySamples", pl.initialLatencySamples},
        {"buses", std::move(buses)},
        {"parameters", std::move(params)},
        {"programs", std::move(progs)}
    };
}

ScannedVst3Plugin jsonToPlugin(const json& j)
{
    ScannedVst3Plugin pl;
    pl.pluginUid = j.value("pluginUid", std::string{});
    pl.name = j.value("name", std::string{});
    pl.manufacturer = j.value("manufacturer", std::string{});
    pl.category = j.value("category", std::string{});
    pl.version = j.value("version", std::string{});
    pl.filePath = j.value("filePath", std::string{});
    pl.fileMtimeUnixSec = j.value("fileMtimeUnixSec", int64_t{0});
    pl.fileSizeBytes = j.value("fileSizeBytes", int64_t{0});
    pl.isInstrument = j.value("isInstrument", false);
    pl.acceptsMidi = j.value("acceptsMidi", false);
    pl.producesMidi = j.value("producesMidi", false);
    pl.hasEditor = j.value("hasEditor", false);
    pl.numInputChannels = j.value("numInputChannels", 2);
    pl.numOutputChannels = j.value("numOutputChannels", 2);
    pl.initialLatencySamples = j.value("initialLatencySamples", 0);

    if (j.contains("buses") && j["buses"].is_array()) {
        for (const auto& jb : j["buses"]) {
            HostedBusLayout b;
            b.name = jb.value("name", std::string{});
            b.numChannels = jb.value("numChannels", 2);
            b.isInput = jb.value("isInput", true);
            b.isMain = jb.value("isMain", true);
            pl.buses.push_back(std::move(b));
        }
    }
    if (j.contains("parameters") && j["parameters"].is_array()) {
        for (const auto& jp : j["parameters"]) {
            pl.parameters.push_back(jsonToParam(jp));
        }
    }
    if (j.contains("programs") && j["programs"].is_array()) {
        for (const auto& jpr : j["programs"]) {
            HostedProgramInfo pr;
            pr.index = jpr.value("index", 0);
            pr.name = jpr.value("name", std::string{});
            pl.programs.push_back(std::move(pr));
        }
    }
    return pl;
}

bool readFileString(const std::string& filePath, std::string& outText)
{
    std::ifstream in(filePath, std::ios::binary);
    if (!in.is_open()) return false;
    std::ostringstream oss;
    oss << in.rdbuf();
    outText = oss.str();
    return true;
}

bool writeFileString(const std::string& filePath, const std::string& content)
{
    std::ofstream out(filePath, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) return false;
    out.write(content.data(), static_cast<std::streamsize>(content.size()));
    return out.good();
}

constexpr char kB64Table[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
} // namespace

std::string Vst3CatalogStore::serializePluginMetadataJson(const ScannedVst3Plugin& plugin)
{
    return pluginToJson(plugin).dump();
}

std::string Vst3CatalogStore::serializePluginListJson(const std::vector<ScannedVst3Plugin>& plugins)
{
    json arr = json::array();
    for (const auto& p : plugins)
        arr.push_back(pluginToJson(p));
    return arr.dump();
}

bool Vst3CatalogStore::parsePluginMetadataJson(const std::string& jsonStr, ScannedVst3Plugin& outPlugin)
{
    std::vector<ScannedVst3Plugin> list;
    if (!parsePluginListJson(jsonStr, list) || list.empty()) return false;
    outPlugin = std::move(list.front());
    return true;
}

bool Vst3CatalogStore::parsePluginListJson(const std::string& jsonStr, std::vector<ScannedVst3Plugin>& outPlugins)
{
    outPlugins.clear();
    try {
        const json j = json::parse(jsonStr);
        if (j.is_array()) {
            for (const auto& item : j) {
                if (!item.is_object()) continue;
                auto pl = jsonToPlugin(item);
                if (!pl.name.empty() || !pl.filePath.empty())
                    outPlugins.push_back(std::move(pl));
            }
            return !outPlugins.empty();
        }
        if (j.is_object()) {
            auto pl = jsonToPlugin(j);
            if (!pl.name.empty() || !pl.filePath.empty()) {
                outPlugins.push_back(std::move(pl));
                return true;
            }
        }
        return false;
    } catch (...) {
        return false;
    }
}

std::string Vst3CatalogStore::serializeCatalogJson(const Vst3CatalogData& catalog)
{
    json arr = json::array();
    for (const auto& pl : catalog.plugins) {
        arr.push_back(pluginToJson(pl));
    }
    return json{
        {"schemaVersion", catalog.schemaVersion},
        {"plugins", std::move(arr)}
    }.dump(2);
}

bool Vst3CatalogStore::parseCatalogJson(const std::string& jsonStr, Vst3CatalogData& outCatalog)
{
    try {
        const json j = json::parse(jsonStr);
        if (!j.is_object()) return false;
        Vst3CatalogData parsed;
        parsed.schemaVersion = j.value("schemaVersion", 1);
        if (j.contains("plugins") && j["plugins"].is_array()) {
            for (const auto& jp : j["plugins"]) {
                parsed.plugins.push_back(jsonToPlugin(jp));
            }
        }
        outCatalog = std::move(parsed);
        return true;
    } catch (...) {
        return false;
    }
}

std::string Vst3CatalogStore::serializeBlacklistJson(const Vst3BlacklistData& blacklist)
{
    json arr = json::array();
    for (const auto& e : blacklist.entries) {
        arr.push_back(json{
            {"filePath", e.filePath},
            {"pluginName", e.pluginName},
            {"reason", e.reason},
            {"lastErrorCode", e.lastErrorCode},
            {"failedAtUnixSec", e.failedAtUnixSec},
            {"failCount", e.failCount},
            {"ignoredByUser", e.ignoredByUser}
        });
    }
    return json{
        {"schemaVersion", blacklist.schemaVersion},
        {"entries", std::move(arr)}
    }.dump(2);
}

bool Vst3CatalogStore::parseBlacklistJson(const std::string& jsonStr, Vst3BlacklistData& outBlacklist)
{
    try {
        const json j = json::parse(jsonStr);
        if (!j.is_object()) return false;
        Vst3BlacklistData parsed;
        parsed.schemaVersion = j.value("schemaVersion", 1);
        if (j.contains("entries") && j["entries"].is_array()) {
            for (const auto& je : j["entries"]) {
                BlacklistedVst3Entry e;
                e.filePath = je.value("filePath", std::string{});
                e.pluginName = je.value("pluginName", std::string{});
                e.reason = je.value("reason", std::string{});
                e.lastErrorCode = je.value("lastErrorCode", std::string{});
                e.failedAtUnixSec = je.value("failedAtUnixSec", int64_t{0});
                e.failCount = je.value("failCount", 1);
                e.ignoredByUser = je.value("ignoredByUser", false);
                parsed.entries.push_back(std::move(e));
            }
        }
        outBlacklist = std::move(parsed);
        return true;
    } catch (...) {
        return false;
    }
}

bool Vst3CatalogStore::loadCatalogFile(const std::string& filePath, Vst3CatalogData& outCatalog)
{
    std::string raw;
    if (!readFileString(filePath, raw)) return false;
    return parseCatalogJson(raw, outCatalog);
}

bool Vst3CatalogStore::saveCatalogFile(const std::string& filePath, const Vst3CatalogData& catalog)
{
    return writeFileString(filePath, serializeCatalogJson(catalog));
}

bool Vst3CatalogStore::loadBlacklistFile(const std::string& filePath, Vst3BlacklistData& outBlacklist)
{
    std::string raw;
    if (!readFileString(filePath, raw)) return false;
    return parseBlacklistJson(raw, outBlacklist);
}

bool Vst3CatalogStore::saveBlacklistFile(const std::string& filePath, const Vst3BlacklistData& blacklist)
{
    return writeFileString(filePath, serializeBlacklistJson(blacklist));
}

std::string Vst3CatalogStore::encodeBase64(const uint8_t* data, size_t size)
{
    if (data == nullptr || size == 0) return {};
    std::string out;
    out.reserve(((size + 2) / 3) * 4);
    for (size_t i = 0; i < size; i += 3) {
        const uint32_t b0 = data[i];
        const uint32_t b1 = (i + 1 < size) ? data[i + 1] : 0u;
        const uint32_t b2 = (i + 2 < size) ? data[i + 2] : 0u;
        const uint32_t triple = (b0 << 16) | (b1 << 8) | b2;
        out.push_back(kB64Table[(triple >> 18) & 0x3Fu]);
        out.push_back(kB64Table[(triple >> 12) & 0x3Fu]);
        out.push_back((i + 1 < size) ? kB64Table[(triple >> 6) & 0x3Fu] : '=');
        out.push_back((i + 2 < size) ? kB64Table[triple & 0x3Fu] : '=');
    }
    return out;
}

bool Vst3CatalogStore::decodeBase64(const std::string& encoded, std::vector<uint8_t>& outBytes)
{
    outBytes.clear();
    if (encoded.empty()) return true;

    std::array<int, 256> lut{};
    lut.fill(-1);
    for (int i = 0; i < 64; ++i) {
        lut[static_cast<unsigned char>(kB64Table[i])] = i;
    }

    uint32_t val = 0;
    int valBits = -8;
    for (unsigned char c : encoded) {
        if (c == ' ' || c == '\r' || c == '\n' || c == '\t') continue;
        if (c == '=') break;
        const int d = lut[c];
        if (d < 0) return false;
        val = (val << 6) + static_cast<uint32_t>(d);
        valBits += 6;
        if (valBits >= 0) {
            outBytes.push_back(static_cast<uint8_t>((val >> valBits) & 0xFFu));
            valBits -= 8;
        }
    }
    return true;
}

} // namespace plugit::core::host
