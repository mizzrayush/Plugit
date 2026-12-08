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

// 7-14. Master Clock, Divider Pro, Multiplier, Burst Generator, Polyrhythm Clock, Swing Clock, Arranger, Transport Sync
class ClockAndTimingNode final : public NodeProcessor {
public:
    enum class Kind {
        MasterClock, ClockDivider, ClockMultiplier, BurstGen,
        PolyrhythmClock, SwingClock, SongArranger, TransportSync
    };

    ClockAndTimingNode(const char* id, Kind k) : typeId_(id), kind_(k) {}
    const char* getTypeId() const noexcept override { return typeId_; }

    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"clockIn", SignalType::CV, false}, {"trigOut", SignalType::CV, true},
            {"phaseOut", SignalType::CV, true}, {"bangOut", SignalType::Data, true},
        };
        return kPorts;
    }

    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"bpmOrRatio", "BPM / Subdiv Ratio", 1.0f, 240.0f, 120.0f, 1.0f, ""},
            {"multOrSwing", "Div/Swing/Bursts", 1.0f, 16.0f, 4.0f, 1.0f, ""},
            {"pulseWidth", "Pulse Width", 0.05f, 0.90f, 0.25f, 1.0f, ""},
        };
        return kParams;
    }

    void prepare(double sr, size_t) override { sr_ = std::max(8000.0, sr); reset(); }

    void reset() noexcept override
    {
        ph_ = 0.0f;
        phB_ = 0.0f;
        prevIn_ = 0.0f;
        divCount_ = 0;
        barCount_ = 0;
        burstRem_ = 0;
        burstTimer_ = 0;
        lastPeriodSamples_ = static_cast<int>(sr_ * 0.25);
        samplesSinceEdge_ = 0;
    }

    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) pA_.store(std::clamp(v, 1.0f, 240.0f), std::memory_order_relaxed);
        else if (idx == 1) pB_.store(std::clamp(v, 1.0f, 16.0f), std::memory_order_relaxed);
        else if (idx == 2) pw_.store(std::clamp(v, 0.05f, 0.90f), std::memory_order_relaxed);
    }

    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        const float srF = static_cast<float>(sr_);
        const float pA = pA_.load(std::memory_order_relaxed);
        const float pB = pB_.load(std::memory_order_relaxed);
        const float pw = pw_.load(std::memory_order_relaxed);
        const float effBpm = (kind_ == Kind::MasterClock) ? pA : static_cast<float>(ctx.bpm);
        const float baseHz = std::max(0.25f, (effBpm / 60.0f) * 4.0f);
        size_t dc = 0;

        for (size_t i = 0; i < n; ++i) {
            float trig = 0.0f;
            float phaseOut = std::clamp(ph_, 0.0f, 1.0f);
            const float c = inputs[0].audioOrCv[i];
            const bool rising = (c > 0.5f && prevIn_ <= 0.5f);
            prevIn_ = c;
            ++samplesSinceEdge_;

            if (kind_ == Kind::ClockDivider) {
                if (rising) {
                    const int divN = std::max(1, static_cast<int>(std::round(pB)));
                    if (divCount_ == 0) ph_ = 0.0f;
                    divCount_ = (divCount_ + 1) % divN;
                }
                if (ctx.isPlaying || rising) {
                    ph_ += (baseHz / std::max(1.0f, pB)) / srF;
                    if (ph_ >= 1.0f) ph_ -= 1.0f;
                    trig = (ph_ < pw) ? 1.0f : 0.0f;
                } else {
                    ph_ = 0.0f;
                    trig = 0.0f;
                }
                phaseOut = ph_;
            } else if (kind_ == Kind::ClockMultiplier) {
                if (rising && samplesSinceEdge_ > 16) {
                    lastPeriodSamples_ = std::clamp(samplesSinceEdge_, 32, static_cast<int>(sr_ * 4.0));
                    samplesSinceEdge_ = 0;
                    ph_ = 0.0f;
                }
                if (ctx.isPlaying || rising) {
                    const float multRate = std::max(1.0f, pB) / static_cast<float>(std::max(32, lastPeriodSamples_));
                    ph_ += multRate;
                    if (ph_ >= 1.0f) { ph_ -= 1.0f; ++divCount_; }
                    trig = (ph_ < pw) ? 1.0f : 0.0f;
                } else {
                    ph_ = 0.0f;
                    trig = 0.0f;
                }
                phaseOut = ph_;
            } else if (kind_ == Kind::BurstGen) {
                if (rising) {
                    burstRem_ = std::clamp(static_cast<int>(std::round(pB)), 1, 16);
                    burstTimer_ = 0;
                }
                if (burstRem_ > 0) {
                    if (burstTimer_ <= 0) {
                        trig = 1.0f;
                        --burstRem_;
                        burstTimer_ = std::max(32, static_cast<int>(sr_ / std::max(4.0f, pA * 0.25f)));
                    } else {
                        --burstTimer_;
                    }
                }
                phaseOut = (burstRem_ > 0) ? 1.0f : 0.0f;
            } else if (kind_ == Kind::PolyrhythmClock) {
                if (ctx.isPlaying) {
                    const float rateA = baseHz;
                    const float rateB = baseHz * (pB / std::max(1.0f, std::min(16.0f, pA * 0.1f)));
                    ph_ += rateA / srF;
                    phB_ += rateB / srF;
                    if (ph_ >= 1.0f) ph_ -= 1.0f;
                    if (phB_ >= 1.0f) phB_ -= 1.0f;
                    trig = (ph_ < pw || phB_ < pw * 0.5f) ? 1.0f : 0.0f;
                } else {
                    ph_ = 0.0f;
                    phB_ = 0.0f;
                    trig = 0.0f;
                }
                phaseOut = phB_;
            } else if (kind_ == Kind::SongArranger) {
                if (ctx.isPlaying) {
                    ph_ += (effBpm / 60.0f) / srF; // Quarter-note pulse
                    if (ph_ >= 1.0f) {
                        ph_ -= 1.0f;
                        ++divCount_;
                        if ((divCount_ % 16) == 0) ++barCount_;
                    }
                    trig = (ph_ < pw) ? 1.0f : 0.0f;
                } else {
                    ph_ = 0.0f;
                    trig = 0.0f;
                }
                phaseOut = static_cast<float>(barCount_ % 8) / 8.0f;
            } else if (kind_ == Kind::TransportSync) {
                if (ctx.isPlaying) {
                    ph_ += baseHz / srF;
                    if (ph_ >= 1.0f) { ph_ -= 1.0f; ++divCount_; }
                    trig = (ph_ < pw) ? 1.0f : 0.0f;
                } else {
                    ph_ = 0.0f;
                    trig = 0.0f;
                }
                phaseOut = ph_;
            } else {
                // MasterClock & SwingClock
                if (ctx.isPlaying) {
                    const float sw = (kind_ == Kind::SwingClock && (divCount_ & 1)) ? std::clamp((pB - 1.0f) / 32.0f, 0.0f, 0.45f) : 0.0f;
                    ph_ += baseHz / srF;
                    if (ph_ >= 1.0f + sw) {
                        ph_ -= (1.0f + sw);
                        ++divCount_;
                        trig = 1.0f;
                    } else if (ph_ < pw) {
                        trig = 1.0f;
                    }
                } else {
                    ph_ = 0.0f;
                    trig = 0.0f;
                }
                phaseOut = std::clamp(ph_, 0.0f, 1.0f);
            }

            if (trig > 0.5f && prevTrigOut_ <= 0.5f && dc < outputs[2].dataEvents.size())
                outputs[2].dataEvents[dc++] = DataAtom{DataAtom::Kind::Bang, static_cast<double>(divCount_), static_cast<uint32_t>(i)};
            prevTrigOut_ = trig;
            outputs[0].audioOrCv[i] = trig;
            outputs[1].audioOrCv[i] = phaseOut;
        }
        if (outputs[2].dataCount) *outputs[2].dataCount = dc;
    }

private:
    const char* typeId_;
    Kind kind_;
    double sr_ = 48000.0;
    std::atomic<float> pA_{120.0f}, pB_{4.0f}, pw_{0.25f};
    float ph_ = 0.0f, phB_ = 0.0f, prevIn_ = 0.0f, prevTrigOut_ = 0.0f;
    int divCount_ = 0, barCount_ = 0, burstRem_ = 0, burstTimer_ = 0;
    int lastPeriodSamples_ = 12000, samplesSinceEdge_ = 0;
};

} // namespace

template <typename NodeT, typename... Args>
void regSeq6B2(NodeRegistry& reg, const char* id, const char* name, Args... args)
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

void register_seq_master_clock(NodeRegistry& reg)      { regSeq6B2<ClockAndTimingNode>(reg, "seq.master_clock", "Master Clock Generator", ClockAndTimingNode::Kind::MasterClock); }
void register_seq_clock_divider_pro(NodeRegistry& reg) { regSeq6B2<ClockAndTimingNode>(reg, "seq.clock_divider_pro", "Clock Divider Pro", ClockAndTimingNode::Kind::ClockDivider); }
void register_seq_clock_multiplier(NodeRegistry& reg)  { regSeq6B2<ClockAndTimingNode>(reg, "seq.clock_multiplier", "Clock Multiplier", ClockAndTimingNode::Kind::ClockMultiplier); }
void register_seq_burst_gen(NodeRegistry& reg)         { regSeq6B2<ClockAndTimingNode>(reg, "seq.burst_gen", "Trigger Burst Generator", ClockAndTimingNode::Kind::BurstGen); }
void register_seq_polyrhythm_clock(NodeRegistry& reg)  { regSeq6B2<ClockAndTimingNode>(reg, "seq.polyrhythm_clock", "Polyrhythm Clock", ClockAndTimingNode::Kind::PolyrhythmClock); }
void register_seq_swing_clock(NodeRegistry& reg)       { regSeq6B2<ClockAndTimingNode>(reg, "seq.swing_clock", "Swung Groove Clock", ClockAndTimingNode::Kind::SwingClock); }
void register_seq_song_arranger(NodeRegistry& reg)     { regSeq6B2<ClockAndTimingNode>(reg, "seq.song_arranger", "Song Bar Arranger", ClockAndTimingNode::Kind::SongArranger); }
void register_seq_transport_sync(NodeRegistry& reg)    { regSeq6B2<ClockAndTimingNode>(reg, "seq.transport_sync", "DAW Transport Clock", ClockAndTimingNode::Kind::TransportSync); }

void registerClockSequencerNodes6BPart2(NodeRegistry& reg)
{
    register_seq_master_clock(reg);
    register_seq_clock_divider_pro(reg);
    register_seq_clock_multiplier(reg);
    register_seq_burst_gen(reg);
    register_seq_polyrhythm_clock(reg);
    register_seq_swing_clock(reg);
    register_seq_song_arranger(reg);
    register_seq_transport_sync(reg);
}

} // namespace plugit::nodes
