#pragma once
#include "plugit/core/dsp/DspMath.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

namespace plugit::core::dsp {

// Zero-allocation 3-phase (0 / 120 / 240 deg) vintage Solina-style dual-LFO stereo BBD ensemble.
class SolinaEnsemble3PhaseBbd {
public:
    static constexpr size_t kBufSize = 2048;

    void prepare(double sampleRate) noexcept
    {
        sr_ = std::max(8000.0, sampleRate);
        reset();
    }

    void reset() noexcept
    {
        bufL_.fill(0.0f);
        bufR_.fill(0.0f);
        writeIdx_ = 0;
        slowPhase_ = 0.0f;
        fastPhase_ = 0.0f;
    }

    void processStereoSample(float inL, float inR, float depth, float rateScale, float& outL, float& outR) noexcept
    {
        bufL_[writeIdx_] = inL;
        bufR_[writeIdx_] = inR;

        const float srF = static_cast<float>(sr_);
        const float slowHz = 0.62f * std::clamp(rateScale, 0.1f, 4.0f);
        const float fastHz = 5.85f * std::clamp(rateScale, 0.1f, 4.0f);

        slowPhase_ += kTwoPi * slowHz / srF;
        if (slowPhase_ >= kTwoPi) slowPhase_ -= kTwoPi;
        fastPhase_ += kTwoPi * fastHz / srF;
        if (fastPhase_ >= kTwoPi) fastPhase_ -= kTwoPi;

        const float d = std::clamp(depth, 0.0f, 1.0f);
        const float baseSamples = 0.0065f * srF;
        const float slowSwing = 0.0028f * srF * d;
        const float fastSwing = 0.00055f * srF * d;

        float sumL = 0.0f;
        float sumR = 0.0f;
        for (int ph = 0; ph < 3; ++ph) {
            const float offset = static_cast<float>(ph) * (kTwoPi / 3.0f);
            const float mod = slowSwing * std::sin(slowPhase_ + offset)
                            + fastSwing * std::sin(fastPhase_ + offset * 1.5f);
            const float delaySamplesL = std::clamp(baseSamples + mod, 2.0f, static_cast<float>(kBufSize - 4));
            const float delaySamplesR = std::clamp(baseSamples - mod * 0.85f, 2.0f, static_cast<float>(kBufSize - 4));
            const float tapL = readFrac(bufL_, delaySamplesL);
            const float tapR = readFrac(bufR_, delaySamplesR);
            if (ph == 0) { sumL += tapL * 0.45f; sumR += tapR * 0.25f; }
            else if (ph == 1) { sumL += tapL * 0.25f; sumR += tapR * 0.45f; }
            else { sumL += tapL * 0.30f; sumR += tapR * 0.30f; }
        }

        writeIdx_ = (writeIdx_ + 1) & (kBufSize - 1);
        outL = sanitizeSample(inL * (1.0f - d * 0.45f) + sumL * d);
        outR = sanitizeSample(inR * (1.0f - d * 0.45f) + sumR * d);
    }

private:
    float readFrac(const std::array<float, kBufSize>& buf, float delaySamples) const noexcept
    {
        const float pos = static_cast<float>(writeIdx_) - delaySamples;
        const int i0 = static_cast<int>(std::floor(pos)) & static_cast<int>(kBufSize - 1);
        const int i1 = (i0 + 1) & static_cast<int>(kBufSize - 1);
        const float frac = pos - std::floor(pos);
        return buf[static_cast<size_t>(i0)] * (1.0f - frac) + buf[static_cast<size_t>(i1)] * frac;
    }

    double sr_ = 48000.0;
    std::array<float, kBufSize> bufL_{};
    std::array<float, kBufSize> bufR_{};
    size_t writeIdx_ = 0;
    float slowPhase_ = 0.0f;
    float fastPhase_ = 0.0f;
};

// Zero-allocation Doppler Horn + Woofer Drum Leslie crossover rotator with inertia smoothing.
class RotarySpeakerHornDrum {
public:
    static constexpr size_t kDelayCap = 2048;

    void prepare(double sampleRate) noexcept
    {
        sr_ = std::max(8000.0, sampleRate);
        reset();
    }

    void reset() noexcept
    {
        hornBuf_.fill(0.0f);
        drumBuf_.fill(0.0f);
        writeIdx_ = 0;
        xoverLp_ = 0.0f;
        hornPhase_ = 0.0f;
        drumPhase_ = 0.0f;
        hornSpeed_ = 0.7f;
        drumSpeed_ = 0.55f;
    }

    void processStereoSample(float inL, float inR, float speed, float doppler, float hornBal,
                             float& outL, float& outR) noexcept
    {
        const float srF = static_cast<float>(sr_);
        const float mono = 0.5f * (inL + inR);

        // First-order 800 Hz crossover
        const float g = 1.0f - std::exp(-kTwoPi * 800.0f / srF);
        xoverLp_ += g * (mono - xoverLp_);
        const float low = xoverLp_;
        const float high = mono - low;

        hornBuf_[writeIdx_] = high;
        drumBuf_[writeIdx_] = low;

        // Asymmetric horn/drum rotational inertia (horn spins up faster than heavy bass drum)
        const float tgt = std::clamp(speed, 0.0f, 1.0f);
        hornSpeed_ += (tgt - hornSpeed_) * (2.6f / srF);
        drumSpeed_ += (tgt - drumSpeed_) * (0.9f / srF);

        hornPhase_ += kTwoPi * (0.72f + hornSpeed_ * 6.3f) / srF;
        if (hornPhase_ >= kTwoPi) hornPhase_ -= kTwoPi;
        drumPhase_ += kTwoPi * (0.62f + drumSpeed_ * 5.0f) / srF;
        if (drumPhase_ >= kTwoPi) drumPhase_ -= kTwoPi;

        const float dScale = std::clamp(doppler, 0.0f, 1.0f) * (srF * 0.0014f);
        const float hSinL = std::sin(hornPhase_);
        const float hSinR = std::sin(hornPhase_ + 1.5707963f);
        const float dSinL = std::sin(drumPhase_);
        const float dSinR = std::sin(drumPhase_ + 1.5707963f);

        const float hL = readRing(hornBuf_, 18.0f + dScale * (1.0f + hSinL)) * (0.72f + 0.28f * std::cos(hornPhase_));
        const float hR = readRing(hornBuf_, 18.0f + dScale * (1.0f + hSinR)) * (0.72f + 0.28f * std::cos(hornPhase_ + 1.5707963f));
        const float bL = readRing(drumBuf_, 12.0f + dScale * 0.5f * (1.0f + dSinL)) * (0.82f + 0.18f * std::cos(drumPhase_));
        const float bR = readRing(drumBuf_, 12.0f + dScale * 0.5f * (1.0f + dSinR)) * (0.82f + 0.18f * std::cos(drumPhase_ + 1.5707963f));

        const float hb = std::clamp(hornBal, 0.0f, 1.0f);
        outL = sanitizeSample(hL * hb + bL * (1.0f - hb * 0.35f));
        outR = sanitizeSample(hR * hb + bR * (1.0f - hb * 0.35f));
        writeIdx_ = (writeIdx_ + 1) & (kDelayCap - 1);
    }

private:
    float readRing(const std::array<float, kDelayCap>& b, float del) const noexcept
    {
        const float d = std::clamp(del, 1.0f, static_cast<float>(kDelayCap - 4));
        const float p = static_cast<float>(writeIdx_) - d;
        const int i0 = static_cast<int>(std::floor(p)) & static_cast<int>(kDelayCap - 1);
        const int i1 = (i0 + 1) & static_cast<int>(kDelayCap - 1);
        const float f = p - std::floor(p);
        return b[static_cast<size_t>(i0)] * (1.0f - f) + b[static_cast<size_t>(i1)] * f;
    }

    double sr_ = 48000.0;
    std::array<float, kDelayCap> hornBuf_{};
    std::array<float, kDelayCap> drumBuf_{};
    size_t writeIdx_ = 0;
    float xoverLp_ = 0.0f;
    float hornPhase_ = 0.0f;
    float drumPhase_ = 0.0f;
    float hornSpeed_ = 0.7f;
    float drumSpeed_ = 0.55f;
};

// Zero-allocation 4-Operator Through-Zero FM Matrix helper with 8 classic routing algorithms.
class ThruZeroFmOperator4 {
public:
    void prepare(double sampleRate) noexcept
    {
        sr_ = std::max(8000.0, sampleRate);
        reset();
    }

    void reset() noexcept
    {
        phase_.fill(0.0);
        prevOp4_ = 0.0f;
    }

    float processSample(float f0Hz, int algorithm, float index, float op4Feedback,
                        const std::array<float, 4>& ratios,
                        const std::array<float, 4>& levels) noexcept
    {
        const double invSr = 1.0 / sr_;
        for (size_t i = 0; i < 4; ++i) {
            phase_[i] += static_cast<double>(std::clamp(f0Hz * ratios[i], 1.0f, 19000.0f)) * invSr;
            if (phase_[i] >= 1.0) phase_[i] -= std::floor(phase_[i]);
        }

        const float fbVal = prevOp4_ * std::clamp(op4Feedback, -1.8f, 1.8f);
        const float op4 = std::sin(static_cast<float>(phase_[3]) * kTwoPi + fbVal) * levels[3];
        prevOp4_ = op4;

        float op3 = 0.0f, op2 = 0.0f, op1 = 0.0f;
        const int algo = std::clamp(algorithm, 0, 7);
        if (algo == 0) { // Serial 4 -> 3 -> 2 -> 1
            op3 = std::sin(static_cast<float>(phase_[2]) * kTwoPi + op4 * index) * levels[2];
            op2 = std::sin(static_cast<float>(phase_[1]) * kTwoPi + op3 * index) * levels[1];
            op1 = std::sin(static_cast<float>(phase_[0]) * kTwoPi + op2 * index) * levels[0];
            return sanitizeSample(op1);
        }
        if (algo == 1) { // Dual stack (4->3) + (2->1)
            op3 = std::sin(static_cast<float>(phase_[2]) * kTwoPi + op4 * index) * levels[2];
            op2 = std::sin(static_cast<float>(phase_[1]) * kTwoPi) * levels[1];
            op1 = std::sin(static_cast<float>(phase_[0]) * kTwoPi + op2 * index) * levels[0];
            return sanitizeSample(0.55f * (op1 + op3));
        }
        if (algo == 2) { // Y-mod (4 + 3) -> 2 -> 1
            op3 = std::sin(static_cast<float>(phase_[2]) * kTwoPi) * levels[2];
            op2 = std::sin(static_cast<float>(phase_[1]) * kTwoPi + (op3 + op4) * index) * levels[1];
            op1 = std::sin(static_cast<float>(phase_[0]) * kTwoPi + op2 * index) * levels[0];
            return sanitizeSample(op1);
        }
        // Broadcast / organ / additive hybrids
        op3 = std::sin(static_cast<float>(phase_[2]) * kTwoPi + (algo >= 6 ? 0.0f : op4 * index)) * levels[2];
        op2 = std::sin(static_cast<float>(phase_[1]) * kTwoPi + (algo == 5 ? op3 * index : 0.0f)) * levels[1];
        const float mod = (algo == 7) ? 0.0f : (op2 + op3 + op4) * index * 0.45f;
        op1 = std::sin(static_cast<float>(phase_[0]) * kTwoPi + mod) * levels[0];
        if (algo == 7)
            return sanitizeSample(0.32f * (op1 + op2 + op3 + op4));
        return sanitizeSample(0.55f * (op1 + (algo >= 4 ? op3 * 0.6f : 0.0f)));
    }

private:
    double sr_ = 48000.0;
    std::array<double, 4> phase_{};
    float prevOp4_ = 0.0f;
};

} // namespace plugit::core::dsp
