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

void registerCompositionalNodes6BPart2(NodeRegistry&);

namespace {

inline void emitCompMidi1(PortView& out, uint8_t status, uint8_t note, uint8_t vel, uint32_t off) noexcept
{
    if (out.midiCount && *out.midiCount < out.midiEvents.size())
        out.midiEvents[(*out.midiCount)++] = MidiEvent{status, note, vel, off};
}

class CompHarmonicFlowNode final : public NodeProcessor {
public:
    enum class Kind { ChordProg, VoiceLeader, Counterpoint, BasslineGen, CadenceEngine };

    CompHarmonicFlowNode(const char* id, Kind k) : typeId_(id), kind_(k) {}
    const char* getTypeId() const noexcept override { return typeId_; }

    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"midiIn", SignalType::Midi, false}, {"clockCv", SignalType::CV, false},
            {"midiOut", SignalType::Midi, true}, {"rootPitchCv", SignalType::CV, true},
        };
        return kPorts;
    }

    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"key", "Root Key (C-B)", 0.0f, 11.0f, 0.0f, 1.0f, "", "", 1.0f},
            {"scale", "Scale Mode", 0.0f, 11.0f, 0.0f, 1.0f, "", "Ion|Aeo|Dor|Phr|Lyd|Mix|HarM|MelM|MajP|MinP|WT|PhrD", 1.0f},
            {"progPreset", "Progression / Style", 0.0f, 5.0f, 0.0f, 1.0f, "", "I-V-vi-IV|ii-V-I|i-VI-III-VII|Axis|Andalusian|Coltrane", 1.0f},
            {"octave", "Octave", 2.0f, 6.0f, 4.0f, 1.0f, "", "", 1.0f},
            {"tension", "Voicing / Dissonance", 0.0f, 1.0f, 0.4f, 1.0f, ""},
        };
        return kParams;
    }

    void prepare(double sr, size_t) override { sr_ = std::max(8000.0, sr); reset(); }

    void reset() noexcept override
    {
        barBeat_ = 0;
        prevClk_ = 0.0f;
        autoPh_ = 0.0f;
        activeChord_.fill(-1);
        activeCounter_ = -1;
        voiceSolver_.reset();
        counterSolver_.reset();
    }

    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) key_.store(static_cast<int>(std::clamp(std::round(v), 0.0f, 11.0f)), std::memory_order_relaxed);
        else if (idx == 1) scale_.store(static_cast<int>(std::clamp(std::round(v), 0.0f, 11.0f)), std::memory_order_relaxed);
        else if (idx == 2) style_.store(static_cast<int>(std::clamp(std::round(v), 0.0f, 5.0f)), std::memory_order_relaxed);
        else if (idx == 3) oct_.store(static_cast<int>(std::clamp(std::round(v), 2.0f, 6.0f)), std::memory_order_relaxed);
        else if (idx == 4) tension_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
    }

    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        // Progression semitone offsets & chord qualities per bar
        static constexpr int kProgRoots[6][4] = {
            {0, 7, 9, 5},   // I-V-vi-IV
            {2, 7, 0, 9},   // ii-V-I-vi
            {0, 8, 3, 10},  // i-VI-III-VII
            {0, 5, 9, 7},   // I-IV-vi-V
            {9, 7, 5, 4},   // Andalusian i-VII-VI-V
            {0, 4, 8, 0},   // Coltrane major-third cycle
        };
        static constexpr int kProgChords[6][4] = {
            {0, 4, 1, 2},   // Maj, Dom7, Min, Maj7
            {3, 4, 2, 3},   // Min7, Dom7, Maj7, Min7
            {1, 2, 0, 4},   // Min, Maj7, Maj, Dom7
            {2, 6, 3, 5},   // Maj7, Add9, Min7, Sus4
            {1, 0, 2, 4},   // Min, Maj, Maj7, Dom7
            {2, 4, 2, 4},   // Giant Steps changes
        };

        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        if (outputs[0].midiCount) *outputs[0].midiCount = 0;
        const int key = key_.load(std::memory_order_relaxed);
        const int scale = scale_.load(std::memory_order_relaxed);
        const int style = style_.load(std::memory_order_relaxed);
        const int oct = oct_.load(std::memory_order_relaxed);
        const float tension = tension_.load(std::memory_order_relaxed);

        if (kind_ == Kind::Counterpoint) {
            const size_t mc = inputs[0].midiCount ? *inputs[0].midiCount : 0;
            for (size_t i = 0; i < mc; ++i) {
                MidiEvent ev = inputs[0].midiEvents[i];
                const uint8_t st = ev.status & 0xF0u;
                if (st == 0x90u && ev.data2 > 0) {
                    const int cantus = MusicTheoryDb::snapNoteToScale(ev.data1, key, scale);
                    emitCompMidi1(outputs[0], 0x90, static_cast<uint8_t>(cantus), ev.data2, ev.sampleOffset);
                    if (activeCounter_ >= 0)
                        emitCompMidi1(outputs[0], 0x80, static_cast<uint8_t>(activeCounter_), 0, ev.sampleOffset);
                    activeCounter_ = counterSolver_.computeCounterNote(cantus, key, scale, tension);
                    const uint8_t cVel = static_cast<uint8_t>(std::clamp(static_cast<int>(ev.data2 * (0.72f + 0.25f * tension)), 20, 127));
                    emitCompMidi1(outputs[0], 0x90, static_cast<uint8_t>(activeCounter_), cVel, ev.sampleOffset);
                } else if (st == 0x80u || (st == 0x90u && ev.data2 == 0)) {
                    const int cantus = MusicTheoryDb::snapNoteToScale(ev.data1, key, scale);
                    emitCompMidi1(outputs[0], 0x80, static_cast<uint8_t>(cantus), 0, ev.sampleOffset);
                    if (activeCounter_ >= 0) {
                        emitCompMidi1(outputs[0], 0x80, static_cast<uint8_t>(activeCounter_), 0, ev.sampleOffset);
                        activeCounter_ = -1;
                    }
                } else {
                    emitCompMidi1(outputs[0], ev.status, ev.data1, ev.data2, ev.sampleOffset);
                }
            }
            const float rootCv = static_cast<float>((oct - 5) * 12 + key) / 12.0f;
            std::fill_n(outputs[1].audioOrCv.data(), n, rootCv);
            return;
        }

        if (kind_ == Kind::VoiceLeader) {
            const size_t mc = inputs[0].midiCount ? *inputs[0].midiCount : 0;
            for (size_t i = 0; i < mc; ++i) {
                const auto& ev = inputs[0].midiEvents[i];
                const uint8_t st = ev.status & 0xF0u;
                if (st == 0x90u && ev.data2 > 0) {
                    for (int& h : activeChord_) {
                        if (h >= 0) {
                            emitCompMidi1(outputs[0], 0x80, static_cast<uint8_t>(h), 0, ev.sampleOffset);
                            h = -1;
                        }
                    }
                    const int cKind = std::clamp(static_cast<int>(std::round(tension * 7.0f)), 0, 7);
                    std::array<int, 4> voiced{};
                    voiceSolver_.solveChord(static_cast<int>(ev.data1), cKind, voiced);
                    for (size_t v = 0; v < 4; ++v) {
                        activeChord_[v] = voiced[v];
                        emitCompMidi1(outputs[0], 0x90, static_cast<uint8_t>(voiced[v]), ev.data2, ev.sampleOffset);
                    }
                } else if (st == 0x80u || (st == 0x90u && ev.data2 == 0)) {
                    for (int& h : activeChord_) {
                        if (h >= 0) {
                            emitCompMidi1(outputs[0], 0x80, static_cast<uint8_t>(h), 0, ev.sampleOffset);
                            h = -1;
                        }
                    }
                }
            }
            const float rootCv = static_cast<float>((oct - 5) * 12 + key) / 12.0f;
            std::fill_n(outputs[1].audioOrCv.data(), n, rootCv);
            return;
        }

        const float srF = static_cast<float>(sr_);
        const float stepHz = std::max(0.5f, (static_cast<float>(ctx.bpm) / 60.0f) * 2.0f);
        int curBar = (barBeat_ / 4) % 4;

        for (size_t i = 0; i < n; ++i) {
            bool tick = false;
            const float clk = inputs[1].audioOrCv[i];
            if (clk > 0.5f && prevClk_ <= 0.5f) tick = true;
            prevClk_ = clk;
            autoPh_ += stepHz / srF;
            if (autoPh_ >= 1.0f) { autoPh_ -= 1.0f; tick = true; }

            if (tick) {
                ++barBeat_;
                curBar = (barBeat_ / 4) % 4;
                const int rootMidi = oct * 12 + key + kProgRoots[style][curBar];
                const int chordKind = kProgChords[style][curBar];

                if (kind_ == Kind::BasslineGen) {
                    if (activeChord_[0] >= 0)
                        emitCompMidi1(outputs[0], 0x80, static_cast<uint8_t>(activeChord_[0]), 0, static_cast<uint32_t>(i));
                    // Walking bass: beat 0 root, beat 1 third, beat 2 fifth, beat 3 chromatic approach to next bar root
                    const int nextRoot = oct * 12 + key + kProgRoots[style][(curBar + 1) % 4];
                    int walkOff = 0;
                    const int sub = barBeat_ % 4;
                    if (sub == 1) walkOff = (chordKind == 1 || chordKind == 3) ? 3 : 4;
                    else if (sub == 2) walkOff = 7;
                    else if (sub == 3) walkOff = (nextRoot - rootMidi) + ((tension > 0.5f) ? -1 : -2);
                    const int bass = MusicTheoryDb::snapNoteToScale(rootMidi - 24 + walkOff, key, scale);
                    activeChord_[0] = std::clamp(bass, 24, 67);
                    emitCompMidi1(outputs[0], 0x90, static_cast<uint8_t>(activeChord_[0]), (sub == 0) ? 116 : 94, static_cast<uint32_t>(i));
                } else {
                    const bool isCadenceTurnaround = (kind_ == Kind::CadenceEngine && (barBeat_ % 4 == 2 || barBeat_ % 4 == 0));
                    if (barBeat_ % 4 == 0 || isCadenceTurnaround) {
                        for (int& h : activeChord_) {
                            if (h >= 0) {
                                emitCompMidi1(outputs[0], 0x80, static_cast<uint8_t>(h), 0, static_cast<uint32_t>(i));
                                h = -1;
                            }
                        }
                        const int targetKind = (kind_ == Kind::CadenceEngine && (barBeat_ % 4 == 2)) ? 4 : chordKind; // V7 tension
                        const int targetRoot = (kind_ == Kind::CadenceEngine && (barBeat_ % 4 == 2)) ? (oct * 12 + key + 7) : rootMidi;
                        std::array<int, 4> voiced{};
                        voiceSolver_.solveChord(targetRoot, targetKind, voiced);
                        const size_t numVoices = (tension > 0.35f) ? 4u : 3u;
                        for (size_t v = 0; v < numVoices; ++v) {
                            activeChord_[v] = voiced[v];
                            emitCompMidi1(outputs[0], 0x90, static_cast<uint8_t>(voiced[v]), static_cast<uint8_t>(92 + v * 4), static_cast<uint32_t>(i));
                        }
                    }
                }
            }
            const float rootCv = static_cast<float>((oct - 5) * 12 + key + kProgRoots[style][curBar]) / 12.0f;
            outputs[1].audioOrCv[i] = rootCv;
        }
    }

private:
    const char* typeId_;
    Kind kind_;
    double sr_ = 48000.0;
    std::atomic<int> key_{0}, scale_{0}, style_{0}, oct_{4};
    int barBeat_ = 0;
    std::atomic<float> tension_{0.4f};
    float prevClk_ = 0.0f, autoPh_ = 0.0f;
    int activeCounter_ = -1;
    std::array<int, 4> activeChord_{-1, -1, -1, -1};
    VoiceLeadingSolver voiceSolver_;
    CounterpointSolver counterSolver_;
};

} // namespace

template <typename NodeT, typename... Args>
void regComp6B1(NodeRegistry& reg, const char* id, const char* name, Args... args)
{
    NodeT proto(id, args...);
    auto ports = proto.getPorts();
    auto params = proto.getParameters();
    NodeMetadata meta{
        .typeId = id, .displayName = name, .category = "Composition",
        .ports = std::vector<PortDescriptor>(ports.begin(), ports.end()),
        .parameters = std::vector<ParameterDescriptor>(params.begin(), params.end()),
    };
    reg.registerNode(std::move(meta), [id, args...]() { return std::make_unique<NodeT>(id, args...); });
}

void register_comp_chord_prog(NodeRegistry& reg)     { regComp6B1<CompHarmonicFlowNode>(reg, "comp.chord_prog", "Chord Progression Engine", CompHarmonicFlowNode::Kind::ChordProg); }
void register_comp_voice_leader(NodeRegistry& reg)   { regComp6B1<CompHarmonicFlowNode>(reg, "comp.voice_leader", "Voice Leading Voicer", CompHarmonicFlowNode::Kind::VoiceLeader); }
void register_comp_counterpoint(NodeRegistry& reg)   { regComp6B1<CompHarmonicFlowNode>(reg, "comp.counterpoint", "Counterpoint Harmonizer", CompHarmonicFlowNode::Kind::Counterpoint); }
void register_comp_bassline_gen(NodeRegistry& reg)   { regComp6B1<CompHarmonicFlowNode>(reg, "comp.bassline_gen", "Walking Bassline Gen", CompHarmonicFlowNode::Kind::BasslineGen); }
void register_comp_cadence_engine(NodeRegistry& reg) { regComp6B1<CompHarmonicFlowNode>(reg, "comp.cadence_engine", "Cadence Resolver", CompHarmonicFlowNode::Kind::CadenceEngine); }

void registerCompositionalNodes6B(NodeRegistry& reg)
{
    register_comp_chord_prog(reg);
    register_comp_voice_leader(reg);
    register_comp_counterpoint(reg);
    register_comp_bassline_gen(reg);
    register_comp_cadence_engine(reg);
    registerCompositionalNodes6BPart2(reg);
}

} // namespace plugit::nodes
