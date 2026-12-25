#pragma once
#include "plugit/core/BusBank.h"
#include "plugit/core/ClapPolyModState.h"
#include "plugit/core/CoreVersion.h"
#include "plugit/core/EpochReclaimer.h"
#include "plugit/core/ExecutionTape.h"
#include "plugit/core/NodeProcessor.h"
#include "plugit/core/VoiceAllocator.h"
#include "plugit/core/dsp/Oversampler.h"
#include <array>
#include <atomic>
#include <memory>
#include <string>
#include <vector>

namespace plugit::nodes {

struct PolyVoiceSnapshot6B : public core::RetiredResource {
    std::array<std::unique_ptr<core::CompiledExecutionTape>, core::kMaxPolyVoices> voiceTapes;
    size_t voiceCount = core::kMaxPolyVoices;
    int bakedOsFactor = 1;
    std::vector<core::PolyVoiceParamModBinding> polyModBindings;
};

struct MacroSnapshot6B : public core::RetiredResource {
    std::unique_ptr<core::CompiledExecutionTape> tape;
    int bakedOsFactor = 1;
};

// Lock-free telemetry reader interface implemented by Poly/Parallel containers
class IContainerTelemetryProvider {
public:
    virtual ~IContainerTelemetryProvider() = default;
    [[nodiscard]] virtual bool readContainerSummary(core::PolyVoiceSummary& out) const noexcept = 0;
    [[nodiscard]] virtual bool isParallelCopiesContainer() const noexcept = 0;
    virtual void triggerPanic() noexcept {}
};

// 1. mod.module — Full subgraph Module Container with 1x/2x/4x Oversample, clickless Enable crossfade,
//    Dry/Wet mix, Gain, and container-local BusBank.
class ModuleContainerNode final : public core::NodeProcessor {
public:
    ModuleContainerNode() { localBusBank_ = std::make_unique<core::BusBank>(); }

    const char* getTypeId() const noexcept override { return "mod.module"; }
    std::span<const core::PortDescriptor> getPorts() const noexcept override;
    std::span<const core::ParameterDescriptor> getParameters() const noexcept override;

    void setDynamicPorts(std::vector<core::PortDescriptor> ports, std::vector<std::string> names);
    void clearDynamicPorts();
    [[nodiscard]] bool hasDynamicPorts() const noexcept { return !dynamicPorts_.empty(); }

    void prepare(double sampleRate, size_t maxSubBlockSize) override;
    void reset() noexcept override;
    void setParameter(uint32_t idx, float value) noexcept override;
    uint32_t getLatencySamples() const noexcept override { return cachedLatencySamples_.load(std::memory_order_relaxed); }
    void processSubBlock(const core::ProcessContext& ctx,
                         std::span<const core::PortView> inputs,
                         std::span<core::PortView> outputs) noexcept override;
    std::unique_ptr<core::RetiredResource> swapSnapshot(std::unique_ptr<MacroSnapshot6B> next);

private:
    void updateLatencyCache() noexcept;
    std::atomic<float> gainParam_{1.0f};
    std::atomic<float> dryWetParam_{1.0f};
    std::atomic<float> enableParam_{1.0f};
    std::atomic<int> oversampleParam_{0}; // 0=1x, 1=2x, 2=4x
    std::atomic<int> showPanelParam_{0};
    std::atomic<uint32_t> cachedLatencySamples_{0};
    std::atomic<uint32_t> innerBaseLatency_{0};
    std::atomic<bool> hasDynamicPorts_{false};
    double sampleRate_ = 48000.0;
    float smoothEnable_ = 1.0f;

    std::atomic<MacroSnapshot6B*> activeSnapshot_{nullptr};
    std::unique_ptr<MacroSnapshot6B> ownedSnapshot_;
    std::unique_ptr<core::BusBank> localBusBank_;
    core::dsp::StereoOversampler oversampler_;
    std::array<float, core::kSubBlockSize> wetL_{};
    std::array<float, core::kSubBlockSize> wetR_{};
    std::array<float, core::kSubBlockSize * 2> parentCvScratch_{};
    std::vector<core::PortDescriptor> dynamicPorts_;
    std::vector<std::string> dynamicPortNames_;
};

// 2. mod.subgraph — Clean hierarchical Subgraph container with local BusBank.
class SubgraphContainerNode final : public core::NodeProcessor {
public:
    SubgraphContainerNode() { localBusBank_ = std::make_unique<core::BusBank>(); }

    const char* getTypeId() const noexcept override { return "mod.subgraph"; }
    std::span<const core::PortDescriptor> getPorts() const noexcept override;
    std::span<const core::ParameterDescriptor> getParameters() const noexcept override;

    void prepare(double sampleRate, size_t maxSubBlockSize) override;
    void reset() noexcept override;
    void setDynamicPorts(std::vector<core::PortDescriptor> ports, std::vector<std::string> names);
    void clearDynamicPorts();
    [[nodiscard]] bool hasDynamicPorts() const noexcept { return !dynamicPorts_.empty(); }
    void setParameter(uint32_t idx, float value) noexcept override;
    uint32_t getLatencySamples() const noexcept override { return cachedLatencySamples_.load(std::memory_order_relaxed); }
    void processSubBlock(const core::ProcessContext& ctx,
                         std::span<const core::PortView> inputs,
                         std::span<core::PortView> outputs) noexcept override;
    std::unique_ptr<core::RetiredResource> swapSnapshot(std::unique_ptr<MacroSnapshot6B> next);

private:
    void updateLatencyCache() noexcept;
    std::atomic<float> gainParam_{1.0f};
    std::atomic<float> enableParam_{1.0f};
    std::atomic<uint32_t> cachedLatencySamples_{0};
    float smoothEnable_ = 1.0f;
    double sampleRate_ = 48000.0;
    std::atomic<MacroSnapshot6B*> activeSnapshot_{nullptr};
    std::unique_ptr<MacroSnapshot6B> ownedSnapshot_;
    std::unique_ptr<core::BusBank> localBusBank_;
    std::array<float, core::kSubBlockSize> outL_{};
    std::array<float, core::kSubBlockSize> outR_{};
    std::array<float, core::kSubBlockSize * 2> parentCvScratch_{};
    std::vector<core::PortDescriptor> dynamicPorts_;
    std::vector<std::string> dynamicPortNames_;
};

// 3. mod.poly_module — Full 32-voice Polyphonic Module with Mono Note Priority,
//    Oversampling (1x/2x/4x), MIDI Panic, Idle Voice Auto-Sleep (< -96 dB), and live Voice Matrix telemetry.
class PolyModuleNode final : public core::NodeProcessor, public IContainerTelemetryProvider {
public:
    PolyModuleNode()
    {
        localBusBank_ = std::make_unique<core::BusBank>();
        for (auto& vb : voiceBusBanks_)
            vb = std::make_unique<core::BusBank>();
    }

    const char* getTypeId() const noexcept override { return "mod.poly_module"; }
    std::span<const core::PortDescriptor> getPorts() const noexcept override;
    std::span<const core::ParameterDescriptor> getParameters() const noexcept override;

    void prepare(double sampleRate, size_t maxSubBlockSize) override;
    void reset() noexcept override;
    void setParameter(uint32_t idx, float value) noexcept override;
    uint32_t getLatencySamples() const noexcept override { return cachedLatencySamples_.load(std::memory_order_relaxed); }
    void processSubBlock(const core::ProcessContext& ctx,
                         std::span<const core::PortView> inputs,
                         std::span<core::PortView> outputs) noexcept override;
    std::unique_ptr<core::RetiredResource> swapSnapshot(std::unique_ptr<PolyVoiceSnapshot6B> next);

    [[nodiscard]] size_t activeVoices() const noexcept { return lastActiveVoices_.load(std::memory_order_relaxed); }
    [[nodiscard]] int configuredVoices() const noexcept { return voiceCountParam_.load(std::memory_order_relaxed); }
    void triggerPanic() noexcept override { panicRequested_.store(true, std::memory_order_release); }
    [[nodiscard]] bool isParallelCopiesContainer() const noexcept override { return false; }
    [[nodiscard]] bool readContainerSummary(core::PolyVoiceSummary& out) const noexcept override;

private:
    void updateLatencyCache() noexcept;
    std::atomic<int> voiceCountParam_{16};
    std::atomic<int> stealModeParam_{0};
    std::atomic<int> monoPriorityParam_{0};
    std::atomic<float> gainParam_{0.75f};
    std::atomic<int> oversampleParam_{0};
    std::atomic<float> unisonSpreadParam_{0.0f};
    std::atomic<int> showPanelParam_{0};
    std::atomic<int> mpeModeParam_{0}; // 0=Off, 1=MPE Lower, 2=MPE Upper
    std::atomic<float> mpeBendRangeParam_{48.0f};
    std::atomic<bool> panicRequested_{false};
    std::atomic<size_t> lastActiveVoices_{0};
    std::atomic<uint32_t> cachedLatencySamples_{0};
    std::atomic<uint32_t> innerBaseLatency_{0};

    std::atomic<PolyVoiceSnapshot6B*> activeSnapshot_{nullptr};
    std::unique_ptr<PolyVoiceSnapshot6B> ownedSnapshot_;
    std::unique_ptr<core::BusBank> localBusBank_;
    std::array<std::unique_ptr<core::BusBank>, core::kMaxPolyVoices> voiceBusBanks_;
    core::dsp::StereoOversampler oversampler_;
    core::VoiceAllocator allocator_;
    std::array<std::array<core::MidiEvent, 32>, core::kMaxPolyVoices> perVoiceMidi_{};
    std::array<size_t, core::kMaxPolyVoices> perVoiceCounts_{};
    std::array<float, core::kSubBlockSize * 2> parentCvScratch_{};
    std::array<float, core::kSubBlockSize> voiceOutL_{};
    std::array<float, core::kSubBlockSize> voiceOutR_{};
    std::array<float, core::kSubBlockSize> drySumL_{};
    std::array<float, core::kSubBlockSize> drySumR_{};
    std::array<float, core::kSubBlockSize> wetL_{};
    std::array<float, core::kSubBlockSize> wetR_{};
    std::array<uint64_t, core::kMaxPolyVoices> activePolyModMask_{};

    // Double-buffered lock-free snapshot for UI Inspector 32-voice telemetry matrix
    std::array<core::PolyVoiceSummary, 2> telemBufs_{};
    std::atomic<uint8_t> telemReadIdx_{0};
};

// 4. mod.parallel_module — Up to 32 Parallel Copies container with per-copy spread,
//    pan distribution, clickless Enable crossfade, Oversampling, and live Copy Telemetry.
class ParallelModuleNode final : public core::NodeProcessor, public IContainerTelemetryProvider {
public:
    ParallelModuleNode()
    {
        localBusBank_ = std::make_unique<core::BusBank>();
        for (auto& cb : copyBusBanks_)
            cb = std::make_unique<core::BusBank>();
    }

    const char* getTypeId() const noexcept override { return "mod.parallel_module"; }
    std::span<const core::PortDescriptor> getPorts() const noexcept override;
    std::span<const core::ParameterDescriptor> getParameters() const noexcept override;

    void prepare(double sampleRate, size_t maxSubBlockSize) override;
    void reset() noexcept override;
    void setParameter(uint32_t idx, float value) noexcept override;
    uint32_t getLatencySamples() const noexcept override { return cachedLatencySamples_.load(std::memory_order_relaxed); }
    void processSubBlock(const core::ProcessContext& ctx,
                         std::span<const core::PortView> inputs,
                         std::span<core::PortView> outputs) noexcept override;
    std::unique_ptr<core::RetiredResource> swapSnapshot(std::unique_ptr<PolyVoiceSnapshot6B> next);

    [[nodiscard]] int configuredCopies() const noexcept { return copyCountParam_.load(std::memory_order_relaxed); }
    [[nodiscard]] bool isParallelCopiesContainer() const noexcept override { return true; }
    [[nodiscard]] bool readContainerSummary(core::PolyVoiceSummary& out) const noexcept override;

private:
    void updateLatencyCache() noexcept;
    std::atomic<int> copyCountParam_{4};
    std::atomic<float> spreadParam_{0.25f};
    std::atomic<float> panSpreadParam_{0.6f};
    std::atomic<float> gainParam_{1.0f};
    std::atomic<float> dryWetParam_{1.0f};
    std::atomic<float> enableParam_{1.0f};
    std::atomic<int> oversampleParam_{0};
    std::atomic<int> showPanelParam_{0};
    std::atomic<uint32_t> cachedLatencySamples_{0};
    std::atomic<uint32_t> innerBaseLatency_{0};
    double sampleRate_ = 48000.0;
    float smoothEnable_ = 1.0f;

    std::atomic<PolyVoiceSnapshot6B*> activeSnapshot_{nullptr};
    std::unique_ptr<PolyVoiceSnapshot6B> ownedSnapshot_;
    std::unique_ptr<core::BusBank> localBusBank_;
    std::array<std::unique_ptr<core::BusBank>, core::kMaxPolyVoices> copyBusBanks_;
    core::dsp::StereoOversampler oversampler_;
    std::array<float, core::kSubBlockSize * 2> parentCvScratch_{};
    std::array<float, core::kSubBlockSize> copyOutL_{};
    std::array<float, core::kSubBlockSize> copyOutR_{};
    std::array<float, core::kSubBlockSize> wetMixL_{};
    std::array<float, core::kSubBlockSize> wetMixR_{};

    std::array<core::PolyVoiceSummary, 2> telemBufs_{};
    std::atomic<uint8_t> telemReadIdx_{0};
};

// 5. mod.zdf_subgraph — Zero-allocation 1-sample (z^-1) feedback subgraph container.
//    Ticks its inner CompiledExecutionTape with ctx.numSamples = 1 per sample so
//    inter-node feedback cables have exact 1-sample delay instead of 64-sample delay.
class ZdfSubgraphNode final : public core::NodeProcessor {
public:
    ZdfSubgraphNode() { localBusBank_ = std::make_unique<core::BusBank>(); }

    const char* getTypeId() const noexcept override { return "mod.zdf_subgraph"; }
    std::span<const core::PortDescriptor> getPorts() const noexcept override;
    std::span<const core::ParameterDescriptor> getParameters() const noexcept override;

    void setDynamicPorts(std::vector<core::PortDescriptor> ports, std::vector<std::string> names);
    void clearDynamicPorts();
    [[nodiscard]] bool hasDynamicPorts() const noexcept { return !dynamicPorts_.empty(); }

    void prepare(double sampleRate, size_t maxSubBlockSize) override;
    void reset() noexcept override;
    void setParameter(uint32_t idx, float value) noexcept override;
    uint32_t getLatencySamples() const noexcept override { return cachedLatencySamples_.load(std::memory_order_relaxed); }
    void processSubBlock(const core::ProcessContext& ctx,
                         std::span<const core::PortView> inputs,
                         std::span<core::PortView> outputs) noexcept override;
    std::unique_ptr<core::RetiredResource> swapSnapshot(std::unique_ptr<MacroSnapshot6B> next);

private:
    void updateLatencyCache() noexcept;
    std::atomic<float> gainParam_{1.0f};
    std::atomic<float> dryWetParam_{1.0f};
    std::atomic<float> enableParam_{1.0f};
    std::atomic<int> oversampleParam_{0};
    std::atomic<bool> dcBlockParam_{false};
    std::atomic<uint32_t> cachedLatencySamples_{0};
    std::atomic<uint32_t> innerBaseLatency_{0};
    std::atomic<bool> hasDynamicPorts_{false};
    double sampleRate_ = 48000.0;
    float smoothEnable_ = 1.0f;
    float dcPrevInL_ = 0.0f, dcPrevOutL_ = 0.0f;
    float dcPrevInR_ = 0.0f, dcPrevOutR_ = 0.0f;

    std::atomic<MacroSnapshot6B*> activeSnapshot_{nullptr};
    std::unique_ptr<MacroSnapshot6B> ownedSnapshot_;
    std::unique_ptr<core::BusBank> localBusBank_;
    core::dsp::StereoOversampler oversampler_;
    std::array<float, 2> sampleCvScratch_{};
    std::array<core::MidiEvent, 8> sampleMidiScratch_{};
    std::vector<core::PortDescriptor> dynamicPorts_;
    std::vector<std::string> dynamicPortNames_;
    std::vector<float> dynSampleBuf_;
    std::vector<core::PortView> dynInViews_;
    std::vector<core::PortView> dynOutViews_;
};

} // namespace plugit::nodes
