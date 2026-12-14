#include "plugit_sdk/PlugitNodeSdk.h"
#include <algorithm>
#include <array>
#include <cmath>

PLUGIT_NODE_SDK_DECLARE_ABI(1);

namespace plugit::examples {

class CustomSaturatorNode final : public plugit::sdk::CustomNodeBase {
public:
    static constexpr const char* kTypeId = "com.plugit.examples.saturator";
    static constexpr const char* kDisplayName = "Custom Saturator";
    static constexpr const char* kCategory = "Custom";

    CustomSaturatorNode() noexcept
    {
        initParamDefaults();
    }

    [[nodiscard]] const char* getTypeId() const noexcept override { return kTypeId; }

    [[nodiscard]] std::span<const plugit::sdk::PortSpec> getPorts() const noexcept override
    {
        static constexpr std::array<plugit::sdk::PortSpec, 4> kPorts = {{
            plugit::sdk::audioIn("In L"),
            plugit::sdk::audioIn("In R"),
            plugit::sdk::audioOut("Out L"),
            plugit::sdk::audioOut("Out R"),
        }};
        return kPorts;
    }

    [[nodiscard]] std::span<const plugit::sdk::ParamSpec> getParameters() const noexcept override
    {
        static constexpr std::array<plugit::sdk::ParamSpec, 3> kParams = {{
            plugit::sdk::floatParam("drive", "Drive", 1.0f, 12.0f, 2.5f, 0.7f, "x"),
            plugit::sdk::floatParam("bias", "Warm Bias", -0.4f, 0.4f, 0.0f, 1.0f, ""),
            plugit::sdk::floatParam("mix", "Dry/Wet Mix", 0.0f, 1.0f, 1.0f, 1.0f, ""),
        }};
        return kParams;
    }

    void processSubBlock(
        const plugit::sdk::ProcessContext& ctx,
        std::span<const plugit::sdk::PortView> inputs,
        std::span<plugit::sdk::PortView> outputs) noexcept override
    {
        const size_t n = ctx.numSamples;
        const float drive = std::clamp(paramValue(0, 2.5f), 1.0f, 12.0f);
        const float bias = std::clamp(paramValue(1, 0.0f), -0.4f, 0.4f);
        const float mix = std::clamp(paramValue(2, 1.0f), 0.0f, 1.0f);
        const float invNorm = 1.0f / std::max(0.25f, std::tanh(drive));
        const float biasCenter = std::tanh(drive * bias) * invNorm;

        for (size_t s = 0; s < n; ++s) {
            const float inL = (inputs.size() > 0 && s < inputs[0].audioOrCv.size()) ? sanitize(inputs[0].audioOrCv[s]) : 0.0f;
            const float inR = (inputs.size() > 1 && s < inputs[1].audioOrCv.size()) ? sanitize(inputs[1].audioOrCv[s]) : inL;

            const float satL = std::tanh(drive * (inL + bias)) * invNorm - biasCenter;
            const float satR = std::tanh(drive * (inR + bias)) * invNorm - biasCenter;

            if (outputs.size() > 0 && s < outputs[0].audioOrCv.size())
                outputs[0].audioOrCv[s] = sanitize(inL + mix * (satL - inL));
            if (outputs.size() > 1 && s < outputs[1].audioOrCv.size())
                outputs[1].audioOrCv[s] = sanitize(inR + mix * (satR - inR));
        }
    }
};

} // namespace plugit::examples

PLUGIT_REGISTER_CUSTOM_NODE(
    plugit::examples::CustomSaturatorNode,
    "com.plugit.examples.saturator",
    "Custom Saturator",
    "Custom")
