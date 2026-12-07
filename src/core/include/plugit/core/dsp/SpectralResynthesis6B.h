#pragma once
#include "plugit/core/dsp/DspMath.h"
#include "plugit/core/dsp/DynamicsAndTapeKernels.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace plugit::core::dsp {

// 1. Zero-alloc 16-Band Analog Vocoder Envelope Bank w/ Formant Shift & Unvoiced Sibilance Bypass
class VocoderEnvelopeBank16 {
public:
    static constexpr size_t kBands = 16;

    void prepare(double sampleRate) noexcept
    {
        sr_ = std::max(8000.0, sampleRate);
        static constexpr std::array<float, kBands> kBandCentersHz = {
            110.0f, 165.0f, 235.0f, 325.0f, 440.0f, 590.0f, 780.0f, 1020.0f,
            1340.0f, 1760.0f, 2300.0f, 3000.0f, 3900.0f, 5100.0f, 6700.0f, 8800.0f
        };
        for (size_t b = 0; b < kBands; ++b) {
            const float fc = kBandCentersHz[b];
            modBp_[b].setBandpass(sr_, fc, 4.8f);
            carBp_[b].setBandpass(sr_, fc, 4.8f);
        }
        reset();
    }

    void reset() noexcept
    {
        for (size_t b = 0; b < kBands; ++b) {
            modBp_[b].reset();
            carBp_[b].reset();
        }
        envelopes_.fill(0.0f);
        prevMod_ = 0.0f;
    }

    float processSample(float modulator, float carrier, float attackMs, float releaseMs,
                        float formantShiftBands, float sibilanceAmt) noexcept
    {
        const float srF = static_cast<float>(sr_);
        const float attCoef = std::exp(-1.0f / std::max(1.0f, srF * std::clamp(attackMs, 0.5f, 80.0f) * 0.001f));
        const float relCoef = std::exp(-1.0f / std::max(1.0f, srF * std::clamp(releaseMs, 5.0f, 600.0f) * 0.001f));

        for (size_t b = 0; b < kBands; ++b) {
            const float m = std::abs(modBp_[b].process(modulator));
            const float c = (m > envelopes_[b]) ? attCoef : relCoef;
            envelopes_[b] = m + c * (envelopes_[b] - m);
        }

        const float shift = std::clamp(formantShiftBands, -6.0f, 6.0f);
        float vocSum = 0.0f;
        for (size_t b = 0; b < kBands; ++b) {
            const float srcBandF = static_cast<float>(b) - shift;
            const int b0 = std::clamp(static_cast<int>(std::floor(srcBandF)), 0, static_cast<int>(kBands - 1));
            const int b1 = std::clamp(b0 + 1, 0, static_cast<int>(kBands - 1));
            const float frac = std::clamp(srcBandF - std::floor(srcBandF), 0.0f, 1.0f);
            const float envVal = envelopes_[static_cast<size_t>(b0)] * (1.0f - frac)
                               + envelopes_[static_cast<size_t>(b1)] * frac;
            const float carBand = carBp_[b].process(carrier);
            vocSum += carBand * envVal * 2.8f;
        }

        const float hpSibilance = modulator - prevMod_;
        prevMod_ = modulator;
        return sanitizeSample(vocSum * 0.35f + hpSibilance * std::clamp(sibilanceAmt, 0.0f, 1.0f) * 0.45f);
    }

    [[nodiscard]] float bandLevel(size_t b) const noexcept { return envelopes_[b % kBands]; }

private:
    double sr_ = 48000.0;
    std::array<BiquadCore, kBands> modBp_{};
    std::array<BiquadCore, kBands> carBp_{};
    std::array<float, kBands> envelopes_{};
    float prevMod_ = 0.0f;
};

// 2. Zero-alloc 64-Partial Nyquist-Safe Additive Harmonic Synthesizer
class AdditiveHarmonicTable64 {
public:
    static constexpr size_t kHarmonics = 64;

    void prepare(double sampleRate) noexcept
    {
        sr_ = std::max(8000.0, sampleRate);
        reset();
    }

    void reset() noexcept
    {
        basePhase_ = 0.0;
    }

    float processSample(float fundamentalHz, float tiltDbPerOct, float evenOddBalance,
                        float inharmonicity, float combNotchRate) noexcept
    {
        const float f0 = std::clamp(fundamentalHz, 12.0f, 12000.0f);
        basePhase_ += static_cast<double>(f0) / sr_;
        if (basePhase_ >= 1.0) basePhase_ -= std::floor(basePhase_);

        const float nyquist = static_cast<float>(sr_) * 0.44f;
        const float inh = std::clamp(inharmonicity, 0.0f, 0.015f);
        const float eo = std::clamp(evenOddBalance, -1.0f, 1.0f);
        const float comb = std::clamp(combNotchRate, 0.0f, 4.0f);

        float sum = 0.0f;
        float normAcc = 0.0f;
        for (size_t h = 1; h <= kHarmonics; ++h) {
            const float hf = static_cast<float>(h);
            const float stretch = hf * std::sqrt(1.0f + inh * hf * hf);
            if (f0 * stretch >= nyquist)
                break;

            const float oct = std::log2(hf);
            float amp = std::pow(2.0f, (tiltDbPerOct / 6.0206f) * oct) / std::sqrt(hf);
            if ((h & 1u) == 0u) amp *= (1.0f + eo * 0.85f);
            else amp *= (1.0f - eo * 0.5f);
            if (comb > 0.01f)
                amp *= 0.5f + 0.5f * std::cos(hf * comb * 1.5707963f);

            const double p = basePhase_ * static_cast<double>(stretch);
            const float wrapped = static_cast<float>(p - std::floor(p));
            sum += std::sin(wrapped * kTwoPi) * amp;
            normAcc += std::abs(amp);
        }

        const float scale = (normAcc > 1.0f) ? (1.0f / std::sqrt(normAcc)) : 1.0f;
        return sanitizeSample(sum * scale * 0.65f);
    }

private:
    double sr_ = 48000.0;
    double basePhase_ = 0.0;
};

// 3. Zero-alloc 8-Track Polymetric Euclidean & Micro-Swing Clock Engine
class PolyrhythmClockEngine8 {
public:
    static constexpr size_t kTracks = 8;

    struct TrackConfig {
        uint8_t steps = 16;
        uint8_t pulses = 4;
        uint8_t rotation = 0;
        float swing = 0.0f;
        float probability = 1.0f;
    };

    void prepare(double sampleRate) noexcept
    {
        sr_ = std::max(8000.0, sampleRate);
        reset();
    }

    void reset() noexcept
    {
        sampleCounter_ = 0;
        stepIdx_.fill(0);
        swingDelaySamples_.fill(0);
        rng_ = 0x51A9F321u;
    }

    void setTrack(size_t idx, TrackConfig cfg) noexcept
    {
        if (idx >= kTracks) return;
        cfg.steps = static_cast<uint8_t>(std::clamp<int>(cfg.steps, 1, 64));
        cfg.pulses = static_cast<uint8_t>(std::clamp<int>(cfg.pulses, 0, cfg.steps));
        cfg.swing = std::clamp(cfg.swing, 0.0f, 0.45f);
        cfg.probability = std::clamp(cfg.probability, 0.0f, 1.0f);
        tracks_[idx] = cfg;
    }

    // Returns an 8-bit trigger bitmask for the current audio sample.
    uint8_t stepSample(double bpm) noexcept
    {
        const double safeBpm = std::clamp(bpm, 30.0, 300.0);
        const uint64_t samplesPer16th = std::max<uint64_t>(
            64, static_cast<uint64_t>(std::llround((sr_ * 60.0) / (safeBpm * 4.0))));

        uint8_t trigMask = 0;
        for (size_t t = 0; t < kTracks; ++t) {
            const auto& cfg = tracks_[t];
            if (swingDelaySamples_[t] > 0) {
                --swingDelaySamples_[t];
                if (swingDelaySamples_[t] == 0 && checkEuclideanFire(t))
                    trigMask |= static_cast<uint8_t>(1u << t);
            }
            if ((sampleCounter_ % samplesPer16th) == 0) {
                const uint32_t curStep = stepIdx_[t];
                stepIdx_[t] = (curStep + 1u) % cfg.steps;
                const bool isOffbeat = (curStep & 1u) != 0u;
                const uint64_t delaySmp = isOffbeat
                    ? static_cast<uint64_t>(static_cast<double>(samplesPer16th) * cfg.swing)
                    : 0ull;
                if (delaySmp == 0) {
                    if (isEuclideanActive(cfg, curStep) && rollProb(cfg.probability))
                        trigMask |= static_cast<uint8_t>(1u << t);
                } else if (isEuclideanActive(cfg, curStep)) {
                    swingDelaySamples_[t] = delaySmp;
                }
            }
        }
        ++sampleCounter_;
        return trigMask;
    }

private:
    static bool isEuclideanActive(const TrackConfig& cfg, uint32_t step) noexcept
    {
        if (cfg.pulses == 0) return false;
        if (cfg.pulses >= cfg.steps) return true;
        const uint32_t rot = (step + cfg.steps - (cfg.rotation % cfg.steps)) % cfg.steps;
        return ((rot * cfg.pulses) % cfg.steps) < cfg.pulses;
    }

    bool rollProb(float prob) noexcept
    {
        if (prob >= 0.999f) return true;
        rng_ = rng_ * 1664525u + 1013904223u;
        const float r01 = static_cast<float>(rng_ >> 8) / 16777216.0f;
        return r01 <= prob;
    }

    bool checkEuclideanFire(size_t t) noexcept
    {
        return rollProb(tracks_[t].probability);
    }

    double sr_ = 48000.0;
    uint64_t sampleCounter_ = 0;
    std::array<TrackConfig, kTracks> tracks_{};
    std::array<uint32_t, kTracks> stepIdx_{};
    std::array<uint64_t, kTracks> swingDelaySamples_{};
    uint32_t rng_ = 0x51A9F321u;
};

} // namespace plugit::core::dsp
