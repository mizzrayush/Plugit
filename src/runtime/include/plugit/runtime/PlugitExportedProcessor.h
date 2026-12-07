#pragma once
#include "plugit/runtime/PlugitAudioProcessor.h"
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace plugit::runtime {

struct ExportedParamDesc {
    const char* id = "";
    const char* displayName = "";
    uint64_t targetNodeId = 0;
    const char* targetParamName = "";
    float minValue = 0.0f;
    float maxValue = 1.0f;
    float defaultValue = 0.5f;
    float skew = 1.0f;
    const char* unit = "";
    float step = 0.0f;
};

struct ExportedPluginSpec {
    const char* pluginName = "PlugitPlugin";
    bool isSynth = true;
    bool acceptsMidi = true;
    bool producesMidi = false;
    bool isMidiEffect = false;
    std::string_view patchJson;
    void (*registerNodesFn)(nodes::NodeRegistry&) = nullptr;
    std::vector<ExportedParamDesc> parameters;
};

// AudioProcessor hosting a self-contained exported Plugit patch with exact DAW parameters
// and Perform Mode UI (zero dependency on plugit_editor).
class PlugitExportedProcessor final : public PlugitAudioProcessor {
public:
    explicit PlugitExportedProcessor(ExportedPluginSpec spec);
    ~PlugitExportedProcessor() override = default;

    [[nodiscard]] int32_t resolveSlotForBinding(const model::ParameterBindingModel& binding) const noexcept override;

protected:
    void appendCustomTapeBindings(core::CompiledExecutionTape& tape) override;
    void syncRegisteredParametersFromPatch() override;
    void flushRegisteredParametersToPatch() override;

private:
    ExportedPluginSpec spec_;
};

} // namespace plugit::runtime
