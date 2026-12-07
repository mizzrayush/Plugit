#pragma once
#include "plugit/core/dsp/DspMath.h"
#include <algorithm>
#include <cmath>

namespace plugit::core::dsp {

enum class BiquadMode : int {
    Peak = 0,
    LowShelf = 1,
    HighShelf = 2,
    Allpass = 3
};

class Biquad {
public:
    void prepare(double sampleRate) noexcept
    {
        sampleRate_ = std::max(1.0, sampleRate);
        reset();
    }

    void reset() noexcept
    {
        z1_ = 0.0f;
        z2_ = 0.0f;
    }

    void setCoeffs(BiquadMode mode, float freqHz, float q, float gainDb) noexcept
    {
        const float fc = std::clamp(freqHz, 15.0f, static_cast<float>(sampleRate_ * 0.47));
        const float qSafe = std::clamp(q, 0.1f, 20.0f);
        const float w0 = kTwoPi * fc / static_cast<float>(sampleRate_);
        const float cosW = std::cos(w0);
        const float sinW = std::sin(w0);
        const float alpha = sinW / (2.0f * qSafe);
        const float A = std::pow(10.0f, gainDb / 40.0f);

        float b0 = 1.0f, b1 = 0.0f, b2 = 0.0f;
        float a0 = 1.0f, a1 = 0.0f, a2 = 0.0f;

        switch (mode) {
        case BiquadMode::Peak:
            b0 = 1.0f + alpha * A;
            b1 = -2.0f * cosW;
            b2 = 1.0f - alpha * A;
            a0 = 1.0f + alpha / A;
            a1 = -2.0f * cosW;
            a2 = 1.0f - alpha / A;
            break;
        case BiquadMode::LowShelf: {
            const float twoSqrtAAlpha = 2.0f * std::sqrt(A) * alpha;
            b0 = A * ((A + 1.0f) - (A - 1.0f) * cosW + twoSqrtAAlpha);
            b1 = 2.0f * A * ((A - 1.0f) - (A + 1.0f) * cosW);
            b2 = A * ((A + 1.0f) - (A - 1.0f) * cosW - twoSqrtAAlpha);
            a0 = (A + 1.0f) + (A - 1.0f) * cosW + twoSqrtAAlpha;
            a1 = -2.0f * ((A - 1.0f) + (A + 1.0f) * cosW);
            a2 = (A + 1.0f) + (A - 1.0f) * cosW - twoSqrtAAlpha;
            break;
        }
        case BiquadMode::HighShelf: {
            const float twoSqrtAAlpha = 2.0f * std::sqrt(A) * alpha;
            b0 = A * ((A + 1.0f) + (A - 1.0f) * cosW + twoSqrtAAlpha);
            b1 = -2.0f * A * ((A - 1.0f) + (A + 1.0f) * cosW);
            b2 = A * ((A + 1.0f) + (A - 1.0f) * cosW - twoSqrtAAlpha);
            a0 = (A + 1.0f) - (A - 1.0f) * cosW + twoSqrtAAlpha;
            a1 = 2.0f * ((A - 1.0f) - (A + 1.0f) * cosW);
            a2 = (A + 1.0f) - (A - 1.0f) * cosW - twoSqrtAAlpha;
            break;
        }
        case BiquadMode::Allpass:
            b0 = 1.0f - alpha;
            b1 = -2.0f * cosW;
            b2 = 1.0f + alpha;
            a0 = 1.0f + alpha;
            a1 = -2.0f * cosW;
            a2 = 1.0f - alpha;
            break;
        }

        const float invA0 = 1.0f / a0;
        b0_ = b0 * invA0;
        b1_ = b1 * invA0;
        b2_ = b2 * invA0;
        a1_ = a1 * invA0;
        a2_ = a2 * invA0;
    }

    [[nodiscard]] float process(float x) noexcept
    {
        const float y = b0_ * x + z1_;
        z1_ = b1_ * x - a1_ * y + z2_;
        z2_ = b2_ * x - a2_ * y;
        return y;
    }

private:
    double sampleRate_ = 48000.0;
    float b0_ = 1.0f, b1_ = 0.0f, b2_ = 0.0f;
    float a1_ = 0.0f, a2_ = 0.0f;
    float z1_ = 0.0f, z2_ = 0.0f;
};

} // namespace plugit::core::dsp
