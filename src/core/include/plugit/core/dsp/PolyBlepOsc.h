#pragma once
#include "plugit/core/dsp/DspMath.h"
#include <algorithm>
#include <cmath>

namespace plugit::core::dsp {

enum class BasicWaveform : int {
    Sine = 0,
    Triangle = 1,
    Saw = 2,
    Pulse = 3
};

class PolyBlepOsc {
public:
    void prepare(double sampleRate) noexcept
    {
        invSampleRate_ = 1.0 / std::max(1.0, sampleRate);
    }

    void reset(double phase = 0.0) noexcept
    {
        phase_ = phase;
        triState_ = 0.0f;
    }

    [[nodiscard]] float process(BasicWaveform wf, float freqHz, float pulseWidth = 0.5f) noexcept
    {
        const double dt = std::clamp(static_cast<double>(freqHz) * invSampleRate_, 0.0, 0.49);
        const float pw = std::clamp(pulseWidth, 0.05f, 0.95f);

        float out = 0.0f;
        switch (wf) {
        case BasicWaveform::Sine:
            out = std::sin(static_cast<float>(phase_ * static_cast<double>(kTwoPi)));
            break;
        case BasicWaveform::Saw:
            out = static_cast<float>(2.0 * phase_ - 1.0);
            out -= polyBlep(phase_, dt);
            break;
        case BasicWaveform::Pulse: {
            out = (phase_ < static_cast<double>(pw)) ? 1.0f : -1.0f;
            out += polyBlep(phase_, dt);
            double shifted = phase_ - static_cast<double>(pw);
            if (shifted < 0.0)
                shifted += 1.0;
            out -= polyBlep(shifted, dt);
            break;
        }
        case BasicWaveform::Triangle: {
            // Integrated BLEP square with leaky DC stabilization
            float sq = (phase_ < 0.5) ? 1.0f : -1.0f;
            sq += polyBlep(phase_, dt);
            double shifted = phase_ - 0.5;
            if (shifted < 0.0)
                shifted += 1.0;
            sq -= polyBlep(shifted, dt);
            triState_ = static_cast<float>(dt) * sq + (1.0f - static_cast<float>(dt)) * triState_;
            out = std::clamp(triState_ * 4.0f, -1.0f, 1.0f);
            break;
        }
        }

        phase_ += dt;
        if (phase_ >= 1.0)
            phase_ -= 1.0;
        return out;
    }

private:
    static float polyBlep(double t, double dt) noexcept
    {
        if (dt <= 0.0)
            return 0.0f;
        if (t < dt) {
            const double x = t / dt;
            return static_cast<float>(x + x - x * x - 1.0);
        }
        if (t > 1.0 - dt) {
            const double x = (t - 1.0) / dt;
            return static_cast<float>(x * x + x + x + 1.0);
        }
        return 0.0f;
    }

    double phase_ = 0.0;
    double invSampleRate_ = 1.0 / 48000.0;
    float triState_ = 0.0f;
};

} // namespace plugit::core::dsp
