#pragma once
#include "plugit/core/dsp/DspMath.h"
#include <algorithm>
#include <cmath>

namespace plugit::core::dsp {

enum class SvfMode : int {
    Lowpass = 0,
    Bandpass = 1,
    Highpass = 2,
    Notch = 3
};

// Zero-Delay-Feedback State Variable Filter (Cytomic / TPT topology)
class ZdfSvf {
public:
    void prepare(double sampleRate) noexcept
    {
        sampleRate_ = std::max(1.0, sampleRate);
        reset();
    }

    void reset() noexcept
    {
        ic1eq_ = 0.0f;
        ic2eq_ = 0.0f;
    }

    [[nodiscard]] float process(float input, SvfMode mode, float cutoffHz, float resonance01) noexcept
    {
        const float maxCut = static_cast<float>(sampleRate_ * 0.45);
        const float fc = std::clamp(cutoffHz, 15.0f, std::max(20.0f, maxCut));
        const float res = std::clamp(resonance01, 0.0f, 0.98f);

        const float g = std::tan(kPi * fc / static_cast<float>(sampleRate_));
        const float k = 2.0f - 2.0f * res;
        const float a1 = 1.0f / (1.0f + g * (g + k));
        const float a2 = g * a1;
        const float a3 = g * a2;

        const float v3 = input - ic2eq_;
        const float v1 = a1 * ic1eq_ + a2 * v3;
        const float v2 = ic2eq_ + a2 * ic1eq_ + a3 * v3;

        ic1eq_ = 2.0f * v1 - ic1eq_;
        ic2eq_ = 2.0f * v2 - ic2eq_;

        switch (mode) {
        case SvfMode::Lowpass:  return v2;
        case SvfMode::Bandpass: return v1;
        case SvfMode::Highpass: return input - k * v1 - v2;
        case SvfMode::Notch:    return input - k * v1;
        }
        return v2;
    }

private:
    double sampleRate_ = 48000.0;
    float ic1eq_ = 0.0f;
    float ic2eq_ = 0.0f;
};

} // namespace plugit::core::dsp
