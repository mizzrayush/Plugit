#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include <clap-juce-extensions/clap-juce-extensions.h>
#include "plugit/core/BusBank.h"
#include "plugit/core/ClapPolyModState.h"
#include "plugit/core/EpochReclaimer.h"
#include "plugit/core/SignalTypes.h"
#include "plugit/core/UmpCodec.h"
#include "plugit/core/VisualTelemetry.h"
#include "plugit/core/dsp/Oversampler.h"
#include "plugit/model/PatchDocument.h"
#include "plugit/nodes/NodeRegistry.h"
#include "plugit/runtime/JoltPhysicsWorld.h"
#include "plugit/runtime/MidiLearnTable.h"
#include "plugit/runtime/PlugitAraSession.h"
#include "plugit/runtime/RuntimeParamUndoStack.h"
#include "plugit/runtime/SpatialAudioEngine.h"
#include <array>
#include <atomic>
#include <filesystem>
#include <mutex>
#include <vector>

namespace plugit::runtime {
class LiveSceneRuntime;
class Vst3WorkerSupervisor;
class Vst3PluginScanner;

struct RuntimeConfig {
    juce::String pluginName{"Plugit"};
    bool isSynth{true};
    bool acceptsMidi{true};
    bool producesMidi{true};
    bool isMidiEffect{false};
    bool useStudio128Slots{true};
    juce::String companyName{"Plugit"};
    int auxOutputBusCount{0};
    bool auxOutputStereoFallback{true};
    bool supportsMidi2{false};
    std::string runtimeAssetPolicy{"embed"};
    int realtimeOversampling{1};
    int offlineOversampling{1};
    bool exposeHqOversamplingHeader{false};
    bool enableNetworking{false};
    model::LicensingUiConfig licensingUi{};
};

// Lock-free SPSC ring buffer for injecting UI keyboard MIDI into processBlock().
class EditorMidiFifo {
public:
    static constexpr int kCapacity = 256;

    void push(uint8_t status, uint8_t data1, uint8_t data2) noexcept
    {
        const auto scope = fifo_.write(1);
        if (scope.blockSize1 > 0) {
            buffer_[static_cast<size_t>(scope.startIndex1)] = core::MidiEvent{status, data1, data2, 0};
        }
    }

    size_t drain(std::vector<core::MidiEvent>& dest, size_t maxEvents) noexcept
    {
        const int ready = fifo_.getNumReady();
        if (ready <= 0)
            return 0;
        const int toRead = std::min(ready, static_cast<int>(maxEvents));
        const auto scope = fifo_.read(toRead);
        size_t copied = 0;
        for (int i = 0; i < scope.blockSize1; ++i)
            dest.push_back(buffer_[static_cast<size_t>(scope.startIndex1 + i)]);
        copied += static_cast<size_t>(scope.blockSize1);
        for (int i = 0; i < scope.blockSize2; ++i)
            dest.push_back(buffer_[static_cast<size_t>(scope.startIndex2 + i)]);
        copied += static_cast<size_t>(scope.blockSize2);
        return copied;
    }

private:
    juce::AbstractFifo fifo_{kCapacity};
    std::array<core::MidiEvent, kCapacity> buffer_{};
};

// Lock-free SPSC stereo ring buffer for non-blocking Sample Preview & Node Help audition mixing.
class PreviewAudioFifo {
public:
    static constexpr int kCapacity = 16384;

    PreviewAudioFifo()
        : left_(static_cast<size_t>(kCapacity), 0.0f)
        , right_(static_cast<size_t>(kCapacity), 0.0f)
    {}

    int push(const float* left, const float* right, int numSamples) noexcept
    {
        if (left == nullptr || numSamples <= 0)
            return 0;
        const int freeSpace = fifo_.getFreeSpace();
        const int toWrite = std::min(numSamples, freeSpace);
        if (toWrite <= 0)
            return 0;
        const float* srcR = (right != nullptr) ? right : left;
        const auto scope = fifo_.write(toWrite);
        for (int i = 0; i < scope.blockSize1; ++i) {
            const size_t dst = static_cast<size_t>(scope.startIndex1 + i);
            left_[dst] = left[i];
            right_[dst] = srcR[i];
        }
        for (int i = 0; i < scope.blockSize2; ++i) {
            const size_t dst = static_cast<size_t>(scope.startIndex2 + i);
            const int srcIdx = scope.blockSize1 + i;
            left_[dst] = left[srcIdx];
            right_[dst] = srcR[srcIdx];
        }
        return scope.blockSize1 + scope.blockSize2;
    }

    [[nodiscard]] int availableWrite() const noexcept { return fifo_.getFreeSpace(); }

    void requestFlush() noexcept { flushRequested_.store(true, std::memory_order_release); }

    void mixInto(float* outL, float* outR, size_t numSamples, float gain) noexcept
    {
        if (flushRequested_.exchange(false, std::memory_order_acquire)) {
            const int readyAll = fifo_.getNumReady();
            if (readyAll > 0)
                fifo_.finishedRead(readyAll);
            return;
        }
        const int ready = fifo_.getNumReady();
        if (ready <= 0 || numSamples == 0)
            return;
        const int toRead = std::min(ready, static_cast<int>(numSamples));
        const auto scope = fifo_.read(toRead);
        if (outL != nullptr) {
            for (int i = 0; i < scope.blockSize1; ++i)
                outL[i] += left_[static_cast<size_t>(scope.startIndex1 + i)] * gain;
            for (int i = 0; i < scope.blockSize2; ++i)
                outL[scope.blockSize1 + i] += left_[static_cast<size_t>(scope.startIndex2 + i)] * gain;
        }
        if (outR != nullptr) {
            for (int i = 0; i < scope.blockSize1; ++i)
                outR[i] += right_[static_cast<size_t>(scope.startIndex1 + i)] * gain;
            for (int i = 0; i < scope.blockSize2; ++i)
                outR[scope.blockSize1 + i] += right_[static_cast<size_t>(scope.startIndex2 + i)] * gain;
        }
    }

private:
    juce::AbstractFifo fifo_{kCapacity};
    std::vector<float> left_;
    std::vector<float> right_;
    std::atomic<bool> flushRequested_{false};
};

// Lock-free fixed ring capturing recent hardware/DAW NoteOn & NoteOff events for MidiDragExporter.
struct CapturedMidiEvent {
    uint8_t status = 0;
    uint8_t data1 = 0;
    uint8_t data2 = 0;
    uint64_t samplePos = 0;
};

class CapturedMidiRing {
public:
    static constexpr size_t kCapacity = 128;

    void push(uint8_t status, uint8_t d1, uint8_t d2, uint64_t pos) noexcept
    {
        const uint64_t w = writeIndex_.load(std::memory_order_relaxed);
        ring_[w % kCapacity] = CapturedMidiEvent{status, d1, d2, pos};
        writeIndex_.store(w + 1, std::memory_order_release);
    }

    [[nodiscard]] size_t count() const noexcept
    {
        return static_cast<size_t>(std::min<uint64_t>(writeIndex_.load(std::memory_order_acquire), kCapacity));
    }

    [[nodiscard]] std::vector<CapturedMidiEvent> snapshot() const
    {
        const uint64_t total = writeIndex_.load(std::memory_order_acquire);
        const size_t n = static_cast<size_t>(std::min<uint64_t>(total, kCapacity));
        std::vector<CapturedMidiEvent> out;
        out.reserve(n);
        const uint64_t start = total - n;
        for (uint64_t i = start; i < total; ++i)
            out.push_back(ring_[i % kCapacity]);
        return out;
    }

private:
    std::array<CapturedMidiEvent, kCapacity> ring_{};
    std::atomic<uint64_t> writeIndex_{0};
};

class PlugitAudioProcessor : public juce::AudioProcessor,
                             public clap_juce_extensions::clap_juce_audio_processor_capabilities,
                             private juce::Timer {
public:
    explicit PlugitAudioProcessor(RuntimeConfig config = {});
    ~PlugitAudioProcessor() override;

    void prepareToPlay(double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    void setNonRealtime(bool isNonRealtime) noexcept override;
    bool isBusesLayoutSupported(const BusesLayout& layouts) const override;
    void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) noexcept override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return config_.pluginName; }
    bool acceptsMidi() const override { return config_.acceptsMidi; }
    bool producesMidi() const override { return config_.producesMidi; }
    bool isMidiEffect() const override { return config_.isMidiEffect; }
    double getTailLengthSeconds() const override { return 0.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return {}; }
    void changeProgramName(int, const juce::String&) override {}

    void getStateInformation(juce::MemoryBlock& destData) override;
    void setStateInformation(const void* data, int sizeInBytes) override;

    // Phase 7 Section O (7.201-7.205): CLAP Voice Info, Note Expressions & Poly-Mod Hooks
    bool supportsVoiceInfo() override;
    bool voiceInfoGet(clap_voice_info* info) override;
    bool supportsNoteExpressions() override { return config_.isSynth; }
    bool supportsDirectEvent(uint16_t space_id, uint16_t type) override;
    void handleDirectEvent(const clap_event_header_t* event, int sampleOffset) override;
    bool supportsOutboundEvents() override { return config_.isSynth || config_.producesMidi; }
    void addOutboundEventsToQueue(const clap_output_events* out_events,
                                  const juce::MidiBuffer& midiBuffer,
                                  int sampleOffset) override;
    [[nodiscard]] core::ClapPolyModTable& clapPolyModTable() noexcept { return *polyModTable_; }
    [[nodiscard]] const core::ClapPolyModTable& clapPolyModTable() const noexcept { return *polyModTable_; }

    // Thread-safe model access & live graph recompilation (non-audio threads)
    [[nodiscard]] nodes::NodeRegistry& registry() noexcept { return registry_; }
    [[nodiscard]] const nodes::NodeRegistry& registry() const noexcept { return registry_; }
    [[nodiscard]] model::PatchDocument& patchDocument() noexcept { return patchDoc_; }
    [[nodiscard]] std::mutex& modelMutex() noexcept { return modelMutex_; }

    void recompileGraph();
    void syncRuntimeFileLinks();
    void pushEditorMidi(uint8_t status, uint8_t data1, uint8_t data2) noexcept;
    size_t drainEditorMidiForTest(std::vector<core::MidiEvent>& dest, size_t maxEvents = core::kMaxEventsPerSubBlock) noexcept
    {
        return editorMidiFifo_.drain(dest, maxEvents);
    }
    int pushPreviewAudio(const float* left, const float* right, int numSamples) noexcept;
    [[nodiscard]] int previewAudioFreeSpace() const noexcept { return previewAudioFifo_.availableWrite(); }
    void clearPreviewAudio() noexcept { previewAudioFifo_.requestFlush(); }
    void setPreviewGain(float gain) noexcept { previewGain_.store(std::clamp(gain, 0.0f, 2.0f), std::memory_order_relaxed); }
    [[nodiscard]] float previewGain() const noexcept { return previewGain_.load(std::memory_order_relaxed); }
    void setMasterVolume(float vol) noexcept { masterVolume_.store(std::clamp(vol, 0.0f, 2.0f), std::memory_order_relaxed); }
    [[nodiscard]] float masterVolume() const noexcept { return masterVolume_.load(std::memory_order_relaxed); }
    void setSoftSafetyLimiterEnabled(bool enabled) noexcept { softSafetyLimiterEnabled_.store(enabled, std::memory_order_relaxed); }
    [[nodiscard]] bool softSafetyLimiterEnabled() const noexcept { return softSafetyLimiterEnabled_.load(std::memory_order_relaxed); }
    [[nodiscard]] size_t capturedMidiCount() const noexcept { return capturedMidiRing_.count(); }
    [[nodiscard]] std::vector<CapturedMidiEvent> snapshotCapturedMidi() const { return capturedMidiRing_.snapshot(); }
    void beginWidgetParamGesture(const model::ParameterBindingModel& binding);
    void setWidgetParamValueDuringGesture(const model::ParameterBindingModel& binding, float plainValue);
    void endWidgetParamGesture(const model::ParameterBindingModel& binding);
    void applyWidgetParamChange(const model::ParameterBindingModel& binding, float plainValue);
    [[nodiscard]] virtual int32_t resolveSlotForBinding(const model::ParameterBindingModel& binding) const noexcept;

    // Phase 7 (7.38 / 7.40): the compiled factory bank of an exported plugin.
    // Studio builds return an empty list and fall back to the built-in patches.
    struct RuntimeFactoryPreset {
        std::string id;
        std::string name;
        std::string category;
        std::string author;
    };
    [[nodiscard]] virtual std::vector<RuntimeFactoryPreset> runtimeFactoryPresets() const;
    // Name shown in the PresetManager / plugin header. An exported plugin
    // returns empty once the user moves a parameter away from the preset
    // (7.42).
    // Callers hold modelMutex_ (paint path) or run on the message thread, so
    // this must stay lock-free.
    [[nodiscard]] virtual std::string activeFactoryPresetName() const
    {
        return patchDoc_.scene().activeDevicePresetName;
    }
    [[nodiscard]] virtual int defaultRuntimeFactoryPresetIndex() const noexcept { return -1; }
    virtual bool applyRuntimeFactoryPreset(const std::string& presetId);
    [[nodiscard]] const RuntimeConfig& runtimeConfig() const noexcept { return config_; }
    [[nodiscard]] const std::vector<juce::AudioParameterFloat*>& runtimeParamsList() const noexcept { return registeredParams_; }
    void triggerParamResync() noexcept { paramSyncGen_.fetch_add(1, std::memory_order_release); }

    // Phase 7 Section I (7.145-7.151): Unified preset stepping, A/B compare, runtime Undo & MIDI Learn
    struct UnifiedPresetRef {
        bool isFactory = false;
        std::string idOrPath;
        std::string name;
        std::string category;
        bool favorite = false;
    };
    [[nodiscard]] std::filesystem::path defaultUserPresetDir() const;
    void setUserPresetDirOverride(std::filesystem::path dir) { userPresetDirOverride_ = std::move(dir); }
    [[nodiscard]] std::filesystem::path resolvedUserPresetDir() const;
    [[nodiscard]] std::vector<UnifiedPresetRef> listUnifiedPresets() const;
    bool applyUnifiedPreset(const UnifiedPresetRef& ref);
    bool stepUnifiedPreset(int delta);

    [[nodiscard]] RuntimeControlSnapshot captureRuntimeSnapshot();
    void applyRuntimeSnapshot(const RuntimeControlSnapshot& snap, const char* activePresetNameOverride = nullptr);
    [[nodiscard]] int activeCompareSlot() const noexcept { return activeCompareSlot_; }
    void toggleABCompare();
    void copyActiveCompareToOther();

    [[nodiscard]] RuntimeParamUndoStack& paramUndoStack() noexcept { return paramUndoStack_; }
    bool undoRuntimeParam();
    bool redoRuntimeParam();

    void armMidiLearn(int32_t paramSlot) noexcept { midiLearnTargetSlot_ = paramSlot; midiLearn_.armLearn(paramSlot); }
    void cancelMidiLearn() noexcept { midiLearnTargetSlot_ = -1; midiLearn_.cancelLearn(); }
    [[nodiscard]] int32_t midiLearnArmedSlot() const noexcept { return midiLearn_.armedParamSlot(); }
    void clearMidiLearnForSlot(int32_t paramSlot) noexcept { midiLearn_.clearForSlot(paramSlot); }
    bool addMidiCcMapping(const MidiCcMapping& m) noexcept { return midiLearn_.addOrReplaceMapping(m); }
    [[nodiscard]] std::vector<MidiCcMapping> listMidiCcMappings() const { return midiLearn_.snapshot(); }
    [[nodiscard]] bool hasMidiCcMappingForSlot(int32_t paramSlot) const noexcept { return midiLearn_.hasMappingForSlot(paramSlot); }
    [[nodiscard]] int midiCcForSlot(int32_t paramSlot) const noexcept { return midiLearn_.findCcForSlot(paramSlot); }
    void pollMidiLearnUpdates();

    // Phase 7 Section J (7.157-7.161): Aux stereo output bus telemetry
    [[nodiscard]] int auxOutputBusCount() const noexcept { return std::clamp(config_.auxOutputBusCount, 0, static_cast<int>(core::kMaxAuxOutputBuses)); }
    [[nodiscard]] float auxBusPeakLeft(size_t auxIdx) const noexcept;
    [[nodiscard]] float auxBusPeakRight(size_t auxIdx) const noexcept;
    [[nodiscard]] std::span<const core::UmpPacket> lastBlockUmpPackets() const noexcept
    {
        return {blockUmpScratch_.data(), blockUmpCount_};
    }

    [[nodiscard]] float getSlotNormalizedValue(int32_t slotIndex) const noexcept;
    [[nodiscard]] float masterPeakLeft() const noexcept { return masterPeakL_.load(std::memory_order_relaxed); }
    [[nodiscard]] float masterPeakRight() const noexcept { return masterPeakR_.load(std::memory_order_relaxed); }
    [[nodiscard]] float audioCpuPercent() const noexcept { return audioCpuPercent_.load(std::memory_order_relaxed); }
    [[nodiscard]] double currentSampleRateHz() const noexcept { return currentSampleRate_; }
    [[nodiscard]] double liveBpm() const noexcept { return liveBpm_.load(std::memory_order_relaxed); }
    [[nodiscard]] double liveBeat() const noexcept { return liveBeat_.load(std::memory_order_relaxed); }
    [[nodiscard]] bool livePlaying() const noexcept { return livePlaying_.load(std::memory_order_relaxed); }
    void setStandalonePlaying(bool p) noexcept { standalonePlaying_.store(p, std::memory_order_relaxed); }
    [[nodiscard]] bool standalonePlaying() const noexcept { return standalonePlaying_.load(std::memory_order_relaxed); }
    void setAudioProcessingEnabled(bool enabled) noexcept
    {
        const bool prev = audioProcessingEnabled_.exchange(enabled, std::memory_order_release);
        if (!enabled || !prev)
            pendingDspReset_.store(true, std::memory_order_release);
    }
    [[nodiscard]] bool audioProcessingEnabled() const noexcept { return audioProcessingEnabled_.load(std::memory_order_acquire); }

    // Section K (7.165 / 7.167): Graph-level 1x/2x/4x/8x HQ oversampling + IIR/FIR modes
    static int clampOversampleFactor(int factor) noexcept
    {
        return static_cast<int>(core::dsp::StereoOversampler::clampFactor(factor));
    }
    void setRealtimeOversampling(int factor);
    [[nodiscard]] int realtimeOversampling() const noexcept { return realtimeOsFactor_.load(std::memory_order_relaxed); }
    void setOfflineOversampling(int factor);
    [[nodiscard]] int offlineOversampling() const noexcept { return offlineOsFactor_.load(std::memory_order_relaxed); }
    void setOversampleFilterMode(core::dsp::OversampleFilterMode mode);
    [[nodiscard]] core::dsp::OversampleFilterMode oversampleFilterMode() const noexcept
    {
        return osFilterMode_.load(std::memory_order_acquire);
    }
    [[nodiscard]] int effectiveOversamplingFactor() const noexcept;
    [[nodiscard]] uint32_t reportedLatencySamples() const noexcept { return reportedLatencySamples_.load(std::memory_order_relaxed); }
    [[nodiscard]] bool findNodeLatency(uint64_t nodeId, core::CompiledExecutionTape::NodeLatencyInfo& out) const;

    struct ProbeReadout {
        bool active = false;
        core::SignalType type = core::SignalType::Audio;
        float instantValue = 0.0f;
        float rmsValue = 0.0f;
        int eventCount = 0;
    };
    void setProbeTarget(uint64_t nodeId, uint32_t portIndex, bool isOutput) noexcept;
    void clearProbeTarget() noexcept;
    [[nodiscard]] ProbeReadout getProbeReadout() const noexcept;
    void readVisualTelemetry(core::VisualTelemetryFrame& out) const noexcept { visualTelemetry_.readLatest(out); }

    [[nodiscard]] JoltPhysicsWorld& physicsWorld() noexcept { return physicsWorld_; }
    [[nodiscard]] const JoltPhysicsWorld& physicsWorld() const noexcept { return physicsWorld_; }
    [[nodiscard]] SpatialAudioEngine& spatialAudioEngine() noexcept { return spatialAudioEngine_; }
    [[nodiscard]] const SpatialAudioEngine& spatialAudioEngine() const noexcept { return spatialAudioEngine_; }
    [[nodiscard]] PlugitAraSession& araSession() noexcept { return araSession_; }
    [[nodiscard]] const PlugitAraSession& araSession() const noexcept { return araSession_; }
    [[nodiscard]] LiveSceneRuntime& liveSceneRuntime() noexcept { return *liveSceneRuntime_; }
    [[nodiscard]] const LiveSceneRuntime& liveSceneRuntime() const noexcept { return *liveSceneRuntime_; }
    [[nodiscard]] Vst3WorkerSupervisor* vst3Supervisor() noexcept { return vst3Supervisor_.get(); }
    [[nodiscard]] const Vst3WorkerSupervisor* vst3Supervisor() const noexcept { return vst3Supervisor_.get(); }
    [[nodiscard]] Vst3PluginScanner* vst3Scanner() noexcept { return vst3Scanner_.get(); }
    [[nodiscard]] const Vst3PluginScanner* vst3Scanner() const noexcept { return vst3Scanner_.get(); }

    // Optional callback invoked asynchronously on Message Thread when state reloads externally
    std::function<void()> onPatchReloaded;

protected:
    void registerRuntimeParameter(juce::AudioParameterFloat* param);
    virtual void syncRegisteredParametersFromPatch();
    virtual void flushRegisteredParametersToPatch();
    virtual void appendCustomTapeBindings(core::CompiledExecutionTape& tape);

    nodes::NodeRegistry registry_;
    model::PatchDocument patchDoc_;
    mutable std::mutex modelMutex_;
    std::vector<juce::AudioParameterFloat*> registeredParams_;
    std::vector<float> lastAppliedSlotValues_;

private:
    static BusesProperties makeBusesProperties(const RuntimeConfig& cfg);
    void timerCallback() override;
    void syncDawParameters(const core::CompiledExecutionTape& tape) noexcept;

    RuntimeConfig config_;
    JoltPhysicsWorld physicsWorld_;
    SpatialAudioEngine spatialAudioEngine_;
    std::unique_ptr<LiveSceneRuntime> liveSceneRuntime_;
    std::unique_ptr<core::BusBank> globalBusBank_;
    std::unique_ptr<Vst3WorkerSupervisor> vst3Supervisor_;
    std::unique_ptr<Vst3PluginScanner> vst3Scanner_;
    std::atomic<bool> pendingVst3Recompile_{false};
    core::EpochReclaimer reclaimer_;
    EditorMidiFifo editorMidiFifo_;
    PreviewAudioFifo previewAudioFifo_;
    CapturedMidiRing capturedMidiRing_;
    std::atomic<float> previewGain_{0.8f};
    std::atomic<float> masterVolume_{1.0f};

    std::atomic<uint64_t> paramSyncGen_{1};
    uint64_t lastSeenParamSyncGen_{0};

    // Pre-allocated audio-thread scratch buffers (never resized in processBlock)
    std::vector<core::MidiEvent> subBlockMidiScratch_;
    std::array<core::MidiEvent, core::kMaxEventsPerSubBlock> subBlockMidiOutScratch_{};
    uint32_t subBlockMidiOutCount_ = 0;
    std::array<core::MidiEvent, 512> blockMidiOutScratch_{};
    size_t blockMidiOutCount_ = 0;
    std::array<core::UmpPacket, 256> subBlockUmpScratch_{};
    uint32_t subBlockUmpCount_ = 0;
    std::array<core::UmpPacket, 512> blockUmpScratch_{};
    std::atomic<size_t> blockUmpCount_{0};
    juce::MidiBuffer midiOutSwap_;
    struct OversampleAuxScratch {
        std::array<core::dsp::StereoOversampler, core::kMaxAuxOutputBuses> decimators;
        std::array<std::array<float, core::kSubBlockSize * 8>, core::kMaxAuxOutputBuses> accumL{};
        std::array<std::array<float, core::kSubBlockSize * 8>, core::kMaxAuxOutputBuses> accumR{};
        std::array<std::array<float, core::kSubBlockSize>, core::kMaxAuxOutputBuses> chunkL{};
        std::array<std::array<float, core::kSubBlockSize>, core::kMaxAuxOutputBuses> chunkR{};
    };

    std::array<float, core::kSubBlockSize> subBlockAudioOutL_{};
    std::array<float, core::kSubBlockSize> subBlockAudioOutR_{};
    std::array<float, core::kSubBlockSize> osInL_{};
    std::array<float, core::kSubBlockSize> osInR_{};
    std::array<std::array<float, core::kSubBlockSize>, 4> osSidechainInL_{};
    std::array<std::array<float, core::kSubBlockSize>, 4> osSidechainInR_{};
    std::array<std::array<float, core::kSubBlockSize>, core::kMaxMainAudioChannels - 2> osExtraIn_{};
    std::array<float, core::kSubBlockSize> osChunkOutL_{};
    std::array<float, core::kSubBlockSize> osChunkOutR_{};
    std::unique_ptr<OversampleAuxScratch> auxOversampleScratch_;
    std::vector<core::MidiEvent> osMidiScratch_;
    core::dsp::StereoOversampler graphOversampler_;
    std::atomic<int> realtimeOsFactor_{1};
    std::atomic<int> offlineOsFactor_{1};
    std::atomic<bool> pendingNonRealtimeRecompile_{false};
    std::atomic<bool> softSafetyLimiterEnabled_{true};
    std::atomic<core::dsp::OversampleFilterMode> osFilterMode_{core::dsp::OversampleFilterMode::MinimumPhaseIIR};
    std::array<std::array<float, core::kSubBlockSize>, core::kMaxMainAudioChannels - 2> subBlockAudioOutExtra_{};
    std::array<std::array<float, core::kSubBlockSize>, core::kMaxAuxOutputBuses> subBlockAuxOutL_{};
    std::array<std::array<float, core::kSubBlockSize>, core::kMaxAuxOutputBuses> subBlockAuxOutR_{};
    std::array<std::atomic<float>, core::kMaxAuxOutputBuses> auxBusPeakL_{};
    std::array<std::atomic<float>, core::kMaxAuxOutputBuses> auxBusPeakR_{};

    std::filesystem::path userPresetDirOverride_;
    PlugitAraSession araSession_;
    RuntimeParamUndoStack paramUndoStack_;
    std::array<RuntimeControlSnapshot, 2> abCompareSlots_{};
    int activeCompareSlot_ = 0;
    MidiLearnTable midiLearn_;
    int32_t midiLearnTargetSlot_ = -1;

    std::atomic<double> currentSampleRate_{48000.0};
    double fallbackBeatAccum_ = 0.0;
    uint64_t totalSamplesProcessed_ = 0;
    std::atomic<double> liveBpm_{120.0};
    std::atomic<double> liveBeat_{0.0};
    std::atomic<bool> livePlaying_{false};
    std::atomic<bool> standalonePlaying_{false};
    std::atomic<bool> audioProcessingEnabled_{true};
    std::atomic<bool> pendingDspReset_{false};
    std::array<uint8_t, 128> heldMidiNotesAudio_{};
    int heldMidiNoteCountAudio_ = 0;
    std::atomic<bool> pendingMidiReset_{false};
    std::atomic<float> masterPeakL_{0.0f};
    std::atomic<float> masterPeakR_{0.0f};
    std::atomic<float> audioCpuPercent_{0.0f};
    std::atomic<uint32_t> reportedLatencySamples_{0};
    mutable std::mutex latencySnapshotMutex_;
    std::vector<core::CompiledExecutionTape::NodeLatencyInfo> nodeLatencySnapshot_;

    std::atomic<uint64_t> probeNodeId_{0};
    std::atomic<uint32_t> probePortIdx_{0};
    std::atomic<uint8_t> probeIsOutput_{1};
    std::atomic<uint8_t> probeSigType_{0};
    std::atomic<float> probeSampleValue_{0.0f};
    std::atomic<float> probeRmsValue_{0.0f};
    std::atomic<int> probeEventCount_{0};
    core::VisualTelemetryBridge visualTelemetry_;
    std::array<float, 16> cvTelemetryScratch_{};
    std::unique_ptr<core::ClapPolyModTable> polyModTable_;
    std::array<core::MidiEvent, 128> clapDirectMidiScratch_{};
    size_t clapDirectMidiCount_ = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(PlugitAudioProcessor)
};

} // namespace plugit::runtime
