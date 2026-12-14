#include "plugit/nodes/CustomCppStubNode.h"
#include <algorithm>
#include <cmath>
#include <memory>
#include <vector>

namespace plugit::nodes {

namespace {

constexpr std::array<core::PortDescriptor, 4> kStubPorts = {{
    {"In L", core::SignalType::Audio, false},
    {"In R", core::SignalType::Audio, false},
    {"Out L", core::SignalType::Audio, true},
    {"Out R", core::SignalType::Audio, true},
}};

constexpr std::array<core::ParameterDescriptor, 1> kStubParams = {{
    {"gain", "Gain", 0.0f, 2.0f, 1.0f, 1.0f, "x", "", 0.0f},
}};

float sanitizeStub(float v) noexcept
{
    return std::isfinite(v) ? v : 0.0f;
}

} // namespace

CustomCppStudioStubNode::CustomCppStudioStubNode(std::string typeId)
    : typeId_(std::move(typeId))
{
}

std::span<const core::PortDescriptor> CustomCppStudioStubNode::getPorts() const noexcept
{
    return kStubPorts;
}

std::span<const core::ParameterDescriptor> CustomCppStudioStubNode::getParameters() const noexcept
{
    return kStubParams;
}

void CustomCppStudioStubNode::setParameter(uint32_t paramIndex, float plainValue) noexcept
{
    if (paramIndex == 0 && std::isfinite(plainValue))
        gain_.store(std::clamp(plainValue, 0.0f, 2.0f), std::memory_order_relaxed);
}

void CustomCppStudioStubNode::processSubBlock(const core::ProcessContext& ctx,
                                              std::span<const core::PortView> inputs,
                                              std::span<core::PortView> outputs) noexcept
{
    const float g = gain_.load(std::memory_order_relaxed);
    for (size_t s = 0; s < ctx.numSamples; ++s) {
        const float inL = (!inputs.empty() && s < inputs[0].audioOrCv.size())
                              ? sanitizeStub(inputs[0].audioOrCv[s])
                              : 0.0f;
        const float inR = (inputs.size() > 1 && s < inputs[1].audioOrCv.size())
                              ? sanitizeStub(inputs[1].audioOrCv[s])
                              : inL;
        if (!outputs.empty() && s < outputs[0].audioOrCv.size())
            outputs[0].audioOrCv[s] = sanitizeStub(inL * g);
        if (outputs.size() > 1 && s < outputs[1].audioOrCv.size())
            outputs[1].audioOrCv[s] = sanitizeStub(inR * g);
    }
}

void registerCustomCppStubIfMissing(NodeRegistry& registry,
                                    std::string_view typeId,
                                    std::string_view displayName)
{
    if (typeId.empty() || registry.contains(typeId))
        return;

    NodeMetadata meta;
    meta.typeId = std::string(typeId);
    meta.displayName = displayName.empty() ? std::string(typeId) : std::string(displayName);
    meta.category = "Custom";
    meta.ports.assign(kStubPorts.begin(), kStubPorts.end());
    meta.parameters.assign(kStubParams.begin(), kStubParams.end());

    const std::string ownedTypeId = meta.typeId;
    registry.registerNode(std::move(meta), [ownedTypeId]() -> std::unique_ptr<core::NodeProcessor> {
        return std::make_unique<CustomCppStudioStubNode>(ownedTypeId);
    });
}

} // namespace plugit::nodes
