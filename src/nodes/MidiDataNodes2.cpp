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

// 73. midi.chord
class MidiChordNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "midi.chord"; }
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
            {"shape", "Chord Shape", 0.0f, 3.0f, 0.0f, 1.0f, ""}, // Minor, Major, Power, Sus4
        };
        return kParams;
    }
    void prepare(double, size_t) override {}
    void reset() noexcept override {}
    void setParameter(uint32_t idx, float value) noexcept override
    {
        if (idx == 0) shape_.store(static_cast<int>(std::clamp(value, 0.0f, 3.0f)), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext&, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        static constexpr int kShapes[4][3] = {
            {0, 3, 7},
            {0, 4, 7},
            {0, 7, 12},
            {0, 5, 7},
        };
        const int shp = shape_.load(std::memory_order_relaxed);
        const size_t inCount = (inputs[0].midiCount != nullptr) ? *inputs[0].midiCount : 0;
        size_t outCount = 0;

        for (size_t i = 0; i < inCount; ++i) {
            const auto& ev = inputs[0].midiEvents[i];
            const uint8_t kind = ev.status & 0xF0u;
            if (kind == 0x90u || kind == 0x80u) {
                for (int interval : kShapes[shp]) {
                    if (outCount < outputs[0].midiEvents.size()) {
                        MidiEvent copy = ev;
                        copy.data1 = static_cast<uint8_t>(std::clamp(static_cast<int>(ev.data1) + interval, 0, 127));
                        outputs[0].midiEvents[outCount++] = copy;
                    }
                }
            } else if (outCount < outputs[0].midiEvents.size()) {
                outputs[0].midiEvents[outCount++] = ev;
            }
        }
        *outputs[0].midiCount = outCount;
    }

private:
    std::atomic<int> shape_{0};
};

// 74. midi.scale_filter
class MidiScaleFilterNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "midi.scale_filter"; }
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
            {"root", "Root (C..B)", 0.0f, 11.0f, 0.0f, 1.0f, ""},
            {"scale", "Scale", 0.0f, 2.0f, 0.0f, 1.0f, ""}, // Major, Natural Minor, Minor Pent
        };
        return kParams;
    }
    void prepare(double, size_t) override {}
    void reset() noexcept override {}
    void setParameter(uint32_t idx, float value) noexcept override
    {
        if (idx == 0) root_.store(static_cast<int>(std::clamp(std::round(value), 0.0f, 11.0f)), std::memory_order_relaxed);
        if (idx == 1) scale_.store(static_cast<int>(std::clamp(std::round(value), 0.0f, 2.0f)), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext&, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        static constexpr uint16_t kMasks[3] = {
            0b101010110101, // Major: 0,2,4,5,7,9,11
            0b010110101101, // NatMinor: 0,2,3,5,7,8,10
            0b010010101001, // MinPent: 0,3,5,7,10
        };
        const int root = root_.load(std::memory_order_relaxed);
        const uint16_t mask = kMasks[scale_.load(std::memory_order_relaxed)];
        const size_t inCount = (inputs[0].midiCount != nullptr) ? std::min(*inputs[0].midiCount, outputs[0].midiEvents.size()) : 0;

        for (size_t i = 0; i < inCount; ++i) {
            MidiEvent ev = inputs[0].midiEvents[i];
            const uint8_t kind = ev.status & 0xF0u;
            if (kind == 0x90u || kind == 0x80u) {
                int note = static_cast<int>(ev.data1);
                for (int offset = 0; offset < 12; ++offset) {
                    const int cand = note + offset;
                    const int pc = ((cand - root) % 12 + 12) % 12;
                    if ((mask & (1u << pc)) != 0) {
                        note = std::clamp(cand, 0, 127);
                        break;
                    }
                }
                ev.data1 = static_cast<uint8_t>(note);
            }
            outputs[0].midiEvents[i] = ev;
        }
        *outputs[0].midiCount = inCount;
    }

private:
    std::atomic<int> root_{0}, scale_{0};
};

// 75. midi.velocity_scale
class MidiVelocityScaleNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "midi.velocity_scale"; }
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
            {"minVel", "Min Vel", 1.0f, 127.0f, 20.0f, 1.0f, ""},
            {"maxVel", "Max Vel", 1.0f, 127.0f, 127.0f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double, size_t) override {}
    void reset() noexcept override {}
    void setParameter(uint32_t idx, float value) noexcept override
    {
        if (idx == 0) minV_.store(std::clamp(value, 1.0f, 127.0f), std::memory_order_relaxed);
        if (idx == 1) maxV_.store(std::clamp(value, 1.0f, 127.0f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext&, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const float lo = minV_.load(std::memory_order_relaxed);
        const float hi = std::max(lo, maxV_.load(std::memory_order_relaxed));
        const size_t n = (inputs[0].midiCount != nullptr) ? std::min(*inputs[0].midiCount, outputs[0].midiEvents.size()) : 0;
        for (size_t i = 0; i < n; ++i) {
            MidiEvent ev = inputs[0].midiEvents[i];
            if ((ev.status & 0xF0u) == 0x90u && ev.data2 > 0) {
                const float norm = static_cast<float>(ev.data2) / 127.0f;
                ev.data2 = static_cast<uint8_t>(std::clamp(std::round(lo + norm * (hi - lo)), 1.0f, 127.0f));
            }
            outputs[0].midiEvents[i] = ev;
        }
        *outputs[0].midiCount = n;
    }

private:
    std::atomic<float> minV_{20.0f}, maxV_{127.0f};
};

// 76. midi.note_filter
class MidiNoteFilterNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "midi.note_filter"; }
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
            {"lowNote", "Low Note", 0.0f, 127.0f, 24.0f, 1.0f, ""},
            {"highNote", "High Note", 0.0f, 127.0f, 96.0f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double, size_t) override {}
    void reset() noexcept override {}
    void setParameter(uint32_t idx, float value) noexcept override
    {
        if (idx == 0) low_.store(static_cast<int>(std::clamp(std::round(value), 0.0f, 127.0f)), std::memory_order_relaxed);
        if (idx == 1) high_.store(static_cast<int>(std::clamp(std::round(value), 0.0f, 127.0f)), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext&, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const int lo = low_.load(std::memory_order_relaxed);
        const int hi = high_.load(std::memory_order_relaxed);
        const size_t inCount = (inputs[0].midiCount != nullptr) ? *inputs[0].midiCount : 0;
        size_t outCount = 0;
        for (size_t i = 0; i < inCount && outCount < outputs[0].midiEvents.size(); ++i) {
            const auto& ev = inputs[0].midiEvents[i];
            const uint8_t kind = ev.status & 0xF0u;
            if (kind == 0x90u || kind == 0x80u) {
                if (static_cast<int>(ev.data1) >= lo && static_cast<int>(ev.data1) <= hi)
                    outputs[0].midiEvents[outCount++] = ev;
            } else {
                outputs[0].midiEvents[outCount++] = ev;
            }
        }
        *outputs[0].midiCount = outCount;
    }

private:
    std::atomic<int> low_{24}, high_{96};
};

// 77. midi.cc_to_cv
class MidiCcToCvNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "midi.cc_to_cv"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"midiIn", SignalType::Midi, false},
            {"cvOut", SignalType::CV, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"ccNumber", "CC Number", 0.0f, 127.0f, 1.0f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double sampleRate, size_t) override { smoother_.prepare(sampleRate, 8.0f); reset(); }
    void reset() noexcept override { smoother_.reset(0.0f); lastVal_ = 0.0f; }
    void setParameter(uint32_t idx, float value) noexcept override
    {
        if (idx == 0) ccNum_.store(static_cast<int>(std::clamp(std::round(value), 0.0f, 127.0f)), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const int targetCc = ccNum_.load(std::memory_order_relaxed);
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        const size_t mCount = (inputs[0].midiCount != nullptr) ? *inputs[0].midiCount : 0;
        size_t cursor = 0;

        for (size_t i = 0; i < n; ++i) {
            while (cursor < mCount && inputs[0].midiEvents[cursor].sampleOffset <= i) {
                const auto& ev = inputs[0].midiEvents[cursor++];
                if ((ev.status & 0xF0u) == 0xB0u && static_cast<int>(ev.data1) == targetCc) {
                    lastVal_ = static_cast<float>(ev.data2) / 127.0f;
                    smoother_.setTarget(lastVal_);
                }
            }
            outputs[0].audioOrCv[i] = smoother_.next();
        }
    }

private:
    dsp::OnePoleSmoother smoother_;
    float lastVal_ = 0.0f;
    std::atomic<int> ccNum_{1};
};

// 78. data.euclidean (Bjorklund/Euclidean rhythm generator)
class EuclideanNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "data.euclidean"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"clockData", SignalType::Data, false},
            {"trigOut", SignalType::Data, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"steps", "Steps", 1.0f, 32.0f, 16.0f, 1.0f, ""},
            {"pulses", "Pulses", 0.0f, 32.0f, 5.0f, 1.0f, ""},
            {"rotation", "Rotation", 0.0f, 31.0f, 0.0f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double, size_t) override { stepIdx_ = 0; }
    void reset() noexcept override { stepIdx_ = 0; }
    void setParameter(uint32_t idx, float value) noexcept override
    {
        if (idx == 0) steps_.store(static_cast<int>(std::clamp(std::round(value), 1.0f, 32.0f)), std::memory_order_relaxed);
        if (idx == 1) pulses_.store(static_cast<int>(std::clamp(std::round(value), 0.0f, 32.0f)), std::memory_order_relaxed);
        if (idx == 2) rot_.store(static_cast<int>(std::clamp(std::round(value), 0.0f, 31.0f)), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext&, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const int steps = steps_.load(std::memory_order_relaxed);
        const int pulses = std::min(steps, pulses_.load(std::memory_order_relaxed));
        const int rot = rot_.load(std::memory_order_relaxed);
        const size_t inCount = (inputs[0].dataCount != nullptr) ? *inputs[0].dataCount : 0;
        size_t outCount = 0;

        for (size_t i = 0; i < inCount; ++i) {
            const int cur = (stepIdx_ + rot) % steps;
            const int prev = (cur + steps - 1) % steps;
            const bool fire = ((cur * pulses) / steps) != ((prev * pulses) / steps) || (pulses == steps);
            stepIdx_ = (stepIdx_ + 1) % steps;
            if (fire && pulses > 0 && outCount < outputs[0].dataEvents.size()) {
                outputs[0].dataEvents[outCount++] = DataAtom{DataAtom::Kind::Bang, 1.0, inputs[0].dataEvents[i].sampleOffset};
            }
        }
        *outputs[0].dataCount = outCount;
        lastStep_.store(stepIdx_, std::memory_order_relaxed);
    }
    bool readVisualTelemetry(NodeVisualTelemetry& out) const noexcept override
    {
        out.stage = lastStep_.load(std::memory_order_relaxed);
        return true;
    }

private:
    int stepIdx_ = 0;
    std::atomic<int> steps_{16}, pulses_{5}, rot_{0};
    std::atomic<int> lastStep_{0};
};

// 79. data.divider
class ClockDividerNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "data.divider"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"clockData", SignalType::Data, false},
            {"divOut", SignalType::Data, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"divisor", "Divide By", 1.0f, 16.0f, 2.0f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double, size_t) override { count_ = 0; }
    void reset() noexcept override { count_ = 0; }
    void setParameter(uint32_t idx, float value) noexcept override
    {
        if (idx == 0) div_.store(static_cast<int>(std::clamp(std::round(value), 1.0f, 32.0f)), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext&, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const int d = div_.load(std::memory_order_relaxed);
        const size_t inCount = (inputs[0].dataCount != nullptr) ? *inputs[0].dataCount : 0;
        size_t outCount = 0;
        for (size_t i = 0; i < inCount; ++i) {
            if (count_ == 0 && outCount < outputs[0].dataEvents.size()) {
                outputs[0].dataEvents[outCount++] = DataAtom{DataAtom::Kind::Bang, 1.0, inputs[0].dataEvents[i].sampleOffset};
            }
            if (++count_ >= d) count_ = 0;
        }
        *outputs[0].dataCount = outCount;
    }

private:
    int count_ = 0;
    std::atomic<int> div_{2};
};

// 80. data.counter
class DataCounterNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "data.counter"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"trigData", SignalType::Data, false},
            {"countOut", SignalType::Data, true},
            {"wrapBang", SignalType::Data, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"modulo", "Modulo N", 1.0f, 64.0f, 8.0f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double, size_t) override { val_ = 0; }
    void reset() noexcept override { val_ = 0; }
    void setParameter(uint32_t idx, float value) noexcept override
    {
        if (idx == 0) mod_.store(static_cast<int>(std::clamp(std::round(value), 1.0f, 128.0f)), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext&, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const int m = mod_.load(std::memory_order_relaxed);
        const size_t inCount = (inputs[0].dataCount != nullptr) ? *inputs[0].dataCount : 0;
        size_t outC = 0, wrapC = 0;
        for (size_t i = 0; i < inCount; ++i) {
            const uint32_t off = inputs[0].dataEvents[i].sampleOffset;
            if (outC < outputs[0].dataEvents.size())
                outputs[0].dataEvents[outC++] = DataAtom{DataAtom::Kind::Int, static_cast<double>(val_), off};
            if (++val_ >= m) {
                val_ = 0;
                if (wrapC < outputs[1].dataEvents.size())
                    outputs[1].dataEvents[wrapC++] = DataAtom{DataAtom::Kind::Bang, 1.0, off};
            }
        }
        *outputs[0].dataCount = outC;
        *outputs[1].dataCount = wrapC;
    }

private:
    int val_ = 0;
    std::atomic<int> mod_{8};
};

} // namespace

void register_midi_chord(NodeRegistry& r) { r.registerType<MidiChordNode>("MIDI Chord Builder", "MIDI"); }
void register_midi_scale_filter(NodeRegistry& r) { r.registerType<MidiScaleFilterNode>("MIDI Scale Filter", "MIDI"); }
void register_midi_velocity_scale(NodeRegistry& r) { r.registerType<MidiVelocityScaleNode>("MIDI Velocity Scaler", "MIDI"); }
void register_midi_note_filter(NodeRegistry& r) { r.registerType<MidiNoteFilterNode>("MIDI Range Filter", "MIDI"); }
void register_midi_cc_to_cv(NodeRegistry& r) { r.registerType<MidiCcToCvNode>("MIDI CC to CV", "MIDI"); }
void register_data_euclidean(NodeRegistry& r) { r.registerType<EuclideanNode>("Euclidean Rhythm", "Data"); }
void register_data_divider(NodeRegistry& r) { r.registerType<ClockDividerNode>("Clock Divider", "Data"); }
void register_data_counter(NodeRegistry& r) { r.registerType<DataCounterNode>("Modulo Counter", "Data"); }

void registerMidiDataNodes2(NodeRegistry& registry)
{
    register_midi_chord(registry);
    register_midi_scale_filter(registry);
    register_midi_velocity_scale(registry);
    register_midi_note_filter(registry);
    register_midi_cc_to_cv(registry);
    register_data_euclidean(registry);
    register_data_divider(registry);
    register_data_counter(registry);
}

} // namespace plugit::nodes
