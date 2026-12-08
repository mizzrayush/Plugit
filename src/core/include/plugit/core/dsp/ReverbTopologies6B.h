#pragma once
#include "plugit/core/CoreVersion.h"
#include "plugit/core/dsp/DelayLine.h"
#include "plugit/core/dsp/DspMath.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace plugit::core::dsp {

// Dual overlapping crossfaded pitch-shifter line for feedback shimmer reverbs (+12st / +7st)
class ShimmerPitchGrainLine {
public:
    static constexpr size_t kBufSize = 4096;

    void reset() noexcept
    {
        buf_.fill(0.0f);
        wr_ = 0;
        phA_ = 0.0f;
        phB_ = 0.5f;
    }

    inline float processSample(float in, float pitchRatio = 2.0f) noexcept
    {
        buf_[wr_] = sanitizeSample(in);
        const float grainLen = 1024.0f;
        const float inc = (std::max(0.5f, pitchRatio) - 1.0f) / grainLen;

        auto wrap01 = [](float p) noexcept {
            while (p >= 1.0f) p -= 1.0f;
            while (p < 0.0f) p += 1.0f;
            return p;
        };
        phA_ = wrap01(phA_ - inc);
        phB_ = wrap01(phB_ - inc);

        auto readAt = [&](float delaySmp) noexcept {
            const float fpos = static_cast<float>(wr_ + kBufSize) - std::clamp(delaySmp, 1.0f, grainLen * 2.0f);
            const size_t i0 = static_cast<size_t>(fpos) % kBufSize;
            const size_t i1 = (i0 + 1) % kBufSize;
            const float frac = fpos - std::floor(fpos);
            return buf_[i0] * (1.0f - frac) + buf_[i1] * frac;
        };

        const float wA = 0.5f - 0.5f * std::cos(kTwoPi * phA_);
        const float wB = 0.5f - 0.5f * std::cos(kTwoPi * phB_);
        const float y = readAt(phA_ * grainLen + 4.0f) * wA + readAt(phB_ * grainLen + 4.0f) * wB;
        wr_ = (wr_ + 1) % kBufSize;
        return sanitizeSample(y);
    }

private:
    std::array<float, kBufSize> buf_{};
    size_t wr_ = 0;
    float phA_ = 0.0f, phB_ = 0.5f;
};

// 16-tap image-source room early reflections w/ stereo Haas spread & air absorption
class EarlyReflectionRoom16 {
public:
    void prepare(double sr) noexcept
    {
        sr_ = std::max(8000.0, sr);
        lineL_.prepare(16384);
        lineR_.prepare(16384);
        reset();
    }

    void reset() noexcept
    {
        lineL_.reset();
        lineR_.reset();
        airL_ = 0.0f;
        airR_ = 0.0f;
    }

    inline void processSample(float inL, float inR, float size, float width, float damp,
                              float& outL, float& outR) noexcept
    {
        static constexpr std::array<float, 16> kTapMsL = {
            3.1f, 5.7f, 8.3f, 11.9f, 15.1f, 18.7f, 22.9f, 27.1f,
            31.7f, 36.1f, 41.3f, 46.7f, 52.3f, 58.1f, 64.9f, 71.3f
        };
        static constexpr std::array<float, 16> kTapMsR = {
            3.7f, 6.2f, 9.1f, 12.7f, 16.3f, 19.9f, 24.1f, 28.9f,
            33.1f, 38.3f, 43.1f, 48.7f, 54.1f, 60.7f, 66.7f, 73.9f
        };

        const float srF = static_cast<float>(sr_);
        const float scale = std::clamp(size, 0.1f, 2.0f);
        lineL_.push(sanitizeSample(inL));
        lineR_.push(sanitizeSample(inR));

        float sumL = 0.0f, sumR = 0.0f;
        for (size_t k = 0; k < 16; ++k) {
            const float att = (1.0f - static_cast<float>(k) * 0.048f) * 0.14f;
            const float sign = (k & 1u) ? -1.0f : 1.0f;
            sumL += lineL_.readLinear(std::clamp(kTapMsL[k] * scale * 0.001f * srF, 2.0f, 16000.0f)) * att * sign;
            sumR += lineR_.readLinear(std::clamp(kTapMsR[k] * scale * 0.001f * srF, 2.0f, 16000.0f)) * att * (-sign);
        }

        const float d = std::clamp(damp, 0.0f, 0.92f);
        airL_ = sumL * (1.0f - d) + airL_ * d;
        airR_ = sumR * (1.0f - d) + airR_ * d;
        const float mid = 0.5f * (airL_ + airR_);
        const float side = 0.5f * (airL_ - airR_) * std::clamp(width, 0.0f, 1.5f);
        outL = sanitizeSample(mid + side);
        outR = sanitizeSample(mid - side);
    }

private:
    double sr_ = 48000.0;
    DelayLine lineL_, lineR_;
    float airL_ = 0.0f, airR_ = 0.0f;
};

// 12-stage cascaded Schroeder allpass dispersion tank modeling vintage metallic spring chirp
class SpringDispersionBank {
public:
    void prepare(double sr) noexcept
    {
        sr_ = std::max(8000.0, sr);
        for (auto& ap : dispLines_) ap.prepare(512);
        tankL_.prepare(8192);
        tankR_.prepare(8192);
        reset();
    }

    void reset() noexcept
    {
        for (auto& ap : dispLines_) ap.reset();
        tankL_.reset();
        tankR_.reset();
        lpL_ = 0.0f;
        lpR_ = 0.0f;
    }

    inline void processSample(float inL, float inR, float tension, float decay, float damp,
                              float& outL, float& outR) noexcept
    {
        static constexpr std::array<float, 12> kApDelays = {
            19.0f, 23.0f, 29.0f, 31.0f, 37.0f, 41.0f, 43.0f, 47.0f, 53.0f, 59.0f, 61.0f, 67.0f
        };
        const float srScale = static_cast<float>(sr_ / 48000.0);
        const float gAp = 0.58f;
        float disp = 0.5f * (inL + inR);
        for (size_t s = 0; s < 12; ++s) {
            const float dSmp = std::clamp(kApDelays[s] * srScale * (0.7f + tension * 0.6f), 4.0f, 480.0f);
            const float dOut = dispLines_[s].readLinear(dSmp);
            const float v = disp - gAp * dOut;
            dispLines_[s].push(sanitizeSample(v));
            disp = dOut + gAp * v;
        }

        const float tankMsL = (29.0f + tension * 24.0f) * 0.001f * static_cast<float>(sr_);
        const float tankMsR = (37.0f + tension * 26.0f) * 0.001f * static_cast<float>(sr_);
        const float rL = tankL_.readLinear(std::clamp(tankMsL, 8.0f, 7800.0f));
        const float rR = tankR_.readLinear(std::clamp(tankMsR, 8.0f, 7800.0f));
        const float d = std::clamp(damp, 0.0f, 0.9f);
        lpL_ = rL * (1.0f - d) + lpL_ * d;
        lpR_ = rR * (1.0f - d) + lpR_ * d;

        const float fb = std::clamp(decay, 0.1f, 0.92f);
        tankL_.push(sanitizeSample(disp * 0.45f + lpR_ * fb));
        tankR_.push(sanitizeSample(disp * 0.45f + lpL_ * fb));
        outL = sanitizeSample(lpL_);
        outR = sanitizeSample(lpR_);
    }

private:
    double sr_ = 48000.0;
    std::array<DelayLine, 12> dispLines_{};
    DelayLine tankL_, tankR_;
    float lpL_ = 0.0f, lpR_ = 0.0f;
};

// 8-Line Orthogonal Hadamard FDN Concert & EMT Plate Tank w/ 4-stage Input Diffuser + LF/HF Damping
class HadamardFdn8Tank {
public:
    void prepare(double sr) noexcept
    {
        sr_ = std::max(8000.0, sr);
        for (auto& d : diff_) d.prepare(2048);
        for (auto& l : lines_) l.prepare(16384);
        shimmer_.reset();
        reset();
    }

    void reset() noexcept
    {
        for (auto& d : diff_) d.reset();
        for (auto& l : lines_) l.reset();
        lp_.fill(0.0f);
        hp_.fill(0.0f);
        modPhase_ = 0.0f;
        shimmer_.reset();
    }

    inline void processSample(float inL, float inR, float size, float decay, float damp,
                              float modDepth, float shimmerAmt, bool plateMode,
                              float& outL, float& outR) noexcept
    {
        static constexpr std::array<float, 4> kDiffMs = {4.3f, 7.1f, 11.3f, 15.7f};
        static constexpr std::array<float, 8> kBaseMs = {
            19.3f, 23.7f, 29.1f, 35.9f, 41.3f, 47.7f, 53.9f, 61.1f
        };
        const float srF = static_cast<float>(sr_);
        float x = 0.5f * (inL + inR);
        for (size_t s = 0; s < 4; ++s) {
            const float dOut = diff_[s].readLinear(std::clamp(kDiffMs[s] * 0.001f * srF, 4.0f, 1900.0f));
            const float g = plateMode ? 0.68f : 0.58f;
            const float v = x - g * dOut;
            diff_[s].push(sanitizeSample(v));
            x = dOut + g * v;
        }

        modPhase_ += kTwoPi * (plateMode ? 0.95f : 0.65f) / srF;
        if (modPhase_ > kTwoPi) modPhase_ -= kTwoPi;

        const float scaleMs = plateMode ? (size * 0.62f + 0.25f) : (size * 1.18f + 0.22f);
        const float dCoeff = std::clamp(damp, 0.0f, 0.92f);
        std::array<float, 8> taps{};
        for (size_t k = 0; k < 8; ++k) {
            const float mod = std::sin(modPhase_ + static_cast<float>(k) * 0.785398f) * (modDepth * 16.0f);
            const float delSmp = std::clamp(kBaseMs[k] * scaleMs * 0.001f * srF + mod, 16.0f, 15800.0f);
            const float raw = lines_[k].readInterpolated(delSmp);
            lp_[k] = raw * (1.0f - dCoeff) + lp_[k] * dCoeff;
            hp_[k] = hp_[k] * 0.996f + lp_[k] * 0.004f; // gentle subsonic LF trim inside loop
            taps[k] = lp_[k] - hp_[k] * 0.25f;
        }

        // Fast 8-point normalized orthogonal Hadamard butterfly
        std::array<float, 8> h = taps;
        for (size_t step = 1; step < 8; step <<= 1) {
            for (size_t base = 0; base < 8; base += step * 2) {
                for (size_t j = 0; j < step; ++j) {
                    const float a = h[base + j];
                    const float b = h[base + j + step];
                    h[base + j] = (a + b) * 0.70710678f;
                    h[base + j + step] = (a - b) * 0.70710678f;
                }
            }
        }

        const float sh = (shimmerAmt > 0.01f)
            ? shimmer_.processSample(0.5f * (h[0] - h[3]), 2.0f) * shimmerAmt * 0.20f
            : 0.0f;

        const float fb = std::clamp(decay, 0.05f, 0.96f) * (shimmerAmt > 0.01f ? 0.86f : 0.94f);
        for (size_t k = 0; k < 8; ++k) {
            const float chIn = (k & 1u) ? inR : inL;
            // Distribute shimmer in an alternating Walsh basis so it never pumps coherent DC/mode-0 blowup
            const float shSpread = (k & 1u) ? -sh : sh;
            const float feed = x * 0.22f + chIn * 0.16f + h[k] * fb + shSpread;
            lines_[k].push(sanitizeSample(feed));
        }

        outL = sanitizeSample(0.28f * (taps[0] + taps[2] - taps[4] + taps[6]));
        outR = sanitizeSample(0.28f * (taps[1] - taps[3] + taps[5] + taps[7]));
    }

private:
    double sr_ = 48000.0;
    std::array<DelayLine, 4> diff_{};
    std::array<DelayLine, 8> lines_{};
    std::array<float, 8> lp_{};
    std::array<float, 8> hp_{};
    float modPhase_ = 0.0f;
    ShimmerPitchGrainLine shimmer_;
};

} // namespace plugit::core::dsp
