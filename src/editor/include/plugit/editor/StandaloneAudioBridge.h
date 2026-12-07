#pragma once
#include <juce_audio_devices/juce_audio_devices.h>
#include <functional>

namespace plugit::editor {

/**
 * @brief Lightweight hook allowing PlugitStudio_Standalone to expose its live
 *        StandalonePluginHolder::deviceManager to plugit_editor without violating
 *        library link layering or requiring JUCE plugin client headers in tests.
 */
class StandaloneAudioBridge {
public:
    using ResolverFn = std::function<juce::AudioDeviceManager*()>;

    static void setDeviceManagerResolver(ResolverFn fn)
    {
        resolver() = std::move(fn);
    }

    [[nodiscard]] static juce::AudioDeviceManager* getDeviceManager()
    {
        auto& fn = resolver();
        return fn ? fn() : nullptr;
    }

private:
    static ResolverFn& resolver()
    {
        static ResolverFn fn;
        return fn;
    }
};

} // namespace plugit::editor
