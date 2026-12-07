#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace plugit::core::dsp {

// Zero-allocation Radix-2 Cooley-Tukey FFT & Overlap-Add (OLA) Streaming Processor.
// Supports spectral freeze, spectral filter/comb/tilt, dual-input morph, and 32-band vocoding.
class SpectralFftEngine {
public:
    static constexpr size_t kDefaultFftSize = 512;
    static constexpr size_t kHopDiv = 4; // 75% overlap for artifact-free spectral manipulation

    void prepare(double sampleRate, size_t fftSize = kDefaultFftSize)
    {
        sampleRate_ = std::max(8000.0, sampleRate);
        fftSize_ = nextPow2(std::clamp<size_t>(fftSize, 128, 2048));
        hopSize_ = fftSize_ / kHopDiv;
        numBins_ = fftSize_ / 2 + 1;

        bitRev_.resize(fftSize_);
        uint32_t bits = 0;
        while ((1u << bits) < fftSize_) ++bits;
        for (size_t i = 0; i < fftSize_; ++i) {
            size_t r = 0, x = i;
            for (uint32_t b = 0; b < bits; ++b) {
                r = (r << 1) | (x & 1u);
                x >>= 1;
            }
            bitRev_[i] = r;
        }

        twiddles_.resize(fftSize_ / 2);
        constexpr double kTwoPi = 6.28318530717958647692;
        for (size_t k = 0; k < fftSize_ / 2; ++k) {
            const double ang = -kTwoPi * static_cast<double>(k) / static_cast<double>(fftSize_);
            twiddles_[k] = {static_cast<float>(std::cos(ang)), static_cast<float>(std::sin(ang))};
        }

        window_.resize(fftSize_);
        double winSqSum = 0.0;
        for (size_t i = 0; i < fftSize_; ++i) {
            const float w = 0.5f * (1.0f - std::cos(static_cast<float>(kTwoPi * static_cast<double>(i) / static_cast<double>(fftSize_))));
            window_[i] = w;
            winSqSum += static_cast<double>(w) * static_cast<double>(w);
        }
        olaGain_ = static_cast<float>(static_cast<double>(hopSize_) / std::max(1.0, winSqSum));

        inRingA_.assign(fftSize_, 0.0f);
        inRingB_.assign(fftSize_, 0.0f);
        outRing_.assign(fftSize_ * 2, 0.0f);
        fftWorkA_.assign(fftSize_, {});
        fftWorkB_.assign(fftSize_, {});
        freezeMags_.assign(numBins_, 0.0f);
        freezePhases_.assign(numBins_, 0.0f);
        hasFrozenFrame_ = false;
        inWritePos_ = 0;
        outReadPos_ = 0;
        hopCounter_ = 0;
    }

    void reset() noexcept
    {
        std::fill(inRingA_.begin(), inRingA_.end(), 0.0f);
        std::fill(inRingB_.begin(), inRingB_.end(), 0.0f);
        std::fill(outRing_.begin(), outRing_.end(), 0.0f);
        std::fill(freezeMags_.begin(), freezeMags_.end(), 0.0f);
        std::fill(freezePhases_.begin(), freezePhases_.end(), 0.0f);
        hasFrozenFrame_ = false;
        inWritePos_ = 0;
        outReadPos_ = 0;
        hopCounter_ = 0;
    }

    void computeFft(std::span<std::complex<float>> buf, bool inverse) const noexcept
    {
        const size_t n = std::min(fftSize_, buf.size());
        if (n < 2) return;

        for (size_t i = 0; i < n; ++i) {
            const size_t j = bitRev_[i];
            if (i < j) std::swap(buf[i], buf[j]);
        }

        for (size_t len = 2; len <= n; len <<= 1) {
            const size_t half = len >> 1;
            const size_t step = n / len;
            for (size_t i = 0; i < n; i += len) {
                for (size_t k = 0; k < half; ++k) {
                    auto tw = twiddles_[k * step];
                    if (inverse) tw = std::conj(tw);
                    const auto u = buf[i + k];
                    const auto v = buf[i + k + half] * tw;
                    buf[i + k] = u + v;
                    buf[i + k + half] = u - v;
                }
            }
        }

        if (inverse) {
            const float invN = 1.0f / static_cast<float>(n);
            for (size_t i = 0; i < n; ++i)
                buf[i] *= invN;
        }
    }

    template <typename BinTransformFn>
    float processSample(float inA, float inB, BinTransformFn&& transformFn) noexcept
    {
        if (fftSize_ == 0) return inA;

        inRingA_[inWritePos_] = inA;
        inRingB_[inWritePos_] = inB;
        inWritePos_ = (inWritePos_ + 1) & (fftSize_ - 1);

        if (++hopCounter_ >= hopSize_) {
            hopCounter_ = 0;
            for (size_t i = 0; i < fftSize_; ++i) {
                const size_t rIdx = (inWritePos_ + i) & (fftSize_ - 1);
                fftWorkA_[i] = {inRingA_[rIdx] * window_[i], 0.0f};
                fftWorkB_[i] = {inRingB_[rIdx] * window_[i], 0.0f};
            }
            computeFft(fftWorkA_, false);
            computeFft(fftWorkB_, false);

            transformFn(fftWorkA_, fftWorkB_, numBins_, sampleRate_);

            // Reconstruct Hermitian symmetry for real IFFT
            fftWorkA_[0] = {fftWorkA_[0].real(), 0.0f};
            fftWorkA_[fftSize_ / 2] = {fftWorkA_[fftSize_ / 2].real(), 0.0f};
            for (size_t k = 1; k < fftSize_ / 2; ++k)
                fftWorkA_[fftSize_ - k] = std::conj(fftWorkA_[k]);

            computeFft(fftWorkA_, true);

            const size_t outMask = outRing_.size() - 1;
            for (size_t i = 0; i < fftSize_; ++i) {
                const size_t wIdx = (outReadPos_ + i) & outMask;
                outRing_[wIdx] += fftWorkA_[i].real() * window_[i] * olaGain_;
            }
        }

        const size_t outMask = outRing_.size() - 1;
        const float y = outRing_[outReadPos_];
        outRing_[outReadPos_] = 0.0f;
        outReadPos_ = (outReadPos_ + 1) & outMask;
        return std::isfinite(y) ? y : 0.0f;
    }

    // State exposed cleanly for freeze & phase propagation
    std::vector<float> freezeMags_;
    std::vector<float> freezePhases_;
    bool hasFrozenFrame_ = false;
    [[nodiscard]] size_t numBins() const noexcept { return numBins_; }
    [[nodiscard]] size_t fftSize() const noexcept { return fftSize_; }

private:
    static size_t nextPow2(size_t v) noexcept
    {
        size_t p = 1;
        while (p < v) p <<= 1;
        return p;
    }

    double sampleRate_ = 48000.0;
    size_t fftSize_ = kDefaultFftSize;
    size_t hopSize_ = kDefaultFftSize / kHopDiv;
    size_t numBins_ = kDefaultFftSize / 2 + 1;
    float olaGain_ = 1.0f;

    std::vector<size_t> bitRev_;
    std::vector<std::complex<float>> twiddles_;
    std::vector<float> window_;
    std::vector<float> inRingA_;
    std::vector<float> inRingB_;
    std::vector<float> outRing_;
    std::vector<std::complex<float>> fftWorkA_;
    std::vector<std::complex<float>> fftWorkB_;
    size_t inWritePos_ = 0;
    size_t outReadPos_ = 0;
    size_t hopCounter_ = 0;
};

} // namespace plugit::core::dsp
