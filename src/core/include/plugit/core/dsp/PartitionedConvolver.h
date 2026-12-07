#pragma once
#include "plugit/core/CoreVersion.h"
#include "plugit/core/dsp/DspMath.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace plugit::core::dsp {

// Zero-allocation in-place radix-2 Cooley-Tukey FFT/IFFT for N <= 2048.
template <size_t MaxN>
struct FixedRadix2Fft {
    static void transform(std::array<float, MaxN>& real, std::array<float, MaxN>& imag, size_t n, bool inverse) noexcept
    {
        if (n < 2 || n > MaxN || (n & (n - 1)) != 0)
            return;

        // Bit-reversal permutation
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
};

// Uniform-Partitioned 128-tap Stereo Overlap-Add Convolver:
// PartSize = 64 (= kSubBlockSize), FFT N = 128, NumParts = 128 -> 8,192-sample IRs with 0-sample latency!
class PartitionedStereoConvolver {
public:
    static constexpr size_t kPartSize = 64;
    static constexpr size_t kFftSize = 128;
    static constexpr size_t kNumParts = 128; // 128 * 64 = 8192 samples (~170 ms dense stereo partitioned IR)
    static constexpr size_t kNumSlots = 6;   // Slots 0..4 synthetic presets + Slot 5 custom WAV IR
    static constexpr size_t kPreDelayMax = 4096;

    void reset() noexcept
    {
        if (!storage_)
            return;
        for (auto& p : storage_->fdlLReal) p.fill(0.0f);
        for (auto& p : storage_->fdlLImag) p.fill(0.0f);
        for (auto& p : storage_->fdlRReal) p.fill(0.0f);
        for (auto& p : storage_->fdlRImag) p.fill(0.0f);
        storage_->overlapL.fill(0.0f);
        storage_->overlapR.fill(0.0f);
        storage_->preDelayL.fill(0.0f);
        storage_->preDelayR.fill(0.0f);
        preWrite_ = 0;
        fdlHead_ = 0;
        dampStateL_ = 0.0f;
        dampStateR_ = 0.0f;
    }

    // Pre-bake all 5 synthetic presets into slots 0..4 on prepare (Message Thread only).
    void prebakeAllPresets(float decaySec, float stereoWidth, double sampleRate)
    {
        ensureStorage();
        for (int p = 0; p < 5; ++p)
            bakeSyntheticIntoSlot(static_cast<size_t>(p), p, decaySec, stereoWidth, sampleRate);
        if (!customWavLoaded_)
            storage_->irBanks[5] = storage_->irBanks[0];
    }

    // Generate or update deterministic synthetic stereo IR partition spectra into the given slot (Message Thread).
    void loadSyntheticIr(int presetKind, float decaySec, float stereoWidth, double sampleRate)
    {
        ensureStorage();
        const int clamped = std::clamp(presetKind, 0, static_cast<int>(kNumSlots - 1));
        if (clamped < 5)
            bakeSyntheticIntoSlot(static_cast<size_t>(clamped), clamped, decaySec, stereoWidth, sampleRate);
        activePreset_ = clamped;
    }

    // Load a decoded WAV stereo IR into slot 5 (up to 8,192 samples, zero RT allocs after prepare).
    void loadCustomWavIr(std::span<const float> wavL, std::span<const float> wavR, float stereoWidth)
    {
        ensureStorage();
        const size_t totalSamples = kPartSize * kNumParts;
        std::vector<float> irL(totalSamples, 0.0f);
        std::vector<float> irR(totalSamples, 0.0f);
        const size_t nCopy = std::min(totalSamples, wavL.size());
        float energySum = 0.0f;
        for (size_t i = 0; i < nCopy; ++i) {
            const float sL = wavL[i];
            const float sR = (i < wavR.size()) ? wavR[i] : sL;
            const float mid = 0.5f * (sL + sR);
            const float side = 0.5f * (sL - sR) * stereoWidth;
            irL[i] = mid + side;
            irR[i] = mid - side;
            energySum += irL[i] * irL[i] + irR[i] * irR[i];
        }
        if (nCopy == 0)
            irL[0] = irR[0] = 1.0f;
        bakeTimeDomainIrToSlot(5, irL, irR, (energySum > 1.0e-6f) ? (1.0f / std::sqrt(energySum * 0.5f)) : 1.0f);
        customWavLoaded_ = (nCopy > 0);
    }

    void processStereoSubBlock(size_t n, const float* inL, const float* inR, float* outL, float* outR,
                               size_t preDelaySamples, float dampCoeff, float wetMix, float dryMix,
                               int presetSlot = -1) noexcept
    {
        const size_t count = std::min(n, kPartSize);
        if (!storage_) {
            for (size_t i = 0; i < count; ++i) {
                outL[i] = sanitizeAudio(inL[i]);
                outR[i] = sanitizeAudio(inR[i]);
            }
            return;
        }
        const size_t slot = static_cast<size_t>(std::clamp(presetSlot >= 0 ? presetSlot : activePreset_, 0, static_cast<int>(kNumSlots - 1)));
        const auto& bank = storage_->irBanks[slot];
        const size_t preDelay = std::min(preDelaySamples, kPreDelayMax - 1);

        std::array<float, kPartSize> pdInL{};
        std::array<float, kPartSize> pdInR{};
        for (size_t i = 0; i < count; ++i) {
            storage_->preDelayL[preWrite_] = inL[i];
            storage_->preDelayR[preWrite_] = inR[i];
            const size_t rIdx = (preWrite_ + kPreDelayMax - preDelay) % kPreDelayMax;
            pdInL[i] = storage_->preDelayL[rIdx];
            pdInR[i] = storage_->preDelayR[rIdx];
            preWrite_ = (preWrite_ + 1) % kPreDelayMax;
        }

        storage_->fdlLReal[fdlHead_].fill(0.0f);
        storage_->fdlLImag[fdlHead_].fill(0.0f);
        storage_->fdlRReal[fdlHead_].fill(0.0f);
        storage_->fdlRImag[fdlHead_].fill(0.0f);
        for (size_t i = 0; i < count; ++i) {
            storage_->fdlLReal[fdlHead_][i] = pdInL[i];
            storage_->fdlRReal[fdlHead_][i] = pdInR[i];
        }
        FixedRadix2Fft<kFftSize>::transform(storage_->fdlLReal[fdlHead_], storage_->fdlLImag[fdlHead_], kFftSize, false);
        FixedRadix2Fft<kFftSize>::transform(storage_->fdlRReal[fdlHead_], storage_->fdlRImag[fdlHead_], kFftSize, false);

        std::array<float, kFftSize> accLReal{};
        std::array<float, kFftSize> accLImag{};
        std::array<float, kFftSize> accRReal{};
        std::array<float, kFftSize> accRImag{};

        for (size_t p = 0; p < kNumParts; ++p) {
            const size_t fdlIdx = (fdlHead_ + kNumParts - p) % kNumParts;
            const auto& xLR = storage_->fdlLReal[fdlIdx];
            const auto& xLI = storage_->fdlLImag[fdlIdx];
            const auto& hLR = bank.irLReal[p];
            const auto& hLI = bank.irLImag[p];
            const auto& xRR = storage_->fdlRReal[fdlIdx];
            const auto& xRI = storage_->fdlRImag[fdlIdx];
            const auto& hRR = bank.irRReal[p];
            const auto& hRI = bank.irRImag[p];
            for (size_t k = 0; k < kFftSize; ++k) {
                accLReal[k] += xLR[k] * hLR[k] - xLI[k] * hLI[k];
                accLImag[k] += xLR[k] * hLI[k] + xLI[k] * hLR[k];
                accRReal[k] += xRR[k] * hRR[k] - xRI[k] * hRI[k];
                accRImag[k] += xRR[k] * hRI[k] + xRI[k] * hRR[k];
            }
        }

        FixedRadix2Fft<kFftSize>::transform(accLReal, accLImag, kFftSize, true);
        FixedRadix2Fft<kFftSize>::transform(accRReal, accRImag, kFftSize, true);

        const float d = std::clamp(dampCoeff, 0.0f, 0.95f);
        for (size_t i = 0; i < count; ++i) {
            float wL = accLReal[i] + storage_->overlapL[i];
            float wR = accRReal[i] + storage_->overlapR[i];
            dampStateL_ = wL * (1.0f - d) + dampStateL_ * d;
            dampStateR_ = wR * (1.0f - d) + dampStateR_ * d;
            outL[i] = sanitizeAudio(inL[i] * dryMix + dampStateL_ * wetMix);
            outR[i] = sanitizeAudio(inR[i] * dryMix + dampStateR_ * wetMix);
        }
        for (size_t i = 0; i < kPartSize; ++i) {
            storage_->overlapL[i] = accLReal[i + kPartSize];
            storage_->overlapR[i] = accRReal[i + kPartSize];
        }
        fdlHead_ = (fdlHead_ + 1) % kNumParts;
    }

private:
    struct IrBank {
        std::array<std::array<float, kFftSize>, kNumParts> irLReal{};
        std::array<std::array<float, kFftSize>, kNumParts> irLImag{};
        std::array<std::array<float, kFftSize>, kNumParts> irRReal{};
        std::array<std::array<float, kFftSize>, kNumParts> irRImag{};
    };

    struct Storage {
        std::array<IrBank, kNumSlots> irBanks{};
        std::array<std::array<float, kFftSize>, kNumParts> fdlLReal{};
        std::array<std::array<float, kFftSize>, kNumParts> fdlLImag{};
        std::array<std::array<float, kFftSize>, kNumParts> fdlRReal{};
        std::array<std::array<float, kFftSize>, kNumParts> fdlRImag{};
        std::array<float, kPartSize> overlapL{};
        std::array<float, kPartSize> overlapR{};
        std::array<float, kPreDelayMax> preDelayL{};
        std::array<float, kPreDelayMax> preDelayR{};
    };

    void ensureStorage()
    {
        if (!storage_)
            storage_ = std::make_unique<Storage>();
    }

    void bakeTimeDomainIrToSlot(size_t slot, const std::vector<float>& irL, const std::vector<float>& irR, float norm)
    {
        auto& bank = storage_->irBanks[slot];
        std::array<float, kFftSize> fftR{};
        std::array<float, kFftSize> fftI{};
        for (size_t p = 0; p < kNumParts; ++p) {
            fftR.fill(0.0f);
            fftI.fill(0.0f);
            for (size_t k = 0; k < kPartSize; ++k)
                fftR[k] = irL[p * kPartSize + k] * norm;
            FixedRadix2Fft<kFftSize>::transform(fftR, fftI, kFftSize, false);
            bank.irLReal[p] = fftR;
            bank.irLImag[p] = fftI;

            fftR.fill(0.0f);
            fftI.fill(0.0f);
            for (size_t k = 0; k < kPartSize; ++k)
                fftR[k] = irR[p * kPartSize + k] * norm;
            FixedRadix2Fft<kFftSize>::transform(fftR, fftI, kFftSize, false);
            bank.irRReal[p] = fftR;
            bank.irRImag[p] = fftI;
        }
    }

    void bakeSyntheticIntoSlot(size_t slot, int presetKind, float decaySec, float stereoWidth, double sampleRate)
    {
        const float sr = static_cast<float>(std::max(8000.0, sampleRate));
        const float decaySamples = std::max(64.0f, decaySec * sr);
        uint32_t rng = 0x9e3779b9u ^ static_cast<uint32_t>(presetKind * 7919);
        auto nextRand = [&rng]() noexcept -> float {
            rng = rng * 1664525u + 1013904223u;
            return (static_cast<float>(rng >> 8) * (1.0f / 8388608.0f)) - 1.0f;
        };

        const size_t totalSamples = kPartSize * kNumParts;
        std::vector<float> irL(totalSamples, 0.0f);
        std::vector<float> irR(totalSamples, 0.0f);
        float energySum = 0.0f;

        for (size_t i = 0; i < totalSamples; ++i) {
            const float tNorm = static_cast<float>(i) / static_cast<float>(totalSamples);
            const float env = std::exp(-static_cast<float>(i) / (decaySamples * 0.14f + 128.0f));
            float sL = nextRand() * env;
            float sR = nextRand() * env;

            if (presetKind == 1) {
                const float body = std::sin(static_cast<float>(i) * 0.24f) * 0.6f + std::sin(static_cast<float>(i) * 0.53f) * 0.35f;
                sL = (sL * 0.35f + body * std::exp(-tNorm * 14.0f)) * (1.0f - tNorm * 0.6f);
                sR = sL * (1.0f - 0.15f * stereoWidth) + sR * 0.15f * stereoWidth;
            } else if (presetKind == 2) {
                sL = 0.0f;
                sR = 0.0f;
                if (i == 0) { sL = 0.7f; sR = 0.7f; }
                else if (i % 97 == 13 || i % 151 == 7 || i % 223 == 19) {
                    sL = nextRand() * env * 0.55f;
                    sR = nextRand() * env * 0.55f;
                }
            } else if (presetKind == 3) {
                const float chirp = std::sin(static_cast<float>(i) * (0.09f + 0.25f * tNorm));
                sL = (sL * 0.45f + chirp * 0.55f) * env;
                sR = (sR * 0.45f + chirp * 0.55f) * env;
            } else if (presetKind == 4) {
                const float revEnv = tNorm * tNorm * (1.0f - 0.05f * tNorm);
                sL = nextRand() * revEnv;
                sR = nextRand() * revEnv;
            }

            const float mid = 0.5f * (sL + sR);
            const float side = 0.5f * (sL - sR) * stereoWidth;
            irL[i] = mid + side;
            irR[i] = mid - side;
            energySum += irL[i] * irL[i] + irR[i] * irR[i];
        }

        const float norm = (energySum > 1.0e-6f) ? (1.0f / std::sqrt(energySum * 0.5f)) : 1.0f;
        bakeTimeDomainIrToSlot(slot, irL, irR, norm);
    }

    std::unique_ptr<Storage> storage_;
    size_t preWrite_ = 0;
    size_t fdlHead_ = 0;
    float dampStateL_ = 0.0f;
    float dampStateR_ = 0.0f;
    int activePreset_ = 0;
    bool customWavLoaded_ = false;
};

} // namespace plugit::core::dsp
