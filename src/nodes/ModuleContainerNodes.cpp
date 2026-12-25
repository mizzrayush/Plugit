#include "plugit/nodes/ContainerNodes6B.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/SelectiveNodes.h"
#include "plugit/core/dsp/DspMath.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace plugit::nodes {

using namespace plugit::core;

namespace {

inline int oversampleChoiceToFactor(int choice) noexcept
{
    if (choice >= 3) return 8;
    if (choice == 2) return 4;
    if (choice == 1) return 2;
    return 1;
}

inline void redirectContainerAudioBuffers(
    ProcessContext& c,
    const float* inL,
    const float* inR,
    float* outL,
    float* outR) noexcept
{
    c.hostAudioInLeft = inL;
    c.hostAudioInRight = inR;
    c.hostAudioOutLeft = outL;
    c.hostAudioOutRight = outR;
    std::fill_n(c.hostAudioIn, core::kMaxMainAudioChannels, nullptr);
    std::fill_n(c.hostAudioOut, core::kMaxMainAudioChannels, nullptr);
    c.hostAudioIn[0] = inL;
    c.hostAudioIn[1] = inR;
    c.hostAudioOut[0] = outL;
    c.hostAudioOut[1] = outR;
    c.hostNumAudioInChannels = 2;
    c.hostNumAudioOutChannels = 2;
}

} // namespace

// ============================================================================
// 1. mod.module
// ============================================================================
std::span<const PortDescriptor> ModuleContainerNode::getPorts() const noexcept
{
    if (!dynamicPorts_.empty())
        return dynamicPorts_;
    static constexpr PortDescriptor kPorts[] = {
        {"midiIn", SignalType::Midi, false},
        {"audioInL", SignalType::Audio, false},
        {"audioInR", SignalType::Audio, false},
        {"cvIn1", SignalType::CV, false},
        {"cvIn2", SignalType::CV, false},
        {"outL", SignalType::Audio, true},
        {"outR", SignalType::Audio, true},
    };
    return kPorts;
}

std::span<const ParameterDescriptor> ModuleContainerNode::getParameters() const noexcept
{
    static constexpr ParameterDescriptor kParams[] = {
        {"gain", "Output Gain", 0.0f, 2.0f, 1.0f, 1.0f, ""},
        {"dryWet", "Dry/Wet", 0.0f, 1.0f, 1.0f, 1.0f, ""},
        {"enable", "Enable", 0.0f, 1.0f, 1.0f, 1.0f, "", "Off|On", 1.0f},
        {"oversample", "Oversample", 0.0f, 3.0f, 0.0f, 1.0f, "", "1x|2x|4x|8x", 1.0f},
        {"showPanel", "Show Panel", 0.0f, 1.0f, 0.0f, 1.0f, "", "Hide|Show", 1.0f},
    };
    return kParams;
}

void ModuleContainerNode::setDynamicPorts(std::vector<PortDescriptor> ports, std::vector<std::string> names)
{
    dynamicPortNames_ = std::move(names);
    dynamicPorts_ = std::move(ports);
    for (size_t i = 0; i < dynamicPorts_.size() && i < dynamicPortNames_.size(); ++i)
        dynamicPorts_[i].name = dynamicPortNames_[i].c_str();
    hasDynamicPorts_.store(!dynamicPorts_.empty(), std::memory_order_release);
    updateLatencyCache();
}

void ModuleContainerNode::clearDynamicPorts()
{
    dynamicPorts_.clear();
    dynamicPortNames_.clear();
    hasDynamicPorts_.store(false, std::memory_order_release);
    updateLatencyCache();
}

void ModuleContainerNode::prepare(double sr, size_t)
{
    sampleRate_ = std::max(8000.0, sr);
    oversampler_.reset();
    if (localBusBank_)
        localBusBank_->reset();
    updateLatencyCache();
}

void ModuleContainerNode::reset() noexcept
{
    oversampler_.reset();
    smoothEnable_ = enableParam_.load(std::memory_order_relaxed);
    if (localBusBank_)
        localBusBank_->reset();
}

void ModuleContainerNode::setParameter(uint32_t idx, float value) noexcept
{
    if (idx == 0) gainParam_.store(std::clamp(value, 0.0f, 2.0f), std::memory_order_relaxed);
    else if (idx == 1) dryWetParam_.store(std::clamp(value, 0.0f, 1.0f), std::memory_order_relaxed);
    else if (idx == 2) enableParam_.store(value >= 0.5f ? 1.0f : 0.0f, std::memory_order_relaxed);
    else if (idx == 3) {
        oversampleParam_.store(static_cast<int>(std::clamp(std::round(value), 0.0f, 3.0f)), std::memory_order_relaxed);
        updateLatencyCache();
    }
    else if (idx == 4) showPanelParam_.store(value >= 0.5f ? 1 : 0, std::memory_order_relaxed);
}

void ModuleContainerNode::updateLatencyCache() noexcept
{
    uint32_t lat = innerBaseLatency_.load(std::memory_order_relaxed);
    if (!hasDynamicPorts_.load(std::memory_order_acquire)) {
        const int osFactor = oversampleChoiceToFactor(oversampleParam_.load(std::memory_order_relaxed));
        if (osFactor > 1) {
            const uint32_t f = static_cast<uint32_t>(osFactor);
            lat = ((lat + f - 1u) / f) + static_cast<uint32_t>(dsp::StereoOversampler::latencySamples(osFactor));
        }
    }
    cachedLatencySamples_.store(lat, std::memory_order_relaxed);
}

std::unique_ptr<RetiredResource> ModuleContainerNode::swapSnapshot(std::unique_ptr<MacroSnapshot6B> next)
{
    const uint32_t baseLat = (next && next->tape) ? next->tape->totalLatencySamples : 0u;
    innerBaseLatency_.store(baseLat, std::memory_order_release);
    activeSnapshot_.store(next.get(), std::memory_order_seq_cst);
    auto old = std::move(ownedSnapshot_);
    ownedSnapshot_ = std::move(next);
    updateLatencyCache();
    return old;
}

void ModuleContainerNode::processSubBlock(
    const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept
{
    const size_t n = std::min(ctx.numSamples, kSubBlockSize);
    auto* snap = activeSnapshot_.load(std::memory_order_acquire);
    if (localBusBank_)
        localBusBank_->beginSubBlock();

    const float targetEnable = enableParam_.load(std::memory_order_relaxed);
    const float smoothCoeff = std::exp(-1.0f / std::max(1.0f, static_cast<float>(sampleRate_) * 0.005f));

    if (!dynamicPorts_.empty()) {
        for (auto& ov : outputs) {
            if (ov.type == SignalType::Audio || ov.type == SignalType::CV) {
                if (ov.audioOrCv.size() >= n) std::fill_n(ov.audioOrCv.data(), n, 0.0f);
            } else if (ov.type == SignalType::Midi && ov.midiCount != nullptr) {
                *ov.midiCount = 0;
            } else if (isDataLikeSignal(ov.type) && ov.dataCount != nullptr) {
                *ov.dataCount = 0;
            }
        }
        if (snap && snap->tape) {
            wetL_.fill(0.0f);
            wetR_.fill(0.0f);
            const SubgraphIoBridge bridge{inputs, outputs};
            ProcessContext mCtx = ctx;
            mCtx.hostAudioOutLeft = wetL_.data();
            mCtx.hostAudioOutRight = wetR_.data();
            mCtx.subgraphBridge = &bridge;
            mCtx.localBusBank = localBusBank_.get();
            snap->tape->executeSubBlock(mCtx);
        }
        const float gain = gainParam_.load(std::memory_order_relaxed);
        const float mix = dryWetParam_.load(std::memory_order_relaxed);
        for (size_t s = 0; s < n; ++s) {
            smoothEnable_ = targetEnable + smoothCoeff * (smoothEnable_ - targetEnable);
            const float wMix = mix * smoothEnable_;
            size_t audioOutOrd = 0;
            for (auto& ov : outputs) {
                if (ov.type == SignalType::Audio && ov.audioOrCv.size() >= n) {
                    const float* drySrc = nullptr;
                    size_t seenIn = 0;
                    for (const auto& iv : inputs) {
                        if (iv.type == SignalType::Audio && iv.audioOrCv.size() >= n) {
                            if (seenIn == audioOutOrd) { drySrc = iv.audioOrCv.data(); break; }
                            ++seenIn;
                        }
                    }
                    const float dryS = drySrc ? drySrc[s] : 0.0f;
                    ov.audioOrCv[s] = dryS * (1.0f - wMix) + (ov.audioOrCv[s] * gain) * wMix;
                    ++audioOutOrd;
                }
            }
        }
        return;
    }

    const float* inL = inputs[1].audioOrCv.data();
    const float* inR = inputs[2].audioOrCv.data();

    if (snap == nullptr || snap->tape == nullptr) {
        std::memcpy(outputs[0].audioOrCv.data(), inL, n * sizeof(float));
        std::memcpy(outputs[1].audioOrCv.data(), inR, n * sizeof(float));
        return;
    }

    wetL_.fill(0.0f);
    wetR_.fill(0.0f);
    std::memcpy(parentCvScratch_.data(), inputs[3].audioOrCv.data(), n * sizeof(float));
    std::memcpy(parentCvScratch_.data() + kSubBlockSize, inputs[4].audioOrCv.data(), n * sizeof(float));

    const size_t mCount = (inputs[0].midiCount != nullptr) ? *inputs[0].midiCount : 0;
    const SubgraphIoBridge bridge{inputs, outputs};
    ProcessContext mCtx = ctx;
    redirectContainerAudioBuffers(mCtx, inL, inR, wetL_.data(), wetR_.data());
    mCtx.hostMidiIn = std::span<const MidiEvent>(inputs[0].midiEvents.data(), mCount);
    mCtx.parentCvInputs = parentCvScratch_;
    mCtx.subgraphBridge = &bridge;
    mCtx.localBusBank = localBusBank_.get();

    const int osFactor = std::max(1, snap->bakedOsFactor);
    if (osFactor == 1) {
        snap->tape->executeSubBlock(mCtx);
    } else {
        oversampler_.processStereo(osFactor, n, inL, inR, wetL_.data(), wetR_.data(),
                                   [&](size_t totalOs, float* bL, float* bR) noexcept {
            for (size_t off = 0; off < totalOs; off += kSubBlockSize) {
                const size_t chunk = std::min(kSubBlockSize, totalOs - off);
                std::array<float, kSubBlockSize> subOutL{};
                std::array<float, kSubBlockSize> subOutR{};
                ProcessContext oCtx = mCtx;
                oCtx.sampleRate = ctx.sampleRate * static_cast<double>(osFactor);
                oCtx.numSamples = chunk;
                redirectContainerAudioBuffers(oCtx, bL + off, bR + off, subOutL.data(), subOutR.data());
                snap->tape->executeSubBlock(oCtx);
                std::memcpy(bL + off, subOutL.data(), chunk * sizeof(float));
                std::memcpy(bR + off, subOutR.data(), chunk * sizeof(float));
            }
        });
    }

    const float gain = gainParam_.load(std::memory_order_relaxed);
    const float mix = dryWetParam_.load(std::memory_order_relaxed);
    for (size_t s = 0; s < n; ++s) {
        smoothEnable_ = targetEnable + smoothCoeff * (smoothEnable_ - targetEnable);
        const float wMix = mix * smoothEnable_;
        outputs[0].audioOrCv[s] = inL[s] * (1.0f - wMix) + (wetL_[s] * gain) * wMix;
        outputs[1].audioOrCv[s] = inR[s] * (1.0f - wMix) + (wetR_[s] * gain) * wMix;
    }
}

// ============================================================================
// 2. mod.subgraph
// ============================================================================
std::span<const PortDescriptor> SubgraphContainerNode::getPorts() const noexcept
{
    if (!dynamicPorts_.empty())
        return dynamicPorts_;
    static constexpr PortDescriptor kPorts[] = {
        {"midiIn", SignalType::Midi, false},
        {"audioInL", SignalType::Audio, false},
        {"audioInR", SignalType::Audio, false},
        {"cvIn1", SignalType::CV, false},
        {"cvIn2", SignalType::CV, false},
        {"outL", SignalType::Audio, true},
        {"outR", SignalType::Audio, true},
    };
    return kPorts;
}

void SubgraphContainerNode::setDynamicPorts(std::vector<PortDescriptor> ports, std::vector<std::string> names)
{
    dynamicPortNames_ = std::move(names);
    dynamicPorts_ = std::move(ports);
    for (size_t i = 0; i < dynamicPorts_.size() && i < dynamicPortNames_.size(); ++i)
        dynamicPorts_[i].name = dynamicPortNames_[i].c_str();
}

void SubgraphContainerNode::clearDynamicPorts()
{
    dynamicPorts_.clear();
    dynamicPortNames_.clear();
}

std::span<const ParameterDescriptor> SubgraphContainerNode::getParameters() const noexcept
{
    static constexpr ParameterDescriptor kParams[] = {
        {"gain", "Output Gain", 0.0f, 2.0f, 1.0f, 1.0f, ""},
        {"enable", "Enable", 0.0f, 1.0f, 1.0f, 1.0f, "", "Off|On", 1.0f},
    };
    return kParams;
}

void SubgraphContainerNode::prepare(double sr, size_t)
{
    sampleRate_ = std::max(8000.0, sr);
    if (localBusBank_) localBusBank_->reset();
    updateLatencyCache();
}

void SubgraphContainerNode::reset() noexcept
{
    smoothEnable_ = enableParam_.load(std::memory_order_relaxed);
    if (localBusBank_) localBusBank_->reset();
}

void SubgraphContainerNode::setParameter(uint32_t idx, float value) noexcept
{
    if (idx == 0) gainParam_.store(std::clamp(value, 0.0f, 2.0f), std::memory_order_relaxed);
    else if (idx == 1) enableParam_.store(value >= 0.5f ? 1.0f : 0.0f, std::memory_order_relaxed);
}

void SubgraphContainerNode::updateLatencyCache() noexcept
{
    const uint32_t lat = (ownedSnapshot_ && ownedSnapshot_->tape) ? ownedSnapshot_->tape->totalLatencySamples : 0u;
    cachedLatencySamples_.store(lat, std::memory_order_relaxed);
}

std::unique_ptr<RetiredResource> SubgraphContainerNode::swapSnapshot(std::unique_ptr<MacroSnapshot6B> next)
{
    activeSnapshot_.store(next.get(), std::memory_order_seq_cst);
    auto old = std::move(ownedSnapshot_);
    ownedSnapshot_ = std::move(next);
    updateLatencyCache();
    return old;
}

void SubgraphContainerNode::processSubBlock(
    const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept
{
    const size_t n = std::min(ctx.numSamples, kSubBlockSize);
    auto* snap = activeSnapshot_.load(std::memory_order_acquire);
    const float g = gainParam_.load(std::memory_order_relaxed);
    const float tgt = enableParam_.load(std::memory_order_relaxed);
    const float coeff = std::exp(-1.0f / std::max(1.0f, static_cast<float>(sampleRate_) * 0.005f));

    if (!dynamicPorts_.empty()) {
        for (auto& ov : outputs) {
            if (ov.type == SignalType::Audio || ov.type == SignalType::CV) {
                if (ov.audioOrCv.size() >= n) std::fill_n(ov.audioOrCv.data(), n, 0.0f);
            } else if (ov.type == SignalType::Midi && ov.midiCount != nullptr) {
                *ov.midiCount = 0;
            } else if (isDataLikeSignal(ov.type) && ov.dataCount != nullptr) {
                *ov.dataCount = 0;
            }
        }
        if (localBusBank_) localBusBank_->beginSubBlock();
        if (snap && snap->tape) {
            outL_.fill(0.0f);
            outR_.fill(0.0f);
            const SubgraphIoBridge bridge{inputs, outputs};
            ProcessContext mCtx = ctx;
            mCtx.hostAudioOutLeft = outL_.data();
            mCtx.hostAudioOutRight = outR_.data();
            mCtx.subgraphBridge = &bridge;
            mCtx.localBusBank = localBusBank_.get();
            snap->tape->executeSubBlock(mCtx);
        }
        for (size_t s = 0; s < n; ++s) {
            smoothEnable_ = tgt + coeff * (smoothEnable_ - tgt);
            for (auto& ov : outputs) {
                if (ov.type == SignalType::Audio && ov.audioOrCv.size() >= n)
                    ov.audioOrCv[s] *= g * smoothEnable_;
            }
        }
        return;
    }

    const float* inL = inputs[1].audioOrCv.data();
    const float* inR = inputs[2].audioOrCv.data();
    if (!snap || !snap->tape) {
        std::memcpy(outputs[0].audioOrCv.data(), inL, n * sizeof(float));
        std::memcpy(outputs[1].audioOrCv.data(), inR, n * sizeof(float));
        return;
    }

    if (localBusBank_) localBusBank_->beginSubBlock();
    outL_.fill(0.0f);
    outR_.fill(0.0f);
    std::memcpy(parentCvScratch_.data(), inputs[3].audioOrCv.data(), n * sizeof(float));
    std::memcpy(parentCvScratch_.data() + kSubBlockSize, inputs[4].audioOrCv.data(), n * sizeof(float));
    const size_t mCount = (inputs[0].midiCount != nullptr) ? *inputs[0].midiCount : 0;
    const SubgraphIoBridge bridge{inputs, outputs};
    ProcessContext mCtx = ctx;
    redirectContainerAudioBuffers(mCtx, inL, inR, outL_.data(), outR_.data());
    mCtx.hostMidiIn = std::span<const MidiEvent>(inputs[0].midiEvents.data(), mCount);
    mCtx.parentCvInputs = parentCvScratch_;
    mCtx.subgraphBridge = &bridge;
    mCtx.localBusBank = localBusBank_.get();
    snap->tape->executeSubBlock(mCtx);

    for (size_t s = 0; s < n; ++s) {
        smoothEnable_ = tgt + coeff * (smoothEnable_ - tgt);
        outputs[0].audioOrCv[s] = inL[s] * (1.0f - smoothEnable_) + (outL_[s] * g) * smoothEnable_;
        outputs[1].audioOrCv[s] = inR[s] * (1.0f - smoothEnable_) + (outR_[s] * g) * smoothEnable_;
    }
}

// ============================================================================
// 3. mod.poly_module
// ============================================================================
std::span<const PortDescriptor> PolyModuleNode::getPorts() const noexcept
{
    static constexpr PortDescriptor kPorts[] = {
        {"midiIn", SignalType::Midi, false},
        {"audioInL", SignalType::Audio, false},
        {"audioInR", SignalType::Audio, false},
        {"cvIn1", SignalType::CV, false},
        {"cvIn2", SignalType::CV, false},
        {"outL", SignalType::Audio, true},
        {"outR", SignalType::Audio, true},
    };
    return kPorts;
}

std::span<const ParameterDescriptor> PolyModuleNode::getParameters() const noexcept
{
    static constexpr ParameterDescriptor kParams[] = {
        {"voices", "Voices", 1.0f, static_cast<float>(kMaxPolyVoices), 16.0f, 1.0f, "", "", 1.0f},
        {"stealMode", "Steal Mode", 0.0f, 2.0f, 0.0f, 1.0f, "", "Oldest|Quietest|Newest", 1.0f},
        {"monoPriority", "Mono Priority", 0.0f, 4.0f, 0.0f, 1.0f, "", "Last|Lowest|Highest|Stack|Legato", 1.0f},
        {"gain", "Poly Gain", 0.0f, 2.0f, 0.75f, 1.0f, ""},
        {"oversample", "Oversample", 0.0f, 3.0f, 0.0f, 1.0f, "", "1x|2x|4x|8x", 1.0f},
        {"spread", "Voice Spread", 0.0f, 1.0f, 0.0f, 1.0f, ""},
        {"panic", "MIDI Panic", 0.0f, 1.0f, 0.0f, 1.0f, "", "Ready|Panic", 1.0f},
        {"showPanel", "Show Panel", 0.0f, 1.0f, 0.0f, 1.0f, "", "Hide|Show", 1.0f},
        {"mpeMode", "MPE Mode", 0.0f, 2.0f, 0.0f, 1.0f, "", "Off|Lower Zone|Upper Zone", 1.0f},
        {"mpeBendRange", "MPE Bend Range", 1.0f, 96.0f, 48.0f, 1.0f, "st", "", 1.0f},
    };
    return kParams;
}

void PolyModuleNode::prepare(double, size_t)
{
    allocator_.reset();
    oversampler_.reset();
    if (localBusBank_) localBusBank_->reset();
    for (auto& vb : voiceBusBanks_)
        if (vb) vb->reset();
    updateLatencyCache();
}

void PolyModuleNode::reset() noexcept
{
    allocator_.reset();
    oversampler_.reset();
    if (localBusBank_) localBusBank_->reset();
    for (auto& vb : voiceBusBanks_)
        if (vb) vb->reset();
}

void PolyModuleNode::setParameter(uint32_t idx, float value) noexcept
{
    switch (idx) {
    case 0: voiceCountParam_.store(static_cast<int>(std::clamp(std::round(value), 1.0f, static_cast<float>(kMaxPolyVoices))), std::memory_order_relaxed); break;
    case 1: stealModeParam_.store(static_cast<int>(std::clamp(std::round(value), 0.0f, 2.0f)), std::memory_order_relaxed); break;
    case 2: monoPriorityParam_.store(static_cast<int>(std::clamp(std::round(value), 0.0f, 4.0f)), std::memory_order_relaxed); break;
    case 3: gainParam_.store(std::clamp(value, 0.0f, 2.0f), std::memory_order_relaxed); break;
    case 4:
        oversampleParam_.store(static_cast<int>(std::clamp(std::round(value), 0.0f, 3.0f)), std::memory_order_relaxed);
        updateLatencyCache();
        break;
    case 5: unisonSpreadParam_.store(std::clamp(value, 0.0f, 1.0f), std::memory_order_relaxed); break;
    case 6: if (value >= 0.5f) panicRequested_.store(true, std::memory_order_release); break;
    case 7: showPanelParam_.store(value >= 0.5f ? 1 : 0, std::memory_order_relaxed); break;
    case 8: mpeModeParam_.store(static_cast<int>(std::clamp(std::round(value), 0.0f, 2.0f)), std::memory_order_relaxed); break;
    case 9: mpeBendRangeParam_.store(std::clamp(value, 1.0f, 96.0f), std::memory_order_relaxed); break;
    default: break;
    }
}

void PolyModuleNode::updateLatencyCache() noexcept
{
    uint32_t innerMax = innerBaseLatency_.load(std::memory_order_relaxed);
    const int osFactor = oversampleChoiceToFactor(oversampleParam_.load(std::memory_order_relaxed));
    if (osFactor > 1) {
        const uint32_t f = static_cast<uint32_t>(osFactor);
        innerMax = ((innerMax + f - 1u) / f) + static_cast<uint32_t>(dsp::StereoOversampler::latencySamples(osFactor));
    }
    cachedLatencySamples_.store(innerMax, std::memory_order_relaxed);
}

std::unique_ptr<RetiredResource> PolyModuleNode::swapSnapshot(std::unique_ptr<PolyVoiceSnapshot6B> next)
{
    uint32_t innerMax = 0u;
    if (next) {
        for (size_t v = 0; v < next->voiceCount && v < next->voiceTapes.size(); ++v) {
            if (next->voiceTapes[v])
                innerMax = std::max(innerMax, next->voiceTapes[v]->totalLatencySamples);
        }
    }
    innerBaseLatency_.store(innerMax, std::memory_order_release);
    activeSnapshot_.store(next.get(), std::memory_order_seq_cst);
    auto old = std::move(ownedSnapshot_);
    ownedSnapshot_ = std::move(next);
    updateLatencyCache();
    return old;
}

bool PolyModuleNode::readContainerSummary(PolyVoiceSummary& out) const noexcept
{
    const uint8_t idx = telemReadIdx_.load(std::memory_order_acquire) & 1u;
    out = telemBufs_[idx];
    return true;
}

void PolyModuleNode::processSubBlock(
    const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept
{
    const size_t n = std::min(ctx.numSamples, kSubBlockSize);
    const float* inL = inputs[1].audioOrCv.data();
    const float* inR = inputs[2].audioOrCv.data();
    std::fill_n(outputs[0].audioOrCv.data(), n, 0.0f);
    std::fill_n(outputs[1].audioOrCv.data(), n, 0.0f);

    if (panicRequested_.exchange(false, std::memory_order_acq_rel))
        allocator_.panicAllNotesOff();

    auto* snap = activeSnapshot_.load(std::memory_order_acquire);
    if (!snap)
        return;

    if (localBusBank_)
        localBusBank_->beginSubBlock();

    const size_t vCount = std::min(static_cast<size_t>(voiceCountParam_.load(std::memory_order_relaxed)), snap->voiceCount);
    allocator_.setPolyModTable(ctx.polyModTable);
    allocator_.setNumVoices(vCount);
    allocator_.setStealMode(static_cast<VoiceStealMode>(stealModeParam_.load(std::memory_order_relaxed)));
    allocator_.setMonoPriority(static_cast<MonoNotePriority>(monoPriorityParam_.load(std::memory_order_relaxed)));
    const int mpeMode = mpeModeParam_.load(std::memory_order_relaxed);
    allocator_.setMpeConfig(mpeMode > 0, mpeMode == 2 ? 15u : 0u, mpeBendRangeParam_.load(std::memory_order_relaxed));

    const size_t mCount = (inputs[0].midiCount != nullptr) ? *inputs[0].midiCount : 0;
    allocator_.processSubBlockMidi(std::span<const MidiEvent>(inputs[0].midiEvents.data(), mCount),
                                   perVoiceMidi_, perVoiceCounts_);

    std::memcpy(parentCvScratch_.data(), inputs[3].audioOrCv.data(), n * sizeof(float));
    std::memcpy(parentCvScratch_.data() + kSubBlockSize, inputs[4].audioOrCv.data(), n * sizeof(float));

    const uint8_t writeIdx = (telemReadIdx_.load(std::memory_order_relaxed) ^ 1u) & 1u;
    allocator_.fillSummary(telemBufs_[writeIdx]);

    const float polyGain = gainParam_.load(std::memory_order_relaxed);
    const float spread = unisonSpreadParam_.load(std::memory_order_relaxed);
    const int osFactor = std::max(1, snap->bakedOsFactor);

    auto applyVoicePolyMod = [&](size_t v) noexcept {
        if (ctx.polyModTable == nullptr || snap->polyModBindings.empty())
            return;
        uint64_t& mask = activePolyModMask_[v];
        for (size_t bi = 0; bi < snap->polyModBindings.size() && bi < 64u; ++bi) {
            const auto& pb = snap->polyModBindings[bi];
            NodeProcessor* vp = pb.voiceProcs[v];
            if (vp == nullptr)
                continue;
            const float deltaNorm = ctx.polyModTable->monoModOffset(pb.dawSlot)
                                  + ctx.polyModTable->polyModOffsetForVoice(v, pb.dawSlot);
            const float range = std::max(1.0e-6f, pb.maxValue - pb.minValue);
            const float safeSkew = std::max(0.05f, pb.skew);
            const float prop = std::clamp((pb.basePlain - pb.minValue) / range, 0.0f, 1.0f);
            const float baseNorm = ctx.polyModTable->hasSlotBaseNormalized(pb.dawSlot)
                ? ctx.polyModTable->slotBaseNormalized(pb.dawSlot)
                : std::clamp(std::pow(prop, safeSkew), 0.0f, 1.0f);
            const uint64_t bit = uint64_t{1} << bi;
            if (std::abs(deltaNorm) > 1.0e-6f) {
                const float effNorm = std::clamp(baseNorm + deltaNorm, 0.0f, 1.0f);
                const float effPlain = pb.minValue + range * std::pow(effNorm, 1.0f / safeSkew);
                vp->setParameter(pb.paramIndex, effPlain);
                mask |= bit;
            } else if ((mask & bit) != 0u) {
                const float liveBasePlain = pb.minValue + range * std::pow(baseNorm, 1.0f / safeSkew);
                vp->setParameter(pb.paramIndex, liveBasePlain);
                mask &= ~bit;
            }
        }
    };

    auto renderVoicesSlice = [&](size_t sliceSamples, const float* sliceInL, const float* sliceInR,
                                 float* sliceOutL, float* sliceOutR, double sliceSr, bool sendMidi) noexcept {
        std::fill_n(sliceOutL, sliceSamples, 0.0f);
        std::fill_n(sliceOutR, sliceSamples, 0.0f);
        for (size_t v = 0; v < vCount; ++v) {
            const auto& vs = allocator_.voice(v);
            if (!vs.allocated && (!sendMidi || perVoiceCounts_[v] == 0))
                continue;
            auto* vTape = snap->voiceTapes[v].get();
            if (!vTape)
                continue;

            applyVoicePolyMod(v);
            if (voiceBusBanks_[v])
                voiceBusBanks_[v]->beginSubBlock();

            voiceOutL_.fill(0.0f);
            voiceOutR_.fill(0.0f);

            const auto expr = ctx.polyModTable ? ctx.polyModTable->readVoiceExpressions(v) : VoiceNoteExpressions{};
            ProcessContext vCtx = ctx;
            vCtx.sampleRate = sliceSr;
            vCtx.numSamples = sliceSamples;
            redirectContainerAudioBuffers(vCtx, sliceInL, sliceInR, voiceOutL_.data(), voiceOutR_.data());
            vCtx.hostMidiIn = sendMidi
                ? std::span<const MidiEvent>(perVoiceMidi_[v].data(), perVoiceCounts_[v])
                : std::span<const MidiEvent>{};
            vCtx.voiceIndex = static_cast<uint32_t>(v);
            vCtx.voiceNoteId = vs.noteId;
            vCtx.parallelCopyCount = static_cast<uint32_t>(vCount);
            vCtx.voiceStackSpread = spread;
            vCtx.voicePitchCv = (vs.note >= 0) ? (static_cast<float>(vs.note - 60) / 12.0f) : 0.0f;
            vCtx.voiceVelocity = vs.velocity;
            vCtx.voiceGate = vs.gate ? 1.0f : 0.0f;
            vCtx.voiceAftertouch = std::max(vs.aftertouch, expr.pressure);
            vCtx.voiceSlide = vs.slide;
            vCtx.voicePitchBendCv = (allocator_.voicePitchBendSemitones(v) + expr.tuningSemis) / 12.0f;
            vCtx.voiceModWheel = allocator_.modWheel();
            vCtx.voiceTriggerDip = sendMidi ? allocator_.consumeRetrigger(v) : 0.0f;
            vCtx.voiceExprTuningSemis = expr.tuningSemis;
            vCtx.voiceExprVolume = expr.volumeGain;
            vCtx.voiceExprPan = expr.pan;
            vCtx.voiceExprBrightness = expr.brightness;
            vCtx.voiceExprPressure = expr.pressure;
            vCtx.voiceExprVibrato = expr.vibrato;
            vCtx.parentCvInputs = parentCvScratch_;
            vCtx.localBusBank = voiceBusBanks_[v] ? voiceBusBanks_[v].get() : localBusBank_.get();
            vCtx.polySummary = &telemBufs_[writeIdx];

            vTape->executeSubBlock(vCtx);

            const float normPan = (vCount > 1)
                ? (static_cast<float>(v) / static_cast<float>(vCount - 1) * 2.0f - 1.0f) * spread * 0.6f
                : 0.0f;
            const float panL = std::clamp(1.0f - std::max(0.0f, normPan), 0.25f, 1.0f);
            const float panR = std::clamp(1.0f + std::min(0.0f, normPan), 0.25f, 1.0f);

            float peak = 0.0f;
            for (size_t s = 0; s < sliceSamples; ++s) {
                const float l = voiceOutL_[s] * polyGain * panL;
                const float r = voiceOutR_[s] * polyGain * panR;
                peak = std::max(peak, std::max(std::abs(l), std::abs(r)));
                sliceOutL[s] += l;
                sliceOutR[s] += r;
            }
            allocator_.reportVoiceEnergy(v, peak);
        }
    };

    if (osFactor == 1) {
        renderVoicesSlice(n, inL, inR, outputs[0].audioOrCv.data(), outputs[1].audioOrCv.data(), ctx.sampleRate, true);
    } else {
        oversampler_.processStereo(osFactor, n, inL, inR, outputs[0].audioOrCv.data(), outputs[1].audioOrCv.data(),
                                   [&](size_t totalOs, float* bL, float* bR) noexcept {
            for (size_t off = 0; off < totalOs; off += kSubBlockSize) {
                const size_t chunk = std::min(kSubBlockSize, totalOs - off);
                std::array<float, kSubBlockSize> subOutL{};
                std::array<float, kSubBlockSize> subOutR{};
                renderVoicesSlice(chunk, bL + off, bR + off, subOutL.data(), subOutR.data(),
                                  ctx.sampleRate * static_cast<double>(osFactor), off == 0);
                std::memcpy(bL + off, subOutL.data(), chunk * sizeof(float));
                std::memcpy(bR + off, subOutR.data(), chunk * sizeof(float));
            }
        });
    }

    allocator_.fillSummary(telemBufs_[writeIdx]);
    telemReadIdx_.store(writeIdx, std::memory_order_release);
    lastActiveVoices_.store(allocator_.activeVoiceCount(), std::memory_order_relaxed);
}

// ============================================================================
// 4. mod.parallel_module
// ============================================================================
std::span<const PortDescriptor> ParallelModuleNode::getPorts() const noexcept
{
    static constexpr PortDescriptor kPorts[] = {
        {"midiIn", SignalType::Midi, false},
        {"audioInL", SignalType::Audio, false},
        {"audioInR", SignalType::Audio, false},
        {"cvIn1", SignalType::CV, false},
        {"cvIn2", SignalType::CV, false},
        {"outL", SignalType::Audio, true},
        {"outR", SignalType::Audio, true},
    };
    return kPorts;
}

std::span<const ParameterDescriptor> ParallelModuleNode::getParameters() const noexcept
{
    static constexpr ParameterDescriptor kParams[] = {
        {"copies", "Copies", 1.0f, static_cast<float>(kMaxPolyVoices), 4.0f, 1.0f, "", "", 1.0f},
        {"spread", "Spread", 0.0f, 1.0f, 0.25f, 1.0f, ""},
        {"panSpread", "Pan Spread", 0.0f, 1.0f, 0.6f, 1.0f, ""},
        {"gain", "Output Gain", 0.0f, 2.0f, 1.0f, 1.0f, ""},
        {"dryWet", "Dry/Wet", 0.0f, 1.0f, 1.0f, 1.0f, ""},
        {"enable", "Enable", 0.0f, 1.0f, 1.0f, 1.0f, "", "Off|On", 1.0f},
        {"oversample", "Oversample", 0.0f, 3.0f, 0.0f, 1.0f, "", "1x|2x|4x|8x", 1.0f},
        {"showPanel", "Show Panel", 0.0f, 1.0f, 0.0f, 1.0f, "", "Hide|Show", 1.0f},
    };
    return kParams;
}

void ParallelModuleNode::prepare(double sr, size_t)
{
    sampleRate_ = std::max(8000.0, sr);
    oversampler_.reset();
    if (localBusBank_) localBusBank_->reset();
    for (auto& cb : copyBusBanks_)
        if (cb) cb->reset();
    updateLatencyCache();
}

void ParallelModuleNode::reset() noexcept
{
    oversampler_.reset();
    smoothEnable_ = enableParam_.load(std::memory_order_relaxed);
    if (localBusBank_) localBusBank_->reset();
    for (auto& cb : copyBusBanks_)
        if (cb) cb->reset();
}

void ParallelModuleNode::setParameter(uint32_t idx, float value) noexcept
{
    switch (idx) {
    case 0: copyCountParam_.store(static_cast<int>(std::clamp(std::round(value), 1.0f, static_cast<float>(kMaxPolyVoices))), std::memory_order_relaxed); break;
    case 1: spreadParam_.store(std::clamp(value, 0.0f, 1.0f), std::memory_order_relaxed); break;
    case 2: panSpreadParam_.store(std::clamp(value, 0.0f, 1.0f), std::memory_order_relaxed); break;
    case 3: gainParam_.store(std::clamp(value, 0.0f, 2.0f), std::memory_order_relaxed); break;
    case 4: dryWetParam_.store(std::clamp(value, 0.0f, 1.0f), std::memory_order_relaxed); break;
    case 5: enableParam_.store(value >= 0.5f ? 1.0f : 0.0f, std::memory_order_relaxed); break;
    case 6:
        oversampleParam_.store(static_cast<int>(std::clamp(std::round(value), 0.0f, 3.0f)), std::memory_order_relaxed);
        updateLatencyCache();
        break;
    case 7: showPanelParam_.store(value >= 0.5f ? 1 : 0, std::memory_order_relaxed); break;
    default: break;
    }
}

void ParallelModuleNode::updateLatencyCache() noexcept
{
    uint32_t innerMax = innerBaseLatency_.load(std::memory_order_relaxed);
    const int osFactor = oversampleChoiceToFactor(oversampleParam_.load(std::memory_order_relaxed));
    if (osFactor > 1) {
        const uint32_t f = static_cast<uint32_t>(osFactor);
        innerMax = ((innerMax + f - 1u) / f) + static_cast<uint32_t>(dsp::StereoOversampler::latencySamples(osFactor));
    }
    cachedLatencySamples_.store(innerMax, std::memory_order_relaxed);
}

std::unique_ptr<RetiredResource> ParallelModuleNode::swapSnapshot(std::unique_ptr<PolyVoiceSnapshot6B> next)
{
    uint32_t innerMax = 0u;
    if (next) {
        for (size_t c = 0; c < next->voiceCount && c < next->voiceTapes.size(); ++c) {
            if (next->voiceTapes[c])
                innerMax = std::max(innerMax, next->voiceTapes[c]->totalLatencySamples);
        }
    }
    innerBaseLatency_.store(innerMax, std::memory_order_release);
    activeSnapshot_.store(next.get(), std::memory_order_seq_cst);
    auto old = std::move(ownedSnapshot_);
    ownedSnapshot_ = std::move(next);
    updateLatencyCache();
    return old;
}

bool ParallelModuleNode::readContainerSummary(PolyVoiceSummary& out) const noexcept
{
    const uint8_t idx = telemReadIdx_.load(std::memory_order_acquire) & 1u;
    out = telemBufs_[idx];
    return true;
}

void ParallelModuleNode::processSubBlock(
    const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept
{
    const size_t n = std::min(ctx.numSamples, kSubBlockSize);
    const float* inL = inputs[1].audioOrCv.data();
    const float* inR = inputs[2].audioOrCv.data();

    auto* snap = activeSnapshot_.load(std::memory_order_acquire);
    if (!snap) {
        std::memcpy(outputs[0].audioOrCv.data(), inL, n * sizeof(float));
        std::memcpy(outputs[1].audioOrCv.data(), inR, n * sizeof(float));
        return;
    }

    if (localBusBank_)
        localBusBank_->beginSubBlock();

    const size_t copies = std::min(static_cast<size_t>(copyCountParam_.load(std::memory_order_relaxed)), snap->voiceCount);
    const float spread = spreadParam_.load(std::memory_order_relaxed);
    const float panSpread = panSpreadParam_.load(std::memory_order_relaxed);
    const float gain = gainParam_.load(std::memory_order_relaxed);
    const float mix = dryWetParam_.load(std::memory_order_relaxed);
    const float normScale = 1.0f / std::sqrt(static_cast<float>(std::max<size_t>(1, copies)));

    std::memcpy(parentCvScratch_.data(), inputs[3].audioOrCv.data(), n * sizeof(float));
    std::memcpy(parentCvScratch_.data() + kSubBlockSize, inputs[4].audioOrCv.data(), n * sizeof(float));
    const size_t mCount = (inputs[0].midiCount != nullptr) ? *inputs[0].midiCount : 0;

    wetMixL_.fill(0.0f);
    wetMixR_.fill(0.0f);

    const uint8_t writeIdx = (telemReadIdx_.load(std::memory_order_relaxed) ^ 1u) & 1u;
    auto& sum = telemBufs_[writeIdx];
    sum.configuredVoices = static_cast<uint32_t>(copies);
    sum.activeVoices = static_cast<uint32_t>(copies);
    sum.gatedVoices = static_cast<uint32_t>(copies);
    std::array<float, kMaxPolyVoices> copyPeaks{};
    const SubgraphIoBridge bridge{inputs, outputs};
    const int osFactor = std::max(1, snap->bakedOsFactor);

    auto renderCopiesSlice = [&](size_t sliceSamples, const float* sliceInL, const float* sliceInR,
                                 float* sliceOutL, float* sliceOutR, double sliceSr, bool sendMidi) noexcept {
        std::fill_n(sliceOutL, sliceSamples, 0.0f);
        std::fill_n(sliceOutR, sliceSamples, 0.0f);
        for (size_t c = 0; c < copies; ++c) {
            auto* cTape = snap->voiceTapes[c].get();
            if (!cTape)
                continue;
            if (copyBusBanks_[c])
                copyBusBanks_[c]->beginSubBlock();
            copyOutL_.fill(0.0f);
            copyOutR_.fill(0.0f);

            const float centered = (copies > 1)
                ? (static_cast<float>(c) / static_cast<float>(copies - 1) * 2.0f - 1.0f)
                : 0.0f;

            ProcessContext cCtx = ctx;
            cCtx.sampleRate = sliceSr;
            cCtx.numSamples = sliceSamples;
            redirectContainerAudioBuffers(cCtx, sliceInL, sliceInR, copyOutL_.data(), copyOutR_.data());
            cCtx.hostMidiIn = sendMidi
                ? std::span<const MidiEvent>(inputs[0].midiEvents.data(), mCount)
                : std::span<const MidiEvent>{};
            cCtx.voiceIndex = static_cast<uint32_t>(c);
            cCtx.parallelCopyCount = static_cast<uint32_t>(copies);
            cCtx.voiceStackSpread = centered * spread;
            cCtx.voicePitchCv = centered * spread * (1.0f / 12.0f);
            cCtx.parentCvInputs = parentCvScratch_;
            cCtx.subgraphBridge = &bridge;
            cCtx.localBusBank = copyBusBanks_[c] ? copyBusBanks_[c].get() : localBusBank_.get();
            cCtx.polySummary = &sum;

            cTape->executeSubBlock(cCtx);

            const float pan = centered * panSpread;
            const float gainL = std::clamp(1.0f - std::max(0.0f, pan), 0.15f, 1.0f) * normScale;
            const float gainR = std::clamp(1.0f + std::min(0.0f, pan), 0.15f, 1.0f) * normScale;

            float cPeak = 0.0f;
            for (size_t s = 0; s < sliceSamples; ++s) {
                const float l = copyOutL_[s] * gainL;
                const float r = copyOutR_[s] * gainR;
                cPeak = std::max(cPeak, std::max(std::abs(l), std::abs(r)));
                sliceOutL[s] += l;
                sliceOutR[s] += r;
            }
            copyPeaks[c] = std::max(copyPeaks[c], cPeak);
        }
    };

    if (osFactor == 1) {
        renderCopiesSlice(n, inL, inR, wetMixL_.data(), wetMixR_.data(), ctx.sampleRate, true);
    } else {
        oversampler_.processStereo(osFactor, n, inL, inR, wetMixL_.data(), wetMixR_.data(),
                                   [&](size_t totalOs, float* bL, float* bR) noexcept {
            for (size_t off = 0; off < totalOs; off += kSubBlockSize) {
                const size_t chunk = std::min(kSubBlockSize, totalOs - off);
                std::array<float, kSubBlockSize> subOutL{};
                std::array<float, kSubBlockSize> subOutR{};
                renderCopiesSlice(chunk, bL + off, bR + off, subOutL.data(), subOutR.data(),
                                  ctx.sampleRate * static_cast<double>(osFactor), off == 0);
                std::memcpy(bL + off, subOutL.data(), chunk * sizeof(float));
                std::memcpy(bR + off, subOutR.data(), chunk * sizeof(float));
            }
        });
    }

    float totalPeak = 0.0f;
    for (size_t c = 0; c < copies; ++c) {
        const float centered = (copies > 1) ? (static_cast<float>(c) / static_cast<float>(copies - 1) * 2.0f - 1.0f) : 0.0f;
        sum.rows[c] = VoiceTelemetryRow{true, true, false, static_cast<int>(c), 1.0f, copyPeaks[c], centered * spread};
        totalPeak += copyPeaks[c];
    }
    for (size_t c = copies; c < kMaxPolyVoices; ++c)
        sum.rows[c] = VoiceTelemetryRow{};
    sum.avgPeak = (copies > 0) ? (totalPeak / static_cast<float>(copies)) : 0.0f;
    telemReadIdx_.store(writeIdx, std::memory_order_release);

    const float tgt = enableParam_.load(std::memory_order_relaxed);
    const float coeff = std::exp(-1.0f / std::max(1.0f, static_cast<float>(sampleRate_) * 0.005f));
    for (size_t s = 0; s < n; ++s) {
        smoothEnable_ = tgt + coeff * (smoothEnable_ - tgt);
        const float wMix = mix * smoothEnable_;
        outputs[0].audioOrCv[s] = inL[s] * (1.0f - wMix) + (wetMixL_[s] * gain) * wMix;
        outputs[1].audioOrCv[s] = inR[s] * (1.0f - wMix) + (wetMixR_[s] * gain) * wMix;
    }
}

namespace {

// ============================================================================
// 5. poly.voices — Active voice/copy telemetry & density CV/Data inspector
// ============================================================================
class PolyVoicesInfoNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "poly.voices"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"activeVoices", SignalType::CV, true},
            {"gatedVoices", SignalType::CV, true},
            {"voiceNorm", SignalType::CV, true},
            {"avgPeak", SignalType::CV, true},
            {"summaryData", SignalType::Data, true},
        };
        return kPorts;
    }
    void prepare(double, size_t) override {}
    void reset() noexcept override { prevActive_ = -1; }
    void setParameter(uint32_t, float) noexcept override {}
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView>, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        const int active = ctx.polySummary ? static_cast<int>(ctx.polySummary->activeVoices) : 1;
        const int gated = ctx.polySummary ? static_cast<int>(ctx.polySummary->gatedVoices) : (ctx.voiceGate > 0.5f ? 1 : 0);
        const float total = ctx.polySummary ? static_cast<float>(std::max<uint32_t>(1, ctx.polySummary->configuredVoices))
                                            : static_cast<float>(std::max<uint32_t>(1, ctx.parallelCopyCount));
        const float vNorm = static_cast<float>(ctx.voiceIndex) / std::max(1.0f, total - 1.0f);
        const float avgPeak = ctx.polySummary ? ctx.polySummary->avgPeak : 0.0f;

        std::fill_n(outputs[0].audioOrCv.data(), n, static_cast<float>(active) / total);
        std::fill_n(outputs[1].audioOrCv.data(), n, static_cast<float>(gated) / total);
        std::fill_n(outputs[2].audioOrCv.data(), n, vNorm);
        std::fill_n(outputs[3].audioOrCv.data(), n, avgPeak);

        size_t dc = 0;
        if (active != prevActive_ && outputs[4].dataEvents.size() >= 1) {
            outputs[4].dataEvents[dc++] = DataAtom{DataAtom::Kind::Int, static_cast<double>(active), 0};
            prevActive_ = active;
        }
        *outputs[4].dataCount = dc;
    }

private:
    int prevActive_ = -1;
};

// ============================================================================
// 6. poly.voice_stack — Unison / parallel harmonic stack CV distribution
// ============================================================================
class PolyVoiceStackNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "poly.voice_stack"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"spreadCv", SignalType::CV, false},
            {"bipolarOut", SignalType::CV, true},
            {"index01", SignalType::CV, true},
            {"detuneCv", SignalType::CV, true},
            {"panCv", SignalType::CV, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"detuneCents", "Detune Cents", 0.0f, 100.0f, 18.0f, 1.0f, "ct"},
            {"panWidth", "Pan Width", 0.0f, 1.0f, 0.7f, 1.0f, ""},
            {"harmonicStep", "Harmonic Step", 0.0f, 12.0f, 0.0f, 1.0f, "st"},
        };
        return kParams;
    }
    void prepare(double, size_t) override {}
    void reset() noexcept override {}
    void setParameter(uint32_t idx, float value) noexcept override
    {
        if (idx == 0) detuneCents_.store(std::clamp(value, 0.0f, 100.0f), std::memory_order_relaxed);
        else if (idx == 1) panWidth_.store(std::clamp(value, 0.0f, 1.0f), std::memory_order_relaxed);
        else if (idx == 2) harmonicStep_.store(std::clamp(value, 0.0f, 12.0f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        const uint32_t count = std::max<uint32_t>(1, ctx.parallelCopyCount);
        const float idx01 = (count > 1) ? static_cast<float>(ctx.voiceIndex) / static_cast<float>(count - 1) : 0.0f;
        const float bip = (count > 1) ? (idx01 * 2.0f - 1.0f) : 0.0f;
        const float cents = detuneCents_.load(std::memory_order_relaxed);
        const float harm = harmonicStep_.load(std::memory_order_relaxed);
        const float panW = panWidth_.load(std::memory_order_relaxed);

        for (size_t s = 0; s < n; ++s) {
            const float spreadMod = 1.0f + inputs[0].audioOrCv[s];
            const float detuneSemi = bip * (cents * 0.01f) * spreadMod + static_cast<float>(ctx.voiceIndex) * harm;
            outputs[0].audioOrCv[s] = bip;
            outputs[1].audioOrCv[s] = idx01;
            outputs[2].audioOrCv[s] = detuneSemi / 12.0f;
            outputs[3].audioOrCv[s] = bip * panW;
        }
    }

private:
    std::atomic<float> detuneCents_{18.0f};
    std::atomic<float> panWidth_{0.7f};
    std::atomic<float> harmonicStep_{0.0f};
};

// ============================================================================
// 7. mod.rack_canvas — Full 19-parameter Rack Canvas host node
// ============================================================================
class ModRackCanvasNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "mod.rack_canvas"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"midiIn", SignalType::Midi, false},
            {"audioInL", SignalType::Audio, false},
            {"audioInR", SignalType::Audio, false},
            {"cvIn1", SignalType::CV, false},
            {"outL", SignalType::Audio, true},
            {"outR", SignalType::Audio, true},
            {"midiOut", SignalType::Midi, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"rows", "Rack Rows", 1.0f, 6.0f, 2.0f, 1.0f, "", "", 1.0f},
            {"hpPerRow", "HP Per Row", 16.0f, 256.0f, 64.0f, 1.0f, "HP", "", 1.0f},
            {"rowHeightPx", "Row Height", 96.0f, 260.0f, 148.0f, 1.0f, "px"},
            {"railGapPx", "Rail Gap", 0.0f, 48.0f, 10.0f, 1.0f, "px"},
            {"pxPerHp", "Px Per HP", 6.0f, 24.0f, 12.0f, 1.0f, "px"},
            {"panX", "Pan X", -2000.0f, 2000.0f, 0.0f, 1.0f, "px"},
            {"panY", "Pan Y", -2000.0f, 2000.0f, 0.0f, 1.0f, "px"},
            {"zoom", "Zoom", 0.25f, 3.0f, 1.0f, 1.0f, "x"},
            {"minZoom", "Min Zoom", 0.20f, 1.0f, 0.35f, 1.0f, "x"},
            {"maxZoom", "Max Zoom", 1.0f, 4.0f, 2.5f, 1.0f, "x"},
            {"snapToHp", "Snap to HP", 0.0f, 1.0f, 1.0f, 1.0f, "", "Off|On", 1.0f},
            {"autoPushOverlap", "Auto Push", 0.0f, 1.0f, 1.0f, 1.0f, "", "Off|On", 1.0f},
            {"cableAlpha", "Cable Alpha", 0.05f, 1.0f, 0.82f, 1.0f, ""},
            {"cableDroop", "Cable Droop", 0.0f, 1.5f, 0.35f, 1.0f, ""},
            {"cableThickness", "Cable Width", 1.0f, 5.0f, 2.4f, 1.0f, "px"},
            {"showToolbar", "Toolbar", 0.0f, 1.0f, 1.0f, 1.0f, "", "Hide|Show", 1.0f},
            {"allowPerformAdd", "Perform Add", 0.0f, 1.0f, 1.0f, 1.0f, "", "Lock|Allow", 1.0f},
            {"allowPerformMove", "Perform Move", 0.0f, 1.0f, 1.0f, 1.0f, "", "Lock|Allow", 1.0f},
            {"allowPerformRemove", "Perform Remove", 0.0f, 1.0f, 1.0f, 1.0f, "", "Lock|Allow", 1.0f},
        };
        return kParams;
    }
    void prepare(double, size_t) override {}
    void reset() noexcept override {}
    void setParameter(uint32_t idx, float value) noexcept override
    {
        if (idx < params_.size())
            params_[idx].store(value, std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        std::memcpy(outputs[0].audioOrCv.data(), inputs[1].audioOrCv.data(), n * sizeof(float));
        std::memcpy(outputs[1].audioOrCv.data(), inputs[2].audioOrCv.data(), n * sizeof(float));
        const size_t mc = (inputs[0].midiCount != nullptr) ? std::min(*inputs[0].midiCount, outputs[2].midiEvents.size()) : 0;
        for (size_t i = 0; i < mc; ++i)
            outputs[2].midiEvents[i] = inputs[0].midiEvents[i];
        *outputs[2].midiCount = mc;
    }

private:
    std::array<std::atomic<float>, 19> params_{};
};

} // namespace

// ============================================================================
// ZDF 1-Sample Feedback Subgraph (mod.zdf_subgraph)
// ============================================================================
std::span<const PortDescriptor> ZdfSubgraphNode::getPorts() const noexcept
{
    if (!dynamicPorts_.empty())
        return dynamicPorts_;
    static constexpr PortDescriptor kPorts[] = {
        {"midiIn", SignalType::Midi, false},
        {"audioInL", SignalType::Audio, false},
        {"audioInR", SignalType::Audio, false},
        {"cvIn1", SignalType::CV, false},
        {"cvIn2", SignalType::CV, false},
        {"outL", SignalType::Audio, true},
        {"outR", SignalType::Audio, true},
    };
    return kPorts;
}

std::span<const ParameterDescriptor> ZdfSubgraphNode::getParameters() const noexcept
{
    static constexpr ParameterDescriptor kParams[] = {
        {"gain", "Output Gain", 0.0f, 2.0f, 1.0f, 1.0f, ""},
        {"dryWet", "Dry/Wet", 0.0f, 1.0f, 1.0f, 1.0f, ""},
        {"enable", "Enable", 0.0f, 1.0f, 1.0f, 1.0f, "", "Off|On", 1.0f},
        {"oversample", "Oversample", 0.0f, 2.0f, 0.0f, 1.0f, "", "1x|2x|4x", 1.0f},
        {"dcBlock", "DC Block", 0.0f, 1.0f, 0.0f, 1.0f, "", "Off|On", 1.0f},
    };
    return kParams;
}

void ZdfSubgraphNode::setDynamicPorts(std::vector<PortDescriptor> ports, std::vector<std::string> names)
{
    dynamicPortNames_ = std::move(names);
    dynamicPorts_ = std::move(ports);
    size_t inCnt = 0, outCnt = 0;
    for (size_t i = 0; i < dynamicPorts_.size() && i < dynamicPortNames_.size(); ++i) {
        dynamicPorts_[i].name = dynamicPortNames_[i].c_str();
        if (dynamicPorts_[i].isOutput) ++outCnt;
        else ++inCnt;
    }
    dynSampleBuf_.assign(std::max<size_t>(1, inCnt + outCnt), 0.0f);
    dynInViews_.resize(inCnt);
    dynOutViews_.resize(outCnt);
    hasDynamicPorts_.store(!dynamicPorts_.empty(), std::memory_order_release);
    updateLatencyCache();
}

void ZdfSubgraphNode::clearDynamicPorts()
{
    dynamicPorts_.clear();
    dynamicPortNames_.clear();
    dynSampleBuf_.clear();
    dynInViews_.clear();
    dynOutViews_.clear();
    hasDynamicPorts_.store(false, std::memory_order_release);
    updateLatencyCache();
}

void ZdfSubgraphNode::prepare(double sr, size_t)
{
    sampleRate_ = std::max(8000.0, sr);
    oversampler_.reset();
    if (localBusBank_)
        localBusBank_->reset();
    reset();
    updateLatencyCache();
}

void ZdfSubgraphNode::reset() noexcept
{
    oversampler_.reset();
    smoothEnable_ = enableParam_.load(std::memory_order_relaxed);
    dcPrevInL_ = dcPrevOutL_ = 0.0f;
    dcPrevInR_ = dcPrevOutR_ = 0.0f;
    if (localBusBank_)
        localBusBank_->reset();
}

void ZdfSubgraphNode::setParameter(uint32_t idx, float value) noexcept
{
    if (idx == 0) gainParam_.store(std::clamp(value, 0.0f, 2.0f), std::memory_order_relaxed);
    else if (idx == 1) dryWetParam_.store(std::clamp(value, 0.0f, 1.0f), std::memory_order_relaxed);
    else if (idx == 2) enableParam_.store(value >= 0.5f ? 1.0f : 0.0f, std::memory_order_relaxed);
    else if (idx == 3) {
        oversampleParam_.store(std::clamp(static_cast<int>(std::round(value)), 0, 2), std::memory_order_relaxed);
        updateLatencyCache();
    } else if (idx == 4) {
        dcBlockParam_.store(value >= 0.5f, std::memory_order_relaxed);
    }
}

void ZdfSubgraphNode::updateLatencyCache() noexcept
{
    // ZdfSubgraphNode ticks its inner tape per-sample at 1x (no stereo oversampler path).
    const uint32_t lat = innerBaseLatency_.load(std::memory_order_relaxed);
    cachedLatencySamples_.store(lat, std::memory_order_relaxed);
}

std::unique_ptr<RetiredResource> ZdfSubgraphNode::swapSnapshot(std::unique_ptr<MacroSnapshot6B> next)
{
    const uint32_t baseLat = (next && next->tape) ? next->tape->totalLatencySamples : 0u;
    innerBaseLatency_.store(baseLat, std::memory_order_release);
    activeSnapshot_.store(next.get(), std::memory_order_seq_cst);
    auto old = std::move(ownedSnapshot_);
    ownedSnapshot_ = std::move(next);
    updateLatencyCache();
    return old;
}

void ZdfSubgraphNode::processSubBlock(
    const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept
{
    const size_t n = std::min(ctx.numSamples, kSubBlockSize);
    auto* snap = activeSnapshot_.load(std::memory_order_acquire);
    const float gain = gainParam_.load(std::memory_order_relaxed);
    const float mix = dryWetParam_.load(std::memory_order_relaxed);
    const float targetEnable = enableParam_.load(std::memory_order_relaxed);
    const bool useDcBlock = dcBlockParam_.load(std::memory_order_relaxed);
    const float smoothCoeff = std::exp(-1.0f / std::max(1.0f, static_cast<float>(sampleRate_) * 0.005f));
    const float dcR = std::clamp(1.0f - static_cast<float>(2.0 * 3.14159265358979323846 * 10.0 / sampleRate_), 0.9f, 0.9999f);

    if (hasDynamicPorts_.load(std::memory_order_acquire) && !dynamicPorts_.empty()) {
        // Zero-alloc per-sample bridge for dynamic subgraph ports (supports 1+ outputs)
        const size_t inN = std::min(inputs.size(), dynInViews_.size());
        const size_t outN = std::min(outputs.size(), dynOutViews_.size());
        if (!snap || !snap->tape) {
            for (size_t o = 0; o < outN; ++o) {
                if ((outputs[o].type == SignalType::Audio || outputs[o].type == SignalType::CV)
                    && outputs[o].audioOrCv.size() >= n) {
                    std::fill_n(outputs[o].audioOrCv.data(), n, 0.0f);
                }
            }
            return;
        }
        for (size_t s = 0; s < n; ++s) {
            if (localBusBank_)
                localBusBank_->beginSubBlock();
            for (size_t i = 0; i < inN; ++i) {
                dynSampleBuf_[i] = (inputs[i].audioOrCv.size() > s) ? inputs[i].audioOrCv[s] : 0.0f;
                dynInViews_[i] = inputs[i];
                if (inputs[i].type == SignalType::Audio || inputs[i].type == SignalType::CV)
                    dynInViews_[i].audioOrCv = std::span<float>(&dynSampleBuf_[i], 1);
            }
            for (size_t o = 0; o < outN; ++o) {
                dynSampleBuf_[inN + o] = 0.0f;
                dynOutViews_[o] = outputs[o];
                if (outputs[o].type == SignalType::Audio || outputs[o].type == SignalType::CV)
                    dynOutViews_[o].audioOrCv = std::span<float>(&dynSampleBuf_[inN + o], 1);
            }
            const SubgraphIoBridge bridge{
                std::span<const PortView>(dynInViews_.data(), inN),
                std::span<PortView>(dynOutViews_.data(), outN)
            };
            ProcessContext sCtx = ctx;
            sCtx.numSamples = 1;
            sCtx.samplePosition = ctx.samplePosition + s;
            sCtx.subgraphBridge = &bridge;
            sCtx.localBusBank = localBusBank_.get();
            snap->tape->executeSubBlock(sCtx);
            smoothEnable_ = targetEnable + smoothCoeff * (smoothEnable_ - targetEnable);
            const float wMix = mix * smoothEnable_;
            for (size_t o = 0; o < outN; ++o) {
                if ((outputs[o].type == SignalType::Audio || outputs[o].type == SignalType::CV)
                    && outputs[o].audioOrCv.size() > s) {
                    const float wet = std::isfinite(dynSampleBuf_[inN + o]) ? dynSampleBuf_[inN + o] : 0.0f;
                    outputs[o].audioOrCv[s] = wet * wMix * gain;
                }
            }
        }
        return;
    }

    if (outputs.size() < 2)
        return;

    const float* inL = (inputs.size() < 2) ? nullptr : inputs[1].audioOrCv.data();
    const float* inR = (inputs.size() < 3) ? nullptr : inputs[2].audioOrCv.data();
    float* outL = outputs[0].audioOrCv.data();
    float* outR = outputs[1].audioOrCv.data();

    if (!snap || !snap->tape) {
        for (size_t s = 0; s < n; ++s) {
            outL[s] = inL ? inL[s] : 0.0f;
            outR[s] = inR ? inR[s] : 0.0f;
        }
        return;
    }

    const size_t inMidiCnt = (!inputs.empty() && inputs[0].midiCount != nullptr) ? *inputs[0].midiCount : 0;
    const MidiEvent* inMidiData = !inputs.empty() ? inputs[0].midiEvents.data() : nullptr;
    const float* cv1 = (inputs.size() > 3 && inputs[3].audioOrCv.size() >= n) ? inputs[3].audioOrCv.data() : nullptr;
    const float* cv2 = (inputs.size() > 4 && inputs[4].audioOrCv.size() >= n) ? inputs[4].audioOrCv.data() : nullptr;

    for (size_t s = 0; s < n; ++s) {
        if (localBusBank_)
            localBusBank_->beginSubBlock();
        const float dL = inL ? inL[s] : 0.0f;
        const float dR = inR ? inR[s] : 0.0f;
        float wL = 0.0f;
        float wR = 0.0f;

        size_t sMidiCnt = 0;
        if (inMidiData != nullptr) {
            for (size_t m = 0; m < inMidiCnt && sMidiCnt < sampleMidiScratch_.size(); ++m) {
                if (inMidiData[m].sampleOffset == static_cast<uint32_t>(s)) {
                    auto ev = inMidiData[m];
                    ev.sampleOffset = 0;
                    sampleMidiScratch_[sMidiCnt++] = ev;
                }
            }
        }
        sampleCvScratch_[0] = cv1 ? cv1[s] : 0.0f;
        sampleCvScratch_[1] = cv2 ? cv2[s] : 0.0f;

        ProcessContext sCtx = ctx;
        sCtx.numSamples = 1;
        sCtx.samplePosition = ctx.samplePosition + s;
        sCtx.sampleRate = sampleRate_;
        redirectContainerAudioBuffers(sCtx, &dL, &dR, &wL, &wR);
        sCtx.hostMidiIn = std::span<const MidiEvent>(sampleMidiScratch_.data(), sMidiCnt);
        sCtx.parentCvInputs = sampleCvScratch_;
        sCtx.localBusBank = localBusBank_.get();
        sCtx.subgraphBridge = nullptr;

        snap->tape->executeSubBlock(sCtx);

        if (useDcBlock) {
            const float yL = wL - dcPrevInL_ + dcR * dcPrevOutL_;
            dcPrevInL_ = wL; dcPrevOutL_ = yL; wL = yL;
            const float yR = wR - dcPrevInR_ + dcR * dcPrevOutR_;
            dcPrevInR_ = wR; dcPrevOutR_ = yR; wR = yR;
        }

        wL = std::isfinite(wL) ? wL : 0.0f;
        wR = std::isfinite(wR) ? wR : 0.0f;

        smoothEnable_ = targetEnable + smoothCoeff * (smoothEnable_ - targetEnable);
        const float wMix = mix * smoothEnable_;
        outL[s] = (dL * (1.0f - wMix) + wL * wMix) * gain;
        outR[s] = (dR * (1.0f - wMix) + wR * wMix) * gain;
    }
}

void register_mod_module(NodeRegistry& reg)        { reg.registerType<ModuleContainerNode>("Module Container", "Containers"); }
void register_mod_subgraph(NodeRegistry& reg)      { reg.registerType<SubgraphContainerNode>("Subgraph Container", "Containers"); }
void register_mod_zdf_subgraph(NodeRegistry& reg)  { reg.registerType<ZdfSubgraphNode>("ZDF 1-Sample Subgraph", "Containers"); }
void register_mod_poly_module(NodeRegistry& reg)   { reg.registerType<PolyModuleNode>("Poly Module (32v)", "Containers"); }
void register_mod_parallel_module(NodeRegistry& reg) { reg.registerType<ParallelModuleNode>("Parallel Copies (32x)", "Containers"); }
void register_poly_voices(NodeRegistry& reg)       { reg.registerType<PolyVoicesInfoNode>("Poly / Copy Status", "Polyphony"); }
void register_poly_voice_stack(NodeRegistry& reg)  { reg.registerType<PolyVoiceStackNode>("Voice Stack Spread", "Polyphony"); }
void register_mod_rack_canvas(NodeRegistry& reg)   { reg.registerType<ModRackCanvasNode>("Rack Canvas Host", "Containers"); }

void registerContainerNodes6B(NodeRegistry& reg)
{
    register_mod_module(reg);
    register_mod_subgraph(reg);
    register_mod_zdf_subgraph(reg);
    register_mod_poly_module(reg);
    register_mod_parallel_module(reg);
    register_poly_voices(reg);
    register_poly_voice_stack(reg);
    register_mod_rack_canvas(reg);
}

} // namespace plugit::nodes
