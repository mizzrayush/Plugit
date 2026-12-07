#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/SelectiveNodes.h"
#include "plugit/core/dsp/DspMath.h"
#include "plugit/core/dsp/DynamicsAndTapeKernels.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <string>

namespace plugit::nodes {

using namespace plugit::core;
using namespace plugit::core::dsp;

namespace {

// 1-10. System Diagnostics, 2nd-Order Butterworth DC Blocker, High-Pass TPDF Dither, Brickwall Limiter,
//       Multi-Mode Calibration Generator (Sine / Pink Noise / White Noise / Sweep) & Sticky Note
class SystemUtilityNode final : public NodeProcessor {
public:
    enum class Kind {
        SampleRateInfo, BlockSizeInfo, CpuMeterNode, DcBlockerPro, DitherTpdf,
        SafetyLimiter, TestToneGen, ImpulseGen, LatencyReport, CommentSticky
    };
    SystemUtilityNode(const char* id, Kind k) : typeId_(id), kind_(k) {}

    const char* getTypeId() const noexcept override { return typeId_; }

    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"inL", SignalType::Audio, false}, {"inR", SignalType::Audio, false},
            {"outL", SignalType::Audio, true}, {"outR", SignalType::Audio, true},
            {"infoCv", SignalType::CV, true}, {"infoData", SignalType::Data, true},
        };
        return kPorts;
    }

    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"paramA", "Freq / Bits / Limit", 16.0f, 10000.0f, 440.0f, 0.5f, ""},
            {"level", "Output / Ceiling", 0.0f, 1.0f, 0.25f, 1.0f, ""},
            {"mode", "Gen Mode / Shape", 0.0f, 3.0f, 0.0f, 1.0f, "", "Sine|Pink|White|Sweep", 1.0f},
        };
        return kParams;
    }

    void prepare(double sr, size_t bs) override
    {
        sr_ = std::max(8000.0, sr);
        blockSz_ = bs;
        dcHpL_.setHighpass(sr_, 10.0f, 0.7071f);
        dcHpR_.setHighpass(sr_, 10.0f, 0.7071f);
        reset();
    }

    void reset() noexcept override
    {
        dcHpL_.reset();
        dcHpR_.reset();
        ditherErrL_ = 0.0f;
        ditherErrR_ = 0.0f;
        limEnv_ = 1.0f;
        ph_ = 0.0f;
        sweepLog_ = 0.0f;
        pink_.fill(0.0f);
        fired_ = false;
    }

    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) pA_.store(std::clamp(v, 16.0f, 10000.0f), std::memory_order_relaxed);
        else if (idx == 1) lvl_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
        else if (idx == 2) mode_.store(static_cast<int>(std::clamp(std::round(v), 0.0f, 3.0f)), std::memory_order_relaxed);
    }

    bool setProgramSource(std::string_view s, std::string* = nullptr) override { note_ = std::string(s); return true; }
    std::string_view getProgramSource() const noexcept override { return note_; }

    bool readVisualTelemetry(NodeVisualTelemetry& out) const noexcept override
    {
        if (kind_ != Kind::CpuMeterNode)
            return false;
        out.primaryValue = lastCpuNorm_.load(std::memory_order_relaxed);
        out.secondaryValue = lastCpuPct_.load(std::memory_order_relaxed);
        return true;
    }

    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        const float srF = static_cast<float>(ctx.sampleRate > 0.0 ? ctx.sampleRate : sr_);
        const float relC = std::exp(-1.0f / std::max(16.0f, srF * 0.065f));
        const float pA = pA_.load(std::memory_order_relaxed);
        const float lvl = lvl_.load(std::memory_order_relaxed);
        const int mode = mode_.load(std::memory_order_relaxed);
        size_t dc = 0;

        for (size_t i = 0; i < n; ++i) {
            float l = inputs[0].audioOrCv[i];
            float r = inputs[1].audioOrCv[i];
            float info = 0.0f;

            switch (kind_) {
            case Kind::SampleRateInfo:
                info = srF / 192000.0f;
                break;
            case Kind::BlockSizeInfo:
                info = static_cast<float>(n) / static_cast<float>(kSubBlockSize);
                break;
            case Kind::CpuMeterNode: {
                if (ctx.hostCpuPercent > 0.0f) {
                    info = std::clamp(ctx.hostCpuPercent / 100.0f, 0.0f, 1.0f);
                    lastCpuPct_.store(ctx.hostCpuPercent, std::memory_order_relaxed);
                } else {
                    const float signalLoad = std::clamp((std::abs(l) + std::abs(r)) * 0.5f, 0.0f, 1.0f);
                    info = std::clamp(static_cast<float>(blockSz_) / 2048.0f + signalLoad * 0.25f, 0.0f, 1.0f);
                    lastCpuPct_.store(info * 100.0f, std::memory_order_relaxed);
                }
                lastCpuNorm_.store(info, std::memory_order_relaxed);
                break;
            }
            case Kind::LatencyReport: {
                const uint32_t lat = ctx.graphLatencySamples;
                info = static_cast<float>(lat) / 4096.0f;
                if (i == 0 && lat != prevReportedLat_ && outputs[3].dataEvents.size() >= 1 && outputs[3].dataCount) {
                    outputs[3].dataEvents[dc++] = DataAtom{DataAtom::Kind::Int, static_cast<double>(lat), 0};
                    *outputs[3].dataCount = dc;
                    prevReportedLat_ = lat;
                }
                break;
            }
            case Kind::DcBlockerPro:
                l = dcHpL_.process(l);
                r = dcHpR_.process(r);
                break;
            case Kind::DitherTpdf: {
                const float q = 1.0f / std::pow(2.0f, std::clamp(pA, 16.0f, 24.0f) - 1.0f);
                auto nextRand = [&]() noexcept {
                    rng_ = rng_ * 1664525u + 1013904223u;
                    return (static_cast<float>(rng_ >> 9) / 8388608.0f) - 1.0f;
                };
                const float tpdfL = (nextRand() - nextRand()) * 0.5f * q;
                const float tpdfR = (nextRand() - nextRand()) * 0.5f * q;
                // 1st-order noise-shaped quantization error feedback
                const float sL = l + tpdfL - ditherErrL_ * 0.5f;
                const float sR = r + tpdfR - ditherErrR_ * 0.5f;
                ditherErrL_ = sanitizeAudio(sL - l);
                ditherErrR_ = sanitizeAudio(sR - r);
                l = sanitizeAudio(sL);
                r = sanitizeAudio(sR);
                break;
            }
            case Kind::SafetyLimiter: {
                const float ceil = std::clamp(lvl * 0.9f + 0.1f, 0.1f, 1.0f);
                const float pk = std::max(std::abs(l), std::abs(r));
                const float targetG = (pk > ceil) ? (ceil / std::max(1e-6f, pk)) : 1.0f;
                limEnv_ = (targetG < limEnv_) ? targetG : (1.0f - (1.0f - limEnv_) * relC);
                l = std::clamp(sanitizeAudio(l * limEnv_), -ceil, ceil);
                r = std::clamp(sanitizeAudio(r * limEnv_), -ceil, ceil);
                info = 1.0f - limEnv_; // gain reduction telemetry
                break;
            }
            case Kind::TestToneGen: {
                rng_ = rng_ * 1664525u + 1013904223u;
                const float white = (static_cast<float>(rng_ >> 9) / 8388608.0f) - 1.0f;
                float s = 0.0f;
                if (mode == 1) { // Paul Kellet Pink Noise
                    pink_[0] = 0.99886f * pink_[0] + white * 0.0555179f;
                    pink_[1] = 0.99332f * pink_[1] + white * 0.0750759f;
                    pink_[2] = 0.96900f * pink_[2] + white * 0.1538520f;
                    pink_[3] = 0.86650f * pink_[3] + white * 0.3104856f;
                    pink_[4] = 0.55000f * pink_[4] + white * 0.5329522f;
                    pink_[5] = -0.7616f * pink_[5] - white * 0.0168980f;
                    s = (pink_[0] + pink_[1] + pink_[2] + pink_[3] + pink_[4] + pink_[5] + pink_[6] + white * 0.5362f) * 0.11f;
                    pink_[6] = white * 0.115926f;
                } else if (mode == 2) {
                    s = white;
                } else if (mode == 3) { // Logarithmic 20 Hz .. 16 kHz sweep
                    sweepLog_ += 0.25f / srF;
                    if (sweepLog_ >= 1.0f) sweepLog_ -= 1.0f;
                    const float f = 20.0f * std::pow(800.0f, sweepLog_);
                    ph_ += f / srF;
                    if (ph_ >= 1.0f) ph_ -= 1.0f;
                    s = std::sin(ph_ * kTwoPi);
                } else {
                    ph_ += std::clamp(pA, 20.0f, 10000.0f) / srF;
                    if (ph_ >= 1.0f) ph_ -= 1.0f;
                    s = std::sin(ph_ * kTwoPi);
                }
                l = s * lvl;
                r = l;
                info = s;
                break;
            }
            case Kind::ImpulseGen:
                l = (!fired_) ? lvl : 0.0f;
                r = l;
                info = l;
                fired_ = true;
                break;
            case Kind::CommentSticky:
                info = 1.0f;
                break;
            }

            outputs[0].audioOrCv[i] = sanitizeAudio(l);
            outputs[1].audioOrCv[i] = sanitizeAudio(r);
            outputs[2].audioOrCv[i] = sanitizeAudio(info);
        }
        if (dc == 0 && outputs[3].dataCount) *outputs[3].dataCount = 0;
    }

private:
    const char* typeId_;
    Kind kind_;
    double sr_ = 48000.0;
    size_t blockSz_ = 64;
    std::atomic<float> pA_{440.0f}, lvl_{0.25f};
    std::atomic<int> mode_{0};
    BiquadCore dcHpL_, dcHpR_;
    float ditherErrL_ = 0.0f, ditherErrR_ = 0.0f, limEnv_ = 1.0f, ph_ = 0.0f, sweepLog_ = 0.0f;
    std::array<float, 7> pink_{};
    bool fired_ = false;
    uint32_t rng_ = 998877u;
    uint32_t prevReportedLat_ = UINT32_MAX;
    std::string note_;
    std::atomic<float> lastCpuNorm_{0.0f};
    std::atomic<float> lastCpuPct_{0.0f};
};

// Pure Graph Annotation Sticky Note (0 audio ports, 0 DSP parameters)
class CommentStickyNode final : public NodeProcessor {
public:
    CommentStickyNode(const char* id, SystemUtilityNode::Kind) : typeId_(id) {}
    const char* getTypeId() const noexcept override { return typeId_; }
    std::span<const PortDescriptor> getPorts() const noexcept override { return {}; }
    std::span<const ParameterDescriptor> getParameters() const noexcept override { return {}; }
    void prepare(double, size_t) override {}
    void reset() noexcept override {}
    void setParameter(uint32_t, float) noexcept override {}
    void processSubBlock(const ProcessContext&, std::span<const PortView>, std::span<PortView>) noexcept override {}
    bool setProgramSource(std::string_view s, std::string* = nullptr) override { note_ = std::string(s); return true; }
    std::string_view getProgramSource() const noexcept override { return note_; }

private:
    const char* typeId_;
    std::string note_;
};

} // namespace

template <typename NodeT, typename... Args>
void regSys6B(NodeRegistry& reg, const char* id, const char* name, Args... args)
{
    NodeT proto(id, args...);
    auto ports = proto.getPorts();
    auto params = proto.getParameters();
    NodeMetadata meta{
        .typeId = id, .displayName = name, .category = "System & Utilities",
        .ports = std::vector<PortDescriptor>(ports.begin(), ports.end()),
        .parameters = std::vector<ParameterDescriptor>(params.begin(), params.end()),
    };
    reg.registerNode(std::move(meta), [id, args...]() { return std::make_unique<NodeT>(id, args...); });
}

void register_sys_sample_rate_info(NodeRegistry& reg) { regSys6B<SystemUtilityNode>(reg, "sys.sample_rate_info", "Sample Rate Info", SystemUtilityNode::Kind::SampleRateInfo); }
void register_sys_block_size_info(NodeRegistry& reg)  { regSys6B<SystemUtilityNode>(reg, "sys.block_size_info", "Block Size Info", SystemUtilityNode::Kind::BlockSizeInfo); }
void register_sys_cpu_meter_node(NodeRegistry& reg)   { regSys6B<SystemUtilityNode>(reg, "sys.cpu_meter_node", "DSP CPU Meter", SystemUtilityNode::Kind::CpuMeterNode); }
void register_sys_dc_blocker_pro(NodeRegistry& reg)   { regSys6B<SystemUtilityNode>(reg, "sys.dc_blocker_pro", "DC Blocker Pro (10Hz)", SystemUtilityNode::Kind::DcBlockerPro); }
void register_sys_dither_tpdf(NodeRegistry& reg)      { regSys6B<SystemUtilityNode>(reg, "sys.dither_tpdf", "TPDF Mastering Dither", SystemUtilityNode::Kind::DitherTpdf); }
void register_sys_safety_limiter(NodeRegistry& reg)   { regSys6B<SystemUtilityNode>(reg, "sys.safety_limiter", "NaN/Peak Safety Limiter", SystemUtilityNode::Kind::SafetyLimiter); }
void register_sys_test_tone_gen(NodeRegistry& reg)    { regSys6B<SystemUtilityNode>(reg, "sys.test_tone_gen", "Calibration Test Tone", SystemUtilityNode::Kind::TestToneGen); }
void register_sys_impulse_gen(NodeRegistry& reg)      { regSys6B<SystemUtilityNode>(reg, "sys.impulse_gen", "Dirac Impulse Generator", SystemUtilityNode::Kind::ImpulseGen); }
void register_sys_latency_report(NodeRegistry& reg)   { regSys6B<SystemUtilityNode>(reg, "sys.latency_report", "PDC Latency Probe", SystemUtilityNode::Kind::LatencyReport); }
void register_sys_comment_sticky(NodeRegistry& reg)   { regSys6B<CommentStickyNode>(reg, "sys.comment_sticky", "Graph Sticky Note", SystemUtilityNode::Kind::CommentSticky); }

void registerSystemUtilNodes6B(NodeRegistry& reg)
{
    register_sys_sample_rate_info(reg); register_sys_block_size_info(reg);
    register_sys_cpu_meter_node(reg); register_sys_dc_blocker_pro(reg);
    register_sys_dither_tpdf(reg); register_sys_safety_limiter(reg);
    register_sys_test_tone_gen(reg); register_sys_impulse_gen(reg);
    register_sys_latency_report(reg); register_sys_comment_sticky(reg);
}

} // namespace plugit::nodes
