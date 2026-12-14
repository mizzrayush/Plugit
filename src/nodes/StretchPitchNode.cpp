#include "plugit/nodes/SelectiveNodes.h"
#include "plugit/core/NodeProcessor.h"
#include "plugit/core/dsp/StretchPitchEngine.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <memory>
#include <vector>

namespace plugit::nodes {

using namespace plugit::core;
using namespace plugit::core::dsp;

// Formant-preserving pitch/time shifter + optional YIN Vocal Scale-Lock autotuner (`fx.stretch_pitch`)
class StretchPitchNode final : public NodeProcessor {
public:
    StretchPitchNode()
    {
        engine_ = std::make_unique<StretchPitchEngine>();
        engine_->prepare(48000.0, kSubBlockSize);
        const uint32_t lat = engine_->latencySamples();
        latencySamples_.store(lat, std::memory_order_relaxed);
        dryDelayCap_ = std::max<size_t>(16384u, static_cast<size_t>(lat) + 256u);
        dryDelayL_.assign(dryDelayCap_, 0.0f);
        dryDelayR_.assign(dryDelayCap_, 0.0f);
    }

    const char* getTypeId() const noexcept override { return "fx.stretch_pitch"; }

    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"In L",              SignalType::Audio, false},
            {"In R",              SignalType::Audio, false},
            {"Pitch CV",          SignalType::CV,    false},
            {"Formant CV",        SignalType::CV,    false},
            {"Out L",             SignalType::Audio, true},
            {"Out R",             SignalType::Audio, true},
            {"Detected Pitch CV", SignalType::CV,    true},
            {"Correction Cents",  SignalType::CV,    true},
        };
        return kPorts;
    }

    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"semitones",     "Semitones",      -24.0f, 24.0f,  0.0f,  1.0f, "st", "", 1.0f},
            {"cents",         "Fine Cents",     -100.0f,100.0f, 0.0f,  1.0f, "ct"},
            {"formantShift",  "Formant Shift",  -12.0f, 12.0f,  0.0f,  1.0f, "st"},
            {"formantLock",   "Formant Lock",   0.0f,   1.0f,   1.0f,  1.0f, "", "Off|On", 1.0f},
            {"tonalityLimit", "Tonality Limit", 0.05f,  0.5f,   0.33f, 1.0f, ""},
            {"mix",           "Mix",            0.0f,   1.0f,   1.0f,  1.0f, ""},
            {"autoTune",      "Auto-Tune",      0.0f,   1.0f,   0.0f,  1.0f, "", "Off|Scale Lock", 1.0f},
            {"scale",         "Scale",          0.0f,   6.0f,   1.0f,  1.0f, "", "Chromatic|Major|Minor|Pentatonic|Dorian|Mixolydian|HarmonicMinor", 1.0f},
            {"root",          "Root Note",      0.0f,   11.0f,  0.0f,  1.0f, "", "C|C#|D|Eb|E|F|F#|G|Ab|A|Bb|B", 1.0f},
            {"retuneSpeed",   "Retune Speed",   0.0f,   100.0f, 15.0f, 1.0f, "ms"},
            {"humanize",      "Humanize",       0.0f,   1.0f,   0.0f,  1.0f, ""},
        };
        return kParams;
    }

    void prepare(double sampleRate, size_t maxSubBlockSize) override
    {
        if (!engine_)
            engine_ = std::make_unique<StretchPitchEngine>();
        engine_->prepare(sampleRate, maxSubBlockSize);
        const uint32_t lat = engine_->latencySamples();
        latencySamples_.store(lat, std::memory_order_relaxed);
        const size_t needCap = std::max<size_t>(16384u, static_cast<size_t>(lat) + 256u);
        if (dryDelayL_.size() < needCap) {
            dryDelayL_.resize(needCap, 0.0f);
            dryDelayR_.resize(needCap, 0.0f);
            dryDelayCap_ = needCap;
        }
        std::fill(dryDelayL_.begin(), dryDelayL_.end(), 0.0f);
        std::fill(dryDelayR_.begin(), dryDelayR_.end(), 0.0f);
        dryDelayWrite_ = 0;
    }

    void reset() noexcept override
    {
        if (engine_)
            engine_->reset();
        std::fill(dryDelayL_.begin(), dryDelayL_.end(), 0.0f);
        std::fill(dryDelayR_.begin(), dryDelayR_.end(), 0.0f);
        dryDelayWrite_ = 0;
        detHzAtom_.store(0.0f, std::memory_order_relaxed);
        detMidiAtom_.store(60.0f, std::memory_order_relaxed);
        tgtMidiAtom_.store(60.0f, std::memory_order_relaxed);
        corrCentsAtom_.store(0.0f, std::memory_order_relaxed);
        confAtom_.store(0.0f, std::memory_order_relaxed);
    }

    void setParameter(uint32_t idx, float value) noexcept override
    {
        switch (idx) {
        case 0: semitones_.store(std::clamp(value, -24.0f, 24.0f), std::memory_order_relaxed); break;
        case 1: cents_.store(std::clamp(value, -100.0f, 100.0f), std::memory_order_relaxed); break;
        case 2: formantShift_.store(std::clamp(value, -12.0f, 12.0f), std::memory_order_relaxed); break;
        case 3: formantLock_.store(value >= 0.5f, std::memory_order_relaxed); break;
        case 4: tonalityLimit_.store(std::clamp(value, 0.05f, 0.5f), std::memory_order_relaxed); break;
        case 5: mix_.store(std::clamp(value, 0.0f, 1.0f), std::memory_order_relaxed); break;
        case 6: autoTune_.store(value >= 0.5f, std::memory_order_relaxed); break;
        case 7: scale_.store(static_cast<int>(std::clamp(std::round(value), 0.0f, 6.0f)), std::memory_order_relaxed); break;
        case 8: root_.store(static_cast<int>(std::clamp(std::round(value), 0.0f, 11.0f)), std::memory_order_relaxed); break;
        case 9: retuneSpeed_.store(std::clamp(value, 0.0f, 100.0f), std::memory_order_relaxed); break;
        case 10: humanize_.store(std::clamp(value, 0.0f, 1.0f), std::memory_order_relaxed); break;
        default: break;
        }
    }

    uint32_t getLatencySamples() const noexcept override
    {
        return latencySamples_.load(std::memory_order_relaxed);
    }

    void processSubBlock(const ProcessContext& ctx,
                         std::span<const PortView> inputs,
                         std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        const float* inL = inputs[0].audioOrCv.data();
        const float* inR = inputs[1].audioOrCv.data();
        const float pitchCv = (inputs.size() > 2 && !inputs[2].audioOrCv.empty()) ? inputs[2].audioOrCv[0] : 0.0f;
        const float formantCv = (inputs.size() > 3 && !inputs[3].audioOrCv.empty()) ? inputs[3].audioOrCv[0] : 0.0f;

        StretchParams p;
        p.semitones = std::clamp(semitones_.load(std::memory_order_relaxed) + pitchCv * 12.0f, -24.0f, 24.0f);
        p.cents = cents_.load(std::memory_order_relaxed);
        p.formantShift = std::clamp(formantShift_.load(std::memory_order_relaxed) + formantCv * 12.0f, -12.0f, 12.0f);
        p.formantLock = formantLock_.load(std::memory_order_relaxed);
        p.tonalityLimit = tonalityLimit_.load(std::memory_order_relaxed);
        p.autoTune = autoTune_.load(std::memory_order_relaxed);
        p.scale = scale_.load(std::memory_order_relaxed);
        p.root = root_.load(std::memory_order_relaxed);
        p.retuneSpeedMs = retuneSpeed_.load(std::memory_order_relaxed);
        p.humanize = humanize_.load(std::memory_order_relaxed);

        engine_->processBlock(n, p, inL, inR, wetL_.data(), wetR_.data());
        const auto& st = engine_->lastStatus();

        const float mix = mix_.load(std::memory_order_relaxed);
        float* outL = outputs[0].audioOrCv.data();
        float* outR = outputs[1].audioOrCv.data();
        const float detCv = (st.detectedHz >= 20.0f) ? ((st.detectedMidi - 60.0f) / 12.0f) : 0.0f;
        const size_t dCap = dryDelayL_.size();
        const size_t dOff = (dCap > 0) ? std::min<size_t>(latencySamples_.load(std::memory_order_relaxed), dCap - 1u) : 0u;

        for (size_t i = 0; i < n; ++i) {
            const float rawL = sanitizeSample(inL[i]);
            const float rawR = sanitizeSample(inR[i]);
            float dl = rawL;
            float dr = rawR;
            if (dCap > 0) {
                dryDelayL_[dryDelayWrite_] = rawL;
                dryDelayR_[dryDelayWrite_] = rawR;
                const size_t rIdx = (dryDelayWrite_ + dCap - dOff) % dCap;
                if (dOff > 0) {
                    dl = dryDelayL_[rIdx];
                    dr = dryDelayR_[rIdx];
                }
                dryDelayWrite_ = (dryDelayWrite_ + 1u) % dCap;
            }
            outL[i] = sanitizeSample(dl * (1.0f - mix) + wetL_[i] * mix);
            outR[i] = sanitizeSample(dr * (1.0f - mix) + wetR_[i] * mix);
            if (outputs.size() > 2 && outputs[2].audioOrCv.size() >= n)
                outputs[2].audioOrCv[i] = detCv;
            if (outputs.size() > 3 && outputs[3].audioOrCv.size() >= n)
                outputs[3].audioOrCv[i] = st.correctionCents;
        }

        detHzAtom_.store(st.detectedHz, std::memory_order_relaxed);
        detMidiAtom_.store(st.detectedMidi, std::memory_order_relaxed);
        tgtMidiAtom_.store(st.targetMidi, std::memory_order_relaxed);
        corrCentsAtom_.store(st.correctionCents, std::memory_order_relaxed);
        confAtom_.store(st.confidence, std::memory_order_relaxed);
    }

    bool readVisualTelemetry(NodeVisualTelemetry& out) const noexcept override
    {
        out.primaryValue = detMidiAtom_.load(std::memory_order_relaxed);
        out.secondaryValue = corrCentsAtom_.load(std::memory_order_relaxed);
        out.packedColor = static_cast<uint32_t>(std::clamp<int>(
            static_cast<int>(std::lround(tgtMidiAtom_.load(std::memory_order_relaxed) * 100.0f)), 0, 12800));
        out.phase = confAtom_.load(std::memory_order_relaxed);
        out.stage = autoTune_.load(std::memory_order_relaxed) ? 1 : 0;
        return true;
    }

private:
    std::unique_ptr<StretchPitchEngine> engine_;
    std::atomic<uint32_t> latencySamples_{0};

    std::atomic<float> semitones_{0.0f};
    std::atomic<float> cents_{0.0f};
    std::atomic<float> formantShift_{0.0f};
    std::atomic<bool> formantLock_{true};
    std::atomic<float> tonalityLimit_{0.33f};
    std::atomic<float> mix_{1.0f};
    std::atomic<bool> autoTune_{false};
    std::atomic<int> scale_{1};
    std::atomic<int> root_{0};
    std::atomic<float> retuneSpeed_{15.0f};
    std::atomic<float> humanize_{0.0f};

    std::atomic<float> detHzAtom_{0.0f};
    std::atomic<float> detMidiAtom_{60.0f};
    std::atomic<float> tgtMidiAtom_{60.0f};
    std::atomic<float> corrCentsAtom_{0.0f};
    std::atomic<float> confAtom_{0.0f};

    std::vector<float> dryDelayL_;
    std::vector<float> dryDelayR_;
    size_t dryDelayCap_ = 0;
    size_t dryDelayWrite_ = 0;

    std::array<float, kSubBlockSize> wetL_{};
    std::array<float, kSubBlockSize> wetR_{};
};

void register_fx_stretch_pitch(NodeRegistry& registry)
{
    registry.registerType<StretchPitchNode>("Stretch & Pitch", "Effects");
}

} // namespace plugit::nodes
