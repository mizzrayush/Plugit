#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace plugit::core::dsp {

inline constexpr float kPi = 3.14159265358979323846f;
inline constexpr float kHalfPi = 1.57079632679489661923f;
inline constexpr float kTwoPi = 6.28318530717958647692f;
inline constexpr float kC4Hz = 261.6255653005986f;

[[nodiscard]] inline float sanitizeSample(float x) noexcept
{
    if (!std::isfinite(x))
        return 0.0f;
    // Flush subnormal floats to zero
    if (std::abs(x) < 1.0e-18f)
        return 0.0f;
    return std::clamp(x, -16.0f, 16.0f);
}

[[nodiscard]] inline float sanitizeAudio(float x) noexcept { return sanitizeSample(x); }

[[nodiscard]] inline float sanitizeCv(float x, float maxAbs = 1.0e6f) noexcept
{
    if (!std::isfinite(x))
        return 0.0f;
    if (std::abs(x) < 1.0e-18f)
        return 0.0f;
    return std::clamp(x, -maxAbs, maxAbs);
}

[[nodiscard]] inline float dbToGain(float db) noexcept
{
    return (db <= -96.0f) ? 0.0f : std::pow(10.0f, db * 0.05f);
}

[[nodiscard]] inline float gainToDb(float gain) noexcept
{
    return (gain <= 1.0e-5f) ? -100.0f : 20.0f * std::log10(gain);
}

[[nodiscard]] inline float midiNoteToHz(float note) noexcept
{
    return 440.0f * std::exp2((note - 69.0f) / 12.0f);
}

[[nodiscard]] inline float pitchCvToHz(float baseHz, float octavesCv) noexcept
{
    const float clampedCv = std::clamp(octavesCv, -8.0f, 8.0f);
    return std::clamp(baseHz * std::exp2(clampedCv), 1.0f, 22000.0f);
}

[[nodiscard]] inline float fastTanh(float x) noexcept
{
    const float x2 = x * x;
    return std::clamp(x * (27.0f + x2) / (27.0f + 9.0f * x2), -1.0f, 1.0f);
}

[[nodiscard]] inline float wavefold(float x) noexcept
{
    // Triangle-fold in [-1, 1]
    const float shifted = (x + 1.0f) * 0.25f;
    const float fract = shifted - std::floor(shifted);
    return 1.0f - 4.0f * std::abs(fract - 0.5f);
}

// Simple deterministic xorshift32 PRNG for audio-thread noise / random nodes
struct FastRng {
    uint32_t state = 0x12345678u;

    [[nodiscard]] float nextBipolar() noexcept
    {
        uint32_t x = state;
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        state = (x != 0u) ? x : 0x9E3779B9u;
        // Map to [-1, 1]
        return static_cast<float>(static_cast<int32_t>(state)) * (1.0f / 2147483648.0f);
    }

    [[nodiscard]] float nextUnipolar() noexcept
    {
        return 0.5f * (nextBipolar() + 1.0f);
    }
};

// Zero-allocation exponential one-pole parameter smoother
class OnePoleSmoother {
public:
    void prepare(double sampleRate, float timeMs = 5.0f) noexcept
    {
        const float samples = std::max(1.0f, static_cast<float>(sampleRate) * (timeMs * 0.001f));
        coeff_ = 1.0f - std::exp(-1.0f / samples);
    }

    void reset(float value) noexcept
    {
        current_ = value;
        target_ = value;
    }

    void setTarget(float target) noexcept { target_ = target; }

    [[nodiscard]] float next() noexcept
    {
        current_ += coeff_ * (target_ - current_);
        if (std::abs(target_ - current_) < 1.0e-7f)
            current_ = target_;
        return current_;
    }

    [[nodiscard]] float current() const noexcept { return current_; }

private:
    float current_ = 0.0f;
    float target_ = 0.0f;
    float coeff_ = 0.01f;
};

} // namespace plugit::core::dsp
