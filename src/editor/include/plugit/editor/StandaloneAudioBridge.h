#pragma once
#include <juce_audio_devices/juce_audio_devices.h>
#include <functional>

namespace plugit::editor {

/**
 * @brief Lightweight hook allowing PlugitStudio_Standalone to expose its live
 *        StandalonePluginHolder::deviceManager and close-confirmation guard to
 *        plugit_editor without violating library link layering or requiring JUCE
 *        plugin client headers in tests.
 */
class StandaloneAudioBridge {
public:
    using ResolverFn = std::function<juce::AudioDeviceManager*()>;
    using CloseConfirmFn = std::function<void(std::function<void()> proceedToClose)>;

    static void setDeviceManagerResolver(ResolverFn fn)
    {
        resolver() = std::move(fn);
    }

    [[nodiscard]] static juce::AudioDeviceManager* getDeviceManager()
    {
        auto& fn = resolver();
        return fn ? fn() : nullptr;
    }

    static void setCloseConfirmHandler(CloseConfirmFn fn)
    {
        closeConfirmHandler() = std::move(fn);
    }

    static void requestCloseWithConfirm(std::function<void()> proceedToClose)
    {
        auto& fn = closeConfirmHandler();
        if (fn)
            fn(std::move(proceedToClose));
        else if (proceedToClose)
            proceedToClose();
    }

private:
    static ResolverFn& resolver()
    {
        static ResolverFn fn;
        return fn;
    }

    static CloseConfirmFn& closeConfirmHandler()
    {
        static CloseConfirmFn fn;
        return fn;
    }
};

} // namespace plugit::editor
