#include "plugit/model/FactoryLibraryInstaller.h"
#include "plugit/model/FactoryModuleLibrary6B.h"
#include "plugit/model/ModulePackager.h"
#include <fstream>
#include <mutex>
#include <sstream>

namespace plugit::model {
namespace {

std::mutex& installerMutex()
{
    static std::mutex m;
    return m;
}

std::filesystem::path stampFileFor(const std::filesystem::path& root)
{
    return root / ".plugit_factory_6d.stamp";
}

} // namespace

bool FactoryLibraryInstaller::isInstalledAndCurrent(const std::filesystem::path& modulesRootDir)
{
    std::error_code ec;
    const auto stamp = stampFileFor(modulesRootDir);
    if (!std::filesystem::exists(stamp, ec) || !std::filesystem::exists(modulesRootDir / "PlugitStudioProMaster.plugmodpack", ec))
        return false;
    std::ifstream ifs(stamp, std::ios::binary);
    std::string line;
    std::getline(ifs, line);
    while (!line.empty() && (line.back() == '\r' || line.back() == '\n'))
        line.pop_back();
    return line == kStampVersion;
}

bool FactoryLibraryInstaller::installIfNeeded(
    const std::filesystem::path& modulesRootDir,
    const nodes::NodeRegistry& registry,
    FactoryLibraryInstallReport* outReport,
    std::string* errOut,
    const std::filesystem::path& presetsRootDir)
{
    std::lock_guard<std::mutex> lock(installerMutex());
    if (isInstalledAndCurrent(modulesRootDir)) {
        if (outReport) {
            outReport->alreadyCurrent = true;
            outReport->packsWritten = FactoryModuleLibrary6B::allPacks().size();
            outReport->modulesWritten = FactoryModuleLibrary6B::allSpecs().size();
            outReport->presetsWritten = FactoryModuleLibrary6B::allSpecs().size() * 4u;
            outReport->coversWritten = FactoryModuleLibrary6B::allPacks().size();
        }
        return true;
    }
    std::error_code ec;
    const auto effectivePresetsDir = presetsRootDir.empty() ? modulesRootDir : presetsRootDir;
    if (!FactoryModuleLibrary6B::exportFactoryLibraryToDirectory(modulesRootDir, registry, errOut, effectivePresetsDir))
        return false;
    size_t plugmods = 0, presets = 0, covers = 0;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(modulesRootDir, ec)) {
        if (!entry.is_regular_file()) continue;
        const auto name = entry.path().filename().string();
        const auto ext = entry.path().extension().string();
        if (ext == ".plugmod") ++plugmods;
        else if (ext == ".plugmprst" && effectivePresetsDir == modulesRootDir) ++presets;
        else if (name == "_cover.png") ++covers;
    }
    if (effectivePresetsDir != modulesRootDir) {
        for (const auto& entry : std::filesystem::recursive_directory_iterator(effectivePresetsDir, ec)) {
            if (entry.is_regular_file() && entry.path().extension() == ".plugmprst")
                ++presets;
        }
    }
    std::ofstream ofs(stampFileFor(modulesRootDir), std::ios::binary | std::ios::trunc);
    if (!ofs) {
        if (errOut) *errOut = "Failed writing factory library stamp file";
        return false;
    }
    ofs << kStampVersion << "\n";
    if (outReport) {
        outReport->alreadyCurrent = false;
        outReport->packsWritten = FactoryModuleLibrary6B::allPacks().size();
        outReport->modulesWritten = plugmods;
        outReport->presetsWritten = presets;
        outReport->coversWritten = covers;
    }
    return true;
}

bool FactoryLibraryInstaller::forceReinstall(
    const std::filesystem::path& modulesRootDir,
    const nodes::NodeRegistry& registry,
    FactoryLibraryInstallReport* outReport,
    std::string* errOut,
    const std::filesystem::path& presetsRootDir)
{
    std::lock_guard<std::mutex> lock(installerMutex());
    const auto effectivePresetsDir = presetsRootDir.empty() ? modulesRootDir : presetsRootDir;
    if (!FactoryModuleLibrary6B::exportFactoryLibraryToDirectory(modulesRootDir, registry, errOut, effectivePresetsDir))
        return false;

    std::error_code ec;
    size_t plugmods = 0, presets = 0, covers = 0;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(modulesRootDir, ec)) {
        if (!entry.is_regular_file()) continue;
        const auto name = entry.path().filename().string();
        const auto ext = entry.path().extension().string();
        if (ext == ".plugmod") ++plugmods;
        else if (ext == ".plugmprst" && effectivePresetsDir == modulesRootDir) ++presets;
        else if (name == "_cover.png") ++covers;
    }
    if (effectivePresetsDir != modulesRootDir) {
        for (const auto& entry : std::filesystem::recursive_directory_iterator(effectivePresetsDir, ec)) {
            if (entry.is_regular_file() && entry.path().extension() == ".plugmprst")
                ++presets;
        }
    }

    std::ofstream ofs(stampFileFor(modulesRootDir), std::ios::binary | std::ios::trunc);
    if (!ofs) {
        if (errOut) *errOut = "Failed writing factory library stamp file";
        return false;
    }
    ofs << kStampVersion << "\n";

    if (outReport) {
        outReport->alreadyCurrent = false;
        outReport->packsWritten = FactoryModuleLibrary6B::allPacks().size();
        outReport->modulesWritten = plugmods;
        outReport->presetsWritten = presets;
        outReport->coversWritten = covers;
    }
    return true;
}

} // namespace plugit::model
