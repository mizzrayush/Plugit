#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/SelectiveNodes.h"
#include "plugit/core/dsp/CompositionalTheory6B.h"
#include "plugit/core/dsp/DspMath.h"
#include "plugit/core/dsp/SpectralAndSpatialKernels6B.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>

namespace plugit::nodes {

using namespace plugit::core;
using namespace plugit::core::dsp;

namespace {

// 13. comp.adaptive_music — 8-State Quantized Adaptive Score Machine + Stingers
class AdaptiveMusicNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "comp.adaptive_music"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"stateCv", SignalType::CV, false}, {"stingerTrig", SignalType::CV, false},
            {"xfadeCv", SignalType::CV, true}, {"stingerEnvCv", SignalType::CV, true}, {"stateData", SignalType::Data, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"targetState", "Target Scene (0..7)", 0.0f, 7.0f, 0.0f, 1.0f, "", "", 1.0f},
            {"xfadeSpeed", "Crossfade Rate", 0.001f, 0.05f, 0.01f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double sr, size_t) override { sr_ = std::max(8000.0, sr); reset(); }
    void reset() noexcept override { sm_.reset(); beatPh_ = 0.0f; prevTrig_ = 0.0f; liveState_.store(0, std::memory_order_relaxed); }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) tgt_.store(static_cast<int>(std::clamp(std::round(v), 0.0f, 7.0f)), std::memory_order_relaxed);
        else if (idx == 1) rate_.store(std::clamp(v, 0.001f, 0.05f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        const float srF = static_cast<float>(sr_);
        const float beatHz = static_cast<float>(ctx.bpm) / 60.0f;
        const int tgt = tgt_.load(std::memory_order_relaxed);
        const float rate = rate_.load(std::memory_order_relaxed);
        int cur = 0;
        for (size_t i = 0; i < n; ++i) {
            beatPh_ += beatHz / srF;
            const bool beatEdge = (beatPh_ >= 1.0f);
            if (beatEdge) beatPh_ -= 1.0f;
            const float st = inputs[1].audioOrCv[i];
            const bool stTrig = (st > 0.5f && prevTrig_ <= 0.5f);
            prevTrig_ = st;
            const int req = std::clamp(tgt + static_cast<int>(std::round(inputs[0].audioOrCv[i] * 7.0f)), 0, 7);
            float xCv = 0.0f, sCv = 0.0f;
            sm_.stepSample(beatEdge, req, stTrig, rate, cur, xCv, sCv);
            outputs[0].audioOrCv[i] = xCv;
            outputs[1].audioOrCv[i] = sCv;
        }
        liveState_.store(cur, std::memory_order_relaxed);
        if (outputs[2].dataCount) {
            *outputs[2].dataCount = 1;
            outputs[2].dataEvents[0] = DataAtom{DataAtom::Kind::Int, static_cast<double>(cur), 0u};
        }
    }
    bool readVisualTelemetry(NodeVisualTelemetry& out) const noexcept override
    {
        out.stage = liveState_.load(std::memory_order_relaxed);
        out.phase = static_cast<float>(out.stage) / 7.0f;
        return true;
    }

private:
    AdaptiveMusicStateMachine8 sm_;
    double sr_ = 48000.0;
    std::atomic<int> tgt_{0};
    std::atomic<float> rate_{0.01f};
    float beatPh_ = 0.0f, prevTrig_ = 0.0f;
    std::atomic<int> liveState_{0};
};

// 14-16. comp.chord_lattice, comp.chord_palette64, comp.groove_circle
class CompFlagshipSeqNode final : public NodeProcessor {
public:
    enum class Kind { ChordLattice, ChordPalette64, GrooveCircle };
    CompFlagshipSeqNode(const char* id, Kind k) : typeId_(id), kind_(k) {}
    const char* getTypeId() const noexcept override { return typeId_; }

    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"clockCv", SignalType::CV, false}, {"modCv", SignalType::CV, false},
            {"midiOut", SignalType::Midi, true}, {"phaseOut", SignalType::CV, true}, {"gateOut", SignalType::CV, true},
        };
        return kPorts;
    }

    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"padOrOp", "Pad / Lattice Op (P|L|R)", 0.0f, 63.0f, 0.0f, 1.0f, "", "", 1.0f},
            {"stepsOrOct", "Steps / Base Octave", 2.0f, 16.0f, 16.0f, 1.0f, "", "", 1.0f},
            {"pulses", "Ring Pulses", 1.0f, 16.0f, 5.0f, 1.0f, "", "", 1.0f},
        };
        return kParams;
    }

    void prepare(double sr, size_t) override { sr_ = std::max(8000.0, sr); reset(); }
    void reset() noexcept override { lattice_.reset(); ph_ = 0.0f; step_ = 0; prevClk_ = 0.0f; prevPlaying_ = false; held_.fill(-1); }

    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) pA_.store(static_cast<int>(std::clamp(std::round(v), 0.0f, 63.0f)), std::memory_order_relaxed);
        else if (idx == 1) pB_.store(static_cast<int>(std::clamp(std::round(v), 2.0f, 16.0f)), std::memory_order_relaxed);
        else if (idx == 2) pC_.store(static_cast<int>(std::clamp(std::round(v), 1.0f, 16.0f)), std::memory_order_relaxed);
    }

    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        if (outputs[0].midiCount) *outputs[0].midiCount = 0;
        const float srF = static_cast<float>(sr_);
        const float hz = std::max(0.5f, (static_cast<float>(ctx.bpm) / 60.0f) * (kind_ == Kind::GrooveCircle ? 4.0f : 1.0f));
        const int pA = pA_.load(std::memory_order_relaxed);
        const int pB = pB_.load(std::memory_order_relaxed);
        const int pC = pC_.load(std::memory_order_relaxed);

        if (ctx.isPlaying && !prevPlaying_) {
            ph_ = 1.0f; // Trigger beat 0 immediately when transport starts or key wakes sequence
        } else if (!ctx.isPlaying && prevPlaying_) {
            for (int& h : held_) {
                if (h >= 0 && outputs[0].midiCount && *outputs[0].midiCount < outputs[0].midiEvents.size()) {
                    outputs[0].midiEvents[(*outputs[0].midiCount)++] = MidiEvent{0x80, static_cast<uint8_t>(h), 0, 0};
                }
                h = -1;
            }
        }
        prevPlaying_ = ctx.isPlaying;

        for (size_t i = 0; i < n; ++i) {
            bool tick = false;
            const float c = inputs[0].audioOrCv[i];
            if (c > 0.5f && prevClk_ <= 0.5f) tick = true;
            prevClk_ = c;
            if (ctx.isPlaying) {
                ph_ += hz / srF;
                if (ph_ >= 1.0f) { ph_ -= 1.0f; tick = true; }
            } else {
                ph_ = 0.0f;
            }

            float gate = 0.0f;
            if (tick) {
                ++step_;
                for (int& h : held_) {
                    if (h >= 0 && outputs[0].midiCount && *outputs[0].midiCount < outputs[0].midiEvents.size()) {
                        outputs[0].midiEvents[(*outputs[0].midiCount)++] = MidiEvent{0x80, static_cast<uint8_t>(h), 0, static_cast<uint32_t>(i)};
                        h = -1;
                    }
                }
                if (kind_ == Kind::GrooveCircle) {
                    const int steps = std::max(2, pB);
                    if (evalEuclideanStep(step_, steps, pC, 0)) {
                        held_[0] = static_cast<int>(36 + (step_ % 3) * 2);
                        if (outputs[0].midiCount && *outputs[0].midiCount < outputs[0].midiEvents.size())
                            outputs[0].midiEvents[(*outputs[0].midiCount)++] = MidiEvent{0x90, static_cast<uint8_t>(held_[0]), 108, static_cast<uint32_t>(i)};
                        gate = 1.0f;
                    }
                } else if (kind_ == Kind::ChordLattice) {
                    lattice_.applyTransform((pA % 3) + 1);
                    std::array<uint8_t, 4> notes{};
                    lattice_.buildTriadNotes(std::clamp(pB / 3 + 2, 3, 5), notes);
                    for (size_t v = 0; v < 4; ++v) {
                        held_[v] = notes[v];
                        if (outputs[0].midiCount && *outputs[0].midiCount < outputs[0].midiEvents.size())
                            outputs[0].midiEvents[(*outputs[0].midiCount)++] = MidiEvent{0x90, notes[v], 96, static_cast<uint32_t>(i)};
                    }
                    gate = 1.0f;
                } else {
                    const int pad = pA % 64;
                    const int root = 48 + (pad % 12);
                    std::array<int, 4> ivals{};
                    MusicTheoryDb::buildChordIntervals((pad / 12) % 8, ivals);
                    for (size_t v = 0; v < 4; ++v) {
                        held_[v] = std::clamp(root + ivals[v], 24, 110);
                        if (outputs[0].midiCount && *outputs[0].midiCount < outputs[0].midiEvents.size())
                            outputs[0].midiEvents[(*outputs[0].midiCount)++] = MidiEvent{0x90, static_cast<uint8_t>(held_[v]), 94, static_cast<uint32_t>(i)};
                    }
                    gate = 1.0f;
                }
            }
            outputs[1].audioOrCv[i] = ph_;
            outputs[2].audioOrCv[i] = gate;
        }
        liveStage_.store(kind_ == Kind::ChordLattice ? lattice_.rootPc() : (step_ % std::max(2, pB)), std::memory_order_relaxed);
    }

    bool readVisualTelemetry(NodeVisualTelemetry& out) const noexcept override
    {
        out.stage = liveStage_.load(std::memory_order_relaxed);
        out.phase = ph_;
        return true;
    }

private:
    const char* typeId_;
    Kind kind_;
    double sr_ = 48000.0;
    std::atomic<int> pA_{0}, pB_{16}, pC_{5};
    int step_ = 0;
    bool prevPlaying_ = false;
    float ph_ = 0.0f, prevClk_ = 0.0f;
    TonnetzChordLattice lattice_;
    std::array<int, 4> held_{-1, -1, -1, -1};
    std::atomic<int> liveStage_{0};
};

// 17-21. route.vector_mix4, route.matrix_16x16, route.data_matrix16, route.radio_link, route.output_order
class FlagshipRouteNode final : public NodeProcessor {
public:
    enum class Kind { VectorMix4, Matrix16x16, DataMatrix16, RadioLink, OutputOrder };
    FlagshipRouteNode(const char* id, Kind k) : typeId_(id), kind_(k)
    {
        for (size_t r = 0; r < 4; ++r)
            for (size_t c = 0; c < 4; ++c)
                matrixGains_[r * 4 + c].store((r == c) ? 1.0f : 0.0f, std::memory_order_relaxed);
    }
    const char* getTypeId() const noexcept override { return typeId_; }

    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kVec[] = {
            {"inNW", SignalType::Audio, false}, {"inNE", SignalType::Audio, false},
            {"inSW", SignalType::Audio, false}, {"inSE", SignalType::Audio, false},
            {"xCv", SignalType::CV, false}, {"yCv", SignalType::CV, false}, {"out", SignalType::Audio, true},
        };
        static constexpr PortDescriptor kStd[] = {
            {"in0", SignalType::CV, false}, {"in1", SignalType::CV, false}, {"in2", SignalType::CV, false}, {"in3", SignalType::CV, false},
            {"out0", SignalType::CV, true}, {"out1", SignalType::CV, true}, {"out2", SignalType::CV, true}, {"out3", SignalType::CV, true},
            {"indexData", SignalType::Data, true},
        };
        return (kind_ == Kind::VectorMix4) ? std::span<const PortDescriptor>(kVec) : std::span<const PortDescriptor>(kStd);
    }

    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kVecParams[] = {
            {"posX", "Vector X", 0.0f, 1.0f, 0.5f, 1.0f, ""},
            {"posY", "Vector Y", 0.0f, 1.0f, 0.5f, 1.0f, ""},
        };
        static constexpr ParameterDescriptor kMatrixParams[] = {
            {"posX", "Crosspoint Cell (0..15)", 0.0f, 15.0f, 0.0f, 1.0f, "", "", 1.0f},
            {"posY", "Cell Gain / Cross Bleed", -1.0f, 2.0f, 1.0f, 1.0f, ""},
        };
        static constexpr ParameterDescriptor kOrderParams[] = {
            {"posX", "Active Output / Step", 0.0f, 3.0f, 0.0f, 1.0f, "", "", 1.0f},
            {"posY", "Clock Auto-Step", 0.0f, 1.0f, 1.0f, 1.0f, "", "Manual|Clocked", 1.0f},
        };
        if (kind_ == Kind::VectorMix4) return kVecParams;
        if (kind_ == Kind::Matrix16x16 || kind_ == Kind::DataMatrix16) return kMatrixParams;
        return kOrderParams;
    }

    void prepare(double, size_t) override { reset(); }
    void reset() noexcept override { activeIdx_ = 0; prevClk_ = 0.0f; }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) {
            pA_.store(std::clamp(v, 0.0f, 15.0f), std::memory_order_relaxed);
        } else if (idx == 1) {
            const float cl = (kind_ == Kind::Matrix16x16 || kind_ == Kind::DataMatrix16)
                ? std::clamp(v, -1.0f, 2.0f) : std::clamp(v, 0.0f, 1.0f);
            pB_.store(cl, std::memory_order_relaxed);
            if (kind_ == Kind::Matrix16x16 || kind_ == Kind::DataMatrix16) {
                const size_t cell = std::min<size_t>(15, static_cast<size_t>(std::max(0, static_cast<int>(std::round(pA_.load(std::memory_order_relaxed))))));
                matrixGains_[cell].store(cl, std::memory_order_relaxed);
            }
        }
    }

    bool setProgramSource(std::string_view src, std::string* = nullptr) override
    {
        src_ = std::string(src);
        if (kind_ != Kind::Matrix16x16 && kind_ != Kind::DataMatrix16)
            return true;
        // Parse comma/space-separated 16 crosspoint weights when supplied
        size_t pos = 0, idx = 0;
        while (pos < src.size() && idx < 16) {
            while (pos < src.size() && (src[pos] == ' ' || src[pos] == ',' || src[pos] == '\n' || src[pos] == '[' || src[pos] == ']')) ++pos;
            if (pos >= src.size()) break;
            size_t end = pos;
            while (end < src.size() && src[end] != ' ' && src[end] != ',' && src[end] != '\n' && src[end] != ']') ++end;
            const float val = std::strtof(std::string(src.substr(pos, end - pos)).c_str(), nullptr);
            if (std::isfinite(val))
                matrixGains_[idx++].store(std::clamp(val, -2.0f, 2.0f), std::memory_order_relaxed);
            pos = end;
        }
        return true;
    }
    std::string_view getProgramSource() const noexcept override { return src_; }

    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        const float pA = pA_.load(std::memory_order_relaxed);
        const float pB = pB_.load(std::memory_order_relaxed);
        if (kind_ == Kind::VectorMix4) {
            for (size_t i = 0; i < n; ++i) {
                const float x = std::clamp(std::clamp(pA, 0.0f, 1.0f) + inputs[4].audioOrCv[i] * 0.5f, 0.0f, 1.0f);
                const float y = std::clamp(pB + inputs[5].audioOrCv[i] * 0.5f, 0.0f, 1.0f);
                const float top = inputs[0].audioOrCv[i] * (1.0f - x) + inputs[1].audioOrCv[i] * x;
                const float bot = inputs[2].audioOrCv[i] * (1.0f - x) + inputs[3].audioOrCv[i] * x;
                outputs[0].audioOrCv[i] = sanitizeAudio(top * (1.0f - y) + bot * y);
            }
            return;
        }

        if (kind_ == Kind::Matrix16x16 || kind_ == Kind::DataMatrix16) {
            for (size_t i = 0; i < n; ++i) {
                for (size_t r = 0; r < 4; ++r) {
                    float sum = 0.0f;
                    for (size_t c = 0; c < 4; ++c)
                        sum += inputs[c].audioOrCv[i] * matrixGains_[r * 4 + c].load(std::memory_order_relaxed);
                    outputs[r].audioOrCv[i] = sanitizeAudio(sum);
                }
            }
            const int cell = std::clamp(static_cast<int>(std::round(pA)), 0, 15);
            if (outputs.size() > 4 && outputs[4].dataCount) {
                *outputs[4].dataCount = 1;
                outputs[4].dataEvents[0] = DataAtom{DataAtom::Kind::Int, static_cast<double>(cell), 0u};
            }
            return;
        }

        if (kind_ == Kind::RadioLink) {
            // Mutually exclusive 4-way radio selector: monitors rising edges on in0..in3, else manual posX
            const int manualSel = std::clamp(static_cast<int>(std::round(pA)), 0, 3);
            if (activeIdx_ == 0 && pA > 0.5f) activeIdx_ = manualSel;
            size_t dc = 0;
            for (size_t i = 0; i < n; ++i) {
                for (int c = 0; c < 4; ++c) {
                    const float trig = inputs[static_cast<size_t>(c)].audioOrCv[i];
                    if (trig > 0.5f && prevRadio_[static_cast<size_t>(c)] <= 0.5f && activeIdx_ != c) {
                        activeIdx_ = c;
                        if (outputs.size() > 4 && dc < outputs[4].dataEvents.size())
                            outputs[4].dataEvents[dc++] = DataAtom{DataAtom::Kind::Int, static_cast<double>(activeIdx_), static_cast<uint32_t>(i)};
                    }
                    prevRadio_[static_cast<size_t>(c)] = trig;
                }
                const int sel = activeIdx_;
                for (int c = 0; c < 4; ++c)
                    outputs[static_cast<size_t>(c)].audioOrCv[i] = (c == sel) ? 1.0f : 0.0f;
            }
            if (outputs.size() > 4 && outputs[4].dataCount) {
                if (dc == 0) {
                    outputs[4].dataEvents[0] = DataAtom{DataAtom::Kind::Int, static_cast<double>(activeIdx_), 0u};
                    dc = 1;
                }
                *outputs[4].dataCount = dc;
            }
            return;
        }

        // OutputOrder: round-robin / stepped signal router (in0 routed sequentially to out0..out3 on in1 clock or posX)
        const bool clocked = (pB >= 0.5f);
        size_t dc = 0;
        for (size_t i = 0; i < n; ++i) {
            const float clk = inputs[1].audioOrCv[i];
            if (clocked && clk > 0.5f && prevClk_ <= 0.5f) {
                activeIdx_ = (activeIdx_ + 1) % 4;
                if (outputs.size() > 4 && dc < outputs[4].dataEvents.size())
                    outputs[4].dataEvents[dc++] = DataAtom{DataAtom::Kind::Int, static_cast<double>(activeIdx_), static_cast<uint32_t>(i)};
            } else if (!clocked) {
                activeIdx_ = std::clamp(static_cast<int>(std::round(pA)), 0, 3);
            }
            prevClk_ = clk;
            const float sig = inputs[0].audioOrCv[i];
            for (int c = 0; c < 4; ++c)
                outputs[static_cast<size_t>(c)].audioOrCv[i] = (c == activeIdx_) ? sanitizeAudio(sig) : 0.0f;
        }
        if (outputs.size() > 4 && outputs[4].dataCount) {
            if (dc == 0) {
                outputs[4].dataEvents[0] = DataAtom{DataAtom::Kind::Int, static_cast<double>(activeIdx_), 0u};
                dc = 1;
            }
            *outputs[4].dataCount = dc;
        }
    }

private:
    const char* typeId_;
    Kind kind_;
    std::atomic<float> pA_{0.0f}, pB_{1.0f};
    std::array<std::atomic<float>, 16> matrixGains_{};
    std::array<float, 4> prevRadio_{};
    float prevClk_ = 0.0f;
    int activeIdx_ = 0;
    std::string src_;
};

// 22-24. mod.ahd_env, mod.trig_env, mod.prob_pairs8
class EnvelopeAndProbFlagshipNode final : public NodeProcessor {
public:
    enum class Kind { AhdEnv, TrigEnv, ProbPairs8 };
    EnvelopeAndProbFlagshipNode(const char* id, Kind k) : typeId_(id), kind_(k) {}
    const char* getTypeId() const noexcept override { return typeId_; }

    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"trigCv", SignalType::CV, false}, {"probCv", SignalType::CV, false},
            {"envOut", SignalType::CV, true}, {"altOut", SignalType::CV, true},
        };
        return kPorts;
    }

    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kEnvParams[] = {
            {"attackMs", "Attack Ms", 0.5f, 1000.0f, 12.0f, 0.35f, "ms"},
            {"holdMs", "Hold Ms", 0.0f, 1000.0f, 35.0f, 0.35f, "ms"},
            {"decayMs", "Decay Ms", 5.0f, 4000.0f, 280.0f, 0.35f, "ms"},
        };
        static constexpr ParameterDescriptor kProbParams[] = {
            {"prob", "Pair Probability", 0.0f, 1.0f, 0.65f, 1.0f, ""},
            {"pairIndex", "Active Pair (1..8)", 1.0f, 8.0f, 1.0f, 1.0f, "", "", 1.0f},
            {"seedBias", "Pair Variance", 0.0f, 1.0f, 0.25f, 1.0f, ""},
        };
        return (kind_ == Kind::ProbPairs8) ? std::span<const ParameterDescriptor>(kProbParams)
                                           : std::span<const ParameterDescriptor>(kEnvParams);
    }

    void prepare(double sr, size_t) override { sr_ = std::max(8000.0, sr); reset(); }
    void reset() noexcept override { env_ = 0.0f; stage_ = 0; holdRem_ = 0; prevTrig_ = 0.0f; latched_ = false; stepCounter_ = 0; }

    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (kind_ == Kind::ProbPairs8) {
            if (idx == 0) probNorm_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
            else if (idx == 1) pairIdx_.store(static_cast<int>(std::clamp(std::round(v), 1.0f, 8.0f)), std::memory_order_relaxed);
            else if (idx == 2) variance_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
            return;
        }
        if (idx == 0) attMs_.store(std::clamp(v, 0.5f, 1000.0f), std::memory_order_relaxed);
        else if (idx == 1) holdMs_.store(std::clamp(v, 0.0f, 1000.0f), std::memory_order_relaxed);
        else if (idx == 2) decMs_.store(std::clamp(v, 5.0f, 4000.0f), std::memory_order_relaxed);
    }

    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        const float srF = static_cast<float>(sr_);
        const float attMs = attMs_.load(std::memory_order_relaxed);
        const float holdMs = holdMs_.load(std::memory_order_relaxed);
        const float decMs = decMs_.load(std::memory_order_relaxed);
        const float probNorm = probNorm_.load(std::memory_order_relaxed);
        const int pairIdx = pairIdx_.load(std::memory_order_relaxed);
        const float variance = variance_.load(std::memory_order_relaxed);
        const float attStep = 1.0f / std::max(1.0f, srF * attMs * 0.001f);
        const float decCoeff = std::exp(-4.5f / std::max(8.0f, srF * decMs * 0.001f));

        for (size_t i = 0; i < n; ++i) {
            const float tr = inputs[0].audioOrCv[i];
            const bool edge = (tr > 0.5f && prevTrig_ <= 0.5f);
            prevTrig_ = tr;

            if (kind_ == Kind::ProbPairs8) {
                if (edge) {
                    const int activeLane = ((stepCounter_++) + (pairIdx - 1)) % 8;
                    rng_ = rng_ * 1664525u + (1013904223u + static_cast<uint32_t>(activeLane * 7919));
                    const float u = static_cast<float>(rng_ >> 8) / 16777216.0f;
                    const float laneOffset = (static_cast<float>(activeLane) / 7.0f - 0.5f) * variance * 0.5f;
                    const float p = std::clamp(probNorm + laneOffset + inputs[1].audioOrCv[i], 0.0f, 1.0f);
                    latched_ = (u <= p);
                }
                outputs[0].audioOrCv[i] = (latched_ && tr > 0.5f) ? 1.0f : 0.0f;
                outputs[1].audioOrCv[i] = (!latched_ && tr > 0.5f) ? 1.0f : 0.0f;
            } else {
                if (edge) {
                    stage_ = (kind_ == Kind::TrigEnv) ? 2 : 1;
                    if (kind_ == Kind::TrigEnv) env_ = 1.0f;
                    holdRem_ = static_cast<int>(srF * holdMs * 0.001f);
                }
                if (stage_ == 1) {
                    env_ += attStep;
                    if (env_ >= 1.0f) { env_ = 1.0f; stage_ = (holdRem_ > 0) ? 2 : 3; }
                } else if (stage_ == 2) {
                    if (--holdRem_ <= 0) stage_ = 3;
                } else if (stage_ == 3) {
                    env_ *= decCoeff;
                    if (env_ < 1e-4f) { env_ = 0.0f; stage_ = 0; }
                }
                outputs[0].audioOrCv[i] = sanitizeAudio(env_);
                outputs[1].audioOrCv[i] = sanitizeAudio(1.0f - env_);
            }
        }
    }

private:
    const char* typeId_;
    Kind kind_;
    double sr_ = 48000.0;
    std::atomic<float> attMs_{12.0f}, holdMs_{35.0f}, decMs_{280.0f};
    std::atomic<float> probNorm_{0.65f}, variance_{0.25f};
    std::atomic<int> pairIdx_{1};
    float env_ = 0.0f, prevTrig_ = 0.0f;
    int stage_ = 0, holdRem_ = 0, stepCounter_ = 0;
    bool latched_ = false;
    uint32_t rng_ = 0x9933AABB;
};

} // namespace

template <typename NodeT, typename... Args>
void regFlag6B2(NodeRegistry& reg, const char* id, const char* name, const char* cat, Args... args)
{
    NodeT proto(id, args...);
    auto ports = proto.getPorts();
    auto params = proto.getParameters();
    NodeMetadata meta{
        .typeId = id, .displayName = name, .category = cat,
        .ports = std::vector<PortDescriptor>(ports.begin(), ports.end()),
        .parameters = std::vector<ParameterDescriptor>(params.begin(), params.end()),
    };
    reg.registerNode(std::move(meta), [id, args...]() { return std::make_unique<NodeT>(id, args...); });
}

void register_comp_adaptive_music(NodeRegistry& reg) { reg.registerType<AdaptiveMusicNode>("Adaptive Music Machine", "Composition"); }
void register_comp_chord_lattice(NodeRegistry& reg)  { regFlag6B2<CompFlagshipSeqNode>(reg, "comp.chord_lattice", "Tonnetz Chord Lattice", "Composition", CompFlagshipSeqNode::Kind::ChordLattice); }
void register_comp_chord_palette64(NodeRegistry& reg){ regFlag6B2<CompFlagshipSeqNode>(reg, "comp.chord_palette64", "64-Pad Chord Palette", "Composition", CompFlagshipSeqNode::Kind::ChordPalette64); }
void register_comp_groove_circle(NodeRegistry& reg)  { regFlag6B2<CompFlagshipSeqNode>(reg, "comp.groove_circle", "Polymetric Groove Circle", "Composition", CompFlagshipSeqNode::Kind::GrooveCircle); }
void register_route_vector_mix4(NodeRegistry& reg)   { regFlag6B2<FlagshipRouteNode>(reg, "route.vector_mix4", "4-Corner Vector Mixer", "Routing & Mixing", FlagshipRouteNode::Kind::VectorMix4); }
void register_route_matrix_16x16(NodeRegistry& reg)  { regFlag6B2<FlagshipRouteNode>(reg, "route.matrix_16x16", "16x16 Crosspoint Matrix", "Routing & Mixing", FlagshipRouteNode::Kind::Matrix16x16); }
void register_route_data_matrix16(NodeRegistry& reg) { regFlag6B2<FlagshipRouteNode>(reg, "route.data_matrix16", "16x16 Data/CV Matrix", "Routing & Mixing", FlagshipRouteNode::Kind::DataMatrix16); }
void register_route_radio_link(NodeRegistry& reg)    { regFlag6B2<FlagshipRouteNode>(reg, "route.radio_link", "Mutually Exclusive Radio Link", "Routing & Mixing", FlagshipRouteNode::Kind::RadioLink); }
void register_route_output_order(NodeRegistry& reg)  { regFlag6B2<FlagshipRouteNode>(reg, "route.output_order", "Sequential Output Order", "Routing & Mixing", FlagshipRouteNode::Kind::OutputOrder); }
void register_mod_ahd_env(NodeRegistry& reg)         { regFlag6B2<EnvelopeAndProbFlagshipNode>(reg, "mod.ahd_env", "AHD Percussive Envelope", "Modulators & LFOs", EnvelopeAndProbFlagshipNode::Kind::AhdEnv); }
void register_mod_trig_env(NodeRegistry& reg)        { regFlag6B2<EnvelopeAndProbFlagshipNode>(reg, "mod.trig_env", "Trigger Decay Envelope", "Modulators & LFOs", EnvelopeAndProbFlagshipNode::Kind::TrigEnv); }
void register_mod_prob_pairs8(NodeRegistry& reg)     { regFlag6B2<EnvelopeAndProbFlagshipNode>(reg, "mod.prob_pairs8", "Probability Pairs (1..8)", "Modulators & LFOs", EnvelopeAndProbFlagshipNode::Kind::ProbPairs8); }

void registerFlagshipParityNodes6BPart2(NodeRegistry& reg)
{
    register_comp_adaptive_music(reg);
    register_comp_chord_lattice(reg);
    register_comp_chord_palette64(reg);
    register_comp_groove_circle(reg);
    register_route_vector_mix4(reg);
    register_route_matrix_16x16(reg);
    register_route_data_matrix16(reg);
    register_route_radio_link(reg);
    register_route_output_order(reg);
    register_mod_ahd_env(reg);
    register_mod_trig_env(reg);
    register_mod_prob_pairs8(reg);
}

} // namespace plugit::nodes
