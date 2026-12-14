#pragma once
#include "plugit/core/NodeProcessor.h"
#include "plugit/nodes/NodeRegistry.h"
#include <array>
#include <atomic>
#include <string>
#include <string_view>

namespace plugit::nodes {

// Studio-side pass-through preview stub for attached custom C++ SDK nodes (`sdk/include/plugit_sdk/PlugitNodeSdk.h`).
// Real custom DSP runs natively when compiled via Direct Export (`ManifestCodegen` OBJECT library).
class CustomCppStudioStubNode final : public core::NodeProcessor {
public:
    explicit CustomCppStudioStubNode(std::string typeId);

    [[nodiscard]] const char* getTypeId() const noexcept override { return typeId_.c_str(); }
    [[nodiscard]] std::span<const core::PortDescriptor> getPorts() const noexcept override;
    [[nodiscard]] std::span<const core::ParameterDescriptor> getParameters() const noexcept override;

    void prepare(double /*sampleRate*/, size_t /*maxSubBlockSize*/) override {}
    void reset() noexcept override {}

    void setParameter(uint32_t paramIndex, float plainValue) noexcept override;
    [[nodiscard]] float gain() const noexcept { return gain_.load(std::memory_order_relaxed); }

    void processSubBlock(const core::ProcessContext& ctx,
                         std::span<const core::PortView> inputs,
                         std::span<core::PortView> outputs) noexcept override;

private:
    std::string typeId_;
    std::atomic<float> gain_{1.0f};
};

// Registers a Studio stub factory for `typeId` if the registry does not already hold it.
void registerCustomCppStubIfMissing(NodeRegistry& registry,
                                    std::string_view typeId,
                                    std::string_view displayName);

} // namespace plugit::nodes
