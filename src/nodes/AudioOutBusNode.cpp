#include "plugit/core/NodeProcessor.h"
#include "plugit/core/dsp/DspMath.h"
#include "plugit/nodes/NodeRegistry.h"
#include "plugit/nodes/SelectiveNodes.h"
#include <algorithm>
#include <atomic>
#include <cmath>

namespace plugit::nodes {
namespace {

using namespace plugit::core;

class AudioOutBusNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "core.audio_out_bus"; }

    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"inL", SignalType::Audio, false},
            {"inR", SignalType::Audio, false},
        };
        return kPorts;
    }

    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"busIndex", "Bus Index", 1.0f, 16.0f, 2.0f, 1.0f, "", "", 1.0f},
            {"gain", "Bus Gain", 0.0f, 2.0f, 1.0f, 1.0f, ""},
            {"mute", "Mute", 0.0f, 1.0f, 0.0f, 1.0f, "", "Active|Muted", 1.0f},
        };
        return kParams;
    }

    void prepare(double sampleRate, size_t) override
    {
        gainSmoother_.prepare(sampleRate, 5.0f);
        gainSmoother_.reset(effectiveTargetGain());
    }

    void reset() noexcept override
    {
        gainSmoother_.reset(effectiveTargetGain());
    }

    void setParameter(uint32_t idx, float value) noexcept override
    {
        if (idx == 0) {
            const int bus = std::clamp(static_cast<int>(std::round(value)), 1, 16);
            busIndex_.store(bus, std::memory_order_relaxed);
        } else if (idx == 1) {
            gain_.store(std::clamp(value, 0.0f, 2.0f), std::memory_order_relaxed);
        } else if (idx == 2) {
            muted_.store(value >= 0.5f, std::memory_order_relaxed);
        }
    }

    void processSubBlock(const ProcessContext& ctx,
                         std::span<const PortView> inputs,
                         std::span<PortView>) noexcept override
    {
        gainSmoother_.setTarget(effectiveTargetGain());
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        const int busIdx = std::clamp(busIndex_.load(std::memory_order_relaxed), 1, 16);

        float* dstL = nullptr;
        float* dstR = nullptr;
        if (busIdx == 1) {
            dstL = ctx.hostAudioOutLeft ? ctx.hostAudioOutLeft : ctx.hostAudioOut[0];
            dstR = ctx.hostAudioOutRight ? ctx.hostAudioOutRight : ctx.hostAudioOut[1];
        } else {
            const size_t auxIdx = static_cast<size_t>(busIdx - 2);
            if (auxIdx < kMaxAuxOutputBuses && auxIdx < ctx.hostAuxOutBusCount) {
                dstL = ctx.hostAuxOutLeft[auxIdx];
                dstR = ctx.hostAuxOutRight[auxIdx];
            }
        }

        if (dstL == nullptr && dstR == nullptr) {
            for (size_t i = 0; i < n; ++i)
                (void)gainSmoother_.next();
            return;
        }

        const float* inL = (!inputs.empty() && !inputs[0].audioOrCv.empty()) ? inputs[0].audioOrCv.data() : nullptr;
        const float* inR = (inputs.size() >= 2 && !inputs[1].audioOrCv.empty()) ? inputs[1].audioOrCv.data() : inL;

        for (size_t i = 0; i < n; ++i) {
            const float g = gainSmoother_.next();
            const float sL = inL ? dsp::sanitizeSample(inL[i] * g) : 0.0f;
            const float sR = inR ? dsp::sanitizeSample(inR[i] * g) : sL;
            if (dstL != nullptr)
                dstL[i] = dsp::sanitizeSample(dstL[i] + sL);
            if (dstR != nullptr)
                dstR[i] = dsp::sanitizeSample(dstR[i] + sR);
        }
    }

private:
    [[nodiscard]] float effectiveTargetGain() const noexcept
    {
        return muted_.load(std::memory_order_relaxed) ? 0.0f : gain_.load(std::memory_order_relaxed);
    }

    std::atomic<int> busIndex_{2};
    std::atomic<float> gain_{1.0f};
    std::atomic<bool> muted_{false};
    dsp::OnePoleSmoother gainSmoother_;
};

} // namespace

void register_core_audio_out_bus(NodeRegistry& registry)
{
    registry.registerType<AudioOutBusNode>("Audio Out Bus", "IO");
}

} // namespace plugit::nodes
