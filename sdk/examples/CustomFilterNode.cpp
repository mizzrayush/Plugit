#include "plugit_sdk/PlugitNodeSdk.h"
#include <algorithm>
#include <array>
#include <cmath>

PLUGIT_NODE_SDK_DECLARE_ABI(1);

namespace plugit::examples {

// Zero-delay-feedback 1-pole / 2-pole state-variable custom filter (LP / BP / HP).
class CustomFilterNode final : public plugit::sdk::CustomNodeBase {
public:
    static constexpr const char* kTypeId = "com.plugit.examples.svf_filter";
    static constexpr const char* kDisplayName = "Custom ZDF SVF";
    static constexpr const char* kCategory = "Custom";

    CustomFilterNode() noexcept
    {
        initParamDefaults();
    }

    [[nodiscard]] const char* getTypeId() const noexcept override { return kTypeId; }

    [[nodiscard]] std::span<const plugit::sdk::PortSpec> getPorts() const noexcept override
    {
        static constexpr std::array<plugit::sdk::PortSpec, 5> kPorts = {{
            plugit::sdk::audioIn("In L"),
            plugit::sdk::audioIn("In R"),
            plugit::sdk::cvIn("Cutoff CV"),
            plugit::sdk::audioOut("Out L"),
            plugit::sdk::audioOut("Out R"),
        }};
        return kPorts;
    }

    [[nodiscard]] std::span<const plugit::sdk::ParamSpec> getParameters() const noexcept override
    {
        static constexpr std::array<plugit::sdk::ParamSpec, 3> kParams = {{
            plugit::sdk::floatParam("cutoff", "Cutoff", 20.0f, 20000.0f, 1800.0f, 0.3f, "Hz"),
            plugit::sdk::floatParam("res", "Resonance", 0.05f, 0.98f, 0.25f, 1.0f, ""),
            plugit::sdk::choiceParam("mode", "Mode", "LP|BP|HP", 0, 3),
        }};
        return kParams;
    }

    void onReset() noexcept override
    {
        ic1L_ = ic2L_ = ic1R_ = ic2R_ = 0.0f;
    }

    void processSubBlock(
        const plugit::sdk::ProcessContext& ctx,
        std::span<const plugit::sdk::PortView> inputs,
        std::span<plugit::sdk::PortView> outputs) noexcept override
    {
        constexpr float kPi = 3.14159265358979323846f;
        const size_t n = ctx.numSamples;
        const double sr = std::max(8000.0, ctx.sampleRate > 0.0 ? ctx.sampleRate : sampleRate());
        const float baseCutoff = std::clamp(paramValue(0, 1800.0f), 20.0f, static_cast<float>(sr * 0.45));
        const float qRes = std::clamp(paramValue(1, 0.25f), 0.05f, 0.98f);
        const float kDamp = 2.0f * (1.0f - qRes);
        const int mode = std::clamp(static_cast<int>(std::lround(paramValue(2, 0.0f))), 0, 2);

        for (size_t s = 0; s < n; ++s) {
            const float cv = (inputs.size() > 2 && s < inputs[2].audioOrCv.size()) ? sanitize(inputs[2].audioOrCv[s]) : 0.0f;
            const float fc = std::clamp(baseCutoff * std::exp2(std::clamp(cv, -5.0f, 5.0f)), 20.0f, static_cast<float>(sr * 0.45));
            const float g = std::tan(kPi * fc / static_cast<float>(sr));
            const float a1 = 1.0f / (1.0f + g * (g + kDamp));
            const float a2 = g * a1;
            const float a3 = g * a2;

            auto step = [&](float v0, float& ic1eq, float& ic2eq) noexcept -> float {
                const float v3 = v0 - ic2eq;
                const float v1 = a1 * ic1eq + a2 * v3;
                const float v2 = ic2eq + a2 * ic1eq + a3 * v3;
                ic1eq = 2.0f * v1 - ic1eq;
                ic2eq = 2.0f * v2 - ic2eq;
                if (mode == 1) return v1;
                if (mode == 2) return v0 - kDamp * v1 - v2;
                return v2;
            };

            const float inL = (inputs.size() > 0 && s < inputs[0].audioOrCv.size()) ? sanitize(inputs[0].audioOrCv[s]) : 0.0f;
            const float inR = (inputs.size() > 1 && s < inputs[1].audioOrCv.size()) ? sanitize(inputs[1].audioOrCv[s]) : inL;

            if (outputs.size() > 0 && s < outputs[0].audioOrCv.size())
                outputs[0].audioOrCv[s] = sanitize(step(inL, ic1L_, ic2L_));
            if (outputs.size() > 1 && s < outputs[1].audioOrCv.size())
                outputs[1].audioOrCv[s] = sanitize(step(inR, ic1R_, ic2R_));
        }
    }

private:
    float ic1L_ = 0.0f;
    float ic2L_ = 0.0f;
    float ic1R_ = 0.0f;
    float ic2R_ = 0.0f;
};

} // namespace plugit::examples

PLUGIT_REGISTER_CUSTOM_NODE(
    plugit::examples::CustomFilterNode,
    "com.plugit.examples.svf_filter",
    "Custom ZDF SVF",
    "Custom")
