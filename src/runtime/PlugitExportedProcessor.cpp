#include "plugit/runtime/PlugitExportedProcessor.h"
#include <algorithm>

namespace plugit::runtime {

PlugitExportedProcessor::PlugitExportedProcessor(ExportedPluginSpec spec)
    : PlugitAudioProcessor(RuntimeConfig{
          .pluginName = spec.pluginName,
          .isSynth = spec.isSynth,
          .acceptsMidi = spec.acceptsMidi,
          .producesMidi = spec.producesMidi,
          .isMidiEffect = spec.isMidiEffect,
          .useStudio128Slots = false,
      })
    , spec_(std::move(spec))
{
    if (spec_.registerNodesFn != nullptr)
        spec_.registerNodesFn(registry_);

    if (!spec_.patchJson.empty()) {
        try {
            const auto j = nlohmann::json::parse(spec_.patchJson);
            patchDoc_.fromJson(j, registry_);
        } catch (...) {
            // Keep safe empty patch if embedded payload fails parse
        }
    }

    registeredParams_.reserve(spec_.parameters.size());
    lastAppliedSlotValues_.reserve(spec_.parameters.size());
    for (const auto& p : spec_.parameters) {
        const float minV = p.minValue;
        const float maxV = (p.maxValue > p.minValue) ? p.maxValue : (p.minValue + 1.0f);
        const float defV = std::clamp(p.defaultValue, minV, maxV);
        const float skew = std::max(0.05f, p.skew);
        const float interval = std::max(0.0f, p.step);

        auto* param = new juce::AudioParameterFloat(
            juce::ParameterID{juce::String(p.id), 1},
            juce::String(p.displayName),
            juce::NormalisableRange<float>(minV, maxV, interval, skew),
            defV,
            juce::AudioParameterFloatAttributes().withLabel(juce::String(p.unit)));
        registerRuntimeParameter(param);
    }

    // Populate initial execution tape & host latency right at construction time
    // (critical so hosts/pluginval querying getLatencySamples() before prepareToPlay see accurate PDC).
    recompileGraph();
}

int32_t PlugitExportedProcessor::resolveSlotForBinding(const model::ParameterBindingModel& binding) const noexcept
{
    for (size_t i = 0; i < spec_.parameters.size(); ++i) {
        if (spec_.parameters[i].targetNodeId == binding.targetNodeId
            && binding.targetParamName == spec_.parameters[i].targetParamName)
        {
            return static_cast<int32_t>(i);
        }
    }
    return -1;
}

void PlugitExportedProcessor::appendCustomTapeBindings(core::CompiledExecutionTape& tape)
{
    tape.paramBindings.clear();
    tape.paramTargetNodes.clear();

    for (size_t i = 0; i < spec_.parameters.size(); ++i) {
        const auto& ep = spec_.parameters[i];
        const auto* targetNode = patchDoc_.findNodeRecursive(ep.targetNodeId);
        if (!targetNode || !targetNode->processor)
            continue;

        const auto pDescs = targetNode->processor->getParameters();
        for (uint32_t pIdx = 0; pIdx < pDescs.size(); ++pIdx) {
            if (std::string_view(pDescs[pIdx].id) == ep.targetParamName) {
                std::vector<core::NodeProcessor*> targets;
                patchDoc_.collectTargetProcessors(ep.targetNodeId, targets);
                if (!targets.empty()) {
                    const size_t start = tape.paramTargetNodes.size();
                    for (auto* tp : targets)
                        tape.paramTargetNodes.push_back(tp);
                    tape.paramBindings.push_back(core::CompiledExecutionTape::ParamBindingRuntime{
                        static_cast<uint32_t>(i),
                        start,
                        targets.size(),
                        pIdx,
                        ep.minValue,
                        ep.maxValue,
                        ep.skew,
                    });
                }
                break;
            }
        }
    }
}

void PlugitExportedProcessor::syncRegisteredParametersFromPatch()
{
    for (size_t i = 0; i < spec_.parameters.size() && i < registeredParams_.size(); ++i) {
        const auto& ep = spec_.parameters[i];
        if (const auto* nm = patchDoc_.findNodeRecursive(ep.targetNodeId)) {
            if (const auto it = nm->params.find(ep.targetParamName); it != nm->params.end()) {
                if (auto* p = registeredParams_[i]) {
                    p->setValueNotifyingHost(p->convertTo0to1(it->second));
                    lastAppliedSlotValues_[i] = -1.0f;
                }
            }
        }
    }
}

void PlugitExportedProcessor::flushRegisteredParametersToPatch()
{
    for (size_t i = 0; i < spec_.parameters.size() && i < registeredParams_.size(); ++i) {
        if (const auto* p = registeredParams_[i]) {
            const auto& ep = spec_.parameters[i];
            patchDoc_.setNodeParam(ep.targetNodeId, ep.targetParamName, p->get(), false);
        }
    }
}

} // namespace plugit::runtime
