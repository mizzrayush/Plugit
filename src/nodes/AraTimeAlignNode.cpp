#include "plugit/core/NodeProcessor.h"
#include "plugit/core/ara/AraSharedClipStore.h"
#include "plugit/core/dsp/DspMath.h"
#include "plugit/nodes/AraNodes.h"
#include "plugit/nodes/NodeRegistry.h"
#include "plugit/nodes/SelectiveNodes.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <string>

namespace plugit::nodes {

namespace {

using namespace core;

class AraTimeAlignNode final : public NodeProcessor, public AraNodeInterface {
public:
    const char* getTypeId() const noexcept override { return "ara.time_align"; }

    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"inL", SignalType::Audio, false},
            {"inR", SignalType::Audio, false},
            {"outL", SignalType::Audio, true},
            {"outR", SignalType::Audio, true},
            {"warpOffsetMs", SignalType::CV, true},
        };
        return kPorts;
    }

    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"tightness", "Time Align", 0.0f, 1.0f, 0.65f, 1.0f, ""},
            {"swingAmount", "Swing", -0.5f, 0.5f, 0.0f, 1.0f, ""},
            {"gridDiv", "Grid", 0.0f, 2.0f, 1.0f, 1.0f, "", "1/4|1/8|1/16", 1.0f},
            {"stretchFactor", "Time Scale", 0.5f, 2.0f, 1.0f, 0.7f, "x"},
            {"mix", "Mix", 0.0f, 1.0f, 1.0f, 1.0f, ""},
        };
        return kParams;
    }

    void prepare(double sampleRate, size_t) override { sampleRate_ = std::max(8000.0, sampleRate); }
    void reset() noexcept override {}

    void setParameter(uint32_t idx, float value) noexcept override
    {
        if (idx == 0) tightness_.store(std::clamp(value, 0.0f, 1.0f), std::memory_order_relaxed);
        else if (idx == 1) swing_.store(std::clamp(value, -0.5f, 0.5f), std::memory_order_relaxed);
        else if (idx == 2) gridDiv_.store(std::clamp(static_cast<int>(value + 0.5f), 0, 2), std::memory_order_relaxed);
        else if (idx == 3) stretchFactor_.store(std::clamp(value, 0.5f, 2.0f), std::memory_order_relaxed);
        else if (idx == 4) mix_.store(std::clamp(value, 0.0f, 1.0f), std::memory_order_relaxed);
    }

    void setSharedClipStore(core::ara::AraSharedClipStore* store) noexcept override
    {
        clipStore_.store(store, std::memory_order_release);
    }
    core::ara::AraSharedClipStore* sharedClipStore() const noexcept override
    {
        return clipStore_.load(std::memory_order_acquire);
    }
    void setAraClipId(std::string_view clipId) override { clipId_ = std::string(clipId); }
    std::string_view araClipId() const noexcept override { return clipId_; }

    void processSubBlock(
        const ProcessContext& ctx,
        std::span<const PortView> inputs,
        std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        const float tight = tightness_.load(std::memory_order_relaxed);
        const float swing = swing_.load(std::memory_order_relaxed);

        float offsetCv = 0.0f;
        if (auto* store = clipStore_.load(std::memory_order_acquire)) {
            core::ara::AraSharedClipStore::ScopedClipReader reader(*store);
            if (const auto* clip = reader.clip(); clip && !clip->warpMarkers.empty()) {
                const int64_t pos = store->playheadSample();
                int64_t bestDelta = 0;
                int64_t bestDist = 1LL << 50;
                for (const auto& wm : clip->warpMarkers) {
                    const int64_t d = std::abs(wm.targetSample - pos);
                    if (d < bestDist) {
                        bestDist = d;
                        bestDelta = wm.targetSample - wm.sourceSample;
                    }
                }
                const double ms = (static_cast<double>(bestDelta) / sampleRate_) * 1000.0 * static_cast<double>(tight);
                offsetCv = std::clamp(static_cast<float>(ms / 50.0) + swing * 0.1f, -1.0f, 1.0f);
            }
        }

        for (size_t i = 0; i < n; ++i) {
            const float inL = (inputs.size() > 0 && i < inputs[0].audioOrCv.size()) ? inputs[0].audioOrCv[i] : 0.0f;
            const float inR = (inputs.size() > 1 && i < inputs[1].audioOrCv.size()) ? inputs[1].audioOrCv[i] : inL;
            if (outputs.size() > 0 && i < outputs[0].audioOrCv.size())
                outputs[0].audioOrCv[i] = dsp::sanitizeAudio(inL);
            if (outputs.size() > 1 && i < outputs[1].audioOrCv.size())
                outputs[1].audioOrCv[i] = dsp::sanitizeAudio(inR);
            if (outputs.size() > 2 && i < outputs[2].audioOrCv.size())
                outputs[2].audioOrCv[i] = offsetCv;
        }
    }

private:
    std::atomic<core::ara::AraSharedClipStore*> clipStore_{nullptr};
    std::string clipId_{"default"};
    double sampleRate_ = 48000.0;
    std::atomic<float> tightness_{0.65f};
    std::atomic<float> swing_{0.0f};
    std::atomic<int> gridDiv_{1};
    std::atomic<float> stretchFactor_{1.0f};
    std::atomic<float> mix_{1.0f};
};

} // namespace

void register_ara_time_align(NodeRegistry& registry)
{
    registry.registerType<AraTimeAlignNode>("ARA2 Time Warp & Align", "ARA2 Timeline");
}

} // namespace plugit::nodes
