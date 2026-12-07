#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/SelectiveNodes.h"
#include "plugit/core/dsp/DspMath.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>

namespace plugit::nodes {

using namespace plugit::core;
using namespace plugit::core::dsp;

namespace {

// 9. mod.step_lfo16 — 16-Step Sync/Free Rhythmic Modulation Sequencer
class StepLfo16Node final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "mod.step_lfo16"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {{"clockCv", SignalType::CV, false}, {"out", SignalType::CV, true}};
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"rateHz", "Rate Hz", 0.25f, 32.0f, 4.0f, 1.0f, "Hz"},
            {"glide", "Step Glide", 0.0f, 0.98f, 0.25f, 1.0f, ""},
            {"steps", "Active Steps", 2.0f, 16.0f, 16.0f, 1.0f, "", "", 1.0f},
        };
        return kParams;
    }
    void prepare(double sr, size_t) override { sr_ = std::max(8000.0, sr); reset(); }
    void reset() noexcept override { ph_ = 0.0f; smoothed_ = 0.0f; prevClk_ = 0.0f; clkStep_ = 0; seenClk_ = false; }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) rate_.store(std::clamp(v, 0.25f, 32.0f), std::memory_order_relaxed);
        else if (idx == 1) glide_.store(std::clamp(v, 0.0f, 0.98f), std::memory_order_relaxed);
        else if (idx == 2) steps_.store(static_cast<size_t>(std::clamp(std::round(v), 2.0f, 16.0f)), std::memory_order_relaxed);
    }
    bool setProgramSource(std::string_view src, std::string* = nullptr) override
    {
        src_ = std::string(src);
        customPat_ = !src_.empty();
        size_t pos = 0, idx = 0;
        while (pos < src.size() && idx < 16) {
            while (pos < src.size() && (src[pos] == ' ' || src[pos] == ',' || src[pos] == '\n')) ++pos;
            if (pos >= src.size()) break;
            size_t end = pos;
            while (end < src.size() && src[end] != ' ' && src[end] != ',' && src[end] != '\n') ++end;
            const float val = std::strtof(std::string(src.substr(pos, end - pos)).c_str(), nullptr);
            if (std::isfinite(val)) pat_[idx++].store(std::clamp(val, -1.0f, 1.0f), std::memory_order_relaxed);
            pos = end;
        }
        return true;
    }
    std::string_view getProgramSource() const noexcept override { return src_; }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        static constexpr std::array<float, 16> kPat = {1.0f, 0.2f, 0.75f, 0.0f, 0.85f, 0.4f, 0.95f, 0.15f,
                                                       0.6f, 0.9f, 0.3f, 0.5f, 0.8f, 0.1f, 0.65f, 0.35f};
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        const float rate = rate_.load(std::memory_order_relaxed);
        const float glide = glide_.load(std::memory_order_relaxed);
        const size_t steps = std::max<size_t>(2, steps_.load(std::memory_order_relaxed));
        const float inc = rate / static_cast<float>(sr_);
        const float gC = std::pow(glide, 0.1f) * 0.98f;
        for (size_t i = 0; i < n; ++i) {
            const float clk = inputs[0].audioOrCv[i];
            if (clk > 0.5f && prevClk_ <= 0.5f) {
                seenClk_ = true;
                clkStep_ = (clkStep_ + 1) % steps;
            }
            prevClk_ = clk;
            size_t st = clkStep_;
            if (!seenClk_) {
                ph_ += inc;
                if (ph_ >= static_cast<float>(steps)) ph_ -= static_cast<float>(steps);
                st = static_cast<size_t>(ph_) % steps;
            }
            const float target = customPat_ ? pat_[st].load(std::memory_order_relaxed) : kPat[st];
            smoothed_ = target * (1.0f - gC) + smoothed_ * gC;
            outputs[0].audioOrCv[i] = smoothed_;
        }
    }

private:
    double sr_ = 48000.0;
    std::atomic<float> rate_{4.0f}, glide_{0.25f};
    float ph_ = 0.0f, smoothed_ = 0.0f, prevClk_ = 0.0f;
    std::atomic<size_t> steps_{16};
    size_t clkStep_ = 0;
    bool seenClk_ = false, customPat_ = false;
    std::array<std::atomic<float>, 16> pat_{};
    std::string src_;
};

// 10. mod.random_walk — Brownian Drunk-Walk Smooth Random CV
class RandomWalkNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "mod.brownian_walk"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {{"out", SignalType::CV, true}};
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"stepRate", "Walk Speed", 0.1f, 30.0f, 3.0f, 1.0f, "Hz"},
            {"stepSize", "Step Size", 0.01f, 0.5f, 0.12f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double sr, size_t) override { sr_ = std::max(8000.0, sr); reset(); }
    void reset() noexcept override { val_ = 0.0f; acc_ = 0.0f; }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) rate_.store(std::clamp(v, 0.1f, 30.0f), std::memory_order_relaxed);
        else if (idx == 1) size_.store(std::clamp(v, 0.01f, 0.5f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView>, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        const float srF = static_cast<float>(sr_);
        const float rate = rate_.load(std::memory_order_relaxed);
        const float sz = size_.load(std::memory_order_relaxed);
        for (size_t i = 0; i < n; ++i) {
            acc_ += rate / srF;
            if (acc_ >= 1.0f) {
                acc_ -= 1.0f;
                rng_ = rng_ * 1664525u + 1013904223u;
                const float r = (static_cast<float>(rng_ >> 9) / 8388608.0f) - 1.0f;
                val_ = std::clamp(val_ + r * sz, -1.0f, 1.0f);
            }
            outputs[0].audioOrCv[i] = val_;
        }
    }

private:
    double sr_ = 48000.0;
    std::atomic<float> rate_{3.0f}, size_{0.12f};
    float val_ = 0.0f, acc_ = 0.0f;
    uint32_t rng_ = 112233u;
};

// 11. mod.quantizer_edo — EDO 5..72 Equal Division of Octave Microtonal Quantizer
class QuantizerEdoNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "mod.quantizer_edo"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"pitchIn", SignalType::CV, false}, {"pitchOut", SignalType::CV, true}, {"stepData", SignalType::Data, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"edo", "EDO Divisions (5-72)", 5.0f, 72.0f, 19.0f, 1.0f, "EDO", "", 1.0f},
            {"rootSemi", "Root Semitone", -12.0f, 12.0f, 0.0f, 1.0f, "st", "", 1.0f},
            {"scaleFilter", "Mask Mode", 0.0f, 2.0f, 0.0f, 1.0f, "", "Chromatic|Pentatonic|Diatonic", 1.0f},
        };
        return kParams;
    }
    void prepare(double, size_t) override { prevStep_ = -9999; }
    void reset() noexcept override { prevStep_ = -9999; }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) edo_.store(static_cast<int>(std::clamp(std::round(v), 5.0f, 72.0f)), std::memory_order_relaxed);
        else if (idx == 1) rootSemi_.store(std::clamp(std::round(v), -12.0f, 12.0f), std::memory_order_relaxed);
        else if (idx == 2) maskMode_.store(static_cast<int>(std::clamp(std::round(v), 0.0f, 2.0f)), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        const int edo = edo_.load(std::memory_order_relaxed);
        const float rootOct = rootSemi_.load(std::memory_order_relaxed) / 12.0f;
        const int mask = maskMode_.load(std::memory_order_relaxed);
        int lastStep = prevStep_;
        size_t dc = 0;
        static constexpr float kDiatonicNorm[7] = {0.0f, 2.0f/12.0f, 4.0f/12.0f, 5.0f/12.0f, 7.0f/12.0f, 9.0f/12.0f, 11.0f/12.0f};
        for (size_t i = 0; i < n; ++i) {
            const float inOct = inputs[0].audioOrCv[i] - rootOct;
            int step = static_cast<int>(std::round(inOct * static_cast<float>(edo)));
            if (mask == 1 && (std::abs(step) % std::max(1, edo / 5) != 0) && edo >= 10) {
                step -= (std::abs(step) % std::max(1, edo / 5));
            } else if (mask == 2) {
                const int baseOct = static_cast<int>(std::floor(static_cast<float>(step) / static_cast<float>(edo)));
                const float frac = inOct - static_cast<float>(baseOct);
                float bestDist = 10.0f;
                int bestDeg = 0;
                for (int d = 0; d < 7; ++d) {
                    const float dist = std::abs(frac - kDiatonicNorm[d]);
                    if (dist < bestDist) { bestDist = dist; bestDeg = d; }
                }
                step = baseOct * edo + static_cast<int>(std::round(kDiatonicNorm[bestDeg] * static_cast<float>(edo)));
            }
            const float outOct = static_cast<float>(step) / static_cast<float>(edo) + rootOct;
            outputs[0].audioOrCv[i] = sanitizeAudio(outOct);
            if (step != lastStep) {
                lastStep = step;
                if (dc < outputs[1].dataEvents.size())
                    outputs[1].dataEvents[dc++] = DataAtom{DataAtom::Kind::Int, static_cast<double>(step), static_cast<uint32_t>(i)};
            }
        }
        prevStep_ = lastStep;
        lastEdo_.store(edo, std::memory_order_relaxed);
        *outputs[1].dataCount = dc;
    }
    bool readVisualTelemetry(NodeVisualTelemetry& out) const noexcept override
    {
        out.stage = lastEdo_.load(std::memory_order_relaxed);
        return true;
    }

private:
    std::atomic<int> edo_{19}, maskMode_{0}, lastEdo_{19};
    std::atomic<float> rootSemi_{0.0f};
    int prevStep_ = -9999;
};

// 12-13. Just Intonation (5/7-limit) & Scala Cents Mapper
class MicrotonalRatioNode final : public NodeProcessor {
public:
    MicrotonalRatioNode(const char* id, bool scalaMode) : typeId_(id), scalaMode_(scalaMode) {}
    const char* getTypeId() const noexcept override { return typeId_; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {{"pitchIn", SignalType::CV, false}, {"pitchOut", SignalType::CV, true}};
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"preset", "Tuning Table", 0.0f, 3.0f, 0.0f, 1.0f, "", "5-Limit JI|7-Limit JI|Bohlen-Pierce|Wendy Carlos", 1.0f},
            {"centsBend", "Master Detune", -50.0f, 50.0f, 0.0f, 1.0f, "ct"},
        };
        return kParams;
    }
    void prepare(double, size_t) override {}
    void reset() noexcept override {}
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) preset_.store(static_cast<int>(std::clamp(std::round(v), 0.0f, 3.0f)), std::memory_order_relaxed);
        else if (idx == 1) detuneOct_.store(std::clamp(v, -50.0f, 50.0f) / 1200.0f, std::memory_order_relaxed);
    }
    bool setProgramSource(std::string_view src, std::string* = nullptr) override
    {
        sclSource_ = std::string(src);
        std::array<double, 64> parsed{};
        size_t cnt = 0;
        size_t pos = 0;
        int nonCommentLines = 0;
        while (pos < src.size() && cnt < 64) {
            size_t eol = src.find('\n', pos);
            if (eol == std::string_view::npos) eol = src.size();
            auto line = src.substr(pos, eol - pos);
            pos = (eol < src.size()) ? (eol + 1) : eol;
            while (!line.empty() && (line.front() == ' ' || line.front() == '\t' || line.front() == '\r')) line.remove_prefix(1);
            while (!line.empty() && (line.back() == ' ' || line.back() == '\t' || line.back() == '\r')) line.remove_suffix(1);
            if (line.empty() || line.front() == '!') continue;
            ++nonCommentLines;
            if (nonCommentLines <= 2) continue; // Scala description + count lines
            const size_t slash = line.find('/');
            if (slash != std::string_view::npos) {
                const double num = std::strtod(std::string(line.substr(0, slash)).c_str(), nullptr);
                const double den = std::strtod(std::string(line.substr(slash + 1)).c_str(), nullptr);
                if (num > 0.0 && den > 0.0)
                    parsed[cnt++] = std::log2(num / den);
            } else {
                const double cents = std::strtod(std::string(line).c_str(), nullptr);
                if (std::isfinite(cents) && cents > 0.0)
                    parsed[cnt++] = cents / 1200.0;
            }
        }
        if (cnt > 0) {
            for (size_t i = 0; i < cnt; ++i)
                customOctSteps_[i].store(parsed[i], std::memory_order_relaxed);
            customLen_.store(cnt, std::memory_order_relaxed);
        } else {
            customLen_.store(0, std::memory_order_relaxed);
        }
        return true;
    }
    std::string_view getProgramSource() const noexcept override { return sclSource_; }

    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        static constexpr float k5Limit[12] = {1.0f, 16.0f/15.0f, 9.0f/8.0f, 6.0f/5.0f, 5.0f/4.0f, 4.0f/3.0f,
                                              45.0f/32.0f, 3.0f/2.0f, 8.0f/5.0f, 5.0f/3.0f, 9.0f/5.0f, 15.0f/8.0f};
        static constexpr float k7Limit[12] = {1.0f, 15.0f/14.0f, 8.0f/7.0f, 7.0f/6.0f, 5.0f/4.0f, 4.0f/3.0f,
                                              7.0f/5.0f, 3.0f/2.0f, 14.0f/9.0f, 5.0f/3.0f, 7.0f/4.0f, 15.0f/8.0f};
        static constexpr float kBohlenPierce[13] = {1.0f, 27.0f/25.0f, 25.0f/21.0f, 9.0f/7.0f, 7.0f/5.0f, 75.0f/49.0f,
                                                    5.0f/3.0f, 9.0f/5.0f, 49.0f/25.0f, 15.0f/7.0f, 7.0f/3.0f, 63.0f/25.0f, 27.0f/10.0f};
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        const int preset = preset_.load(std::memory_order_relaxed);
        const float detuneOct = detuneOct_.load(std::memory_order_relaxed);
        const size_t sclLen = customLen_.load(std::memory_order_relaxed);
        for (size_t i = 0; i < n; ++i) {
            const float oct = inputs[0].audioOrCv[i];
            const int semi = static_cast<int>(std::round(oct * 12.0f));
            float outOct = 0.0f;
            if (scalaMode_ && sclLen > 0) {
                const int deg = ((semi % static_cast<int>(sclLen)) + static_cast<int>(sclLen)) % static_cast<int>(sclLen);
                const int octNum = static_cast<int>(std::floor(static_cast<float>(semi) / static_cast<float>(sclLen)));
                const double periodOct = customOctSteps_[sclLen - 1].load(std::memory_order_relaxed);
                const double degOct = (deg == 0) ? 0.0 : customOctSteps_[static_cast<size_t>(deg - 1)].load(std::memory_order_relaxed);
                outOct = static_cast<float>(static_cast<double>(octNum) * periodOct + degOct) + detuneOct;
            } else if (preset == 2) { // Bohlen-Pierce 13-step tritave (3/1)
                const int deg = ((semi % 13) + 13) % 13;
                const int trit = static_cast<int>(std::floor(static_cast<float>(semi) / 13.0f));
                outOct = static_cast<float>(trit) * std::log2(3.0f) + std::log2(kBohlenPierce[deg]) + detuneOct;
            } else if (preset == 3) { // Wendy Carlos Alpha scale (78.0 cents per step)
                outOct = static_cast<float>(semi) * (78.0f / 1200.0f) + detuneOct;
            } else {
                const int deg = ((semi % 12) + 12) % 12;
                const int baseOct = static_cast<int>(std::floor(static_cast<float>(semi) / 12.0f));
                const float ratio = (preset == 1) ? k7Limit[deg] : k5Limit[deg];
                outOct = static_cast<float>(baseOct) + std::log2(ratio) + detuneOct;
            }
            outputs[0].audioOrCv[i] = sanitizeAudio(outOct);
        }
    }

private:
    const char* typeId_;
    bool scalaMode_ = false;
    std::atomic<int> preset_{0};
    std::atomic<float> detuneOct_{0.0f};
    std::array<std::atomic<double>, 64> customOctSteps_{};
    std::atomic<size_t> customLen_{0};
    std::string sclSource_;
};

// 14-15. Pitch Glide & Vibrato Expression
class PitchGlideOrVibratoNode final : public NodeProcessor {
public:
    PitchGlideOrVibratoNode(const char* id, bool vibrato) : typeId_(id), vib_(vibrato) {}
    const char* getTypeId() const noexcept override { return typeId_; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {{"pitchIn", SignalType::CV, false}, {"modOrGate", SignalType::CV, false}, {"pitchOut", SignalType::CV, true}};
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"timeOrRate", "Glide Ms / Vib Hz", 0.5f, 500.0f, 45.0f, 1.0f, ""},
            {"depthSt", "Depth (Semis)", 0.0f, 2.0f, 0.25f, 1.0f, "st"},
        };
        return kParams;
    }
    void prepare(double sr, size_t) override { sr_ = std::max(8000.0, sr); reset(); }
    void reset() noexcept override { cur_ = 0.0f; ph_ = 0.0f; }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) pA_.store(std::clamp(v, 0.5f, 500.0f), std::memory_order_relaxed);
        else if (idx == 1) depth_.store(std::clamp(v, 0.0f, 2.0f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        const float srF = static_cast<float>(sr_);
        const float pA = pA_.load(std::memory_order_relaxed);
        const float depth = depth_.load(std::memory_order_relaxed);
        const float c = std::exp(-1.0f / std::max(1.0f, srF * pA * 0.001f));
        for (size_t i = 0; i < n; ++i) {
            const float p = inputs[0].audioOrCv[i];
            if (!vib_) {
                cur_ = p + c * (cur_ - p);
                outputs[0].audioOrCv[i] = sanitizeAudio(cur_);
            } else {
                const float hz = std::clamp(pA, 0.5f, 25.0f);
                ph_ += kTwoPi * hz / srF;
                if (ph_ > kTwoPi) ph_ -= kTwoPi;
                const float expr = std::clamp(0.3f + inputs[1].audioOrCv[i] + ctx.voiceModWheel, 0.0f, 2.0f);
                outputs[0].audioOrCv[i] = sanitizeAudio(p + std::sin(ph_) * (depth / 12.0f) * expr);
            }
        }
    }

private:
    const char* typeId_;
    bool vib_ = false;
    double sr_ = 48000.0;
    std::atomic<float> pA_{45.0f}, depth_{0.25f};
    float cur_ = 0.0f, ph_ = 0.0f;
};

// 16. ui.scala_keyboard — Interactive Microtonal EDO/Scala Keyboard Generator Node
class UiScalaKeyboardNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "ui.scala_keyboard"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"midiOut", SignalType::Midi, true}, {"pitchCv", SignalType::CV, true}, {"gateCv", SignalType::CV, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"edo", "EDO Divisions", 5.0f, 72.0f, 19.0f, 1.0f, "EDO", "", 1.0f},
            {"activeStep", "Key Step", 0.0f, 71.0f, 0.0f, 1.0f, "", "", 1.0f},
            {"gate", "Key Gate", 0.0f, 1.0f, 0.0f, 1.0f, "", "Up|Down", 1.0f},
            {"baseOct", "Base Octave", 1.0f, 7.0f, 4.0f, 1.0f, "", "", 1.0f},
        };
        return kParams;
    }
    void prepare(double, size_t) override { reset(); }
    void reset() noexcept override { prevGate_ = false; }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) edo_.store(static_cast<int>(std::clamp(std::round(v), 5.0f, 72.0f)), std::memory_order_relaxed);
        else if (idx == 1) step_.store(static_cast<int>(std::clamp(std::round(v), 0.0f, 71.0f)), std::memory_order_relaxed);
        else if (idx == 2) gate_.store(v >= 0.5f, std::memory_order_relaxed);
        else if (idx == 3) oct_.store(static_cast<int>(std::clamp(std::round(v), 1.0f, 7.0f)), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView>, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        const int edo = edo_.load(std::memory_order_relaxed);
        const int st = step_.load(std::memory_order_relaxed);
        const bool g = gate_.load(std::memory_order_relaxed);
        const int oct = oct_.load(std::memory_order_relaxed);
        const float pitchCv = static_cast<float>(oct - 4) + static_cast<float>(st) / static_cast<float>(std::max(1, edo));

        size_t mc = 0;
        const uint8_t midiNote = static_cast<uint8_t>(std::clamp(oct * 12 + (st * 12) / std::max(1, edo), 0, 127));
        if (g && !prevGate_)
            outputs[0].midiEvents[mc++] = MidiEvent{0x90, midiNote, 110, 0};
        else if (!g && prevGate_)
            outputs[0].midiEvents[mc++] = MidiEvent{0x80, midiNote, 0, 0};
        prevGate_ = g;
        *outputs[0].midiCount = mc;

        std::fill_n(outputs[1].audioOrCv.data(), n, pitchCv);
        std::fill_n(outputs[2].audioOrCv.data(), n, g ? 1.0f : 0.0f);
    }
    bool readVisualTelemetry(NodeVisualTelemetry& out) const noexcept override
    {
        out.stage = edo_.load(std::memory_order_relaxed);
        out.primaryValue = gate_.load(std::memory_order_relaxed) ? 1.0f : 0.0f;
        out.secondaryValue = static_cast<float>(step_.load(std::memory_order_relaxed));
        return true;
    }

private:
    std::atomic<int> edo_{19}, step_{0}, oct_{4};
    std::atomic<bool> gate_{false};
    bool prevGate_ = false;
};

} // namespace

template <typename NodeT, typename... Args>
void regMicro6B(NodeRegistry& reg, const char* id, const char* name, const char* cat, Args... args)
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

void register_mod_step_lfo16(NodeRegistry& reg)      { reg.registerType<StepLfo16Node>("16-Step Rhythmic LFO", "Modulation"); }
void register_mod_brownian_walk(NodeRegistry& reg)   { reg.registerType<RandomWalkNode>("Brownian Random Walk", "Modulation"); }
void register_mod_quantizer_edo(NodeRegistry& reg)   { reg.registerType<QuantizerEdoNode>("EDO 5-72 Quantizer", "Microtonal"); }
void register_mod_just_intonation(NodeRegistry& reg) { regMicro6B<MicrotonalRatioNode>(reg, "mod.just_intonation", "Just Intonation (5/7-Lim)", "Microtonal", false); }
void register_mod_scala_mapper(NodeRegistry& reg)    { regMicro6B<MicrotonalRatioNode>(reg, "mod.scala_mapper", "Scala Tuning Mapper", "Microtonal", true); }
void register_mod_pitch_glide(NodeRegistry& reg)     { regMicro6B<PitchGlideOrVibratoNode>(reg, "mod.pitch_glide", "Portamento Glide", "Microtonal", false); }
void register_mod_vibrato_expr(NodeRegistry& reg)    { regMicro6B<PitchGlideOrVibratoNode>(reg, "mod.vibrato_expr", "Vibrato Expression", "Microtonal", true); }
void register_ui_scala_keyboard(NodeRegistry& reg)   { reg.registerType<UiScalaKeyboardNode>("Scala/EDO Keyboard", "UI Widgets"); }

void registerModAndMicrotonalNodes6BPart2(NodeRegistry& reg)
{
    register_mod_step_lfo16(reg);
    register_mod_brownian_walk(reg);
    register_mod_quantizer_edo(reg);
    register_mod_just_intonation(reg);
    register_mod_scala_mapper(reg);
    register_mod_pitch_glide(reg);
    register_mod_vibrato_expr(reg);
    register_ui_scala_keyboard(reg);
}

} // namespace plugit::nodes
