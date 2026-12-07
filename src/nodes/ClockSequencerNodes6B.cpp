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

void registerClockSequencerNodes6BPart2(NodeRegistry&);

namespace {

// 1-6. Step Sequencers (16/32-Step, Piano Roll Mini, Drum Grid 8-Track, CV Automation, Trigger Matrix)
class PatternSequencerNode final : public NodeProcessor {
public:
    enum class Kind { Step16, Step32, PianoRollMini, DrumGrid8, CvAutomation, TriggerMatrix };

    PatternSequencerNode(const char* id, Kind k) : typeId_(id), kind_(k)
    {
        engine_.initPresets();
        liveStep_.store(0, std::memory_order_relaxed);
    }

    const char* getTypeId() const noexcept override { return typeId_; }

    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"clockIn", SignalType::CV, false}, {"resetIn", SignalType::CV, false},
            {"midiOut", SignalType::Midi, true}, {"pitchCv", SignalType::CV, true}, {"gateCv", SignalType::CV, true},
        };
        return kPorts;
    }

    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"steps", "Pattern Length", 1.0f, 32.0f, 16.0f, 1.0f, "", "", 1.0f},
            {"rateDiv", "Rate Multiplier", 1.0f, 16.0f, 4.0f, 1.0f, "", "", 1.0f},
            {"rootNote", "Base MIDI Note", 24.0f, 84.0f, 48.0f, 1.0f, "", "", 1.0f},
            {"gateLen", "Gate Length", 0.1f, 0.95f, 0.55f, 1.0f, ""},
            {"probOrSwing", "Step Prob / Slide", 0.0f, 1.0f, 0.92f, 1.0f, ""},
        };
        return kParams;
    }

    void prepare(double sr, size_t) override { sr_ = std::max(8000.0, sr); reset(); }

    void reset() noexcept override
    {
        ph_ = 0.0f;
        curStep_ = 0;
        prevClk_ = 0.0f;
        prevRst_ = 0.0f;
        lastNote_ = -1;
        smoothPitchCv_ = 0.0f;
        drumActive_.fill(-1);
    }

    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) steps_.store(static_cast<int>(std::clamp(std::round(v), 1.0f, 32.0f)), std::memory_order_relaxed);
        else if (idx == 1) rateDiv_.store(std::clamp(v, 1.0f, 16.0f), std::memory_order_relaxed);
        else if (idx == 2) rootNote_.store(static_cast<int>(std::clamp(std::round(v), 24.0f, 84.0f)), std::memory_order_relaxed);
        else if (idx == 3) gateLen_.store(std::clamp(v, 0.1f, 0.95f), std::memory_order_relaxed);
        else if (idx == 4) probOrSlide_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
    }

    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        static constexpr std::array<uint8_t, 8> kGmDrums = {36, 38, 42, 46, 39, 45, 37, 51};
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        if (outputs[0].midiCount) *outputs[0].midiCount = 0;

        const int len = std::min(32, steps_.load(std::memory_order_relaxed));
        const float hz = (static_cast<float>(ctx.bpm) / 60.0f) * rateDiv_.load(std::memory_order_relaxed);
        const int root = rootNote_.load(std::memory_order_relaxed);
        const float gl = gateLen_.load(std::memory_order_relaxed);
        const float ps = probOrSlide_.load(std::memory_order_relaxed);
        const float srF = static_cast<float>(sr_);

        for (size_t i = 0; i < n; ++i) {
            const float rst = inputs[1].audioOrCv[i];
            if (rst > 0.5f && prevRst_ <= 0.5f) { curStep_ = 0; ph_ = 0.0f; }
            prevRst_ = rst;

            bool advance = false;
            const float clk = inputs[0].audioOrCv[i];
            if (clk > 0.5f && prevClk_ <= 0.5f) advance = true;
            prevClk_ = clk;
            ph_ += hz / srF;
            if (ph_ >= 1.0f) { ph_ -= 1.0f; advance = true; }

            if (advance) {
                curStep_ = (curStep_ + 1) % std::max(1, len);
                if (kind_ == Kind::DrumGrid8 || kind_ == Kind::TriggerMatrix) {
                    const size_t step16 = static_cast<size_t>(curStep_ % 16);
                    for (size_t tr = 0; tr < 8; ++tr) {
                        if (drumActive_[tr] >= 0 && outputs[0].midiCount && *outputs[0].midiCount < outputs[0].midiEvents.size()) {
                            outputs[0].midiEvents[(*outputs[0].midiCount)++] = MidiEvent{0x80, static_cast<uint8_t>(drumActive_[tr]), 0, static_cast<uint32_t>(i)};
                            drumActive_[tr] = -1;
                        }
                        if (engine_.drumHit(tr, step16)) {
                            const uint8_t note = kGmDrums[tr];
                            const uint8_t vel = (step16 % 4 == 0) ? 118 : 92;
                            if (outputs[0].midiCount && *outputs[0].midiCount < outputs[0].midiEvents.size())
                                outputs[0].midiEvents[(*outputs[0].midiCount)++] = MidiEvent{0x90, note, vel, static_cast<uint32_t>(i)};
                            drumActive_[tr] = note;
                        }
                    }
                } else if (engine_.stepGate(static_cast<size_t>(curStep_))) {
                    rng_ = rng_ * 1664525u + 1013904223u;
                    const float u = static_cast<float>(rng_ >> 8) / 16777216.0f;
                    if (u <= ps || kind_ == Kind::CvAutomation) {
                        const int semi = engine_.stepSemitone(static_cast<size_t>(curStep_));
                        const uint8_t note = static_cast<uint8_t>(std::clamp(root + semi, 12, 115));
                        const uint8_t vel = engine_.stepVelocity(static_cast<size_t>(curStep_));
                        if (outputs[0].midiCount) {
                            if (lastNote_ >= 0 && *outputs[0].midiCount < outputs[0].midiEvents.size())
                                outputs[0].midiEvents[(*outputs[0].midiCount)++] = MidiEvent{0x80, static_cast<uint8_t>(lastNote_), 0, static_cast<uint32_t>(i)};
                            if (*outputs[0].midiCount < outputs[0].midiEvents.size())
                                outputs[0].midiEvents[(*outputs[0].midiCount)++] = MidiEvent{0x90, note, vel, static_cast<uint32_t>(i)};
                            lastNote_ = note;
                        }
                    }
                }
            }

            const size_t st = static_cast<size_t>(curStep_ % 32);
            const float targetCv = static_cast<float>(root + engine_.stepSemitone(st) - 60) / 12.0f;
            if (kind_ == Kind::CvAutomation) {
                const float alpha = 1.0f - std::clamp(ps, 0.0f, 0.99f);
                smoothPitchCv_ += (targetCv - smoothPitchCv_) * (0.002f + 0.05f * alpha);
                outputs[1].audioOrCv[i] = smoothPitchCv_;
            } else {
                outputs[1].audioOrCv[i] = targetCv;
            }
            const bool activeGate = (kind_ == Kind::DrumGrid8 || kind_ == Kind::TriggerMatrix)
                ? engine_.drumHit(0, st % 16) || engine_.drumHit(1, st % 16)
                : engine_.stepGate(st);
            outputs[2].audioOrCv[i] = (ph_ < gl && activeGate) ? 1.0f : 0.0f;
        }
        liveStep_.store(curStep_, std::memory_order_relaxed);
    }

    bool readVisualTelemetry(NodeVisualTelemetry& out) const noexcept override
    {
        out.stage = liveStep_.load(std::memory_order_relaxed);
        out.phase = static_cast<float>(out.stage) / static_cast<float>(std::max(1, steps_.load(std::memory_order_relaxed)));
        return true;
    }

private:
    const char* typeId_;
    Kind kind_;
    double sr_ = 48000.0;
    PatternSequencerEngine engine_;
    float ph_ = 0.0f, prevClk_ = 0.0f, prevRst_ = 0.0f, smoothPitchCv_ = 0.0f;
    int curStep_ = 0, lastNote_ = -1;
    std::array<int, 8> drumActive_{-1, -1, -1, -1, -1, -1, -1, -1};
    uint32_t rng_ = 1234567u;
    std::atomic<int> steps_{16}, rootNote_{48}, liveStep_{0};
    std::atomic<float> rateDiv_{4.0f}, gateLen_{0.55f}, probOrSlide_{0.92f};
};

} // namespace

template <typename NodeT, typename... Args>
void regSeq6B1(NodeRegistry& reg, const char* id, const char* name, Args... args)
{
    NodeT proto(id, args...);
    auto ports = proto.getPorts();
    auto params = proto.getParameters();
    NodeMetadata meta{
        .typeId = id, .displayName = name, .category = "Sequencers & Clocks",
        .ports = std::vector<PortDescriptor>(ports.begin(), ports.end()),
        .parameters = std::vector<ParameterDescriptor>(params.begin(), params.end()),
    };
    reg.registerNode(std::move(meta), [id, args...]() { return std::make_unique<NodeT>(id, args...); });
}

void register_seq_step_seq16(NodeRegistry& reg)      { regSeq6B1<PatternSequencerNode>(reg, "seq.step_seq16", "16-Step Sequencer", PatternSequencerNode::Kind::Step16); }
void register_seq_step_seq32(NodeRegistry& reg)      { regSeq6B1<PatternSequencerNode>(reg, "seq.step_seq32", "32-Step Sequencer", PatternSequencerNode::Kind::Step32); }
void register_seq_piano_roll_mini(NodeRegistry& reg) { regSeq6B1<PatternSequencerNode>(reg, "seq.piano_roll_mini", "Inline Piano Roll", PatternSequencerNode::Kind::PianoRollMini); }
void register_seq_drum_grid8(NodeRegistry& reg)      { regSeq6B1<PatternSequencerNode>(reg, "seq.drum_grid8", "8-Track Drum Grid", PatternSequencerNode::Kind::DrumGrid8); }
void register_seq_cv_automation(NodeRegistry& reg)   { regSeq6B1<PatternSequencerNode>(reg, "seq.cv_automation", "CV Automation Lane", PatternSequencerNode::Kind::CvAutomation); }
void register_seq_trigger_matrix(NodeRegistry& reg)  { regSeq6B1<PatternSequencerNode>(reg, "seq.trigger_matrix", "Trigger Matrix", PatternSequencerNode::Kind::TriggerMatrix); }

void registerClockSequencerNodes6B(NodeRegistry& reg)
{
    register_seq_step_seq16(reg);
    register_seq_step_seq32(reg);
    register_seq_piano_roll_mini(reg);
    register_seq_drum_grid8(reg);
    register_seq_cv_automation(reg);
    register_seq_trigger_matrix(reg);
    registerClockSequencerNodes6BPart2(reg);
}

} // namespace plugit::nodes
