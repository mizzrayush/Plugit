#pragma once
#include "plugit/core/CoreVersion.h"
#include "plugit/core/dsp/DspMath.h"
#include "plugit/core/dsp/Oversampler.h"
#include "plugit/core/dsp/PartitionedConvolver.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <cstdint>
#include <cstring>

namespace plugit::core::dsp {

enum class EqFilterType : int {
    Bell      = 0,
    LowShelf  = 1,
    HighShelf = 2,
    LowCut    = 3,
    HighCut   = 4,
};

enum class EqPhaseMode : int {
    ZeroLatency = 0,
    Natural     = 1,
    LinearPhase = 2,
};

struct EqBandSpec {
    bool enabled = true;
    EqFilterType type = EqFilterType::Bell;
    float freqHz = 1000.0f;
    float gainDb = 0.0f;
    float q = 0.707f;
};

struct RbjCoeffs {
    float b0 = 1.0f, b1 = 0.0f, b2 = 0.0f;
    float a1 = 0.0f, a2 = 0.0f;

    static RbjCoeffs compute(EqBandSpec band, double sampleRate) noexcept
    {
        RbjCoeffs c;
        if (!band.enabled)
            return c;
        if ((band.type == EqFilterType::Bell || band.type == EqFilterType::LowShelf
             || band.type == EqFilterType::HighShelf)
            && std::abs(band.gainDb) < 1.0e-4f) {
            return c;
        }

        const double sr = std::max(8000.0, sampleRate);
        const double fc = std::clamp(static_cast<double>(band.freqHz), 15.0, sr * 0.47);
        const double q = std::clamp(static_cast<double>(band.q), 0.15, 16.0);
        const double w0 = 2.0 * 3.14159265358979323846 * fc / sr;
        const double cosW = std::cos(w0);
        const double sinW = std::sin(w0);
        const double alpha = sinW / (2.0 * q);
        const double gainDb = std::clamp(static_cast<double>(band.gainDb), -30.0, 30.0);
        const double A = std::pow(10.0, gainDb / 40.0);

        double b0 = 1.0, b1 = 0.0, b2 = 0.0;
        double a0 = 1.0, a1 = 0.0, a2 = 0.0;

        switch (band.type) {
        case EqFilterType::Bell:
            b0 = 1.0 + alpha * A;
            b1 = -2.0 * cosW;
            b2 = 1.0 - alpha * A;
            a0 = 1.0 + alpha / A;
            a1 = -2.0 * cosW;
            a2 = 1.0 - alpha / A;
            break;
        case EqFilterType::LowShelf: {
            const double sa = 2.0 * std::sqrt(A) * alpha;
            b0 = A * ((A + 1.0) - (A - 1.0) * cosW + sa);
            b1 = 2.0 * A * ((A - 1.0) - (A + 1.0) * cosW);
            b2 = A * ((A + 1.0) - (A - 1.0) * cosW - sa);
            a0 = (A + 1.0) + (A - 1.0) * cosW + sa;
            a1 = -2.0 * ((A - 1.0) + (A + 1.0) * cosW);
            a2 = (A + 1.0) + (A - 1.0) * cosW - sa;
            break;
        }
        case EqFilterType::HighShelf: {
            const double sa = 2.0 * std::sqrt(A) * alpha;
            b0 = A * ((A + 1.0) + (A - 1.0) * cosW + sa);
            b1 = -2.0 * A * ((A - 1.0) + (A + 1.0) * cosW);
            b2 = A * ((A + 1.0) + (A - 1.0) * cosW - sa);
            a0 = (A + 1.0) - (A - 1.0) * cosW + sa;
            a1 = 2.0 * ((A - 1.0) - (A + 1.0) * cosW);
            a2 = (A + 1.0) - (A - 1.0) * cosW - sa;
            break;
        }
        case EqFilterType::LowCut:
            b0 = (1.0 + cosW) * 0.5;
            b1 = -(1.0 + cosW);
            b2 = (1.0 + cosW) * 0.5;
            a0 = 1.0 + alpha;
            a1 = -2.0 * cosW;
            a2 = 1.0 - alpha;
            break;
        case EqFilterType::HighCut:
            b0 = (1.0 - cosW) * 0.5;
            b1 = 1.0 - cosW;
            b2 = (1.0 - cosW) * 0.5;
            a0 = 1.0 + alpha;
            a1 = -2.0 * cosW;
            a2 = 1.0 - alpha;
            break;
        }

        const double invA0 = 1.0 / std::max(1.0e-12, a0);
        c.b0 = static_cast<float>(b0 * invA0);
        c.b1 = static_cast<float>(b1 * invA0);
        c.b2 = static_cast<float>(b2 * invA0);
        c.a1 = static_cast<float>(a1 * invA0);
        c.a2 = static_cast<float>(a2 * invA0);
        return c;
    }

    [[nodiscard]] float magnitudeAt(double omega) const noexcept
    {
        const double c1 = std::cos(omega);
        const double s1 = std::sin(omega);
        const double c2 = std::cos(2.0 * omega);
        const double s2 = std::sin(2.0 * omega);
        const double numR = b0 + b1 * c1 + b2 * c2;
        const double numI = -(b1 * s1 + b2 * s2);
        const double denR = 1.0 + a1 * c1 + a2 * c2;
        const double denI = -(a1 * s1 + a2 * s2);
        const double num2 = numR * numR + numI * numI;
        const double den2 = std::max(1.0e-20, denR * denR + denI * denI);
        return static_cast<float>(std::sqrt(num2 / den2));
    }
};

struct LinearPhaseFirSnapshot {
    static constexpr size_t kFirTaps = 513;
    static constexpr size_t kCenterTap = 256;
    static constexpr size_t kPartSize = 64;
    static constexpr size_t kFftSize = 128;
    static constexpr size_t kNumParts = 9; // 9 * 64 = 576 >= 513

    std::array<float, kFirTaps> impulse{};
    std::array<std::array<float, kFftSize>, kNumParts> partReal{};
    std::array<std::array<float, kFftSize>, kNumParts> partImag{};
    double bakedSampleRate = 48000.0;
};

// Pure C++20 8-band stereo mastering EQ kernel supporting Zero-Latency, 2x Natural, and Linear-Phase FIR.
class LinearPhaseEqKernel {
public:
    static constexpr size_t kNumBands = 8;
    static constexpr size_t kLinearLatencySamples = LinearPhaseFirSnapshot::kCenterTap; // 256 samples

    static std::array<EqBandSpec, kNumBands> defaultBands() noexcept
    {
        return {{
            {false, EqFilterType::LowCut,    30.0f,    0.0f, 0.707f},
            {true,  EqFilterType::LowShelf,  85.0f,    0.0f, 0.707f},
            {true,  EqFilterType::Bell,      220.0f,   0.0f, 1.0f},
            {true,  EqFilterType::Bell,      650.0f,   0.0f, 1.0f},
            {true,  EqFilterType::Bell,      1800.0f,  0.0f, 1.0f},
            {true,  EqFilterType::Bell,      4500.0f,  0.0f, 1.0f},
            {true,  EqFilterType::HighShelf, 10000.0f, 0.0f, 0.707f},
            {false, EqFilterType::HighCut,   18500.0f, 0.0f, 0.707f},
        }};
    }

    static void buildFirSnapshot(
        const std::array<EqBandSpec, kNumBands>& bands,
        double sampleRate,
        LinearPhaseFirSnapshot& out) noexcept
    {
        static constexpr size_t kDesignN = 1024;
        const double sr = std::max(8000.0, sampleRate);
        out.bakedSampleRate = sr;

        std::array<RbjCoeffs, kNumBands> bq{};
        for (size_t b = 0; b < kNumBands; ++b)
            bq[b] = RbjCoeffs::compute(bands[b], sr);

        std::array<float, kDesignN> real{};
        std::array<float, kDesignN> imag{};
        for (size_t k = 0; k <= kDesignN / 2; ++k) {
            const double omega = 2.0 * 3.14159265358979323846 * static_cast<double>(k) / static_cast<double>(kDesignN);
            float mag = 1.0f;
            for (size_t b = 0; b < kNumBands; ++b)
                mag *= bq[b].magnitudeAt(omega);
            mag = std::clamp(mag, 0.0f, 32.0f);
            real[k] = mag;
            if (k > 0 && k < kDesignN / 2)
                real[kDesignN - k] = mag;
        }

        FixedRadix2Fft<kDesignN>::transform(real, imag, kDesignN, true);

        // Extract exact centered symmetric 513-tap impulse with 4-term Blackman-Harris window
        constexpr size_t N = LinearPhaseFirSnapshot::kFirTaps;
        constexpr double a0 = 0.35875, a1 = 0.48829, a2 = 0.14128, a3 = 0.01168;
        for (size_t n = 0; n < N; ++n) {
            const int signedOff = static_cast<int>(n) - static_cast<int>(LinearPhaseFirSnapshot::kCenterTap);
            const size_t wrapIdx = static_cast<size_t>((signedOff + static_cast<int>(kDesignN)) % static_cast<int>(kDesignN));
            const double phi = 2.0 * 3.14159265358979323846 * static_cast<double>(n) / static_cast<double>(N - 1);
            const double w = a0 - a1 * std::cos(phi) + a2 * std::cos(2.0 * phi) - a3 * std::cos(3.0 * phi);
            out.impulse[n] = static_cast<float>(real[wrapIdx] * w);
        }
        // Symmetrize bit-exact around center index 256 so phase is mathematically zero dispersion
        for (size_t i = 0; i < LinearPhaseFirSnapshot::kCenterTap; ++i) {
            const float avg = 0.5f * (out.impulse[i] + out.impulse[N - 1u - i]);
            out.impulse[i] = avg;
            out.impulse[N - 1u - i] = avg;
        }

        // Partition into 9 x 64-sample blocks -> 128-pt zero-padded FFT
        for (size_t p = 0; p < LinearPhaseFirSnapshot::kNumParts; ++p) {
            out.partReal[p].fill(0.0f);
            out.partImag[p].fill(0.0f);
            for (size_t i = 0; i < LinearPhaseFirSnapshot::kPartSize; ++i) {
                const size_t tapIdx = p * LinearPhaseFirSnapshot::kPartSize + i;
                if (tapIdx < N)
                    out.partReal[p][i] = out.impulse[tapIdx];
            }
            FixedRadix2Fft<LinearPhaseFirSnapshot::kFftSize>::transform(
                out.partReal[p], out.partImag[p], LinearPhaseFirSnapshot::kFftSize, false);
        }
    }

    static float evaluateMagnitudeDb(
        const std::array<EqBandSpec, kNumBands>& bands,
        double sampleRate,
        float freqHz) noexcept
    {
        const double sr = std::max(8000.0, sampleRate);
        const double omega = 2.0 * 3.14159265358979323846 * std::clamp(static_cast<double>(freqHz), 10.0, sr * 0.495) / sr;
        double mag = 1.0;
        for (size_t b = 0; b < kNumBands; ++b)
            mag *= static_cast<double>(RbjCoeffs::compute(bands[b], sr).magnitudeAt(omega));
        return static_cast<float>(20.0 * std::log10(std::max(1.0e-5, mag)));
    }
};

// Audio-thread execution state (zero heap allocation after prepare)
class LinearPhaseFirConvolverState {
public:
    static constexpr size_t kPartSize = LinearPhaseFirSnapshot::kPartSize;
    static constexpr size_t kFftSize = LinearPhaseFirSnapshot::kFftSize;
    static constexpr size_t kNumParts = LinearPhaseFirSnapshot::kNumParts;

    void reset() noexcept
    {
        for (auto& p : fdlLReal_) p.fill(0.0f);
        for (auto& p : fdlLImag_) p.fill(0.0f);
        for (auto& p : fdlRReal_) p.fill(0.0f);
        for (auto& p : fdlRImag_) p.fill(0.0f);
        overlapL_.fill(0.0f);
        overlapR_.fill(0.0f);
        fdlHead_ = 0;
    }

    void processBlock64(
        const LinearPhaseFirSnapshot& fir,
        size_t n,
        const float* inL,
        const float* inR,
        float* outL,
        float* outR) noexcept
    {
        fftLReal_.fill(0.0f);
        fftLImag_.fill(0.0f);
        fftRReal_.fill(0.0f);
        fftRImag_.fill(0.0f);
        std::copy_n(inL, n, fftLReal_.data());
        std::copy_n(inR, n, fftRReal_.data());

        FixedRadix2Fft<kFftSize>::transform(fftLReal_, fftLImag_, kFftSize, false);
        FixedRadix2Fft<kFftSize>::transform(fftRReal_, fftRImag_, kFftSize, false);

        fdlLReal_[fdlHead_] = fftLReal_;
        fdlLImag_[fdlHead_] = fftLImag_;
        fdlRReal_[fdlHead_] = fftRReal_;
        fdlRImag_[fdlHead_] = fftRImag_;

        accLReal_.fill(0.0f);
        accLImag_.fill(0.0f);
        accRReal_.fill(0.0f);
        accRImag_.fill(0.0f);

        for (size_t p = 0; p < kNumParts; ++p) {
            const size_t slot = (fdlHead_ + kNumParts - p) % kNumParts;
            const auto& irR = fir.partReal[p];
            const auto& irI = fir.partImag[p];
            const auto& xLR = fdlLReal_[slot];
            const auto& xLI = fdlLImag_[slot];
            const auto& xRR = fdlRReal_[slot];
            const auto& xRI = fdlRImag_[slot];
            for (size_t k = 0; k < kFftSize; ++k) {
                accLReal_[k] += xLR[k] * irR[k] - xLI[k] * irI[k];
                accLImag_[k] += xLR[k] * irI[k] + xLI[k] * irR[k];
                accRReal_[k] += xRR[k] * irR[k] - xRI[k] * irI[k];
                accRImag_[k] += xRR[k] * irI[k] + xRI[k] * irR[k];
            }
        }

        FixedRadix2Fft<kFftSize>::transform(accLReal_, accLImag_, kFftSize, true);
        FixedRadix2Fft<kFftSize>::transform(accRReal_, accRImag_, kFftSize, true);

        for (size_t s = 0; s < n; ++s) {
            outL[s] = sanitizeSample(accLReal_[s] + overlapL_[s]);
            outR[s] = sanitizeSample(accRReal_[s] + overlapR_[s]);
        }
        for (size_t s = 0; s < kPartSize; ++s) {
            overlapL_[s] = accLReal_[kPartSize + s];
            overlapR_[s] = accRReal_[kPartSize + s];
        }
        fdlHead_ = (fdlHead_ + 1u) % kNumParts;
    }

private:
    std::array<std::array<float, kFftSize>, kNumParts> fdlLReal_{};
    std::array<std::array<float, kFftSize>, kNumParts> fdlLImag_{};
    std::array<std::array<float, kFftSize>, kNumParts> fdlRReal_{};
    std::array<std::array<float, kFftSize>, kNumParts> fdlRImag_{};
    std::array<float, kPartSize> overlapL_{};
    std::array<float, kPartSize> overlapR_{};
    std::array<float, kFftSize> fftLReal_{};
    std::array<float, kFftSize> fftLImag_{};
    std::array<float, kFftSize> fftRReal_{};
    std::array<float, kFftSize> fftRImag_{};
    std::array<float, kFftSize> accLReal_{};
    std::array<float, kFftSize> accLImag_{};
    std::array<float, kFftSize> accRReal_{};
    std::array<float, kFftSize> accRImag_{};
    size_t fdlHead_ = 0;
};

} // namespace plugit::core::dsp
