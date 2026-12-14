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
    static constexpr size_t kMaxFirTaps = 4097;
    static constexpr size_t kMaxCenterTap = 2048;
    static constexpr size_t kMaxNumParts = 65; // 65 * 64 = 4160 >= 4097

    size_t firTaps = kFirTaps;
    size_t centerTap = kCenterTap;
    size_t numParts = kNumParts;
    std::vector<float> impulse = std::vector<float>(kFirTaps, 0.0f);
    std::vector<std::array<float, kFftSize>> partReal = std::vector<std::array<float, kFftSize>>(kNumParts);
    std::vector<std::array<float, kFftSize>> partImag = std::vector<std::array<float, kFftSize>>(kNumParts);
    double bakedSampleRate = 48000.0;
};

// Pure C++20 8-band stereo mastering EQ kernel supporting Zero-Latency, 2x Natural, and Linear-Phase FIR.
class LinearPhaseEqKernel {
public:
    static constexpr size_t kNumBands = 8;
    static constexpr size_t kLinearLatencySamples = LinearPhaseFirSnapshot::kCenterTap; // 256 samples (Standard 513-tap)

    static void transformDynamicRadix2(std::vector<float>& real, std::vector<float>& imag, size_t n, bool inverse) noexcept
    {
        if (n < 2 || (n & (n - 1)) != 0 || real.size() < n || imag.size() < n)
            return;
        for (size_t i = 1, j = 0; i < n; ++i) {
            size_t bit = n >> 1;
            for (; j & bit; bit >>= 1)
                j ^= bit;
            j ^= bit;
            if (i < j) {
                std::swap(real[i], real[j]);
                std::swap(imag[i], imag[j]);
            }
        }
        const float sign = inverse ? 1.0f : -1.0f;
        for (size_t len = 2; len <= n; len <<= 1) {
            const float ang = sign * kTwoPi / static_cast<float>(len);
            const float wLenR = std::cos(ang);
            const float wLenI = std::sin(ang);
            for (size_t i = 0; i < n; i += len) {
                float wR = 1.0f;
                float wI = 0.0f;
                const size_t half = len >> 1;
                for (size_t j = 0; j < half; ++j) {
                    const size_t idx1 = i + j;
                    const size_t idx2 = idx1 + half;
                    const float uR = real[idx1];
                    const float uI = imag[idx1];
                    const float vR = real[idx2] * wR - imag[idx2] * wI;
                    const float vI = real[idx2] * wI + imag[idx2] * wR;
                    real[idx1] = uR + vR;
                    imag[idx1] = uI + vI;
                    real[idx2] = uR - vR;
                    imag[idx2] = uI - vI;
                    const float nextWR = wR * wLenR - wI * wLenI;
                    wI = wR * wLenI + wI * wLenR;
                    wR = nextWR;
                }
            }
        }
        if (inverse) {
            const float invN = 1.0f / static_cast<float>(n);
            for (size_t i = 0; i < n; ++i) {
                real[i] *= invN;
                imag[i] *= invN;
            }
        }
    }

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
        LinearPhaseFirSnapshot& out,
        size_t requestedTaps = LinearPhaseFirSnapshot::kFirTaps)
    {
        size_t N = LinearPhaseFirSnapshot::kFirTaps;
        if (requestedTaps >= 4097u)
            N = 4097u;
        else if (requestedTaps >= 2049u)
            N = 2049u;
        const size_t center = (N - 1u) / 2u;
        const size_t numParts = (N + LinearPhaseFirSnapshot::kPartSize - 1u) / LinearPhaseFirSnapshot::kPartSize;
        size_t designN = 1024u;
        while (designN < N * 2u)
            designN <<= 1u;

        const double sr = std::max(8000.0, sampleRate);
        out.bakedSampleRate = sr;
        out.firTaps = N;
        out.centerTap = center;
        out.numParts = numParts;
        out.impulse.assign(N, 0.0f);
        out.partReal.resize(numParts);
        out.partImag.resize(numParts);

        std::array<RbjCoeffs, kNumBands> bq{};
        for (size_t b = 0; b < kNumBands; ++b)
            bq[b] = RbjCoeffs::compute(bands[b], sr);

        std::vector<float> real(designN, 0.0f);
        std::vector<float> imag(designN, 0.0f);
        for (size_t k = 0; k <= designN / 2; ++k) {
            const double omega = 2.0 * 3.14159265358979323846 * static_cast<double>(k) / static_cast<double>(designN);
            float mag = 1.0f;
            for (size_t b = 0; b < kNumBands; ++b)
                mag *= bq[b].magnitudeAt(omega);
            mag = std::clamp(mag, 0.0f, 32.0f);
            real[k] = mag;
            if (k > 0 && k < designN / 2)
                real[designN - k] = mag;
        }

        transformDynamicRadix2(real, imag, designN, true);

        // Extract centered symmetric odd-tap impulse with 4-term Blackman-Harris window
        constexpr double a0 = 0.35875, a1 = 0.48829, a2 = 0.14128, a3 = 0.01168;
        for (size_t n = 0; n < N; ++n) {
            const int signedOff = static_cast<int>(n) - static_cast<int>(center);
            const size_t wrapIdx = static_cast<size_t>((signedOff + static_cast<int>(designN)) % static_cast<int>(designN));
            const double phi = 2.0 * 3.14159265358979323846 * static_cast<double>(n) / static_cast<double>(N - 1);
            const double w = a0 - a1 * std::cos(phi) + a2 * std::cos(2.0 * phi) - a3 * std::cos(3.0 * phi);
            out.impulse[n] = static_cast<float>(real[wrapIdx] * w);
        }
        // Symmetrize bit-exact around centerTap so phase has zero dispersion
        for (size_t i = 0; i < center; ++i) {
            const float avg = 0.5f * (out.impulse[i] + out.impulse[N - 1u - i]);
            out.impulse[i] = avg;
            out.impulse[N - 1u - i] = avg;
        }

        // Partition into numParts x 64-sample blocks -> 128-pt zero-padded FFT
        for (size_t p = 0; p < numParts; ++p) {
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

// Audio-thread execution state (zero heap allocation after construction)
class LinearPhaseFirConvolverState {
public:
    static constexpr size_t kPartSize = LinearPhaseFirSnapshot::kPartSize;
    static constexpr size_t kFftSize = LinearPhaseFirSnapshot::kFftSize;
    static constexpr size_t kNumParts = LinearPhaseFirSnapshot::kMaxNumParts;

    LinearPhaseFirConvolverState()
        : fdlLReal_(kNumParts)
        , fdlLImag_(kNumParts)
        , fdlRReal_(kNumParts)
        , fdlRImag_(kNumParts)
    {
        reset();
    }

    void reset() noexcept
    {
        for (auto& p : fdlLReal_) p.fill(0.0f);
        for (auto& p : fdlLImag_) p.fill(0.0f);
        for (auto& p : fdlRReal_) p.fill(0.0f);
        for (auto& p : fdlRImag_) p.fill(0.0f);
        overlapL_.fill(0.0f);
        overlapR_.fill(0.0f);
        hopInL_.fill(0.0f);
        hopInR_.fill(0.0f);
        tailOutL_.fill(0.0f);
        tailOutR_.fill(0.0f);
        tailOverlapL_.fill(0.0f);
        tailOverlapR_.fill(0.0f);
        fdlHead_ = 0;
        hopInCount_ = 0;
        tailReady_ = false;
    }

    void copyStateFrom(const LinearPhaseFirConvolverState& src) noexcept
    {
        const size_t parts = std::min(fdlLReal_.size(), src.fdlLReal_.size());
        for (size_t i = 0; i < parts; ++i) {
            fdlLReal_[i] = src.fdlLReal_[i];
            fdlLImag_[i] = src.fdlLImag_[i];
            fdlRReal_[i] = src.fdlRReal_[i];
            fdlRImag_[i] = src.fdlRImag_[i];
        }
        overlapL_ = src.overlapL_;
        overlapR_ = src.overlapR_;
        hopInL_ = src.hopInL_;
        hopInR_ = src.hopInR_;
        tailOutL_ = src.tailOutL_;
        tailOutR_ = src.tailOutR_;
        tailOverlapL_ = src.tailOverlapL_;
        tailOverlapR_ = src.tailOverlapR_;
        fdlHead_ = src.fdlHead_;
        hopInCount_ = src.hopInCount_;
        tailReady_ = src.tailReady_;
    }

    void processBlock64(
        const LinearPhaseFirSnapshot& fir,
        size_t n,
        const float* inL,
        const float* inR,
        float* outL,
        float* outR) noexcept
    {
        const size_t activeParts = std::min({fir.numParts, kNumParts, fir.partReal.size(), fir.partImag.size()});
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

        for (size_t p = 0; p < activeParts; ++p) {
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

    // Zero-alloc, zero-extra-latency hybrid Head+Tail partitioned FFT entry point:
    // fast-paths aligned 64-sample blocks and keeps arbitrary non-64 blocks O(N log N)
    // even at 4097 taps (head p=0 direct <=64 MACs + frequency-domain tail p=1..activeParts-1).
    void processVariableBlock(
        const LinearPhaseFirSnapshot& fir,
        size_t n,
        const float* inL,
        const float* inR,
        float* outL,
        float* outR) noexcept
    {
        if (n == 0)
            return;

        if (n == kPartSize && hopInCount_ == 0 && !tailReady_) {
            processBlock64(fir, kPartSize, inL, inR, outL, outR);
            return;
        }

        const size_t taps = std::min(fir.firTaps, fir.impulse.size());
        const float* h = fir.impulse.data();
        for (size_t s = 0; s < n; ++s) {
            if (!tailReady_)
                computeTailForCurrentHop(fir);

            const size_t k = hopInCount_;
            const float xl = sanitizeSample(inL[s]);
            const float xr = sanitizeSample(inR[s]);
            hopInL_[k] = xl;
            hopInR_[k] = xr;

            float headL = 0.0f;
            float headR = 0.0f;
            const size_t headTaps = std::min(k + 1u, taps);
            for (size_t m = 0; m < headTaps; ++m) {
                const float hm = h[m];
                headL += hm * hopInL_[k - m];
                headR += hm * hopInR_[k - m];
            }

            outL[s] = sanitizeSample(tailOutL_[k] + headL);
            outR[s] = sanitizeSample(tailOutR_[k] + headR);

            ++hopInCount_;
            if (hopInCount_ == kPartSize)
                finalizeHopToFdl(fir);
        }
    }

private:
    void computeTailForCurrentHop(const LinearPhaseFirSnapshot& fir) noexcept
    {
        const size_t activeParts = std::min({fir.numParts, kNumParts, fir.partReal.size(), fir.partImag.size()});
        accLReal_.fill(0.0f);
        accLImag_.fill(0.0f);
        accRReal_.fill(0.0f);
        accRImag_.fill(0.0f);

        for (size_t p = 1; p < activeParts; ++p) {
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

        if (activeParts > 1) {
            FixedRadix2Fft<kFftSize>::transform(accLReal_, accLImag_, kFftSize, true);
            FixedRadix2Fft<kFftSize>::transform(accRReal_, accRImag_, kFftSize, true);
        }

        for (size_t k = 0; k < kPartSize; ++k) {
            tailOutL_[k] = accLReal_[k] + overlapL_[k];
            tailOutR_[k] = accRReal_[k] + overlapR_[k];
            tailOverlapL_[k] = accLReal_[kPartSize + k];
            tailOverlapR_[k] = accRReal_[kPartSize + k];
        }
        tailReady_ = true;
    }

    void finalizeHopToFdl(const LinearPhaseFirSnapshot& fir) noexcept
    {
        const size_t activeParts = std::min({fir.numParts, kNumParts, fir.partReal.size(), fir.partImag.size()});
        fftLReal_.fill(0.0f);
        fftLImag_.fill(0.0f);
        fftRReal_.fill(0.0f);
        fftRImag_.fill(0.0f);
        std::copy_n(hopInL_.data(), kPartSize, fftLReal_.data());
        std::copy_n(hopInR_.data(), kPartSize, fftRReal_.data());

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

        if (activeParts > 0) {
            const auto& irR = fir.partReal[0];
            const auto& irI = fir.partImag[0];
            const auto& xLR = fdlLReal_[fdlHead_];
            const auto& xLI = fdlLImag_[fdlHead_];
            const auto& xRR = fdlRReal_[fdlHead_];
            const auto& xRI = fdlRImag_[fdlHead_];
            for (size_t k = 0; k < kFftSize; ++k) {
                accLReal_[k] = xLR[k] * irR[k] - xLI[k] * irI[k];
                accLImag_[k] = xLR[k] * irI[k] + xLI[k] * irR[k];
                accRReal_[k] = xRR[k] * irR[k] - xRI[k] * irI[k];
                accRImag_[k] = xRR[k] * irI[k] + xRI[k] * irR[k];
            }
            FixedRadix2Fft<kFftSize>::transform(accLReal_, accLImag_, kFftSize, true);
            FixedRadix2Fft<kFftSize>::transform(accRReal_, accRImag_, kFftSize, true);
        }

        for (size_t k = 0; k < kPartSize; ++k) {
            overlapL_[k] = tailOverlapL_[k] + accLReal_[kPartSize + k];
            overlapR_[k] = tailOverlapR_[k] + accRReal_[kPartSize + k];
        }
        fdlHead_ = (fdlHead_ + 1u) % kNumParts;
        hopInCount_ = 0;
        tailReady_ = false;
    }

    std::vector<std::array<float, kFftSize>> fdlLReal_;
    std::vector<std::array<float, kFftSize>> fdlLImag_;
    std::vector<std::array<float, kFftSize>> fdlRReal_;
    std::vector<std::array<float, kFftSize>> fdlRImag_;
    std::array<float, kPartSize> overlapL_{};
    std::array<float, kPartSize> overlapR_{};
    std::array<float, kPartSize> hopInL_{};
    std::array<float, kPartSize> hopInR_{};
    std::array<float, kPartSize> tailOutL_{};
    std::array<float, kPartSize> tailOutR_{};
    std::array<float, kPartSize> tailOverlapL_{};
    std::array<float, kPartSize> tailOverlapR_{};
    std::array<float, kFftSize> fftLReal_{};
    std::array<float, kFftSize> fftLImag_{};
    std::array<float, kFftSize> fftRReal_{};
    std::array<float, kFftSize> fftRImag_{};
    std::array<float, kFftSize> accLReal_{};
    std::array<float, kFftSize> accLImag_{};
    std::array<float, kFftSize> accRReal_{};
    std::array<float, kFftSize> accRImag_{};
    size_t fdlHead_ = 0;
    size_t hopInCount_ = 0;
    bool tailReady_ = false;
};

} // namespace plugit::core::dsp
