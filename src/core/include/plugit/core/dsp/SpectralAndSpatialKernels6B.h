#pragma once
#include "plugit/core/CoreVersion.h"
#include "plugit/core/dsp/DelayLine.h"
#include "plugit/core/dsp/DspMath.h"
#include "plugit/core/dsp/SpectralDspKernels.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace plugit::core::dsp {

// 1. 12th-Order Matched IIR Allpass 90-Degree Hilbert Quadrature Network + Complex SSB Frequency Shifter
class HilbertFrequencyShifter {
public:
    void prepare(double sr) noexcept
    {
        sr_ = std::max(8000.0, sr);
        reset();
    }

    void reset() noexcept
    {
        apA1_.fill(0.0f);
        apA2_.fill(0.0f);
        apB1_.fill(0.0f);
        apB2_.fill(0.0f);
        prevIn_ = 0.0f;
        phase_ = 0.0f;
        lastFb_ = 0.0f;
        dcLp_ = 0.0f;
        envSq_ = 0.0f;
    }

    inline void processSample(float x, float shiftHz, float feedback, float& outUp, float& outDown) noexcept
    {
        // Classic Olli Niemitalo 2-path 4th+4th-section allpass quadrature pair coefficients
        static constexpr std::array<float, 4> kCoeffA = {0.6923878f, 0.9360654322959f, 0.9882295226860f, 0.9987488452737f};
        static constexpr std::array<float, 4> kCoeffB = {0.4021921162426f, 0.8561710882420f, 0.9722909545651f, 0.9952884791278f};

        const float cleanX = sanitizeSample(x);
        envSq_ = envSq_ * 0.998f + cleanX * cleanX * 0.002f;
        // Soft -62 dB ambient floor gate prevents laptop mic/line noise from building feedback rings when idle
        const float activeGate = std::clamp((envSq_ - 6.0e-7f) * 2.0e5f, 0.0f, 1.0f);
        const float sig = sanitizeSample(cleanX * activeGate + lastFb_ * std::clamp(feedback, -0.72f, 0.72f) * (0.25f + 0.75f * activeGate));
        float iPath = sig;
        for (size_t s = 0; s < 4; ++s) {
            const float a = kCoeffA[s] * kCoeffA[s];
            const float tmp = iPath - a * apA2_[s];
            const float y = a * tmp + apA1_[s];
            apA1_[s] = apA2_[s];
            apA2_[s] = sanitizeSample(tmp);
            iPath = y;
        }

        // 1-sample delay aligns Path B precisely in 90-degree phase quadrature with Path A
        float qPath = prevIn_;
        prevIn_ = sig;
        for (size_t s = 0; s < 4; ++s) {
            const float a = kCoeffB[s] * kCoeffB[s];
            const float tmp = qPath - a * apB2_[s];
            const float y = a * tmp + apB1_[s];
            apB1_[s] = apB2_[s];
            apB2_[s] = sanitizeSample(tmp);
            qPath = y;
        }

        const float srF = static_cast<float>(sr_);
        phase_ += kTwoPi * std::clamp(shiftHz, -2000.0f, 2000.0f) / srF;
        if (phase_ >= kTwoPi) phase_ -= kTwoPi;
        if (phase_ < 0.0f) phase_ += kTwoPi;

        const float c = std::cos(phase_);
        const float s = std::sin(phase_);
        // Attenuate by 1/sqrt(2) across quadrature sum and softly limit + DC-block feedback
        constexpr float kQuadGain = 0.70710678f;
        outUp = sanitizeAudio(std::tanh((iPath * c - qPath * s) * kQuadGain));
        outDown = sanitizeAudio(std::tanh((iPath * c + qPath * s) * kQuadGain));
        dcLp_ = dcLp_ * 0.997f + outUp * 0.003f;
        lastFb_ = sanitizeSample((outUp - dcLp_) * 0.78f);
    }

private:
    double sr_ = 48000.0;
    std::array<float, 4> apA1_{}, apA2_{}, apB1_{}, apB2_{};
    float prevIn_ = 0.0f, phase_ = 0.0f, lastFb_ = 0.0f, dcLp_ = 0.0f, envSq_ = 0.0f;
};

// 2. Zero-Alloc STFT Random-Phase Spectral PaulStretch Engine (1x..64x Time-Frozen Shimmer Cloud)
class PaulStretchEngine {
public:
    static constexpr size_t kBufSize = 16384;
    static constexpr size_t kFftN = 1024;
    static constexpr size_t kHop = 128;

    void reset() noexcept
    {
        ringL_.fill(0.0f);
        ringR_.fill(0.0f);
        outAccumL_.fill(0.0f);
        outAccumR_.fill(0.0f);
        wr_ = 0;
        hopCounter_ = 0;
        outHead_ = 0;
        readCursor_ = 0.0f;
        rng_ = 0xCAFE1234u;
        initWindow();
    }

    inline void processSample(float inL, float inR, float stretchFactor, bool freeze,
                              float& outL, float& outR) noexcept
    {
        initWindow();
        if (!freeze) {
            ringL_[wr_] = sanitizeSample(inL);
            ringR_[wr_] = sanitizeSample(inR);
            wr_ = (wr_ + 1) % kBufSize;
        }

        outL = sanitizeSample(outAccumL_[outHead_]);
        outR = sanitizeSample(outAccumR_[outHead_]);
        outAccumL_[outHead_] = 0.0f;
        outAccumR_[outHead_] = 0.0f;
        outHead_ = (outHead_ + 1) % kFftN;

        if (++hopCounter_ >= kHop) {
            hopCounter_ = 0;
            synthesizeStftFrame(stretchFactor, freeze);
        }
    }

private:
    void initWindow() noexcept
    {
        if (windowReady_)
            return;
        for (size_t i = 0; i < kFftN; ++i)
            window_[i] = 0.5f * (1.0f - std::cos(kTwoPi * static_cast<float>(i) / static_cast<float>(kFftN - 1)));
        windowReady_ = true;
    }

    inline float nextRand01() noexcept
    {
        rng_ ^= rng_ << 13;
        rng_ ^= rng_ >> 17;
        rng_ ^= rng_ << 5;
        return static_cast<float>(rng_ >> 8) * (1.0f / 16777216.0f);
    }

    void synthesizeStftFrame(float stretchFactor, bool freeze) noexcept
    {
        const float st = std::clamp(stretchFactor, 1.0f, 64.0f);
        if (!freeze) {
            const float step = static_cast<float>(kHop) / st;
            readCursor_ += step;
            const float targetCenter = static_cast<float>(wr_);
            float diff = targetCenter - readCursor_;
            if (diff > static_cast<float>(kBufSize) * 0.5f) readCursor_ += static_cast<float>(kBufSize);
            if (diff < -static_cast<float>(kBufSize) * 0.5f) readCursor_ -= static_cast<float>(kBufSize);
        } else {
            readCursor_ += (nextRand01() - 0.5f) * 32.0f;
        }

        int basePos = static_cast<int>(std::floor(readCursor_)) - static_cast<int>(kFftN);
        float readEnergy = 0.0f;
        for (size_t i = 0; i < kFftN; ++i) {
            const size_t rIdx = static_cast<size_t>((basePos + static_cast<int>(i)) % static_cast<int>(kBufSize) + static_cast<int>(kBufSize)) % kBufSize;
            readEnergy += std::abs(ringL_[rIdx]) + std::abs(ringR_[rIdx]);
        }
        // If readCursor_ still sits in startup silence while recent ring audio exists, snap immediately to latest audio frame
        if (!freeze && readEnergy < 1.0e-5f) {
            readCursor_ = static_cast<float>(wr_);
            basePos = static_cast<int>(wr_) - static_cast<int>(kFftN);
        }
        for (size_t i = 0; i < kFftN; ++i) {
            const size_t rIdx = static_cast<size_t>((basePos + static_cast<int>(i)) % static_cast<int>(kBufSize) + static_cast<int>(kBufSize)) % kBufSize;
            const float w = window_[i];
            fftReL_[i] = ringL_[rIdx] * w;
            fftReR_[i] = ringR_[rIdx] * w;
            fftImL_[i] = 0.0f;
            fftImR_[i] = 0.0f;
        }

        FixedRadix2Fft<kFftN>::transform(fftReL_, fftImL_, kFftN, false);
        FixedRadix2Fft<kFftN>::transform(fftReR_, fftImR_, kFftN, false);

        const size_t kBins = kFftN / 2 + 1;
        for (size_t k = 0; k < kBins; ++k) {
            const float magL = std::hypot(fftReL_[k], fftImL_[k]);
            const float magR = std::hypot(fftReR_[k], fftImR_[k]);
            const float phL = nextRand01() * kTwoPi;
            const float phR = phL + (nextRand01() - 0.5f) * 0.85f;
            fftReL_[k] = magL * std::cos(phL);
            fftImL_[k] = (k == 0 || k == kFftN / 2) ? 0.0f : magL * std::sin(phL);
            fftReR_[k] = magR * std::cos(phR);
            fftImR_[k] = (k == 0 || k == kFftN / 2) ? 0.0f : magR * std::sin(phR);
        }
        for (size_t k = 1; k < kFftN / 2; ++k) {
            fftReL_[kFftN - k] = fftReL_[k];
            fftImL_[kFftN - k] = -fftImL_[k];
            fftReR_[kFftN - k] = fftReR_[k];
            fftImR_[kFftN - k] = -fftImR_[k];
        }

        FixedRadix2Fft<kFftN>::transform(fftReL_, fftImL_, kFftN, true);
        FixedRadix2Fft<kFftN>::transform(fftReR_, fftImR_, kFftN, true);

        constexpr float kColaNorm = 1.0f / 3.0f;
        for (size_t i = 0; i < kFftN; ++i) {
            const size_t idx = (outHead_ + i) % kFftN;
            const float w = window_[i] * kColaNorm;
            outAccumL_[idx] += fftReL_[i] * w;
            outAccumR_[idx] += fftReR_[i] * w;
        }
    }

    std::array<float, kBufSize> ringL_{};
    std::array<float, kBufSize> ringR_{};
    std::array<float, kFftN> outAccumL_{};
    std::array<float, kFftN> outAccumR_{};
    std::array<float, kFftN> window_{};
    std::array<float, kFftN> fftReL_{};
    std::array<float, kFftN> fftImL_{};
    std::array<float, kFftN> fftReR_{};
    std::array<float, kFftN> fftImR_{};
    size_t wr_ = 0;
    size_t hopCounter_ = 0;
    size_t outHead_ = 0;
    float readCursor_ = 0.0f;
    uint32_t rng_ = 0xCAFE1234u;
    bool windowReady_ = false;
};

// 3. Spatial 3D Psychoacoustic Panner (Azimuth Angle + Distance Attenuation + ITD + Head-Shadow LP)
class SpatialPan3DKernel {
public:
    void prepare(double sr) noexcept
    {
        sr_ = std::max(8000.0, sr);
        itdL_.prepare(256);
        itdR_.prepare(256);
        reset();
    }

    void reset() noexcept
    {
        itdL_.reset();
        itdR_.reset();
        shadowL_ = 0.0f;
        shadowR_ = 0.0f;
        airL_ = 0.0f;
        airR_ = 0.0f;
    }

    inline void processSample(float inL, float inR, float angleDeg, float distanceM,
                              float& outL, float& outR) noexcept
    {
        const float srF = static_cast<float>(sr_);
        const float mono = 0.5f * (inL + inR);
        const float rad = std::clamp(angleDeg, -180.0f, 180.0f) * (kPi / 180.0f);
        const float sinAz = std::sin(rad); // -1 left .. +1 right
        const float cosAz = std::cos(rad); // +1 front .. -1 back

        // Woodworth approximate ear interaural time difference (up to ~0.68 ms)
        const float maxItdSmp = 0.00068f * srF;
        const float delL = std::max(1.0f, 2.0f + (sinAz > 0.0f ? sinAz * maxItdSmp : 0.0f));
        const float delR = std::max(1.0f, 2.0f + (sinAz < 0.0f ? (-sinAz) * maxItdSmp : 0.0f));

        itdL_.push(sanitizeSample(inL * 0.7f + mono * 0.3f));
        itdR_.push(sanitizeSample(inR * 0.7f + mono * 0.3f));
        const float tL = itdL_.readLinear(delL);
        const float tR = itdR_.readLinear(delR);

        // Pinna/head shadow LP on contralateral & rear ears
        const float rearCut = (cosAz < 0.0f) ? (-cosAz * 0.25f) : 0.0f;
        const float dL = std::clamp((sinAz > 0.0f ? sinAz * 0.42f : 0.0f) + rearCut, 0.0f, 0.78f);
        const float dR = std::clamp((sinAz < 0.0f ? (-sinAz) * 0.42f : 0.0f) + rearCut, 0.0f, 0.78f);
        shadowL_ = tL * (1.0f - dL) + shadowL_ * dL;
        shadowR_ = tR * (1.0f - dR) + shadowR_ * dR;

        const float dist = std::clamp(distanceM, 0.5f, 30.0f);
        const float distGain = 1.0f / (0.65f + dist * 0.35f);
        const float airDamp = std::clamp((dist - 1.0f) * 0.025f, 0.0f, 0.72f);

        const float pan01 = sinAz * 0.5f + 0.5f;
        const float gainL = std::cos(pan01 * kHalfPi) * distGain;
        const float gainR = std::sin(pan01 * kHalfPi) * distGain;

        airL_ = (shadowL_ * gainL) * (1.0f - airDamp) + airL_ * airDamp;
        airR_ = (shadowR_ * gainR) * (1.0f - airDamp) + airR_ * airDamp;
        outL = sanitizeSample(airL_);
        outR = sanitizeSample(airR_);
    }

private:
    double sr_ = 48000.0;
    DelayLine itdL_, itdR_;
    float shadowL_ = 0.0f, shadowR_ = 0.0f, airL_ = 0.0f, airR_ = 0.0f;
};

// 4. Tape Damage & Capstan Degradation Engine (Splice Dropouts + Hiss + Vinyl/Tape Crackle + Wow)
class TapeDamageEngine {
public:
    void prepare(double sr) noexcept
    {
        sr_ = std::max(8000.0, sr);
        lineL_.prepare(2048);
        lineR_.prepare(2048);
        reset();
    }

    void reset() noexcept
    {
        lineL_.reset();
        lineR_.reset();
        wowPh_ = 0.0f;
        dropEnv_ = 1.0f;
        dropHold_ = 0;
        hissLp_ = 0.0f;
        noiseGate_ = 0.0f;
    }

    inline void processSample(float inL, float inR, float damage, float hissAmt, float wowDepth,
                              float& outL, float& outR) noexcept
    {
        const float srF = static_cast<float>(sr_);
        wowPh_ += kTwoPi * 1.4f / srF;
        if (wowPh_ > kTwoPi) wowPh_ -= kTwoPi;

        lineL_.push(sanitizeSample(inL));
        lineR_.push(sanitizeSample(inR));

        const float delSmp = 48.0f + (std::sin(wowPh_) + 0.35f * std::sin(wowPh_ * 3.1f)) * (wowDepth * 22.0f);
        float wL = lineL_.readLinear(delSmp);
        float wR = lineR_.readLinear(delSmp + wowDepth * 4.0f);

        rng_ = rng_ * 1664525u + 1013904223u;
        const float r01 = static_cast<float>(rng_ >> 8) / 16777216.0f;
        const float white = r01 * 2.0f - 1.0f;
        hissLp_ = white * 0.45f + hissLp_ * 0.55f;

        if (dropHold_ > 0) {
            --dropHold_;
            dropEnv_ += (0.18f - dropEnv_) * 0.04f;
        } else {
            if (r01 < damage * 0.00035f) dropHold_ = static_cast<int>(srF * 0.025f);
            dropEnv_ += (1.0f - dropEnv_) * 0.015f;
        }

        const float inLevel = std::max(std::abs(inL), std::abs(inR));
        noiseGate_ = (inLevel > noiseGate_) ? (noiseGate_ + (inLevel - noiseGate_) * 0.05f) : (noiseGate_ * 0.9994f);
        const float noiseScale = (noiseGate_ > 1.0e-4f) ? std::min(1.0f, noiseGate_ * 80.0f) : 0.0f;

        const float crackle = (r01 > (1.0f - damage * 0.0006f)) ? (white * 0.25f) : 0.0f;
        const float noise = (hissLp_ * hissAmt * 0.045f + crackle) * noiseScale;
        outL = sanitizeSample(wL * dropEnv_ + noise);
        outR = sanitizeSample(wR * dropEnv_ + noise * 0.92f);
    }

private:
    double sr_ = 48000.0;
    DelayLine lineL_, lineR_;
    float wowPh_ = 0.0f, dropEnv_ = 1.0f, hissLp_ = 0.0f, noiseGate_ = 0.0f;
    int dropHold_ = 0;
    uint32_t rng_ = 0x71A2B3C4u;
};

// 5. 8-State Quantized Adaptive Music Transition Machine + Stinger Dispatcher
class AdaptiveMusicStateMachine8 {
public:
    void reset() noexcept
    {
        currentState_ = 0;
        targetState_ = 0;
        weights_.fill(0.0f);
        weights_[0] = 1.0f;
        barTick_ = 0;
        stingerEnv_ = 0.0f;
    }

    inline void stepSample(bool beatEdge, int requestedState, bool stingerTrig, float xfadeRate,
                           int& outState, float& outCrossfadeCv, float& outStingerCv) noexcept
    {
        targetState_ = std::clamp(requestedState, 0, 7);
        if (beatEdge) {
            ++barTick_;
            if ((barTick_ % 4) == 0 && targetState_ != currentState_)
                currentState_ = targetState_;
        }
        if (stingerTrig) stingerEnv_ = 1.0f;
        stingerEnv_ *= 0.9992f;

        const float r = std::clamp(xfadeRate, 0.0002f, 0.05f);
        for (size_t s = 0; s < 8; ++s) {
            const float tgt = (static_cast<int>(s) == currentState_) ? 1.0f : 0.0f;
            weights_[s] += (tgt - weights_[s]) * r;
        }
        outState = currentState_;
        outCrossfadeCv = static_cast<float>(currentState_) / 7.0f;
        outStingerCv = stingerEnv_;
    }

    [[nodiscard]] float stateWeight(size_t s) const noexcept { return weights_[s % 8]; }

private:
    int currentState_ = 0, targetState_ = 0, barTick_ = 0;
    std::array<float, 8> weights_{1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
    float stingerEnv_ = 0.0f;
};

// 6. Neo-Riemannian Tonnetz Chord Lattice Walker (P/L/R Transform Triad Solver)
class TonnetzChordLattice {
public:
    void reset() noexcept
    {
        rootPc_ = 0;
        isMinor_ = false;
    }

    void applyTransform(int op) noexcept // 0=Hold, 1=Parallel(P), 2=LeadingTone(L), 3=Relative(R)
    {
        if (op == 1) {
            isMinor_ = !isMinor_;
        } else if (op == 2) {
            if (!isMinor_) { rootPc_ = (rootPc_ + 4) % 12; isMinor_ = true; }
            else { rootPc_ = (rootPc_ + 8) % 12; isMinor_ = false; }
        } else if (op == 3) {
            if (!isMinor_) { rootPc_ = (rootPc_ + 9) % 12; isMinor_ = true; }
            else { rootPc_ = (rootPc_ + 3) % 12; isMinor_ = false; }
        }
    }

    void buildTriadNotes(int baseOctave, std::array<uint8_t, 4>& outNotes) const noexcept
    {
        const int base = std::clamp(baseOctave, 2, 6) * 12 + rootPc_;
        const int third = isMinor_ ? 3 : 4;
        outNotes[0] = static_cast<uint8_t>(std::clamp(base, 24, 108));
        outNotes[1] = static_cast<uint8_t>(std::clamp(base + third, 24, 108));
        outNotes[2] = static_cast<uint8_t>(std::clamp(base + 7, 24, 108));
        outNotes[3] = static_cast<uint8_t>(std::clamp(base + 12, 24, 114));
    }

    [[nodiscard]] int rootPc() const noexcept { return rootPc_; }
    [[nodiscard]] bool isMinor() const noexcept { return isMinor_; }

private:
    int rootPc_ = 0;
    bool isMinor_ = false;
};

} // namespace plugit::core::dsp
