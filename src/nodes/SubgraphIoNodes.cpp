#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/SelectiveNodes.h"
#include "plugit/core/dsp/DspMath.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>

namespace plugit::nodes {
namespace {

using namespace plugit::core;

template <SignalType SigType, bool IsSubOut>
class SubgraphBoundaryNode final : public NodeProcessor {
public:
    explicit SubgraphBoundaryNode(const char* typeId, const char* portName)
        : typeId_(typeId), portDesc_{portName, SigType, !IsSubOut}
    {}

    const char* getTypeId() const noexcept override { return typeId_; }

    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        return std::span<const PortDescriptor>(&portDesc_, 1);
    }

    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"portIndex", "Port Index", 0.0f, 15.0f, 0.0f, 1.0f, "", "", 1.0f},
        };
        return kParams;
    }

    void prepare(double, size_t) override {}
    void reset() noexcept override {}

    void setParameter(uint32_t idx, float value) noexcept override
    {
        if (idx == 0)
            portIndex_.store(static_cast<uint32_t>(std::clamp(std::round(value), 0.0f, 15.0f)),
                             std::memory_order_relaxed);
    }

    void processSubBlock(
        const ProcessContext& ctx,
        std::span<const PortView> inputs,
        std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        const uint32_t extIdx = portIndex_.load(std::memory_order_relaxed);

        if constexpr (!IsSubOut) {
            // sub.in_* -> reads parent container input[extIdx] and drives subgraph output[0]
            PortView& dst = outputs[0];
            const bool hasSrc = (ctx.subgraphBridge != nullptr)
                && (extIdx < ctx.subgraphBridge->inputs.size());
            if constexpr (SigType == SignalType::Audio || SigType == SignalType::CV) {
                if (hasSrc) {
                    const auto& src = ctx.subgraphBridge->inputs[extIdx];
                    if ((src.type == SignalType::Audio || src.type == SignalType::CV) && src.audioOrCv.size() >= n) {
                        std::memcpy(dst.audioOrCv.data(), src.audioOrCv.data(), n * sizeof(float));
                        return;
                    }
                }
                std::fill_n(dst.audioOrCv.data(), n, 0.0f);
            } else if constexpr (SigType == SignalType::Midi) {
                size_t cnt = 0;
                if (hasSrc && dst.midiCount != nullptr) {
                    const auto& src = ctx.subgraphBridge->inputs[extIdx];
                    if (src.type == SignalType::Midi && src.midiCount != nullptr) {
                        cnt = std::min(*src.midiCount, dst.midiEvents.size());
                        for (size_t i = 0; i < cnt; ++i)
                            dst.midiEvents[i] = src.midiEvents[i];
                    }
                }
                if (dst.midiCount != nullptr) *dst.midiCount = cnt;
            } else {
                size_t cnt = 0;
                if (hasSrc && dst.dataCount != nullptr) {
                    const auto& src = ctx.subgraphBridge->inputs[extIdx];
                    if (isDataLikeSignal(src.type) && src.dataCount != nullptr) {
                        cnt = std::min(*src.dataCount, dst.dataEvents.size());
                        for (size_t i = 0; i < cnt; ++i)
                            dst.dataEvents[i] = src.dataEvents[i];
                    }
                }
                if (dst.dataCount != nullptr) *dst.dataCount = cnt;
            }
        } else {
            // sub.out_* -> receives subgraph input[0] and writes parent container output[extIdx]
            if (ctx.subgraphBridge == nullptr || extIdx >= ctx.subgraphBridge->outputs.size())
                return;
            const auto& src = inputs[0];
            auto& dst = ctx.subgraphBridge->outputs[extIdx];
            if constexpr (SigType == SignalType::Audio || SigType == SignalType::CV) {
                if ((dst.type == SignalType::Audio || dst.type == SignalType::CV) && dst.audioOrCv.size() >= n) {
                    for (size_t i = 0; i < n; ++i)
                        dst.audioOrCv[i] += src.audioOrCv[i];
                }
            } else if constexpr (SigType == SignalType::Midi) {
                if (dst.type == SignalType::Midi && src.midiCount != nullptr && dst.midiCount != nullptr) {
                    size_t w = *dst.midiCount;
                    const size_t inCnt = *src.midiCount;
                    for (size_t i = 0; i < inCnt && w < dst.midiEvents.size(); ++i)
                        dst.midiEvents[w++] = src.midiEvents[i];
                    *dst.midiCount = w;
                }
            } else {
                if (isDataLikeSignal(dst.type) && src.dataCount != nullptr && dst.dataCount != nullptr) {
                    size_t w = *dst.dataCount;
                    const size_t inCnt = *src.dataCount;
                    for (size_t i = 0; i < inCnt && w < dst.dataEvents.size(); ++i)
                        dst.dataEvents[w++] = src.dataEvents[i];
                    *dst.dataCount = w;
                }
            }
        }
    }

private:
    const char* typeId_;
    PortDescriptor portDesc_;
    std::atomic<uint32_t> portIndex_{0};
};

} // namespace

template <SignalType SigType, bool IsSubOut>
static void registerSubBoundary(NodeRegistry& registry, const char* typeId, const char* name, const char* portName)
{
    auto factory = [typeId, portName]() {
        return std::make_unique<SubgraphBoundaryNode<SigType, IsSubOut>>(typeId, portName);
    };
    auto probe = factory();
    const auto ports = probe->getPorts();
    const auto params = probe->getParameters();
    NodeMetadata meta{
        .typeId = typeId,
        .displayName = name,
        .category = "Subgraph",
        .ports = std::vector<PortDescriptor>(ports.begin(), ports.end()),
        .parameters = std::vector<ParameterDescriptor>(params.begin(), params.end()),
    };
    registry.registerNode(std::move(meta), std::move(factory));
}

void register_sub_in_audio(NodeRegistry& r)  { registerSubBoundary<SignalType::Audio, false>(r, "sub.in_audio",  "Subgraph Audio In",  "out"); }
void register_sub_out_audio(NodeRegistry& r) { registerSubBoundary<SignalType::Audio, true> (r, "sub.out_audio", "Subgraph Audio Out", "in"); }
void register_sub_in_cv(NodeRegistry& r)     { registerSubBoundary<SignalType::CV,    false>(r, "sub.in_cv",     "Subgraph CV In",     "out"); }
void register_sub_out_cv(NodeRegistry& r)    { registerSubBoundary<SignalType::CV,    true> (r, "sub.out_cv",    "Subgraph CV Out",    "in"); }
void register_sub_in_midi(NodeRegistry& r)   { registerSubBoundary<SignalType::Midi,  false>(r, "sub.in_midi",   "Subgraph MIDI In",   "out"); }
void register_sub_out_midi(NodeRegistry& r)  { registerSubBoundary<SignalType::Midi,  true> (r, "sub.out_midi",  "Subgraph MIDI Out",  "in"); }
void register_sub_in_data(NodeRegistry& r)   { registerSubBoundary<SignalType::Data,  false>(r, "sub.in_data",   "Subgraph Data In",   "out"); }
void register_sub_out_data(NodeRegistry& r)  { registerSubBoundary<SignalType::Data,  true> (r, "sub.out_data",  "Subgraph Data Out",  "in"); }

void registerSubgraphIoNodes(NodeRegistry& registry)
{
    register_sub_in_audio(registry);
    register_sub_out_audio(registry);
    register_sub_in_cv(registry);
    register_sub_out_cv(registry);
    register_sub_in_midi(registry);
    register_sub_out_midi(registry);
    register_sub_in_data(registry);
    register_sub_out_data(registry);
}

} // namespace plugit::nodes
