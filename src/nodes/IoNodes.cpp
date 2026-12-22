#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/SelectiveNodes.h"
#include "plugit/core/dsp/DspMath.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>

namespace plugit::nodes {
namespace {

using namespace plugit::core;

// 1. core.audio_in (Stereo + Multichannel 3..8)
class AudioInNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "core.audio_in"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"outL", SignalType::Audio, true},
            {"outR", SignalType::Audio, true},
            {"out3", SignalType::Audio, true},
            {"out4", SignalType::Audio, true},
            {"out5", SignalType::Audio, true},
            {"out6", SignalType::Audio, true},
            {"out7", SignalType::Audio, true},
            {"out8", SignalType::Audio, true},
        };
        return kPorts;
    }
    void prepare(double, size_t) override {}
    void reset() noexcept override {}
    void setParameter(uint32_t, float) noexcept override {}

    void processSubBlock(const ProcessContext& ctx, std::span<const PortView>, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        for (size_t ch = 0; ch < 8 && ch < outputs.size(); ++ch) {
            const float* src = ctx.hostAudioIn[ch];
            if (src == nullptr && ch == 0) src = ctx.hostAudioInLeft;
            if (src == nullptr && ch == 1) src = ctx.hostAudioInRight;
            if (src != nullptr)
                std::memcpy(outputs[ch].audioOrCv.data(), src, n * sizeof(float));
            else
                std::fill_n(outputs[ch].audioOrCv.data(), n, 0.0f);
        }
    }
};

// 2. core.audio_out (Stereo + Multichannel 3..8)
class AudioOutNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "core.audio_out"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"inL", SignalType::Audio, false},
            {"inR", SignalType::Audio, false},
            {"in3", SignalType::Audio, false},
            {"in4", SignalType::Audio, false},
            {"in5", SignalType::Audio, false},
            {"in6", SignalType::Audio, false},
            {"in7", SignalType::Audio, false},
            {"in8", SignalType::Audio, false},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"gain", "Master Gain", 0.0f, 2.0f, 0.85f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double sampleRate, size_t) override
    {
        gainSmoother_.prepare(sampleRate, 5.0f);
        gainSmoother_.reset(gain_.load(std::memory_order_relaxed));
    }
    void reset() noexcept override
    {
        gainSmoother_.reset(gain_.load(std::memory_order_relaxed));
    }
    void setParameter(uint32_t idx, float value) noexcept override
    {
        if (idx == 0)
            gain_.store(std::clamp(value, 0.0f, 2.0f), std::memory_order_relaxed);
    }

    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView>) noexcept override
    {
        gainSmoother_.setTarget(gain_.load(std::memory_order_relaxed));
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        bool anyOut = (ctx.hostAudioOutLeft != nullptr || ctx.hostAudioOutRight != nullptr);
        for (size_t ch = 0; !anyOut && ch < 8; ++ch)
            anyOut = (ctx.hostAudioOut[ch] != nullptr);
        if (!anyOut) {
            for (size_t i = 0; i < n; ++i)
                (void)gainSmoother_.next();
            return;
        }
        for (size_t i = 0; i < n; ++i) {
            const float g = gainSmoother_.next();
            for (size_t ch = 0; ch < 8 && ch < inputs.size(); ++ch) {
                float* dst = ctx.hostAudioOut[ch];
                if (dst == nullptr && ch == 0) dst = ctx.hostAudioOutLeft;
                if (dst == nullptr && ch == 1) dst = ctx.hostAudioOutRight;
                if (dst == nullptr) continue;
                const float sample = (!inputs[ch].audioOrCv.empty()) ? inputs[ch].audioOrCv[i] : 0.0f;
                dst[i] = std::clamp(dsp::sanitizeSample(sample * g), -1.0f, 1.0f);
            }
        }
    }

private:
    std::atomic<float> gain_{0.85f};
    dsp::OnePoleSmoother gainSmoother_;
};

// 3. core.midi_in
class MidiInNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "core.midi_in"; }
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
        const size_t count = std::min(ctx.hostMidiIn.size(), outputs[0].midiEvents.size());
        for (size_t i = 0; i < count; ++i)
            outputs[0].midiEvents[i] = ctx.hostMidiIn[i];
        *outputs[0].midiCount = count;
    }
};

// 3b. core.midi_out — Route Plugit MIDI events out to DAW host MIDI bus (DAW Integration)
class MidiOutNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "core.midi_out"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {{"midiIn", SignalType::Midi, false}};
        return kPorts;
    }
    void prepare(double, size_t) override {}
    void reset() noexcept override {}
    void setParameter(uint32_t, float) noexcept override {}

    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView>) noexcept override
    {
        if (ctx.hostMidiOutBuffer == nullptr || ctx.hostMidiOutCount == nullptr || inputs.empty() || inputs[0].midiCount == nullptr)
            return;
        const size_t inCount = std::min(*inputs[0].midiCount, inputs[0].midiEvents.size());
        for (size_t i = 0; i < inCount; ++i) {
            if (*ctx.hostMidiOutCount >= ctx.hostMidiOutCapacity)
                break;
            ctx.hostMidiOutBuffer[(*ctx.hostMidiOutCount)++] = inputs[0].midiEvents[i];
        }
    }
};

// 4. core.transport
class TransportNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "core.transport"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"bpmCv", SignalType::CV, true},
            {"playingGate", SignalType::CV, true},
            {"beatPhase", SignalType::CV, true},
            {"barBang", SignalType::Data, true},
        };
        return kPorts;
    }
    void prepare(double, size_t) override { lastBar_ = -1; }
    void reset() noexcept override { lastBar_ = -1; }
    void setParameter(uint32_t, float) noexcept override {}

    void processSubBlock(const ProcessContext& ctx, std::span<const PortView>, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        const float bpmNorm = static_cast<float>(std::clamp(ctx.bpm / 240.0, 0.0, 2.0));
        const float gate = ctx.isPlaying ? 1.0f : 0.0f;
        const double sr = std::max(1.0, ctx.sampleRate);
        const double beatsPerSample = std::max(1.0, ctx.bpm) / (60.0 * sr);

        size_t dataIdx = 0;
        for (size_t i = 0; i < n; ++i) {
            outputs[0].audioOrCv[i] = bpmNorm;
            outputs[1].audioOrCv[i] = gate;

            const double beatPos = static_cast<double>(ctx.samplePosition + i) * beatsPerSample;
            const double fracBeat = beatPos - std::floor(beatPos);
            outputs[2].audioOrCv[i] = static_cast<float>(fracBeat);

            if (ctx.isPlaying) {
                const int64_t bar = static_cast<int64_t>(beatPos / 4.0);
                if (bar != lastBar_ && dataIdx < outputs[3].dataEvents.size()) {
                    lastBar_ = bar;
                    outputs[3].dataEvents[dataIdx++] = DataAtom{DataAtom::Kind::Bang, 1.0, static_cast<uint32_t>(i)};
                }
            }
        }
        *outputs[3].dataCount = dataIdx;
    }

private:
    int64_t lastBar_ = -1;
};

// 6. core.surround_in (16-ch Surround / Dolby Atmos 7.1.4 / 3rd-Order Ambisonics)
class SurroundInNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "core.surround_in"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"ch1",  SignalType::Audio, true}, {"ch2",  SignalType::Audio, true},
            {"ch3",  SignalType::Audio, true}, {"ch4",  SignalType::Audio, true},
            {"ch5",  SignalType::Audio, true}, {"ch6",  SignalType::Audio, true},
            {"ch7",  SignalType::Audio, true}, {"ch8",  SignalType::Audio, true},
            {"ch9",  SignalType::Audio, true}, {"ch10", SignalType::Audio, true},
            {"ch11", SignalType::Audio, true}, {"ch12", SignalType::Audio, true},
            {"ch13", SignalType::Audio, true}, {"ch14", SignalType::Audio, true},
            {"ch15", SignalType::Audio, true}, {"ch16", SignalType::Audio, true},
        };
        return kPorts;
    }
    void prepare(double, size_t) override {}
    void reset() noexcept override {}
    void setParameter(uint32_t, float) noexcept override {}

    void processSubBlock(const ProcessContext& ctx, std::span<const PortView>, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        for (size_t ch = 0; ch < kMaxMainAudioChannels && ch < outputs.size(); ++ch) {
            const float* src = ctx.hostAudioIn[ch];
            if (src == nullptr && ch == 0) src = ctx.hostAudioInLeft;
            if (src == nullptr && ch == 1) src = ctx.hostAudioInRight;
            if (src != nullptr && !outputs[ch].audioOrCv.empty())
                std::memcpy(outputs[ch].audioOrCv.data(), src, n * sizeof(float));
            else if (!outputs[ch].audioOrCv.empty())
                std::fill_n(outputs[ch].audioOrCv.data(), n, 0.0f);
        }
    }
};

// 7. core.surround_out (16-ch Surround / Dolby Atmos 7.1.4 / 3rd-Order Ambisonics)
class SurroundOutNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "core.surround_out"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"ch1",  SignalType::Audio, false}, {"ch2",  SignalType::Audio, false},
            {"ch3",  SignalType::Audio, false}, {"ch4",  SignalType::Audio, false},
            {"ch5",  SignalType::Audio, false}, {"ch6",  SignalType::Audio, false},
            {"ch7",  SignalType::Audio, false}, {"ch8",  SignalType::Audio, false},
            {"ch9",  SignalType::Audio, false}, {"ch10", SignalType::Audio, false},
            {"ch11", SignalType::Audio, false}, {"ch12", SignalType::Audio, false},
            {"ch13", SignalType::Audio, false}, {"ch14", SignalType::Audio, false},
            {"ch15", SignalType::Audio, false}, {"ch16", SignalType::Audio, false},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"gain", "Master Gain", 0.0f, 2.0f, 0.85f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double sampleRate, size_t) override
    {
        gainSmoother_.prepare(sampleRate, 5.0f);
        gainSmoother_.reset(gain_.load(std::memory_order_relaxed));
    }
    void reset() noexcept override { gainSmoother_.reset(gain_.load(std::memory_order_relaxed)); }
    void setParameter(uint32_t idx, float value) noexcept override
    {
        if (idx == 0)
            gain_.store(std::clamp(value, 0.0f, 2.0f), std::memory_order_relaxed);
    }

    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView>) noexcept override
    {
        gainSmoother_.setTarget(gain_.load(std::memory_order_relaxed));
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        bool anyOut = (ctx.hostAudioOutLeft != nullptr || ctx.hostAudioOutRight != nullptr);
        for (size_t ch = 0; !anyOut && ch < kMaxMainAudioChannels; ++ch)
            anyOut = (ctx.hostAudioOut[ch] != nullptr);
        if (!anyOut) {
            for (size_t i = 0; i < n; ++i)
                (void)gainSmoother_.next();
            return;
        }
        for (size_t i = 0; i < n; ++i) {
            const float g = gainSmoother_.next();
            for (size_t ch = 0; ch < kMaxMainAudioChannels && ch < inputs.size(); ++ch) {
                float* dst = ctx.hostAudioOut[ch];
                if (dst == nullptr && ch == 0) dst = ctx.hostAudioOutLeft;
                if (dst == nullptr && ch == 1) dst = ctx.hostAudioOutRight;
                if (dst == nullptr) continue;
                const float sample = (!inputs[ch].audioOrCv.empty()) ? inputs[ch].audioOrCv[i] : 0.0f;
                dst[i] = std::clamp(dsp::sanitizeSample(sample * g), -1.0f, 1.0f);
            }
        }
    }

private:
    std::atomic<float> gain_{0.85f};
    dsp::OnePoleSmoother gainSmoother_;
};

} // namespace

void register_core_audio_in(NodeRegistry& r) { r.registerType<AudioInNode>("Audio In", "I/O"); }
void register_core_audio_out(NodeRegistry& r) { r.registerType<AudioOutNode>("Audio Out", "I/O"); }
void register_core_surround_in(NodeRegistry& r) { r.registerType<SurroundInNode>("Surround / Atmos In (16ch)", "I/O"); }
void register_core_surround_out(NodeRegistry& r) { r.registerType<SurroundOutNode>("Surround / Atmos Out (16ch)", "I/O"); }
void register_core_midi_in(NodeRegistry& r) { r.registerType<MidiInNode>("MIDI In", "I/O"); }
void register_core_midi_out(NodeRegistry& r) { r.registerType<MidiOutNode>("MIDI Out", "I/O"); }
void register_core_transport(NodeRegistry& r) { r.registerType<TransportNode>("Host Transport", "I/O"); }

void registerIoNodes(NodeRegistry& registry)
{
    register_core_audio_in(registry);
    register_core_audio_out(registry);
    register_core_surround_in(registry);
    register_core_surround_out(registry);
    register_core_midi_in(registry);
    register_core_midi_out(registry);
    register_core_transport(registry);
}

} // namespace plugit::nodes
