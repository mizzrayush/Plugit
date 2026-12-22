#pragma once
#include "plugit/core/NodeProcessor.h"
#include "plugit/core/dsp/DynamicEqKernel.h"
#include <array>
#include <atomic>
#include <span>

namespace plugit::nodes {

enum class DynEqSpectrumSource : uint8_t {
    Post = 0,
    Pre = 1,
    Sidechain = 2
};

struct DynEqBandSnapshot {
    core::dsp::DynEqBandParams params{};
    float activeDynGainDb = 0.0f;
};

// Zero-allocation 24-band parametric + dynamic M/S EQ pool ("Pro-Q 4" pattern).
// All 24 bands are pre-allocated on construction; double-clicking in the UI activates
// free slots with zero graph recompilation and zero audio-thread heap allocation.
class DynamicEqNode final : public core::NodeProcessor {
public:
    static constexpr size_t kNumBands = core::dsp::kDynamicEqMaxBands;
    static constexpr int kParamsPerBand = 10; // en, type, freq, gain, q, dyn, thresh, mode, solo, slope
    static constexpr uint32_t kOutGainParamIdx = static_cast<uint32_t>(kNumBands * kParamsPerBand);
    static constexpr uint32_t kMixParamIdx = kOutGainParamIdx + 1;
    static constexpr uint32_t kAutoGainParamIdx = kOutGainParamIdx + 2;
    static constexpr uint32_t kTotalParams = kAutoGainParamIdx + 1;
    static constexpr size_t kSpectrumRingSize = 2048;

    static constexpr uint32_t bandParamIndex(size_t band, int field) noexcept
    {
        return static_cast<uint32_t>(band * kParamsPerBand + static_cast<size_t>(field));
    }

    DynamicEqNode();

    [[nodiscard]] const char* getTypeId() const noexcept override { return "flt.dynamic_eq_24"; }
    [[nodiscard]] std::span<const core::PortDescriptor> getPorts() const noexcept override;
    [[nodiscard]] std::span<const core::ParameterDescriptor> getParameters() const noexcept override;

    void prepare(double sampleRate, size_t maxSubBlockSize) override;
    void reset() noexcept override;
    void setParameter(uint32_t paramIndex, float value) noexcept override;
    void processSubBlock(
        const core::ProcessContext& ctx,
        std::span<const core::PortView> inputs,
        std::span<core::PortView> outputs) noexcept override;

    // Message-Thread UI inspection & control helpers (lock-free)
    void readBandSnapshot(std::array<DynEqBandSnapshot, kNumBands>& out) const noexcept;
    void readGlobalParams(float& outGainDb, float& mix, bool& autoGain) const noexcept;
    [[nodiscard]] double currentSampleRate() const noexcept { return sampleRate_.load(std::memory_order_relaxed); }
    [[nodiscard]] int findNextFreeBand() const noexcept;
    size_t readSpectrumDb(DynEqSpectrumSource source, std::span<float> binsOut, float tiltDbPerOct = 0.0f) const noexcept;
    size_t readSpectrumDb(std::span<float> binsOut) const noexcept
    {
        return readSpectrumDb(DynEqSpectrumSource::Post, binsOut, 0.0f);
    }

private:
    struct AtomicBand {
        std::atomic<bool> enabled{false};
        std::atomic<int> type{0};
        std::atomic<float> freqHz{1000.0f};
        std::atomic<float> gainDb{0.0f};
        std::atomic<float> q{1.0f};
        std::atomic<float> dynRangeDb{0.0f};
        std::atomic<float> dynThreshDb{-18.0f};
        std::atomic<int> stereoMode{0};
        std::atomic<bool> solo{false};
        std::atomic<int> slope{1}; // 1 = 12 dB/oct
        std::atomic<float> liveDynGainDb{0.0f};
    };

    std::array<AtomicBand, kNumBands> params_{};
    std::array<core::dsp::DynEqBandDsp, kNumBands> dsp_{};
    core::dsp::DynEqBiquadState soloFilterL_{};
    core::dsp::DynEqBiquadState soloFilterR_{};

    std::atomic<float> outGainDb_{0.0f};
    std::atomic<float> mix_{1.0f};
    std::atomic<bool> autoGain_{false};
    std::atomic<double> sampleRate_{48000.0};

    // Lock-free circular mono buffers for Pre, Post & Sidechain live spectrum analyzer
    std::array<float, kSpectrumRingSize> specPreRing_{};
    std::array<float, kSpectrumRingSize> specPostRing_{};
    std::array<float, kSpectrumRingSize> specScRing_{};
    std::atomic<uint32_t> specWritePos_{0};
};

} // namespace plugit::nodes
