#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/SelectiveNodes.h"
#include "plugit/core/dsp/DspMath.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>

namespace plugit::nodes {
namespace {

using namespace plugit::core;

// 32. midi.note_to_cv
class MidiNoteToCvNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "midi.note_to_cv"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"midiIn", SignalType::Midi, false},
            {"pitchCv", SignalType::CV, true},
            {"velCv", SignalType::CV, true},
            {"gateCv", SignalType::CV, true},
            {"retrigData", SignalType::Data, true},
        };
        return kPorts;
    }
    void prepare(double, size_t) override { reset(); }
    void reset() noexcept override { activeNote_ = -1; pitchCv_ = 0.0f; velCv_ = 0.0f; gate_ = 0.0f; prevGateOut_ = 0.0f; }
    void setParameter(uint32_t, float) noexcept override {}

    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        const size_t mCount = (inputs[0].midiCount != nullptr) ? *inputs[0].midiCount : 0;
        size_t evCursor = 0;
        size_t dataOutCount = 0;

        for (size_t i = 0; i < n; ++i) {
            bool noteOnTriggered = false;
            while (evCursor < mCount && inputs[0].midiEvents[evCursor].sampleOffset <= i) {
                const auto& ev = inputs[0].midiEvents[evCursor++];
                const uint8_t kind = ev.status & 0xF0u;
                if (kind == 0x90u && ev.data2 > 0) {
                    activeNote_ = static_cast<int>(ev.data1);
                    pitchCv_ = static_cast<float>(activeNote_ - 60) / 12.0f;
                    velCv_ = static_cast<float>(ev.data2) / 127.0f;
                    gate_ = 1.0f;
                    noteOnTriggered = true;
                    if (dataOutCount < outputs[3].dataEvents.size()) {
                        outputs[3].dataEvents[dataOutCount++] = DataAtom{DataAtom::Kind::Bang, 1.0, static_cast<uint32_t>(i)};
                    }
                } else if (kind == 0x80u || (kind == 0x90u && ev.data2 == 0)) {
                    if (static_cast<int>(ev.data1) == activeNote_) {
                        gate_ = 0.0f;
                        activeNote_ = -1;
                    }
                }
            }
            // Emit a 1-sample low pulse if a new Note-On arrived while gate was still high
            // (e.g. rapid glissando across keyboard or legato notes), so edge-triggered
            // waveguide/percussion nodes reliably re-excite without losing sustain.
            const float gateOut = (noteOnTriggered && prevGateOut_ > 0.5f) ? 0.0f : gate_;
            prevGateOut_ = gateOut;
            outputs[0].audioOrCv[i] = pitchCv_;
            outputs[1].audioOrCv[i] = velCv_;
            outputs[2].audioOrCv[i] = gateOut;
        }
        *outputs[3].dataCount = dataOutCount;
    }

private:
    int activeNote_ = -1;
    float pitchCv_ = 0.0f;
    float velCv_ = 0.0f;
    float gate_ = 0.0f;
    float prevGateOut_ = 0.0f;
};

// 33. midi.transpose
class MidiTransposeNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "midi.transpose"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"midiIn", SignalType::Midi, false},
            {"midiOut", SignalType::Midi, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"semitones", "Semitones", -48.0f, 48.0f, 0.0f, 1.0f, "st"},
        };
        return kParams;
    }
    void prepare(double, size_t) override {}
    void reset() noexcept override {}
    void setParameter(uint32_t idx, float value) noexcept override
    {
        if (idx == 0) semi_.store(static_cast<int>(std::round(std::clamp(value, -48.0f, 48.0f))), std::memory_order_relaxed);
    }

    void processSubBlock(const ProcessContext&, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const int shift = semi_.load(std::memory_order_relaxed);
        const size_t n = (inputs[0].midiCount != nullptr) ? std::min(*inputs[0].midiCount, outputs[0].midiEvents.size()) : 0;
        for (size_t i = 0; i < n; ++i) {
            MidiEvent ev = inputs[0].midiEvents[i];
            const uint8_t kind = ev.status & 0xF0u;
            if (kind == 0x90u || kind == 0x80u || kind == 0xA0u) {
                const int shifted = std::clamp(static_cast<int>(ev.data1) + shift, 0, 127);
                ev.data1 = static_cast<uint8_t>(shifted);
            }
            outputs[0].midiEvents[i] = ev;
        }
        *outputs[0].midiCount = n;
    }

private:
    std::atomic<int> semi_{0};
};

// 34. midi.arp (clock-synced arpeggiator over held notes)
class MidiArpNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "midi.arp"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"midiIn", SignalType::Midi, false},
            {"midiOut", SignalType::Midi, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"rateHz", "Step Rate", 0.5f, 30.0f, 6.0f, 0.5f, "Hz"},
            {"mode", "Mode", 0.0f, 2.0f, 0.0f, 1.0f, ""}, // 0=Up, 1=Down, 2=Random
        };
        return kParams;
    }
    void prepare(double sampleRate, size_t) override { sampleRate_ = std::max(1.0, sampleRate); reset(); }
    void reset() noexcept override
    {
        heldNotes_.fill(false);
        heldCount_ = 0;
        lastPlayedNote_ = -1;
        stepCursor_ = 0;
        phase_ = 0.0;
    }
    void setParameter(uint32_t idx, float value) noexcept override
    {
        if (idx == 0) rateHz_.store(std::clamp(value, 0.5f, 40.0f), std::memory_order_relaxed);
        if (idx == 1) mode_.store(static_cast<int>(std::clamp(value, 0.0f, 2.0f)), std::memory_order_relaxed);
    }

    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        const size_t inCount = (inputs[0].midiCount != nullptr) ? *inputs[0].midiCount : 0;
        size_t inIdx = 0;
        size_t outIdx = 0;
        const double dt = static_cast<double>(rateHz_.load(std::memory_order_relaxed)) / sampleRate_;
        const int mode = mode_.load(std::memory_order_relaxed);

        auto emit = [&](uint8_t st, uint8_t d1, uint8_t d2, uint32_t off) {
            if (outIdx < outputs[0].midiEvents.size())
                outputs[0].midiEvents[outIdx++] = MidiEvent{st, d1, d2, off};
        };

        for (size_t i = 0; i < n; ++i) {
            while (inIdx < inCount && inputs[0].midiEvents[inIdx].sampleOffset <= i) {
                const auto& ev = inputs[0].midiEvents[inIdx++];
                const uint8_t kind = ev.status & 0xF0u;
                if (kind == 0x90u && ev.data2 > 0) {
                    if (!heldNotes_[ev.data1]) { heldNotes_[ev.data1] = true; ++heldCount_; }
                } else if (kind == 0x80u || (kind == 0x90u && ev.data2 == 0)) {
                    if (heldNotes_[ev.data1]) { heldNotes_[ev.data1] = false; --heldCount_; }
                    if (heldCount_ == 0 && lastPlayedNote_ >= 0) {
                        emit(0x80u, static_cast<uint8_t>(lastPlayedNote_), 0, static_cast<uint32_t>(i));
                        lastPlayedNote_ = -1;
                    }
                }
            }

            if (heldCount_ > 0) {
                const bool fire = (lastPlayedNote_ < 0 && phase_ == 0.0) || (phase_ >= 1.0);
                if (phase_ >= 1.0) phase_ -= 1.0;
                if (fire) {
                    if (lastPlayedNote_ >= 0) {
                        emit(0x80u, static_cast<uint8_t>(lastPlayedNote_), 0, static_cast<uint32_t>(i));
                    }
                    std::array<uint8_t, 16> active{};
                    size_t count = 0;
                    for (uint16_t k = 0; k < 128 && count < active.size(); ++k) {
                        if (heldNotes_[k]) active[count++] = static_cast<uint8_t>(k);
                    }
                    if (count > 0) {
                        size_t pick = 0;
                        if (mode == 0) pick = stepCursor_ % count;
                        else if (mode == 1) pick = (count - 1) - (stepCursor_ % count);
                        else pick = static_cast<size_t>(rng_.nextUnipolar() * static_cast<float>(count)) % count;
                        ++stepCursor_;
                        lastPlayedNote_ = static_cast<int>(active[pick]);
                        emit(0x90u, static_cast<uint8_t>(lastPlayedNote_), 100, static_cast<uint32_t>(i));
                    }
                }
                phase_ += dt;
            } else {
                phase_ = 0.0;
                stepCursor_ = 0;
            }
        }
        *outputs[0].midiCount = outIdx;
        lastStep_.store(static_cast<int>(stepCursor_), std::memory_order_relaxed);
        lastHeld_.store(static_cast<int>(heldCount_), std::memory_order_relaxed);
    }
    bool readVisualTelemetry(NodeVisualTelemetry& out) const noexcept override
    {
        out.stage = lastStep_.load(std::memory_order_relaxed);
        out.primaryValue = static_cast<float>(lastHeld_.load(std::memory_order_relaxed));
        return true;
    }

private:
    double sampleRate_ = 48000.0;
    std::array<bool, 128> heldNotes_{};
    size_t heldCount_ = 0;
    int lastPlayedNote_ = -1;
    size_t stepCursor_ = 0;
    double phase_ = 0.0;
    dsp::FastRng rng_;
    std::atomic<float> rateHz_{6.0f};
    std::atomic<int> mode_{0};
    std::atomic<int> lastStep_{0}, lastHeld_{0};
};

// 35. data.metro
class MetroNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "data.metro"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"enableCv", SignalType::CV, false},
            {"bangOut", SignalType::Data, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"rateHz", "Rate", 0.1f, 40.0f, 2.0f, 0.5f, "Hz"},
            {"enabled", "Enabled", 0.0f, 1.0f, 1.0f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double sampleRate, size_t) override { sampleRate_ = std::max(1.0, sampleRate); phase_ = 0.0; }
    void reset() noexcept override { phase_ = 0.0; }
    void setParameter(uint32_t idx, float value) noexcept override
    {
        if (idx == 0) rateHz_.store(std::clamp(value, 0.05f, 100.0f), std::memory_order_relaxed);
        if (idx == 1) enabled_.store(value >= 0.5f ? 1.0f : 0.0f, std::memory_order_relaxed);
    }

    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const bool enParam = enabled_.load(std::memory_order_relaxed) >= 0.5f;
        const double dt = static_cast<double>(rateHz_.load(std::memory_order_relaxed)) / sampleRate_;
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        size_t count = 0;

        for (size_t i = 0; i < n; ++i) {
            const bool active = enParam || (inputs[0].audioOrCv[i] >= 0.5f);
            if (!active) {
                phase_ = 0.0;
                continue;
            }
            if (phase_ == 0.0 || phase_ >= 1.0) {
                if (phase_ >= 1.0) phase_ -= 1.0;
                if (count < outputs[0].dataEvents.size()) {
                    outputs[0].dataEvents[count++] = DataAtom{DataAtom::Kind::Bang, 1.0, static_cast<uint32_t>(i)};
                }
            }
            phase_ += dt;
        }
        *outputs[0].dataCount = count;
    }

private:
    double sampleRate_ = 48000.0;
    double phase_ = 0.0;
    std::atomic<float> rateHz_{2.0f}, enabled_{1.0f};
};

} // namespace

void register_midi_note_to_cv(NodeRegistry& r) { r.registerType<MidiNoteToCvNode>("MIDI Note to CV", "MIDI"); }
void register_midi_transpose(NodeRegistry& r) { r.registerType<MidiTransposeNode>("MIDI Transpose", "MIDI"); }
void register_midi_arp(NodeRegistry& r) { r.registerType<MidiArpNode>("MIDI Arpeggiator", "MIDI"); }
void register_data_metro(NodeRegistry& r) { r.registerType<MetroNode>("Metronome", "Data"); }

void registerMidiDataNodes(NodeRegistry& registry)
{
    register_midi_note_to_cv(registry);
    register_midi_transpose(registry);
    register_midi_arp(registry);
    register_data_metro(registry);
}

} // namespace plugit::nodes
