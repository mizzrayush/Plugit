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

inline void emitCompMidi2(PortView& out, uint8_t status, uint8_t note, uint8_t vel, uint32_t off) noexcept
{
    if (out.midiCount && *out.midiCount < out.midiEvents.size())
        out.midiEvents[(*out.midiCount)++] = MidiEvent{status, note, vel, off};
}

// 6-10. Chord Inversion Voicer, Modal Interchange, Afro-Cuban Clave, Motif Mutation, Diatonic Harmony Quantizer
class CompTheoryTransformNode final : public NodeProcessor {
public:
    enum class Kind { InversionVoicer, ModalInterchange, RhythmClave, MotifMutate, HarmonyQuant };

    CompTheoryTransformNode(const char* id, Kind k) : typeId_(id), kind_(k) {}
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
            {"modeOrInv", "Inversion / Mutation", 0.0f, 4.0f, 1.0f, 1.0f, "", "", 1.0f},
            {"amount", "Interchange / Accent", 0.0f, 1.0f, 0.5f, 1.0f, ""},
        };
        return kParams;
    }

    void prepare(double sr, size_t) override { sr_ = std::max(8000.0, sr); reset(); }

    void reset() noexcept override
    {
        step_ = 0;
        prevClk_ = 0.0f;
        ph_ = 0.0f;
        motifLen_ = 0;
        motifCursor_ = 0;
        heldChord_.fill(-1);
        claveLastNote_ = -1;
    }

    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) key_.store(static_cast<int>(std::clamp(std::round(v), 0.0f, 11.0f)), std::memory_order_relaxed);
        else if (idx == 1) scale_.store(static_cast<int>(std::clamp(std::round(v), 0.0f, 11.0f)), std::memory_order_relaxed);
        else if (idx == 2) variant_.store(static_cast<int>(std::clamp(std::round(v), 0.0f, 4.0f)), std::memory_order_relaxed);
        else if (idx == 3) amount_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
    }

    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        // Afro-Cuban Claves: 3-2 Son, 2-3 Son, 3-2 Rumba, 6/8 Bembe, Bossa Nova
        static constexpr std::array<std::array<uint8_t, 16>, 5> kClaves = {{
            {1, 0, 0, 1, 0, 0, 1, 0, 0, 0, 1, 0, 1, 0, 0, 0},
            {0, 0, 1, 0, 1, 0, 0, 0, 1, 0, 0, 1, 0, 0, 1, 0},
            {1, 0, 0, 1, 0, 0, 0, 1, 0, 0, 1, 0, 1, 0, 0, 0},
            {1, 0, 1, 0, 1, 1, 0, 1, 0, 1, 0, 1, 0, 0, 1, 0},
            {1, 0, 0, 1, 0, 0, 1, 0, 0, 0, 1, 0, 0, 1, 0, 0},
        }};

        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        if (outputs[0].midiCount) *outputs[0].midiCount = 0;
        const size_t mc = inputs[0].midiCount ? *inputs[0].midiCount : 0;
        const int key = key_.load(std::memory_order_relaxed);
        const int scale = scale_.load(std::memory_order_relaxed);
        const int variant = variant_.load(std::memory_order_relaxed);
        const float amount = amount_.load(std::memory_order_relaxed);

        if (kind_ == Kind::HarmonyQuant || kind_ == Kind::ModalInterchange) {
            // Modal interchange borrows parallel minor/Lydian/Phrygian tones proportionally to amount
            const int effScale = (kind_ == Kind::ModalInterchange && amount > 0.45f)
                ? ((amount > 0.78f) ? 3 : ((scale == 0) ? 1 : 4))
                : scale;
            for (size_t i = 0; i < mc; ++i) {
                MidiEvent ev = inputs[0].midiEvents[i];
                const uint8_t st = ev.status & 0xF0u;
                if (st == 0x90u || st == 0x80u) {
                    const int q = MusicTheoryDb::snapNoteToScale(ev.data1, key, effScale);
                    ev.data1 = static_cast<uint8_t>(q);
                }
                emitCompMidi2(outputs[0], ev.status, ev.data1, ev.data2, ev.sampleOffset);
            }
            std::fill_n(outputs[1].audioOrCv.data(), n, static_cast<float>(key - 12) / 12.0f);
            return;
        }

        if (kind_ == Kind::InversionVoicer) {
            for (size_t i = 0; i < mc; ++i) {
                const auto& ev = inputs[0].midiEvents[i];
                const uint8_t st = ev.status & 0xF0u;
                if (st == 0x90u && ev.data2 > 0) {
                    for (int& h : heldChord_) {
                        if (h >= 0) { emitCompMidi2(outputs[0], 0x80, static_cast<uint8_t>(h), 0, ev.sampleOffset); h = -1; }
                    }
                    std::array<int, 4> ivals{};
                    MusicTheoryDb::buildChordIntervals(static_cast<int>(std::round(amount * 7.0f)), ivals);
                    const int root = MusicTheoryDb::snapNoteToScale(ev.data1, key, scale);
                    for (size_t v = 0; v < 4; ++v) {
                        const int octShift = (static_cast<int>(v) < variant) ? 12 : 0;
                        const int note = std::clamp(root + ivals[v] + octShift, 24, 114);
                        heldChord_[v] = note;
                        emitCompMidi2(outputs[0], 0x90, static_cast<uint8_t>(note), ev.data2, ev.sampleOffset);
                    }
                } else if (st == 0x80u || (st == 0x90u && ev.data2 == 0)) {
                    for (int& h : heldChord_) {
                        if (h >= 0) { emitCompMidi2(outputs[0], 0x80, static_cast<uint8_t>(h), 0, ev.sampleOffset); h = -1; }
                    }
                }
            }
            std::fill_n(outputs[1].audioOrCv.data(), n, static_cast<float>(variant) / 4.0f);
            return;
        }

        if (kind_ == Kind::MotifMutate) {
            for (size_t i = 0; i < mc; ++i) {
                MidiEvent ev = inputs[0].midiEvents[i];
                const uint8_t st = ev.status & 0xF0u;
                if (st == 0x90u && ev.data2 > 0) {
                    if (motifLen_ < 8) {
                        motifNotes_[motifLen_++] = ev.data1;
                    } else {
                        const int pivot = motifNotes_[0];
                        const int raw = motifNotes_[motifCursor_ % motifLen_];
                        int transformed = raw;
                        if (variant == 1) transformed = pivot - (raw - pivot);            // Melodic inversion
                        else if (variant == 2) transformed = motifNotes_[(motifLen_ - 1) - (motifCursor_ % motifLen_)]; // Retrograde
                        else if (variant >= 3) transformed = raw + (amount > 0.5f ? 7 : 5); // Diatonic sequence shift
                        motifCursor_ = (motifCursor_ + 1) % motifLen_;
                        ev.data1 = static_cast<uint8_t>(MusicTheoryDb::snapNoteToScale(transformed, key, scale));
                    }
                }
                emitCompMidi2(outputs[0], ev.status, ev.data1, ev.data2, ev.sampleOffset);
            }
            std::fill_n(outputs[1].audioOrCv.data(), n, static_cast<float>(motifCursor_) / 8.0f);
            return;
        }

        // RhythmClave clocked generator
        const float srF = static_cast<float>(sr_);
        const float stepHz = std::max(1.0f, (static_cast<float>(ctx.bpm) / 60.0f) * 4.0f);
        for (size_t i = 0; i < n; ++i) {
            bool tick = false;
            const float clk = inputs[1].audioOrCv[i];
            if (clk > 0.5f && prevClk_ <= 0.5f) tick = true;
            prevClk_ = clk;
            ph_ += stepHz / srF;
            if (ph_ >= 1.0f) { ph_ -= 1.0f; tick = true; }

            if (tick) {
                ++step_;
                const size_t claveIdx = static_cast<size_t>(std::clamp(variant, 0, 4));
                if (kClaves[claveIdx][static_cast<size_t>(step_ % 16)] != 0) {
                    if (claveLastNote_ >= 0)
                        emitCompMidi2(outputs[0], 0x80, static_cast<uint8_t>(claveLastNote_), 0, static_cast<uint32_t>(i));
                    const int note = 60 + key + ((step_ % 8 == 0) ? 0 : 7);
                    claveLastNote_ = std::clamp(note, 36, 96);
                    const uint8_t vel = static_cast<uint8_t>(std::clamp(static_cast<int>(80 + amount * 45), 60, 127));
                    emitCompMidi2(outputs[0], 0x90, static_cast<uint8_t>(claveLastNote_), vel, static_cast<uint32_t>(i));
                }
            }
            outputs[1].audioOrCv[i] = static_cast<float>(key) / 12.0f;
        }
    }

private:
    const char* typeId_;
    Kind kind_;
    double sr_ = 48000.0;
    std::atomic<int> key_{0}, scale_{0}, variant_{1};
    int step_ = 0;
    std::atomic<float> amount_{0.5f};
    float prevClk_ = 0.0f, ph_ = 0.0f;
    std::array<int, 4> heldChord_{-1, -1, -1, -1};
    std::array<int, 8> motifNotes_{60, 62, 64, 67, 69, 67, 64, 60};
    size_t motifLen_ = 0, motifCursor_ = 0;
    int claveLastNote_ = -1;
};

} // namespace

template <typename NodeT, typename... Args>
void regComp6B2(NodeRegistry& reg, const char* id, const char* name, Args... args)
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

void register_comp_inversion_voicer(NodeRegistry& reg)  { regComp6B2<CompTheoryTransformNode>(reg, "comp.inversion_voicer", "Chord Inversion Voicer", CompTheoryTransformNode::Kind::InversionVoicer); }
void register_comp_modal_interchange(NodeRegistry& reg) { regComp6B2<CompTheoryTransformNode>(reg, "comp.modal_interchange", "Modal Interchange", CompTheoryTransformNode::Kind::ModalInterchange); }
void register_comp_rhythm_clave(NodeRegistry& reg)      { regComp6B2<CompTheoryTransformNode>(reg, "comp.rhythm_clave", "Afro-Cuban Clave Gen", CompTheoryTransformNode::Kind::RhythmClave); }
void register_comp_motif_mutate(NodeRegistry& reg)      { regComp6B2<CompTheoryTransformNode>(reg, "comp.motif_mutate", "Motif Mutation Engine", CompTheoryTransformNode::Kind::MotifMutate); }
void register_comp_harmony_quant(NodeRegistry& reg)     { regComp6B2<CompTheoryTransformNode>(reg, "comp.harmony_quant", "Diatonic Harmony Quantizer", CompTheoryTransformNode::Kind::HarmonyQuant); }

void registerCompositionalNodes6BPart2(NodeRegistry& reg)
{
    register_comp_inversion_voicer(reg);
    register_comp_modal_interchange(reg);
    register_comp_rhythm_clave(reg);
    register_comp_motif_mutate(reg);
    register_comp_harmony_quant(reg);
}

} // namespace plugit::nodes
