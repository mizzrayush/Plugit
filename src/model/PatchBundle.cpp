#include "plugit/model/PatchBundle.h"
#include <array>
#include <cctype>
#include <cstdint>
#include <fstream>
#include <sstream>
#include <unordered_map>
#include <vector>

namespace plugit::model {
namespace {

constexpr const char* kBundleSchemePrefix = "bundle://";

uint64_t fnv1a64(const std::vector<uint8_t>& bytes) noexcept
{
    uint64_t h = 14695981039346656037ULL;
    for (uint8_t b : bytes) {
        h ^= b;
        h *= 1099511628211ULL;
    }
    return h;
}

std::string toHex64(uint64_t v)
{
    static constexpr char kHex[] = "0123456789abcdef";
    std::string s(16, '0');
    for (int i = 15; i >= 0; --i) {
        s[static_cast<size_t>(i)] = kHex[v & 0xFu];
        v >>= 4;
    }
    return s;
}

std::string base64Encode(const std::vector<uint8_t>& data)
{
    static constexpr char kB64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve(((data.size() + 2) / 3) * 4);
    size_t i = 0;
    while (i + 3 <= data.size()) {
        const uint32_t v = (uint32_t(data[i]) << 16) | (uint32_t(data[i + 1]) << 8) | uint32_t(data[i + 2]);
        out.push_back(kB64[(v >> 18) & 0x3F]);
        out.push_back(kB64[(v >> 12) & 0x3F]);
        out.push_back(kB64[(v >> 6) & 0x3F]);
        out.push_back(kB64[v & 0x3F]);
        i += 3;
    }
    const size_t rem = data.size() - i;
    if (rem == 1) {
        const uint32_t v = uint32_t(data[i]) << 16;
        out.push_back(kB64[(v >> 18) & 0x3F]);
        out.push_back(kB64[(v >> 12) & 0x3F]);
        out.push_back('=');
        out.push_back('=');
    } else if (rem == 2) {
        const uint32_t v = (uint32_t(data[i]) << 16) | (uint32_t(data[i + 1]) << 8);
        out.push_back(kB64[(v >> 18) & 0x3F]);
        out.push_back(kB64[(v >> 12) & 0x3F]);
        out.push_back(kB64[(v >> 6) & 0x3F]);
        out.push_back('=');
    }
    return out;
}

std::vector<uint8_t> base64Decode(const std::string& in)
{
    static const std::array<int8_t, 256> kDec = []() {
        std::array<int8_t, 256> t{};
        t.fill(-1);
        for (int i = 0; i < 26; ++i) t[static_cast<size_t>('A' + i)] = static_cast<int8_t>(i);
        for (int i = 0; i < 26; ++i) t[static_cast<size_t>('a' + i)] = static_cast<int8_t>(26 + i);
        for (int i = 0; i < 10; ++i) t[static_cast<size_t>('0' + i)] = static_cast<int8_t>(52 + i);
        t[static_cast<size_t>('+')] = 62;
        t[static_cast<size_t>('/')] = 63;
        return t;
    }();

    std::vector<uint8_t> out;
    out.reserve((in.size() / 4) * 3);
    uint32_t val = 0;
    int bits = -8;
    for (unsigned char c : in) {
        if (std::isspace(c) || c == '=')
            continue;
        const int8_t d = kDec[c];
        if (d < 0)
            continue;
        val = (val << 6) + static_cast<uint32_t>(d);
        bits += 6;
        if (bits >= 0) {
            out.push_back(static_cast<uint8_t>((val >> bits) & 0xFFu));
            bits -= 8;
        }
    }
    return out;
}

bool isAssetPathKey(const std::string& key)
{
    static constexpr const char* kKeys[] = {
        "assetPath", "samplePath", "irPath", "filePath", "modelPath",
        "hdrPath", "texturePath", "scriptPath", "fontPath", "tilesetPath",
        "imagePath", "filmstripPath", "bgImagePath", "backgroundImagePath",
        "shaderPath", "irFilePath"
    };
    for (const char* k : kKeys) {
        if (key == k) return true;
    }
    return false;
}

std::string sanitizeFileName(const std::string& raw)
{
    std::string out;
    out.reserve(raw.size());
    for (unsigned char c : raw) {
        if (std::isalnum(c) || c == '.' || c == '_' || c == '-')
            out.push_back(static_cast<char>(c));
        else
            out.push_back('_');
    }
    return out.empty() ? std::string("asset.bin") : out;
}

struct CollectContext {
    nlohmann::json embedded = nlohmann::json::array();
    nlohmann::json refs = nlohmann::json::array();
    std::unordered_map<std::string, std::string> hashToId;
    size_t missingCount = 0;
    size_t totalBytes = 0;
};

void collectFromJsonTree(nlohmann::json& j, CollectContext& ctx)
{
    if (j.is_object()) {
        for (auto it = j.begin(); it != j.end(); ++it) {
            if (isAssetPathKey(it.key()) && it.value().is_string()) {
                const std::string rawPath = it.value().get<std::string>();
                if (rawPath.empty() || rawPath.rfind(kBundleSchemePrefix, 0) == 0)
                    continue;
                std::error_code ec;
                const std::filesystem::path srcPath(rawPath);
                if (!std::filesystem::exists(srcPath, ec) || !std::filesystem::is_regular_file(srcPath, ec)) {
                    ++ctx.missingCount;
                    ctx.refs.push_back({{"key", it.key()}, {"originalPath", rawPath}, {"exists", false}});
                    continue;
                }
                std::ifstream ifs(srcPath, std::ios::binary);
                if (!ifs.is_open()) {
                    ++ctx.missingCount;
                    continue;
                }
                std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
                const std::string fnv = toHex64(fnv1a64(bytes));
                const std::string safeName = sanitizeFileName(srcPath.filename().string());

                std::string assetId;
                if (auto found = ctx.hashToId.find(fnv); found != ctx.hashToId.end()) {
                    assetId = found->second;
                } else {
                    assetId = fnv.substr(0, 12);
                    ctx.hashToId.emplace(fnv, assetId);
                    ctx.totalBytes += bytes.size();
                    ctx.embedded.push_back({
                        {"id", assetId},
                        {"fileName", safeName},
                        {"sizeBytes", bytes.size()},
                        {"fnv64", fnv},
                        {"base64", base64Encode(bytes)}
                    });
                }
                const std::string bundleUri = std::string(kBundleSchemePrefix) + assetId + "/" + safeName;
                ctx.refs.push_back({
                    {"key", it.key()},
                    {"originalPath", rawPath},
                    {"bundleUri", bundleUri},
                    {"exists", true}
                });
                it.value() = bundleUri;
            } else {
                collectFromJsonTree(it.value(), ctx);
            }
        }
    } else if (j.is_array()) {
        for (auto& el : j)
            collectFromJsonTree(el, ctx);
    }
}

void rewriteBundleUrisInJsonTree(
    nlohmann::json& j,
    const std::unordered_map<std::string, std::string>& uriToDiskPath)
{
    if (j.is_object()) {
        for (auto it = j.begin(); it != j.end(); ++it) {
            if (it.value().is_string()) {
                const auto& s = it.value().get_ref<const std::string&>();
                if (auto found = uriToDiskPath.find(s); found != uriToDiskPath.end())
                    it.value() = found->second;
            } else {
                rewriteBundleUrisInJsonTree(it.value(), uriToDiskPath);
            }
        }
    } else if (j.is_array()) {
        for (auto& el : j)
            rewriteBundleUrisInJsonTree(el, uriToDiskPath);
    }
}

} // namespace

BundleExportResult PatchBundle::exportBundle(
    const PatchDocument& doc,
    const std::filesystem::path& destFile)
{
    BundleExportResult res;
    if (destFile.empty()) {
        res.error = "Destination path is empty.";
        return res;
    }

    nlohmann::json patchJson = doc.toJson();
    CollectContext ctx;
    collectFromJsonTree(patchJson, ctx);

    nlohmann::json bundle;
    bundle["plugitBundleVersion"] = 2;
    bundle["patch"] = std::move(patchJson);
    bundle["embeddedAssets"] = std::move(ctx.embedded);
    bundle["assetRefs"] = std::move(ctx.refs);

    std::error_code ec;
    if (destFile.has_parent_path())
        std::filesystem::create_directories(destFile.parent_path(), ec);

    std::ofstream ofs(destFile, std::ios::binary | std::ios::trunc);
    if (!ofs.is_open()) {
        res.error = "Unable to open destination bundle file for writing.";
        return res;
    }
    const std::string dumped = bundle.dump(2);
    ofs.write(dumped.data(), static_cast<std::streamsize>(dumped.size()));
    if (!ofs.good()) {
        res.error = "Failed writing bundle file to disk.";
        return res;
    }

    res.ok = true;
    res.assetsBundled = bundle["embeddedAssets"].size();
    res.missingAssets = ctx.missingCount;
    res.totalAssetBytes = ctx.totalBytes;
    return res;
}

BundleImportResult PatchBundle::importBundle(
    const std::filesystem::path& bundleFile,
    const std::filesystem::path& extractAssetDir,
    PatchDocument& outDoc,
    const nodes::NodeRegistry& registry)
{
    BundleImportResult res;
    std::ifstream ifs(bundleFile, std::ios::binary);
    if (!ifs.is_open()) {
        res.error = "Could not open .plugitbundle file.";
        return res;
    }

    nlohmann::json bundle = nlohmann::json::parse(ifs, nullptr, false);
    if (!bundle.is_object() || !bundle.contains("patch") || !bundle["patch"].is_object()) {
        res.error = "Invalid .plugitbundle JSON structure.";
        return res;
    }

    std::unordered_map<std::string, std::string> uriToDisk;
    if (bundle.contains("embeddedAssets") && bundle["embeddedAssets"].is_array()) {
        std::error_code ec;
        std::filesystem::create_directories(extractAssetDir, ec);
        const auto canonRoot = std::filesystem::weakly_canonical(extractAssetDir, ec);
        for (const auto& entry : bundle["embeddedAssets"]) {
            if (!entry.is_object()) continue;
            const std::string rawId = (entry.contains("id") && entry["id"].is_string()) ? entry["id"].get<std::string>() : "";
            const std::string rawFname = (entry.contains("fileName") && entry["fileName"].is_string()) ? entry["fileName"].get<std::string>() : "asset.bin";
            const std::string id = sanitizeFileName(rawId);
            const std::string fname = sanitizeFileName(rawFname);
            const std::string b64 = (entry.contains("base64") && entry["base64"].is_string()) ? entry["base64"].get<std::string>() : "";
            if (rawId.empty() || id.empty() || b64.empty()) continue;

            const auto decoded = base64Decode(b64);
            const auto outAsset = extractAssetDir / (id + "_" + fname);
            const auto canonOut = std::filesystem::weakly_canonical(outAsset, ec);
            if (!canonRoot.empty() && !canonOut.empty()) {
                const auto rootStr = canonRoot.generic_string();
                const auto outStr = canonOut.generic_string();
                if (outStr.size() < rootStr.size() || outStr.compare(0, rootStr.size(), rootStr) != 0) {
                    res.error = "Rejected unsafe bundled asset path: " + rawId;
                    return res;
                }
            }
            std::ofstream aofs(outAsset, std::ios::binary | std::ios::trunc);
            if (!aofs.is_open()) {
                res.error = "Failed to extract bundled asset: " + fname;
                return res;
            }
            if (!decoded.empty())
                aofs.write(reinterpret_cast<const char*>(decoded.data()), static_cast<std::streamsize>(decoded.size()));
            aofs.close();

            const std::string uri = std::string(kBundleSchemePrefix) + rawId + "/" + fname;
            uriToDisk[uri] = outAsset.string();
            ++res.assetsExtracted;
        }
    }

    nlohmann::json patchJson = bundle["patch"];
    if (!uriToDisk.empty())
        rewriteBundleUrisInJsonTree(patchJson, uriToDisk);

    try {
        if (!outDoc.fromJson(patchJson, registry)) {
            res.error = "Failed to load patch document from bundle.";
            return res;
        }
    } catch (const std::exception& e) {
        res.error = std::string("Failed to parse patch document from bundle: ") + e.what();
        return res;
    }

    res.ok = true;
    return res;
}

} // namespace plugit::model
