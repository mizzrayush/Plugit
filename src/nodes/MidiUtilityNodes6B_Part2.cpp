#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/SelectiveNodes.h"
#include "plugit/core/dsp/DspMath.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>

namespace plugit::nodes {

using namespace plugit::core;

namespace {

inline void pushMidi2(PortView& out, const MidiEvent& ev) noexcept
{
    if (out.midiCount && *out.midiCount < out.midiEvents.size())
        out.midiEvents[(*out.midiCount)++] = ev;
}

// 1-6. Timed / Delayed / Strummed / Micro-MPE / Clock MIDI Utilities
class MidiTimedFxNode final : public NodeProcessor {
public:
    enum class Kind { NoteLength, DelayEcho, SwingHumanize, StrumEngine, MicroTuneMpe, ClockOut };
    struct ScheduledEv { uint64_t dueSample = 0; MidiEvent ev{}; bool used = false; };

    MidiTimedFxNode(const char* id, Kind k) : typeId_(id), kind_(k) {}
    const char* getTypeId() const noexcept override { return typeId_; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {{"midiIn", SignalType::Midi, false}, {"midiOut", SignalType::Midi, true}};
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"timeMs", "Time / Strum / Div", 1.0f, 1000.0f, 120.0f, 1.0f, "ms"},
            {"amount", "Feedback / Humanize", 0.0f, 1.0f, 0.35f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double sr, size_t) override { sr_ = std::max(8000.0, sr); reset(); }
    void reset() noexcept override { for (auto& q : queue_) q.used = false; now_ = 0; nextClock_ = 0; }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) timeMs_.store(std::clamp(v, 1.0f, 1000.0f), std::memory_order_relaxed);
        else if (idx == 1) amt_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        *outputs[0].midiCount = 0;
        const size_t mc = inputs[0].midiCount ? *inputs[0].midiCount : 0;
        const float timeMs = timeMs_.load(std::memory_order_relaxed);
        const float amt = amt_.load(std::memory_order_relaxed);
        const uint64_t delaySamples = static_cast<uint64_t>(timeMs * 0.001f * static_cast<float>(sr_));

        if (kind_ == Kind::ClockOut) {
            const double pulsesPerSec = std::max(1.0, (ctx.bpm / 60.0) * 24.0);
            const uint64_t step = static_cast<uint64_t>(std::max(1.0, sr_ / pulsesPerSec));
            for (size_t i = 0; i < mc; ++i) pushMidi2(outputs[0], inputs[0].midiEvents[i]);
            if (ctx.isPlaying) {
                while (nextClock_ < now_ + n) {
                    const uint32_t off = (nextClock_ > now_) ? static_cast<uint32_t>(nextClock_ - now_) : 0u;
                    pushMidi2(outputs[0], MidiEvent{0xF8, 0, 0, std::min<uint32_t>(off, static_cast<uint32_t>(n - 1))});
                    nextClock_ += step;
                }
            } else {
                nextClock_ = now_;
            }
            now_ += n;
            return;
        }

        for (size_t i = 0; i < mc; ++i) {
            MidiEvent ev = inputs[0].midiEvents[i];
            const uint8_t st = ev.status & 0xF0u;
            if (kind_ == Kind::NoteLength && st == 0x90u && ev.data2 > 0) {
                pushMidi2(outputs[0], ev);
                schedule(now_ + ev.sampleOffset + delaySamples, MidiEvent{static_cast<uint8_t>(0x80u | (ev.status & 0x0Fu)), ev.data1, 0, 0});
            } else if (kind_ == Kind::NoteLength && (st == 0x80u || (st == 0x90u && ev.data2 == 0))) {
                // Suppress early NoteOff; NoteLength controls duration
            } else if (kind_ == Kind::DelayEcho) {
                pushMidi2(outputs[0], ev);
                if (st == 0x90u && ev.data2 > 0) {
                    const uint8_t v2 = static_cast<uint8_t>(std::max(8, static_cast<int>(ev.data2 * amt)));
                    schedule(now_ + ev.sampleOffset + delaySamples, MidiEvent{ev.status, ev.data1, v2, 0});
                    schedule(now_ + ev.sampleOffset + delaySamples + std::max<uint64_t>(2000, delaySamples / 2),
                             MidiEvent{static_cast<uint8_t>(0x80u | (ev.status & 0x0Fu)), ev.data1, 0, 0});
                }
            } else if (kind_ == Kind::StrumEngine && st == 0x90u && ev.data2 > 0) {
                const uint64_t spread = (delaySamples / 8) * static_cast<uint64_t>(strumCount_++ % 6);
                if (spread == 0) pushMidi2(outputs[0], ev);
                else schedule(now_ + ev.sampleOffset + spread, ev);
            } else if (kind_ == Kind::SwingHumanize && st == 0x90u && ev.data2 > 0) {
                rng_ = rng_ * 1664525u + 1013904223u;
                const int dv = static_cast<int>(((rng_ >> 16) % 21)) - 10;
                ev.data2 = static_cast<uint8_t>(std::clamp(static_cast<int>(ev.data2) + static_cast<int>(dv * amt), 1, 127));
                pushMidi2(outputs[0], ev);
            } else {
                pushMidi2(outputs[0], ev);
                if (kind_ == Kind::MicroTuneMpe && st == 0x90u && ev.data2 > 0) {
                    const int bend = std::clamp(8192 + static_cast<int>((amt - 0.5f) * 4096.0f), 0, 16383);
                    pushMidi2(outputs[0], MidiEvent{static_cast<uint8_t>(0xE0u | (ev.status & 0x0Fu)),
                                                    static_cast<uint8_t>(bend & 0x7F), static_cast<uint8_t>((bend >> 7) & 0x7F), ev.sampleOffset});
                }
            }
        }

        for (auto& q : queue_) {
            if (q.used && q.dueSample < now_ + n) {
                MidiEvent outEv = q.ev;
                outEv.sampleOffset = (q.dueSample > now_) ? static_cast<uint32_t>(q.dueSample - now_) : 0u;
                pushMidi2(outputs[0], outEv);
                q.used = false;
            }
        }
        now_ += n;
    }

private:
    void schedule(uint64_t due, const MidiEvent& ev) noexcept
    {
        for (auto& q : queue_) {
            if (!q.used) { q.used = true; q.dueSample = due; q.ev = ev; return; }
        }
    }
    const char* typeId_;
    Kind kind_;
    double sr_ = 48000.0;
    std::atomic<float> timeMs_{120.0f}, amt_{0.35f};
    uint64_t now_ = 0, nextClock_ = 0;
    size_t strumCount_ = 0;
    uint32_t rng_ = 424242u;
    std::array<ScheduledEv, 64> queue_{};
};

// 7-12. Program Bank, SysEx Gate, Monitor Log, Chord Detect, Note<->Data converters
class MidiDataBridgeNode final : public NodeProcessor {
public:
    enum class Kind { ProgramBank, SysexGate, MonitorLog, ChordDetect, NoteToData, DataToNote };
    MidiDataBridgeNode(const char* id, Kind k) : typeId_(id), kind_(k) {}

    const char* getTypeId() const noexcept override { return typeId_; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"midiIn", SignalType::Midi, false}, {"dataIn", SignalType::Data, false},
            {"midiOut", SignalType::Midi, true}, {"dataOut", SignalType::Data, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"program", "Program / Root", 0.0f, 127.0f, 0.0f, 1.0f, "", "", 1.0f},
            {"velocity", "Default Velocity", 1.0f, 127.0f, 100.0f, 1.0f, "", "", 1.0f},
        };
        return kParams;
    }
    void prepare(double, size_t) override { reset(); }
    void reset() noexcept override { prevProg_ = -1; held_.fill(0); }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) prog_.store(static_cast<int>(std::clamp(std::round(v), 0.0f, 127.0f)), std::memory_order_relaxed);
        else if (idx == 1) vel_.store(static_cast<int>(std::clamp(std::round(v), 1.0f, 127.0f)), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext&, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        *outputs[0].midiCount = 0;
        *outputs[1].dataCount = 0;
        const size_t mc = inputs[0].midiCount ? *inputs[0].midiCount : 0;
        const size_t dc = inputs[1].dataCount ? *inputs[1].dataCount : 0;
        const int prog = prog_.load(std::memory_order_relaxed);
        const int vel = vel_.load(std::memory_order_relaxed);

        if (kind_ == Kind::ProgramBank && prog != prevProg_) {
            prevProg_ = prog;
            pushMidi2(outputs[0], MidiEvent{0xC0, static_cast<uint8_t>(prog), 0, 0});
        }

        size_t outD = 0;
        for (size_t i = 0; i < mc; ++i) {
            const auto& ev = inputs[0].midiEvents[i];
            const uint8_t st = ev.status & 0xF0u;
            if (kind_ == Kind::SysexGate && ev.status >= 0xF0u)
                continue;
            pushMidi2(outputs[0], ev);
            if (st == 0x90u && ev.data2 > 0) held_[ev.data1] = 1;
            else if (st == 0x80u || (st == 0x90u && ev.data2 == 0)) held_[ev.data1] = 0;

            if ((kind_ == Kind::NoteToData || kind_ == Kind::MonitorLog) && st == 0x90u && ev.data2 > 0) {
                if (outD < outputs[1].dataEvents.size())
                    outputs[1].dataEvents[outD++] = DataAtom{DataAtom::Kind::Int, static_cast<double>(ev.data1), ev.sampleOffset};
            }
        }
        if (kind_ == Kind::ChordDetect && mc > 0 && outD < outputs[1].dataEvents.size()) {
            uint16_t pcMask = 0u;
            int count = 0;
            for (int n = 0; n < 128; ++n) {
                if (held_[static_cast<size_t>(n)]) {
                    pcMask |= static_cast<uint16_t>(1u << (n % 12));
                    ++count;
                }
            }
            struct ChordTmpl { uint16_t mask; int code; };
            static constexpr ChordTmpl kChords[] = {
                {0x0891u, 7},  // Maj7: 0,4,7,11
                {0x0489u, 8},  // Min7: 0,3,7,10
                {0x0491u, 9},  // Dom7: 0,4,7,10
                {0x0249u, 10}, // Dim7: 0,3,6,9
                {0x0091u, 1},  // Maj:  0,4,7
                {0x0089u, 2},  // Min:  0,3,7
                {0x0049u, 3},  // Dim:  0,3,6
                {0x0111u, 4},  // Aug:  0,4,8
                {0x0085u, 5},  // Sus2: 0,2,7
                {0x00A1u, 6},  // Sus4: 0,5,7
            };
            int matchedRoot = -1;
            int matchedQuality = 0;
            for (int r = 0; r < 12 && matchedQuality == 0; ++r) {
                const uint16_t rot = static_cast<uint16_t>(((pcMask >> r) | (pcMask << (12 - r))) & 0x0FFFu);
                for (const auto& t : kChords) {
                    if ((rot & t.mask) == t.mask) {
                        matchedRoot = r;
                        matchedQuality = t.code;
                        break;
                    }
                }
            }
            const int encoded = (matchedQuality > 0) ? (matchedRoot * 100 + matchedQuality) : count;
            lastChordRoot_.store(matchedRoot, std::memory_order_relaxed);
            lastChordQual_.store(matchedQuality, std::memory_order_relaxed);
            outputs[1].dataEvents[outD++] = DataAtom{DataAtom::Kind::Int, static_cast<double>(encoded), 0};
        }
        if (kind_ == Kind::DataToNote) {
            for (size_t i = 0; i < dc; ++i) {
                const int note = std::clamp(static_cast<int>(std::round(inputs[1].dataEvents[i].numericValue)), 0, 127);
                pushMidi2(outputs[0], MidiEvent{0x90, static_cast<uint8_t>(note), static_cast<uint8_t>(vel), inputs[1].dataEvents[i].sampleOffset});
            }
        }
        *outputs[1].dataCount = outD;
    }

    bool readVisualTelemetry(NodeVisualTelemetry& out) const noexcept override
    {
        if (kind_ != Kind::ChordDetect) return false;
        out.stage = lastChordQual_.load(std::memory_order_relaxed);
        out.primaryValue = static_cast<float>(lastChordRoot_.load(std::memory_order_relaxed));
        return true;
    }

private:
    const char* typeId_;
    Kind kind_;
    std::atomic<int> prog_{0}, vel_{100}, lastChordRoot_{-1}, lastChordQual_{0};
    int prevProg_ = -1;
    std::array<uint8_t, 128> held_{};
};

} // namespace

template <typename NodeT, typename... Args>
void regMidi6B2(NodeRegistry& reg, const char* id, const char* name, Args... args)
{
    NodeT proto(id, args...);
    auto ports = proto.getPorts();
    auto params = proto.getParameters();
    NodeMetadata meta{
        .typeId = id, .displayName = name, .category = "MIDI Tools",
        .ports = std::vector<PortDescriptor>(ports.begin(), ports.end()),
        .parameters = std::vector<ParameterDescriptor>(params.begin(), params.end()),
    };
    reg.registerNode(std::move(meta), [id, args...]() { return std::make_unique<NodeT>(id, args...); });
}

void register_midi_note_length(NodeRegistry& reg)    { regMidi6B2<MidiTimedFxNode>(reg, "midi.note_length", "MIDI Note Length", MidiTimedFxNode::Kind::NoteLength); }
void register_midi_delay_echo(NodeRegistry& reg)     { regMidi6B2<MidiTimedFxNode>(reg, "midi.delay_echo", "MIDI Delay Echo", MidiTimedFxNode::Kind::DelayEcho); }
void register_midi_swing_humanize(NodeRegistry& reg) { regMidi6B2<MidiTimedFxNode>(reg, "midi.swing_humanize", "MIDI Swing & Humanize", MidiTimedFxNode::Kind::SwingHumanize); }
void register_midi_strum_engine(NodeRegistry& reg)   { regMidi6B2<MidiTimedFxNode>(reg, "midi.strum_engine", "MIDI Chord Strum", MidiTimedFxNode::Kind::StrumEngine); }
void register_midi_micro_tune_mpe(NodeRegistry& reg) { regMidi6B2<MidiTimedFxNode>(reg, "midi.micro_tune_mpe", "MPE Micro-Tune", MidiTimedFxNode::Kind::MicroTuneMpe); }
void register_midi_clock_out(NodeRegistry& reg)      { regMidi6B2<MidiTimedFxNode>(reg, "midi.clock_out", "MIDI Clock Generator", MidiTimedFxNode::Kind::ClockOut); }
void register_midi_program_bank(NodeRegistry& reg)   { regMidi6B2<MidiDataBridgeNode>(reg, "midi.program_bank", "Program Change Sender", MidiDataBridgeNode::Kind::ProgramBank); }
void register_midi_sysex_gate(NodeRegistry& reg)     { regMidi6B2<MidiDataBridgeNode>(reg, "midi.sysex_gate", "SysEx Filter Gate", MidiDataBridgeNode::Kind::SysexGate); }
void register_midi_monitor_log(NodeRegistry& reg)    { regMidi6B2<MidiDataBridgeNode>(reg, "midi.monitor_log", "MIDI Monitor Probe", MidiDataBridgeNode::Kind::MonitorLog); }
void register_midi_chord_detect(NodeRegistry& reg)   { regMidi6B2<MidiDataBridgeNode>(reg, "midi.chord_detect", "Chord Poly Counter", MidiDataBridgeNode::Kind::ChordDetect); }
void register_midi_note_to_data(NodeRegistry& reg)   { regMidi6B2<MidiDataBridgeNode>(reg, "midi.note_to_data", "MIDI Note -> Data", MidiDataBridgeNode::Kind::NoteToData); }
void register_midi_data_to_note(NodeRegistry& reg)   { regMidi6B2<MidiDataBridgeNode>(reg, "midi.data_to_note", "Data -> MIDI Note", MidiDataBridgeNode::Kind::DataToNote); }

void registerMidiUtilityNodes6BPart2(NodeRegistry& reg)
{
    register_midi_note_length(reg);
    register_midi_delay_echo(reg);
    register_midi_swing_humanize(reg);
    register_midi_strum_engine(reg);
    register_midi_micro_tune_mpe(reg);
    register_midi_clock_out(reg);
    register_midi_program_bank(reg);
    register_midi_sysex_gate(reg);
    register_midi_monitor_log(reg);
    register_midi_chord_detect(reg);
    register_midi_note_to_data(reg);
    register_midi_data_to_note(reg);
}

} // namespace plugit::nodes
