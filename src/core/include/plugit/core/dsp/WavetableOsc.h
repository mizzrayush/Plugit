#pragma once
#include "plugit/core/dsp/DspMath.h"
#include <algorithm>
#include <array>
#include <cmath>

namespace plugit::core::dsp {

// Pre-computed 4-frame wavetable bank (Sine -> Triangle -> Saw -> Square)
// allocated inline with zero heap usage.
class WavetableOsc {
public:
    static constexpr size_t kTableSize = 256;
    static constexpr size_t kNumFrames = 4;

    WavetableOsc() noexcept { buildDefaultTables(); }

    void prepare(double sampleRate) noexcept
    {
        invSampleRate_ = 1.0 / std::max(1.0, sampleRate);
    }

    void reset() noexcept { phase_ = 0.0; }

    [[nodiscard]] float process(float freqHz, float morph01) noexcept
    {
        const double dt = std::clamp(static_cast<double>(freqHz) * invSampleRate_, 0.0, 0.49);
        const float morph = std::clamp(morph01, 0.0f, 1.0f) * static_cast<float>(kNumFrames - 1);
        const size_t f0 = std::min(static_cast<size_t>(morph), kNumFrames - 2);
        const size_t f1 = f0 + 1;
        const float fFrac = morph - static_cast<float>(f0);

        const float pos = static_cast<float>(phase_) * static_cast<float>(kTableSize);
        const size_t i0 = static_cast<size_t>(pos) & (kTableSize - 1);
        const size_t i1 = (i0 + 1) & (kTableSize - 1);
        const float iFrac = pos - std::floor(pos);

        const float s0 = tables_[f0][i0] + iFrac * (tables_[f0][i1] - tables_[f0][i0]);
        const float s1 = tables_[f1][i0] + iFrac * (tables_[f1][i1] - tables_[f1][i0]);

        phase_ += dt;
        if (phase_ >= 1.0)
            phase_ -= 1.0;

        return s0 + fFrac * (s1 - s0);
    }

private:
    void buildDefaultTables() noexcept
    {
        for (size_t i = 0; i < kTableSize; ++i) {
            const float p = static_cast<float>(i) / static_cast<float>(kTableSize);
            // Frame 0: Sine
            tables_[0][i] = std::sin(kTwoPi * p);

            // Frame 1: Band-limited Triangle (odd harmonics up to 15)
            float tri = 0.0f;
            for (int h = 1; h <= 15; h += 2) {
                const float sign = (((h - 1) / 2) % 2 == 0) ? 1.0f : -1.0f;
                tri += sign * (8.0f / (kPi * kPi * float(h * h))) * std::sin(kTwoPi * float(h) * p);
            }
            tables_[1][i] = tri;

            // Frame 2: Band-limited Saw (harmonics up to 24)
            float saw = 0.0f;
            for (int h = 1; h <= 24; ++h) {
                saw += (2.0f / (kPi * float(h))) * ((h % 2 == 1) ? 1.0f : -1.0f) * std::sin(kTwoPi * float(h) * p);
            }
            tables_[2][i] = saw * 0.85f;

            // Frame 3: Band-limited Square (odd harmonics up to 25)
            float sq = 0.0f;
            for (int h = 1; h <= 25; h += 2) {
                sq += (4.0f / (kPi * float(h))) * std::sin(kTwoPi * float(h) * p);
            }
            tables_[3][i] = sq * 0.85f;
        }
    }

    std::array<std::array<float, kTableSize>, kNumFrames> tables_{};
    double phase_ = 0.0;
    double invSampleRate_ = 1.0 / 48000.0;
};

} // namespace plugit::core::dsp
