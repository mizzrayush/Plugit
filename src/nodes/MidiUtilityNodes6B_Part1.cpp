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

inline void pushMidiOut(PortView& out, const MidiEvent& ev) noexcept
{
    if (out.midiCount && *out.midiCount < out.midiEvents.size())
        out.midiEvents[(*out.midiCount)++] = ev;
}

// 1-6. Parameterized Core MIDI Routers / Filters / Mappers
class MidiTransformNode final : public NodeProcessor {
public:
    enum class Kind { ChannelRouter, NoteFilter, VelocityCurve, TransposePro, CcMapper, PitchBendScale };
    MidiTransformNode(const char* id, Kind k) : typeId_(id), kind_(k) {}

    const char* getTypeId() const noexcept override { return typeId_; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"midiIn", SignalType::Midi, false}, {"modCv", SignalType::CV, false},
            {"midiOut", SignalType::Midi, true}, {"altOut", SignalType::Midi, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"paramA", "Min / Src / Shift", -24.0f, 127.0f, 0.0f, 1.0f, ""},
            {"paramB", "Max / Dst / Curve", 0.0f, 127.0f, 127.0f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double, size_t) override {}
    void reset() noexcept override {}
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) pA_.store(v, std::memory_order_relaxed);
        else if (idx == 1) pB_.store(v, std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext&, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        *outputs[0].midiCount = 0;
        *outputs[1].midiCount = 0;
        const size_t mc = inputs[0].midiCount ? *inputs[0].midiCount : 0;
        const float pA = pA_.load(std::memory_order_relaxed);
        const float pB = pB_.load(std::memory_order_relaxed);
        const int shift = static_cast<int>(std::round(pA + inputs[1].audioOrCv[0] * 12.0f));
        for (size_t i = 0; i < mc; ++i) {
            MidiEvent ev = inputs[0].midiEvents[i];
            const uint8_t st = ev.status & 0xF0u;
            const uint8_t ch = ev.status & 0x0Fu;
            if (kind_ == Kind::ChannelRouter) {
                const uint8_t targetCh = static_cast<uint8_t>(std::clamp(static_cast<int>(std::round(pB)), 1, 16) - 1);
                if (static_cast<int>(pA) == 0 || static_cast<int>(ch) + 1 == static_cast<int>(std::round(pA))) {
                    ev.status = static_cast<uint8_t>(st | targetCh);
                    pushMidiOut(outputs[0], ev);
                } else {
                    pushMidiOut(outputs[1], ev);
                }
            } else if (kind_ == Kind::NoteFilter) {
                if (st == 0x90u || st == 0x80u) {
                    const int lo = std::clamp(static_cast<int>(std::round(pA)), 0, 127);
                    const int hi = std::clamp(static_cast<int>(std::round(pB)), 0, 127);
                    if (static_cast<int>(ev.data1) >= lo && static_cast<int>(ev.data1) <= hi)
                        pushMidiOut(outputs[0], ev);
                    else
                        pushMidiOut(outputs[1], ev);
                } else {
                    pushMidiOut(outputs[0], ev);
                }
            } else if (kind_ == Kind::VelocityCurve) {
                if (st == 0x90u && ev.data2 > 0) {
                    const float norm = static_cast<float>(ev.data2) / 127.0f;
                    const float gamma = std::clamp(0.3f + (pB / 127.0f) * 2.5f, 0.25f, 3.0f);
                    ev.data2 = static_cast<uint8_t>(std::clamp(static_cast<int>(std::round(std::pow(norm, gamma) * 127.0f)), 1, 127));
                }
                pushMidiOut(outputs[0], ev);
            } else if (kind_ == Kind::TransposePro) {
                if (st == 0x90u || st == 0x80u) {
                    const int oct = static_cast<int>(std::round(pB)) / 12 * 12;
                    ev.data1 = static_cast<uint8_t>(std::clamp(static_cast<int>(ev.data1) + shift + (oct - 60), 0, 127));
                }
                pushMidiOut(outputs[0], ev);
            } else if (kind_ == Kind::CcMapper) {
                if (st == 0xB0u && ev.data1 == static_cast<uint8_t>(std::clamp(static_cast<int>(std::round(pA)), 0, 127)))
                    ev.data1 = static_cast<uint8_t>(std::clamp(static_cast<int>(std::round(pB)), 0, 127));
                pushMidiOut(outputs[0], ev);
            } else { // PitchBendScale
                if (st == 0xE0u) {
                    const int raw = (static_cast<int>(ev.data2) << 7) | static_cast<int>(ev.data1);
                    const float scale = std::clamp(pB / 64.0f, 0.1f, 2.0f);
                    const int scaled = std::clamp(static_cast<int>(std::round(8192.0f + (static_cast<float>(raw) - 8192.0f) * scale)), 0, 16383);
                    ev.data1 = static_cast<uint8_t>(scaled & 0x7F);
                    ev.data2 = static_cast<uint8_t>((scaled >> 7) & 0x7F);
                }
                pushMidiOut(outputs[0], ev);
            }
        }
    }

private:
    const char* typeId_;
    Kind kind_;
    std::atomic<float> pA_{0.0f}, pB_{127.0f};
};

// 7-12. Stateful MIDI Utilities (CC Smoother, Aftertouch Map, Sustain Hold, Mono Legato, Voice Split, MPE Router)
class MidiStatefulUtilNode final : public NodeProcessor {
public:
    enum class Kind { CcSmoother, AftertouchMap, SustainHold, MonoLegato, VoiceSplit, MpeRouter };
    MidiStatefulUtilNode(const char* id, Kind k) : typeId_(id), kind_(k) {}

    const char* getTypeId() const noexcept override { return typeId_; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"midiIn", SignalType::Midi, false}, {"midiOut", SignalType::Midi, true},
            {"auxOut", SignalType::Midi, true}, {"cvOut", SignalType::CV, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"splitOrCc", "Split / CC / Smooth", 0.0f, 127.0f, 60.0f, 1.0f, "", "", 1.0f},
            {"mode", "Mode / Hold", 0.0f, 1.0f, 0.0f, 1.0f, "", "Normal|Active", 1.0f},
        };
        return kParams;
    }
    void prepare(double, size_t) override { reset(); }
    void reset() noexcept override { smoothCc_ = 0.0f; heldNote_ = -1; heldNotes_.fill(0); heldCount_ = 0; rrCh_ = 1; }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) pA_.store(std::clamp(std::round(v), 0.0f, 127.0f), std::memory_order_relaxed);
        else if (idx == 1) mode_.store(v >= 0.5f, std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        *outputs[0].midiCount = 0;
        *outputs[1].midiCount = 0;
        const size_t mc = inputs[0].midiCount ? *inputs[0].midiCount : 0;
        const float pA = pA_.load(std::memory_order_relaxed);
        const bool mode = mode_.load(std::memory_order_relaxed);
        const int paramInt = static_cast<int>(pA);

        for (size_t i = 0; i < mc; ++i) {
            MidiEvent ev = inputs[0].midiEvents[i];
            const uint8_t st = ev.status & 0xF0u;
            if (kind_ == Kind::CcSmoother) {
                if (st == 0xB0u && ev.data1 == static_cast<uint8_t>(paramInt))
                    targetCc_ = static_cast<float>(ev.data2) / 127.0f;
                pushMidiOut(outputs[0], ev);
            } else if (kind_ == Kind::AftertouchMap) {
                if (st == 0xD0u || st == 0xA0u) {
                    const uint8_t val = (st == 0xD0u) ? ev.data1 : ev.data2;
                    targetCc_ = static_cast<float>(val) / 127.0f;
                    pushMidiOut(outputs[0], MidiEvent{static_cast<uint8_t>(0xB0u | (ev.status & 0x0Fu)), static_cast<uint8_t>(paramInt), val, ev.sampleOffset});
                } else {
                    pushMidiOut(outputs[0], ev);
                }
            } else if (kind_ == Kind::SustainHold) {
                if (st == 0x90u && ev.data2 > 0) {
                    if (mode && heldNote_ >= 0 && heldNote_ != ev.data1)
                        pushMidiOut(outputs[0], MidiEvent{0x80, static_cast<uint8_t>(heldNote_), 0, ev.sampleOffset});
                    heldNote_ = ev.data1;
                    pushMidiOut(outputs[0], ev);
                } else if (st == 0x80u || (st == 0x90u && ev.data2 == 0)) {
                    if (!mode) pushMidiOut(outputs[0], ev);
                } else {
                    pushMidiOut(outputs[0], ev);
                }
            } else if (kind_ == Kind::MonoLegato) {
                if (st == 0x90u && ev.data2 > 0) {
                    if (heldNote_ >= 0 && heldNote_ != ev.data1)
                        pushMidiOut(outputs[0], MidiEvent{0x80, static_cast<uint8_t>(heldNote_), 0, ev.sampleOffset});
                    heldNote_ = ev.data1;
                    pushMidiOut(outputs[0], ev);
                } else if (st == 0x80u || (st == 0x90u && ev.data2 == 0)) {
                    if (ev.data1 == heldNote_) { heldNote_ = -1; pushMidiOut(outputs[0], ev); }
                } else {
                    pushMidiOut(outputs[0], ev);
                }
            } else if (kind_ == Kind::VoiceSplit) {
                if ((st == 0x90u || st == 0x80u) && ev.data1 >= static_cast<uint8_t>(paramInt))
                    pushMidiOut(outputs[1], ev);
                else
                    pushMidiOut(outputs[0], ev);
            } else { // MPE Round-Robin Channel Allocator (Ch 2..15)
                if (st == 0x90u && ev.data2 > 0) {
                    const uint8_t ch = rrCh_;
                    noteCh_[ev.data1] = ch;
                    rrCh_ = (rrCh_ >= 15) ? 2 : static_cast<uint8_t>(rrCh_ + 1);
                    ev.status = static_cast<uint8_t>(0x90u | (ch - 1));
                } else if (st == 0x80u || (st == 0x90u && ev.data2 == 0)) {
                    const uint8_t ch = noteCh_[ev.data1] > 0 ? noteCh_[ev.data1] : 2;
                    ev.status = static_cast<uint8_t>(0x80u | (ch - 1));
                }
                pushMidiOut(outputs[0], ev);
            }
        }
        const float coeff = std::clamp(pA / 127.0f * 0.96f, 0.0f, 0.98f);
        for (size_t i = 0; i < n; ++i) {
            smoothCc_ = targetCc_ * (1.0f - coeff) + smoothCc_ * coeff;
            outputs[2].audioOrCv[i] = smoothCc_;
        }
    }

private:
    const char* typeId_;
    Kind kind_;
    std::atomic<float> pA_{60.0f};
    float smoothCc_ = 0.0f, targetCc_ = 0.0f;
    std::atomic<bool> mode_{false};
    int heldNote_ = -1;
    std::array<uint8_t, 32> heldNotes_{};
    size_t heldCount_ = 0;
    std::array<uint8_t, 128> noteCh_{};
    uint8_t rrCh_ = 2;
};

} // namespace

template <typename NodeT, typename... Args>
void regMidi6B1(NodeRegistry& reg, const char* id, const char* name, Args... args)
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

void register_midi_channel_router(NodeRegistry& reg)   { regMidi6B1<MidiTransformNode>(reg, "midi.channel_router", "MIDI Channel Router", MidiTransformNode::Kind::ChannelRouter); }
void register_midi_keyzone_filter(NodeRegistry& reg)   { regMidi6B1<MidiTransformNode>(reg, "midi.keyzone_filter", "MIDI Keyzone Filter", MidiTransformNode::Kind::NoteFilter); }
void register_midi_velocity_curve(NodeRegistry& reg)   { regMidi6B1<MidiTransformNode>(reg, "midi.velocity_curve", "MIDI Velocity Curve", MidiTransformNode::Kind::VelocityCurve); }
void register_midi_transpose_pro(NodeRegistry& reg)    { regMidi6B1<MidiTransformNode>(reg, "midi.transpose_pro", "MIDI Transpose Pro", MidiTransformNode::Kind::TransposePro); }
void register_midi_cc_mapper(NodeRegistry& reg)        { regMidi6B1<MidiTransformNode>(reg, "midi.cc_mapper", "MIDI CC Remapper", MidiTransformNode::Kind::CcMapper); }
void register_midi_pitch_bend_scale(NodeRegistry& reg) { regMidi6B1<MidiTransformNode>(reg, "midi.pitch_bend_scale", "Pitch Bend Scaler", MidiTransformNode::Kind::PitchBendScale); }
void register_midi_cc_smoother(NodeRegistry& reg)      { regMidi6B1<MidiStatefulUtilNode>(reg, "midi.cc_smoother", "MIDI CC Smoother -> CV", MidiStatefulUtilNode::Kind::CcSmoother); }
void register_midi_aftertouch_map(NodeRegistry& reg)   { regMidi6B1<MidiStatefulUtilNode>(reg, "midi.aftertouch_map", "Aftertouch -> CC/CV", MidiStatefulUtilNode::Kind::AftertouchMap); }
void register_midi_sustain_hold(NodeRegistry& reg)     { regMidi6B1<MidiStatefulUtilNode>(reg, "midi.sustain_hold", "MIDI Drone/Latch Hold", MidiStatefulUtilNode::Kind::SustainHold); }
void register_midi_mono_legato(NodeRegistry& reg)      { regMidi6B1<MidiStatefulUtilNode>(reg, "midi.mono_legato", "MIDI Mono Legato", MidiStatefulUtilNode::Kind::MonoLegato); }
void register_midi_voice_split(NodeRegistry& reg)      { regMidi6B1<MidiStatefulUtilNode>(reg, "midi.voice_split", "MIDI Keyboard Split", MidiStatefulUtilNode::Kind::VoiceSplit); }
void register_midi_mpe_router(NodeRegistry& reg)       { regMidi6B1<MidiStatefulUtilNode>(reg, "midi.mpe_router", "MPE Round-Robin Router", MidiStatefulUtilNode::Kind::MpeRouter); }

void registerMidiUtilityNodes6BPart1(NodeRegistry& reg)
{
    register_midi_channel_router(reg);
    register_midi_keyzone_filter(reg);
    register_midi_velocity_curve(reg);
    register_midi_transpose_pro(reg);
    register_midi_cc_mapper(reg);
    register_midi_pitch_bend_scale(reg);
    register_midi_cc_smoother(reg);
    register_midi_aftertouch_map(reg);
    register_midi_sustain_hold(reg);
    register_midi_mono_legato(reg);
    register_midi_voice_split(reg);
    register_midi_mpe_router(reg);
}

} // namespace plugit::nodes
