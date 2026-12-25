#pragma once
#include "plugit/core/ClapPolyModState.h"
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

struct PolyVoiceSnapshot final : public core::RetiredResource {
    std::array<std::unique_ptr<core::CompiledExecutionTape>, core::kMaxPolyVoices> voiceTapes;
    size_t voiceCount = core::kMaxPolyVoices;
    int bakedOsFactor = 1;
    std::vector<core::PolyVoiceParamModBinding> polyModBindings;
};

struct MacroSnapshot final : public core::RetiredResource {
    std::unique_ptr<core::CompiledExecutionTape> tape;
    int bakedOsFactor = 1;
};

// Encapsulates a subgraph into up to 16 polyphonic voices with automatic voice stealing and idle culling.
class PolyContainerNode final : public core::NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "core.poly_container"; }
    std::span<const core::PortDescriptor> getPorts() const noexcept override;
    std::span<const core::ParameterDescriptor> getParameters() const noexcept override;

    void prepare(double sampleRate, size_t maxSubBlockSize) override;
    void reset() noexcept override;
    void setParameter(uint32_t idx, float value) noexcept override;
    [[nodiscard]] uint32_t getLatencySamples() const noexcept override
    {
        return cachedLatencySamples_.load(std::memory_order_relaxed);
    }
    void processSubBlock(const core::ProcessContext& ctx,
                         std::span<const core::PortView> inputs,
                         std::span<core::PortView> outputs) noexcept override;

    // Message Thread: Publishes new compiled 16-voice tapes and returns the previous snapshot for EpochReclaimer.
    [[nodiscard]] std::unique_ptr<core::RetiredResource> swapSnapshot(std::unique_ptr<PolyVoiceSnapshot> next);
    [[nodiscard]] size_t activeVoices() const noexcept { return lastActiveVoices_.load(std::memory_order_relaxed); }

private:
    void updateLatencyCache() noexcept;
    core::VoiceAllocator allocator_;
    std::atomic<PolyVoiceSnapshot*> activeSnapshot_{nullptr};
    std::unique_ptr<PolyVoiceSnapshot> ownedSnapshot_;

    std::atomic<int> voiceCountParam_{static_cast<int>(core::kMaxPolyVoices)};
    std::atomic<int> stealModeParam_{0};
    std::atomic<float> gainParam_{0.7f};
    std::atomic<int> mpeModeParam_{0};
    std::atomic<float> mpeBendRangeParam_{48.0f};
    std::atomic<int> oversampleParam_{0}; // 0=1x, 1=2x, 2=4x, 3=8x
    std::atomic<uint32_t> cachedLatencySamples_{0};
    std::atomic<uint32_t> innerBaseLatency_{0};
    std::atomic<size_t> lastActiveVoices_{0};
    core::dsp::StereoOversampler oversampler_;

    // Pre-allocated scratch buffers (never allocated on audio thread)
    std::array<std::array<core::MidiEvent, 32>, core::kMaxPolyVoices> perVoiceMidi_{};
    std::array<size_t, core::kMaxPolyVoices> perVoiceCounts_{};
    std::array<float, core::kSubBlockSize * 2> parentCvScratch_{};
    std::array<float, core::kSubBlockSize> voiceOutL_{};
    std::array<float, core::kSubBlockSize> voiceOutR_{};
    std::array<uint64_t, core::kMaxPolyVoices> activePolyModMask_{};
};

// Single-voice reusable subgraph macro container.
class MacroGroupNode final : public core::NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "core.macro_group"; }
    std::span<const core::PortDescriptor> getPorts() const noexcept override;
    std::span<const core::ParameterDescriptor> getParameters() const noexcept override;

    void prepare(double sampleRate, size_t maxSubBlockSize) override;
    void reset() noexcept override;
    void setParameter(uint32_t idx, float value) noexcept override;
    [[nodiscard]] uint32_t getLatencySamples() const noexcept override
    {
        return cachedLatencySamples_.load(std::memory_order_relaxed);
    }
    void processSubBlock(const core::ProcessContext& ctx,
                         std::span<const core::PortView> inputs,
                         std::span<core::PortView> outputs) noexcept override;

    [[nodiscard]] std::unique_ptr<core::RetiredResource> swapSnapshot(std::unique_ptr<MacroSnapshot> next);
    void setDynamicPorts(std::vector<core::PortDescriptor> ports, std::vector<std::string> names);
    void clearDynamicPorts();
    [[nodiscard]] bool hasDynamicPorts() const noexcept { return !dynamicPorts_.empty(); }

private:
    void updateLatencyCache() noexcept;
    std::atomic<MacroSnapshot*> activeSnapshot_{nullptr};
    std::unique_ptr<MacroSnapshot> ownedSnapshot_;
    std::vector<std::string> dynamicPortNames_;
    std::vector<core::PortDescriptor> dynamicPorts_;
    std::atomic<float> gainParam_{1.0f};
    std::atomic<int> oversampleParam_{0}; // 0=1x, 1=2x, 2=4x, 3=8x
    std::atomic<uint32_t> cachedLatencySamples_{0};
    std::atomic<uint32_t> innerBaseLatency_{0};
    std::atomic<bool> hasDynamicPorts_{false};
    core::dsp::StereoOversampler oversampler_;
    std::array<float, core::kSubBlockSize * 2> parentCvScratch_{};
    std::array<float, core::kSubBlockSize> outL_{};
    std::array<float, core::kSubBlockSize> outR_{};
};

} // namespace plugit::nodes
