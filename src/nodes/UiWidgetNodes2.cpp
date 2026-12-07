#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/SelectiveNodes.h"
#include "plugit/core/dsp/DspMath.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>

namespace plugit::nodes {
namespace {

using namespace plugit::core;

// 239. core.sidechain_in (4-bus stereo sidechain / Device Input inside nested containers)
class CoreSidechainInNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "core.sidechain_in"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"sc1L", SignalType::Audio, true}, {"sc1R", SignalType::Audio, true},
            {"sc2L", SignalType::Audio, true}, {"sc2R", SignalType::Audio, true},
            {"sc3L", SignalType::Audio, true}, {"sc3R", SignalType::Audio, true},
            {"sc4L", SignalType::Audio, true}, {"sc4R", SignalType::Audio, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"deviceInput", "Device Input", 0.0f, 1.0f, 0.0f, 1.0f, ""},
            {"gain", "Gain", 0.0f, 2.0f, 1.0f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double sr, size_t) override { smooth_.prepare(sr, 5.0f); smooth_.reset(gain_.load(std::memory_order_relaxed)); }
    void reset() noexcept override { smooth_.reset(gain_.load(std::memory_order_relaxed)); }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) deviceIn_.store(v >= 0.5f ? 1 : 0, std::memory_order_relaxed);
        if (idx == 1) gain_.store(std::clamp(v, 0.0f, 2.0f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView>, std::span<PortView> outputs) noexcept override
    {
        smooth_.setTarget(gain_.load(std::memory_order_relaxed));
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        const bool useHost = (deviceIn_.load(std::memory_order_relaxed) != 0);
        for (size_t i = 0; i < n; ++i) {
            const float g = smooth_.next();
            for (size_t b = 0; b < 4; ++b) {
                const float* pL = ctx.hostSidechainInLeft[b];
                const float* pR = ctx.hostSidechainInRight[b];
                if (b == 0 && useHost && pL == nullptr) {
                    pL = ctx.hostAudioInLeft;
                    pR = ctx.hostAudioInRight;
                }
                outputs[b * 2].audioOrCv[i] = dsp::sanitizeSample(pL ? pL[i] * g : 0.0f);
                outputs[b * 2 + 1].audioOrCv[i] = dsp::sanitizeSample(pR ? pR[i] * g : 0.0f);
            }
        }
    }
private:
    dsp::OnePoleSmoother smooth_;
    std::atomic<int> deviceIn_{0};
    std::atomic<float> gain_{1.0f};
};

// 240. ui.jack_in (Front Panel live Audio/CV/MIDI/Data patch socket with Normalled CV fallback)
class UiJackInNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "ui.jack_in"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"cable",      SignalType::CV,    false},
            {"normal",     SignalType::CV,    false},
            {"cableAudio", SignalType::Audio, false},
            {"cableMidi",  SignalType::Midi,  false},
            {"cableData",  SignalType::Data,  false},
            {"out",        SignalType::CV,    true},
            {"connected",  SignalType::Data,  true},
            {"outAudio",   SignalType::Audio, true},
            {"outMidi",    SignalType::Midi,  true},
            {"outData",    SignalType::Data,  true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"normalledCv",    "Normalled CV",  0.0f,  1.0f, 1.0f, 1.0f, ""},
            {"normalVal",      "Normal Value", -10.0f, 10.0f, 0.0f, 1.0f, ""},
            {"connectedState", "Connected",     0.0f,  1.0f, 0.0f, 1.0f, ""},
            {"signalType",     "Signal",        0.0f,  3.0f, 1.0f, 1.0f, "", "Audio|CV|MIDI|Data", 1.0f},
        };
        return kParams;
    }
    void prepare(double, size_t) override { prevConn_ = -1; }
    void reset() noexcept override { prevConn_ = -1; }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) normalled_.store(v >= 0.5f ? 1 : 0, std::memory_order_relaxed);
        else if (idx == 1) normalVal_.store(v, std::memory_order_relaxed);
        else if (idx == 2) connected_.store(v >= 0.5f ? 1 : 0, std::memory_order_relaxed);
        else if (idx == 3) sigType_.store(std::clamp(static_cast<int>(std::round(v)), 0, 3), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const int conn = connected_.load(std::memory_order_relaxed);
        const bool normOn = (normalled_.load(std::memory_order_relaxed) != 0);
        const float nVal = normalVal_.load(std::memory_order_relaxed);
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        for (size_t i = 0; i < n; ++i) {
            const float sig = (conn != 0) ? inputs[0].audioOrCv[i] : (normOn ? (inputs[1].audioOrCv[i] + nVal) : 0.0f);
            outputs[0].audioOrCv[i] = dsp::sanitizeSample(sig);
            outputs[2].audioOrCv[i] = (conn != 0) ? dsp::sanitizeSample(inputs[2].audioOrCv[i]) : 0.0f;
        }
        size_t outM = 0;
        if (conn != 0 && inputs[3].midiCount != nullptr && outputs[3].midiCount != nullptr) {
            const size_t inM = std::min(*inputs[3].midiCount, outputs[3].midiEvents.size());
            for (size_t i = 0; i < inM; ++i) outputs[3].midiEvents[outM++] = inputs[3].midiEvents[i];
        }
        if (outputs[3].midiCount != nullptr) *outputs[3].midiCount = outM;

        size_t outD = 0;
        if (conn != prevConn_ && !outputs[1].dataEvents.empty()) {
            prevConn_ = conn;
            outputs[1].dataEvents[outD++] = DataAtom{DataAtom::Kind::Int, static_cast<double>(conn), 0};
        }
        *outputs[1].dataCount = outD;

        size_t outPassD = 0;
        if (conn != 0 && inputs[4].dataCount != nullptr && outputs[4].dataCount != nullptr) {
            const size_t inD = std::min(*inputs[4].dataCount, outputs[4].dataEvents.size());
            for (size_t i = 0; i < inD; ++i) outputs[4].dataEvents[outPassD++] = inputs[4].dataEvents[i];
        }
        if (outputs[4].dataCount != nullptr) *outputs[4].dataCount = outPassD;
    }
private:
    std::atomic<int> normalled_{1}, connected_{0}, sigType_{1};
    std::atomic<float> normalVal_{0.0f};
    int prevConn_ = -1;
};

// 241. ui.jack_out (Front Panel output socket + Connected out)
class UiJackOutNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "ui.jack_out"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"in",         SignalType::CV,    false},
            {"inAudio",    SignalType::Audio, false},
            {"inMidi",     SignalType::Midi,  false},
            {"inData",     SignalType::Data,  false},
            {"cable",      SignalType::CV,    true},
            {"connected",  SignalType::Data,  true},
            {"cableAudio", SignalType::Audio, true},
            {"cableMidi",  SignalType::Midi,  true},
            {"cableData",  SignalType::Data,  true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"connectedState", "Connected", 0.0f, 1.0f, 0.0f, 1.0f, ""},
            {"signalType",     "Signal",    0.0f, 3.0f, 1.0f, 1.0f, "", "Audio|CV|MIDI|Data", 1.0f},
        };
        return kParams;
    }
    void prepare(double, size_t) override { prevConn_ = -1; }
    void reset() noexcept override { prevConn_ = -1; }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) connected_.store(v >= 0.5f ? 1 : 0, std::memory_order_relaxed);
        else if (idx == 1) sigType_.store(std::clamp(static_cast<int>(std::round(v)), 0, 3), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        for (size_t i = 0; i < n; ++i) {
            outputs[0].audioOrCv[i] = dsp::sanitizeSample(inputs[0].audioOrCv[i]);
            outputs[2].audioOrCv[i] = dsp::sanitizeSample(inputs[1].audioOrCv[i]);
        }
        size_t outM = 0;
        if (inputs[2].midiCount != nullptr && outputs[3].midiCount != nullptr) {
            const size_t inM = std::min(*inputs[2].midiCount, outputs[3].midiEvents.size());
            for (size_t i = 0; i < inM; ++i) outputs[3].midiEvents[outM++] = inputs[2].midiEvents[i];
        }
        if (outputs[3].midiCount != nullptr) *outputs[3].midiCount = outM;

        const int conn = connected_.load(std::memory_order_relaxed);
        size_t outD = 0;
        if (conn != prevConn_ && !outputs[1].dataEvents.empty()) {
            prevConn_ = conn;
            outputs[1].dataEvents[outD++] = DataAtom{DataAtom::Kind::Int, static_cast<double>(conn), 0};
        }
        *outputs[1].dataCount = outD;

        size_t outPassD = 0;
        if (inputs[3].dataCount != nullptr && outputs[4].dataCount != nullptr) {
            const size_t inD = std::min(*inputs[3].dataCount, outputs[4].dataEvents.size());
            for (size_t i = 0; i < inD; ++i) outputs[4].dataEvents[outPassD++] = inputs[3].dataEvents[i];
        }
        if (outputs[4].dataCount != nullptr) *outputs[4].dataCount = outPassD;
    }
private:
    std::atomic<int> connected_{0}, sigType_{1};
    int prevConn_ = -1;
};

// 242..243 Dual-output control nodes (Range Slider & XY Pad)
class UiDualOutputWidgetNode final : public NodeProcessor {
public:
    UiDualOutputWidgetNode(const char* typeId, const char* n0, const char* n1, float d0, float d1)
        : typeId_(typeId), params_{{{n0, n0, 0.0f, 1.0f, d0, 1.0f, ""}, {n1, n1, 0.0f, 1.0f, d1, 1.0f, ""}}}
    {
        v_[0].store(d0, std::memory_order_relaxed);
        v_[1].store(d1, std::memory_order_relaxed);
    }
    const char* getTypeId() const noexcept override { return typeId_; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"appearance", SignalType::Data, false},
            {"outA", SignalType::CV, true},
            {"outB", SignalType::CV, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override { return params_; }
    void prepare(double sr, size_t) override { s0_.prepare(sr, 6.0f); s1_.prepare(sr, 6.0f); }
    void reset() noexcept override { s0_.reset(v_[0].load(std::memory_order_relaxed)); s1_.reset(v_[1].load(std::memory_order_relaxed)); }
    void setParameter(uint32_t idx, float v) noexcept override { if (idx < 2) v_[idx].store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed); }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView>, std::span<PortView> outputs) noexcept override
    {
        s0_.setTarget(v_[0].load(std::memory_order_relaxed));
        s1_.setTarget(v_[1].load(std::memory_order_relaxed));
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        for (size_t i = 0; i < n; ++i) {
            outputs[0].audioOrCv[i] = dsp::sanitizeSample(s0_.next());
            outputs[1].audioOrCv[i] = dsp::sanitizeSample(s1_.next());
        }
    }
private:
    const char* typeId_;
    std::array<ParameterDescriptor, 2> params_;
    dsp::OnePoleSmoother s0_, s1_;
    std::array<std::atomic<float>, 2> v_;
};

// 244..250 Lightweight widget/state/transport UI nodes
class UiSimpleWidgetNode final : public NodeProcessor {
public:
    UiSimpleWidgetNode(const char* typeId, const char* paramId, const char* paramName, float minV, float maxV, float defV)
        : typeId_(typeId), param_{paramId, paramName, minV, maxV, defV, 1.0f, ""}
    {
        val_.store(defV, std::memory_order_relaxed);
    }
    const char* getTypeId() const noexcept override { return typeId_; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"in", SignalType::Data, false},
            {"appearance", SignalType::Data, false},
            {"cvOut", SignalType::CV, true},
            {"dataOut", SignalType::Data, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override { return {&param_, 1}; }
    void prepare(double, size_t) override { prevSent_ = -99999.0f; }
    void reset() noexcept override { prevSent_ = -99999.0f; }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) val_.store(std::clamp(v, param_.minValue, param_.maxValue), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t inD = (inputs[0].dataCount != nullptr) ? *inputs[0].dataCount : 0;
        float cur = val_.load(std::memory_order_relaxed);
        if (inD > 0) {
            cur = std::clamp(static_cast<float>(inputs[0].dataEvents[inD - 1].numericValue), param_.minValue, param_.maxValue);
            val_.store(cur, std::memory_order_relaxed);
        }
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        for (size_t i = 0; i < n; ++i)
            outputs[0].audioOrCv[i] = dsp::sanitizeSample(cur);
        size_t outD = 0;
        if (std::abs(cur - prevSent_) > 1e-5f && !outputs[1].dataEvents.empty()) {
            prevSent_ = cur;
            outputs[1].dataEvents[outD++] = DataAtom{DataAtom::Kind::Float, static_cast<double>(cur), 0};
        }
        *outputs[1].dataCount = outD;
    }
    bool readVisualTelemetry(NodeVisualTelemetry& out) const noexcept override
    {
        out.primaryValue = val_.load(std::memory_order_relaxed);
        return true;
    }
private:
    const char* typeId_;
    ParameterDescriptor param_;
    std::atomic<float> val_{0.0f};
    float prevSent_ = -99999.0f;
};

// 251. midi.learn (Captures last-touched MIDI CC/Note; never persists armed learn toggle!)
class MidiLearnNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "midi.learn"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"midiIn", SignalType::Midi, false},
            {"value", SignalType::CV, true},
            {"gate", SignalType::CV, true},
            {"dataOut", SignalType::Data, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"learn", "Learn", 0.0f, 1.0f, 0.0f, 1.0f, ""},
            {"learnedCc", "Learned CC", -1.0f, 127.0f, -1.0f, 1.0f, ""},
            {"learnedNote", "Learned Note", -1.0f, 127.0f, -1.0f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double, size_t) override { prevOut_ = -1.0f; }
    void reset() noexcept override { gate_ = 0.0f; prevOut_ = -1.0f; }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) learnArmed_.store(v >= 0.5f ? 1 : 0, std::memory_order_relaxed);
        if (idx == 1) learnedCc_.store(static_cast<int>(std::round(v)), std::memory_order_relaxed);
        if (idx == 2) learnedNote_.store(static_cast<int>(std::round(v)), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t mCount = (inputs[0].midiCount != nullptr) ? *inputs[0].midiCount : 0;
        const bool armed = (learnArmed_.load(std::memory_order_relaxed) != 0);
        int targetCc = learnedCc_.load(std::memory_order_relaxed);
        int targetNote = learnedNote_.load(std::memory_order_relaxed);

        for (size_t i = 0; i < mCount; ++i) {
            const auto& ev = inputs[0].midiEvents[i];
            const uint8_t kind = ev.status & 0xF0u;
            if (kind == 0xB0u) {
                if (armed) {
                    targetCc = static_cast<int>(ev.data1);
                    targetNote = -1;
                    learnedCc_.store(targetCc, std::memory_order_relaxed);
                    learnedNote_.store(-1, std::memory_order_relaxed);
                    learnArmed_.store(0, std::memory_order_relaxed);
                }
                if (targetCc == static_cast<int>(ev.data1))
                    val_.store(static_cast<float>(ev.data2) / 127.0f, std::memory_order_relaxed);
            } else if (kind == 0x90u && ev.data2 > 0) {
                if (armed) {
                    targetNote = static_cast<int>(ev.data1);
                    targetCc = -1;
                    learnedNote_.store(targetNote, std::memory_order_relaxed);
                    learnedCc_.store(-1, std::memory_order_relaxed);
                    learnArmed_.store(0, std::memory_order_relaxed);
                }
                if (targetNote == static_cast<int>(ev.data1)) {
                    val_.store(static_cast<float>(ev.data2) / 127.0f, std::memory_order_relaxed);
                    gate_ = 1.0f;
                }
            } else if ((kind == 0x80u || (kind == 0x90u && ev.data2 == 0)) && targetNote == static_cast<int>(ev.data1)) {
                gate_ = 0.0f;
            }
        }

        const float cur = val_.load(std::memory_order_relaxed);
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        for (size_t i = 0; i < n; ++i) {
            outputs[0].audioOrCv[i] = cur;
            outputs[1].audioOrCv[i] = gate_;
        }
        size_t outD = 0;
        if (std::abs(cur - prevOut_) > 1e-4f && !outputs[2].dataEvents.empty()) {
            prevOut_ = cur;
            outputs[2].dataEvents[outD++] = DataAtom{DataAtom::Kind::Float, static_cast<double>(cur), 0};
        }
        *outputs[2].dataCount = outD;
    }
private:
    std::atomic<int> learnArmed_{0}, learnedCc_{-1}, learnedNote_{-1};
    std::atomic<float> val_{0.0f};
    float gate_ = 0.0f, prevOut_ = -1.0f;
};

template <typename Fn>
inline void registerSimpleUiWidget(NodeRegistry& r, const char* typeId, const char* name,
                                   const char* pId, const char* pName, float minV, float maxV, float defV)
{
    UiSimpleWidgetNode proto(typeId, pId, pName, minV, maxV, defV);
    auto portsSpan = proto.getPorts();
    auto paramsSpan = proto.getParameters();
    NodeMetadata meta{
        .typeId = typeId,
        .displayName = name,
        .category = "UI Widgets",
        .ports = std::vector<PortDescriptor>(portsSpan.begin(), portsSpan.end()),
        .parameters = std::vector<ParameterDescriptor>(paramsSpan.begin(), paramsSpan.end()),
    };
    r.registerNode(std::move(meta), [=]() {
        return std::make_unique<UiSimpleWidgetNode>(typeId, pId, pName, minV, maxV, defV);
    });
}

inline void registerDualUiWidget(NodeRegistry& r, const char* typeId, const char* name,
                                 const char* p0, const char* p1, float d0, float d1)
{
    UiDualOutputWidgetNode proto(typeId, p0, p1, d0, d1);
    auto portsSpan = proto.getPorts();
    auto paramsSpan = proto.getParameters();
    NodeMetadata meta{
        .typeId = typeId,
        .displayName = name,
        .category = "UI Widgets",
        .ports = std::vector<PortDescriptor>(portsSpan.begin(), portsSpan.end()),
        .parameters = std::vector<ParameterDescriptor>(paramsSpan.begin(), paramsSpan.end()),
    };
    r.registerNode(std::move(meta), [=]() {
        return std::make_unique<UiDualOutputWidgetNode>(typeId, p0, p1, d0, d1);
    });
}

// 253. conv.cv_to_data — Samples incoming CV stream into Data Float atoms on change
class ConvCvToDataNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "conv.cv_to_data"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kP[] = {
            {"cv", SignalType::CV, false}, {"data", SignalType::Data, true}
        };
        return kP;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kP[] = {
            {"eps", "Threshold", 0.0f, 0.25f, 0.001f, 1.0f, ""}
        };
        return kP;
    }
    void prepare(double, size_t) override { hasLast_ = false; lastVal_ = 0.0f; }
    void reset() noexcept override { hasLast_ = false; lastVal_ = 0.0f; }
    void setParameter(uint32_t i, float v) noexcept override { if (i == 0) eps_.store(std::max(0.0f, v), std::memory_order_relaxed); }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> in, std::span<PortView> out) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        const float sample = (n > 0 && !in[0].audioOrCv.empty()) ? dsp::sanitizeSample(in[0].audioOrCv[n - 1]) : 0.0f;
        const float thr = eps_.load(std::memory_order_relaxed);
        size_t cnt = 0;
        if ((!hasLast_ || std::abs(sample - lastVal_) >= thr) && !out[0].dataEvents.empty()) {
            lastVal_ = sample;
            hasLast_ = true;
            out[0].dataEvents[cnt++] = DataAtom{DataAtom::Kind::Float, static_cast<double>(sample), 0};
        }
        *out[0].dataCount = cnt;
    }
private:
    std::atomic<float> eps_{0.001f};
    float lastVal_ = 0.0f;
    bool hasLast_ = false;
};

// 254. conv.cv_to_event — Rising-edge threshold comparator emitting Data Bang events
class ConvCvToEventNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "conv.cv_to_event"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kP[] = {
            {"cv", SignalType::CV, false}, {"event", SignalType::Data, true}
        };
        return kP;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kP[] = {
            {"threshold", "Threshold", -1.0f, 1.0f, 0.5f, 1.0f, ""}
        };
        return kP;
    }
    void prepare(double, size_t) override { high_ = false; }
    void reset() noexcept override { high_ = false; }
    void setParameter(uint32_t i, float v) noexcept override { if (i == 0) thr_.store(v, std::memory_order_relaxed); }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> in, std::span<PortView> out) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        const float th = thr_.load(std::memory_order_relaxed);
        size_t cnt = 0;
        for (size_t i = 0; i < n; ++i) {
            const float x = in[0].audioOrCv[i];
            if (!high_ && x >= th) {
                high_ = true;
                if (cnt < out[0].dataEvents.size())
                    out[0].dataEvents[cnt++] = DataAtom{DataAtom::Kind::Bang, 1.0, static_cast<uint32_t>(i)};
            } else if (high_ && x < th * 0.85f) {
                high_ = false;
            }
        }
        *out[0].dataCount = cnt;
    }
private:
    std::atomic<float> thr_{0.5f};
    bool high_ = false;
};

// 255. conv.data_to_cv — Holds & slews incoming Data numeric atoms into smooth audio-rate CV
class ConvDataToCvNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "conv.data_to_cv"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kP[] = {
            {"data", SignalType::Data, false}, {"cv", SignalType::CV, true}
        };
        return kP;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kP[] = {
            {"smoothMs", "Smooth", 0.0f, 100.0f, 5.0f, 1.0f, "ms"}
        };
        return kP;
    }
    void prepare(double sr, size_t) override { sr_ = std::max(8000.0, sr); holdSamples_ = 0; smooth_.prepare(sr_, std::max(0.1f, smoothMs_.load())); smooth_.reset(target_); }
    void reset() noexcept override { target_ = 0.0f; holdSamples_ = 0; smooth_.reset(0.0f); }
    void setParameter(uint32_t i, float v) noexcept override { if (i == 0) smoothMs_.store(std::clamp(v, 0.0f, 100.0f), std::memory_order_relaxed); }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> in, std::span<PortView> out) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        const size_t evCnt = in[0].dataCount ? *in[0].dataCount : 0;
        const int bangHoldLen = std::max(128, static_cast<int>(sr_ * 0.015)); // 15 ms trigger pulse width
        for (size_t e = 0; e < evCnt; ++e) {
            const auto& ev = in[0].dataEvents[e];
            if (ev.kind == DataAtom::Kind::Bang) {
                target_ = 1.0f;
                holdSamples_ = bangHoldLen;
                smooth_.reset(1.0f); // Sample-accurate rising trigger edge; tail slews smoothly on release
            } else {
                holdSamples_ = 0;
                target_ = static_cast<float>(ev.numericValue);
            }
        }
        smooth_.prepare(sr_, std::max(0.1f, smoothMs_.load(std::memory_order_relaxed)));
        for (size_t i = 0; i < n; ++i) {
            if (holdSamples_ > 0) {
                --holdSamples_;
                if (holdSamples_ == 0)
                    target_ = 0.0f;
            }
            smooth_.setTarget(target_);
            out[0].audioOrCv[i] = dsp::sanitizeSample(smooth_.next());
        }
    }
private:
    dsp::OnePoleSmoother smooth_;
    std::atomic<float> smoothMs_{5.0f};
    double sr_ = 48000.0;
    float target_ = 0.0f;
    int holdSamples_ = 0;
};

} // namespace

void register_core_sidechain_in(NodeRegistry& r)      { r.registerType<CoreSidechainInNode>("Sidechain In", "I/O"); }
void register_ui_jack_in(NodeRegistry& r)             { r.registerType<UiJackInNode>("Jack In", "UI Widgets"); }
void register_ui_jack_out(NodeRegistry& r)            { r.registerType<UiJackOutNode>("Jack Out", "UI Widgets"); }
void register_ui_widget_range_slider(NodeRegistry& r) { registerDualUiWidget(r, "ui.widget_range_slider", "Range Slider", "minVal", "maxVal", 0.2f, 0.8f); }
void register_ui_widget_xy_pad(NodeRegistry& r)       { registerDualUiWidget(r, "ui.widget_xy_pad", "XY Pad", "x", "y", 0.5f, 0.5f); }
void register_ui_widget_radio_group(NodeRegistry& r)  { registerSimpleUiWidget<void>(r, "ui.widget_radio_group", "Radio Group", "index", "Index", 0.0f, 15.0f, 0.0f); }
void register_ui_widget_combobox(NodeRegistry& r)     { registerSimpleUiWidget<void>(r, "ui.widget_combobox", "ComboBox", "index", "Index", 0.0f, 31.0f, 0.0f); }
void register_ui_widget_text_input(NodeRegistry& r)   { registerSimpleUiWidget<void>(r, "ui.widget_text_input", "Text Input", "trigger", "Trigger", 0.0f, 1.0f, 0.0f); }
void register_ui_widget_states(NodeRegistry& r)       { registerSimpleUiWidget<void>(r, "ui.widget_states", "States", "stateIdx", "State Index", 0.0f, 31.0f, 0.0f); }
void register_ui_widget_state_morpher(NodeRegistry& r){ registerSimpleUiWidget<void>(r, "ui.widget_state_morpher", "State Morpher", "morph", "Morph", 0.0f, 1.0f, 0.0f); }
void register_ui_widget_loop_ring(NodeRegistry& r)    { registerSimpleUiWidget<void>(r, "ui.widget_loop_ring", "Loop Ring", "phase", "Phase", 0.0f, 1.0f, 0.0f); }
void register_ui_widget_preset_manager(NodeRegistry& r){ registerSimpleUiWidget<void>(r, "ui.widget_preset_manager", "Preset Manager", "program", "Program", 0.0f, 127.0f, 0.0f); }
void register_ui_widget_midi_drag_export(NodeRegistry& r){ registerSimpleUiWidget<void>(r, "ui.widget_midi_drag_export", "MIDI Drag Exporter", "export", "Export", 0.0f, 1.0f, 0.0f); }
void register_midi_learn(NodeRegistry& r)             { r.registerType<MidiLearnNode>("MIDI Learn", "MIDI"); }
void register_conv_cv_to_data(NodeRegistry& r)        { r.registerType<ConvCvToDataNode>("CV To Data", "Convert"); }
void register_conv_cv_to_event(NodeRegistry& r)       { r.registerType<ConvCvToEventNode>("CV To Event", "Convert"); }
void register_conv_data_to_cv(NodeRegistry& r)        { r.registerType<ConvDataToCvNode>("Data To CV", "Convert"); }

void registerUiWidgetNodes2(NodeRegistry& registry)
{
    register_core_sidechain_in(registry);
    register_ui_jack_in(registry);
    register_ui_jack_out(registry);
    register_ui_widget_range_slider(registry);
    register_ui_widget_xy_pad(registry);
    register_ui_widget_radio_group(registry);
    register_ui_widget_combobox(registry);
    register_ui_widget_text_input(registry);
    register_ui_widget_states(registry);
    register_ui_widget_state_morpher(registry);
    register_ui_widget_loop_ring(registry);
    register_ui_widget_preset_manager(registry);
    register_ui_widget_midi_drag_export(registry);
    register_midi_learn(registry);
    register_conv_cv_to_data(registry);
    register_conv_cv_to_event(registry);
    register_conv_data_to_cv(registry);
}

} // namespace plugit::nodes
