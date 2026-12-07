#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/SelectiveNodes.h"
#include "plugit/core/dsp/CompositionalTheory6B.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>

namespace plugit::nodes {

using namespace plugit::core;
using namespace plugit::core::dsp;

namespace {

inline void emitGenMidi2(PortView& out, uint8_t status, uint8_t note, uint8_t vel, uint32_t off) noexcept
{
    if (out.midiCount && *out.midiCount < out.midiEvents.size())
        out.midiEvents[(*out.midiCount)++] = MidiEvent{status, note, vel, off};
}

// 7-12. Probability Gate, Ratchet Repeater, Polyrhythm MIDI Gen, Brownian Pitch Walk, Scale Walker, Density Thinner
class MidiGenerativeModNode final : public NodeProcessor {
public:
    enum class Kind { ProbGate, RatchetRepeat, PolyrhythmGen, BrownianPitch, ScaleWalker, DensityThin };

    MidiGenerativeModNode(const char* id, Kind k) : typeId_(id), kind_(k) {}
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
            {"rateHz", "Rate / Steps", 1.0f, 32.0f, 8.0f, 1.0f, ""},
            {"prob", "Prob / Keep Ratio", 0.0f, 1.0f, 0.72f, 1.0f, ""},
            {"rootNote", "Root MIDI Note", 24.0f, 84.0f, 60.0f, 1.0f, "", "", 1.0f},
            {"subdiv", "Repeats / Ratio B", 1.0f, 16.0f, 3.0f, 1.0f, "", "", 1.0f},
            {"scale", "Scale Mode", 0.0f, 11.0f, 0.0f, 1.0f, "", "Ion|Aeo|Dor|Phr|Lyd|Mix|HarM|MelM|MajP|MinP|WT|PhrD", 1.0f},
        };
        return kParams;
    }

    void prepare(double sr, size_t) override { sr_ = std::max(8000.0, sr); reset(); }

    void reset() noexcept override
    {
        stepPh_ = 0.0f;
        polyPhB_ = 0.0f;
        prevClk_ = 0.0f;
        walkNote_ = root_.load(std::memory_order_relaxed);
        walkResetPending_.store(false, std::memory_order_relaxed);
        prevOutNote_ = -1;
        thinCounter_ = 0;
        ratchetRemSamples_ = 0;
        ratchetRemainCount_ = 0;
        ratchetSpacing_ = 1200;
        ratchetNote_ = 60;
        ratchetVel_ = 100;
    }

    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) rate_.store(std::clamp(v, 1.0f, 32.0f), std::memory_order_relaxed);
        else if (idx == 1) prob_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
        else if (idx == 2) { const int r = static_cast<int>(std::clamp(std::round(v), 24.0f, 84.0f)); root_.store(r, std::memory_order_relaxed); walkResetPending_.store(true, std::memory_order_release); }
        else if (idx == 3) pulses_.store(static_cast<int>(std::clamp(std::round(v), 1.0f, 16.0f)), std::memory_order_relaxed);
        else if (idx == 4) scale_.store(static_cast<int>(std::clamp(std::round(v), 0.0f, 11.0f)), std::memory_order_relaxed);
    }

    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        if (outputs[0].midiCount) *outputs[0].midiCount = 0;
        const size_t mc = inputs[0].midiCount ? *inputs[0].midiCount : 0;
        const float rate = rate_.load(std::memory_order_relaxed);
        const float prob = prob_.load(std::memory_order_relaxed);
        const int root = root_.load(std::memory_order_relaxed);
        if (walkResetPending_.exchange(false, std::memory_order_acq_rel))
            walkNote_ = root;
        const int pulses = pulses_.load(std::memory_order_relaxed);
        const int scale = scale_.load(std::memory_order_relaxed);

        if (kind_ == Kind::ProbGate || kind_ == Kind::DensityThin || kind_ == Kind::RatchetRepeat) {
            for (size_t i = 0; i < mc; ++i) {
                const auto& ev = inputs[0].midiEvents[i];
                const uint8_t st = ev.status & 0xF0u;
                if (st == 0x90u && ev.data2 > 0) {
                    if (kind_ == Kind::RatchetRepeat) {
                        emitGenMidi2(outputs[0], 0x90, ev.data1, ev.data2, ev.sampleOffset);
                        ratchetNote_ = ev.data1;
                        ratchetVel_ = ev.data2;
                        ratchetRemainCount_ = std::max(0, std::clamp(pulses, 1, 8) - 1);
                        const float beatSec = 60.0f / std::max(30.0f, static_cast<float>(ctx.bpm));
                        ratchetSpacing_ = std::max(64, static_cast<int>((beatSec * static_cast<float>(sr_)) / std::max(2, pulses * 2)));
                        ratchetRemSamples_ = ratchetSpacing_;
                    } else if (kind_ == Kind::DensityThin) {
                        ++thinCounter_;
                        const int modN = std::max(1, static_cast<int>(std::round(1.0f / std::max(0.125f, prob))));
                        if ((thinCounter_ % modN) == 0)
                            emitGenMidi2(outputs[0], ev.status, ev.data1, ev.data2, ev.sampleOffset);
                    } else {
                        rng_ = rng_ * 1664525u + 1013904223u;
                        const float r = static_cast<float>(rng_ >> 8) / 16777216.0f;
                        if (r <= prob)
                            emitGenMidi2(outputs[0], ev.status, ev.data1, ev.data2, ev.sampleOffset);
                    }
                } else {
                    emitGenMidi2(outputs[0], ev.status, ev.data1, ev.data2, ev.sampleOffset);
                }
            }

            // Sample-accurate ratchet sub-repeats across subblocks (no heap allocation)
            for (size_t s = 0; s < n; ++s) {
                float g = (outputs[0].midiCount && *outputs[0].midiCount > 0) ? 1.0f : 0.0f;
                if (kind_ == Kind::RatchetRepeat && ratchetRemainCount_ > 0) {
                    if (--ratchetRemSamples_ <= 0) {
                        emitGenMidi2(outputs[0], 0x80, ratchetNote_, 0, static_cast<uint32_t>(s));
                        const uint8_t decVel = static_cast<uint8_t>(std::max(32, static_cast<int>(ratchetVel_) - ratchetRemainCount_ * 8));
                        emitGenMidi2(outputs[0], 0x90, ratchetNote_, decVel, static_cast<uint32_t>(s));
                        --ratchetRemainCount_;
                        ratchetRemSamples_ = ratchetSpacing_;
                        g = 1.0f;
                    }
                }
                outputs[1].audioOrCv[s] = g;
            }
            return;
        }

        const float srF = static_cast<float>(sr_);
        const float hzA = std::max(0.5f, rate * (static_cast<float>(ctx.bpm) / 120.0f));
        const float hzB = std::max(0.5f, static_cast<float>(pulses) * (static_cast<float>(ctx.bpm) / 120.0f));

        for (size_t i = 0; i < n; ++i) {
            bool tickA = false;
            bool tickB = false;
            const float clk = inputs[1].audioOrCv[i];
            if (clk > 0.5f && prevClk_ <= 0.5f) tickA = true;
            prevClk_ = clk;
            stepPh_ += hzA / srF;
            if (stepPh_ >= 1.0f) { stepPh_ -= 1.0f; tickA = true; }
            polyPhB_ += hzB / srF;
            if (polyPhB_ >= 1.0f) { polyPhB_ -= 1.0f; tickB = true; }

            float gate = 0.0f;
            if (tickA || (kind_ == Kind::PolyrhythmGen && tickB)) {
                if (kind_ == Kind::PolyrhythmGen) {
                    const int note = tickA ? root : (root + 7);
                    const uint8_t vel = tickA ? 112 : 88;
                    if (prevOutNote_ >= 0) emitGenMidi2(outputs[0], 0x80, static_cast<uint8_t>(prevOutNote_), 0, static_cast<uint32_t>(i));
                    prevOutNote_ = std::clamp(note, 24, 112);
                    emitGenMidi2(outputs[0], 0x90, static_cast<uint8_t>(prevOutNote_), vel, static_cast<uint32_t>(i));
                    gate = 1.0f;
                } else {
                    rng_ = rng_ * 1664525u + 1013904223u;
                    const float u = static_cast<float>(rng_ >> 8) / 16777216.0f;
                    int delta = (u < 0.5f) ? -2 : 2;
                    if (kind_ == Kind::BrownianPitch) delta = static_cast<int>(std::round((u - 0.5f) * (2.0f + prob * 10.0f)));
                    else delta = (u < prob) ? 2 : -1;
                    walkNote_ = std::clamp(walkNote_ + delta, std::max(24, root - 12), std::min(108, root + 19));
                    const int snapped = MusicTheoryDb::snapNoteToScale(walkNote_, root % 12, scale);
                    if (prevOutNote_ >= 0) emitGenMidi2(outputs[0], 0x80, static_cast<uint8_t>(prevOutNote_), 0, static_cast<uint32_t>(i));
                    prevOutNote_ = snapped;
                    emitGenMidi2(outputs[0], 0x90, static_cast<uint8_t>(snapped), 100, static_cast<uint32_t>(i));
                    gate = 1.0f;
                }
            }
            outputs[1].audioOrCv[i] = gate;
        }
    }

private:
    const char* typeId_;
    Kind kind_;
    double sr_ = 48000.0;
    std::atomic<float> rate_{8.0f}, prob_{0.72f};
    float stepPh_ = 0.0f, polyPhB_ = 0.0f, prevClk_ = 0.0f;
    std::atomic<int> root_{60}, pulses_{3}, scale_{0};
    std::atomic<bool> walkResetPending_{false};
    int walkNote_ = 60, prevOutNote_ = -1, thinCounter_ = 0;
    int ratchetRemSamples_ = 0, ratchetRemainCount_ = 0, ratchetSpacing_ = 1200;
    uint8_t ratchetNote_ = 60, ratchetVel_ = 100;
    uint32_t rng_ = 987654321u;
};

} // namespace

template <typename NodeT, typename... Args>
void regGen6B2(NodeRegistry& reg, const char* id, const char* name, Args... args)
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

void register_midi_prob_gate(NodeRegistry& reg)      { regGen6B2<MidiGenerativeModNode>(reg, "midi.prob_gate", "Probability Gate", MidiGenerativeModNode::Kind::ProbGate); }
void register_midi_ratchet_repeat(NodeRegistry& reg) { regGen6B2<MidiGenerativeModNode>(reg, "midi.ratchet_repeat", "Note Ratchet Repeater", MidiGenerativeModNode::Kind::RatchetRepeat); }
void register_midi_polyrhythm_gen(NodeRegistry& reg) { regGen6B2<MidiGenerativeModNode>(reg, "midi.polyrhythm_gen", "Polyrhythm MIDI Gen", MidiGenerativeModNode::Kind::PolyrhythmGen); }
void register_midi_brownian_pitch(NodeRegistry& reg) { regGen6B2<MidiGenerativeModNode>(reg, "midi.brownian_pitch", "Brownian Pitch Walk", MidiGenerativeModNode::Kind::BrownianPitch); }
void register_midi_scale_walker(NodeRegistry& reg)   { regGen6B2<MidiGenerativeModNode>(reg, "midi.scale_walker", "Scale Walker", MidiGenerativeModNode::Kind::ScaleWalker); }
void register_midi_density_thin(NodeRegistry& reg)   { regGen6B2<MidiGenerativeModNode>(reg, "midi.density_thin", "MIDI Density Thinner", MidiGenerativeModNode::Kind::DensityThin); }

void registerMidiGenerativeNodes6BPart2(NodeRegistry& reg)
{
    register_midi_prob_gate(reg);
    register_midi_ratchet_repeat(reg);
    register_midi_polyrhythm_gen(reg);
    register_midi_brownian_pitch(reg);
    register_midi_scale_walker(reg);
    register_midi_density_thin(reg);
}

} // namespace plugit::nodes
