#include "plugit/runtime/PlugitAudioProcessor.h"
#include "plugit/model/FactoryPresetCapture.h"
#include "plugit/runtime/JuceAudioCodecBridge.h"
#include "plugit/runtime/UserPresetStore.h"
#include "plugit/core/dsp/PathSandbox.h"
#include "plugit/nodes/FileInfoNode.h"
#include "plugit/nodes/FolderListNode.h"
#include "plugit/runtime/PlugitPerformEditor.h"
#include "plugit/runtime/LiveSceneRuntime.h"
#include "plugit/runtime/Vst3PluginScanner.h"
#include "plugit/runtime/Vst3WorkerSupervisor.h"
#include "plugit/core/dsp/DspMath.h"
#include "plugit/nodes/AraNodes.h"
#include "plugit/nodes/SceneNodes.h"
#include <algorithm>
#include <chrono>
#include <cmath>

namespace plugit::runtime {

namespace {

class DynamicSlotParameter final : public juce::AudioParameterFloat {
public:
    DynamicSlotParameter(const juce::ParameterID& pid, const juce::String& defaultName)
        : juce::AudioParameterFloat(
              pid, defaultName,
              juce::NormalisableRange<float>(0.0f, 1.0f, 0.0f, 1.0f), 0.5f)
        , fallbackName_(defaultName)
        , dynamicName_(defaultName)
    {}

    juce::String getName(int maximumStringLength) const override
    {
        const juce::SpinLock::ScopedLockType lock(nameLock_);
        const auto& s = dynamicName_.isEmpty() ? fallbackName_ : dynamicName_;
        return (maximumStringLength > 0 && s.length() > maximumStringLength)
            ? s.substring(0, maximumStringLength)
            : s;
    }

    bool setDynamicName(const juce::String& nextName)
    {
        const juce::SpinLock::ScopedLockType lock(nameLock_);
        const juce::String target = nextName.isEmpty() ? fallbackName_ : nextName;
        if (dynamicName_ == target)
            return false;
        dynamicName_ = target;
        return true;
    }

private:
    mutable juce::SpinLock nameLock_;
    juce::String fallbackName_;
    juce::String dynamicName_;
};

float normToPlain(float norm, float minVal, float maxVal, float skew) noexcept
{
    const float clamped = std::clamp(norm, 0.0f, 1.0f);
    const float safeSkew = std::max(0.05f, skew);
    const float proportion = std::pow(clamped, 1.0f / safeSkew);
    return minVal + (maxVal - minVal) * proportion;
}

float plainToNorm(float plain, float minVal, float maxVal, float skew) noexcept
{
    const float range = std::max(1.0e-6f, maxVal - minVal);
    const float prop = std::clamp((plain - minVal) / range, 0.0f, 1.0f);
    const float safeSkew = std::max(0.05f, skew);
    return std::clamp(std::pow(prop, safeSkew), 0.0f, 1.0f);
}

} // namespace

PlugitAudioProcessor::BusesProperties PlugitAudioProcessor::makeBusesProperties(const RuntimeConfig& cfg)
{
    if (cfg.isMidiEffect) {
        return BusesProperties()
            .withInput("Input", juce::AudioChannelSet::stereo(), false)
            .withOutput("Output", juce::AudioChannelSet::stereo(), false);
    }
    auto bp = BusesProperties()
        .withInput("Input", juce::AudioChannelSet::stereo(), true)
        .withInput("Sidechain 1", juce::AudioChannelSet::stereo(), false)
        .withInput("Sidechain 2", juce::AudioChannelSet::stereo(), false)
        .withInput("Sidechain 3", juce::AudioChannelSet::stereo(), false)
        .withInput("Sidechain 4", juce::AudioChannelSet::stereo(), false)
        .withOutput("Output", juce::AudioChannelSet::stereo(), true);
    const int auxCount = std::clamp(cfg.auxOutputBusCount, 0, static_cast<int>(core::kMaxAuxOutputBuses));
    for (int b = 0; b < auxCount; ++b) {
        const int chLo = 3 + b * 2;
        const int chHi = chLo + 1;
        bp.addBus(false, "Out " + juce::String(chLo) + "-" + juce::String(chHi), juce::AudioChannelSet::stereo(), false);
    }
    return bp;
}

PlugitAudioProcessor::PlugitAudioProcessor(RuntimeConfig config)
    : AudioProcessor(makeBusesProperties(config))
    , config_(std::move(config))
{
    registerJuceAudioCodecs();
    polyModTable_ = std::make_unique<core::ClapPolyModTable>();
    subBlockMidiScratch_.reserve(core::kMaxEventsPerSubBlock);
    osMidiScratch_.reserve(core::kMaxEventsPerSubBlock);
    auxOversampleScratch_ = std::make_unique<OversampleAuxScratch>();
    softSafetyLimiterEnabled_.store(config_.useStudio128Slots, std::memory_order_relaxed);
    realtimeOsFactor_.store(clampOversampleFactor(config_.realtimeOversampling), std::memory_order_relaxed);
    offlineOsFactor_.store(clampOversampleFactor(config_.offlineOversampling), std::memory_order_relaxed);
    midiOutSwap_.ensureSize(4096);

    if (config_.useStudio128Slots) {
        registeredParams_.reserve(core::kMaxStudioDawParameters);
        lastAppliedSlotValues_.assign(core::kMaxStudioDawParameters, -1.0f);
        for (size_t i = 0; i < core::kMaxStudioDawParameters; ++i) {
            const auto numStr = juce::String(static_cast<int>(i + 1)).paddedLeft('0', 3);
            const auto id = "param_" + numStr;
            const auto name = "Param " + numStr;
            auto* p = new DynamicSlotParameter(juce::ParameterID{id, 1}, name);
            registerRuntimeParameter(p);
        }
    }

    liveSceneRuntime_ = std::make_unique<LiveSceneRuntime>();
    globalBusBank_ = std::make_unique<core::BusBank>();
    globalBusBank_->reset();

    if (config_.useStudio128Slots) {
        vst3Supervisor_ = std::make_unique<Vst3WorkerSupervisor>();
        vst3Supervisor_->onLatencyOrStatusChanged = [this](uint64_t) {
            pendingVst3Recompile_.store(true, std::memory_order_release);
        };
        vst3Scanner_ = std::make_unique<Vst3PluginScanner>();
        vst3Scanner_->loadCachedCatalogAndBlacklist();
    }

    startTimerHz(30);
}

void PlugitAudioProcessor::registerRuntimeParameter(juce::AudioParameterFloat* param)
{
    registeredParams_.push_back(param);
    lastAppliedSlotValues_.push_back(-1.0f);
    addParameter(param);
}

void PlugitAudioProcessor::appendCustomTapeBindings(core::CompiledExecutionTape&)
{
}

void PlugitAudioProcessor::syncRegisteredParametersFromPatch()
{
    if (!config_.useStudio128Slots)
        return;

    std::array<juce::String, core::kMaxStudioDawParameters> desired;
    for (const auto& w : patchDoc_.scene().widgets) {
        auto assignSlot = [&](const model::ParameterBindingModel& b, const juce::String& axisTag) {
            if (b.dawSlotIndex < 0 || static_cast<size_t>(b.dawSlotIndex) >= core::kMaxStudioDawParameters)
                return;
            if (b.targetNodeId == 0 && b.exposedParamId.empty())
                return;
            juce::String lbl = w.label.empty() ? juce::String(b.targetParamName) : juce::String(w.label);
            if (!axisTag.isEmpty())
                lbl += " " + axisTag;
            desired[static_cast<size_t>(b.dawSlotIndex)] = lbl;
        };
        assignSlot(w.binding, {});
        if (w.kind == model::SceneWidgetKind::XYPad || w.kind == model::SceneWidgetKind::ShaderOrb)
            assignSlot(w.bindingY, "Y");
    }
    for (const auto& b : patchDoc_.bindings()) {
        if (b.dawSlotIndex >= 0 && static_cast<size_t>(b.dawSlotIndex) < core::kMaxStudioDawParameters) {
            auto& slotStr = desired[static_cast<size_t>(b.dawSlotIndex)];
            if (slotStr.isEmpty()) {
                if (!b.label.empty())
                    slotStr = juce::String(b.label);
                else if (!b.targetParamName.empty())
                    slotStr = juce::String(b.targetParamName);
            }
        }
    }

    // Disambiguate duplicate active labels cleanly (e.g. "Cutoff [2]")
    std::unordered_map<std::string, int> counts;
    for (size_t i = 0; i < core::kMaxStudioDawParameters; ++i) {
        if (desired[i].isEmpty())
            continue;
        const std::string key = desired[i].toStdString();
        const int idx = ++counts[key];
        if (idx > 1)
            desired[i] += " [" + juce::String(idx) + "]";
    }

    for (size_t i = 0; i < core::kMaxStudioDawParameters && i < registeredParams_.size(); ++i) {
        if (auto* dp = dynamic_cast<DynamicSlotParameter*>(registeredParams_[i]))
            dp->setDynamicName(desired[i]);
    }
}

PlugitAudioProcessor::~PlugitAudioProcessor()
{
    stopTimer();
    if (vst3Scanner_) vst3Scanner_->cancelScan();
    if (vst3Supervisor_) vst3Supervisor_->shutdownAll();
    liveSceneRuntime_.reset();
    reclaimer_.publish(nullptr, patchDoc_.takePendingRetiredNodes(), patchDoc_.takePendingRetiredResources());
    reclaimer_.reclaim();
    vst3Supervisor_.reset();
    vst3Scanner_.reset();
}

void PlugitAudioProcessor::prepareToPlay(double sampleRate, int)
{
    currentSampleRate_.store(std::max(8000.0, sampleRate), std::memory_order_relaxed);
    totalSamplesProcessed_ = 0;
    midiOutSwap_.ensureSize(4096);
    graphOversampler_.setFilterMode(osFilterMode_.load(std::memory_order_acquire));
    graphOversampler_.reset();
    if (auxOversampleScratch_) {
        const auto m = osFilterMode_.load(std::memory_order_acquire);
        for (auto& d : auxOversampleScratch_->decimators) {
            d.setFilterMode(m);
            d.reset();
        }
    }
    if (globalBusBank_)
        globalBusBank_->reset();
    const double srNow = currentSampleRate_.load(std::memory_order_relaxed);
    visualTelemetry_.prepare(srNow);
    spatialAudioEngine_.setSampleRate(srNow);
    recompileGraph();
}

void PlugitAudioProcessor::setRealtimeOversampling(int factor)
{
    const int clamped = clampOversampleFactor(factor);
    if (realtimeOsFactor_.exchange(clamped, std::memory_order_relaxed) != clamped)
        recompileGraph();
}

void PlugitAudioProcessor::setOfflineOversampling(int factor)
{
    const int clamped = clampOversampleFactor(factor);
    if (offlineOsFactor_.exchange(clamped, std::memory_order_relaxed) != clamped && isNonRealtime())
        recompileGraph();
}

void PlugitAudioProcessor::setOversampleFilterMode(core::dsp::OversampleFilterMode mode)
{
    if (osFilterMode_.exchange(mode, std::memory_order_release) != mode) {
        // Audio thread safely polls osFilterMode_ and updates oversamplers on the RT thread.
        recompileGraph();
    }
}

void PlugitAudioProcessor::setNonRealtime(bool nonRealtime) noexcept
{
    const bool prev = isNonRealtime();
    juce::AudioProcessor::setNonRealtime(nonRealtime);
    if (prev != nonRealtime
        && realtimeOsFactor_.load(std::memory_order_relaxed) != offlineOsFactor_.load(std::memory_order_relaxed))
    {
        pendingNonRealtimeRecompile_.store(true, std::memory_order_release);
    }
}

int PlugitAudioProcessor::effectiveOversamplingFactor() const noexcept
{
    return clampOversampleFactor(isNonRealtime()
        ? offlineOsFactor_.load(std::memory_order_relaxed)
        : realtimeOsFactor_.load(std::memory_order_relaxed));
}

void PlugitAudioProcessor::releaseResources()
{
}

bool PlugitAudioProcessor::isBusesLayoutSupported(const BusesLayout& layouts) const
{
    const auto outSet = layouts.getMainOutputChannelSet();
    const auto inSet = layouts.getMainInputChannelSet();
    if (config_.isMidiEffect && outSet.isDisabled() && inSet.isDisabled())
        return true;

    const int outCh = outSet.size();
    if (outCh < 1 || outCh > static_cast<int>(core::kMaxMainAudioChannels))
        return false;

    if (!inSet.isDisabled()) {
        const int inCh = inSet.size();
        if (inCh < 1 || inCh > static_cast<int>(core::kMaxMainAudioChannels))
            return false;
        if (inSet != outSet && inSet != juce::AudioChannelSet::mono() && inSet != juce::AudioChannelSet::stereo())
            return false;
    }

    // Up to 4 optional stereo/mono DAW sidechain buses (disabled or mono/stereo)
    for (int busIdx = 1; busIdx < layouts.inputBuses.size(); ++busIdx) {
        const auto& cs = layouts.inputBuses.getReference(busIdx);
        if (!cs.isDisabled() && cs != juce::AudioChannelSet::stereo() && cs != juce::AudioChannelSet::mono())
            return false;
    }

    // Section J (7.157): Aux output buses (1..N) must be disabled or stereo (2..32 total ch)
    const int maxOutBuses = 1 + auxOutputBusCount();
    if (layouts.outputBuses.size() > maxOutBuses)
        return false;
    for (int busIdx = 1; busIdx < layouts.outputBuses.size(); ++busIdx) {
        const auto& cs = layouts.outputBuses.getReference(busIdx);
        if (!cs.isDisabled() && cs != juce::AudioChannelSet::stereo())
            return false;
    }

    return true;
}

void PlugitAudioProcessor::recompileGraph()
{
    {
        std::lock_guard<std::mutex> lock(modelMutex_);
        physicsWorld_.setEventRing(spatialAudioEngine_.physicsRing().get());
        spatialAudioEngine_.clearScenes();
        bool hasAraNode = false;
        auto bindNodes = [&](auto& self, model::PatchDocument& d) -> void {
            for (const auto& n : d.nodes()) {
                if (auto* sn = dynamic_cast<nodes::SceneGraphNodeBase*>(n.processor.get())) {
                    sn->setSharedSceneBank(spatialAudioEngine_.inputBank());
                    sn->setSharedPhysicsRing(spatialAudioEngine_.physicsRing());
                    sn->setSharedSpatialBank(spatialAudioEngine_.stateBank());
                    if (const auto* ssrc = sn->asSpatialSound()) {
                        spatialAudioEngine_.upsertSource(ssrc->sourceSlot, *ssrc);
                    }
                    if (const auto* rz = sn->asReverbZone()) {
                        spatialAudioEngine_.upsertReverbZone(rz->zoneSlot, *rz);
                    }
                }
                if (auto* an = dynamic_cast<nodes::AraNodeInterface*>(n.processor.get())) {
                    an->setSharedClipStore(&araSession_.clipStore());
                    hasAraNode = true;
                }
                if (n.subgraph)
                    self(self, *n.subgraph);
            }
        };
        bindNodes(bindNodes, patchDoc_);
        if (hasAraNode) {
            araSession_.syncFromPatchDocument(patchDoc_);
            araSession_.ensureDemoLoadedIfEmpty(currentSampleRate_.load(std::memory_order_relaxed));
        }

        const int osFactor = effectiveOversamplingFactor();
        const double compileSr = currentSampleRate_.load(std::memory_order_relaxed) * static_cast<double>(osFactor);
        if (vst3Supervisor_) {
            vst3Supervisor_->syncWithPatchDocument(patchDoc_, compileSr, static_cast<int>(core::kSubBlockSize));
        }

        auto res = patchDoc_.compile(compileSr, core::kSubBlockSize, registry_, !config_.useStudio128Slots);
        if (res.success && res.tape) {
            appendCustomTapeBindings(*res.tape);
            res.tape->oversamplingFactor = static_cast<uint32_t>(osFactor);
            const auto osMode = osFilterMode_.load(std::memory_order_acquire);
            const uint32_t scaledInnerLat = (osFactor > 1)
                ? ((res.tape->totalLatencySamples + static_cast<uint32_t>(osFactor) - 1u) / static_cast<uint32_t>(osFactor))
                : res.tape->totalLatencySamples;
            const uint32_t totalLat = scaledInnerLat
                + static_cast<uint32_t>(core::dsp::StereoOversampler::latencySamples(osFactor, osMode));
            {
                std::lock_guard<std::mutex> lLock(latencySnapshotMutex_);
                nodeLatencySnapshot_ = res.tape->nodeLatencies;
            }
            reportedLatencySamples_.store(totalLat, std::memory_order_relaxed);
            setLatencySamples(static_cast<int>(totalLat));
            reclaimer_.publish(std::move(res.tape),
                               patchDoc_.takePendingRetiredNodes(),
                               patchDoc_.takePendingRetiredResources());
            pendingMidiReset_.store(true, std::memory_order_release);
            paramSyncGen_.fetch_add(1, std::memory_order_release);
        }
        syncRegisteredParametersFromPatch();
    }
    if (config_.useStudio128Slots)
        updateHostDisplay(ChangeDetails().withParameterInfoChanged(true));
}

bool PlugitAudioProcessor::findNodeLatency(uint64_t nodeId, core::CompiledExecutionTape::NodeLatencyInfo& out) const
{
    std::lock_guard<std::mutex> lock(latencySnapshotMutex_);
    for (const auto& info : nodeLatencySnapshot_) {
        if (info.nodeId == nodeId) {
            out = info;
            return true;
        }
    }
    return false;
}

int32_t PlugitAudioProcessor::resolveSlotForBinding(const model::ParameterBindingModel& binding) const noexcept
{
    return binding.dawSlotIndex;
}

void PlugitAudioProcessor::beginWidgetParamGesture(const model::ParameterBindingModel& binding)
{
    const int32_t slot = resolveSlotForBinding(binding);
    if (slot >= 0 && slot < static_cast<int32_t>(registeredParams_.size())) {
        if (auto* p = registeredParams_[static_cast<size_t>(slot)])
            p->beginChangeGesture();
    }
}

void PlugitAudioProcessor::setWidgetParamValueDuringGesture(const model::ParameterBindingModel& binding, float plainValue)
{
    if (binding.targetNodeId == 0 || binding.targetParamName.empty())
        return;
    {
        std::lock_guard<std::mutex> lock(modelMutex_);
        patchDoc_.setNodeParam(binding.targetNodeId, binding.targetParamName, plainValue, false);
    }
    const int32_t slot = resolveSlotForBinding(binding);
    if (slot >= 0 && slot < static_cast<int32_t>(registeredParams_.size())) {
        if (auto* p = registeredParams_[static_cast<size_t>(slot)]) {
            const float norm = config_.useStudio128Slots
                ? plainToNorm(plainValue, binding.minValue, binding.maxValue, binding.skew)
                : p->convertTo0to1(plainValue);
            p->setValueNotifyingHost(std::clamp(norm, 0.0f, 1.0f));
        }
    }
}

void PlugitAudioProcessor::endWidgetParamGesture(const model::ParameterBindingModel& binding)
{
    const int32_t slot = resolveSlotForBinding(binding);
    if (slot >= 0 && slot < static_cast<int32_t>(registeredParams_.size())) {
        if (auto* p = registeredParams_[static_cast<size_t>(slot)])
            p->endChangeGesture();
    }
}

void PlugitAudioProcessor::applyWidgetParamChange(const model::ParameterBindingModel& binding, float plainValue)
{
    if (binding.targetNodeId == 0 || binding.targetParamName.empty())
        return;
    beginWidgetParamGesture(binding);
    setWidgetParamValueDuringGesture(binding, plainValue);
    endWidgetParamGesture(binding);
}

float PlugitAudioProcessor::getSlotNormalizedValue(int32_t slotIndex) const noexcept
{
    if (slotIndex < 0 || slotIndex >= static_cast<int32_t>(registeredParams_.size()))
        return -1.0f;
    if (const auto* p = registeredParams_[static_cast<size_t>(slotIndex)])
        return p->convertTo0to1(p->get());
    return -1.0f;
}

void PlugitAudioProcessor::pushEditorMidi(uint8_t status, uint8_t data1, uint8_t data2) noexcept
{
    editorMidiFifo_.push(status, data1, data2);
}

int PlugitAudioProcessor::pushPreviewAudio(const float* left, const float* right, int numSamples) noexcept
{
    return previewAudioFifo_.push(left, right, numSamples);
}

void PlugitAudioProcessor::syncRuntimeFileLinks()
{
    std::lock_guard<std::mutex> lock(modelMutex_);

    auto visitNodes = [&](auto& self, const std::vector<model::NodeModel>& nodes) -> void {
        for (const auto& nm : nodes) {
            if (nm.typeId == "util.folder_list") {
                if (auto* fl = dynamic_cast<nodes::FolderListNode*>(nm.processor.get())) {
                    if (nm.state.contains("filter") && nm.state["filter"].is_string()) {
                        const auto f = nm.state["filter"].get<std::string>();
                        if (!f.empty() && f != fl->filter())
                            fl->setFilter(f);
                    }
                    fl->pollMessageThread();
                }
            }
            if (nm.subgraph != nullptr)
                self(self, nm.subgraph->nodes());
        }
    };
    visitNodes(visitNodes, patchDoc_.nodes());

    for (auto& w : patchDoc_.scene().widgets) {
        if (w.kind == model::SceneWidgetKind::ComboBox && w.binding.targetNodeId != 0) {
            if (const auto* src = patchDoc_.findNodeRecursive(w.binding.targetNodeId)) {
                if (src->typeId == "util.folder_list" && src->processor) {
                    const std::string items = src->processor->readTextOutput(0);
                    w.itemsList = items;
                    w.tabLabels = items;
                }
            }
        }
    }

    auto syncCables = [&](auto& self, const std::vector<model::CableModel>& cables) -> void {
        for (const auto& cable : cables) {
            if (cable.signalType != core::SignalType::Data)
                continue;
            auto* src = patchDoc_.findNodeRecursive(cable.srcNodeId);
            auto* dst = patchDoc_.findNodeRecursive(cable.dstNodeId);
            if (!src || !dst || !src->processor || !dst->processor)
                continue;
            if (src->typeId == "util.folder_list" && (cable.srcPort == 2 || cable.srcPort == 3)) {
                const std::string txt = src->processor->readTextOutput(cable.srcPort);
                if (!txt.empty() && dst->processor->getProgramSource() != txt) {
                    dst->state["source"] = txt;
                    dst->state["assetPath"] = txt;
                    dst->processor->setTextInput(cable.dstPort, txt);
                }
            } else if (src->typeId == "util.file_info" && cable.srcPort == 1) {
                const std::string txt = src->processor->readTextOutput(1);
                if (!txt.empty() && dst->processor->getProgramSource() != txt) {
                    dst->state["source"] = txt;
                    dst->state["assetPath"] = txt;
                    dst->processor->setTextInput(cable.dstPort, txt);
                }
            }
        }
    };
    syncCables(syncCables, patchDoc_.cables());
    auto syncSubCables = [&](auto& self, const std::vector<model::NodeModel>& nodes) -> void {
        for (const auto& nm : nodes) {
            if (nm.subgraph != nullptr) {
                syncCables(syncCables, nm.subgraph->cables());
                self(self, nm.subgraph->nodes());
            }
        }
    };
    syncSubCables(syncSubCables, patchDoc_.nodes());
}

void PlugitAudioProcessor::timerCallback()
{
    reclaimer_.reclaim();
    araSession_.tickMessageThread();
    syncRuntimeFileLinks();
    pollMidiLearnUpdates();
    spatialAudioEngine_.tick30Hz(1.0f / 30.0f, &physicsWorld_);
    bool needRecompile = pendingNonRealtimeRecompile_.exchange(false, std::memory_order_acq_rel);
    if (vst3Supervisor_) {
        {
            std::lock_guard<std::mutex> lock(modelMutex_);
            vst3Supervisor_->tick30Hz(patchDoc_, currentSampleRate_.load(std::memory_order_relaxed), static_cast<int>(core::kSubBlockSize));
        }
        if (pendingVst3Recompile_.exchange(false, std::memory_order_acq_rel))
            needRecompile = true;
    }
    if (!needRecompile) {
        std::lock_guard<std::mutex> lock(modelMutex_);
        std::lock_guard<std::mutex> lLock(latencySnapshotMutex_);
        for (const auto& info : nodeLatencySnapshot_) {
            if (const auto* nm = patchDoc_.findNodeRecursive(info.nodeId); nm && nm->processor) {
                if (nm->processor->getLatencySamples() != info.addsSamples) {
                    needRecompile = true;
                    break;
                }
            }
        }
    }
    if (needRecompile)
        recompileGraph();
}

void PlugitAudioProcessor::syncDawParameters(const core::CompiledExecutionTape& tape) noexcept
{
    const uint64_t gen = paramSyncGen_.load(std::memory_order_acquire);
    const bool forceResync = (gen != lastSeenParamSyncGen_);
    if (forceResync)
        lastSeenParamSyncGen_ = gen;

    for (const auto& b : tape.paramBindings) {
        if (b.dawSlot >= registeredParams_.size() || b.targetCount == 0)
            continue;
        const auto* slotParam = registeredParams_[b.dawSlot];
        if (slotParam == nullptr)
            continue;

        const float norm = slotParam->convertTo0to1(slotParam->get());
        polyModTable_->setSlotBaseNormalized(b.dawSlot, norm);
        const float monoMod = polyModTable_->monoModOffset(b.dawSlot);
        const float effNorm = std::clamp(norm + monoMod, 0.0f, 1.0f);
        if (forceResync || effNorm != lastAppliedSlotValues_[b.dawSlot]) {
            lastAppliedSlotValues_[b.dawSlot] = effNorm;
            const float plain = normToPlain(effNorm, b.minValue, b.maxValue, b.skew);
            for (size_t i = 0; i < b.targetCount; ++i) {
                if (auto* target = tape.paramTargetNodes[b.targetStart + i])
                    target->setParameter(b.targetParamIndex, plain);
            }
        }
    }
}

void PlugitAudioProcessor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midiMessages) noexcept
{
    const auto blockStart = std::chrono::steady_clock::now();
    juce::ScopedNoDenormals noDenormals;

    const int numSamples = buffer.getNumSamples();
    const int numInCh = getTotalNumInputChannels();
    const int numOutCh = getTotalNumOutputChannels();

    core::EpochReclaimer::ScopedAudioReader reader(reclaimer_);
    auto* tape = reader.tape();
    if (tape == nullptr || numSamples <= 0) {
        clapDirectMidiCount_ = 0;
        buffer.clear();
        return;
    }

    syncDawParameters(*tape);

    if (pendingDspReset_.exchange(false, std::memory_order_acquire)) {
        for (const auto& step : tape->steps) {
            if (step.kind == core::ExecutionStepKind::ProcessNode && step.processor != nullptr)
                step.processor->reset();
        }
        std::fill(tape->delayAudioBuffers.begin(), tape->delayAudioBuffers.end(), 0.0f);
        std::fill(tape->pdcAudioBuffers.begin(), tape->pdcAudioBuffers.end(), 0.0f);
        heldMidiNotesAudio_.fill(0);
        heldMidiNoteCountAudio_ = 0;
    }

    if (!audioProcessingEnabled_.load(std::memory_order_acquire)) {
        buffer.clear();
        midiMessages.clear();
        subBlockMidiScratch_.clear();
        editorMidiFifo_.drain(subBlockMidiScratch_, core::kMaxEventsPerSubBlock);
        subBlockMidiScratch_.clear();
        masterPeakL_.store(0.0f, std::memory_order_relaxed);
        masterPeakR_.store(0.0f, std::memory_order_relaxed);
        livePlaying_.store(false, std::memory_order_relaxed);
        audioCpuPercent_.store(0.0f, std::memory_order_relaxed);
        subBlockAudioOutL_.fill(0.0f);
        const size_t tail = std::min<size_t>(static_cast<size_t>(numSamples), core::kSubBlockSize);
        visualTelemetry_.pushAudioSubBlock(
            std::span<const float>(subBlockAudioOutL_.data(), tail),
            std::span<const float>(subBlockAudioOutL_.data(), tail),
            cvTelemetryScratch_);
        return;
    }

    double bpm = 120.0;
    bool isPlaying = false;
    bool hasHostPpq = false;
    double hostPpq = 0.0;
    if (auto* ph = getPlayHead()) {
        if (const auto pos = ph->getPosition()) {
            if (const auto b = pos->getBpm())
                bpm = std::clamp(*b, 20.0, 300.0);
            isPlaying = pos->getIsPlaying();
            if (const auto ppq = pos->getPpqPosition()) {
                hostPpq = *ppq;
                hasHostPpq = true;
            }
        }
    }
    if (!isPlaying)
        isPlaying = standalonePlaying_.load(std::memory_order_relaxed);
    if (pendingMidiReset_.exchange(false, std::memory_order_acquire)) {
        heldMidiNotesAudio_.fill(0);
        heldMidiNoteCountAudio_ = 0;
    }
    const double blockStartPpq = hasHostPpq ? hostPpq : fallbackBeatAccum_;
    if (hasHostPpq) {
        fallbackBeatAccum_ = hostPpq;
    } else if (numSamples > 0) {
        fallbackBeatAccum_ += (static_cast<double>(numSamples) / std::max(8000.0, currentSampleRate_.load(std::memory_order_relaxed))) * (bpm / 60.0);
    }
    liveBpm_.store(bpm, std::memory_order_relaxed);
    liveBeat_.store(fallbackBeatAccum_, std::memory_order_relaxed);

    const auto mainIn = getBusBuffer(buffer, true, 0);
    auto mainOut = getBusBuffer(buffer, false, 0);
    const int mainInChCount = std::min(static_cast<int>(core::kMaxMainAudioChannels), mainIn.getNumChannels());
    const int mainOutChCount = std::min(static_cast<int>(core::kMaxMainAudioChannels), mainOut.getNumChannels());
    const float* hostInL = (mainInChCount >= 1) ? mainIn.getReadPointer(0) : nullptr;
    const float* hostInR = (mainInChCount >= 2) ? mainIn.getReadPointer(1) : hostInL;
    float* hostOutL = (mainOutChCount >= 1) ? mainOut.getWritePointer(0) : nullptr;
    float* hostOutR = (mainOutChCount >= 2) ? mainOut.getWritePointer(1) : nullptr;
    const float* hostInPtrs[core::kMaxMainAudioChannels] = {};
    for (int ch = 0; ch < mainInChCount; ++ch)
        hostInPtrs[ch] = mainIn.getReadPointer(ch);
    if (mainInChCount == 1)
        hostInPtrs[1] = hostInPtrs[0];
    float* hostOutPtrs[core::kMaxMainAudioChannels] = {};
    for (int ch = 0; ch < mainOutChCount; ++ch)
        hostOutPtrs[ch] = mainOut.getWritePointer(ch);

    const float* scInL[4] = {nullptr, nullptr, nullptr, nullptr};
    const float* scInR[4] = {nullptr, nullptr, nullptr, nullptr};
    const int inBusCount = getBusCount(true);
    for (int b = 0; b < 4; ++b) {
        const int busIdx = b + 1;
        if (busIdx < inBusCount && getBus(true, busIdx)->isEnabled()) {
            const auto scBuf = getBusBuffer(buffer, true, busIdx);
            if (scBuf.getNumChannels() >= 1) scInL[b] = scBuf.getReadPointer(0);
            if (scBuf.getNumChannels() >= 2) scInR[b] = scBuf.getReadPointer(1);
            else scInR[b] = scInL[b];
        }
    }

    const int auxCount = auxOutputBusCount();
    const int outBusCount = getBusCount(false);
    uint16_t auxEnabledMask = 0;
    float* auxHostL[core::kMaxAuxOutputBuses] = {};
    float* auxHostR[core::kMaxAuxOutputBuses] = {};
    for (int b = 0; b < auxCount; ++b) {
        const int busIdx = b + 1;
        if (busIdx < outBusCount && getBus(false, busIdx)->isEnabled()) {
            auto auxBuf = getBusBuffer(buffer, false, busIdx);
            if (auxBuf.getNumChannels() >= 2) {
                auxEnabledMask |= static_cast<uint16_t>(1u << b);
                auxHostL[b] = auxBuf.getWritePointer(0);
                auxHostR[b] = auxBuf.getWritePointer(1);
            }
        }
    }
    std::array<float, core::kMaxAuxOutputBuses> auxBlockPeaksL{};
    std::array<float, core::kMaxAuxOutputBuses> auxBlockPeaksR{};

    int offset = 0;
    bool drainedEditorMidi = false;
    float blockPeakL = 0.0f;
    float blockPeakR = 0.0f;
    blockMidiOutCount_ = 0;
    blockUmpCount_.store(0, std::memory_order_relaxed);

    while (offset < numSamples) {
        const size_t sliceLen = std::min(core::kSubBlockSize, static_cast<size_t>(numSamples - offset));

        subBlockMidiScratch_.clear();
        if (!drainedEditorMidi) {
            editorMidiFifo_.drain(subBlockMidiScratch_, core::kMaxEventsPerSubBlock);
            drainedEditorMidi = true;
        }

        for (const auto meta : midiMessages) {
            const int pos = meta.samplePosition;
            if (pos >= offset && pos < offset + static_cast<int>(sliceLen)) {
                const auto msg = meta.getMessage();
                const auto* raw = msg.getRawData();
                if (msg.getRawDataSize() >= 2 && subBlockMidiScratch_.size() < core::kMaxEventsPerSubBlock) {
                    const uint8_t d2 = (msg.getRawDataSize() >= 3) ? raw[2] : 0;
                    subBlockMidiScratch_.push_back(core::MidiEvent{
                        raw[0], raw[1], d2, static_cast<uint32_t>(pos - offset)
                    });
                }
            }
        }
        for (size_t di = 0; di < clapDirectMidiCount_; ++di) {
            const auto& dev = clapDirectMidiScratch_[di];
            const int pos = static_cast<int>(dev.sampleOffset);
            if (pos >= offset && pos < offset + static_cast<int>(sliceLen)
                && subBlockMidiScratch_.size() < core::kMaxEventsPerSubBlock) {
                auto ev = dev;
                ev.sampleOffset = static_cast<uint32_t>(pos - offset);
                subBlockMidiScratch_.push_back(ev);
            }
        }

        // Section I (7.150): lock-free zero-alloc MIDI CC Learn dispatch on audio thread
        for (const auto& ev : subBlockMidiScratch_) {
            midiLearn_.processMidiCcAudio(ev.status, ev.data1, ev.data2, [&](int32_t slot, float mappedNorm) noexcept {
                if (slot < 0 || static_cast<size_t>(slot) >= registeredParams_.size())
                    return;
                polyModTable_->setSlotBaseNormalized(static_cast<uint32_t>(slot), mappedNorm);
                for (const auto& pb : tape->paramBindings) {
                    if (static_cast<int32_t>(pb.dawSlot) != slot)
                        continue;
                    const float plain = normToPlain(mappedNorm, pb.minValue, pb.maxValue, pb.skew);
                    for (size_t i = 0; i < pb.targetCount; ++i) {
                        if (auto* target = tape->paramTargetNodes[pb.targetStart + i])
                            target->setParameter(pb.targetParamIndex, plain);
                    }
                }
                if (static_cast<size_t>(slot) < lastAppliedSlotValues_.size())
                    lastAppliedSlotValues_[static_cast<size_t>(slot)] = mappedNorm;
            });
        }

        subBlockAudioOutL_.fill(0.0f);
        subBlockAudioOutR_.fill(0.0f);
        for (auto& extraCh : subBlockAudioOutExtra_)
            extraCh.fill(0.0f);
        for (int b = 0; b < auxCount; ++b) {
            subBlockAuxOutL_[static_cast<size_t>(b)].fill(0.0f);
            subBlockAuxOutR_[static_cast<size_t>(b)].fill(0.0f);
        }
        subBlockMidiOutCount_ = 0;
        subBlockUmpCount_ = 0;

        for (const auto& ev : subBlockMidiScratch_) {
            const uint8_t kind = ev.status & 0xF0u;
            const uint8_t note = ev.data1 & 0x7Fu;
            if (kind == 0x90u && ev.data2 > 0) {
                if (heldMidiNotesAudio_[note] == 0) {
                    heldMidiNotesAudio_[note] = 1;
                    ++heldMidiNoteCountAudio_;
                }
            } else if (kind == 0x80u || (kind == 0x90u && ev.data2 == 0)) {
                if (heldMidiNotesAudio_[note] != 0) {
                    heldMidiNotesAudio_[note] = 0;
                    heldMidiNoteCountAudio_ = std::max(0, heldMidiNoteCountAudio_ - 1);
                }
            } else if (kind == 0xB0u && (ev.data1 == 120 || ev.data1 == 123)) {
                heldMidiNotesAudio_.fill(0);
                heldMidiNoteCountAudio_ = 0;
            }
        }
        const bool subPlaying = isPlaying || (heldMidiNoteCountAudio_ > 0);
        livePlaying_.store(subPlaying, std::memory_order_relaxed);

        if (globalBusBank_)
            globalBusBank_->beginSubBlock();

        core::ProcessContext ctx{};
        ctx.sampleRate = currentSampleRate_.load(std::memory_order_relaxed);
        ctx.numSamples = sliceLen;
        ctx.samplePosition = totalSamplesProcessed_;
        ctx.isPlaying = subPlaying;
        ctx.bpm = bpm;
        ctx.ppqPosition = blockStartPpq
                        + (static_cast<double>(offset) / std::max(8000.0, currentSampleRate_.load(std::memory_order_relaxed))) * (bpm / 60.0);
        ctx.hasHostPpq = hasHostPpq;
        ctx.globalBusBank = globalBusBank_.get();
        ctx.hostAudioInLeft = hostInL ? (hostInL + offset) : nullptr;
        ctx.hostAudioInRight = hostInR ? (hostInR + offset) : nullptr;
        for (size_t ch = 0; ch < core::kMaxMainAudioChannels; ++ch)
            ctx.hostAudioIn[ch] = hostInPtrs[ch] ? (hostInPtrs[ch] + offset) : nullptr;
        ctx.hostNumAudioInChannels = static_cast<uint32_t>(mainInChCount);
        ctx.hostNumAudioOutChannels = static_cast<uint32_t>(mainOutChCount);
        for (int b = 0; b < 4; ++b) {
            ctx.hostSidechainInLeft[b] = scInL[b] ? (scInL[b] + offset) : nullptr;
            ctx.hostSidechainInRight[b] = scInR[b] ? (scInR[b] + offset) : nullptr;
        }
        ctx.hostAudioOutLeft = subBlockAudioOutL_.data();
        ctx.hostAudioOutRight = subBlockAudioOutR_.data();
        ctx.hostAudioOut[0] = subBlockAudioOutL_.data();
        ctx.hostAudioOut[1] = subBlockAudioOutR_.data();
        for (size_t ch = 2; ch < core::kMaxMainAudioChannels; ++ch)
            ctx.hostAudioOut[ch] = subBlockAudioOutExtra_[ch - 2].data();
        ctx.hostAuxOutBusCount = static_cast<uint32_t>(auxCount);
        ctx.hostAuxOutEnabledMask = auxEnabledMask;
        for (int b = 0; b < auxCount; ++b) {
            ctx.hostAuxOutLeft[b] = subBlockAuxOutL_[static_cast<size_t>(b)].data();
            ctx.hostAuxOutRight[b] = subBlockAuxOutR_[static_cast<size_t>(b)].data();
        }
        ctx.hostMidiIn = subBlockMidiScratch_;
        ctx.hostMidiOutBuffer = subBlockMidiOutScratch_.data();
        ctx.hostMidiOutCount = &subBlockMidiOutCount_;
        ctx.hostMidiOutCapacity = static_cast<uint32_t>(subBlockMidiOutScratch_.size());
        ctx.hostNegotiatesMidi2 = config_.supportsMidi2;
        ctx.hostUmpOutBuffer = subBlockUmpScratch_.data();
        ctx.hostUmpOutCount = &subBlockUmpCount_;
        ctx.hostUmpOutCapacity = static_cast<uint32_t>(subBlockUmpScratch_.size());
        ctx.hostCpuPercent = audioCpuPercent_.load(std::memory_order_relaxed);
        ctx.graphLatencySamples = tape->totalLatencySamples;
        ctx.polyModTable = polyModTable_.get();

        for (const auto& ev : subBlockMidiScratch_) {
            const uint8_t kind = ev.status & 0xF0u;
            if (kind == 0x90u || kind == 0x80u)
                capturedMidiRing_.push(ev.status, ev.data1, ev.data2, totalSamplesProcessed_ + ev.sampleOffset);
        }

        const uint32_t tapeOs = std::max<uint32_t>(1u, static_cast<uint32_t>(
            core::dsp::StereoOversampler::clampFactor(static_cast<int>(tape->oversamplingFactor))));
        if (tapeOs == 1u) {
            tape->executeSubBlock(ctx);
        } else {
            const auto osMode = osFilterMode_.load(std::memory_order_acquire);
            if (graphOversampler_.filterMode() != osMode)
                graphOversampler_.setFilterMode(osMode);
            if (ctx.hostAudioInLeft)
                std::copy_n(ctx.hostAudioInLeft, sliceLen, osInL_.data());
            else
                osInL_.fill(0.0f);
            if (ctx.hostAudioInRight)
                std::copy_n(ctx.hostAudioInRight, sliceLen, osInR_.data());
            else
                osInR_.fill(0.0f);

            // Pad extra main inputs & sidechain buses to prevent OOB reads when sliceLen < 64
            for (int b = 0; b < 4; ++b) {
                osSidechainInL_[static_cast<size_t>(b)].fill(0.0f);
                osSidechainInR_[static_cast<size_t>(b)].fill(0.0f);
                if (ctx.hostSidechainInLeft[b])
                    std::copy_n(ctx.hostSidechainInLeft[b], sliceLen, osSidechainInL_[static_cast<size_t>(b)].data());
                if (ctx.hostSidechainInRight[b])
                    std::copy_n(ctx.hostSidechainInRight[b], sliceLen, osSidechainInR_[static_cast<size_t>(b)].data());
            }
            for (size_t ch = 2; ch < core::kMaxMainAudioChannels; ++ch) {
                auto& dst = osExtraIn_[ch - 2];
                dst.fill(0.0f);
                if (ctx.hostAudioIn[ch])
                    std::copy_n(ctx.hostAudioIn[ch], sliceLen, dst.data());
            }
            if (auxOversampleScratch_) {
                for (int b = 0; b < auxCount; ++b) {
                    const size_t bi = static_cast<size_t>(b);
                    auxOversampleScratch_->accumL[bi].fill(0.0f);
                    auxOversampleScratch_->accumR[bi].fill(0.0f);
                    if (auxOversampleScratch_->decimators[bi].filterMode() != osMode)
                        auxOversampleScratch_->decimators[bi].setFilterMode(osMode);
                }
            }

            const double osSr = currentSampleRate_.load(std::memory_order_relaxed) * static_cast<double>(tapeOs);
            graphOversampler_.processStereo(
                static_cast<int>(tapeOs), sliceLen, osInL_.data(), osInR_.data(),
                subBlockAudioOutL_.data(), subBlockAudioOutR_.data(),
                [&](size_t totalOs, float* bL, float* bR) noexcept {
                    for (size_t osOff = 0; osOff < totalOs; osOff += core::kSubBlockSize) {
                        const size_t chunk = std::min(core::kSubBlockSize, totalOs - osOff);
                        osMidiScratch_.clear();
                        for (const auto& ev : subBlockMidiScratch_) {
                            const size_t scaledPos = static_cast<size_t>(ev.sampleOffset) * tapeOs;
                            if (scaledPos >= osOff && scaledPos < osOff + chunk && osMidiScratch_.size() < core::kMaxEventsPerSubBlock) {
                                auto shifted = ev;
                                shifted.sampleOffset = static_cast<uint32_t>(scaledPos - osOff);
                                osMidiScratch_.push_back(shifted);
                            }
                        }
                        osChunkOutL_.fill(0.0f);
                        osChunkOutR_.fill(0.0f);
                        core::ProcessContext oCtx = ctx;
                        oCtx.sampleRate = osSr;
                        oCtx.numSamples = chunk;
                        const size_t baseOff = osOff / tapeOs;
                        oCtx.samplePosition = ctx.samplePosition + baseOff;
                        oCtx.ppqPosition = ctx.ppqPosition
                            + (static_cast<double>(baseOff) / std::max(8000.0, currentSampleRate_.load(std::memory_order_relaxed))) * (bpm / 60.0);
                        oCtx.hostAudioInLeft = bL + osOff;
                        oCtx.hostAudioInRight = bR + osOff;
                        oCtx.hostAudioIn[0] = bL + osOff;
                        oCtx.hostAudioIn[1] = bR + osOff;
                        for (size_t ch = 2; ch < core::kMaxMainAudioChannels; ++ch)
                            oCtx.hostAudioIn[ch] = ctx.hostAudioIn[ch] ? osExtraIn_[ch - 2].data() : nullptr;
                        for (int b = 0; b < 4; ++b) {
                            oCtx.hostSidechainInLeft[b] = ctx.hostSidechainInLeft[b]
                                ? osSidechainInL_[static_cast<size_t>(b)].data() : nullptr;
                            oCtx.hostSidechainInRight[b] = ctx.hostSidechainInRight[b]
                                ? osSidechainInR_[static_cast<size_t>(b)].data() : nullptr;
                        }
                        oCtx.hostAudioOutLeft = osChunkOutL_.data();
                        oCtx.hostAudioOutRight = osChunkOutR_.data();
                        oCtx.hostAudioOut[0] = osChunkOutL_.data();
                        oCtx.hostAudioOut[1] = osChunkOutR_.data();
                        if (auxOversampleScratch_) {
                            for (int b = 0; b < auxCount; ++b) {
                                const size_t bi = static_cast<size_t>(b);
                                auxOversampleScratch_->chunkL[bi].fill(0.0f);
                                auxOversampleScratch_->chunkR[bi].fill(0.0f);
                                oCtx.hostAuxOutLeft[b] = auxOversampleScratch_->chunkL[bi].data();
                                oCtx.hostAuxOutRight[b] = auxOversampleScratch_->chunkR[bi].data();
                            }
                        }
                        oCtx.hostMidiIn = osMidiScratch_;
                        const uint32_t prevMidiOut = subBlockMidiOutCount_;
                        const uint32_t prevUmpOut = subBlockUmpCount_;
                        tape->executeSubBlock(oCtx);
                        for (uint32_t mi = prevMidiOut; mi < subBlockMidiOutCount_ && mi < subBlockMidiOutScratch_.size(); ++mi) {
                            subBlockMidiOutScratch_[mi].sampleOffset =
                                static_cast<uint32_t>((osOff + subBlockMidiOutScratch_[mi].sampleOffset) / tapeOs);
                        }
                        for (uint32_t ui = prevUmpOut; ui < subBlockUmpCount_ && ui < subBlockUmpScratch_.size(); ++ui) {
                            subBlockUmpScratch_[ui].sampleOffset =
                                static_cast<uint32_t>((osOff + subBlockUmpScratch_[ui].sampleOffset) / tapeOs);
                        }
                        std::memcpy(bL + osOff, osChunkOutL_.data(), chunk * sizeof(float));
                        std::memcpy(bR + osOff, osChunkOutR_.data(), chunk * sizeof(float));
                        if (auxOversampleScratch_) {
                            for (int b = 0; b < auxCount; ++b) {
                                const size_t bi = static_cast<size_t>(b);
                                std::memcpy(auxOversampleScratch_->accumL[bi].data() + osOff,
                                            auxOversampleScratch_->chunkL[bi].data(), chunk * sizeof(float));
                                std::memcpy(auxOversampleScratch_->accumR[bi].data() + osOff,
                                            auxOversampleScratch_->chunkR[bi].data(), chunk * sizeof(float));
                            }
                        }
                    }
                });
            if (auxOversampleScratch_) {
                for (int b = 0; b < auxCount; ++b) {
                    const size_t bi = static_cast<size_t>(b);
                    auxOversampleScratch_->decimators[bi].decimateStereo(
                        static_cast<int>(tapeOs), sliceLen,
                        auxOversampleScratch_->accumL[bi].data(),
                        auxOversampleScratch_->accumR[bi].data(),
                        subBlockAuxOutL_[bi].data(),
                        subBlockAuxOutR_[bi].data());
                }
            }
        }

        if (config_.producesMidi && subBlockMidiOutCount_ > 0) {
            const uint32_t emitN = std::min<uint32_t>(subBlockMidiOutCount_, static_cast<uint32_t>(subBlockMidiOutScratch_.size()));
            for (uint32_t i = 0; i < emitN && blockMidiOutCount_ < blockMidiOutScratch_.size(); ++i) {
                auto ev = subBlockMidiOutScratch_[i];
                ev.sampleOffset += static_cast<uint32_t>(offset);
                blockMidiOutScratch_[blockMidiOutCount_++] = ev;
            }
        }
        if (config_.producesMidi && config_.supportsMidi2 && subBlockUmpCount_ > 0) {
            const uint32_t emitUmpN = std::min<uint32_t>(subBlockUmpCount_, static_cast<uint32_t>(subBlockUmpScratch_.size()));
            size_t bCount = blockUmpCount_.load(std::memory_order_relaxed);
            for (uint32_t i = 0; i < emitUmpN && bCount < blockUmpScratch_.size(); ++i) {
                auto pkt = subBlockUmpScratch_[i];
                pkt.sampleOffset += static_cast<uint32_t>(offset);
                blockUmpScratch_[bCount++] = pkt;
            }
            blockUmpCount_.store(bCount, std::memory_order_relaxed);
        }

        const float masterGain = masterVolume_.load(std::memory_order_relaxed);
        if (masterGain != 1.0f) {
            for (size_t s = 0; s < sliceLen; ++s) {
                subBlockAudioOutL_[s] *= masterGain;
                subBlockAudioOutR_[s] *= masterGain;
                for (int ch = 2; ch < mainOutChCount; ++ch)
                    subBlockAudioOutExtra_[static_cast<size_t>(ch - 2)][s] *= masterGain;
                for (int b = 0; b < auxCount; ++b) {
                    subBlockAuxOutL_[static_cast<size_t>(b)][s] *= masterGain;
                    subBlockAuxOutR_[static_cast<size_t>(b)][s] *= masterGain;
                }
            }
        }

        // Section J (7.159): sum disabled aux buses into Main Out 1-2 when fallback enabled;
        // write active aux buses into their isolated DAW stereo output buffers.
        for (int b = 0; b < auxCount; ++b) {
            const bool isAuxEnabled = (auxEnabledMask & static_cast<uint16_t>(1u << b)) != 0;
            const auto& auxL = subBlockAuxOutL_[static_cast<size_t>(b)];
            const auto& auxR = subBlockAuxOutR_[static_cast<size_t>(b)];
            float pL = 0.0f, pR = 0.0f;
            if (isAuxEnabled && auxHostL[b] != nullptr && auxHostR[b] != nullptr) {
                for (size_t s = 0; s < sliceLen; ++s) {
                    const float vl = core::dsp::sanitizeSample(auxL[s]);
                    const float vr = core::dsp::sanitizeSample(auxR[s]);
                    auxHostL[b][offset + static_cast<int>(s)] = vl;
                    auxHostR[b][offset + static_cast<int>(s)] = vr;
                    pL = std::max(pL, std::abs(vl));
                    pR = std::max(pR, std::abs(vr));
                }
            } else if (config_.auxOutputStereoFallback) {
                for (size_t s = 0; s < sliceLen; ++s) {
                    const float vl = core::dsp::sanitizeSample(auxL[s]);
                    const float vr = core::dsp::sanitizeSample(auxR[s]);
                    subBlockAudioOutL_[s] += vl;
                    subBlockAudioOutR_[s] += vr;
                    pL = std::max(pL, std::abs(vl));
                    pR = std::max(pR, std::abs(vr));
                }
            }
            auxBlockPeaksL[static_cast<size_t>(b)] = std::max(auxBlockPeaksL[static_cast<size_t>(b)], pL);
            auxBlockPeaksR[static_cast<size_t>(b)] = std::max(auxBlockPeaksR[static_cast<size_t>(b)], pR);
        }

        previewAudioFifo_.mixInto(
            subBlockAudioOutL_.data(),
            subBlockAudioOutR_.data(),
            sliceLen,
            previewGain_.load(std::memory_order_relaxed));

        const bool softLim = softSafetyLimiterEnabled_.load(std::memory_order_relaxed);
        auto finalizeSample = [softLim](float raw) noexcept -> float {
            const float s = core::dsp::sanitizeSample(raw);
            if (!softLim)
                return std::clamp(s, -16.0f, 16.0f); // Bit-transparent up to +/-16.0 (+24 dBFS fuse)
            const float a = std::abs(s);
            if (a <= 0.94f)
                return s;
            const float ex = a - 0.94f;
            const float lim = 0.94f + 0.055f * (ex / (0.055f + ex));
            return (s < 0.0f) ? -lim : lim;
        };

        if (hostOutL != nullptr) {
            for (size_t s = 0; s < sliceLen; ++s) {
                const float v = finalizeSample(subBlockAudioOutL_[s]);
                hostOutL[offset + static_cast<int>(s)] = v;
                blockPeakL = std::max(blockPeakL, std::abs(v));
            }
        }
        if (hostOutR != nullptr) {
            for (size_t s = 0; s < sliceLen; ++s) {
                const float v = finalizeSample(subBlockAudioOutR_[s]);
                hostOutR[offset + static_cast<int>(s)] = v;
                blockPeakR = std::max(blockPeakR, std::abs(v));
            }
        }
        for (int ch = 2; ch < mainOutChCount; ++ch) {
            if (float* extraOut = hostOutPtrs[ch]) {
                const auto& srcExtra = subBlockAudioOutExtra_[static_cast<size_t>(ch - 2)];
                for (size_t s = 0; s < sliceLen; ++s)
                    extraOut[offset + static_cast<int>(s)] = core::dsp::sanitizeSample(srcExtra[s]);
            }
        }
        for (int ch = mainOutChCount; ch < mainOut.getNumChannels(); ++ch) {
            if (float* extraOut = mainOut.getWritePointer(ch))
                std::fill_n(extraOut + offset, sliceLen, 0.0f);
        }

        totalSamplesProcessed_ += sliceLen;
        offset += static_cast<int>(sliceLen);
    }

    for (int busIdx = 1; busIdx < outBusCount; ++busIdx) {
        if (!getBus(false, busIdx)->isEnabled())
            getBusBuffer(buffer, false, busIdx).clear();
    }
    for (int b = 0; b < auxCount; ++b) {
        const size_t bi = static_cast<size_t>(b);
        const float prevAuxL = auxBusPeakL_[bi].load(std::memory_order_relaxed);
        const float prevAuxR = auxBusPeakR_[bi].load(std::memory_order_relaxed);
        auxBusPeakL_[bi].store(std::max(auxBlockPeaksL[bi], prevAuxL * 0.85f), std::memory_order_relaxed);
        auxBusPeakR_[bi].store(std::max(auxBlockPeaksR[bi], prevAuxR * 0.85f), std::memory_order_relaxed);
    }
    (void)numOutCh;

    if (config_.producesMidi && (tape->hasMidiOutput || config_.isMidiEffect || blockMidiOutCount_ > 0)) {
        midiOutSwap_.clear();
        for (size_t i = 0; i < blockMidiOutCount_; ++i) {
            const auto& ev = blockMidiOutScratch_[i];
            const uint8_t kind = ev.status & 0xF0u;
            const int byteLen = (ev.status >= 0xF8u) ? 1
                : ((kind == 0xC0u || kind == 0xD0u) ? 2 : 3);
            const uint8_t bytes[3] = {ev.status, ev.data1, ev.data2};
            midiOutSwap_.addEvent(bytes, byteLen, static_cast<int>(ev.sampleOffset));
        }
        midiMessages.swapWith(midiOutSwap_);
    }

    const float prevL = masterPeakL_.load(std::memory_order_relaxed);
    const float prevR = masterPeakR_.load(std::memory_order_relaxed);
    clapDirectMidiCount_ = 0;
    masterPeakL_.store(std::max(blockPeakL, prevL * 0.85f), std::memory_order_relaxed);
    masterPeakR_.store(std::max(blockPeakR, prevR * 0.85f), std::memory_order_relaxed);

    const auto elapsedUs = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - blockStart).count();
    const double budgetUs = (static_cast<double>(numSamples) / std::max(8000.0, currentSampleRate_.load(std::memory_order_relaxed))) * 1.0e6;
    const float instantPct = static_cast<float>(std::clamp((elapsedUs / std::max(1.0, budgetUs)) * 100.0, 0.0, 200.0));
    const float prevCpu = audioCpuPercent_.load(std::memory_order_relaxed);
    audioCpuPercent_.store(prevCpu * 0.88f + instantPct * 0.12f, std::memory_order_relaxed);

    // Bridge latest audio sub-block RMS, waveform & 64-bin spectrum to GPU / UI Perform renderers (zero-alloc)
    if (hostOutL != nullptr && numSamples > 0) {
        const size_t tail = std::min<size_t>(static_cast<size_t>(numSamples), core::kSubBlockSize);
        const float* pL = hostOutL + (numSamples - static_cast<int>(tail));
        const float* pR = (hostOutR != nullptr) ? (hostOutR + (numSamples - static_cast<int>(tail))) : pL;
        for (size_t i = 0; i < 16 && i < registeredParams_.size(); ++i)
            cvTelemetryScratch_[i] = registeredParams_[i] ? registeredParams_[i]->convertTo0to1(registeredParams_[i]->get()) : 0.0f;
        visualTelemetry_.pushAudioSubBlock(
            std::span<const float>(pL, tail),
            std::span<const float>(pR, tail),
            cvTelemetryScratch_);
    }

    const uint64_t pNode = probeNodeId_.load(std::memory_order_relaxed);
    if (pNode != 0) {
        const uint32_t pIdx = probePortIdx_.load(std::memory_order_relaxed);
        const bool pOut = probeIsOutput_.load(std::memory_order_relaxed) != 0;
        if (const auto* entry = tape->findPortProbe(pNode, pIdx, pOut)) {
            probeSigType_.store(static_cast<uint8_t>(entry->type), std::memory_order_relaxed);
            if ((entry->type == core::SignalType::Audio || entry->type == core::SignalType::CV)
                && entry->audioArenaOffset < tape->audioArena.size())
            {
                const size_t avail = std::min<size_t>(core::kSubBlockSize, tape->audioArena.size() - entry->audioArenaOffset);
                const float* ptr = tape->audioArena.data() + entry->audioArenaOffset;
                float sqSum = 0.0f;
                for (size_t i = 0; i < avail; ++i)
                    sqSum += ptr[i] * ptr[i];
                probeSampleValue_.store(avail > 0 ? ptr[avail - 1] : 0.0f, std::memory_order_relaxed);
                probeRmsValue_.store(avail > 0 ? std::sqrt(sqSum / static_cast<float>(avail)) : 0.0f, std::memory_order_relaxed);
                probeEventCount_.store(0, std::memory_order_relaxed);
            } else if (entry->type == core::SignalType::Midi && entry->counterIndex < tape->midiCounters.size()) {
                probeEventCount_.store(static_cast<int>(tape->midiCounters[entry->counterIndex]), std::memory_order_relaxed);
                probeSampleValue_.store(0.0f, std::memory_order_relaxed);
                probeRmsValue_.store(0.0f, std::memory_order_relaxed);
            } else if (entry->type == core::SignalType::Data && entry->counterIndex < tape->dataCounters.size()) {
                probeEventCount_.store(static_cast<int>(tape->dataCounters[entry->counterIndex]), std::memory_order_relaxed);
                probeSampleValue_.store(0.0f, std::memory_order_relaxed);
                probeRmsValue_.store(0.0f, std::memory_order_relaxed);
            }
        }
    }
}

void PlugitAudioProcessor::setProbeTarget(uint64_t nodeId, uint32_t portIndex, bool isOutput) noexcept
{
    probePortIdx_.store(portIndex, std::memory_order_relaxed);
    probeIsOutput_.store(isOutput ? 1 : 0, std::memory_order_relaxed);
    probeNodeId_.store(nodeId, std::memory_order_relaxed);
}

void PlugitAudioProcessor::clearProbeTarget() noexcept
{
    probeNodeId_.store(0, std::memory_order_relaxed);
}

PlugitAudioProcessor::ProbeReadout PlugitAudioProcessor::getProbeReadout() const noexcept
{
    ProbeReadout r;
    const uint64_t pNode = probeNodeId_.load(std::memory_order_relaxed);
    if (pNode == 0) return r;
    r.active = true;
    r.type = static_cast<core::SignalType>(probeSigType_.load(std::memory_order_relaxed));
    r.instantValue = probeSampleValue_.load(std::memory_order_relaxed);
    r.rmsValue = probeRmsValue_.load(std::memory_order_relaxed);
    r.eventCount = probeEventCount_.load(std::memory_order_relaxed);
    return r;
}

juce::AudioProcessorEditor* PlugitAudioProcessor::createEditor()
{
    return new PlugitPerformEditor(*this);
}

void PlugitAudioProcessor::flushRegisteredParametersToPatch()
{
    auto flushOne = [&](const model::ParameterBindingModel& b) {
        if (b.targetNodeId == 0 || b.targetParamName.empty())
            return;
        const int32_t slot = resolveSlotForBinding(b);
        if (slot < 0 || static_cast<size_t>(slot) >= registeredParams_.size())
            return;
        if (const auto* param = registeredParams_[static_cast<size_t>(slot)]) {
            const float norm = param->convertTo0to1(param->get());
            const float plain = normToPlain(norm, b.minValue, b.maxValue, b.skew);
            patchDoc_.setNodeParam(b.targetNodeId, b.targetParamName, plain, false);
        }
    };
    for (const auto& b : patchDoc_.bindings())
        flushOne(b);
    for (const auto& w : patchDoc_.scene().widgets) {
        if (w.binding.targetNodeId != 0)
            flushOne(w.binding);
        if ((w.kind == model::SceneWidgetKind::XYPad || w.kind == model::SceneWidgetKind::ShaderOrb)
            && w.bindingY.targetNodeId != 0)
            flushOne(w.bindingY);
    }
}

void PlugitAudioProcessor::getStateInformation(juce::MemoryBlock& destData)
{
    std::string jsonStr;
    {
        std::lock_guard<std::mutex> lock(modelMutex_);
        flushRegisteredParametersToPatch();
        if (vst3Supervisor_) {
            vst3Supervisor_->captureAllStateChunks(patchDoc_);
        }
        auto j = patchDoc_.toJson();
        const auto ccMaps = midiLearn_.snapshot();
        if (!ccMaps.empty()) {
            nlohmann::json jCc = nlohmann::json::array();
            for (const auto& m : ccMaps) {
                jCc.push_back({
                    {"cc", m.cc},
                    {"channel", m.channel},
                    {"invert", m.invert},
                    {"paramSlot", m.paramSlot},
                    {"minNorm", m.minNorm},
                    {"maxNorm", m.maxNorm},
                });
            }
            j["midiLearn"] = std::move(jCc);
        }
        j["hqOversampling"] = realtimeOsFactor_.load(std::memory_order_relaxed);
        j["hqOversampleFilter"] = static_cast<int>(osFilterMode_.load(std::memory_order_acquire));
        jsonStr = j.dump();
    }
    juce::MemoryOutputStream stream(destData, true);
    stream.writeString(jsonStr);
}

void PlugitAudioProcessor::setStateInformation(const void* data, int sizeInBytes)
{
    if (data == nullptr || sizeInBytes <= 0)
        return;

    juce::MemoryInputStream stream(data, static_cast<size_t>(sizeInBytes), false);
    const auto str = stream.readString().toStdString();
    if (str.empty())
        return;

    try {
        const auto j = nlohmann::json::parse(str);
        bool loaded = false;
        std::function<void()> cb;
        {
            std::lock_guard<std::mutex> lock(modelMutex_);
            loaded = patchDoc_.fromJson(j, registry_);
            if (loaded) {
                midiLearn_.clearAll();
                if (j.contains("midiLearn") && j["midiLearn"].is_array()) {
                    for (const auto& jm : j["midiLearn"]) {
                        MidiCcMapping m;
                        m.active = true;
                        m.cc = static_cast<uint8_t>(std::clamp(jm.value("cc", 0), 0, 127));
                        m.channel = static_cast<int8_t>(std::clamp(jm.value("channel", -1), -1, 15));
                        m.invert = jm.value("invert", false);
                        m.paramSlot = jm.value("paramSlot", -1);
                        m.minNorm = jm.value("minNorm", 0.0f);
                        m.maxNorm = jm.value("maxNorm", 1.0f);
                        (void)midiLearn_.addOrReplaceMapping(m);
                    }
                }
                cb = onPatchReloaded;
                if (j.contains("hqOversampling") && j["hqOversampling"].is_number())
                    realtimeOsFactor_.store(clampOversampleFactor(j["hqOversampling"].get<int>()), std::memory_order_relaxed);
                if (j.contains("hqOversampleFilter") && j["hqOversampleFilter"].is_number()) {
                    const int fm = j["hqOversampleFilter"].get<int>();
                    osFilterMode_.store(fm == 1 ? core::dsp::OversampleFilterMode::LinearPhaseFIR
                                                : core::dsp::OversampleFilterMode::MinimumPhaseIIR,
                                        std::memory_order_release);
                }
            }
        }
        if (loaded) {
            {
                std::lock_guard<std::mutex> lock(modelMutex_);
                syncRegisteredParametersFromPatch();
            }
            recompileGraph();
            if (cb) {
                juce::MessageManager::callAsync([cb]() { cb(); });
            }
        }
    } catch (...) {
        // Ignore malformed host state blocks safely
    }
}

std::filesystem::path PlugitAudioProcessor::defaultUserPresetDir() const
{
    const std::string vendor = config_.companyName.isNotEmpty() ? config_.companyName.toStdString() : std::string("Plugit");
    const std::string plugin = config_.pluginName.isNotEmpty() ? config_.pluginName.toStdString() : std::string("PlugitPlugin");
    return UserPresetStore::defaultPresetDirectory(vendor, plugin);
}

std::filesystem::path PlugitAudioProcessor::resolvedUserPresetDir() const
{
    return userPresetDirOverride_.empty() ? defaultUserPresetDir() : userPresetDirOverride_;
}

std::vector<PlugitAudioProcessor::RuntimeFactoryPreset> PlugitAudioProcessor::runtimeFactoryPresets() const
{
    std::vector<RuntimeFactoryPreset> out;
    std::lock_guard<std::mutex> lock(modelMutex_);
    const auto& bank = patchDoc_.exportFactoryBank();
    if (bank.empty())
        return out;
    out.reserve(bank.size());
    for (const auto& fp : bank.presets()) {
        if (!fp.includeInExport)
            continue;
        out.push_back({fp.id, fp.name, fp.category, fp.author});
    }
    return out;
}

bool PlugitAudioProcessor::applyRuntimeFactoryPreset(const std::string& presetId)
{
    std::vector<std::pair<model::ParameterBindingModel, float>> updates;
    {
        std::lock_guard<std::mutex> lock(modelMutex_);
        const auto* spec = patchDoc_.exportFactoryBank().findById(presetId);
        if (!spec)
            return false;
        (void)model::applyFactoryPreset(*spec, patchDoc_);
        patchDoc_.scene().activeDevicePresetName = spec->name;
        patchDoc_.scene().activeDevicePresetCategory = spec->category;

        for (const auto& w : patchDoc_.scene().widgets) {
            auto collect = [&](const model::ParameterBindingModel& b) {
                if (b.targetNodeId == 0 || b.targetParamName.empty())
                    return;
                if (const auto* nm = patchDoc_.findNodeRecursive(b.targetNodeId)) {
                    if (const auto it = nm->params.find(b.targetParamName); it != nm->params.end())
                        updates.emplace_back(b, it->second);
                }
            };
            collect(w.binding);
            collect(w.bindingY);
        }
    }
    for (const auto& [b, val] : updates)
        setWidgetParamValueDuringGesture(b, val);
    {
        std::lock_guard<std::mutex> lock(modelMutex_);
        syncRegisteredParametersFromPatch();
    }
    triggerParamResync();
    return true;
}

std::vector<PlugitAudioProcessor::UnifiedPresetRef> PlugitAudioProcessor::listUnifiedPresets() const
{
    std::vector<UnifiedPresetRef> out;
    const auto compiled = runtimeFactoryPresets();
    if (!compiled.empty()) {
        for (const auto& fp : compiled)
            out.push_back({true, fp.id, fp.name, fp.category.empty() ? "Factory" : fp.category, false});
    } else if (config_.useStudio128Slots) {
        for (const auto& fp : model::PatchDocument::factoryPresets())
            out.push_back({true, fp.id, fp.name, fp.category.empty() ? "Factory" : fp.category, false});
    }

    const UserPresetStore store(resolvedUserPresetDir());
    for (const auto& up : store.list()) {
        out.push_back({false, up.filePath.string(), up.name, up.category, up.favorite});
    }
    return out;
}

bool PlugitAudioProcessor::applyUnifiedPreset(const UnifiedPresetRef& ref)
{
    if (ref.isFactory) {
        if (applyRuntimeFactoryPreset(ref.idOrPath))
            return true;
        {
            std::lock_guard<std::mutex> lock(modelMutex_);
            if (!patchDoc_.loadFactoryPreset(ref.idOrPath, registry_))
                return false;
        }
        recompileGraph();
        std::function<void()> cb;
        {
            std::lock_guard<std::mutex> lock(modelMutex_);
            cb = onPatchReloaded;
        }
        if (cb)
            cb();
        return true;
    }

    UserPresetStore store(resolvedUserPresetDir());
    UserPresetEntry entry;
    if (!store.load(std::filesystem::path(ref.idOrPath), entry))
        return false;
    return UserPresetStore::applyToProcessor(*this, entry);
}

bool PlugitAudioProcessor::stepUnifiedPreset(int delta)
{
    const auto list = listUnifiedPresets();
    if (list.empty())
        return false;

    std::string curName, curId;
    const std::string liveName = activeFactoryPresetName();
    {
        std::lock_guard<std::mutex> lock(modelMutex_);
        curName = patchDoc_.scene().activeDevicePresetName.empty()
            ? patchDoc_.name()
            : patchDoc_.scene().activeDevicePresetName;
        curId = patchDoc_.meta().patchId;
    }

    int curIdx = 0;
    for (size_t i = 0; i < list.size(); ++i) {
        if ((!liveName.empty() && list[i].name == liveName)
            || (!curId.empty() && list[i].idOrPath == curId)
            || list[i].name == curName) {
            curIdx = static_cast<int>(i);
            break;
        }
    }
    const int n = static_cast<int>(list.size());
    const int nextIdx = ((curIdx + delta) % n + n) % n;
    return applyUnifiedPreset(list[static_cast<size_t>(nextIdx)]);
}

RuntimeControlSnapshot PlugitAudioProcessor::captureRuntimeSnapshot()
{
    RuntimeControlSnapshot snap;
    snap.valid = true;
    snap.slotNorms.reserve(registeredParams_.size());
    for (const auto* p : registeredParams_)
        snap.slotNorms.push_back(p ? p->convertTo0to1(p->get()) : 0.0f);

    std::lock_guard<std::mutex> lock(modelMutex_);
    for (const auto& w : patchDoc_.scene().widgets) {
        auto capAxis = [&](const model::ParameterBindingModel& b) {
            if (b.targetNodeId == 0 || b.targetParamName.empty())
                return;
            if (const auto* nm = patchDoc_.findNodeRecursive(b.targetNodeId)) {
                if (const auto it = nm->params.find(b.targetParamName); it != nm->params.end())
                    snap.nodeParams.push_back({b.targetNodeId, b.targetParamName, it->second});
            }
        };
        capAxis(w.binding);
        if (w.kind == model::SceneWidgetKind::XYPad || w.kind == model::SceneWidgetKind::ShaderOrb
            || w.kind == model::SceneWidgetKind::RangeSlider)
            capAxis(w.bindingY);
        if (w.kind == model::SceneWidgetKind::TextInput)
            snap.widgetTexts.push_back({w.id, w.label});
    }
    return snap;
}

void PlugitAudioProcessor::applyRuntimeSnapshot(const RuntimeControlSnapshot& snap, const char*)
{
    if (!snap.valid)
        return;
    const size_t n = std::min(snap.slotNorms.size(), registeredParams_.size());
    for (size_t i = 0; i < n; ++i) {
        if (auto* p = registeredParams_[i]) {
            const float targetNorm = std::clamp(snap.slotNorms[i], 0.0f, 1.0f);
            if (std::abs(p->convertTo0to1(p->get()) - targetNorm) > 1.0e-5f) {
                p->beginChangeGesture();
                p->setValueNotifyingHost(targetNorm);
                p->endChangeGesture();
            }
        }
    }

    {
        std::lock_guard<std::mutex> lock(modelMutex_);
        for (const auto& np : snap.nodeParams)
            patchDoc_.setNodeParam(np.nodeId, np.paramName, np.plainValue, false);
        for (const auto& wt : snap.widgetTexts) {
            if (auto* w = patchDoc_.scene().findWidget(wt.widgetId))
                w->label = wt.label;
        }
    }
    triggerParamResync();
}

void PlugitAudioProcessor::toggleABCompare()
{
    const int cur = std::clamp(activeCompareSlot_, 0, 1);
    const int next = 1 - cur;
    abCompareSlots_[static_cast<size_t>(cur)] = captureRuntimeSnapshot();
    activeCompareSlot_ = next;
    if (!abCompareSlots_[static_cast<size_t>(next)].valid)
        abCompareSlots_[static_cast<size_t>(next)] = abCompareSlots_[static_cast<size_t>(cur)];
    applyRuntimeSnapshot(abCompareSlots_[static_cast<size_t>(next)]);
}

void PlugitAudioProcessor::copyActiveCompareToOther()
{
    const int cur = std::clamp(activeCompareSlot_, 0, 1);
    const int other = 1 - cur;
    abCompareSlots_[static_cast<size_t>(cur)] = captureRuntimeSnapshot();
    abCompareSlots_[static_cast<size_t>(other)] = abCompareSlots_[static_cast<size_t>(cur)];
}

bool PlugitAudioProcessor::undoRuntimeParam()
{
    const auto* snap = paramUndoStack_.stepUndo();
    if (!snap)
        return false;
    applyRuntimeSnapshot(*snap);
    return true;
}

bool PlugitAudioProcessor::redoRuntimeParam()
{
    const auto* snap = paramUndoStack_.stepRedo();
    if (!snap)
        return false;
    applyRuntimeSnapshot(*snap);
    return true;
}

void PlugitAudioProcessor::pollMidiLearnUpdates()
{
    if (midiLearnTargetSlot_ >= 0) {
        uint8_t cc = 0;
        int8_t ch = -1;
        if (midiLearn_.consumeCapturedLearn(midiLearnTargetSlot_, cc, ch))
            midiLearnTargetSlot_ = -1;
    }

    const size_t n = std::min(MidiLearnTable::kMaxHostNotifySlots, registeredParams_.size());
    for (size_t i = 0; i < n; ++i) {
        const int32_t q16 = midiLearn_.takePendingNotifyQ16(i);
        if (q16 >= 0 && registeredParams_[i] != nullptr) {
            const float norm = std::clamp(static_cast<float>(q16) / 65535.0f, 0.0f, 1.0f);
            registeredParams_[i]->setValueNotifyingHost(norm);
        }
    }
}

float PlugitAudioProcessor::auxBusPeakLeft(size_t auxIdx) const noexcept
{
    if (auxIdx >= core::kMaxAuxOutputBuses)
        return 0.0f;
    return auxBusPeakL_[auxIdx].load(std::memory_order_relaxed);
}

float PlugitAudioProcessor::auxBusPeakRight(size_t auxIdx) const noexcept
{
    if (auxIdx >= core::kMaxAuxOutputBuses)
        return 0.0f;
    return auxBusPeakR_[auxIdx].load(std::memory_order_relaxed);
}

bool PlugitAudioProcessor::supportsVoiceInfo()
{
    return config_.isSynth;
}

bool PlugitAudioProcessor::voiceInfoGet(clap_voice_info* info)
{
    if (info == nullptr || !config_.isSynth)
        return false;
    info->voice_count = static_cast<uint32_t>(core::kMaxPolyVoices);
    info->voice_capacity = static_cast<uint32_t>(core::kMaxPolyVoices);
    info->flags = CLAP_VOICE_INFO_SUPPORTS_OVERLAPPING_NOTES;
    return true;
}

bool PlugitAudioProcessor::supportsDirectEvent(uint16_t space_id, uint16_t type)
{
    return space_id == CLAP_CORE_EVENT_SPACE_ID
        && (type == CLAP_EVENT_NOTE_EXPRESSION
            || type == CLAP_EVENT_NOTE_ON
            || type == CLAP_EVENT_NOTE_OFF);
}

void PlugitAudioProcessor::handleDirectEvent(const clap_event_header_t* event, int sampleOffset)
{
    if (event == nullptr || event->space_id != CLAP_CORE_EVENT_SPACE_ID)
        return;

    const int relOffset = std::max(0, static_cast<int>(event->time) - sampleOffset);
    switch (event->type) {
    case CLAP_EVENT_NOTE_ON: {
        const auto* ne = reinterpret_cast<const clap_event_note_t*>(event);
        const uint8_t ch = static_cast<uint8_t>(std::clamp<int>(ne->channel, 0, 15));
        const uint8_t key = static_cast<uint8_t>(std::clamp<int>(ne->key, 0, 127));
        const uint8_t vel7 = static_cast<uint8_t>(
            std::clamp(static_cast<int>(std::lround(ne->velocity * 127.0)), 1, 127));
        polyModTable_->queueIncomingNoteId(ch, key, ne->note_id);
        if (clapDirectMidiCount_ < clapDirectMidiScratch_.size()) {
            clapDirectMidiScratch_[clapDirectMidiCount_++] = core::MidiEvent{
                static_cast<uint8_t>(0x90u | ch),
                key,
                vel7,
                static_cast<uint32_t>(relOffset),
            };
        }
        break;
    }
    case CLAP_EVENT_NOTE_OFF: {
        const auto* ne = reinterpret_cast<const clap_event_note_t*>(event);
        const uint8_t ch = static_cast<uint8_t>(std::clamp<int>(ne->channel, 0, 15));
        const uint8_t key = static_cast<uint8_t>(std::clamp<int>(ne->key, 0, 127));
        const uint8_t vel7 = static_cast<uint8_t>(
            std::clamp(static_cast<int>(std::lround(ne->velocity * 127.0)), 0, 127));
        polyModTable_->queueIncomingNoteOffId(ch, key, ne->note_id);
        if (clapDirectMidiCount_ < clapDirectMidiScratch_.size()) {
            clapDirectMidiScratch_[clapDirectMidiCount_++] = core::MidiEvent{
                static_cast<uint8_t>(0x80u | ch),
                key,
                vel7,
                static_cast<uint32_t>(relOffset),
            };
        }
        break;
    }
    case CLAP_EVENT_NOTE_EXPRESSION: {
        const auto* ee = reinterpret_cast<const clap_event_note_expression_t*>(event);
        polyModTable_->applyNoteExpression(
            ee->note_id,
            ee->channel,
            ee->key,
            static_cast<uint32_t>(ee->expression_id),
            ee->value);
        break;
    }
    default:
        break;
    }
}

void PlugitAudioProcessor::addOutboundEventsToQueue(const clap_output_events* out_events,
                                                    const juce::MidiBuffer& midiBuffer,
                                                    int sampleOffset)
{
    if (out_events == nullptr || out_events->try_push == nullptr)
        return;

    std::array<core::NoteEndEvent, 64> noteEnds{};
    const size_t endedCount = polyModTable_->drainNoteEnds(noteEnds.data(), noteEnds.size());
    for (size_t i = 0; i < endedCount; ++i) {
        const auto& ev = noteEnds[i];
        clap_event_note_t noteEnd{};
        noteEnd.header.size = sizeof(clap_event_note_t);
        noteEnd.header.type = static_cast<uint16_t>(CLAP_EVENT_NOTE_END);
        noteEnd.header.time = static_cast<uint32_t>(std::max(0, sampleOffset) + static_cast<int>(ev.sampleOffset));
        noteEnd.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
        noteEnd.header.flags = 0;
        noteEnd.note_id = ev.noteId;
        noteEnd.port_index = ev.portIndex;
        noteEnd.channel = ev.channel;
        noteEnd.key = ev.key;
        noteEnd.velocity = 0.0;
        out_events->try_push(out_events, reinterpret_cast<const clap_event_header_t*>(&noteEnd));
    }

    const size_t umpCount = blockUmpCount_.load(std::memory_order_relaxed);
    if (config_.producesMidi && config_.supportsMidi2 && umpCount > 0) {
        for (size_t ui = 0; ui < umpCount; ++ui) {
            const auto& pkt = blockUmpScratch_[ui];
            clap_event_midi2_t midi2Evt{};
            midi2Evt.header.size = sizeof(clap_event_midi2_t);
            midi2Evt.header.type = static_cast<uint16_t>(CLAP_EVENT_MIDI2);
            midi2Evt.header.time = static_cast<uint32_t>(std::max(0, static_cast<int>(pkt.sampleOffset) + sampleOffset));
            midi2Evt.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
            midi2Evt.header.flags = 0;
            midi2Evt.port_index = 0;
            midi2Evt.data[0] = pkt.word0;
            midi2Evt.data[1] = pkt.word1;
            midi2Evt.data[2] = 0;
            midi2Evt.data[3] = 0;
            out_events->try_push(out_events, reinterpret_cast<const clap_event_header_t*>(&midi2Evt));
        }
    }

    if (config_.producesMidi) {
        for (const auto meta : midiBuffer) {
            const auto msg = meta.getMessage();
            const int msgSize = msg.getRawDataSize();
            if (msgSize == 2 || msgSize == 3) {
                clap_event_midi_t midiEvt{};
                midiEvt.header.size = sizeof(clap_event_midi_t);
                midiEvt.header.type = static_cast<uint16_t>(CLAP_EVENT_MIDI);
                midiEvt.header.time = static_cast<uint32_t>(std::max(0, meta.samplePosition + sampleOffset));
                midiEvt.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
                midiEvt.header.flags = 0;
                midiEvt.port_index = 0;
                const auto* raw = msg.getRawData();
                midiEvt.data[0] = raw[0];
                midiEvt.data[1] = raw[1];
                midiEvt.data[2] = (msgSize >= 3) ? raw[2] : 0;
                out_events->try_push(out_events, reinterpret_cast<const clap_event_header_t*>(&midiEvt));
            }
        }
    }
}

} // namespace plugit::runtime
