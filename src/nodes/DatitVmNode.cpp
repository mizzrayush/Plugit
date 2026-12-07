#include "plugit/nodes/DatitVmNode.h"
#include "plugit/core/dsp/WavLoader.h"
#include "plugit/nodes/SelectiveNodes.h"
#include <algorithm>
#include <cmath>

namespace plugit::nodes {

namespace {

constexpr const char* kDefaultDatitSource = R"(@name "Datit Soft Saturator";
@category "Datit";

in inL: audio;
in inR: audio;
out outL: audio;
out outR: audio;
param drive(min=1.0, max=12.0, default=1.5);

sample {
    outL = tanh(inL * drive) / max(0.5, tanh(drive));
    outR = tanh(inR * drive) / max(0.5, tanh(drive));
}
)";

constexpr std::array<core::PortDescriptor, 6> kDatitClassicPorts = {{
    {"inL",  core::SignalType::Audio, false},
    {"inR",  core::SignalType::Audio, false},
    {"cv1",  core::SignalType::CV,    false},
    {"cv2",  core::SignalType::CV,    false},
    {"outL", core::SignalType::Audio, true},
    {"outR", core::SignalType::Audio, true},
}};

constexpr std::array<core::ParameterDescriptor, 33> kDatitParams = {{
    {"p0",  "Param 1",  0.0f, 1.0f, 0.5f, 1.0f, ""},
    {"p1",  "Param 2",  0.0f, 1.0f, 0.5f, 1.0f, ""},
    {"p2",  "Param 3",  0.0f, 1.0f, 0.5f, 1.0f, ""},
    {"p3",  "Param 4",  0.0f, 1.0f, 0.5f, 1.0f, ""},
    {"p4",  "Param 5",  0.0f, 1.0f, 0.5f, 1.0f, ""},
    {"p5",  "Param 6",  0.0f, 1.0f, 0.5f, 1.0f, ""},
    {"p6",  "Param 7",  0.0f, 1.0f, 0.5f, 1.0f, ""},
    {"p7",  "Param 8",  0.0f, 1.0f, 0.5f, 1.0f, ""},
    {"p8",  "Param 9",  0.0f, 1.0f, 0.5f, 1.0f, ""},
    {"p9",  "Param 10", 0.0f, 1.0f, 0.5f, 1.0f, ""},
    {"p10", "Param 11", 0.0f, 1.0f, 0.5f, 1.0f, ""},
    {"p11", "Param 12", 0.0f, 1.0f, 0.5f, 1.0f, ""},
    {"p12", "Param 13", 0.0f, 1.0f, 0.5f, 1.0f, ""},
    {"p13", "Param 14", 0.0f, 1.0f, 0.5f, 1.0f, ""},
    {"p14", "Param 15", 0.0f, 1.0f, 0.5f, 1.0f, ""},
    {"p15", "Param 16", 0.0f, 1.0f, 0.5f, 1.0f, ""},
    {"p16", "Param 17", 0.0f, 1.0f, 0.5f, 1.0f, ""},
    {"p17", "Param 18", 0.0f, 1.0f, 0.5f, 1.0f, ""},
    {"p18", "Param 19", 0.0f, 1.0f, 0.5f, 1.0f, ""},
    {"p19", "Param 20", 0.0f, 1.0f, 0.5f, 1.0f, ""},
    {"p20", "Param 21", 0.0f, 1.0f, 0.5f, 1.0f, ""},
    {"p21", "Param 22", 0.0f, 1.0f, 0.5f, 1.0f, ""},
    {"p22", "Param 23", 0.0f, 1.0f, 0.5f, 1.0f, ""},
    {"p23", "Param 24", 0.0f, 1.0f, 0.5f, 1.0f, ""},
    {"p24", "Param 25", 0.0f, 1.0f, 0.5f, 1.0f, ""},
    {"p25", "Param 26", 0.0f, 1.0f, 0.5f, 1.0f, ""},
    {"p26", "Param 27", 0.0f, 1.0f, 0.5f, 1.0f, ""},
    {"p27", "Param 28", 0.0f, 1.0f, 0.5f, 1.0f, ""},
    {"p28", "Param 29", 0.0f, 1.0f, 0.5f, 1.0f, ""},
    {"p29", "Param 30", 0.0f, 1.0f, 0.5f, 1.0f, ""},
    {"p30", "Param 31", 0.0f, 1.0f, 0.5f, 1.0f, ""},
    {"p31", "Param 32", 0.0f, 1.0f, 0.5f, 1.0f, ""},
    {"mix", "Mix",      0.0f, 1.0f, 1.0f, 1.0f, ""},
}};

core::SignalType signalDomainToSignalType(core::datit::SignalDomain dom) noexcept
{
    switch (dom) {
    case core::datit::SignalDomain::CV:   return core::SignalType::CV;
    case core::datit::SignalDomain::Midi: return core::SignalType::Midi;
    case core::datit::SignalDomain::Data: return core::SignalType::Data;
    default:                              return core::SignalType::Audio;
    }
}

} // namespace

DatitVmNode::DatitVmNode()
    : sharedBank_(std::make_shared<core::datit::SharedDataBank>())
    , activePorts_(kDatitClassicPorts.begin(), kDatitClassicPorts.end())
    , activeParams_(kDatitParams)
{
    for (uint32_t i = 0; i < kNumMacroParams; ++i)
        macroParams_[i].store(0.5f, std::memory_order_relaxed);
    macroParams_[kParamMix].store(1.0f, std::memory_order_relaxed);
    for (auto& ring : dryPdcRing_)
        ring.assign(kMaxDryPdc, 0.0f);

    setProgramSource(kDefaultDatitSource);
}

std::span<const core::PortDescriptor> DatitVmNode::getPorts() const noexcept
{
    return activePorts_;
}

std::span<const core::ParameterDescriptor> DatitVmNode::getParameters() const noexcept
{
    if (!exposedParams_.empty())
        return exposedParams_;
    return activeParams_;
}

uint32_t DatitVmNode::getLatencySamples() const noexcept
{
    return reportedLatencySamples_.load(std::memory_order_acquire);
}

double DatitVmNode::mapMacroToPlain(const core::datit::CompiledParamDesc& p, float norm) noexcept
{
    const double n = std::clamp(static_cast<double>(norm), 0.0, 1.0);
    const double skew = std::max(0.05, p.skew);
    double plain = p.minVal + (p.maxVal - p.minVal) * std::pow(n, 1.0 / skew);
    if (p.step > 0.0) {
        plain = p.minVal + std::round((plain - p.minVal) / p.step) * p.step;
        plain = std::clamp(plain, p.minVal, p.maxVal);
    }
    return plain;
}

void DatitVmNode::rebuildPortDescriptorsLocked(const core::datit::DatitBytecodeProgram& prog)
{
    activeParams_ = kDatitParams;
    const size_t nParams = std::min<size_t>(kNumMacroParams, prog.params.size());
    for (size_t i = 0; i < nParams; ++i) {
        const auto& pd = prog.params[i];
        paramNameStorage_[i] = pd.name;
        paramUnitStorage_[i] = pd.unit;
        const double range = std::max(1.0e-6, pd.maxVal - pd.minVal);
        const double prop = std::clamp((pd.defaultVal - pd.minVal) / range, 0.0, 1.0);
        const float defNorm = static_cast<float>(std::pow(prop, std::max(0.05, pd.skew)));
        const float normStep = (pd.step > 0.0)
            ? static_cast<float>(std::clamp(pd.step / range, 1.0e-5, 1.0))
            : 0.0f;
        activeParams_[i].displayName = paramNameStorage_[i].c_str();
        activeParams_[i].minValue = 0.0f;
        activeParams_[i].maxValue = 1.0f;
        activeParams_[i].defaultValue = defNorm;
        activeParams_[i].skew = 1.0f;
        activeParams_[i].unit = paramUnitStorage_[i].c_str();
        activeParams_[i].step = normStep;
    }

    exposedParams_.clear();
    exposedParams_.reserve(nParams + 1);
    for (size_t i = 0; i < nParams; ++i)
        exposedParams_.push_back(activeParams_[i]);
    exposedParams_.push_back(kDatitParams[kParamMix]);
    activeScriptParamCount_.store(static_cast<uint32_t>(nParams), std::memory_order_release);

    if (!prog.usesDynamicIo && prog.numInputPorts <= 2 && prog.numOutputPorts <= 2) {
        activePorts_.assign(kDatitClassicPorts.begin(), kDatitClassicPorts.end());
        portNameStorage_.clear();
        return;
    }

    activePorts_.clear();
    portNameStorage_.clear();
    portNameStorage_.reserve(prog.ports.size());
    for (const auto& pd : prog.ports) {
        portNameStorage_.push_back(pd.name);
        activePorts_.push_back(core::PortDescriptor{
            portNameStorage_.back().c_str(),
            signalDomainToSignalType(pd.domain),
            pd.isOutput
        });
    }
    if (activePorts_.empty())
        activePorts_.assign(kDatitClassicPorts.begin(), kDatitClassicPorts.end());
}

void DatitVmNode::publishSlot(std::unique_ptr<VmSlot> nextSlot, bool triggerFade)
{
    auto* raw = nextSlot.get();
    reportedLatencySamples_.store(raw ? raw->vm.getLatencySamples() : 0u, std::memory_order_release);
    activeSlot_.store(raw, std::memory_order_seq_cst);
    const uint64_t ep = audioEpoch_.load(std::memory_order_seq_cst);
    if (ownedActiveSlot_) {
        retiredSlots_.push_back(RetiredSlot{std::move(ownedActiveSlot_), ep});
    }
    ownedActiveSlot_ = std::move(nextSlot);
    if (triggerFade) {
        fadeTriggerCounter_.fetch_add(1, std::memory_order_release);
    } else {
        seenFadeTrigger_ = fadeTriggerCounter_.load(std::memory_order_acquire);
        fadeSamplesLeft_ = 0;
    }
    reclaimRetiredLocked();
}

void DatitVmNode::reclaimRetiredLocked()
{
    const uint64_t nowEpoch = audioEpoch_.load(std::memory_order_seq_cst);
    auto it = retiredSlots_.begin();
    while (it != retiredSlots_.end()) {
        const bool wasIdle = (it->retireEpoch & 1ULL) == 0ULL;
        const bool movedPast = nowEpoch > it->retireEpoch;
        if (wasIdle || movedPast) {
            it = retiredSlots_.erase(it);
        } else {
            ++it;
        }
    }
}

void DatitVmNode::setSharedDataBank(std::shared_ptr<core::datit::SharedDataBank> bank)
{
    std::lock_guard<std::mutex> lock(compileMutex_);
    sharedBank_ = bank ? std::move(bank) : std::make_shared<core::datit::SharedDataBank>();
    if (ownedActiveSlot_ && ownedActiveSlot_->program) {
        auto fresh = std::make_unique<VmSlot>();
        fresh->program = ownedActiveSlot_->program;
        fresh->vm.setSharedDataBank(sharedBank_);
        fresh->vm.setProfilingEnabled(profilingEnabled_.load(std::memory_order_relaxed));
        fresh->vm.prepare(fresh->program, sampleRate_, maxSubBlockSize_);
        for (size_t i = 0; i < kNumMacroParams && i < fresh->program->params.size(); ++i) {
            const float norm = macroParams_[i].load(std::memory_order_relaxed);
            const double plain = mapMacroToPlain(fresh->program->params[i], norm);
            fresh->vm.setParam(static_cast<uint32_t>(i), static_cast<float>(plain));
            fresh->appliedParams[i] = norm;
        }
        publishSlot(std::move(fresh), false);
    }
}

std::shared_ptr<core::datit::SharedDataBank> DatitVmNode::sharedDataBank() const
{
    std::lock_guard<std::mutex> lock(compileMutex_);
    return sharedBank_;
}

void DatitVmNode::prepare(double sampleRate, size_t maxSubBlockSize)
{
    std::lock_guard<std::mutex> lock(compileMutex_);
    sampleRate_ = std::max(8000.0, sampleRate);
    maxSubBlockSize_ = std::max<size_t>(1, maxSubBlockSize);
    fadeTotalSamples_ = std::clamp(static_cast<int32_t>(sampleRate_ * 0.008), 32, 512);
    for (auto& ring : dryPdcRing_) {
        if (ring.size() != kMaxDryPdc)
            ring.assign(kMaxDryPdc, 0.0f);
        else
            std::fill(ring.begin(), ring.end(), 0.0f);
    }
    dryPdcWritePos_ = 0;

    if (ownedActiveSlot_ && ownedActiveSlot_->program) {
        auto fresh = std::make_unique<VmSlot>();
        fresh->program = ownedActiveSlot_->program;
        fresh->vm.setSharedDataBank(sharedBank_);
        fresh->vm.setProfilingEnabled(profilingEnabled_.load(std::memory_order_relaxed));
        fresh->vm.prepare(fresh->program, sampleRate_, maxSubBlockSize_);
        for (size_t i = 0; i < kNumMacroParams && i < fresh->program->params.size(); ++i) {
            const float norm = macroParams_[i].load(std::memory_order_relaxed);
            const double plain = mapMacroToPlain(fresh->program->params[i], norm);
            fresh->vm.setParam(static_cast<uint32_t>(i), static_cast<float>(plain));
            fresh->appliedParams[i] = norm;
        }
        publishSlot(std::move(fresh), false);
    }
}

void DatitVmNode::reset() noexcept
{
    resetGen_.fetch_add(1, std::memory_order_release);
}

void DatitVmNode::setParameter(uint32_t paramIndex, float plainOrNormalizedValue) noexcept
{
    const uint32_t mixIdx = activeScriptParamCount_.load(std::memory_order_relaxed);
    const float clamped = std::clamp(plainOrNormalizedValue, 0.0f, 1.0f);
    if (paramIndex == kParamMix || paramIndex == mixIdx) {
        macroParams_[kParamMix].store(clamped, std::memory_order_relaxed);
    } else if (paramIndex < kNumMacroParams) {
        macroParams_[paramIndex].store(clamped, std::memory_order_relaxed);
    }
}

bool DatitVmNode::setProgramSource(std::string_view source, std::string* errOut)
{
    const auto compiled = core::datit::DatitCompiler::compile(source);
    std::lock_guard<std::mutex> lock(compileMutex_);
    lastDiagnostics_ = compiled.diagnostics.format(source);

    // Error-resilient live coding: keep previous activeSlot_ running seamlessly on compile error
    if (!compiled.success || !compiled.bytecode) {
        if (errOut) *errOut = lastDiagnostics_;
        return false;
    }

    source_ = std::string(source);
    rebuildPortDescriptorsLocked(*compiled.bytecode);

    auto next = std::make_unique<VmSlot>();
    next->program = compiled.bytecode;
    next->vm.setSharedDataBank(sharedBank_);
    next->vm.setProfilingEnabled(profilingEnabled_.load(std::memory_order_relaxed));
    next->vm.prepare(next->program, sampleRate_, maxSubBlockSize_);
    const auto* prevProg = ownedActiveSlot_ ? ownedActiveSlot_->program.get() : nullptr;
    for (size_t i = 0; i < kNumMacroParams && i < next->program->params.size(); ++i) {
        const auto& pd = next->program->params[i];
        const bool keepExistingParam = (prevProg != nullptr && i < prevProg->params.size()
            && prevProg->params[i].name == pd.name
            && prevProg->params[i].minVal == pd.minVal
            && prevProg->params[i].maxVal == pd.maxVal
            && prevProg->params[i].defaultVal == pd.defaultVal);
        if (keepExistingParam) {
            const float curNorm = macroParams_[i].load(std::memory_order_relaxed);
            next->vm.setParam(static_cast<uint32_t>(i), static_cast<float>(mapMacroToPlain(pd, curNorm)));
            next->appliedParams[i] = curNorm;
        } else {
            const double range = std::max(1.0e-6, pd.maxVal - pd.minVal);
            const double prop = std::clamp((pd.defaultVal - pd.minVal) / range, 0.0, 1.0);
            const float defNorm = static_cast<float>(std::pow(prop, std::max(0.05, pd.skew)));
            macroParams_[i].store(defNorm, std::memory_order_relaxed);
            next->vm.setParam(static_cast<uint32_t>(i), static_cast<float>(pd.defaultVal));
            next->appliedParams[i] = defNorm;
        }
    }
    if (ownedActiveSlot_)
        next->vm.copyCompatibleStateFrom(ownedActiveSlot_->vm);
    publishSlot(std::move(next));
    return true;
}

void DatitVmNode::resetProgramState()
{
    std::lock_guard<std::mutex> lock(compileMutex_);
    if (sharedBank_)
        sharedBank_->clearAll();
    clearTrapsRequested_.store(true, std::memory_order_release);
    resetGen_.fetch_add(1, std::memory_order_release);
    lastTrapFlags_.store(0, std::memory_order_relaxed);
    lastOffendingLoopLine_.store(0, std::memory_order_relaxed);
}

std::string_view DatitVmNode::getProgramSource() const noexcept
{
    std::lock_guard<std::mutex> lock(compileMutex_);
    return source_;
}

size_t DatitVmNode::feedCount() const
{
    std::lock_guard<std::mutex> lock(compileMutex_);
    return (ownedActiveSlot_ && ownedActiveSlot_->program) ? ownedActiveSlot_->program->feeds.size() : 0u;
}

std::string DatitVmNode::feedName(size_t index) const
{
    std::lock_guard<std::mutex> lock(compileMutex_);
    if (ownedActiveSlot_ && ownedActiveSlot_->program && index < ownedActiveSlot_->program->feeds.size())
        return ownedActiveSlot_->program->feeds[index].name;
    return {};
}

bool DatitVmNode::triggerFeedSamples(
    uint32_t feedIndex,
    std::span<const float> ch0,
    std::span<const float> ch1,
    double sourceSampleRate,
    bool syncForTests)
{
    core::datit::FeedJobRequest req;
    {
        std::lock_guard<std::mutex> lock(compileMutex_);
        if (!ownedActiveSlot_ || !ownedActiveSlot_->program || feedIndex >= ownedActiveSlot_->program->feeds.size())
            return false;
        req.program = ownedActiveSlot_->program;
        req.sharedBank = sharedBank_;
        req.feedIndex = feedIndex;
        req.targetSampleRate = sampleRate_;
        req.sourceSampleRate = sourceSampleRate > 0.0 ? sourceSampleRate : sampleRate_;
        req.leftChannel.assign(ch0.begin(), ch0.end());
        req.rightChannel.assign(ch1.begin(), ch1.end());
        const size_t nP = std::min<size_t>(kNumMacroParams, req.program->params.size());
        req.paramValues.resize(nP);
        for (size_t i = 0; i < nP; ++i)
            req.paramValues[i] = mapMacroToPlain(req.program->params[i], macroParams_[i].load(std::memory_order_relaxed));
    }

    if (syncForTests) {
        uint32_t traps = 0;
        std::string msg;
        return core::datit::DatitFeedWorker::runFeedSynchronously(req, traps, msg);
    }
    core::datit::DatitFeedWorker::instance().enqueue(std::move(req));
    return true;
}

bool DatitVmNode::triggerFeedFile(uint32_t feedIndex, const std::string& wavPath, bool syncForTests)
{
    const auto decoded = core::dsp::WavLoader::loadFromFile(wavPath);
    if (!decoded.valid)
        return false;
    return triggerFeedSamples(feedIndex, decoded.left, decoded.right, static_cast<double>(decoded.sampleRate), syncForTests);
}

void DatitVmNode::setProfilingEnabled(bool enabled) noexcept
{
    profilingEnabled_.store(enabled, std::memory_order_relaxed);
    if (auto* slot = activeSlot_.load(std::memory_order_acquire))
        slot->vm.setProfilingEnabled(enabled);
}

void DatitVmNode::readLineProfile(std::vector<std::pair<uint32_t, double>>& outNsPerSample) const
{
    std::lock_guard<std::mutex> lock(compileMutex_);
    if (ownedActiveSlot_)
        ownedActiveSlot_->vm.readLineProfile(outNsPerSample);
    else
        outNsPerSample.clear();
}

core::datit::VmTelemetrySnapshot DatitVmNode::readTelemetrySnapshot() const noexcept
{
    return core::datit::VmTelemetrySnapshot{
        lastTrapFlags_.load(std::memory_order_relaxed),
        lastInstructions_.load(std::memory_order_relaxed),
        lastSamples_.load(std::memory_order_relaxed),
        lastOffendingLoopLine_.load(std::memory_order_relaxed),
        reportedLatencySamples_.load(std::memory_order_relaxed),
    };
}

std::string DatitVmNode::lastDiagnosticsFormatted() const
{
    std::lock_guard<std::mutex> lock(compileMutex_);
    return lastDiagnostics_;
}

void DatitVmNode::processSubBlock(
    const core::ProcessContext& ctx,
    std::span<const core::PortView> inputs,
    std::span<core::PortView> outputs) noexcept
{
    const size_t n = std::min<size_t>(ctx.numSamples, core::kSubBlockSize);
    if (n == 0)
        return;

    for (size_t ch = 0; ch < kMaxDynamicChannels; ++ch) {
        if (ch < inputs.size() && inputs[ch].audioOrCv.size() >= n)
            std::copy_n(inputs[ch].audioOrCv.data(), n, scratchIn_[ch].begin());
        else
            std::fill_n(scratchIn_[ch].begin(), n, 0.0f);
    }

    struct EpochGuard {
        std::atomic<uint64_t>& ep;
        explicit EpochGuard(std::atomic<uint64_t>& e) noexcept : ep(e) { ep.fetch_add(1, std::memory_order_seq_cst); }
        ~EpochGuard() noexcept { ep.fetch_add(1, std::memory_order_seq_cst); }
    } guard(audioEpoch_);

    VmSlot* slot = activeSlot_.load(std::memory_order_acquire);
    if (slot == nullptr || slot->program == nullptr) {
        for (size_t ch = 0; ch < outputs.size() && ch < kMaxDynamicChannels; ++ch) {
            if (outputs[ch].audioOrCv.size() >= n)
                std::copy_n(scratchIn_[ch].begin(), n, outputs[ch].audioOrCv.data());
        }
        return;
    }

    const uint32_t trig = fadeTriggerCounter_.load(std::memory_order_acquire);
    if (trig != seenFadeTrigger_) {
        seenFadeTrigger_ = trig;
        fadeSamplesLeft_ = fadeTotalSamples_;
    }

    if (clearTrapsRequested_.exchange(false, std::memory_order_acq_rel)) {
        slot->vm.clearTraps();
    }

    const uint64_t rg = resetGen_.load(std::memory_order_acquire);
    if (rg != seenResetGen_) {
        seenResetGen_ = rg;
        slot->vm.reset();
        for (auto& ring : dryPdcRing_)
            std::fill(ring.begin(), ring.end(), 0.0f);
        dryPdcWritePos_ = 0;
        fadeSamplesLeft_ = 0;
    }

    const size_t nParams = std::min<size_t>(kNumMacroParams, slot->program->params.size());
    for (size_t i = 0; i < nParams; ++i) {
        const float norm = macroParams_[i].load(std::memory_order_relaxed);
        if (norm != slot->appliedParams[i]) {
            slot->appliedParams[i] = norm;
            const double plain = mapMacroToPlain(slot->program->params[i], norm);
            slot->vm.setParam(static_cast<uint32_t>(i), static_cast<float>(plain));
        }
    }

    const size_t usedInputs = std::clamp<size_t>(slot->program->numInputPorts, 1, kMaxDynamicChannels);
    const size_t usedOutputs = std::clamp<size_t>(slot->program->numOutputPorts, 1, kMaxDynamicChannels);

    std::array<std::span<const float>, kMaxDynamicChannels> inSpans{};
    std::array<std::span<float>, kMaxDynamicChannels> outSpans{};
    for (size_t ch = 0; ch < usedInputs; ++ch)
        inSpans[ch] = std::span<const float>(scratchIn_[ch].data(), n);
    for (size_t ch = 0; ch < usedOutputs; ++ch) {
        outSpans[ch] = std::span<float>(scratchOut_[ch].data(), n);
        std::fill_n(scratchOut_[ch].begin(), n, 0.0f);
    }

    slot->vm.executeSubBlock(
        std::span<const std::span<const float>>(inSpans.data(), usedInputs),
        std::span<std::span<float>>(outSpans.data(), usedOutputs),
        n);

    if (usedOutputs == 1 && !slot->program->usesDynamicIo && outputs.size() == 2) {
        std::copy_n(scratchOut_[0].begin(), n, scratchOut_[1].begin());
    }

    const float mix = macroParams_[kParamMix].load(std::memory_order_relaxed);
    const size_t writeCount = std::min(outputs.size(), kMaxDynamicChannels);
    const uint32_t latSamples = slot->vm.getLatencySamples();
    const size_t clampedLat = std::min<size_t>(latSamples, kMaxDryPdc - 1);

    for (size_t i = 0; i < n; ++i) {
        float wetFade = 1.0f;
        if (fadeSamplesLeft_ > 0) {
            wetFade = 1.0f - (static_cast<float>(fadeSamplesLeft_) / static_cast<float>(std::max(1, fadeTotalSamples_)));
            --fadeSamplesLeft_;
        }
        const float w = mix * wetFade;
        const float d = 1.0f - w;
        const size_t readPos = (dryPdcWritePos_ + kMaxDryPdc - clampedLat) % kMaxDryPdc;
        for (size_t ch = 0; ch < writeCount; ++ch) {
            if (outputs[ch].audioOrCv.size() >= n) {
                const float dryIn = (ch < usedInputs) ? scratchIn_[ch][i] : 0.0f;
                float drySig = dryIn;
                if (latSamples > 0 && dryPdcRing_[ch].size() == kMaxDryPdc) {
                    dryPdcRing_[ch][dryPdcWritePos_] = dryIn;
                    drySig = (clampedLat == 0) ? dryIn : dryPdcRing_[ch][readPos];
                } else if (latSamples > 0) {
                    drySig = 0.0f;
                }
                const float wetSig = (ch < usedOutputs || (usedOutputs == 1 && ch == 1 && !slot->program->usesDynamicIo))
                    ? scratchOut_[ch][i] : 0.0f;
                outputs[ch].audioOrCv[i] = drySig * d + wetSig * w;
            }
        }
        dryPdcWritePos_ = (dryPdcWritePos_ + 1u) % kMaxDryPdc;
    }

    const auto tel = slot->vm.telemetry();
    lastTrapFlags_.store(tel.trapFlags, std::memory_order_relaxed);
    lastOffendingLoopLine_.store(tel.offendingLoopLine, std::memory_order_relaxed);
    lastInstructions_.store(tel.totalInstructionsExecuted, std::memory_order_relaxed);
    lastSamples_.store(tel.totalSamplesProcessed, std::memory_order_relaxed);
}

void register_datit_vm(NodeRegistry& registry)
{
    registry.registerType<DatitVmNode>("Datit Custom DSP", "Datit");
}

void registerDatitNodes(NodeRegistry& registry)
{
    register_datit_vm(registry);
}

} // namespace plugit::nodes
