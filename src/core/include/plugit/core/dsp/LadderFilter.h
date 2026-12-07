#pragma once
#include "plugit/core/dsp/DspMath.h"
#include <algorithm>
#include <array>
#include <cmath>

namespace plugit::core::dsp {

// 4-pole nonlinear transistor ladder lowpass filter (2x oversampled internal step)
class LadderFilter {
public:
    void prepare(double sampleRate) noexcept
    {
        sampleRate_ = std::max(1.0, sampleRate);
        reset();
    }

    void reset() noexcept
    {
        stage_.fill(0.0f);
        delay_.fill(0.0f);
    }

    [[nodiscard]] float process(float input, float cutoffHz, float resonance01, float drive = 1.0f) noexcept
    {
        const float fc = std::clamp(cutoffHz, 20.0f, static_cast<float>(sampleRate_ * 0.42));
        const float res = std::clamp(resonance01, 0.0f, 0.99f) * 3.92f;
        const float g = 1.0f - std::exp(-kTwoPi * fc / static_cast<float>(sampleRate_ * 2.0));
        const float drv = std::clamp(drive, 0.25f, 4.0f);

        float out = 0.0f;
        for (int os = 0; os < 2; ++os) {
            const float x = fastTanh(input * drv - res * delay_[3]);
            for (size_t i = 0; i < 4; ++i) {
                const float inStage = (i == 0) ? x : stage_[i - 1];
                stage_[i] = delay_[i] + g * (inStage - delay_[i]);
                delay_[i] = stage_[i];
            }
            out = stage_[3];
        }
        return out;
    }

private:
    double sampleRate_ = 48000.0;
    std::array<float, 4> stage_{};
    std::array<float, 4> delay_{};
};

} // namespace plugit::core::dsp
