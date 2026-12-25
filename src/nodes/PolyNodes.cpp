#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/PolyContainerNode.h"
#include "plugit/nodes/SelectiveNodes.h"
#include "plugit/core/dsp/DelayLine.h"
#include "plugit/core/dsp/DspMath.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstring>

namespace plugit::nodes {

using namespace plugit::core;

// ============================================================================
// 81. core.poly_container
// ============================================================================
std::span<const PortDescriptor> PolyContainerNode::getPorts() const noexcept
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

std::span<const ParameterDescriptor> PolyContainerNode::getParameters() const noexcept
{
    static constexpr ParameterDescriptor kParams[] = {
        {"voices", "Voices", 1.0f, static_cast<float>(kMaxPolyVoices), 16.0f, 1.0f, "", "", 1.0f},
        {"stealMode", "Steal Mode", 0.0f, 2.0f, 0.0f, 1.0f, "", "Oldest|Quietest|Newest", 1.0f},
        {"gain", "Poly Gain", 0.0f, 2.0f, 0.7f, 1.0f, ""},
        {"mpeMode", "MPE Mode", 0.0f, 2.0f, 0.0f, 1.0f, "", "Off|Lower Zone|Upper Zone", 1.0f},
        {"mpeBendRange", "MPE Bend", 1.0f, 96.0f, 48.0f, 1.0f, "st", "", 1.0f},
        {"oversample", "Oversample", 0.0f, 3.0f, 0.0f, 1.0f, "", "1x|2x|4x|8x", 1.0f},
    };
    return kParams;
}

void PolyContainerNode::prepare(double, size_t)
{
    allocator_.reset();
    oversampler_.reset();
    updateLatencyCache();
}

void PolyContainerNode::reset() noexcept
{
    allocator_.reset();
    oversampler_.reset();
}

void PolyContainerNode::setParameter(uint32_t idx, float value) noexcept
{
    if (idx == 0)
        voiceCountParam_.store(static_cast<int>(std::clamp(std::round(value), 1.0f, static_cast<float>(kMaxPolyVoices))), std::memory_order_relaxed);
    else if (idx == 1)
        stealModeParam_.store(static_cast<int>(std::clamp(std::round(value), 0.0f, 2.0f)), std::memory_order_relaxed);
    else if (idx == 2)
        gainParam_.store(std::clamp(value, 0.0f, 2.0f), std::memory_order_relaxed);
    else if (idx == 3)
        mpeModeParam_.store(static_cast<int>(std::clamp(std::round(value), 0.0f, 2.0f)), std::memory_order_relaxed);
    else if (idx == 4)
        mpeBendRangeParam_.store(std::clamp(value, 1.0f, 96.0f), std::memory_order_relaxed);
    else if (idx == 5) {
        oversampleParam_.store(static_cast<int>(std::clamp(std::round(value), 0.0f, 3.0f)), std::memory_order_relaxed);
        updateLatencyCache();
    }
}

void PolyContainerNode::updateLatencyCache() noexcept
{
    uint32_t innerMax = innerBaseLatency_.load(std::memory_order_relaxed);
    const int ch = oversampleParam_.load(std::memory_order_relaxed);
    const int f = (ch >= 3) ? 8 : (ch == 2 ? 4 : (ch == 1 ? 2 : 1));
    if (f > 1) {
        const uint32_t uf = static_cast<uint32_t>(f);
        innerMax = ((innerMax + uf - 1u) / uf) + static_cast<uint32_t>(dsp::StereoOversampler::latencySamples(f));
    }
    cachedLatencySamples_.store(innerMax, std::memory_order_relaxed);
}

std::unique_ptr<RetiredResource> PolyContainerNode::swapSnapshot(std::unique_ptr<PolyVoiceSnapshot> next)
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

void PolyContainerNode::processSubBlock(
    const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept
{
    const size_t n = std::min(ctx.numSamples, kSubBlockSize);
    std::fill_n(outputs[0].audioOrCv.data(), n, 0.0f);
    std::fill_n(outputs[1].audioOrCv.data(), n, 0.0f);

    auto* snap = activeSnapshot_.load(std::memory_order_acquire);
    if (snap == nullptr)
        return;

    const size_t vCount = std::min(static_cast<size_t>(voiceCountParam_.load(std::memory_order_relaxed)), snap->voiceCount);
    allocator_.setPolyModTable(ctx.polyModTable);
    allocator_.setNumVoices(vCount);
    allocator_.setStealMode(static_cast<VoiceStealMode>(stealModeParam_.load(std::memory_order_relaxed)));
    const int mpeMode = mpeModeParam_.load(std::memory_order_relaxed);
    allocator_.setMpeConfig(mpeMode > 0, mpeMode == 2 ? 15u : 0u, mpeBendRangeParam_.load(std::memory_order_relaxed));

    const size_t mCount = (inputs[0].midiCount != nullptr) ? *inputs[0].midiCount : 0;
    allocator_.processSubBlockMidi(std::span<const MidiEvent>(inputs[0].midiEvents.data(), mCount),
                                   perVoiceMidi_, perVoiceCounts_);

    std::memcpy(parentCvScratch_.data(), inputs[3].audioOrCv.data(), n * sizeof(float));
    std::memcpy(parentCvScratch_.data() + kSubBlockSize, inputs[4].audioOrCv.data(), n * sizeof(float));

    const float polyGain = gainParam_.load(std::memory_order_relaxed);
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
            if (vTape == nullptr)
                continue;

            applyVoicePolyMod(v);

            voiceOutL_.fill(0.0f);
            voiceOutR_.fill(0.0f);

            const auto expr = ctx.polyModTable ? ctx.polyModTable->readVoiceExpressions(v) : VoiceNoteExpressions{};
            ProcessContext vCtx = ctx;
            vCtx.sampleRate = sliceSr;
            vCtx.numSamples = sliceSamples;
            vCtx.hostAudioInLeft = sliceInL;
            vCtx.hostAudioInRight = sliceInR;
            vCtx.hostAudioOutLeft = voiceOutL_.data();
            vCtx.hostAudioOutRight = voiceOutR_.data();
            vCtx.hostMidiIn = sendMidi
                ? std::span<const MidiEvent>(perVoiceMidi_[v].data(), perVoiceCounts_[v])
                : std::span<const MidiEvent>{};
            vCtx.voiceIndex = static_cast<uint32_t>(v);
            vCtx.voiceNoteId = vs.noteId;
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

            vTape->executeSubBlock(vCtx);

            float peak = 0.0f;
            for (size_t s = 0; s < sliceSamples; ++s) {
                const float l = voiceOutL_[s] * polyGain;
                const float r = voiceOutR_[s] * polyGain;
                peak = std::max(peak, std::max(std::abs(l), std::abs(r)));
                sliceOutL[s] += l;
                sliceOutR[s] += r;
            }
            allocator_.reportVoiceEnergy(v, peak);
        }
    };

    if (osFactor == 1) {
        renderVoicesSlice(n, inputs[1].audioOrCv.data(), inputs[2].audioOrCv.data(),
                          outputs[0].audioOrCv.data(), outputs[1].audioOrCv.data(), ctx.sampleRate, true);
    } else {
        oversampler_.processStereo(osFactor, n, inputs[1].audioOrCv.data(), inputs[2].audioOrCv.data(),
                                   outputs[0].audioOrCv.data(), outputs[1].audioOrCv.data(),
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

    lastActiveVoices_.store(allocator_.activeVoiceCount(), std::memory_order_relaxed);
}

// ============================================================================
// 82. core.macro_group
// ============================================================================
std::span<const PortDescriptor> MacroGroupNode::getPorts() const noexcept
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

void MacroGroupNode::setDynamicPorts(std::vector<PortDescriptor> ports, std::vector<std::string> names)
{
    dynamicPortNames_ = std::move(names);
    dynamicPorts_ = std::move(ports);
    for (size_t i = 0; i < dynamicPorts_.size() && i < dynamicPortNames_.size(); ++i)
        dynamicPorts_[i].name = dynamicPortNames_[i].c_str();
    hasDynamicPorts_.store(!dynamicPorts_.empty(), std::memory_order_release);
    updateLatencyCache();
}

void MacroGroupNode::clearDynamicPorts()
{
    dynamicPorts_.clear();
    dynamicPortNames_.clear();
    hasDynamicPorts_.store(false, std::memory_order_release);
    updateLatencyCache();
}

std::span<const ParameterDescriptor> MacroGroupNode::getParameters() const noexcept
{
    static constexpr ParameterDescriptor kParams[] = {
        {"gain", "Output Gain", 0.0f, 2.0f, 1.0f, 1.0f, ""},
        {"oversample", "Oversample", 0.0f, 3.0f, 0.0f, 1.0f, "", "1x|2x|4x|8x", 1.0f},
    };
    return kParams;
}

void MacroGroupNode::prepare(double, size_t)
{
    oversampler_.reset();
    updateLatencyCache();
}
void MacroGroupNode::reset() noexcept
{
    oversampler_.reset();
}

void MacroGroupNode::setParameter(uint32_t idx, float value) noexcept
{
    if (idx == 0)
        gainParam_.store(std::clamp(value, 0.0f, 2.0f), std::memory_order_relaxed);
    else if (idx == 1) {
        oversampleParam_.store(static_cast<int>(std::clamp(std::round(value), 0.0f, 3.0f)), std::memory_order_relaxed);
        updateLatencyCache();
    }
}

void MacroGroupNode::updateLatencyCache() noexcept
{
    uint32_t lat = innerBaseLatency_.load(std::memory_order_relaxed);
    if (!hasDynamicPorts_.load(std::memory_order_acquire)) {
        const int ch = oversampleParam_.load(std::memory_order_relaxed);
        const int f = (ch >= 3) ? 8 : (ch == 2 ? 4 : (ch == 1 ? 2 : 1));
        if (f > 1) {
            const uint32_t uf = static_cast<uint32_t>(f);
            lat = ((lat + uf - 1u) / uf) + static_cast<uint32_t>(dsp::StereoOversampler::latencySamples(f));
        }
    }
    cachedLatencySamples_.store(lat, std::memory_order_relaxed);
}

std::unique_ptr<RetiredResource> MacroGroupNode::swapSnapshot(std::unique_ptr<MacroSnapshot> next)
{
    const uint32_t baseLat = (next && next->tape) ? next->tape->totalLatencySamples : 0u;
    innerBaseLatency_.store(baseLat, std::memory_order_release);
    activeSnapshot_.store(next.get(), std::memory_order_seq_cst);
    auto old = std::move(ownedSnapshot_);
    ownedSnapshot_ = std::move(next);
    updateLatencyCache();
    return old;
}

void MacroGroupNode::processSubBlock(
    const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept
{
    const size_t n = std::min(ctx.numSamples, kSubBlockSize);
    auto* snap = activeSnapshot_.load(std::memory_order_acquire);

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
        if (snap == nullptr || snap->tape == nullptr)
            return;

        outL_.fill(0.0f);
        outR_.fill(0.0f);
        const SubgraphIoBridge bridge{inputs, outputs};
        ProcessContext mCtx = ctx;
        mCtx.hostAudioOutLeft = outL_.data();
        mCtx.hostAudioOutRight = outR_.data();
        mCtx.subgraphBridge = &bridge;
        const int osFactor = std::max(1, snap->bakedOsFactor);
        int audIn0 = -1, audIn1 = -1, audOut0 = -1, audOut1 = -1;
        for (size_t i = 0; i < inputs.size(); ++i) {
            if (inputs[i].type == SignalType::Audio && inputs[i].audioOrCv.size() >= n && inputs[i].audioOrCv.data() != nullptr) {
                if (audIn0 < 0) audIn0 = static_cast<int>(i);
                else if (audIn1 < 0) { audIn1 = static_cast<int>(i); break; }
            }
        }
        for (size_t i = 0; i < outputs.size(); ++i) {
            if (outputs[i].type == SignalType::Audio && outputs[i].audioOrCv.size() >= n && outputs[i].audioOrCv.data() != nullptr) {
                if (audOut0 < 0) audOut0 = static_cast<int>(i);
                else if (audOut1 < 0) { audOut1 = static_cast<int>(i); break; }
            }
        }
        if (osFactor > 1 && audIn0 >= 0 && audIn1 >= 0 && audOut0 >= 0 && audOut1 >= 0) {
            oversampler_.processStereo(osFactor, n,
                                       inputs[static_cast<size_t>(audIn0)].audioOrCv.data(),
                                       inputs[static_cast<size_t>(audIn1)].audioOrCv.data(),
                                       outL_.data(), outR_.data(),
                                       [&](size_t totalOs, float* bL, float* bR) noexcept {
                for (size_t off = 0; off < totalOs; off += kSubBlockSize) {
                    const size_t chunk = std::min(kSubBlockSize, totalOs - off);
                    std::array<float, kSubBlockSize> subOutL{};
                    std::array<float, kSubBlockSize> subOutR{};
                    ProcessContext oCtx = mCtx;
                    oCtx.sampleRate = ctx.sampleRate * static_cast<double>(osFactor);
                    oCtx.numSamples = chunk;
                    oCtx.hostAudioInLeft = bL + off;
                    oCtx.hostAudioInRight = bR + off;
                    oCtx.hostAudioOutLeft = subOutL.data();
                    oCtx.hostAudioOutRight = subOutR.data();
                    oCtx.hostMidiIn = (off == 0) ? mCtx.hostMidiIn : std::span<const MidiEvent>{};
                    snap->tape->executeSubBlock(oCtx);
                    std::memcpy(bL + off, subOutL.data(), chunk * sizeof(float));
                    std::memcpy(bR + off, subOutR.data(), chunk * sizeof(float));
                }
            });
            std::memcpy(outputs[static_cast<size_t>(audOut0)].audioOrCv.data(), outL_.data(), n * sizeof(float));
            std::memcpy(outputs[static_cast<size_t>(audOut1)].audioOrCv.data(), outR_.data(), n * sizeof(float));
        } else {
            snap->tape->executeSubBlock(mCtx);
        }

        const float g = gainParam_.load(std::memory_order_relaxed);
        for (auto& ov : outputs) {
            if (ov.type == SignalType::Audio && ov.audioOrCv.size() >= n) {
                for (size_t s = 0; s < n; ++s)
                    ov.audioOrCv[s] *= g;
            }
        }
        return;
    }

    if (snap == nullptr || snap->tape == nullptr) {
        std::fill_n(outputs[0].audioOrCv.data(), n, 0.0f);
        std::fill_n(outputs[1].audioOrCv.data(), n, 0.0f);
        return;
    }

    outL_.fill(0.0f);
    outR_.fill(0.0f);
    std::memcpy(parentCvScratch_.data(), inputs[3].audioOrCv.data(), n * sizeof(float));
    std::memcpy(parentCvScratch_.data() + kSubBlockSize, inputs[4].audioOrCv.data(), n * sizeof(float));

    const size_t mCount = (inputs[0].midiCount != nullptr) ? *inputs[0].midiCount : 0;
    const SubgraphIoBridge bridge{inputs, outputs};
    ProcessContext mCtx = ctx;
    mCtx.hostAudioInLeft = inputs[1].audioOrCv.data();
    mCtx.hostAudioInRight = inputs[2].audioOrCv.data();
    mCtx.hostAudioOutLeft = outL_.data();
    mCtx.hostAudioOutRight = outR_.data();
    mCtx.hostMidiIn = std::span<const MidiEvent>(inputs[0].midiEvents.data(), mCount);
    mCtx.parentCvInputs = parentCvScratch_;
    mCtx.subgraphBridge = &bridge;

    const int osFactor = std::max(1, snap->bakedOsFactor);
    if (osFactor == 1) {
        snap->tape->executeSubBlock(mCtx);
    } else {
        oversampler_.processStereo(osFactor, n, inputs[1].audioOrCv.data(), inputs[2].audioOrCv.data(),
                                   outL_.data(), outR_.data(),
                                   [&](size_t totalOs, float* bL, float* bR) noexcept {
            for (size_t off = 0; off < totalOs; off += kSubBlockSize) {
                const size_t chunk = std::min(kSubBlockSize, totalOs - off);
                std::array<float, kSubBlockSize> subOutL{};
                std::array<float, kSubBlockSize> subOutR{};
                ProcessContext oCtx = mCtx;
                oCtx.sampleRate = ctx.sampleRate * static_cast<double>(osFactor);
                oCtx.numSamples = chunk;
                oCtx.hostAudioInLeft = bL + off;
                oCtx.hostAudioInRight = bR + off;
                oCtx.hostAudioOutLeft = subOutL.data();
                oCtx.hostAudioOutRight = subOutR.data();
                oCtx.hostMidiIn = (off == 0) ? mCtx.hostMidiIn : std::span<const MidiEvent>{};
                snap->tape->executeSubBlock(oCtx);
                std::memcpy(bL + off, subOutL.data(), chunk * sizeof(float));
                std::memcpy(bR + off, subOutR.data(), chunk * sizeof(float));
            }
        });
    }

    const float g = gainParam_.load(std::memory_order_relaxed);
    for (size_t s = 0; s < n; ++s) {
        outputs[0].audioOrCv[s] = outL_[s] * g;
        outputs[1].audioOrCv[s] = outR_[s] * g;
    }
}

namespace {

// 83. poly.midi_in
class PolyMidiInNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "poly.midi_in"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {{"midiOut", SignalType::Midi, true}};
        return kPorts;
    }
    void prepare(double, size_t) override {}
    void reset() noexcept override {}
    void setParameter(uint32_t, float) noexcept override {}
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView>, std::span<PortView> outputs) noexcept override
    {
        const size_t cnt = std::min(ctx.hostMidiIn.size(), outputs[0].midiEvents.size());
        for (size_t i = 0; i < cnt; ++i)
            outputs[0].midiEvents[i] = ctx.hostMidiIn[i];
        *outputs[0].midiCount = cnt;
    }
};

// 84. poly.audio_in
class PolyAudioInNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "poly.audio_in"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"outL", SignalType::Audio, true},
            {"outR", SignalType::Audio, true},
        };
        return kPorts;
    }
    void prepare(double, size_t) override {}
    void reset() noexcept override {}
    void setParameter(uint32_t, float) noexcept override {}
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView>, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        if (ctx.hostAudioInLeft) std::memcpy(outputs[0].audioOrCv.data(), ctx.hostAudioInLeft, n * sizeof(float));
        else std::fill_n(outputs[0].audioOrCv.data(), n, 0.0f);
        if (ctx.hostAudioInRight) std::memcpy(outputs[1].audioOrCv.data(), ctx.hostAudioInRight, n * sizeof(float));
        else std::fill_n(outputs[1].audioOrCv.data(), n, 0.0f);
    }
};

// 85. poly.cv_in
class PolyCvInNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "poly.cv_in"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"cvOut1", SignalType::CV, true},
            {"cvOut2", SignalType::CV, true},
        };
        return kPorts;
    }
    void prepare(double, size_t) override {}
    void reset() noexcept override {}
    void setParameter(uint32_t, float) noexcept override {}
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView>, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        if (ctx.parentCvInputs.size() >= kSubBlockSize * 2) {
            std::memcpy(outputs[0].audioOrCv.data(), ctx.parentCvInputs.data(), n * sizeof(float));
            std::memcpy(outputs[1].audioOrCv.data(), ctx.parentCvInputs.data() + kSubBlockSize, n * sizeof(float));
        } else {
            std::fill_n(outputs[0].audioOrCv.data(), n, 0.0f);
            std::fill_n(outputs[1].audioOrCv.data(), n, 0.0f);
        }
    }
};

// 86. poly.audio_out
class PolyAudioOutNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "poly.audio_out"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"inL", SignalType::Audio, false},
            {"inR", SignalType::Audio, false},
        };
        return kPorts;
    }
    void prepare(double, size_t) override {}
    void reset() noexcept override {}
    void setParameter(uint32_t, float) noexcept override {}
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView>) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        if (ctx.hostAudioOutLeft) {
            for (size_t i = 0; i < n; ++i)
                ctx.hostAudioOutLeft[i] = dsp::sanitizeSample(inputs[0].audioOrCv[i]);
        }
        if (ctx.hostAudioOutRight) {
            for (size_t i = 0; i < n; ++i)
                ctx.hostAudioOutRight[i] = dsp::sanitizeSample(inputs[1].audioOrCv[i]);
        }
    }
};

// 87. poly.voice_info
class PolyVoiceInfoNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "poly.voice_info"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"pitchCv", SignalType::CV, true},
            {"velCv", SignalType::CV, true},
            {"gateCv", SignalType::CV, true},
            {"voiceIdxCv", SignalType::CV, true},
            {"randomCv", SignalType::CV, true},
            {"bendModCv", SignalType::CV, true},
            {"slideCv", SignalType::CV, true},
            {"exprBrightCv", SignalType::CV, true},
            {"exprVolCv", SignalType::CV, true},
            {"exprPanCv", SignalType::CV, true},
            {"exprVibCv", SignalType::CV, true},
        };
        return kPorts;
    }
    void prepare(double, size_t) override {}
    void reset() noexcept override {}
    void setParameter(uint32_t, float) noexcept override {}
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView>, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        const float idxNorm = static_cast<float>(ctx.voiceIndex) / static_cast<float>(std::max<size_t>(1, kMaxPolyVoices - 1));
        const float vRand = static_cast<float>((ctx.voiceIndex * 2654435761u) & 0xFFFFu) / 32768.0f - 1.0f;
        std::fill_n(outputs[0].audioOrCv.data(), n, ctx.voicePitchCv + ctx.voicePitchBendCv);
        std::fill_n(outputs[1].audioOrCv.data(), n, ctx.voiceVelocity);
        std::fill_n(outputs[2].audioOrCv.data(), n, ctx.voiceGate);
        if (ctx.voiceTriggerDip && n > 1 && ctx.voiceGate > 0.5f)
            outputs[2].audioOrCv[0] = 0.0f;
        std::fill_n(outputs[3].audioOrCv.data(), n, idxNorm);
        std::fill_n(outputs[4].audioOrCv.data(), n, vRand);
        std::fill_n(outputs[5].audioOrCv.data(), n, ctx.voiceAftertouch);
        std::fill_n(outputs[6].audioOrCv.data(), n, ctx.voiceSlide);
        if (outputs.size() > 7 && outputs[7].audioOrCv.size() >= n)
            std::fill_n(outputs[7].audioOrCv.data(), n, ctx.voiceExprBrightness);
        if (outputs.size() > 8 && outputs[8].audioOrCv.size() >= n)
            std::fill_n(outputs[8].audioOrCv.data(), n, ctx.voiceExprVolume);
        if (outputs.size() > 9 && outputs[9].audioOrCv.size() >= n)
            std::fill_n(outputs[9].audioOrCv.data(), n, ctx.voiceExprPan);
        if (outputs.size() > 10 && outputs[10].audioOrCv.size() >= n)
            std::fill_n(outputs[10].audioOrCv.data(), n, ctx.voiceExprVibrato);
    }
};

// 88. midi.mpe_split
class MpeSplitNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "midi.mpe_split"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"midiIn", SignalType::Midi, false},
            {"slideCv", SignalType::CV, true},
            {"pressCv", SignalType::CV, true},
            {"bendCv", SignalType::CV, true},
        };
        return kPorts;
    }
    void prepare(double, size_t) override { reset(); }
    void reset() noexcept override { slide_ = 0.5f; press_ = 0.0f; bend_ = 0.0f; }
    void setParameter(uint32_t, float) noexcept override {}
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        const size_t mCount = (inputs[0].midiCount != nullptr) ? *inputs[0].midiCount : 0;
        for (size_t i = 0; i < mCount; ++i) {
            const auto& ev = inputs[0].midiEvents[i];
            const uint8_t kind = ev.status & 0xF0u;
            if (kind == 0xB0u && ev.data1 == 74) slide_ = static_cast<float>(ev.data2) / 127.0f;
            else if (kind == 0xD0u) press_ = static_cast<float>(ev.data1) / 127.0f;
            else if (kind == 0xE0u) {
                const int raw14 = (static_cast<int>(ev.data2) << 7) | static_cast<int>(ev.data1);
                bend_ = static_cast<float>(raw14 - 8192) / 8192.0f;
            }
        }
        std::fill_n(outputs[0].audioOrCv.data(), n, slide_);
        std::fill_n(outputs[1].audioOrCv.data(), n, press_);
        std::fill_n(outputs[2].audioOrCv.data(), n, bend_);
    }

private:
    float slide_ = 0.5f, press_ = 0.0f, bend_ = 0.0f;
};

// 89. midi.pitch_bend
class MidiPitchBendNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "midi.pitch_bend"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"midiIn", SignalType::Midi, false},
            {"bendCv", SignalType::CV, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"rangeSemis", "Range", 1.0f, 24.0f, 2.0f, 1.0f, "st"},
        };
        return kParams;
    }
    void prepare(double, size_t) override { bend_ = 0.0f; }
    void reset() noexcept override { bend_ = 0.0f; }
    void setParameter(uint32_t idx, float value) noexcept override
    {
        if (idx == 0) rangeSemis_.store(std::clamp(value, 1.0f, 48.0f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        const size_t mCount = (inputs[0].midiCount != nullptr) ? *inputs[0].midiCount : 0;
        for (size_t i = 0; i < mCount; ++i) {
            const auto& ev = inputs[0].midiEvents[i];
            if ((ev.status & 0xF0u) == 0xE0u) {
                const int raw14 = (static_cast<int>(ev.data2) << 7) | static_cast<int>(ev.data1);
                bend_ = static_cast<float>(raw14 - 8192) / 8192.0f;
            }
        }
        const float octVal = bend_ * (rangeSemis_.load(std::memory_order_relaxed) / 12.0f);
        std::fill_n(outputs[0].audioOrCv.data(), n, octVal);
    }

private:
    float bend_ = 0.0f;
    std::atomic<float> rangeSemis_{2.0f};
};

// 90. midi.aftertouch
class MidiAftertouchNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "midi.aftertouch"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"midiIn", SignalType::Midi, false},
            {"atCv", SignalType::CV, true},
        };
        return kPorts;
    }
    void prepare(double sampleRate, size_t) override { smoother_.prepare(sampleRate, 10.0f); smoother_.reset(0.0f); }
    void reset() noexcept override { smoother_.reset(0.0f); }
    void setParameter(uint32_t, float) noexcept override {}
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        const size_t mCount = (inputs[0].midiCount != nullptr) ? *inputs[0].midiCount : 0;
        for (size_t i = 0; i < mCount; ++i) {
            const auto& ev = inputs[0].midiEvents[i];
            const uint8_t kind = ev.status & 0xF0u;
            if (kind == 0xD0u) smoother_.setTarget(static_cast<float>(ev.data1) / 127.0f);
            else if (kind == 0xA0u) smoother_.setTarget(static_cast<float>(ev.data2) / 127.0f);
        }
        for (size_t i = 0; i < n; ++i) outputs[0].audioOrCv[i] = smoother_.next();
    }

private:
    dsp::OnePoleSmoother smoother_;
};

// 91. midi.note_counter
class MidiNoteCounterNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "midi.note_counter"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"midiIn", SignalType::Midi, false},
            {"densityCv", SignalType::CV, true},
        };
        return kPorts;
    }
    void prepare(double, size_t) override { reset(); }
    void reset() noexcept override { notes_.fill(false); count_ = 0; }
    void setParameter(uint32_t, float) noexcept override {}
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        const size_t mCount = (inputs[0].midiCount != nullptr) ? *inputs[0].midiCount : 0;
        for (size_t i = 0; i < mCount; ++i) {
            const auto& ev = inputs[0].midiEvents[i];
            const uint8_t kind = ev.status & 0xF0u;
            if (kind == 0x90u && ev.data2 > 0) {
                if (!notes_[ev.data1]) { notes_[ev.data1] = true; ++count_; }
            } else if (kind == 0x80u || (kind == 0x90u && ev.data2 == 0)) {
                if (notes_[ev.data1]) { notes_[ev.data1] = false; --count_; }
            }
        }
        std::fill_n(outputs[0].audioOrCv.data(), n, std::clamp(static_cast<float>(count_) / 16.0f, 0.0f, 1.0f));
    }

private:
    std::array<bool, 128> notes_{};
    int count_ = 0;
};

// 92. fx.ping_pong_delay
class PingPongDelayNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "fx.ping_pong_delay"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"inL", SignalType::Audio, false},
            {"inR", SignalType::Audio, false},
            {"outL", SignalType::Audio, true},
            {"outR", SignalType::Audio, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"timeMs", "Time", 10.0f, 1500.0f, 280.0f, 0.4f, "ms"},
            {"feedback", "Feedback", 0.0f, 0.92f, 0.48f, 1.0f, ""},
            {"mix", "Mix", 0.0f, 1.0f, 0.35f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double sampleRate, size_t) override
    {
        sampleRate_ = std::max(1.0, sampleRate);
        const size_t cap = static_cast<size_t>(sampleRate_ * 1.6);
        delL_.prepare(cap); delR_.prepare(cap);
    }
    void reset() noexcept override { delL_.reset(); delR_.reset(); }
    void setParameter(uint32_t idx, float value) noexcept override
    {
        if (idx == 0) timeMs_.store(std::clamp(value, 10.0f, 1500.0f), std::memory_order_relaxed);
        if (idx == 1) fb_.store(std::clamp(value, 0.0f, 0.94f), std::memory_order_relaxed);
        if (idx == 2) mix_.store(std::clamp(value, 0.0f, 1.0f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const float dSamp = timeMs_.load(std::memory_order_relaxed) * 0.001f * static_cast<float>(sampleRate_);
        const float fb = fb_.load(std::memory_order_relaxed);
        const float mix = mix_.load(std::memory_order_relaxed);
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        for (size_t i = 0; i < n; ++i) {
            const float inL = inputs[0].audioOrCv[i];
            const float inR = inputs[1].audioOrCv[i];
            const float mono = 0.5f * (inL + inR);
            const float wL = delL_.readLinear(dSamp);
            const float wR = delR_.readLinear(dSamp);
            delL_.push(dsp::sanitizeSample(mono + wR * fb));
            delR_.push(dsp::sanitizeSample(wL * fb));
            outputs[0].audioOrCv[i] = inL * (1.0f - mix) + wL * mix;
            outputs[1].audioOrCv[i] = inR * (1.0f - mix) + wR * mix;
        }
    }

private:
    double sampleRate_ = 48000.0;
    dsp::DelayLine delL_, delR_;
    std::atomic<float> timeMs_{280.0f}, fb_{0.48f}, mix_{0.35f};
};

// 93. fx.comb_chorus (6-voice ensemble chorus)
class EnsembleChorusNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "fx.comb_chorus"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"in", SignalType::Audio, false},
            {"outL", SignalType::Audio, true},
            {"outR", SignalType::Audio, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"rateHz", "Rate", 0.1f, 5.0f, 0.55f, 0.5f, "Hz"},
            {"mix", "Mix", 0.0f, 1.0f, 0.55f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double sampleRate, size_t) override
    {
        sampleRate_ = std::max(1.0, sampleRate);
        line_.prepare(static_cast<size_t>(sampleRate_ * 0.08));
        phase_ = 0.0;
    }
    void reset() noexcept override { line_.reset(); phase_ = 0.0; }
    void setParameter(uint32_t idx, float value) noexcept override
    {
        if (idx == 0) rate_.store(std::clamp(value, 0.05f, 8.0f), std::memory_order_relaxed);
        if (idx == 1) mix_.store(std::clamp(value, 0.0f, 1.0f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const double dt = static_cast<double>(rate_.load(std::memory_order_relaxed)) / sampleRate_;
        const float mix = mix_.load(std::memory_order_relaxed);
        const float srMs = static_cast<float>(sampleRate_ * 0.001);
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        for (size_t i = 0; i < n; ++i) {
            const float x = inputs[0].audioOrCv[i];
            line_.push(x);
            float wL = 0.0f, wR = 0.0f;
            for (int t = 0; t < 3; ++t) {
                const float ph = static_cast<float>(phase_) + static_cast<float>(t) * 0.3333f;
                const float modL = 0.5f + 0.5f * std::sin(ph * dsp::kTwoPi);
                const float modR = 0.5f + 0.5f * std::cos(ph * dsp::kTwoPi);
                wL += line_.readLinear((8.0f + modL * 7.0f) * srMs);
                wR += line_.readLinear((9.5f + modR * 7.0f) * srMs);
            }
            outputs[0].audioOrCv[i] = x * (1.0f - mix) + (wL * 0.33f) * mix;
            outputs[1].audioOrCv[i] = x * (1.0f - mix) + (wR * 0.33f) * mix;
            phase_ += dt; if (phase_ >= 1.0) phase_ -= 1.0;
        }
    }

private:
    double sampleRate_ = 48000.0, phase_ = 0.0;
    dsp::DelayLine line_;
    std::atomic<float> rate_{0.55f}, mix_{0.55f};
};

// 94. mod.poly_lfo (4-phase quadrature LFO)
class QuadLfoNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "mod.poly_lfo"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"out0", SignalType::CV, true},
            {"out90", SignalType::CV, true},
            {"out180", SignalType::CV, true},
            {"out270", SignalType::CV, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"rateHz", "Rate", 0.05f, 20.0f, 1.0f, 0.4f, "Hz"},
            {"depth", "Depth", 0.0f, 1.0f, 1.0f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double sampleRate, size_t) override { invSr_ = 1.0 / std::max(1.0, sampleRate); }
    void reset() noexcept override { phase_ = 0.0; }
    void setParameter(uint32_t idx, float value) noexcept override
    {
        if (idx == 0) rate_.store(std::clamp(value, 0.01f, 50.0f), std::memory_order_relaxed);
        if (idx == 1) depth_.store(std::clamp(value, 0.0f, 1.0f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView>, std::span<PortView> outputs) noexcept override
    {
        const double dt = static_cast<double>(rate_.load(std::memory_order_relaxed)) * invSr_;
        const float dep = depth_.load(std::memory_order_relaxed);
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        for (size_t i = 0; i < n; ++i) {
            const float rad = static_cast<float>(phase_ * dsp::kTwoPi);
            const float s = std::sin(rad) * dep;
            const float c = std::cos(rad) * dep;
            outputs[0].audioOrCv[i] = s;
            outputs[1].audioOrCv[i] = c;
            outputs[2].audioOrCv[i] = -s;
            outputs[3].audioOrCv[i] = -c;
            phase_ += dt; if (phase_ >= 1.0) phase_ -= 1.0;
        }
    }

private:
    double invSr_ = 1.0 / 48000.0, phase_ = 0.0;
    std::atomic<float> rate_{1.0f}, depth_{1.0f};
};

// 95. util.stereo_split_merge (Mid/Side encoder/decoder matrix)
class StereoMatrixNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "util.stereo_split_merge"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"inA", SignalType::Audio, false},
            {"inB", SignalType::Audio, false},
            {"outSum", SignalType::Audio, true},
            {"outDiff", SignalType::Audio, true},
        };
        return kPorts;
    }
    void prepare(double, size_t) override {}
    void reset() noexcept override {}
    void setParameter(uint32_t, float) noexcept override {}
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        for (size_t i = 0; i < n; ++i) {
            const float a = inputs[0].audioOrCv[i];
            const float b = inputs[1].audioOrCv[i];
            outputs[0].audioOrCv[i] = 0.5f * (a + b);
            outputs[1].audioOrCv[i] = 0.5f * (a - b);
        }
    }
};

} // namespace

void register_core_poly_container(NodeRegistry& r) { r.registerType<PolyContainerNode>("Poly Container (16v)", "Polyphony"); }
void register_core_macro_group(NodeRegistry& r) { r.registerType<MacroGroupNode>("Macro Group", "Polyphony"); }
void register_poly_midi_in(NodeRegistry& r) { r.registerType<PolyMidiInNode>("Subgraph MIDI In", "Polyphony"); }
void register_poly_audio_in(NodeRegistry& r) { r.registerType<PolyAudioInNode>("Subgraph Audio In", "Polyphony"); }
void register_poly_cv_in(NodeRegistry& r) { r.registerType<PolyCvInNode>("Subgraph CV In", "Polyphony"); }
void register_poly_audio_out(NodeRegistry& r) { r.registerType<PolyAudioOutNode>("Subgraph Audio Out", "Polyphony"); }
void register_poly_voice_info(NodeRegistry& r) { r.registerType<PolyVoiceInfoNode>("Poly Voice Info", "Polyphony"); }
void register_midi_mpe_split(NodeRegistry& r) { r.registerType<MpeSplitNode>("MPE Expression Split", "MIDI"); }
void register_midi_pitch_bend(NodeRegistry& r) { r.registerType<MidiPitchBendNode>("MIDI Pitch Bend", "MIDI"); }
void register_midi_aftertouch(NodeRegistry& r) { r.registerType<MidiAftertouchNode>("MIDI Aftertouch", "MIDI"); }
void register_midi_note_counter(NodeRegistry& r) { r.registerType<MidiNoteCounterNode>("MIDI Note Density", "MIDI"); }
void register_fx_ping_pong_delay(NodeRegistry& r) { r.registerType<PingPongDelayNode>("Ping-Pong Delay", "Effects"); }
void register_fx_comb_chorus(NodeRegistry& r) { r.registerType<EnsembleChorusNode>("6-Voice Ensemble Chorus", "Effects"); }
void register_mod_poly_lfo(NodeRegistry& r) { r.registerType<QuadLfoNode>("Quadrature 4-Phase LFO", "Modulation"); }
void register_util_stereo_split_merge(NodeRegistry& r) { r.registerType<StereoMatrixNode>("Mid-Side Matrix", "Utility"); }

void registerPolyNodes(NodeRegistry& registry)
{
    register_core_poly_container(registry);
    register_core_macro_group(registry);
    register_poly_midi_in(registry);
    register_poly_audio_in(registry);
    register_poly_cv_in(registry);
    register_poly_audio_out(registry);
    register_poly_voice_info(registry);
    register_midi_mpe_split(registry);
    register_midi_pitch_bend(registry);
    register_midi_aftertouch(registry);
    register_midi_note_counter(registry);
    register_fx_ping_pong_delay(registry);
    register_fx_comb_chorus(registry);
    register_mod_poly_lfo(registry);
    register_util_stereo_split_merge(registry);
}

} // namespace plugit::nodes
