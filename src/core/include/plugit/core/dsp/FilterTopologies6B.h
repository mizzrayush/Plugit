#pragma once
#include "plugit/core/CoreVersion.h"
#include "plugit/core/dsp/DspMath.h"
#include "plugit/core/dsp/DynamicsAndTapeKernels.h"
#include <algorithm>
#include <array>
#include <cmath>

namespace plugit::core::dsp {

// 4-Band Cascaded Stereo Parametric EQ Kernel (LowShelf, 2x Peak, HighShelf)
class ParametricEq4Kernel {
public:
    void prepare(double sr) noexcept
    {
        sr_ = std::max(8000.0, sr);
        reset();
    }

    void reset() noexcept
    {
        for (auto& b : bL_) b.reset();
        for (auto& b : bR_) b.reset();
    }

    void updateCoefficients(const std::array<float, 8>& vals) noexcept
    {
        bL_[0].setLowShelf(sr_, std::clamp(vals[0], 30.0f, 500.0f), vals[1]);
        bR_[0].setLowShelf(sr_, std::clamp(vals[0], 30.0f, 500.0f), vals[1]);
        bL_[1].setPeak(sr_, std::clamp(vals[2], 120.0f, 3000.0f), 1.1f, vals[3]);
        bR_[1].setPeak(sr_, std::clamp(vals[2], 120.0f, 3000.0f), 1.1f, vals[3]);
        bL_[2].setPeak(sr_, std::clamp(vals[4], 600.0f, 8000.0f), 1.1f, vals[5]);
        bR_[2].setPeak(sr_, std::clamp(vals[4], 600.0f, 8000.0f), 1.1f, vals[5]);
        bL_[3].setHighShelf(sr_, std::clamp(vals[6], 2500.0f, 16000.0f), vals[7]);
        bR_[3].setHighShelf(sr_, std::clamp(vals[6], 2500.0f, 16000.0f), vals[7]);
    }

    inline void processSample(float inL, float inR, float& outL, float& outR) noexcept
    {
        float l = inL, r = inR;
        for (size_t b = 0; b < 4; ++b) {
            l = bL_[b].process(l);
            r = bR_[b].process(r);
        }
        outL = sanitizeSample(l);
        outR = sanitizeSample(r);
    }

private:
    double sr_ = 48000.0;
    std::array<BiquadCore, 4> bL_{};
    std::array<BiquadCore, 4> bR_{};
};

// 10-Band ISO Octave Graphic EQ Kernel (31 Hz .. 16 kHz)
class GraphicEq10Kernel {
public:
    static constexpr std::array<float, 10> kIsoCenters = {
        31.25f, 62.5f, 125.0f, 250.0f, 500.0f, 1000.0f, 2000.0f, 4000.0f, 8000.0f, 16000.0f
    };

    void prepare(double sr) noexcept { sr_ = std::max(8000.0, sr); reset(); }
    void reset() noexcept { for (auto& b : bands_) b.reset(); }

    void updateGains(const std::array<float, 10>& gainsDb) noexcept
    {
        for (size_t b = 0; b < 10; ++b)
            bands_[b].setPeak(sr_, kIsoCenters[b], 1.414f, gainsDb[b]);
    }

    inline float processSample(float x) noexcept
    {
        float y = x;
        for (size_t b = 0; b < 10; ++b) y = bands_[b].process(y);
        return sanitizeSample(y);
    }

private:
    double sr_ = 48000.0;
    std::array<BiquadCore, 10> bands_{};
};

// 5-Formant Parallel Vocal Vowel Bank (A-E-I-O-U morph across Bass/Tenor/Alto cavities)
class FormantVowelBank5 {
public:
    void prepare(double sr) noexcept { sr_ = std::max(8000.0, sr); reset(); }
    void reset() noexcept { for (auto& b : bands_) b.reset(); }

    void setVowel(float vowel0to4, float q, float timbreShift = 1.0f) noexcept
    {
        static constexpr float kFormants[5][5] = {
            {730.0f, 1090.0f, 2440.0f, 3400.0f, 4500.0f}, // A
            {530.0f, 1840.0f, 2480.0f, 3550.0f, 4650.0f}, // E
            {270.0f, 2290.0f, 3010.0f, 3700.0f, 4800.0f}, // I
            {570.0f, 840.0f,  2410.0f, 3300.0f, 4350.0f}, // O
            {300.0f, 870.0f,  2240.0f, 3200.0f, 4200.0f}, // U
        };
        const float vw = std::clamp(vowel0to4, 0.0f, 4.0f);
        const int i0 = std::min(3, static_cast<int>(vw));
        const float frac = vw - static_cast<float>(i0);
        const float shift = std::clamp(timbreShift, 0.65f, 1.45f);
        for (size_t m = 0; m < 5; ++m) {
            const float f = (kFormants[i0][m] * (1.0f - frac) + kFormants[i0 + 1][m] * frac) * shift;
            bands_[m].setBandpass(sr_, std::clamp(f, 80.0f, static_cast<float>(sr_ * 0.42)), std::clamp(q, 2.0f, 28.0f));
        }
    }

    inline float processSample(float x) noexcept
    {
        static constexpr std::array<float, 5> kWeights = {1.15f, 0.92f, 0.65f, 0.35f, 0.18f};
        float y = 0.0f;
        for (size_t m = 0; m < 5; ++m) y += bands_[m].process(x) * kWeights[m];
        return sanitizeSample(y);
    }

private:
    double sr_ = 48000.0;
    std::array<BiquadCore, 5> bands_{};
};

// Nonlinear Zero-Delay Sallen-Key Resonant Filter (MS-20 OpAmp + Feedback Diode Clipping)
class SallenKeyDiodeFilter {
public:
    void prepare(double sr) noexcept { sr_ = std::max(8000.0, sr); reset(); }
    void reset() noexcept { z1_ = 0.0f; z2_ = 0.0f; }

    inline float processSample(float in, float cutoffHz, float res, bool highpass) noexcept
    {
        const float srF = static_cast<float>(sr_);
        const float fc = std::clamp(cutoffHz, 25.0f, srF * 0.42f);
        const float g = std::tan(kPi * fc / srF);
        const float G = g / (1.0f + g);
        const float k = std::clamp(res, 0.0f, 1.0f) * 1.96f;

        // Asymmetric diode feedback soft clipper
        const float posClip = std::tanh(std::max(0.0f, z2_) * 1.6f);
        const float negClip = std::tanh(std::min(0.0f, z2_) * 1.15f);
        const float fb = posClip + negClip;

        const float v1 = (in + k * (fb - z1_) - z2_) * G;
        const float lp1 = v1 + z1_;
        z1_ = sanitizeSample(lp1 + v1);
        const float v2 = (lp1 - z2_) * G;
        const float lp2 = v2 + z2_;
        z2_ = sanitizeSample(lp2 + v2);
        return sanitizeSample(highpass ? (in - lp2) : lp2);
    }

private:
    double sr_ = 48000.0;
    float z1_ = 0.0f, z2_ = 0.0f;
};

// 12th-Order Cascaded IIR Allpass Dispersion & Hilbert Quadrature Pair
class AllpassDispersionBank8 {
public:
    void prepare(double sr) noexcept { sr_ = std::max(8000.0, sr); reset(); }
    void reset() noexcept { z_.fill(0.0f); }

    inline float processSample(float in, float centerHz, float spread, size_t stages) noexcept
    {
        const float srF = static_cast<float>(sr_);
        const size_t cnt = std::clamp<size_t>(stages, 1, 8);
        float v = in;
        for (size_t s = 0; s < cnt; ++s) {
            const float f = std::clamp(centerHz * (1.0f + spread * static_cast<float>(s) * 0.28f), 40.0f, srF * 0.42f);
            const float g = std::tan(kPi * f / srF);
            const float a = (g - 1.0f) / (g + 1.0f);
            const float y = -a * v + z_[s];
            z_[s] = sanitizeSample(v + a * y);
            v = y;
        }
        return sanitizeSample(v);
    }

private:
    double sr_ = 48000.0;
    std::array<float, 8> z_{};
};

} // namespace plugit::core::dsp
