#pragma once
#include "WorkerPlayHead.h"
#include "plugit/core/host/OsSharedMemory.h"
#include "plugit/core/host/Vst3IpcProtocol.h"

#include <atomic>
#include <juce_audio_processors/juce_audio_processors.h>
#include <mutex>
#include <thread>

namespace plugit::host_worker {

// Dedicated high-priority audio processing thread that wakes on reqSignal,
// processes SharedAudioBlock::inputAudio/MIDI/ParamDeltas through the hosted
// AudioPluginInstance, writes outputs & parameter readbacks, and pulses doneSignal.
class WorkerAudioLoop {
public:
    WorkerAudioLoop(plugit::core::host::SharedAudioBlock* audioBlock,
                    plugit::core::host::OsNamedSignal* reqSignal,
                    plugit::core::host::OsNamedSignal* doneSignal);
    ~WorkerAudioLoop();

    void start();
    void stop();

    void setPluginInstance(std::shared_ptr<juce::AudioPluginInstance> plugin,
                           double sampleRate,
                           int blockSize);
    void clearPluginInstance();
    void resetAudioState();

    [[nodiscard]] std::shared_ptr<juce::AudioPluginInstance> currentPlugin() const;

private:
    void threadEntry();
    void processOneBlock();

    plugit::core::host::SharedAudioBlock* audio_ = nullptr;
    plugit::core::host::OsNamedSignal* reqSignal_ = nullptr;
    plugit::core::host::OsNamedSignal* doneSignal_ = nullptr;

    mutable std::mutex pluginMutex_;
    std::shared_ptr<juce::AudioPluginInstance> plugin_;
    double sampleRate_ = 48000.0;
    int preparedBlockSize_ = 64;

    WorkerPlayHead playHead_;
    juce::AudioBuffer<float> scratchBuffer_;
    juce::AudioBuffer<float> dryBypassScratch_;
    juce::MidiBuffer midiBuffer_;
    double lastAppliedSampleRate_ = 0.0;
    int lastAppliedBlockSize_ = 0;
    int tailSilentBlocks_ = 0;
    bool tailAsleep_ = false;

    std::atomic<bool> running_{false};
    std::thread workerThread_;
};

} // namespace plugit::host_worker
