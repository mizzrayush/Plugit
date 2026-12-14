#pragma once
#include "plugit/core/CoreVersion.h"
#include "plugit/core/dsp/DspMath.h"
#include "plugit/core/dsp/PhysicalModelingKernels.h"
#include "signalsmith-stretch/signalsmith-stretch.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace plugit::core::dsp {

enum class StretchScaleKind : int {
    Chromatic     = 0,
    Major         = 1,
    Minor         = 2,
    Pentatonic    = 3,
    Dorian        = 4,
    Mixolydian    = 5,
    HarmonicMinor = 6,
};

struct StretchParams {
    float semitones = 0.0f;
    float cents = 0.0f;
    float formantShift = 0.0f;
    bool formantLock = true;
    float tonalityLimit = 0.33f;
    bool autoTune = false;
    int scale = 0;
    int root = 0;
    float retuneSpeedMs = 15.0f;
    float humanize = 0.0f;
};

struct StretchStatus {
    float detectedHz = 0.0f;
    float detectedMidi = 60.0f;
    float targetMidi = 60.0f;
    float correctionCents = 0.0f;
    float confidence = 0.0f;
};

// Pure C++20 zero-allocation formant-preserving pitch/stretch & YIN scale-lock engine
// backed by MIT-licensed Signalsmith Stretch.
class StretchPitchEngine {
public:
    void prepare(double sampleRate, size_t maxSubBlock)
    {
        (void)maxSubBlock;
        sampleRate_ = std::max(8000.0, sampleRate);
        // Use a compact STFT preset cleanly handling 44.1k..192k Hz without audio-thread reallocs
        const int blockSamples = std::max(256, static_cast<int>(std::lround(sampleRate_ * 0.06)));
        const int intervalSamples = std::max(64, static_cast<int>(std::lround(sampleRate_ * 0.015)));
        stretch_.configure(2, blockSamples, intervalSamples, false);
        yin_.prepare(sampleRate_);
        reset();
    }

    void reset() noexcept
    {
        stretch_.reset();
        yin_.reset();
        smoothedAutoSemitones_ = 0.0f;
        status_ = StretchStatus{};
        inL_.fill(0.0f);
        inR_.fill(0.0f);
        outL_.fill(0.0f);
        outR_.fill(0.0f);
    }

    [[nodiscard]] uint32_t latencySamples() const noexcept
    {
        return static_cast<uint32_t>(std::max(0, stretch_.inputLatency() + stretch_.outputLatency()));
    }

    [[nodiscard]] static constexpr uint16_t scaleMask(int scaleIdx) noexcept
    {
        switch (scaleIdx) {
        case 1: return 0x0AB5u; // Major: 0,2,4,5,7,9,11
        case 2: return 0x05ADu; // Natural Minor: 0,2,3,5,7,8,10
        case 3: return 0x0295u; // Pentatonic Major: 0,2,4,7,9
        case 4: return 0x06ADu; // Dorian: 0,2,3,5,7,9,10
        case 5: return 0x06B5u; // Mixolydian: 0,2,4,5,7,9,10
        case 6: return 0x09ADu; // Harmonic Minor: 0,2,3,5,7,8,11
        default: return 0x0FFFu; // Chromatic
        }
    }

    [[nodiscard]] static float nearestScaleMidi(float midiFloat, int scaleIdx, int rootPc) noexcept
    {
        const uint16_t mask = scaleMask(scaleIdx);
        const int root = ((rootPc % 12) + 12) % 12;
        const int center = static_cast<int>(std::round(midiFloat));
        int bestMidi = center;
        float bestDist = 1.0e6f;
        for (int m = center - 6; m <= center + 6; ++m) {
            const int pc = (((m - root) % 12) + 12) % 12;
            if ((mask & static_cast<uint16_t>(1u << pc)) != 0u) {
                const float d = std::abs(static_cast<float>(m) - midiFloat);
                if (d < bestDist) {
                    bestDist = d;
                    bestMidi = m;
                }
            }
        }
        return static_cast<float>(bestMidi);
    }

    void processBlock(
        size_t n,
        const StretchParams& params,
        const float* inL,
        const float* inR,
        float* outL,
        float* outR) noexcept
    {
        const size_t count = std::min(n, kSubBlockSize);
        float blockEnergy = 0.0f;
        for (size_t i = 0; i < count; ++i) {
            const float l = sanitizeSample(inL[i]);
            const float r = sanitizeSample(inR[i]);
            inL_[i] = l;
            inR_[i] = r;
            const float mono = 0.5f * (l + r);
            blockEnergy += mono * mono;
            yin_.pushSample(mono);
        }

        const float detHz = (blockEnergy > 1.0e-7f) ? yin_.frequencyHz() : 0.0f;
        const float conf = (blockEnergy > 1.0e-7f) ? yin_.confidence() : 0.0f;
        float autoDeltaSemis = 0.0f;
        float detMidi = 60.0f;
        float tgtMidi = 60.0f;

        if (detHz >= 40.0f) {
            detMidi = 69.0f + 12.0f * std::log2(detHz / 440.0f);
            tgtMidi = nearestScaleMidi(detMidi, params.scale, params.root);
            if (params.autoTune && conf >= 0.45f) {
                const float errSemis = tgtMidi - detMidi;
                const float corrected = errSemis * (1.0f - std::clamp(params.humanize, 0.0f, 1.0f) * 0.6f);
                const float blockSec = static_cast<float>(count) / static_cast<float>(sampleRate_);
                const float tauSec = std::max(0.0005f, params.retuneSpeedMs * 0.001f);
                const float alpha = 1.0f - std::exp(-blockSec / tauSec);
                smoothedAutoSemitones_ += alpha * (corrected - smoothedAutoSemitones_);
                autoDeltaSemis = smoothedAutoSemitones_;
            } else {
                smoothedAutoSemitones_ *= 0.9f;
            }
        }

        const float totalSemis = std::clamp(params.semitones + params.cents * 0.01f + autoDeltaSemis, -36.0f, 36.0f);
        stretch_.setTransposeSemitones(totalSemis, std::clamp(params.tonalityLimit, 0.0f, 0.5f));

        // Signalsmith `setFormantSemitones(..., compensatePitch=true)` preserves natural vocal formants when shifting pitch
        const float formantSemis = params.formantLock ? params.formantShift : (totalSemis + params.formantShift);
        stretch_.setFormantSemitones(std::clamp(formantSemis, -24.0f, 24.0f), params.formantLock);

        std::array<const float*, 2> inPtrs = {inL_.data(), inR_.data()};
        std::array<float*, 2> outPtrs = {outL_.data(), outR_.data()};
        stretch_.process(inPtrs, static_cast<int>(count), outPtrs, static_cast<int>(count));

        for (size_t i = 0; i < count; ++i) {
            outL[i] = sanitizeSample(outL_[i]);
            outR[i] = sanitizeSample(outR_[i]);
        }

        status_.detectedHz = detHz;
        status_.detectedMidi = detMidi;
        status_.targetMidi = tgtMidi + params.semitones + params.cents * 0.01f;
        status_.correctionCents = autoDeltaSemis * 100.0f;
        status_.confidence = conf;
    }

    [[nodiscard]] const StretchStatus& lastStatus() const noexcept { return status_; }

private:
    double sampleRate_ = 48000.0;
    signalsmith::stretch::SignalsmithStretch<float> stretch_{42};
    YinPitchTracker yin_;
    float smoothedAutoSemitones_ = 0.0f;
    StretchStatus status_{};
    std::array<float, kSubBlockSize> inL_{};
    std::array<float, kSubBlockSize> inR_{};
    std::array<float, kSubBlockSize> outL_{};
    std::array<float, kSubBlockSize> outR_{};
};

} // namespace plugit::core::dsp
