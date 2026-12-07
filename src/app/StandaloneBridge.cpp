#include <juce_audio_devices/juce_audio_devices.h>
#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_plugin_client/Standalone/juce_StandaloneFilterWindow.h>
#include "plugit/editor/StandaloneAudioBridge.h"

namespace plugit::app {

namespace {
struct StandaloneBridgeRegistrar {
    StandaloneBridgeRegistrar()
    {
        plugit::editor::StandaloneAudioBridge::setDeviceManagerResolver([]() -> juce::AudioDeviceManager* {
            if (auto* holder = juce::StandalonePluginHolder::getInstance())
                return &holder->deviceManager;
            return nullptr;
        });
    }
};

const StandaloneBridgeRegistrar g_standaloneBridgeRegistrar;
} // namespace

} // namespace plugit::app
