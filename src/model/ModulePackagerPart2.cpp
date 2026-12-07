#include "plugit/model/ModulePackager.h"
#include "plugit/model/PackCoverArtGenerator.h"
#include <algorithm>
#include <cctype>
#include <fstream>
#include <sstream>

namespace plugit::model {
namespace {

std::string sanitizeFsSegment(std::string_view raw)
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
    if (out.empty()) out = "Module";
    return out;
}

bool containsCaseInsensitive(std::string_view hay, std::string_view needle)
{
    if (needle.empty()) return true;
    auto lc = [](unsigned char c) { return static_cast<unsigned char>(std::tolower(c)); };
    auto it = std::search(hay.begin(), hay.end(), needle.begin(), needle.end(),
                          [&](char a, char b) { return lc(static_cast<unsigned char>(a)) == lc(static_cast<unsigned char>(b)); });
    return it != hay.end();
}

} // namespace

bool ModulePackager::validatePackThreshold(const ModulePackBundle& pack) noexcept
{
    if (pack.modules.size() >= 2)
        return true;
    for (const auto& t : pack.packMeta.tags) {
        if (containsCaseInsensitive(t, "rack")) return true;
    }
    return !pack.packMeta.name.empty() && !pack.modules.empty();
}

bool ModulePackager::savePackManifest(
    const PackManifest& manifest,
    const std::filesystem::path& packDir,
    std::string* errOut)
{
    std::error_code ec;
    std::filesystem::create_directories(packDir, ec);
    if (ec) {
        if (errOut) *errOut = ec.message();
        return false;
    }

    nlohmann::json j = {
        {"schema", "plugit.pack.manifest.v1"},
        {"packId", manifest.packId},
        {"packName", manifest.packName},
        {"version", manifest.version},
        {"author", manifest.author},
        {"tags", manifest.tags},
        {"moduleFiles", manifest.moduleFiles},
        {"isRackPack", manifest.isRackPack},
    };
    if (!manifest.description.empty())
        j["description"] = manifest.description;
    if (!manifest.coverPngBase64.empty())
        j["coverPngBase64"] = manifest.coverPngBase64;
    const auto outPath = packDir / "_pack.json";
    std::ofstream f(outPath, std::ios::binary | std::ios::trunc);
    if (!f) {
        if (errOut) *errOut = "Cannot open _pack.json for writing";
        return false;
    }
    f << j.dump(2);
    return static_cast<bool>(f);
}

bool ModulePackager::loadPackManifest(
    const std::filesystem::path& packDir,
    PackManifest& outManifest,
    std::string* errOut)
{
    const auto p = packDir / "_pack.json";
    std::ifstream f(p, std::ios::binary);
    if (!f) {
        if (errOut) *errOut = "Missing _pack.json manifest";
        return false;
    }
    try {
        std::ostringstream ss;
        ss << f.rdbuf();
        const auto j = nlohmann::json::parse(ss.str());
        outManifest.packId = j.value("packId", std::string{});
        outManifest.packName = j.value("packName", std::string{});
        outManifest.version = j.value("version", std::string{"1.0.0"});
        outManifest.author = j.value("author", std::string{"Plugit User"});
        outManifest.isRackPack = j.value("isRackPack", false);
        outManifest.description = j.value("description", std::string{});
        outManifest.coverPngBase64 = j.value("coverPngBase64", std::string{});
        outManifest.tags.clear();
        if (j.contains("tags") && j["tags"].is_array()) {
            for (const auto& t : j["tags"])
                if (t.is_string()) outManifest.tags.push_back(t.get<std::string>());
        }
        outManifest.moduleFiles.clear();
        if (j.contains("moduleFiles") && j["moduleFiles"].is_array()) {
            for (const auto& m : j["moduleFiles"])
                if (m.is_string()) outManifest.moduleFiles.push_back(m.get<std::string>());
        }
        return !outManifest.packName.empty();
    } catch (const std::exception& e) {
        if (errOut) *errOut = e.what();
        return false;
    }
}

bool ModulePackager::extractAllToRackModules(
    const ModulePackBundle& pack,
    const std::filesystem::path& targetRootDir,
    bool replaceExisting,
    std::vector<std::filesystem::path>& outFiles,
    std::string* errOut)
{
    outFiles.clear();
    if (!validatePackThreshold(pack)) {
        if (errOut) *errOut = "Pack does not meet minimum module/manifest requirements";
        return false;
    }

    const std::string folderName = sanitizeFsSegment(pack.packMeta.name.empty() ? pack.packMeta.id : pack.packMeta.name);
    const auto destDir = targetRootDir / folderName;

    std::error_code ec;
    if (replaceExisting && std::filesystem::exists(destDir, ec)) {
        std::filesystem::remove_all(destDir, ec);
        if (ec) {
            if (errOut) *errOut = ec.message();
            return false;
        }
    }
    std::filesystem::create_directories(destDir, ec);
    if (ec) {
        if (errOut) *errOut = ec.message();
        return false;
    }

    PackManifest manifest;
    manifest.packId = pack.packMeta.id.empty() ? folderName : pack.packMeta.id;
    manifest.packName = pack.packMeta.name.empty() ? folderName : pack.packMeta.name;
    manifest.version = pack.packMeta.version;
    manifest.author = pack.packMeta.author;
    manifest.tags = pack.packMeta.tags;
    manifest.description = pack.packMeta.description;
    manifest.coverPngBase64 = pack.coverPngBase64;
    manifest.isRackPack = true;
    if (std::find(manifest.tags.begin(), manifest.tags.end(), "rack") == manifest.tags.end())
        manifest.tags.push_back("rack");

    for (size_t i = 0; i < pack.modules.size(); ++i) {
        const auto& mod = pack.modules[i];
        const std::string base = sanitizeFsSegment(mod.meta.name.empty() ? ("Module_" + std::to_string(i + 1)) : mod.meta.name);
        const std::string fileName = base + ".plugmod";
        const auto modPath = destDir / fileName;
        if (!saveSingleModule(mod, modPath, errOut))
            return false;
        manifest.moduleFiles.push_back(fileName);
        outFiles.push_back(modPath);
    }

    if (!savePackManifest(manifest, destDir, errOut))
        return false;

    if (!pack.coverPngBase64.empty()) {
        const auto pngBytes = PackCoverArtGenerator::fromBase64(pack.coverPngBase64);
        if (!pngBytes.empty()) {
            std::ofstream coverOfs(destDir / "_cover.png", std::ios::binary | std::ios::trunc);
            if (coverOfs) {
                coverOfs.write(reinterpret_cast<const char*>(pngBytes.data()),
                               static_cast<std::streamsize>(pngBytes.size()));
            }
        }
    }
    return true;
}

std::filesystem::path ModulePackager::resolveModulePresetPath(
    const std::filesystem::path& libraryRoot,
    bool isFactory,
    const std::string& moduleTitle,
    const std::string& presetName)
{
    const std::string tier = isFactory ? "Factory" : "User";
    const std::string modDir = sanitizeFsSegment(moduleTitle);
    const std::string file = sanitizeFsSegment(presetName) + ".plugmprst";
    return libraryRoot / "Library" / "Modules" / "Presets" / tier / modDir / file;
}

std::vector<std::filesystem::path> ModulePackager::scanModulePresetsForTitle(
    const std::filesystem::path& libraryRoot,
    const std::string& moduleTitle)
{
    std::vector<std::filesystem::path> found;
    const std::string modDir = sanitizeFsSegment(moduleTitle);
    for (const bool fac : {false, true}) {
        const auto dir = libraryRoot / "Library" / "Modules" / "Presets" / (fac ? "Factory" : "User") / modDir;
        std::error_code ec;
        if (!std::filesystem::is_directory(dir, ec)) continue;
        for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
            if (entry.is_regular_file() && entry.path().extension() == ".plugmprst")
                found.push_back(entry.path());
        }
    }
    std::sort(found.begin(), found.end());
    return found;
}

} // namespace plugit::model
