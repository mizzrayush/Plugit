#pragma once
#include "plugit/core/CoreVersion.h"
#include "plugit/core/dsp/DspMath.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace plugit::core::dsp {

// Zero-allocation biquad filter utility for K-weighting, Linkwitz-Riley, Tilt, Parametric & Graphic EQ.
struct BiquadCore {
    float b0 = 1.0f, b1 = 0.0f, b2 = 0.0f, a1 = 0.0f, a2 = 0.0f;
    float z1 = 0.0f, z2 = 0.0f;

    void reset() noexcept { z1 = 0.0f; z2 = 0.0f; }

    inline float process(float x) noexcept
    {
        const float y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        return sanitizeAudio(y);
    }

    void setLowpass(double sr, float fc, float q) noexcept
    {
        const float safeSr = static_cast<float>(std::max(8000.0, sr));
        const float w0 = kTwoPi * std::clamp(fc, 20.0f, safeSr * 0.45f) / safeSr;
        const float c = std::cos(w0);
        const float s = std::sin(w0);
        const float alpha = s / (2.0f * std::max(0.1f, q));
        const float a0 = 1.0f + alpha;
        b0 = ((1.0f - c) * 0.5f) / a0;
        b1 = (1.0f - c) / a0;
        b2 = b0;
        a1 = (-2.0f * c) / a0;
        a2 = (1.0f - alpha) / a0;
    }

    void setHighpass(double sr, float fc, float q) noexcept
    {
        const float safeSr = static_cast<float>(std::max(8000.0, sr));
        const float w0 = kTwoPi * std::clamp(fc, 20.0f, safeSr * 0.45f) / safeSr;
        const float c = std::cos(w0);
        const float s = std::sin(w0);
        const float alpha = s / (2.0f * std::max(0.1f, q));
        const float a0 = 1.0f + alpha;
        b0 = ((1.0f + c) * 0.5f) / a0;
        b1 = -(1.0f + c) / a0;
        b2 = b0;
        a1 = (-2.0f * c) / a0;
        a2 = (1.0f - alpha) / a0;
    }

    void setBandpass(double sr, float fc, float q) noexcept
    {
        const float safeSr = static_cast<float>(std::max(8000.0, sr));
        const float w0 = kTwoPi * std::clamp(fc, 20.0f, safeSr * 0.45f) / safeSr;
        const float c = std::cos(w0);
        const float s = std::sin(w0);
        const float alpha = s / (2.0f * std::max(0.1f, q));
        const float a0 = 1.0f + alpha;
        b0 = alpha / a0;
        b1 = 0.0f;
        b2 = -alpha / a0;
        a1 = (-2.0f * c) / a0;
        a2 = (1.0f - alpha) / a0;
    }

    void setPeak(double sr, float fc, float q, float gainDb) noexcept
    {
        const float safeSr = static_cast<float>(std::max(8000.0, sr));
        const float w0 = kTwoPi * std::clamp(fc, 20.0f, safeSr * 0.45f) / safeSr;
        const float A = std::pow(10.0f, std::clamp(gainDb, -24.0f, 24.0f) / 40.0f);
        const float c = std::cos(w0);
        const float s = std::sin(w0);
        const float alpha = s / (2.0f * std::max(0.1f, q));
        const float a0 = 1.0f + alpha / A;
        b0 = (1.0f + alpha * A) / a0;
        b1 = (-2.0f * c) / a0;
        b2 = (1.0f - alpha * A) / a0;
        a1 = (-2.0f * c) / a0;
        a2 = (1.0f - alpha / A) / a0;
    }

    void setHighShelf(double sr, float fc, float gainDb) noexcept
    {
        const float safeSr = static_cast<float>(std::max(8000.0, sr));
        const float w0 = kTwoPi * std::clamp(fc, 20.0f, safeSr * 0.45f) / safeSr;
        const float A = std::pow(10.0f, std::clamp(gainDb, -24.0f, 24.0f) / 40.0f);
        const float c = std::cos(w0);
        const float s = std::sin(w0);
        const float sqA2 = 2.0f * std::sqrt(A) * (s / std::sqrt(2.0f));
        const float a0 = (A + 1.0f) - (A - 1.0f) * c + sqA2;
        b0 = (A * ((A + 1.0f) + (A - 1.0f) * c + sqA2)) / a0;
        b1 = (-2.0f * A * ((A - 1.0f) + (A + 1.0f) * c)) / a0;
        b2 = (A * ((A + 1.0f) + (A - 1.0f) * c - sqA2)) / a0;
        a1 = (2.0f * ((A - 1.0f) - (A + 1.0f) * c)) / a0;
        a2 = ((A + 1.0f) - (A - 1.0f) * c - sqA2) / a0;
    }

    void setLowShelf(double sr, float fc, float gainDb) noexcept
    {
        const float safeSr = static_cast<float>(std::max(8000.0, sr));
        const float w0 = kTwoPi * std::clamp(fc, 20.0f, safeSr * 0.45f) / safeSr;
        const float A = std::pow(10.0f, std::clamp(gainDb, -24.0f, 24.0f) / 40.0f);
        const float c = std::cos(w0);
        const float s = std::sin(w0);
        const float sqA2 = 2.0f * std::sqrt(A) * (s / std::sqrt(2.0f));
        const float a0 = (A + 1.0f) + (A - 1.0f) * c + sqA2;
        b0 = (A * ((A + 1.0f) - (A - 1.0f) * c + sqA2)) / a0;
        b1 = (2.0f * A * ((A - 1.0f) - (A + 1.0f) * c)) / a0;
        b2 = (A * ((A + 1.0f) - (A - 1.0f) * c - sqA2)) / a0;
        a1 = (-2.0f * ((A - 1.0f) + (A + 1.0f) * c)) / a0;
        a2 = ((A + 1.0f) + (A - 1.0f) * c - sqA2) / a0;
    }
};

// ITU-R BS.1770 K-Weighting Filter Pair (High-shelf +4dB @ 1681Hz + RLB HPF @ 38Hz)
class KWeightingFilter {
public:
    void prepare(double sr) noexcept
    {
        stage1_.setHighShelf(sr, 1681.97f, 4.0f);
        stage2_.setHighpass(sr, 38.13f, 0.50f);
        reset();
    }
    void reset() noexcept { stage1_.reset(); stage2_.reset(); }
    inline float process(float x) noexcept { return stage2_.process(stage1_.process(x)); }

private:
    BiquadCore stage1_;
    BiquadCore stage2_;
};

// Zero-allocation Lookahead Gain Envelope + Compressor/Limiter/Expander kernel
class LookaheadDynamicsKernel {
public:
    static constexpr size_t kMaxLookahead = 256;

    void prepare(double sr) noexcept
    {
        sr_ = std::max(8000.0, sr);
        reset();
    }

    void reset() noexcept
    {
        delayL_.fill(0.0f);
        delayR_.fill(0.0f);
        writePos_ = 0;
        envState_ = 0.0f;
        gainSmooth_ = 1.0f;
    }

    inline void processStereo(float inL, float inR, float sideL, float sideR,
                              float& outL, float& outR,
                              float threshDb, float ratio, float attackMs, float releaseMs,
                              float kneeDb, bool upwardMode, bool expanderMode,
                              size_t lookaheadSamples, float& outGrDb) noexcept
    {
        const size_t la = std::min(lookaheadSamples, kMaxLookahead - 1);
        delayL_[writePos_] = inL;
        delayR_[writePos_] = inR;
        const size_t readPos = (writePos_ + kMaxLookahead - la) % kMaxLookahead;
        const float delL = delayL_[readPos];
        const float delR = delayR_[readPos];
        writePos_ = (writePos_ + 1) % kMaxLookahead;

        const float det = std::max(std::abs(sideL), std::abs(sideR));
        const float attC = std::exp(-1.0f / std::max(1.0f, static_cast<float>(sr_) * (attackMs * 0.001f)));
        const float relC = std::exp(-1.0f / std::max(1.0f, static_cast<float>(sr_) * (releaseMs * 0.001f)));
        const float c = (det > envState_) ? attC : relC;
        envState_ = det + c * (envState_ - det);

        const float envDb = 20.0f * std::log10(std::max(1.0e-6f, envState_));
        float targetGainDb = 0.0f;
        const float safeRatio = std::max(1.0f, ratio);
        const float halfKnee = std::max(0.0f, kneeDb) * 0.5f;

        if (expanderMode) {
            if (envDb < threshDb)
                targetGainDb = (envDb - threshDb) * (safeRatio - 1.0f);
            targetGainDb = std::clamp(targetGainDb, -60.0f, 0.0f);
        } else if (upwardMode) {
            if (envDb < threshDb && envDb > -60.0f)
                targetGainDb = (threshDb - envDb) * (1.0f - 1.0f / safeRatio);
            targetGainDb = std::clamp(targetGainDb, 0.0f, 24.0f);
        } else {
            const float over = envDb - threshDb;
            if (over > halfKnee) {
                targetGainDb = -over * (1.0f - 1.0f / safeRatio);
            } else if (halfKnee > 0.01f && over > -halfKnee) {
                const float x = over + halfKnee;
                targetGainDb = -(1.0f - 1.0f / safeRatio) * (x * x) / (4.0f * halfKnee);
            }
        }

        const float targetLin = std::pow(10.0f, targetGainDb / 20.0f);
        gainSmooth_ = targetLin * 0.15f + gainSmooth_ * 0.85f;
        outGrDb = targetGainDb;
        outL = sanitizeAudio(delL * gainSmooth_);
        outR = sanitizeAudio(delR * gainSmooth_);
    }

private:
    double sr_ = 48000.0;
    std::array<float, kMaxLookahead> delayL_{};
    std::array<float, kMaxLookahead> delayR_{};
    size_t writePos_ = 0;
    float envState_ = 0.0f;
    float gainSmooth_ = 1.0f;
};

// Linkwitz-Riley 4th-order 3-band crossover (Low, Mid, High sum flat to unity).
class LinkwitzRiley3Band {
public:
    void prepare(double sr, float lowHz, float highHz) noexcept
    {
        sr_ = sr;
        setSplits(lowHz, highHz);
        reset();
    }
    void reset() noexcept
    {
        lp1a_.reset(); lp1b_.reset(); hp1a_.reset(); hp1b_.reset();
        lp2a_.reset(); lp2b_.reset(); hp2a_.reset(); hp2b_.reset();
        apAll_.reset();
    }
    void setSplits(float lowHz, float highHz) noexcept
    {
        const float lo = std::clamp(lowHz, 40.0f, 2000.0f);
        const float hi = std::clamp(highHz, lo + 80.0f, 12000.0f);
        lp1a_.setLowpass(sr_, lo, 0.7071f);
        lp1b_.setLowpass(sr_, lo, 0.7071f);
        hp1a_.setHighpass(sr_, lo, 0.7071f);
        hp1b_.setHighpass(sr_, lo, 0.7071f);
        lp2a_.setLowpass(sr_, hi, 0.7071f);
        lp2b_.setLowpass(sr_, hi, 0.7071f);
        hp2a_.setHighpass(sr_, hi, 0.7071f);
        hp2b_.setHighpass(sr_, hi, 0.7071f);
        apAll_.setLowpass(sr_, hi, 0.7071f);
    }
    inline void process(float x, float& low, float& mid, float& high) noexcept
    {
        const float lo = lp1b_.process(lp1a_.process(x));
        const float hiRest = hp1b_.process(hp1a_.process(x));
        const float md = lp2b_.process(lp2a_.process(hiRest));
        const float hi = hp2b_.process(hp2a_.process(hiRest));
        low = lo;
        mid = md;
        high = hi;
    }

private:
    double sr_ = 48000.0;
    BiquadCore lp1a_, lp1b_, hp1a_, hp1b_;
    BiquadCore lp2a_, lp2b_, hp2a_, hp2b_;
    BiquadCore apAll_;
};

// Lightweight zero-allocation magnetic tape hysteresis + wow/flutter saturation model
class TapeHysteresisKernel {
public:
    void reset() noexcept { mag_ = 0.0f; flutterPhase_ = 0.0f; lpfState_ = 0.0f; }

    inline float process(float x, double sr, float drive, float bias, float hfRolloff) noexcept
    {
        const float safeSr = static_cast<float>(std::max(8000.0, sr));
        flutterPhase_ += (2.3f * kTwoPi) / safeSr;
        if (flutterPhase_ > kTwoPi) flutterPhase_ -= kTwoPi;
        const float clampedDrive = std::clamp(drive, 0.25f, 12.0f);
        const float modBias = std::clamp(bias, 0.0f, 1.0f) * 0.14f * (0.85f + 0.15f * std::sin(flutterPhase_));
        const float biased = x * clampedDrive + modBias;
        const float saturated = std::tanh(biased + 0.18f * mag_) - std::tanh(modBias + 0.18f * mag_);
        mag_ = saturated * 0.65f + mag_ * 0.35f;
        const float coeff = std::clamp(hfRolloff, 0.0f, 0.92f);
        lpfState_ = saturated * (1.0f - coeff) + lpfState_ * coeff;
        return sanitizeAudio(lpfState_);
    }

private:
    float mag_ = 0.0f;
    float flutterPhase_ = 0.0f;
    float lpfState_ = 0.0f;
};

} // namespace plugit::core::dsp
