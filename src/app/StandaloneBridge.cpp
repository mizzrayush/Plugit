#include <juce_audio_devices/juce_audio_devices.h>
#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_extra/juce_gui_extra.h>
#include <juce_audio_plugin_client/Standalone/juce_StandaloneFilterWindow.h>
#include "plugit/editor/StandaloneAudioBridge.h"
#include "plugit/runtime/PlugitAudioProcessor.h"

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

class PlugitStandaloneWindow final : public juce::StandaloneFilterWindow
{
public:
    PlugitStandaloneWindow(const juce::String& title,
                           juce::Colour backgroundColour,
                           std::unique_ptr<juce::StandalonePluginHolder> pluginHolderIn)
        : juce::StandaloneFilterWindow(title, backgroundColour, std::move(pluginHolderIn))
    {
    }

    void closeButtonPressed() override
    {
        juce::Component::SafePointer<PlugitStandaloneWindow> safeWin(this);
        plugit::editor::StandaloneAudioBridge::requestCloseWithConfirm([safeWin]() {
            if (safeWin != nullptr && safeWin->pluginHolder != nullptr)
                safeWin->pluginHolder->savePluginState();
            juce::JUCEApplicationBase::quit();
        });
    }
};

} // namespace

class PlugitStandaloneApp final : public juce::JUCEApplication
{
public:
    PlugitStandaloneApp()
    {
        juce::PropertiesFile::Options options;
        options.applicationName     = juce::CharPointer_UTF8(JucePlugin_Name);
        options.filenameSuffix      = ".settings";
        options.osxLibrarySubFolder = "Application Support";
       #if JUCE_LINUX || JUCE_BSD
        options.folderName          = "~/.config";
       #else
        options.folderName          = "";
       #endif
        appProperties.setStorageParameters(options);
    }

    const juce::String getApplicationName() override            { return juce::CharPointer_UTF8(JucePlugin_Name); }
    const juce::String getApplicationVersion() override         { return JucePlugin_VersionString; }
    bool moreThanOneInstanceAllowed() override                  { return true; }

    PlugitStandaloneWindow* createWindow()
    {
        if (juce::Desktop::getInstance().getDisplays().displays.isEmpty())
        {
            jassertfalse;
            return nullptr;
        }

        return new PlugitStandaloneWindow(
            getApplicationName(),
            juce::LookAndFeel::getDefaultLookAndFeel().findColour(juce::ResizableWindow::backgroundColourId),
            createPluginHolder());
    }

    std::unique_ptr<juce::StandalonePluginHolder> createPluginHolder()
    {
       #if (JUCE_ANDROID || JUCE_IOS) && ! JUCE_DONT_AUTO_OPEN_MIDI_DEVICES_ON_MOBILE
        constexpr bool autoOpenMidiDevices = true;
       #else
        constexpr bool autoOpenMidiDevices = false;
       #endif

       #ifdef JucePlugin_PreferredChannelConfigurations
        constexpr juce::StandalonePluginHolder::PluginInOuts channels[] { JucePlugin_PreferredChannelConfigurations };
        const juce::Array<juce::StandalonePluginHolder::PluginInOuts> channelConfig(channels, juce::numElementsInArray(channels));
       #else
        const juce::Array<juce::StandalonePluginHolder::PluginInOuts> channelConfig;
       #endif

        return std::make_unique<juce::StandalonePluginHolder>(
            appProperties.getUserSettings(),
            false,
            juce::String{},
            nullptr,
            channelConfig,
            autoOpenMidiDevices);
    }

    juce::StandalonePluginHolder* activePluginHolder() const noexcept
    {
        if (mainWindow != nullptr && mainWindow->getPluginHolder() != nullptr)
            return mainWindow->getPluginHolder();
        return pluginHolder.get();
    }

    void openPatchFromCommandLine(const juce::String& commandLine)
    {
        juce::String cleaned = commandLine.trim().unquoted();
        if (cleaned.isEmpty())
            return;
        const juce::File f(cleaned);
        if (!f.existsAsFile() || !f.hasFileExtension(".plugit"))
            return;
        auto* holder = activePluginHolder();
        if (holder == nullptr)
            return;
        if (auto* proc = dynamic_cast<plugit::runtime::PlugitAudioProcessor*>(holder->processor.get())) {
            juce::MessageManager::callAsync([proc, f]() {
                if (proc == nullptr) return;
                bool ok = false;
                {
                    std::lock_guard<std::mutex> lock(proc->modelMutex());
                    ok = proc->patchDocument().loadFromFile(f.getFullPathName().toStdString(), proc->registry());
                }
                if (ok) {
                    proc->recompileGraph();
                    std::function<void()> cb;
                    {
                        std::lock_guard<std::mutex> lock(proc->modelMutex());
                        cb = proc->onPatchReloaded;
                    }
                    if (cb) cb();
                }
            });
        }
    }

    void initialise(const juce::String& commandLine) override
    {
        mainWindow = juce::rawToUniquePtr(createWindow());
        if (mainWindow != nullptr)
        {
           #if JUCE_STANDALONE_FILTER_WINDOW_USE_KIOSK_MODE
            juce::Desktop::getInstance().setKioskModeComponent(mainWindow.get(), false);
           #endif
            mainWindow->setVisible(true);
        }
        else
        {
            pluginHolder = createPluginHolder();
        }
        openPatchFromCommandLine(commandLine);
    }

    void anotherInstanceStarted(const juce::String& commandLine) override
    {
        if (mainWindow != nullptr)
            mainWindow->toFront(true);
        openPatchFromCommandLine(commandLine);
    }

    void shutdown() override
    {
        pluginHolder = nullptr;
        mainWindow = nullptr;
        appProperties.saveIfNeeded();
    }

    void systemRequestedQuit() override
    {
        if (!forceQuitOnRetry_ && mainWindow != nullptr
            && juce::ModalComponentManager::getInstance()->getNumModalComponents() == 0)
        {
            mainWindow->closeButtonPressed();
            return;
        }

        if (pluginHolder != nullptr)
            pluginHolder->savePluginState();
        if (mainWindow != nullptr && mainWindow->pluginHolder != nullptr)
            mainWindow->pluginHolder->savePluginState();

        if (juce::ModalComponentManager::getInstance()->cancelAllModalComponents())
        {
            forceQuitOnRetry_ = true;
            juce::Timer::callAfterDelay(100, []() {
                if (auto* app = juce::JUCEApplicationBase::getInstance())
                    app->systemRequestedQuit();
            });
        }
        else
        {
            quit();
        }
    }

private:
    juce::ApplicationProperties appProperties;
    std::unique_ptr<PlugitStandaloneWindow> mainWindow;
    std::unique_ptr<juce::StandalonePluginHolder> pluginHolder;
    bool forceQuitOnRetry_ = false;
};

} // namespace plugit::app

JUCE_CREATE_APPLICATION_DEFINE(plugit::app::PlugitStandaloneApp)
