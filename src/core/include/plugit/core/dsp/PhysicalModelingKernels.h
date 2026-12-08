#pragma once
#include "plugit/core/CoreVersion.h"
#include "plugit/core/dsp/DelayLine.h"
#include "plugit/core/dsp/DspMath.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace plugit::core::dsp {

// 1. Physical Waveguide Plucked String Kernel w/ Thiran Allpass Fractional Tuning + Bridge Loss + Sympathetic Coupling
class WaveguideStringKernel {
public:
    void prepare(double sr) noexcept
    {
        sr_ = std::max(8000.0, sr);
        line_.prepare(8192);
        sympLine_.prepare(8192);
        reset();
    }

    void reset() noexcept
    {
        line_.reset();
        sympLine_.reset();
        bridgeLp_ = 0.0f;
        thiranState_ = 0.0f;
        prevRaw_ = 0.0f;
        sympLp_ = 0.0f;
        excSamplesLeft_ = 0;
    }

    void pluck(float energy = 0.85f) noexcept
    {
        excSamplesLeft_ = 56;
        excAmp_ = std::clamp(energy, 0.05f, 1.5f);
    }

    inline float processSample(float freqHz, float damp, float decay, float pickPos, float sympMix) noexcept
    {
        float exc = 0.0f;
        if (excSamplesLeft_ > 0) {
            --excSamplesLeft_;
            rng_ = rng_ * 1664525u + 1013904223u;
            const float white = (static_cast<float>(rng_ >> 9) / 8388608.0f) - 1.0f;
            const float env = static_cast<float>(excSamplesLeft_) / 56.0f;
            exc = white * excAmp_ * env;
        }

        const float srF = static_cast<float>(sr_);
        const float safeFreq = std::clamp(freqHz, 27.5f, srF * 0.35f);
        const float totalDelay = std::clamp(srF / safeFreq, 4.0f, 8000.0f);
        const float intDelay = std::floor(totalDelay - 0.5f);
        const float frac = std::clamp(totalDelay - intDelay, 0.15f, 1.5f);
        const float thiranCoeff = (1.0f - frac) / (1.0f + frac);

        const float raw = line_.readLinear(intDelay);
        const float allpassed = thiranCoeff * (raw - thiranState_) + prevRaw_;
        prevRaw_ = raw;
        thiranState_ = sanitizeSample(allpassed);

        const float pickTap = line_.readLinear(std::max(2.0f, totalDelay * std::clamp(pickPos, 0.05f, 0.5f)));
        const float combMix = allpassed * 0.78f - pickTap * 0.22f;

        const float d = std::clamp(damp, 0.05f, 0.94f);
        bridgeLp_ = combMix * (1.0f - d) + bridgeLp_ * d;

        // Sympathetic harmonic octave string coupling
        const float symp = sympLine_.readLinear(std::max(3.0f, totalDelay * 0.5f));
        sympLp_ = symp * 0.35f + sympLp_ * 0.65f;
        sympLine_.push(sanitizeSample(bridgeLp_ * sympMix * 0.25f + sympLp_ * 0.985f));

        const float nextSample = sanitizeSample(exc + bridgeLp_ * std::clamp(decay, 0.90f, 0.9996f));
        line_.push(nextSample);
        return sanitizeSample(bridgeLp_ + sympLp_ * sympMix);
    }

private:
    double sr_ = 48000.0;
    DelayLine line_, sympLine_;
    float bridgeLp_ = 0.0f, sympLp_ = 0.0f, thiranState_ = 0.0f, prevRaw_ = 0.0f, excAmp_ = 0.85f;
    int excSamplesLeft_ = 0;
    uint32_t rng_ = 884422u;
};

// 2. 12-Mode Coupled Resonator Bank (Marimba / Vibraphone / Bell / Membrane acoustic geometries)
class ModalResonatorBank12 {
public:
    static constexpr size_t kModes = 12;

    enum class Geometry : uint8_t { Marimba = 0, Vibraphone = 1, Bell = 2, Membrane = 3 };

    void prepare(double sr) noexcept { sr_ = std::max(8000.0, sr); reset(); }
    void reset() noexcept { cosS_.fill(0.0f); sinS_.fill(0.0f); }

    void excite(float strikePos, float hardness) noexcept
    {
        const float pos = std::clamp(strikePos, 0.05f, 0.95f);
        for (size_t m = 0; m < kModes; ++m) {
            const float spatial = std::sin(kPi * static_cast<float>(m + 1) * pos);
            const float hfRoll = std::exp(-static_cast<float>(m) * (1.1f - std::clamp(hardness, 0.05f, 1.0f)) * 0.45f);
            cosS_[m] += spatial * hfRoll * 0.32f;
        }
    }

    inline float processSample(float baseHz, float decaySec, float inharmonicity, Geometry geom) noexcept
    {
        static constexpr float kGeomRatios[4][kModes] = {
            {1.0f, 2.756f, 5.404f, 8.93f, 13.34f, 18.6f, 24.8f, 31.8f, 39.7f, 48.5f, 58.2f, 68.7f}, // Marimba bar
            {1.0f, 3.98f, 9.01f, 15.6f, 23.2f, 31.9f, 41.5f, 52.0f, 63.4f, 75.7f, 89.0f, 103.0f},  // Vibraphone
            {1.0f, 2.0f, 2.40f, 3.0f, 4.0f, 4.82f, 5.95f, 6.91f, 8.0f, 9.21f, 10.45f, 11.8f},       // Bell
            {1.0f, 1.594f, 2.136f, 2.296f, 2.653f, 2.918f, 3.156f, 3.501f, 3.88f, 4.21f, 4.75f, 5.18f} // Membrane
        };
        const size_t gIdx = static_cast<size_t>(std::min<int>(static_cast<int>(geom), 3));
        const float srF = static_cast<float>(sr_);
        const float safeDecay = std::max(0.05f, decaySec);

        float sum = 0.0f;
        for (size_t m = 0; m < kModes; ++m) {
            const float r = 1.0f + (kGeomRatios[gIdx][m] - 1.0f) * std::clamp(inharmonicity, 0.0f, 1.5f);
            const float f = std::min(srF * 0.43f, std::max(24.0f, baseHz * r));
            const float w = kTwoPi * f / srF;
            const float damp = std::exp(-static_cast<float>(m + 1) * 0.48f / (safeDecay * srF * 0.35f));
            const float c = std::cos(w) * damp;
            const float s = std::sin(w) * damp;
            const float nextC = cosS_[m] * c - sinS_[m] * s;
            const float nextS = cosS_[m] * s + sinS_[m] * c;
            cosS_[m] = sanitizeSample(nextC);
            sinS_[m] = sanitizeSample(nextS);
            sum += sinS_[m] / (1.0f + static_cast<float>(m) * 0.25f);
        }
        return sanitizeSample(sum * 0.55f);
    }

private:
    double sr_ = 48000.0;
    std::array<float, kModes> cosS_{}, sinS_{};
};

// 3. 4-Operator DX FM Engine with 8 Classic Algorithms & Per-Operator Envelopes
class Dx4OpEngine {
public:
    void prepare(double sr) noexcept { sr_ = std::max(8000.0, sr); reset(); }
    void reset() noexcept { phases_.fill(0.0); envs_.fill(0.0f); fbPrev_ = 0.0f; }

    inline float processSample(float baseHz, float gate, int algo, float index, float feedback,
                               float ratio2, float ratio3, float ratio4, float opDecayMs) noexcept
    {
        const float srF = static_cast<float>(sr_);
        const float ratios[4] = {1.0f, ratio2, ratio3, ratio4};
        for (size_t op = 0; op < 4; ++op) {
            const float decayScale = 1.0f / (1.0f + static_cast<float>(op) * 0.65f);
            const float relC = std::exp(-1.0f / std::max(1.0f, srF * std::max(10.0f, opDecayMs * decayScale) * 0.001f));
            envs_[op] = (gate > 0.5f) ? (1.0f * 0.03f + envs_[op] * 0.97f) : (envs_[op] * relC);
            phases_[op] += static_cast<double>(std::min(srF * 0.45f, baseHz * ratios[op])) / sr_;
            if (phases_[op] >= 1.0) phases_[op] -= std::floor(phases_[op]);
        }

        const float idx = std::clamp(index, 0.0f, 12.0f);
        const float op4 = std::sin(static_cast<float>(phases_[3]) * kTwoPi + fbPrev_ * std::clamp(feedback, 0.0f, 1.8f)) * envs_[3];
        fbPrev_ = op4;
        auto osc = [&](size_t op, float pm) noexcept -> float {
            return std::sin(static_cast<float>(phases_[op]) * kTwoPi + pm) * envs_[op];
        };

        float out = 0.0f;
        switch (std::clamp(algo, 0, 7)) {
        case 0: // 4->3->2->1
            out = osc(0, osc(1, osc(2, op4 * idx) * idx) * idx);
            break;
        case 1: // (3+4)->2->1
            out = osc(0, osc(1, (osc(2, 0.0f) + op4) * idx * 0.65f) * idx);
            break;
        case 2: // (4->3)->1 + (2->1)
            out = osc(0, (osc(2, op4 * idx) + osc(1, 0.0f)) * idx * 0.6f);
            break;
        case 3: // 2->1 + 4->3 (dual 2-op stacks)
            out = 0.5f * (osc(0, osc(1, 0.0f) * idx) + osc(2, op4 * idx));
            break;
        case 4: // 4->(1+2+3) shared carrier
            out = (osc(0, op4 * idx) + osc(1, op4 * idx) + osc(2, op4 * idx)) * 0.38f;
            break;
        case 5: // 4->3->2 + 1 carrier
            out = 0.5f * (osc(0, 0.0f) + osc(1, osc(2, op4 * idx) * idx));
            break;
        case 6: // 4->3 + 2 + 1
            out = 0.35f * (osc(0, 0.0f) + osc(1, 0.0f) + osc(2, op4 * idx));
            break;
        default: // 4 parallel carriers (additive organ-FM)
            out = 0.25f * (osc(0, 0.0f) + osc(1, 0.0f) + osc(2, 0.0f) + op4);
            break;
        }
        return sanitizeSample(out * 0.65f);
    }

private:
    double sr_ = 48000.0;
    std::array<double, 4> phases_{};
    std::array<float, 4> envs_{};
    float fbPrev_ = 0.0f;
};

// 4. Cumulative Mean Normalized YIN Fundamental Pitch Tracker (zero audio-thread allocs)
class YinPitchTracker {
public:
    static constexpr size_t kWindow = 512;
    static constexpr size_t kHalf = kWindow / 2;

    void prepare(double sr) noexcept { sr_ = std::max(8000.0, sr); reset(); }
    void reset() noexcept
    {
        ring_.fill(0.0f);
        diff_.fill(0.0f);
        wr_ = 0;
        hop_ = 0;
        lastHz_ = 261.625565f;
        lastConfidence_ = 0.0f;
    }

    inline void pushSample(float x) noexcept
    {
        ring_[wr_] = x;
        wr_ = (wr_ + 1) % kWindow;
        if (++hop_ >= 64) {
            hop_ = 0;
            computeYin();
        }
    }

    [[nodiscard]] float frequencyHz() const noexcept { return lastHz_; }
    [[nodiscard]] float pitchCvOct() const noexcept { return std::log2(std::max(20.0f, lastHz_) / 261.625565f); }
    [[nodiscard]] float confidence() const noexcept { return lastConfidence_; }

private:
    void computeYin() noexcept
    {
        float rms = 0.0f;
        for (size_t i = 0; i < kHalf; ++i) {
            const float s = ring_[(wr_ + i) % kWindow];
            rms += s * s;
        }
        if (rms < 1.0e-5f) {
            lastConfidence_ = 0.0f;
            return;
        }

        diff_[0] = 1.0f;
        double runningSum = 0.0;
        for (size_t tau = 1; tau < kHalf; ++tau) {
            double d = 0.0;
            for (size_t j = 0; j < kHalf; ++j) {
                const float delta = ring_[(wr_ + j) % kWindow] - ring_[(wr_ + j + tau) % kWindow];
                d += static_cast<double>(delta * delta);
            }
            runningSum += d;
            diff_[tau] = (runningSum > 1.0e-12) ? static_cast<float>(d * static_cast<double>(tau) / runningSum) : 1.0f;
        }

        const size_t minTau = std::max<size_t>(16, static_cast<size_t>(sr_ / 1500.0));
        const size_t maxTau = std::min<size_t>(kHalf - 2, static_cast<size_t>(sr_ / 55.0));
        size_t bestTau = minTau;
        float bestVal = 1.0f;
        for (size_t tau = minTau; tau < maxTau; ++tau) {
            if (diff_[tau] < 0.18f) {
                while (tau + 1 < maxTau && diff_[tau + 1] < diff_[tau])
                    ++tau;
                bestTau = tau;
                bestVal = diff_[tau];
                break;
            }
            if (diff_[tau] < bestVal) {
                bestVal = diff_[tau];
                bestTau = tau;
            }
        }

        float refinedTau = static_cast<float>(bestTau);
        if (bestTau > 1 && bestTau + 1 < kHalf) {
            const float s0 = diff_[bestTau - 1], s1 = diff_[bestTau], s2 = diff_[bestTau + 1];
            const float denom = 2.0f * (2.0f * s1 - s2 - s0);
            if (std::abs(denom) > 1.0e-5f)
                refinedTau += std::clamp((s0 - s2) / denom, -0.5f, 0.5f);
        }

        lastHz_ = std::clamp(static_cast<float>(sr_ / std::max(8.0, static_cast<double>(refinedTau))), 25.0f, 4000.0f);
        lastConfidence_ = std::clamp(1.0f - bestVal, 0.0f, 1.0f);
    }

    double sr_ = 48000.0;
    std::array<float, kWindow> ring_{};
    std::array<float, kHalf> diff_{};
    size_t wr_ = 0;
    int hop_ = 0;
    float lastHz_ = 261.625565f;
    float lastConfidence_ = 0.0f;
};

} // namespace plugit::core::dsp
