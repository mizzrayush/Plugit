#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/SelectiveNodes.h"
#include "plugit/core/dsp/CompositionalTheory6B.h"
#include "plugit/core/dsp/DspMath.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>

namespace plugit::nodes {

using namespace plugit::core;
using namespace plugit::core::dsp;

void registerMidiGenerativeNodes6BPart2(NodeRegistry&);

namespace {

inline void emitGenMidi1(PortView& out, uint8_t note, uint8_t vel, uint32_t off, int& prevNote) noexcept
{
    if (prevNote >= 0 && out.midiCount && *out.midiCount < out.midiEvents.size())
        out.midiEvents[(*out.midiCount)++] = MidiEvent{0x80, static_cast<uint8_t>(prevNote), 0, off};
    if (out.midiCount && *out.midiCount < out.midiEvents.size())
        out.midiEvents[(*out.midiCount)++] = MidiEvent{0x90, note, vel, off};
    prevNote = note;
}

// 1-6. Arpeggiator Pro, Euclidean MIDI, Markov Melody, Turing Machine, 1D Cellular Automata, L-System Motif Gen
class MidiGenerativeCoreNode final : public NodeProcessor {
public:
    enum class Kind { ArpPro, EuclideanMidi, MarkovMelody, TuringMachine, Cellular1D, LSystemNotes };

    MidiGenerativeCoreNode(const char* id, Kind k) : typeId_(id), kind_(k) { initLSystem(); }
    const char* getTypeId() const noexcept override { return typeId_; }

    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"midiIn", SignalType::Midi, false}, {"clockCv", SignalType::CV, false},
            {"midiOut", SignalType::Midi, true}, {"gateCv", SignalType::CV, true},
        };
        return kPorts;
    }

    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"rateOrSteps", "Rate / Steps", 1.0f, 32.0f, 8.0f, 1.0f, ""},
            {"probOrRule", "Lock / Entropy / Mode", 0.0f, 1.0f, 0.72f, 1.0f, ""},
            {"rootNote", "Root MIDI Note", 24.0f, 84.0f, 60.0f, 1.0f, "", "", 1.0f},
            {"pulsesOrOct", "Pulses / Octaves", 1.0f, 16.0f, 5.0f, 1.0f, "", "", 1.0f},
            {"scale", "Scale Mode", 0.0f, 11.0f, 0.0f, 1.0f, "", "Ion|Aeo|Dor|Phr|Lyd|Mix|HarM|MelM|MajP|MinP|WT|PhrD", 1.0f},
        };
        return kParams;
    }

    void prepare(double sr, size_t) override { sr_ = std::max(8000.0, sr); reset(); }

    void reset() noexcept override
    {
        stepPh_ = 0.0f;
        prevClk_ = 0.0f;
        stepIdx_ = 0;
        turingReg_ = 0x5Au;
        caState_ = 0x18u;
        prevOutNote_ = -1;
        gateSamplesLeft_ = 0;
        lastPlayedRoot_ = -1;
        heldMidiCount_ = 0;
        heldMidiNotes_.fill(0);
        prevFreeRun_ = false;
        arpHeldCount_ = 0;
        arpHeld_.fill(60);
        markov_.reset();
    }

    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) rate_.store(std::clamp(v, 1.0f, 32.0f), std::memory_order_relaxed);
        else if (idx == 1) prob_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
        else if (idx == 2) {
            root_.store(static_cast<int>(std::clamp(std::round(v), 24.0f, 84.0f)), std::memory_order_relaxed);
            lastPlayedRoot_ = -1;
        }
        else if (idx == 3) pulses_.store(static_cast<int>(std::clamp(std::round(v), 1.0f, 16.0f)), std::memory_order_relaxed);
        else if (idx == 4) scale_.store(static_cast<int>(std::clamp(std::round(v), 0.0f, 11.0f)), std::memory_order_relaxed);
    }

    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        static constexpr int kScaleIntervals[7] = {0, 2, 4, 5, 7, 9, 11};
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        if (outputs[0].midiCount) *outputs[0].midiCount = 0;

        const float rate = rate_.load(std::memory_order_relaxed);
        const float prob = prob_.load(std::memory_order_relaxed);
        const int baseRoot = root_.load(std::memory_order_relaxed);
        const int pulses = pulses_.load(std::memory_order_relaxed);
        const int scale = scale_.load(std::memory_order_relaxed);

        // Track incoming held MIDI notes across all generative modes (root pitch follow + wake while keys held)
        bool newNoteTriggered = false;
        if (inputs[0].midiCount) {
            for (size_t i = 0; i < *inputs[0].midiCount; ++i) {
                const auto& ev = inputs[0].midiEvents[i];
                const uint8_t st = ev.status & 0xF0u;
                const uint8_t d1 = ev.data1 & 0x7Fu;
                if (st == 0x90u && ev.data2 > 0) {
                    if (heldMidiNotes_[d1] == 0) {
                        heldMidiNotes_[d1] = 1;
                        ++heldMidiCount_;
                    }
                    lastPlayedRoot_ = static_cast<int>(d1);
                    newNoteTriggered = true;
                    if (kind_ == Kind::ArpPro && arpHeldCount_ < arpHeld_.size()) {
                        arpHeld_[arpHeldCount_++] = ev.data1;
                        std::sort(arpHeld_.begin(), arpHeld_.begin() + arpHeldCount_);
                    }
                } else if (st == 0x80u || (st == 0x90u && ev.data2 == 0)) {
                    if (heldMidiNotes_[d1] != 0) {
                        heldMidiNotes_[d1] = 0;
                        heldMidiCount_ = std::max(0, heldMidiCount_ - 1);
                    }
                    if (kind_ == Kind::ArpPro) {
                        for (size_t k = 0; k < arpHeldCount_; ++k) {
                            if (arpHeld_[k] == ev.data1) {
                                for (size_t j = k + 1; j < arpHeldCount_; ++j) arpHeld_[j - 1] = arpHeld_[j];
                                --arpHeldCount_;
                                break;
                            }
                        }
                    }
                } else if (st == 0xB0u && (ev.data1 == 120 || ev.data1 == 123)) {
                    heldMidiNotes_.fill(0);
                    heldMidiCount_ = 0;
                    arpHeldCount_ = 0;
                }
            }
        }
        const int root = (lastPlayedRoot_ >= 0) ? lastPlayedRoot_ : baseRoot;

        const float srF = static_cast<float>(sr_);
        const float hz = std::max(0.5f, rate * (static_cast<float>(ctx.bpm) / 120.0f));

        const bool freeRun = ctx.isPlaying || (heldMidiCount_ > 0) || (kind_ == Kind::ArpPro && arpHeldCount_ > 0);
        if (freeRun && (!prevFreeRun_ || newNoteTriggered)) {
            stepPh_ = 1.0f; // Trigger step 0 immediately when transport starts or a key is struck
        } else if (prevFreeRun_ && !freeRun) {
            if (prevOutNote_ >= 0 && outputs[0].midiCount && *outputs[0].midiCount < outputs[0].midiEvents.size()) {
                outputs[0].midiEvents[(*outputs[0].midiCount)++] = MidiEvent{0x80, static_cast<uint8_t>(prevOutNote_), 0, 0};
            }
            prevOutNote_ = -1;
            gateSamplesLeft_ = 0;
        }
        prevFreeRun_ = freeRun;
        for (size_t i = 0; i < n; ++i) {
            bool stepTick = false;
            const float clk = inputs[1].audioOrCv[i];
            if (clk > 0.5f && prevClk_ <= 0.5f) stepTick = true;
            prevClk_ = clk;
            if (freeRun) {
                stepPh_ += hz / srF;
                if (stepPh_ >= 1.0f) { stepPh_ -= 1.0f; stepTick = true; }
            } else {
                stepPh_ = 0.0f;
            }

            if (stepTick) {
                ++stepIdx_;
                bool fire = true;
                int outNote = root;
                uint8_t outVel = 104;

                if (kind_ == Kind::ArpPro) {
                    const int octSpan = std::clamp(pulses, 1, 4);
                    if (arpHeldCount_ > 0) {
                        const size_t total = arpHeldCount_ * static_cast<size_t>(octSpan);
                        const size_t idx = static_cast<size_t>(stepIdx_) % total;
                        const size_t noteIdx = (prob > 0.5f) ? (total - 1 - idx) % arpHeldCount_ : (idx % arpHeldCount_);
                        const int oct = static_cast<int>(idx / arpHeldCount_);
                        outNote = std::clamp(static_cast<int>(arpHeld_[noteIdx]) + oct * 12, 12, 118);
                    } else {
                        const int pat[4] = {0, 4, 7, 12};
                        outNote = MusicTheoryDb::snapNoteToScale(root + pat[stepIdx_ % 4] + ((stepIdx_ / 4) % octSpan) * 12, root % 12, scale);
                    }
                } else if (kind_ == Kind::EuclideanMidi) {
                    const int steps = std::clamp(static_cast<int>(std::round(rate)), 1, 32);
                    const int rot = static_cast<int>(std::round(prob * 8.0f));
                    fire = evalEuclideanStep(stepIdx_, steps, pulses, rot);
                    const int deg = (stepIdx_ * 2) % 7;
                    outNote = MusicTheoryDb::snapNoteToScale(root + kScaleIntervals[deg], root % 12, scale);
                    outVel = (stepIdx_ % steps == 0) ? 120 : 98;
                } else if (kind_ == Kind::MarkovMelody) {
                    const int deg = markov_.nextDegree(1.0f - prob);
                    outNote = MusicTheoryDb::snapNoteToScale(root + kScaleIntervals[deg % 7] + (deg / 7) * 12, root % 12, scale);
                } else if (kind_ == Kind::TuringMachine) {
                    const uint16_t lsb = turingReg_ & 1u;
                    rng_ = rng_ * 1664525u + 1013904223u;
                    const bool flip = ((static_cast<float>(rng_ >> 8) / 16777216.0f) < (1.0f - prob) * 0.5f);
                    turingReg_ = static_cast<uint16_t>((turingReg_ >> 1) | ((lsb ^ (flip ? 1u : 0u)) << 7));
                    const int deg = static_cast<int>(turingReg_ % 14u);
                    outNote = MusicTheoryDb::snapNoteToScale(root + kScaleIntervals[deg % 7] + (deg / 7) * 12, root % 12, scale);
                    outVel = static_cast<uint8_t>(75 + (turingReg_ & 0x2Fu));
                } else if (kind_ == Kind::Cellular1D) {
                    const uint8_t rule = (prob > 0.66f) ? 110u : ((prob > 0.33f) ? 90u : 30u);
                    uint8_t next = 0;
                    for (int b = 0; b < 8; ++b) {
                        const int l = (caState_ >> ((b + 7) % 8)) & 1;
                        const int c = (caState_ >> b) & 1;
                        const int r = (caState_ >> ((b + 1) % 8)) & 1;
                        if ((rule >> ((l << 2) | (c << 1) | r)) & 1u) next |= static_cast<uint8_t>(1u << b);
                    }
                    caState_ = (next == 0) ? 0x18u : next;
                    fire = (caState_ & 1u) != 0;
                    outNote = MusicTheoryDb::snapNoteToScale(root + kScaleIntervals[caState_ % 7], root % 12, scale);
                } else { // L-System expanded sequence ('A','B','+','-' fixed buffer, zero alloc)
                    const char sym = lsysBuf_[static_cast<size_t>(stepIdx_) % lsysLen_];
                    int offset = 0;
                    if (sym == 'A') offset = 0;
                    else if (sym == 'B') offset = 4;
                    else if (sym == '+') offset = 7;
                    else offset = 12;
                    fire = (sym != '-');
                    outNote = MusicTheoryDb::snapNoteToScale(root + offset, root % 12, scale);
                }

                if (fire) {
                    emitGenMidi1(outputs[0], static_cast<uint8_t>(std::clamp(outNote, 12, 118)), outVel, static_cast<uint32_t>(i), prevOutNote_);
                    gateSamplesLeft_ = freeRun
                        ? std::max(1, static_cast<int>(0.55f * srF / hz))
                        : std::max(1, static_cast<int>(0.05f * srF));
                } else {
                    gateSamplesLeft_ = 0;
                }
            }
            if (gateSamplesLeft_ > 0) {
                outputs[1].audioOrCv[i] = 1.0f;
                --gateSamplesLeft_;
            } else {
                outputs[1].audioOrCv[i] = 0.0f;
            }
        }
    }

private:
    void initLSystem() noexcept
    {
        // 3rd-generation Lindenmayer rewrite of "A" via A->AB+, B->A- (64 chars max, fixed buffer)
        std::array<char, 64> tmp{};
        lsysBuf_[0] = 'A';
        lsysLen_ = 1;
        for (int gen = 0; gen < 4; ++gen) {
            size_t outLen = 0;
            for (size_t idx = 0; idx < lsysLen_ && outLen + 3 < tmp.size(); ++idx) {
                const char c = lsysBuf_[idx];
                if (c == 'A') { tmp[outLen++] = 'A'; tmp[outLen++] = 'B'; tmp[outLen++] = '+'; }
                else if (c == 'B') { tmp[outLen++] = 'A'; tmp[outLen++] = '-'; }
                else { tmp[outLen++] = c; }
            }
            lsysBuf_ = tmp;
            lsysLen_ = std::max<size_t>(1, outLen);
        }
    }

    const char* typeId_;
    Kind kind_;
    double sr_ = 48000.0;
    std::atomic<float> rate_{8.0f}, prob_{0.72f};
    std::atomic<int> root_{60}, pulses_{5}, scale_{0};
    float stepPh_ = 0.0f, prevClk_ = 0.0f;
    int stepIdx_ = 0, prevOutNote_ = -1, gateSamplesLeft_ = 0;
    int lastPlayedRoot_ = -1, heldMidiCount_ = 0;
    bool prevFreeRun_ = false;
    std::array<uint8_t, 128> heldMidiNotes_{};
    uint16_t turingReg_ = 0x5Au;
    uint8_t caState_ = 0x18u;
    uint32_t rng_ = 654321u;
    MarkovMatrix8 markov_;
    std::array<uint8_t, 16> arpHeld_{};
    size_t arpHeldCount_ = 0;
    std::array<char, 64> lsysBuf_{};
    size_t lsysLen_ = 1;
};

} // namespace

template <typename NodeT, typename... Args>
void regGen6B1(NodeRegistry& reg, const char* id, const char* name, Args... args)
{
    NodeT proto(id, args...);
    auto ports = proto.getPorts();
    auto params = proto.getParameters();
    NodeMetadata meta{
        .typeId = id, .displayName = name, .category = "Generative MIDI",
        .ports = std::vector<PortDescriptor>(ports.begin(), ports.end()),
        .parameters = std::vector<ParameterDescriptor>(params.begin(), params.end()),
    };
    reg.registerNode(std::move(meta), [id, args...]() { return std::make_unique<NodeT>(id, args...); });
}

void register_midi_arp_pro(NodeRegistry& reg)        { regGen6B1<MidiGenerativeCoreNode>(reg, "midi.arp_pro", "Arpeggiator Pro", MidiGenerativeCoreNode::Kind::ArpPro); }
void register_midi_euclidean_midi(NodeRegistry& reg) { regGen6B1<MidiGenerativeCoreNode>(reg, "midi.euclidean_midi", "Euclidean MIDI Gen", MidiGenerativeCoreNode::Kind::EuclideanMidi); }
void register_midi_markov_melody(NodeRegistry& reg)  { regGen6B1<MidiGenerativeCoreNode>(reg, "midi.markov_melody", "Markov Melody Gen", MidiGenerativeCoreNode::Kind::MarkovMelody); }
void register_midi_turing_machine(NodeRegistry& reg) { regGen6B1<MidiGenerativeCoreNode>(reg, "midi.turing_machine", "Turing Machine Loop", MidiGenerativeCoreNode::Kind::TuringMachine); }
void register_midi_cellular_1d(NodeRegistry& reg)    { regGen6B1<MidiGenerativeCoreNode>(reg, "midi.cellular_1d", "Cellular Automata 1D", MidiGenerativeCoreNode::Kind::Cellular1D); }
void register_midi_l_system_notes(NodeRegistry& reg) { regGen6B1<MidiGenerativeCoreNode>(reg, "midi.l_system_notes", "L-System Motif Gen", MidiGenerativeCoreNode::Kind::LSystemNotes); }

void registerMidiGenerativeNodes6B(NodeRegistry& reg)
{
    register_midi_arp_pro(reg);
    register_midi_euclidean_midi(reg);
    register_midi_markov_melody(reg);
    register_midi_turing_machine(reg);
    register_midi_cellular_1d(reg);
    register_midi_l_system_notes(reg);
    registerMidiGenerativeNodes6BPart2(reg);
}

} // namespace plugit::nodes
