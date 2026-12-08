#pragma once
#include "WorkerAudioLoop.h"
#include "plugit/core/host/OsSharedMemory.h"
#include "plugit/core/host/Vst3CatalogTypes.h"
#include "plugit/core/host/Vst3IpcProtocol.h"

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include <memory>
#include <string>

namespace plugit::host_worker {

class HostedEditorContainerWindow;

// Message-thread RPC dispatcher + heartbeat + parent watchdog inside PlugitHostWorker.
class WorkerControlServer final : private juce::Timer {
public:
    WorkerControlServer(plugit::core::host::SharedWorkerSessionMemory* shm,
                        WorkerAudioLoop* audioLoop,
                        uint32_t watchParentPid);
    ~WorkerControlServer() override;

    void start();
    void stop();

private:
    void timerCallback() override;
    void handleCommand(plugit::core::host::ControlCommandKind kind);
    bool loadPluginFromPath(const std::string& filePath, std::string& outMetadataJson, std::string& outError);
    void unloadPlugin();
    void openEditor(uint64_t parentHwnd);
    void closeEditor();
    std::string captureEditorThumbnailBase64();
    bool isParentAlive() const noexcept;

    plugit::core::host::SharedWorkerSessionMemory* shm_ = nullptr;
    WorkerAudioLoop* audioLoop_ = nullptr;
    uint32_t watchParentPid_ = 0;

    std::unique_ptr<juce::VST3PluginFormat> vst3Format_;
    std::shared_ptr<juce::AudioPluginInstance> plugin_;
    juce::PluginDescription currentDesc_;
    std::string currentPath_;
    std::unique_ptr<HostedEditorContainerWindow> editorWindow_;
    uint32_t lastHandledSeq_ = 0;
};

} // namespace plugit::host_worker
