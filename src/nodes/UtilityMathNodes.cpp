#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/SelectiveNodes.h"
#include "plugit/core/dsp/DspMath.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstring>

namespace plugit::nodes {
namespace {

using namespace plugit::core;

// 19. util.gain
class GainNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "util.gain"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"in", SignalType::Audio, false},
            {"modCv", SignalType::CV, false},
            {"out", SignalType::Audio, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"gain", "Gain", 0.0f, 2.0f, 1.0f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double sampleRate, size_t) override
    {
        smoother_.prepare(sampleRate, 5.0f);
        smoother_.reset(gain_.load(std::memory_order_relaxed));
    }
    void reset() noexcept override { smoother_.reset(gain_.load(std::memory_order_relaxed)); }
    void setParameter(uint32_t idx, float value) noexcept override
    {
        if (idx == 0) gain_.store(std::clamp(value, 0.0f, 4.0f), std::memory_order_relaxed);
    }

    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        smoother_.setTarget(gain_.load(std::memory_order_relaxed));
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        for (size_t i = 0; i < n; ++i) {
            const float g = std::max(0.0f, smoother_.next() + inputs[1].audioOrCv[i]);
            outputs[0].audioOrCv[i] = inputs[0].audioOrCv[i] * g;
        }
    }

private:
    dsp::OnePoleSmoother smoother_;
    std::atomic<float> gain_{1.0f};
};

// 20. util.mixer4
class Mixer4Node final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "util.mixer4"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"in1", SignalType::Audio, false},
            {"in2", SignalType::Audio, false},
            {"in3", SignalType::Audio, false},
            {"in4", SignalType::Audio, false},
            {"out", SignalType::Audio, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"ch1", "Ch 1", 0.0f, 1.5f, 1.0f, 1.0f, ""},
            {"ch2", "Ch 2", 0.0f, 1.5f, 1.0f, 1.0f, ""},
            {"ch3", "Ch 3", 0.0f, 1.5f, 1.0f, 1.0f, ""},
            {"ch4", "Ch 4", 0.0f, 1.5f, 1.0f, 1.0f, ""},
            {"master", "Master", 0.0f, 1.5f, 1.0f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double, size_t) override {}
    void reset() noexcept override {}
    void setParameter(uint32_t idx, float value) noexcept override
    {
        if (idx < 4) ch_[idx].store(std::clamp(value, 0.0f, 2.0f), std::memory_order_relaxed);
        else if (idx == 4) master_.store(std::clamp(value, 0.0f, 2.0f), std::memory_order_relaxed);
    }

    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const float g0 = ch_[0].load(std::memory_order_relaxed);
        const float g1 = ch_[1].load(std::memory_order_relaxed);
        const float g2 = ch_[2].load(std::memory_order_relaxed);
        const float g3 = ch_[3].load(std::memory_order_relaxed);
        const float m = master_.load(std::memory_order_relaxed);
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        for (size_t i = 0; i < n; ++i) {
            outputs[0].audioOrCv[i] = (inputs[0].audioOrCv[i] * g0 + inputs[1].audioOrCv[i] * g1
                                    + inputs[2].audioOrCv[i] * g2 + inputs[3].audioOrCv[i] * g3) * m;
        }
    }

private:
    std::array<std::atomic<float>, 4> ch_{1.0f, 1.0f, 1.0f, 1.0f};
    std::atomic<float> master_{1.0f};
};

// 21. util.xfade
class CrossfadeNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "util.xfade"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"inA", SignalType::Audio, false},
            {"inB", SignalType::Audio, false},
            {"mixCv", SignalType::CV, false},
            {"out", SignalType::Audio, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"mix", "Mix A/B", 0.0f, 1.0f, 0.5f, 1.0f, ""},
            {"equalPower", "Equal Power", 0.0f, 1.0f, 1.0f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double, size_t) override {}
    void reset() noexcept override {}
    void setParameter(uint32_t idx, float value) noexcept override
    {
        if (idx == 0) mix_.store(std::clamp(value, 0.0f, 1.0f), std::memory_order_relaxed);
        if (idx == 1) eqPower_.store(value >= 0.5f ? 1.0f : 0.0f, std::memory_order_relaxed);
    }

    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const float baseMix = mix_.load(std::memory_order_relaxed);
        const bool eq = eqPower_.load(std::memory_order_relaxed) >= 0.5f;
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        for (size_t i = 0; i < n; ++i) {
            const float m = std::clamp(baseMix + inputs[2].audioOrCv[i] * 0.5f, 0.0f, 1.0f);
            const float a = inputs[0].audioOrCv[i];
            const float b = inputs[1].audioOrCv[i];
            if (eq) {
                const float angle = m * (dsp::kPi * 0.5f);
                outputs[0].audioOrCv[i] = a * std::cos(angle) + b * std::sin(angle);
            } else {
                outputs[0].audioOrCv[i] = a * (1.0f - m) + b * m;
            }
        }
    }

private:
    std::atomic<float> mix_{0.5f};
    std::atomic<float> eqPower_{1.0f};
};

// 22. math.arith
class MathArithNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "math.arith"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"a", SignalType::CV, false},
            {"b", SignalType::CV, false},
            {"out", SignalType::CV, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"op", "Operation", 0.0f, 5.0f, 0.0f, 1.0f, ""}, // Add, Sub, Mul, Div, Min, Max
        };
        return kParams;
    }
    void prepare(double, size_t) override {}
    void reset() noexcept override {}
    void setParameter(uint32_t idx, float value) noexcept override
    {
        if (idx == 0) op_.store(static_cast<int>(std::clamp(value, 0.0f, 5.0f)), std::memory_order_relaxed);
    }

    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const int op = op_.load(std::memory_order_relaxed);
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        for (size_t i = 0; i < n; ++i) {
            const float a = inputs[0].audioOrCv[i];
            const float b = inputs[1].audioOrCv[i];
            float y = 0.0f;
            switch (op) {
            case 0: y = a + b; break;
            case 1: y = a - b; break;
            case 2: y = a * b; break;
            case 3: y = (std::abs(b) > 1.0e-5f) ? (a / b) : 0.0f; break;
            case 4: y = std::min(a, b); break;
            case 5: y = std::max(a, b); break;
            default: break;
            }
            outputs[0].audioOrCv[i] = dsp::sanitizeSample(y);
        }
    }

private:
    std::atomic<int> op_{0};
};

// 23. math.scale_offset
class ScaleOffsetNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "math.scale_offset"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"in", SignalType::CV, false},
            {"out", SignalType::CV, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"scale", "Scale", -4.0f, 4.0f, 1.0f, 1.0f, ""},
            {"offset", "Offset", -4.0f, 4.0f, 0.0f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double, size_t) override {}
    void reset() noexcept override {}
    void setParameter(uint32_t idx, float value) noexcept override
    {
        if (idx == 0) scale_.store(std::clamp(value, -16.0f, 16.0f), std::memory_order_relaxed);
        if (idx == 1) offset_.store(std::clamp(value, -16.0f, 16.0f), std::memory_order_relaxed);
    }

    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const float s = scale_.load(std::memory_order_relaxed);
        const float o = offset_.load(std::memory_order_relaxed);
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        for (size_t i = 0; i < n; ++i)
            outputs[0].audioOrCv[i] = inputs[0].audioOrCv[i] * s + o;
    }

private:
    std::atomic<float> scale_{1.0f}, offset_{0.0f};
};

// 24. math.quantize_pitch
class QuantizePitchNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "math.quantize_pitch"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"pitchIn", SignalType::CV, false},
            {"pitchOut", SignalType::CV, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"edo", "EDO Divisions", 5.0f, 24.0f, 12.0f, 1.0f, ""},
            {"scaleMask", "Scale Mode", 0.0f, 2.0f, 0.0f, 1.0f, ""}, // 0=Chromatic, 1=Major, 2=MinorPent
        };
        return kParams;
    }
    void prepare(double, size_t) override {}
    void reset() noexcept override {}
    void setParameter(uint32_t idx, float value) noexcept override
    {
        if (idx == 0) edo_.store(std::clamp(std::round(value), 5.0f, 24.0f), std::memory_order_relaxed);
        if (idx == 1) mode_.store(static_cast<int>(std::clamp(value, 0.0f, 2.0f)), std::memory_order_relaxed);
    }

    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        static constexpr int kMajor[7] = {0, 2, 4, 5, 7, 9, 11};
        static constexpr int kMinorPent[5] = {0, 3, 5, 7, 10};

        const float edo = edo_.load(std::memory_order_relaxed);
        const int mode = mode_.load(std::memory_order_relaxed);
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);

        for (size_t i = 0; i < n; ++i) {
            const float oct = inputs[0].audioOrCv[i];
            if (mode == 0 || static_cast<int>(edo) != 12) {
                outputs[0].audioOrCv[i] = std::round(oct * edo) / edo;
            } else {
                const float semis = oct * 12.0f;
                const float octFloor = std::floor(semis / 12.0f);
                const float rem = semis - octFloor * 12.0f;
                int best = 0;
                float bestDist = 99.0f;
                if (mode == 1) {
                    for (int s : kMajor) {
                        const float d = std::abs(rem - static_cast<float>(s));
                        if (d < bestDist) { bestDist = d; best = s; }
                    }
                } else {
                    for (int s : kMinorPent) {
                        const float d = std::abs(rem - static_cast<float>(s));
                        if (d < bestDist) { bestDist = d; best = s; }
                    }
                }
                outputs[0].audioOrCv[i] = octFloor + static_cast<float>(best) / 12.0f;
            }
        }
    }

private:
    std::atomic<float> edo_{12.0f};
    std::atomic<int> mode_{0};
};

// 25. util.unit_delay (explicit 64-sample sub-block delay node)
class UnitDelayNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "util.unit_delay"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"in", SignalType::Audio, false},
            {"out", SignalType::Audio, true},
        };
        return kPorts;
    }
    void prepare(double, size_t) override { reset(); }
    void reset() noexcept override { prev_.fill(0.0f); }
    void setParameter(uint32_t, float) noexcept override {}

    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        std::memcpy(outputs[0].audioOrCv.data(), prev_.data(), n * sizeof(float));
        std::memcpy(prev_.data(), inputs[0].audioOrCv.data(), n * sizeof(float));
    }

private:
    std::array<float, kSubBlockSize> prev_{};
};

// 26. util.scope_tap (lock-free audio tap for UI oscilloscopes)
class ScopeTapNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "util.scope_tap"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"in", SignalType::Audio, false},
            {"out", SignalType::Audio, true},
        };
        return kPorts;
    }
    void prepare(double, size_t) override { reset(); }
    void reset() noexcept override { ring_.fill(0.0f); writePos_.store(0, std::memory_order_relaxed); }
    void setParameter(uint32_t, float) noexcept override {}

    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        size_t pos = writePos_.load(std::memory_order_relaxed);
        for (size_t i = 0; i < n; ++i) {
            const float x = inputs[0].audioOrCv[i];
            outputs[0].audioOrCv[i] = x;
            ring_[pos & (kRingSize - 1)] = x;
            ++pos;
        }
        writePos_.store(pos, std::memory_order_release);
    }

    size_t readScopePreview(std::span<float> dst) const noexcept override
    {
        const size_t count = std::min(dst.size(), kRingSize);
        const size_t endPos = writePos_.load(std::memory_order_acquire);
        const size_t startPos = endPos - count;
        for (size_t i = 0; i < count; ++i)
            dst[i] = ring_[(startPos + i) & (kRingSize - 1)];
        return count;
    }

    static constexpr size_t kRingSize = 1024;

private:
    std::array<float, kRingSize> ring_{};
    std::atomic<size_t> writePos_{0};
};

} // namespace

void register_util_gain(NodeRegistry& r) { r.registerType<GainNode>("Gain / VCA", "Utility"); }
void register_util_mixer4(NodeRegistry& r) { r.registerType<Mixer4Node>("4-Ch Mixer", "Utility"); }
void register_util_xfade(NodeRegistry& r) { r.registerType<CrossfadeNode>("Crossfader", "Utility"); }
void register_math_arith(NodeRegistry& r) { r.registerType<MathArithNode>("Math Arithmetic", "Math"); }
void register_math_scale_offset(NodeRegistry& r) { r.registerType<ScaleOffsetNode>("Scale & Offset", "Math"); }
void register_math_quantize_pitch(NodeRegistry& r) { r.registerType<QuantizePitchNode>("Pitch Quantizer", "Math"); }
void register_util_unit_delay(NodeRegistry& r) { r.registerType<UnitDelayNode>("Sub-Block Unit Delay", "Utility"); }
void register_util_scope_tap(NodeRegistry& r) { r.registerType<ScopeTapNode>("Scope Tap", "Utility"); }

void registerUtilityMathNodes(NodeRegistry& registry)
{
    register_util_gain(registry);
    register_util_mixer4(registry);
    register_util_xfade(registry);
    register_math_arith(registry);
    register_math_scale_offset(registry);
    register_math_quantize_pitch(registry);
    register_util_unit_delay(registry);
    register_util_scope_tap(registry);
}

} // namespace plugit::nodes
