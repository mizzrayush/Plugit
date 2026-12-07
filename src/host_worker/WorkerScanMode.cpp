#include "WorkerScanMode.h"
#include "plugit/core/host/Vst3IpcProtocol.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace plugit::host_worker {

using namespace plugit::core::host;

ScannedVst3Plugin extractMetadataFromInstance(
    const juce::PluginDescription& desc,
    juce::AudioPluginInstance& instance,
    const std::string& bundlePath)
{
    ScannedVst3Plugin pl;
    pl.pluginUid = !desc.createIdentifierString().isEmpty()
                       ? desc.createIdentifierString().toStdString()
                       : bundlePath;
    pl.name = desc.name.isNotEmpty() ? desc.name.toStdString()
                                     : std::filesystem::path(bundlePath).stem().string();
    pl.manufacturer = desc.manufacturerName.toStdString();
    pl.category = desc.category.toStdString();
    pl.version = desc.version.toStdString();
    pl.filePath = bundlePath;

    std::error_code ec;
    const auto fspath = std::filesystem::path(bundlePath);
    if (std::filesystem::exists(fspath, ec)) {
        const auto mtime = std::filesystem::last_write_time(fspath, ec);
        if (!ec) {
            const auto secs = std::chrono::duration_cast<std::chrono::seconds>(
                mtime.time_since_epoch()).count();
            pl.fileMtimeUnixSec = static_cast<int64_t>(secs);
        }
        if (std::filesystem::is_regular_file(fspath, ec)) {
            pl.fileSizeBytes = static_cast<int64_t>(std::filesystem::file_size(fspath, ec));
        }
    }

    pl.isInstrument = desc.isInstrument;
    pl.acceptsMidi = instance.acceptsMidi();
    pl.producesMidi = instance.producesMidi();
    pl.hasEditor = instance.hasEditor();
    pl.numInputChannels = instance.getTotalNumInputChannels();
    pl.numOutputChannels = instance.getTotalNumOutputChannels();
    pl.initialLatencySamples = instance.getLatencySamples();

    for (int i = 0; i < instance.getBusCount(true); ++i) {
        if (auto* bus = instance.getBus(true, i)) {
            HostedBusLayout b;
            b.name = bus->getName().toStdString();
            b.numChannels = bus->getNumberOfChannels();
            b.isInput = true;
            b.isMain = bus->isMain();
            pl.buses.push_back(std::move(b));
        }
    }
    for (int i = 0; i < instance.getBusCount(false); ++i) {
        if (auto* bus = instance.getBus(false, i)) {
            HostedBusLayout b;
            b.name = bus->getName().toStdString();
            b.numChannels = bus->getNumberOfChannels();
            b.isInput = false;
            b.isMain = bus->isMain();
            pl.buses.push_back(std::move(b));
        }
    }

    const auto& params = instance.getParameters();
    for (int i = 0; i < params.size(); ++i) {
        auto* p = params[i];
        if (!p) continue;
        HostedParamDescriptor pd;
        pd.index = static_cast<uint32_t>(i);
        pd.stableId = static_cast<uint32_t>(p->getParameterIndex());
        pd.name = p->getName(64).toStdString();
        pd.label = p->getLabel().toStdString();
        pd.defaultNormalized = p->getDefaultValue();
        pd.currentNormalized = p->getValue();
        pd.numSteps = p->getNumSteps();
        pd.isDiscrete = p->isDiscrete();
        pd.isBoolean = p->isBoolean();
        pd.isAutomatable = p->isAutomatable();
        // VST3 read-only parameters expose kIsReadOnly -> JUCE maps !isAutomatable && meta / output category,
        // and Plugit plugins may also mark ReadOnly / PeakOut parameters explicitly as meta or non-automatable.
        pd.isReadOnly = !p->isAutomatable() || p->isMetaParameter()
                        || p->getCategory() == juce::AudioProcessorParameter::otherMeter;
        pl.parameters.push_back(std::move(pd));
    }

    const int numPrograms = instance.getNumPrograms();
    for (int i = 0; i < numPrograms && i < static_cast<int>(kVst3MaxPrograms); ++i) {
        HostedProgramInfo pr;
        pr.index = i;
        pr.name = instance.getProgramName(i).toStdString();
        pl.programs.push_back(std::move(pr));
    }
    if (pl.programs.empty()) {
        pl.programs.push_back(HostedProgramInfo{0, "Default"});
    }

    return pl;
}

namespace {
int runScanImpl(const std::string& vst3Path, const std::string& outJsonPath, std::string& outErr)
{
    juce::AudioPluginFormatManager mgr;
    mgr.addFormat(std::make_unique<juce::VST3PluginFormat>());
    auto* format = mgr.getFormat(0);

    juce::OwnedArray<juce::PluginDescription> descriptions;
    format->findAllTypesForFile(descriptions, juce::String(vst3Path));

    if (descriptions.isEmpty()) {
        outErr = "No VST3 plugin class found in bundle: " + vst3Path;
        return 2;
    }

    std::vector<ScannedVst3Plugin> scannedList;
    for (int idx = 0; idx < descriptions.size(); ++idx) {
        juce::String loadError;
        const auto* desc = descriptions[idx];
        auto instance = mgr.createPluginInstance(*desc, 48000.0, 64, loadError);
        if (!instance) {
            if (idx == 0 && descriptions.size() == 1) {
                outErr = "createPluginInstance failed: " + loadError.toStdString();
                return 3;
            }
            continue;
        }
        instance->enableAllBuses();
        instance->prepareToPlay(48000.0, 64);
        scannedList.push_back(extractMetadataFromInstance(*desc, *instance, vst3Path));
        instance->releaseResources();
        instance.reset();
    }
    if (scannedList.empty()) {
        outErr = "createPluginInstance failed for all classes in bundle: " + vst3Path;
        return 3;
    }

    const std::string jsonOut = (scannedList.size() == 1)
        ? Vst3CatalogStore::serializePluginMetadataJson(scannedList.front())
        : Vst3CatalogStore::serializePluginListJson(scannedList);

    if (!outJsonPath.empty()) {
        std::ofstream f(outJsonPath, std::ios::binary | std::ios::trunc);
        if (!f.is_open()) {
            outErr = "Failed to open scan output file: " + outJsonPath;
            return 4;
        }
        f.write(jsonOut.data(), static_cast<std::streamsize>(jsonOut.size()));
    } else {
        std::cout << jsonOut << std::endl;
    }
    return 0;
}

#ifdef _WIN32
int runScanSehProtected(const std::string& vst3Path, const std::string& outJsonPath, std::string& outErr, unsigned long& outSehCode)
{
    outSehCode = 0;
    __try {
        return runScanImpl(vst3Path, outJsonPath, outErr);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        outSehCode = GetExceptionCode();
        return 100;
    }
}
#endif
} // namespace

int runPluginScanMode(const std::string& vst3Path, const std::string& outJsonPath)
{
    std::string errMsg;
#ifdef _WIN32
    unsigned long sehCode = 0;
    const int rc = runScanSehProtected(vst3Path, outJsonPath, errMsg, sehCode);
    if (rc == 100) {
        std::cerr << "VST3 scan caught native exception 0x" << std::hex << sehCode
                  << " while probing: " << vst3Path << std::endl;
        return 100;
    }
#else
    const int rc = runScanImpl(vst3Path, outJsonPath, errMsg);
#endif
    if (rc != 0 && !errMsg.empty()) {
        std::cerr << errMsg << std::endl;
    }
    return rc;
}

} // namespace plugit::host_worker
