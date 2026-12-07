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

// 229. ui.widget_knob
class UiWidgetKnobNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "ui.widget_knob"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"in", SignalType::CV, false},
            {"set", SignalType::Data, false},
            {"appearance", SignalType::Data, false},
            {"out", SignalType::CV, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"value",      "Value",   0.0f,       1.0f,     0.5f, 1.0f, ""},
            {"minVal",     "Min",    -20000.0f, 20000.0f,   0.0f, 1.0f, ""},
            {"maxVal",     "Max",    -20000.0f, 20000.0f,   1.0f, 0.4f, ""},
            {"defaultVal", "Default",-20000.0f, 20000.0f,   0.5f, 1.0f, ""},
            {"step",       "Step",    0.0f,     1000.0f,    0.0f, 0.4f, ""},
            {"curve",      "Curve",  -1.0f,     1.0f,       0.0f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double sr, size_t) override { smooth_.prepare(sr, 8.0f); smooth_.reset(val_.load(std::memory_order_relaxed)); }
    void reset() noexcept override { smooth_.reset(val_.load(std::memory_order_relaxed)); }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) val_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
        else if (idx == 1) minV_.store(std::clamp(v, -20000.0f, 20000.0f), std::memory_order_relaxed);
        else if (idx == 2) maxV_.store(std::clamp(v, -20000.0f, 20000.0f), std::memory_order_relaxed);
        else if (idx == 3) defV_.store(std::clamp(v, -20000.0f, 20000.0f), std::memory_order_relaxed);
        else if (idx == 4) stepV_.store(std::clamp(v, 0.0f, 1000.0f), std::memory_order_relaxed);
        else if (idx == 5) curveV_.store(std::clamp(v, -1.0f, 1.0f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        float norm = val_.load(std::memory_order_relaxed);
        const size_t dataN = (inputs[1].dataCount != nullptr) ? *inputs[1].dataCount : 0;
        if (dataN > 0) norm = std::clamp(static_cast<float>(inputs[1].dataEvents[dataN - 1].numericValue), 0.0f, 1.0f);

        smooth_.setTarget(norm);
        const float lo = minV_.load(std::memory_order_relaxed);
        const float hi = maxV_.load(std::memory_order_relaxed);
        const float step = stepV_.load(std::memory_order_relaxed);
        const float curve = curveV_.load(std::memory_order_relaxed);
        const float expP = std::pow(2.0f, -curve * 2.0f);
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        for (size_t i = 0; i < n; ++i) {
            const float s = std::clamp(smooth_.next() + inputs[0].audioOrCv[i], 0.0f, 1.0f);
            const float shaped = (std::abs(curve) > 1.0e-4f) ? std::pow(s, expP) : s;
            float plain = lo + shaped * (hi - lo);
            if (step > 0.0f && hi > lo) {
                plain = lo + std::round((plain - lo) / step) * step;
                plain = std::clamp(plain, std::min(lo, hi), std::max(lo, hi));
            }
            outputs[0].audioOrCv[i] = dsp::sanitizeCv(plain);
        }
        if (n > 0) liveOut_.store(outputs[0].audioOrCv[n - 1], std::memory_order_relaxed);
    }
    bool readVisualTelemetry(NodeVisualTelemetry& out) const noexcept override
    {
        out.primaryValue = val_.load(std::memory_order_relaxed);
        out.secondaryValue = liveOut_.load(std::memory_order_relaxed);
        return true;
    }
private:
    dsp::OnePoleSmoother smooth_;
    std::atomic<float> val_{0.5f}, minV_{0.0f}, maxV_{1.0f}, defV_{0.5f}, stepV_{0.0f}, curveV_{0.0f}, liveOut_{0.5f};
};

// 230. ui.widget_slider
class UiWidgetSliderNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "ui.widget_slider"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"modIn", SignalType::CV, false},
            {"appearance", SignalType::Data, false},
            {"out", SignalType::CV, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"value", "Position", 0.0f, 1.0f, 0.5f, 1.0f, ""},
            {"bipolar", "Bipolar", 0.0f, 1.0f, 0.0f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double sr, size_t) override { smooth_.prepare(sr, 6.0f); smooth_.reset(val_.load(std::memory_order_relaxed)); }
    void reset() noexcept override { smooth_.reset(val_.load(std::memory_order_relaxed)); }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) val_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
        if (idx == 1) bipolar_.store(v >= 0.5f ? 1 : 0, std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        smooth_.setTarget(val_.load(std::memory_order_relaxed));
        const bool bip = bipolar_.load(std::memory_order_relaxed) != 0;
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        for (size_t i = 0; i < n; ++i) {
            const float s = smooth_.next() + inputs[0].audioOrCv[i];
            outputs[0].audioOrCv[i] = dsp::sanitizeSample(bip ? (s * 2.0f - 1.0f) : s);
        }
    }
private:
    dsp::OnePoleSmoother smooth_;
    std::atomic<float> val_{0.5f};
    std::atomic<int> bipolar_{0};
};

// 231. ui.widget_toggle
class UiWidgetToggleNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "ui.widget_toggle"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"trigIn", SignalType::Data, false},
            {"appearance", SignalType::Data, false},
            {"onOut", SignalType::CV, true},
            {"changed", SignalType::Data, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"state", "On / Off", 0.0f, 1.0f, 1.0f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double, size_t) override { prevState_ = state_.load(std::memory_order_relaxed); }
    void reset() noexcept override { prevState_ = state_.load(std::memory_order_relaxed); }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) state_.store(v >= 0.5f ? 1 : 0, std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t inD = (inputs[0].dataCount != nullptr) ? *inputs[0].dataCount : 0;
        int s = state_.load(std::memory_order_relaxed);
        if (inD > 0) {
            s = (s == 0) ? 1 : 0;
            state_.store(s, std::memory_order_relaxed);
        }

        size_t outD = 0;
        if (s != prevState_) {
            prevState_ = s;
            if (!outputs[1].dataEvents.empty())
                outputs[1].dataEvents[outD++] = DataAtom{DataAtom::Kind::Bang, static_cast<double>(s), 0};
        }
        *outputs[1].dataCount = outD;

        const float cv = (s != 0) ? 1.0f : 0.0f;
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        std::fill_n(outputs[0].audioOrCv.data(), n, cv);
    }
private:
    std::atomic<int> state_{1};
    int prevState_ = 1;
};

// 232. ui.widget_button
class UiWidgetButtonNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "ui.widget_button"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"appearance", SignalType::Data, false},
            {"gateCv", SignalType::CV, true},
            {"bangOut", SignalType::Data, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"pressed", "Trigger", 0.0f, 1.0f, 0.0f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double, size_t) override { prevPressed_ = false; }
    void reset() noexcept override { prevPressed_ = false; }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) pressed_.store(v >= 0.5f ? 1 : 0, std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView>, std::span<PortView> outputs) noexcept override
    {
        const bool p = pressed_.load(std::memory_order_relaxed) != 0;
        size_t outD = 0;
        if (p && !prevPressed_ && !outputs[1].dataEvents.empty())
            outputs[1].dataEvents[outD++] = DataAtom{DataAtom::Kind::Bang, 1.0, 0};
        prevPressed_ = p;
        *outputs[1].dataCount = outD;
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        std::fill_n(outputs[0].audioOrCv.data(), n, p ? 1.0f : 0.0f);
    }
private:
    std::atomic<int> pressed_{0};
    bool prevPressed_ = false;
};

// 233. ui.widget_text
class UiWidgetTextNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "ui.widget_text"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"valueIn", SignalType::CV, false},
            {"appearance", SignalType::Data, false},
            {"passOut", SignalType::CV, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"fontSize", "Font Size", 8.0f, 36.0f, 13.0f, 1.0f, "pt"},
            {"align", "Align", 0.0f, 2.0f, 1.0f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double, size_t) override {}
    void reset() noexcept override {}
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) size_.store(v, std::memory_order_relaxed);
        if (idx == 1) align_.store(v, std::memory_order_relaxed);
    }
    bool setProgramSource(std::string_view text, std::string*) override
    {
        customText_ = std::string(text.substr(0, 128));
        return true;
    }
    std::string_view getProgramSource() const noexcept override { return customText_; }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        std::copy_n(inputs[0].audioOrCv.data(), n, outputs[0].audioOrCv.data());
        if (n > 0) liveVal_.store(inputs[0].audioOrCv[n - 1], std::memory_order_relaxed);
    }
    bool readVisualTelemetry(NodeVisualTelemetry& out) const noexcept override
    {
        out.primaryValue = liveVal_.load(std::memory_order_relaxed);
        out.secondaryValue = size_.load(std::memory_order_relaxed);
        out.stage = static_cast<int32_t>(std::round(align_.load(std::memory_order_relaxed)));
        return true;
    }
private:
    std::atomic<float> size_{13.0f}, align_{1.0f}, liveVal_{0.0f};
    std::string customText_{"PLUGIT"};
};

// 234. ui.widget_mse (Interactive Multi-Stage ADBDSR Envelope Widget Node)
class UiWidgetMseNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "ui.widget_mse"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"gateCv", SignalType::CV, false},
            {"resetCv", SignalType::CV, false},
            {"envOut", SignalType::CV, true},
            {"eoc", SignalType::Data, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"attack", "Attack", 0.002f, 4.0f, 0.02f, 0.4f, "s"},
            {"decay", "Decay", 0.005f, 4.0f, 0.18f, 0.4f, "s"},
            {"breakLvl", "Break Lvl", 0.0f, 1.0f, 0.8f, 1.0f, ""},
            {"sustain", "Sustain", 0.0f, 1.0f, 0.55f, 1.0f, ""},
            {"release", "Release", 0.005f, 6.0f, 0.35f, 0.4f, "s"},
            {"curve", "Curve", -1.0f, 1.0f, 0.0f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double sr, size_t) override { sr_ = std::max(8000.0, sr); reset(); }
    void reset() noexcept override { stage_ = 0; phase_ = 0.0f; level_ = 0.0f; startLvl_ = 0.0f; prevGate_ = false; }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) atk_.store(std::clamp(v, 0.002f, 4.0f), std::memory_order_relaxed);
        if (idx == 1) dec_.store(std::clamp(v, 0.005f, 4.0f), std::memory_order_relaxed);
        if (idx == 2) brk_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
        if (idx == 3) sus_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
        if (idx == 4) rel_.store(std::clamp(v, 0.005f, 6.0f), std::memory_order_relaxed);
        if (idx == 5) crv_.store(std::clamp(v, -1.0f, 1.0f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const float atkS = atk_.load(std::memory_order_relaxed) * static_cast<float>(sr_);
        const float decS = dec_.load(std::memory_order_relaxed) * static_cast<float>(sr_);
        const float brk = brk_.load(std::memory_order_relaxed);
        const float sus = sus_.load(std::memory_order_relaxed);
        const float relS = rel_.load(std::memory_order_relaxed) * static_cast<float>(sr_);
        const float expPow = std::pow(2.0f, -crv_.load(std::memory_order_relaxed) * 1.5f);

        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        size_t eocCount = 0;

        for (size_t i = 0; i < n; ++i) {
            const bool gate = inputs[0].audioOrCv[i] >= 0.5f;
            if (inputs[1].audioOrCv[i] >= 0.5f) reset();

            if (gate && !prevGate_) {
                stage_ = 1; phase_ = 0.0f; startLvl_ = level_;
            } else if (!gate && prevGate_ && stage_ != 0) {
                stage_ = 4; phase_ = 0.0f; startLvl_ = level_;
            }
            prevGate_ = gate;

            if (stage_ == 1) { // Attack 0 -> 1
                phase_ += 1.0f / std::max(1.0f, atkS);
                const float t = std::pow(std::clamp(phase_, 0.0f, 1.0f), expPow);
                level_ = startLvl_ + (1.0f - startLvl_) * t;
                if (phase_ >= 1.0f) { stage_ = 2; phase_ = 0.0f; startLvl_ = 1.0f; }
            } else if (stage_ == 2) { // Decay 1 -> brk then sus
                phase_ += 1.0f / std::max(1.0f, decS);
                const float t = std::pow(std::clamp(phase_, 0.0f, 1.0f), expPow);
                if (t < 0.5f)
                    level_ = 1.0f + (brk - 1.0f) * (t * 2.0f);
                else
                    level_ = brk + (sus - brk) * ((t - 0.5f) * 2.0f);
                if (phase_ >= 1.0f) { stage_ = 3; level_ = sus; }
            } else if (stage_ == 3) {
                level_ = sus;
            } else if (stage_ == 4) {
                phase_ += 1.0f / std::max(1.0f, relS);
                const float t = std::pow(std::clamp(phase_, 0.0f, 1.0f), expPow);
                level_ = startLvl_ * (1.0f - t);
                if (phase_ >= 1.0f) {
                    stage_ = 0; level_ = 0.0f;
                    if (eocCount < outputs[1].dataEvents.size())
                        outputs[1].dataEvents[eocCount++] = DataAtom{DataAtom::Kind::Bang, 1.0, static_cast<uint32_t>(i)};
                }
            }
            outputs[0].audioOrCv[i] = std::clamp(level_, 0.0f, 1.0f);
        }
        *outputs[1].dataCount = eocCount;
        teleLevel_.store(level_, std::memory_order_relaxed);
        telePhase_.store(phase_, std::memory_order_relaxed);
        teleStage_.store(stage_, std::memory_order_relaxed);
    }
    bool readVisualTelemetry(NodeVisualTelemetry& out) const noexcept override
    {
        out.primaryValue = teleLevel_.load(std::memory_order_relaxed);
        out.phase = telePhase_.load(std::memory_order_relaxed);
        out.stage = teleStage_.load(std::memory_order_relaxed);
        return true;
    }
private:
    double sr_ = 48000.0;
    int stage_ = 0; // 0=idle, 1=atk, 2=dec, 3=sus, 4=rel
    float phase_ = 0.0f, level_ = 0.0f, startLvl_ = 0.0f;
    bool prevGate_ = false;
    std::atomic<float> atk_{0.02f}, dec_{0.18f}, brk_{0.8f}, sus_{0.55f}, rel_{0.35f}, crv_{0.0f};
    std::atomic<float> teleLevel_{0.0f}, telePhase_{0.0f};
    std::atomic<int> teleStage_{0};
};

// 235. ui.colour
class UiColourNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "ui.colour"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"rIn", SignalType::CV, false}, {"gIn", SignalType::CV, false}, {"bIn", SignalType::CV, false},
            {"rgbaOut", SignalType::Data, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"r", "Red", 0.0f, 1.0f, 0.13f, 1.0f, ""},
            {"g", "Green", 0.0f, 1.0f, 0.83f, 1.0f, ""},
            {"b", "Blue", 0.0f, 1.0f, 0.93f, 1.0f, ""},
            {"a", "Alpha", 0.0f, 1.0f, 1.0f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double, size_t) override {}
    void reset() noexcept override {}
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx < 4) rgba_[idx].store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext&, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const uint32_t cr = static_cast<uint32_t>(std::clamp(rgba_[0].load(std::memory_order_relaxed) + inputs[0].audioOrCv[0], 0.0f, 1.0f) * 255.0f);
        const uint32_t cg = static_cast<uint32_t>(std::clamp(rgba_[1].load(std::memory_order_relaxed) + inputs[1].audioOrCv[0], 0.0f, 1.0f) * 255.0f);
        const uint32_t cb = static_cast<uint32_t>(std::clamp(rgba_[2].load(std::memory_order_relaxed) + inputs[2].audioOrCv[0], 0.0f, 1.0f) * 255.0f);
        const uint32_t ca = static_cast<uint32_t>(rgba_[3].load(std::memory_order_relaxed) * 255.0f);
        const uint32_t packed = (ca << 24) | (cr << 16) | (cg << 8) | cb;
        packedAtom_.store(packed, std::memory_order_relaxed);
        if (!outputs[0].dataEvents.empty()) {
            outputs[0].dataEvents[0] = DataAtom{DataAtom::Kind::Float, static_cast<double>(packed), 0};
            *outputs[0].dataCount = 1;
        } else {
            *outputs[0].dataCount = 0;
        }
    }
    bool readVisualTelemetry(NodeVisualTelemetry& out) const noexcept override
    {
        const uint32_t cr = static_cast<uint32_t>(rgba_[0].load(std::memory_order_relaxed) * 255.0f);
        const uint32_t cg = static_cast<uint32_t>(rgba_[1].load(std::memory_order_relaxed) * 255.0f);
        const uint32_t cb = static_cast<uint32_t>(rgba_[2].load(std::memory_order_relaxed) * 255.0f);
        const uint32_t ca = static_cast<uint32_t>(rgba_[3].load(std::memory_order_relaxed) * 255.0f);
        const uint32_t fallback = (ca << 24) | (cr << 16) | (cg << 8) | cb;
        const uint32_t live = packedAtom_.load(std::memory_order_relaxed);
        out.packedColor = (live != 0u) ? live : fallback;
        return true;
    }
private:
    std::array<std::atomic<float>, 4> rgba_{{0.13f, 0.83f, 0.93f, 1.0f}};
    std::atomic<uint32_t> packedAtom_{0u};
};

// 236. ui.appearance_changer / 237. ui.box_shadow / 238. ui.shape
class UiAppearanceModifierNode final : public NodeProcessor {
public:
    UiAppearanceModifierNode(const char* typeId, bool isShadow, bool isShape)
        : typeId_(typeId), isShadow_(isShadow), isShape_(isShape) {}
    const char* getTypeId() const noexcept override { return typeId_; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"colourIn", SignalType::Data, false},
            {"modCv", SignalType::CV, false},
            {"appearanceOut", SignalType::Data, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        if (isShadow_) {
            static constexpr ParameterDescriptor kShadow[] = {
                {"blur", "Blur Radius", 0.0f, 32.0f, 10.0f, 1.0f, "px"},
                {"opacity", "Opacity", 0.0f, 1.0f, 0.45f, 1.0f, ""},
            };
            return kShadow;
        }
        if (isShape_) {
            static constexpr ParameterDescriptor kShape[] = {
                {"shape", "Shape", 0.0f, 3.0f, 0.0f, 1.0f, ""}, // Rect, RoundRect, Circle, Ring
                {"corner", "Radius", 0.0f, 48.0f, 8.0f, 1.0f, "px"},
            };
            return kShape;
        }
        static constexpr ParameterDescriptor kChanger[] = {
            {"property", "Target Prop", 0.0f, 3.0f, 0.0f, 1.0f, ""}, // Fill, Border, Text, Glow
            {"mix", "Blend", 0.0f, 1.0f, 1.0f, 1.0f, ""},
        };
        return kChanger;
    }
    void prepare(double, size_t) override {}
    void reset() noexcept override {}
    void setParameter(uint32_t idx, float v) noexcept override { if (idx < 2) p_[idx].store(v, std::memory_order_relaxed); }
    void processSubBlock(const ProcessContext&, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t inN = (inputs[0].dataCount != nullptr) ? *inputs[0].dataCount : 0;
        const uint32_t col = (inN > 0) ? static_cast<uint32_t>(inputs[0].dataEvents[0].numericValue) : 0xff22d3eeu;
        lastColor_.store(col, std::memory_order_relaxed);
        if (!outputs[0].dataEvents.empty()) {
            outputs[0].dataEvents[0] = DataAtom{DataAtom::Kind::Float, static_cast<double>(col), 0};
            *outputs[0].dataCount = 1;
        } else {
            *outputs[0].dataCount = 0;
        }
    }
    bool readVisualTelemetry(NodeVisualTelemetry& out) const noexcept override
    {
        out.packedColor = lastColor_.load(std::memory_order_relaxed);
        out.primaryValue = p_[0].load(std::memory_order_relaxed);
        out.secondaryValue = p_[1].load(std::memory_order_relaxed);
        out.stage = isShadow_ ? 1 : (isShape_ ? 2 : 0);
        return true;
    }
private:
    const char* typeId_;
    bool isShadow_ = false, isShape_ = false;
    std::array<std::atomic<float>, 2> p_{{0.0f, 1.0f}};
    std::atomic<uint32_t> lastColor_{0xff22d3eeu};
};

inline void registerAppearanceModifier(NodeRegistry& r, const char* typeId, const char* displayName, bool isShadow, bool isShape)
{
    UiAppearanceModifierNode proto(typeId, isShadow, isShape);
    auto portsSpan = proto.getPorts();
    auto paramsSpan = proto.getParameters();
    NodeMetadata meta{
        .typeId = typeId,
        .displayName = displayName,
        .category = "UI Appearance",
        .ports = std::vector<PortDescriptor>(portsSpan.begin(), portsSpan.end()),
        .parameters = std::vector<ParameterDescriptor>(paramsSpan.begin(), paramsSpan.end()),
    };
    r.registerNode(std::move(meta), [typeId, isShadow, isShape]() -> std::unique_ptr<NodeProcessor> {
        return std::make_unique<UiAppearanceModifierNode>(typeId, isShadow, isShape);
    });
}

} // namespace

void register_ui_widget_knob(NodeRegistry& r)       { r.registerType<UiWidgetKnobNode>("Widget Knob", "UI Widgets"); }
void register_ui_widget_slider(NodeRegistry& r)     { r.registerType<UiWidgetSliderNode>("Widget Slider", "UI Widgets"); }
void register_ui_widget_toggle(NodeRegistry& r)     { r.registerType<UiWidgetToggleNode>("Widget Toggle", "UI Widgets"); }
void register_ui_widget_button(NodeRegistry& r)     { r.registerType<UiWidgetButtonNode>("Widget Button", "UI Widgets"); }
void register_ui_widget_text(NodeRegistry& r)       { r.registerType<UiWidgetTextNode>("Widget Text", "UI Widgets"); }
void register_ui_widget_mse(NodeRegistry& r)        { r.registerType<UiWidgetMseNode>("Multi-Stage Envelope (MSE)", "UI Widgets"); }
void register_ui_colour(NodeRegistry& r)            { r.registerType<UiColourNode>("Colour RGBA", "UI Appearance"); }
void register_ui_appearance_changer(NodeRegistry& r) { registerAppearanceModifier(r, "ui.appearance_changer", "Appearance Changer", false, false); }
void register_ui_box_shadow(NodeRegistry& r)         { registerAppearanceModifier(r, "ui.box_shadow", "Box With Shadow", true, false); }
void register_ui_shape(NodeRegistry& r)              { registerAppearanceModifier(r, "ui.shape", "Vector Shape", false, true); }

void registerUiWidgetNodes(NodeRegistry& registry)
{
    register_ui_widget_knob(registry);
    register_ui_widget_slider(registry);
    register_ui_widget_toggle(registry);
    register_ui_widget_button(registry);
    register_ui_widget_text(registry);
    register_ui_widget_mse(registry);
    register_ui_colour(registry);
    register_ui_appearance_changer(registry);
    register_ui_box_shadow(registry);
    register_ui_shape(registry);
}

} // namespace plugit::nodes
