#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/SelectiveNodes.h"
#include "plugit/core/dsp/DspMath.h"
#include <algorithm>
#include <atomic>
#include <cmath>

namespace plugit::nodes {
namespace {

using namespace plugit::core;

// 55. math.trig
class TrigMathNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "math.trig"; }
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
            {"op", "Function", 0.0f, 4.0f, 0.0f, 1.0f, ""}, // Sin, Cos, Tanh, Abs, Sign
        };
        return kParams;
    }
    void prepare(double, size_t) override {}
    void reset() noexcept override {}
    void setParameter(uint32_t idx, float value) noexcept override
    {
        if (idx == 0) op_.store(static_cast<int>(std::clamp(value, 0.0f, 4.0f)), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const int op = op_.load(std::memory_order_relaxed);
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        for (size_t i = 0; i < n; ++i) {
            const float x = inputs[0].audioOrCv[i];
            float y = x;
            switch (op) {
            case 0: y = std::sin(x * dsp::kPi); break;
            case 1: y = std::cos(x * dsp::kPi); break;
            case 2: y = dsp::fastTanh(x); break;
            case 3: y = std::abs(x); break;
            case 4: y = (x > 0.0f) ? 1.0f : ((x < 0.0f) ? -1.0f : 0.0f); break;
            default: break;
            }
            outputs[0].audioOrCv[i] = y;
        }
    }

private:
    std::atomic<int> op_{0};
};

// 56. math.compare
class CompareNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "math.compare"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"a", SignalType::CV, false},
            {"b", SignalType::CV, false},
            {"gateOut", SignalType::CV, true},
            {"riseBang", SignalType::Data, true},
        };
        return kPorts;
    }
    void prepare(double, size_t) override { prevHigh_ = false; }
    void reset() noexcept override { prevHigh_ = false; }
    void setParameter(uint32_t, float) noexcept override {}
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        size_t bangCount = 0;
        for (size_t i = 0; i < n; ++i) {
            const bool high = inputs[0].audioOrCv[i] > inputs[1].audioOrCv[i];
            outputs[0].audioOrCv[i] = high ? 1.0f : 0.0f;
            if (high && !prevHigh_ && bangCount < outputs[1].dataEvents.size()) {
                outputs[1].dataEvents[bangCount++] = DataAtom{DataAtom::Kind::Bang, 1.0, static_cast<uint32_t>(i)};
            }
            prevHigh_ = high;
        }
        *outputs[1].dataCount = bangCount;
    }

private:
    bool prevHigh_ = false;
};

// 57. math.clamp_wrap
class ClampWrapNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "math.clamp_wrap"; }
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
            {"mode", "Mode", 0.0f, 2.0f, 0.0f, 1.0f, ""}, // Clamp, Fold, Wrap
            {"limit", "Limit", 0.1f, 2.0f, 1.0f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double, size_t) override {}
    void reset() noexcept override {}
    void setParameter(uint32_t idx, float value) noexcept override
    {
        if (idx == 0) mode_.store(static_cast<int>(std::clamp(value, 0.0f, 2.0f)), std::memory_order_relaxed);
        if (idx == 1) limit_.store(std::clamp(value, 0.05f, 4.0f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const int m = mode_.load(std::memory_order_relaxed);
        const float lim = limit_.load(std::memory_order_relaxed);
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        for (size_t i = 0; i < n; ++i) {
            const float x = inputs[0].audioOrCv[i];
            if (m == 0) outputs[0].audioOrCv[i] = std::clamp(x, -lim, lim);
            else if (m == 1) outputs[0].audioOrCv[i] = dsp::wavefold(x / lim) * lim;
            else {
                const float norm = (x + lim) / (2.0f * lim);
                outputs[0].audioOrCv[i] = (norm - std::floor(norm)) * (2.0f * lim) - lim;
            }
        }
    }

private:
    std::atomic<int> mode_{0};
    std::atomic<float> limit_{1.0f};
};

// 58. math.rectify
class RectifyNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "math.rectify"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"in", SignalType::Audio, false},
            {"out", SignalType::Audio, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"fullWave", "Full Wave", 0.0f, 1.0f, 1.0f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double, size_t) override {}
    void reset() noexcept override {}
    void setParameter(uint32_t idx, float value) noexcept override
    {
        if (idx == 0) full_.store(value >= 0.5f ? 1 : 0, std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const bool full = full_.load(std::memory_order_relaxed) != 0;
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        for (size_t i = 0; i < n; ++i) {
            const float x = inputs[0].audioOrCv[i];
            outputs[0].audioOrCv[i] = full ? std::abs(x) : std::max(0.0f, x);
        }
    }

private:
    std::atomic<int> full_{1};
};

// 59. math.attenuverter
class AttenuverterNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "math.attenuverter"; }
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
            {"amount", "Amount", -2.0f, 2.0f, 1.0f, 1.0f, ""},
            {"bias", "Bias", -1.0f, 1.0f, 0.0f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double, size_t) override {}
    void reset() noexcept override {}
    void setParameter(uint32_t idx, float value) noexcept override
    {
        if (idx == 0) amt_.store(std::clamp(value, -4.0f, 4.0f), std::memory_order_relaxed);
        if (idx == 1) bias_.store(std::clamp(value, -4.0f, 4.0f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const float a = amt_.load(std::memory_order_relaxed);
        const float b = bias_.load(std::memory_order_relaxed);
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        for (size_t i = 0; i < n; ++i)
            outputs[0].audioOrCv[i] = inputs[0].audioOrCv[i] * a + b;
    }

private:
    std::atomic<float> amt_{1.0f}, bias_{0.0f};
};

// 60. util.pan
class PanNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "util.pan"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"in", SignalType::Audio, false},
            {"panCv", SignalType::CV, false},
            {"outL", SignalType::Audio, true},
            {"outR", SignalType::Audio, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"pan", "Pan", -1.0f, 1.0f, 0.0f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double, size_t) override {}
    void reset() noexcept override {}
    void setParameter(uint32_t idx, float value) noexcept override
    {
        if (idx == 0) pan_.store(std::clamp(value, -1.0f, 1.0f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const float basePan = pan_.load(std::memory_order_relaxed);
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        for (size_t i = 0; i < n; ++i) {
            const float p = std::clamp(basePan + inputs[1].audioOrCv[i], -1.0f, 1.0f) * 0.5f + 0.5f;
            const float angle = p * (dsp::kPi * 0.5f);
            const float x = inputs[0].audioOrCv[i];
            outputs[0].audioOrCv[i] = x * std::cos(angle);
            outputs[1].audioOrCv[i] = x * std::sin(angle);
        }
    }

private:
    std::atomic<float> pan_{0.0f};
};

// 61. util.stereo_balance
class StereoBalanceNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "util.stereo_balance"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"inL", SignalType::Audio, false},
            {"inR", SignalType::Audio, false},
            {"outL", SignalType::Audio, true},
            {"outR", SignalType::Audio, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"balance", "Balance", -1.0f, 1.0f, 0.0f, 1.0f, ""},
            {"swapLR", "Swap L/R", 0.0f, 1.0f, 0.0f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double, size_t) override {}
    void reset() noexcept override {}
    void setParameter(uint32_t idx, float value) noexcept override
    {
        if (idx == 0) bal_.store(std::clamp(value, -1.0f, 1.0f), std::memory_order_relaxed);
        if (idx == 1) swap_.store(value >= 0.5f ? 1 : 0, std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const float b = bal_.load(std::memory_order_relaxed);
        const bool sw = swap_.load(std::memory_order_relaxed) != 0;
        const float gL = (b > 0.0f) ? (1.0f - b) : 1.0f;
        const float gR = (b < 0.0f) ? (1.0f + b) : 1.0f;
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        for (size_t i = 0; i < n; ++i) {
            const float l = inputs[sw ? 1 : 0].audioOrCv[i];
            const float r = inputs[sw ? 0 : 1].audioOrCv[i];
            outputs[0].audioOrCv[i] = l * gL;
            outputs[1].audioOrCv[i] = r * gR;
        }
    }

private:
    std::atomic<float> bal_{0.0f};
    std::atomic<int> swap_{0};
};

// 62. util.switch2
class Switch2Node final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "util.switch2"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"inA", SignalType::Audio, false},
            {"inB", SignalType::Audio, false},
            {"selCv", SignalType::CV, false},
            {"out", SignalType::Audio, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"selectB", "Select A/B", 0.0f, 1.0f, 0.0f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double, size_t) override {}
    void reset() noexcept override {}
    void setParameter(uint32_t idx, float value) noexcept override
    {
        if (idx == 0) sel_.store(value >= 0.5f ? 1 : 0, std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const bool paramB = sel_.load(std::memory_order_relaxed) != 0;
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        for (size_t i = 0; i < n; ++i) {
            const bool useB = paramB || (inputs[2].audioOrCv[i] >= 0.5f);
            outputs[0].audioOrCv[i] = inputs[useB ? 1 : 0].audioOrCv[i];
        }
    }

private:
    std::atomic<int> sel_{0};
};

// 63. util.mute_solo
class MuteDimNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "util.mute_solo"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"in", SignalType::Audio, false},
            {"out", SignalType::Audio, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"mute", "Mute", 0.0f, 1.0f, 0.0f, 1.0f, ""},
            {"dim", "Dim (-12dB)", 0.0f, 1.0f, 0.0f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double sampleRate, size_t) override { smoother_.prepare(sampleRate, 5.0f); smoother_.reset(1.0f); }
    void reset() noexcept override { smoother_.reset(1.0f); }
    void setParameter(uint32_t idx, float value) noexcept override
    {
        if (idx == 0) mute_.store(value >= 0.5f ? 1 : 0, std::memory_order_relaxed);
        if (idx == 1) dim_.store(value >= 0.5f ? 1 : 0, std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const float target = mute_.load(std::memory_order_relaxed) ? 0.0f : (dim_.load(std::memory_order_relaxed) ? 0.25f : 1.0f);
        smoother_.setTarget(target);
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        for (size_t i = 0; i < n; ++i)
            outputs[0].audioOrCv[i] = inputs[0].audioOrCv[i] * smoother_.next();
    }

private:
    dsp::OnePoleSmoother smoother_;
    std::atomic<int> mute_{0}, dim_{0};
};

// 64. util.meter_rms
class RmsMeterNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "util.meter_rms"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"in", SignalType::Audio, false},
            {"out", SignalType::Audio, true},
            {"rmsCv", SignalType::CV, true},
        };
        return kPorts;
    }
    void prepare(double, size_t) override { rms_ = 0.0f; }
    void reset() noexcept override { rms_ = 0.0f; }
    void setParameter(uint32_t, float) noexcept override {}
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        float sumSq = 0.0f;
        for (size_t i = 0; i < n; ++i) {
            const float x = inputs[0].audioOrCv[i];
            outputs[0].audioOrCv[i] = x;
            sumSq += x * x;
        }
        const float blockRms = std::sqrt(sumSq / static_cast<float>(std::max<size_t>(1, n)));
        rms_ = rms_ * 0.85f + blockRms * 0.15f;
        std::fill_n(outputs[1].audioOrCv.data(), n, rms_);
        atomicRms_.store(rms_, std::memory_order_relaxed);
    }

private:
    float rms_ = 0.0f;
    std::atomic<float> atomicRms_{0.0f};
};

} // namespace

void register_math_trig(NodeRegistry& r) { r.registerType<TrigMathNode>("Trig / Shaping Math", "Math"); }
void register_math_compare(NodeRegistry& r) { r.registerType<CompareNode>("Comparator", "Math"); }
void register_math_clamp_wrap(NodeRegistry& r) { r.registerType<ClampWrapNode>("Clamp / Fold / Wrap", "Math"); }
void register_math_rectify(NodeRegistry& r) { r.registerType<RectifyNode>("Rectifier", "Math"); }
void register_math_attenuverter(NodeRegistry& r) { r.registerType<AttenuverterNode>("Attenuverter", "Math"); }
void register_util_pan(NodeRegistry& r) { r.registerType<PanNode>("Equal-Power Panner", "Utility"); }
void register_util_stereo_balance(NodeRegistry& r) { r.registerType<StereoBalanceNode>("Stereo Balance", "Utility"); }
void register_util_switch2(NodeRegistry& r) { r.registerType<Switch2Node>("2-to-1 Switch", "Utility"); }
void register_util_mute_solo(NodeRegistry& r) { r.registerType<MuteDimNode>("Mute / Dim", "Utility"); }
void register_util_meter_rms(NodeRegistry& r) { r.registerType<RmsMeterNode>("RMS Meter & Tap", "Utility"); }

void registerUtilityMathNodes2(NodeRegistry& registry)
{
    register_math_trig(registry);
    register_math_compare(registry);
    register_math_clamp_wrap(registry);
    register_math_rectify(registry);
    register_math_attenuverter(registry);
    register_util_pan(registry);
    register_util_stereo_balance(registry);
    register_util_switch2(registry);
    register_util_mute_solo(registry);
    register_util_meter_rms(registry);
}

} // namespace plugit::nodes
