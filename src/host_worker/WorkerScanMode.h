#pragma once
#include "plugit/core/host/Vst3CatalogTypes.h"
#include <juce_audio_processors/juce_audio_processors.h>
#include <string>

namespace plugit::host_worker {

// Populates full ScannedVst3Plugin metadata from a live JUCE AudioPluginInstance
// (shared between disposable --scan mode and runtime LoadPlugin response).
plugit::core::host::ScannedVst3Plugin extractMetadataFromInstance(
    const juce::PluginDescription& desc,
    juce::AudioPluginInstance& instance,
    const std::string& bundlePath);

// Executes disposable --scan probing inside crash/exception isolation and writes
// JSON metadata to outJsonPath (or stdout if outJsonPath is empty).
// Returns 0 on success, non-zero exit code on load failure or crash.
int runPluginScanMode(const std::string& vst3Path, const std::string& outJsonPath);

} // namespace plugit::host_worker
