#include "plugit/runtime/PlugitExportedProcessor.h"
#include "plugit/runtime/ParameterFormatting.h"
#include "plugit/runtime/PlugitLicensingHooks.h"
#include "plugit/nodes/AudioPlayerNode.h"
#include <algorithm>

namespace plugit::runtime {

namespace {

class ClapExportedFloatParameter final : public juce::AudioParameterFloat,
                                       public clap_juce_extensions::clap_juce_parameter_capabilities {
public:
    ClapExportedFloatParameter(PlugitAudioProcessor& owner,
                               uint32_t slotIdx,
                               bool polyModulatable,
                               const juce::ParameterID& pid,
                               const juce::String& name,
                               const juce::NormalisableRange<float>& range,
                               float defaultVal,
                               const juce::AudioParameterFloatAttributes& attrs)
        : juce::AudioParameterFloat(pid, name, range, defaultVal, attrs)
        , owner_(owner)
        , slotIdx_(slotIdx)
        , polyModulatable_(polyModulatable)
    {}

    bool supportsMonophonicModulation() override { return true; }
    bool supportsPolyphonicModulation() override { return polyModulatable_; }

    void applyMonophonicModulation(double amount) override
    {
        owner_.clapPolyModTable().setMonoModOffset(slotIdx_, static_cast<float>(amount));
    }

    void applyPolyphonicModulation(int32_t note_id,
                                   int16_t port_index,
                                   int16_t channel,
                                   int16_t key,
                                   double amount) override
    {
        owner_.clapPolyModTable().setPolyModOffset(
            note_id, port_index, channel, key, slotIdx_, static_cast<float>(amount));
    }

private:
    PlugitAudioProcessor& owner_;
    uint32_t slotIdx_ = 0;
    bool polyModulatable_ = false;
};

class PeriodicLicenseTimer final : public juce::Timer {
public:
    explicit PeriodicLicenseTimer(PlugitExportedProcessor& owner) : owner_(owner) {}
    void timerCallback() override { owner_.runPeriodicLicenseCheck(); }

private:
    PlugitExportedProcessor& owner_;
};

} // namespace

PlugitExportedProcessor::PlugitExportedProcessor(ExportedPluginSpec spec)
    : PlugitAudioProcessor(RuntimeConfig{
          .pluginName = spec.pluginName,
          .isSynth = spec.isSynth,
          .acceptsMidi = spec.acceptsMidi,
          .producesMidi = spec.producesMidi,
          .isMidiEffect = spec.isMidiEffect,
          .useStudio128Slots = false,
          .companyName = spec.companyName ? spec.companyName : "Plugit",
          .auxOutputBusCount = spec.auxOutputBusCount,
          .auxOutputStereoFallback = spec.auxOutputStereoFallback,
          .supportsMidi2 = spec.supportsMidi2,
          .runtimeAssetPolicy = spec.runtimeAssetPolicy ? spec.runtimeAssetPolicy : "embed",
          .realtimeOversampling = spec.realtimeOversampling,
          .offlineOversampling = spec.offlineOversampling,
          .exposeHqOversamplingHeader = spec.exposeHqOversamplingHeader,
          .enableNetworking = spec.enableNetworking,
          .licensingUi = spec.licensingUi,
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

        const ParamFormatSpec fmtSpec{
            minV, maxV, defV, skew,
            p.unit ? p.unit : "",
            interval,
            p.choiceLabels ? p.choiceLabels : ""
        };
        auto attrs = juce::AudioParameterFloatAttributes()
            .withLabel(juce::String(p.unit ? p.unit : ""))
            .withStringFromValueFunction([fmtSpec](float val, int) {
                return juce::String(formatParameterValue(fmtSpec, val));
            })
            .withValueFromStringFunction([fmtSpec](const juce::String& text) {
                float parsed = fmtSpec.defaultValue;
                if (parseParameterValue(fmtSpec, text.toStdString(), parsed))
                    return parsed;
                return fmtSpec.defaultValue;
            });

        const uint32_t slotIdx = static_cast<uint32_t>(registeredParams_.size());
        auto* param = new ClapExportedFloatParameter(
            *this,
            slotIdx,
            p.polyModulatable,
            juce::ParameterID{juce::String(p.id), 1},
            juce::String(p.displayName),
            juce::NormalisableRange<float>(minV, maxV, interval, skew),
            defV,
            attrs);
        registerRuntimeParameter(param);
    }

    // Populate initial execution tape & host latency right at construction time
    // (critical so hosts/pluginval querying getLatencySamples() before prepareToPlay see accurate PDC).
    recompileGraph();

    if (spec_.onLicenseLoadFn != nullptr) {
        licenseAuthorized_.store(spec_.onLicenseLoadFn(
            spec_.pluginName ? spec_.pluginName : "",
            spec_.companyName ? spec_.companyName : "",
            spec_.bundleId ? spec_.bundleId : "",
            spec_.version ? spec_.version : "1.0.0"), std::memory_order_release);
    }
#if defined(PLUGIT_CUSTOM_LICENSING) && PLUGIT_CUSTOM_LICENSING
    else {
        const licensing::LicenseContext licCtx{
            spec_.pluginName ? spec_.pluginName : "",
            spec_.companyName ? spec_.companyName : "",
            spec_.bundleId ? spec_.bundleId : "",
            spec_.version ? spec_.version : "1.0.0"
        };
        licensing::LicenseState licState{};
        licenseAuthorized_.store(licensing::invokeOnLoad(licCtx, licState) && licState.authorized,
                                 std::memory_order_release);
    }
#endif

    const bool hasPeriodicHook = (spec_.onLicensePeriodicCheckFn != nullptr)
#if defined(PLUGIT_CUSTOM_LICENSING) && PLUGIT_CUSTOM_LICENSING
        || (spec_.onLicenseLoadFn == nullptr)
#endif
        ;
    if (hasPeriodicHook && juce::MessageManager::getInstanceWithoutCreating() != nullptr) {
        periodicLicenseTimer_ = std::make_unique<PeriodicLicenseTimer>(*this);
        periodicLicenseTimer_->startTimer(60000);
    }
}

PlugitExportedProcessor::~PlugitExportedProcessor()
{
    if (periodicLicenseTimer_)
        periodicLicenseTimer_->stopTimer();
    periodicLicenseTimer_.reset();
}

void PlugitExportedProcessor::runPeriodicLicenseCheck() noexcept
{
    if (spec_.onLicensePeriodicCheckFn != nullptr) {
        const bool ok = spec_.onLicensePeriodicCheckFn(
            spec_.pluginName ? spec_.pluginName : "",
            spec_.companyName ? spec_.companyName : "",
            spec_.bundleId ? spec_.bundleId : "",
            spec_.version ? spec_.version : "1.0.0");
        licenseAuthorized_.store(ok, std::memory_order_release);
        return;
    }
#if defined(PLUGIT_CUSTOM_LICENSING) && PLUGIT_CUSTOM_LICENSING
    const licensing::LicenseContext licCtx{
        spec_.pluginName ? spec_.pluginName : "",
        spec_.companyName ? spec_.companyName : "",
        spec_.bundleId ? spec_.bundleId : "",
        spec_.version ? spec_.version : "1.0.0"
    };
    licensing::LicenseState licState{};
    const bool ok = licensing::invokeOnPeriodicCheck(licCtx, licState) && licState.authorized;
    licenseAuthorized_.store(ok, std::memory_order_release);
#endif
}

void PlugitExportedProcessor::prepareToPlay(double sampleRate, int samplesPerBlock)
{
    PlugitAudioProcessor::prepareToPlay(sampleRate, samplesPerBlock);

    // 7.96: ensure any async file/IR/sampler nodes loading assets finish before
    // the first audio callback so exported plugins play immediately.
    auto waitGraph = [](auto& self, const std::vector<model::NodeModel>& nodes) -> void {
        for (const auto& nm : nodes) {
            if (nm.processor)
                (void)nm.processor->waitForPendingWork(4000);
            if (nm.subgraph != nullptr)
                self(self, nm.subgraph->nodes());
        }
    };
    {
        std::lock_guard<std::mutex> lock(modelMutex_);
        waitGraph(waitGraph, patchDoc_.nodes());
    }

    // 7.41: apply the default preset on the first prepare only, and never over
    // a state the host restored.
    if (!defaultPresetApplied_ && !hostStateRestored_
        && spec_.defaultPresetIndex >= 0
        && static_cast<size_t>(spec_.defaultPresetIndex) < spec_.presets.size()) {
        defaultPresetApplied_ = true;
        (void)applyFactoryPresetByIndex(static_cast<size_t>(spec_.defaultPresetIndex));
    }
    defaultPresetApplied_ = true;
}

void PlugitExportedProcessor::setStateInformation(const void* data, int sizeInBytes)
{
    PlugitAudioProcessor::setStateInformation(data, sizeInBytes);
    hostStateRestored_ = true;
}

int PlugitExportedProcessor::getNumPrograms()
{
    return std::max(1, static_cast<int>(spec_.presets.size()));
}

int PlugitExportedProcessor::getCurrentProgram()
{
    if (spec_.presets.empty())
        return 0;
    const int idx = activePresetIndex_.load(std::memory_order_acquire);
    return (idx >= 0 && static_cast<size_t>(idx) < spec_.presets.size()) ? idx : 0;
}

void PlugitExportedProcessor::setCurrentProgram(int index)
{
    if (index >= 0 && static_cast<size_t>(index) < spec_.presets.size())
        (void)applyFactoryPresetByIndex(static_cast<size_t>(index));
}

const juce::String PlugitExportedProcessor::getProgramName(int index)
{
    if (spec_.presets.empty())
        return (index == 0) ? juce::String("Default") : juce::String();
    if (index >= 0 && static_cast<size_t>(index) < spec_.presets.size()) {
        const char* nm = spec_.presets[static_cast<size_t>(index)].name;
        return juce::String(nm ? nm : "");
    }
    return {};
}

std::vector<PlugitAudioProcessor::RuntimeFactoryPreset> PlugitExportedProcessor::runtimeFactoryPresets() const
{
    std::vector<RuntimeFactoryPreset> out;
    out.reserve(spec_.presets.size());
    for (const auto& p : spec_.presets)
        out.push_back({p.id, p.name, p.category, p.author});
    return out;
}

std::string PlugitExportedProcessor::activeFactoryPresetName() const
{
    const int idx = activePresetIndex_.load(std::memory_order_acquire);
    if (idx < 0 || static_cast<size_t>(idx) >= spec_.presets.size())
        return {};
    const auto& preset = spec_.presets[static_cast<size_t>(idx)];
    // 7.42: once any exposed value moves, the preset name no longer describes
    // what is heard, so the header clears it.
    for (const auto& value : preset.values) {
        for (size_t i = 0; i < spec_.parameters.size() && i < registeredParams_.size(); ++i) {
            if (spec_.parameters[i].id == nullptr || value.exposedId == nullptr)
                continue;
            if (std::string_view(value.exposedId) != spec_.parameters[i].id)
                continue;
            if (auto* param = registeredParams_[i]) {
                const auto* base = static_cast<const juce::AudioProcessorParameter*>(param);
                if (std::abs(base->getValue() - static_cast<float>(value.normalizedValue)) > 1.0e-4f)
                    return {};
            }
            break;
        }
    }
    return preset.name;
}

bool PlugitExportedProcessor::applyRuntimeFactoryPreset(const std::string& presetId)
{
    for (size_t i = 0; i < spec_.presets.size(); ++i) {
        if (presetId == spec_.presets[i].id)
            return applyFactoryPresetByIndex(i);
    }
    return false;
}

bool PlugitExportedProcessor::applyFactoryPresetByIndex(size_t index)
{
    if (index >= spec_.presets.size())
        return false;

    struct PendingParamWrite {
        uint64_t nodeId = 0;
        const char* paramName = "";
        float plain = 0.0f;
    };
    const auto& preset = spec_.presets[index];
    std::vector<PendingParamWrite> pendingWrites;
    pendingWrites.reserve(preset.values.size());

    // Emit balanced DAW host gestures outside modelMutex_ (7.81).
    for (const auto& value : preset.values) {
        for (size_t i = 0; i < spec_.parameters.size() && i < registeredParams_.size(); ++i) {
            if (value.exposedId == nullptr || spec_.parameters[i].id == nullptr)
                continue;
            if (std::string_view(value.exposedId) != spec_.parameters[i].id)
                continue;
            const float normalized = static_cast<float>(std::clamp(value.normalizedValue, 0.0, 1.0));
            if (auto* param = registeredParams_[i]) {
                const float plain = param->convertFrom0to1(normalized);
                param->beginChangeGesture();
                param->setValueNotifyingHost(normalized);
                param->endChangeGesture();
                pendingWrites.push_back({spec_.parameters[i].targetNodeId,
                                         spec_.parameters[i].targetParamName,
                                         plain});
            }
            break;
        }
    }

    {
        std::lock_guard<std::mutex> lock(modelMutex_);
        activePresetIndex_.store(static_cast<int>(index), std::memory_order_release);
        patchDoc_.scene().activeDevicePresetName = preset.name;
        for (const auto& w : pendingWrites)
            patchDoc_.setNodeParam(w.nodeId, w.paramName, w.plain, false);

        std::vector<core::NodeProcessor*> targets;
        for (const auto& wv : preset.widgets) {
            auto* widget = patchDoc_.scene().findWidget(wv.widgetId);
            if (widget == nullptr)
                continue;
            if (wv.hasTextValue)
                widget->label = wv.textValue != nullptr ? wv.textValue : "";
            if (wv.targetParamName != nullptr && wv.targetParamName[0] != '\0') {
                uint64_t nodeId = 0;
                if (widget->binding.targetNodeId != 0 && widget->binding.targetParamName == wv.targetParamName)
                    nodeId = widget->binding.targetNodeId;
                else if (widget->bindingY.targetNodeId != 0 && widget->bindingY.targetParamName == wv.targetParamName)
                    nodeId = widget->bindingY.targetNodeId;
                if (nodeId != 0) {
                    const float plainVal = static_cast<float>(wv.value);
                    patchDoc_.setNodeParam(nodeId, wv.targetParamName, plainVal, false);
                    targets.clear();
                    patchDoc_.collectTargetProcessors(nodeId, targets);
                    for (auto* tp : targets) {
                        if (tp == nullptr)
                            continue;
                        const auto descs = tp->getParameters();
                        for (uint32_t pIdx = 0; pIdx < descs.size(); ++pIdx) {
                            if (std::string_view(descs[pIdx].id) == wv.targetParamName) {
                                tp->setParameter(pIdx, plainVal);
                                break;
                            }
                        }
                    }
                }
            }
        }
    }
    return true;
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
    // Caller may hold modelMutex_; collect normalized values without calling host notifier under lock.
    for (size_t i = 0; i < spec_.parameters.size() && i < registeredParams_.size(); ++i) {
        const auto& ep = spec_.parameters[i];
        if (const auto* nm = patchDoc_.findNodeRecursive(ep.targetNodeId)) {
            if (const auto it = nm->params.find(ep.targetParamName); it != nm->params.end()) {
                if (auto* p = registeredParams_[i])
                    static_cast<juce::AudioProcessorParameter*>(p)->setValue(p->convertTo0to1(it->second));
            }
        }
    }
    triggerParamResync();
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
