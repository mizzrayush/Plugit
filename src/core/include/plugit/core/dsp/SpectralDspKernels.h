#pragma once
#include "plugit/core/CoreVersion.h"
#include "plugit/core/dsp/DspMath.h"
#include "plugit/core/dsp/PartitionedConvolver.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace plugit::core::dsp {

// Zero-allocation STFT overlap-add processor (N=512, hop=64 -> 8x COLA overlap with Hann window).
// Powers real-time Spectral Freeze, Spectral Blur, Spectral Gate, Pitch Shift, Frequency Shift, and FFT Telemetry.
class StftSpectralEngine {
public:
    static constexpr size_t kN = 512;
    static constexpr size_t kHop = 64;
    static constexpr size_t kBins = kN / 2 + 1;

    enum class Mode : uint8_t {
        Passthrough = 0,
        Freeze = 1,
        Blur = 2,
        Gate = 3,
        PitchShift = 4,
        BinShift = 5
    };

    void reset() noexcept
    {
        inRing_.fill(0.0f);
        inRingB_.fill(0.0f);
        outAccum_.fill(0.0f);
        frozenMag_.fill(0.0f);
        frozenFreq_.fill(0.0f);
        blurMag_.fill(0.0f);
        prevPhase_.fill(0.0f);
        synthPhase_.fill(0.0f);
        ringWrite_ = 0;
        hopCounter_ = 0;
        std::fill(synthPhase_.begin(), synthPhase_.end(), 0.0f);
        silentSamples_ = kN * 2;
        frozenCaptured_ = false;
        initWindow();
    }

    void initWindow() noexcept
    {
        if (windowReady_)
            return;
        // Scaled Hann synthesis/analysis window normalized for 8x hop overlap (sum of w^2 = 3.0)
        for (size_t i = 0; i < kN; ++i) {
            const float w = 0.5f * (1.0f - std::cos(kTwoPi * static_cast<float>(i) / static_cast<float>(kN - 1)));
            window_[i] = w;
        }
        windowReady_ = true;
    }

    float processSample(float x, Mode mode, float paramA, float paramB, bool triggerFreeze) noexcept
    {
        initWindow();
        inRing_[ringWrite_] = x;
        const float out = outAccum_[ringWrite_];
        outAccum_[ringWrite_] = 0.0f;
        ringWrite_ = (ringWrite_ + 1) % kN;

        const bool activeFreeze = triggerFreeze && frozenCaptured_;
        if (std::abs(x) <= 1.0e-7f && std::abs(out) <= 1.0e-7f && !activeFreeze) {
            if (silentSamples_ < kN * 4) ++silentSamples_;
        } else {
            silentSamples_ = 0;
        }

        if (++hopCounter_ >= kHop) {
            hopCounter_ = 0;
            if (silentSamples_ < kN * 2 || activeFreeze)
                runHopFrame(mode, paramA, paramB, triggerFreeze);
        }
        return sanitizeAudio(out);
    }

    // Dual-input STFT magnitude + detail morphing (fx.spectral_morph_xy)
    float processDualMorphSample(float inA, float inB, float shape, float detail) noexcept
    {
        initWindow();
        inRing_[ringWrite_] = inA;
        inRingB_[ringWrite_] = inB;
        const float out = outAccum_[ringWrite_];
        outAccum_[ringWrite_] = 0.0f;
        ringWrite_ = (ringWrite_ + 1) % kN;

        if (++hopCounter_ >= kHop) {
            hopCounter_ = 0;
            runDualMorphHop(shape, detail);
        }
        return sanitizeAudio(out);
    }

    // Harmonic MIDI-tuned STFT bin resonator (fx.spectral_resonator)
    float processResonatorSample(float x, float midiNote, float resonance, double sampleRate) noexcept
    {
        initWindow();
        inRing_[ringWrite_] = x;
        const float out = outAccum_[ringWrite_];
        outAccum_[ringWrite_] = 0.0f;
        ringWrite_ = (ringWrite_ + 1) % kN;

        if (++hopCounter_ >= kHop) {
            hopCounter_ = 0;
            runResonatorHop(midiNote, resonance, sampleRate);
        }
        return sanitizeAudio(out);
    }

    [[nodiscard]] const std::array<float, kBins>& latestMagnitudes() const noexcept { return blurMag_; }

private:
    void runHopFrame(Mode mode, float paramA, float paramB, bool triggerFreeze) noexcept
    {
        std::array<float, kN> real{};
        std::array<float, kN> imag{};
        float peakIn = 0.0f;
        for (size_t i = 0; i < kN; ++i) {
            const size_t idx = (ringWrite_ + i) % kN;
            const float v = inRing_[idx] * window_[i];
            real[i] = v;
            peakIn = std::max(peakIn, std::abs(v));
        }
        FixedRadix2Fft<kN>::transform(real, imag, kN, false);

        std::array<float, kN> outReal{};
        std::array<float, kN> outImag{};

        const float expectPhaseStep = kTwoPi * static_cast<float>(kHop) / static_cast<float>(kN);
        const bool canCapture = (peakIn > 5.0e-4f);

        for (size_t k = 0; k < kBins; ++k) {
            const float re = real[k];
            const float im = imag[k];
            const float mag = std::sqrt(re * re + im * im);
            const float ph = std::atan2(im, re);

            float dPhase = ph - prevPhase_[k] - static_cast<float>(k) * expectPhaseStep;
            prevPhase_[k] = ph;
            dPhase -= std::round(dPhase / kTwoPi) * kTwoPi;
            const float trueFreq = static_cast<float>(k) * expectPhaseStep + dPhase;

            if (triggerFreeze && !frozenCaptured_ && canCapture) {
                frozenMag_[k] = mag;
                frozenFreq_[k] = trueFreq;
            }

            const float blurCoeff = std::clamp(paramA, 0.0f, 0.99f);
            blurMag_[k] = mag * (1.0f - blurCoeff) + blurMag_[k] * blurCoeff;

            if (mode == Mode::Freeze) {
                const bool useFrozen = triggerFreeze && (frozenCaptured_ || canCapture);
                if (useFrozen) {
                    const float fg = frozenMag_[k] * std::clamp(0.35f + paramB * 0.85f, 0.25f, 1.5f);
                    synthPhase_[k] += frozenFreq_[k];
                    outReal[k] = fg * std::cos(synthPhase_[k]);
                    outImag[k] = fg * std::sin(synthPhase_[k]);
                } else {
                    synthPhase_[k] = ph;
                    outReal[k] = re;
                    outImag[k] = im;
                }
            } else if (mode == Mode::Blur) {
                synthPhase_[k] += trueFreq * (1.0f - paramB * 0.5f);
                outReal[k] = blurMag_[k] * std::cos(synthPhase_[k]);
                outImag[k] = blurMag_[k] * std::sin(synthPhase_[k]);
            } else if (mode == Mode::Gate) {
                const float thresh = std::max(0.0f, paramA) * 18.0f;
                const float floorGain = std::clamp(paramB, 0.0f, 1.0f);
                const float scale = (mag >= thresh) ? 1.0f : floorGain;
                outReal[k] = re * scale;
                outImag[k] = im * scale;
            } else if (mode == Mode::PitchShift) {
                const float ratio = std::clamp(paramA, 0.25f, 4.0f);
                const size_t dst = static_cast<size_t>(std::round(static_cast<float>(k) * ratio));
                if (dst > 0 && dst < kBins) {
                    synthPhase_[dst] += trueFreq * ratio;
                    outReal[dst] += mag * std::cos(synthPhase_[dst]);
                    outImag[dst] += mag * std::sin(synthPhase_[dst]);
                } else if (k == 0) {
                    outReal[0] = re;
                }
            } else if (mode == Mode::BinShift) {
                const int shiftBins = static_cast<int>(std::round(paramA * 32.0f));
                const int dst = static_cast<int>(k) + shiftBins;
                if (dst > 0 && dst < static_cast<int>(kBins)) {
                    outReal[static_cast<size_t>(dst)] += re;
                    outImag[static_cast<size_t>(dst)] += im;
                }
            } else {
                outReal[k] = re;
                outImag[k] = im;
            }
        }
        if (triggerFreeze) {
            if (canCapture) frozenCaptured_ = true;
        } else {
            frozenCaptured_ = false;
        }

        // Conjugate symmetry for real IFFT
        for (size_t k = 1; k < kN / 2; ++k) {
            outReal[kN - k] = outReal[k];
            outImag[kN - k] = -outImag[k];
        }
        outImag[0] = 0.0f;
        outImag[kN / 2] = 0.0f;

        FixedRadix2Fft<kN>::transform(outReal, outImag, kN, true);

        constexpr float kColaNorm = 1.0f / 3.0f; // Sum(w^2) over hop 64, N=512 equals 3.0
        for (size_t i = 0; i < kN; ++i) {
            const size_t idx = (ringWrite_ + i) % kN;
            outAccum_[idx] += outReal[i] * window_[i] * kColaNorm;
        }
    }

    void runDualMorphHop(float shape, float detail) noexcept
    {
        std::array<float, kN> realA{}, imagA{}, realB{}, imagB{};
        for (size_t i = 0; i < kN; ++i) {
            const size_t idx = (ringWrite_ + i) % kN;
            realA[i] = inRing_[idx] * window_[i];
            realB[i] = inRingB_[idx] * window_[i];
        }
        FixedRadix2Fft<kN>::transform(realA, imagA, kN, false);
        FixedRadix2Fft<kN>::transform(realB, imagB, kN, false);

        const float sh = std::clamp(shape, 0.0f, 1.0f);
        const float det = std::clamp(detail, 0.0f, 1.0f);
        std::array<float, kN> outReal{}, outImag{};

        for (size_t k = 0; k < kBins; ++k) {
            const float magA = std::hypot(realA[k], imagA[k]);
            const float magB = std::hypot(realB[k], imagB[k]);
            const float smoothMag = (k > 0 && k + 1 < kBins)
                ? 0.25f * (std::hypot(realA[k - 1], imagA[k - 1]) + 2.0f * magA + std::hypot(realA[k + 1], imagA[k + 1])) * (1.0f - sh)
                  + 0.25f * (std::hypot(realB[k - 1], imagB[k - 1]) + 2.0f * magB + std::hypot(realB[k + 1], imagB[k + 1])) * sh
                : (magA * (1.0f - sh) + magB * sh);
            const float targetMag = (magA * (1.0f - sh) + magB * sh) * det + smoothMag * (1.0f - det);
            blurMag_[k] = targetMag;

            const float reMix = realA[k] * (1.0f - sh) + realB[k] * sh;
            const float imMix = imagA[k] * (1.0f - sh) + imagB[k] * sh;
            const float mixMag = std::hypot(reMix, imMix);
            if (mixMag > 1.0e-7f) {
                const float scale = targetMag / mixMag;
                outReal[k] = reMix * scale;
                outImag[k] = imMix * scale;
            }
        }
        for (size_t k = 1; k < kN / 2; ++k) {
            outReal[kN - k] = outReal[k];
            outImag[kN - k] = -outImag[k];
        }
        outImag[0] = 0.0f;
        outImag[kN / 2] = 0.0f;

        FixedRadix2Fft<kN>::transform(outReal, outImag, kN, true);
        constexpr float kColaNorm = 1.0f / 3.0f;
        for (size_t i = 0; i < kN; ++i) {
            const size_t idx = (ringWrite_ + i) % kN;
            outAccum_[idx] += outReal[i] * window_[i] * kColaNorm;
        }
    }

    void runResonatorHop(float midiNote, float resonance, double sampleRate) noexcept
    {
        std::array<float, kN> real{}, imag{};
        for (size_t i = 0; i < kN; ++i) {
            const size_t idx = (ringWrite_ + i) % kN;
            real[i] = inRing_[idx] * window_[i];
        }
        FixedRadix2Fft<kN>::transform(real, imag, kN, false);

        const float srF = static_cast<float>(std::max(8000.0, sampleRate));
        const float f0 = 440.0f * std::pow(2.0f, (std::clamp(midiNote, 12.0f, 108.0f) - 69.0f) / 12.0f);
        const float binHz = srF / static_cast<float>(kN);
        const float q = std::clamp(resonance, 0.0f, 0.98f);
        const float qPow = 2.0f + q * 18.0f;
        const float floorGain = 1.0f - q * 0.92f;

        std::array<float, kN> outReal{}, outImag{};
        for (size_t k = 0; k < kBins; ++k) {
            const float f = static_cast<float>(k) * binHz;
            const float ratio = std::max(0.5f, f / std::max(20.0f, f0));
            const float nearestHarm = std::max(1.0f, std::round(ratio));
            const float dist = std::min(1.0f, std::abs(ratio - nearestHarm) * 2.0f);
            const float harmPeak = std::pow(std::max(0.0f, 1.0f - dist), qPow);
            const float combGain = floorGain + (1.0f + q * 2.5f) * harmPeak;
            const float decayTilt = 1.0f / (1.0f + nearestHarm * 0.06f);
            const float scale = (k == 0) ? floorGain : (combGain * decayTilt);
            outReal[k] = real[k] * scale;
            outImag[k] = imag[k] * scale;
            blurMag_[k] = std::hypot(outReal[k], outImag[k]);
        }
        for (size_t k = 1; k < kN / 2; ++k) {
            outReal[kN - k] = outReal[k];
            outImag[kN - k] = -outImag[k];
        }
        outImag[0] = 0.0f;
        outImag[kN / 2] = 0.0f;

        FixedRadix2Fft<kN>::transform(outReal, outImag, kN, true);
        constexpr float kColaNorm = 1.0f / 3.0f;
        for (size_t i = 0; i < kN; ++i) {
            const size_t idx = (ringWrite_ + i) % kN;
            outAccum_[idx] += outReal[i] * window_[i] * kColaNorm;
        }
    }

    std::array<float, kN> inRing_{};
    std::array<float, kN> inRingB_{};
    std::array<float, kN> outAccum_{};
    std::array<float, kN> window_{};
    std::array<float, kBins> frozenMag_{};
    std::array<float, kBins> frozenFreq_{};
    std::array<float, kBins> blurMag_{};
    std::array<float, kBins> prevPhase_{};
    std::array<float, kBins> synthPhase_{};
    size_t ringWrite_ = 0;
    size_t hopCounter_ = 0;
    size_t silentSamples_ = kN * 2;
    bool windowReady_ = false;
    bool frozenCaptured_ = false;
};

} // namespace plugit::core::dsp
