#pragma once
#include "plugit/core/CoreVersion.h"
#include <algorithm>
#include <array>
#include <cstddef>
#include <span>

namespace plugit::core::dsp {

// Zero-allocation HIIR-style polyphase half-band IIR oversampler (1x / 2x / 4x).
// Provides >90 dB stopband rejection per stage with zero heap allocation on audio thread.
class PolyphaseHalfBandStage {
public:
    static constexpr size_t kStagesA = 4;
    static constexpr size_t kStagesB = 4;

    void reset() noexcept
    {
        stateA_.fill(0.0f);
        stateB_.fill(0.0f);
        upPrev_.fill(0.0f);
        stateB2_.fill(0.0f);
        downDelay_ = 0.0f;
    }

    // 1 input sample -> 2 upsampled samples (zero-stuffed halfband polyphase interpolation)
    inline void processUp2(float in, float& out0, float& out1) noexcept
    {
        out0 = processAllpassChain(in, kCoeffsA, stateA_);
        out1 = processAllpassChain(in, kCoeffsB, stateB_);
    }

    // 2 oversampled samples -> 1 decimated sample
    inline float processDown2(float in0, float in1) noexcept
    {
        const float y0 = processAllpassChain(in0, kCoeffsB, upPrev_);
        const float y1 = processAllpassChain(in1, kCoeffsA, stateB2_);
        const float out = 0.5f * (y0 + y1);
        downDelay_ = out;
        return out;
    }

private:
    static constexpr std::array<float, 4> kCoeffsA = {0.036681502163648017f, 0.2746317593794541f,
                                                       0.5610986978791948f, 0.7697418338632270f};
    static constexpr std::array<float, 4> kCoeffsB = {0.13654762463195771f, 0.42313861743656667f,
                                                       0.6775400499741616f, 0.8887518534824938f};

    static inline float processAllpassChain(float x, const std::array<float, 4>& c, std::array<float, 4>& z) noexcept
    {
        float v = x;
        for (size_t i = 0; i < 4; ++i) {
            const float w = v - c[i] * z[i];
            const float apOut = c[i] * w + z[i];
            z[i] = w;
            v = apOut;
        }
        return v;
    }

    std::array<float, 4> stateA_{};
    std::array<float, 4> stateB_{};
    std::array<float, 4> upPrev_{};
    std::array<float, 4> stateB2_{};
    float downDelay_ = 0.0f;
};

// Stereo 1x / 2x / 4x zero-allocation oversampler for kSubBlockSize buffers.
class StereoOversampler {
public:
    static constexpr size_t kMaxFactor = 4;

    void reset() noexcept
    {
        for (auto& s : stageL_) s.reset();
        for (auto& s : stageR_) s.reset();
        bufL1_.fill(0.0f);
        bufR1_.fill(0.0f);
        bufL2_.fill(0.0f);
        bufR2_.fill(0.0f);
    }

    [[nodiscard]] static constexpr size_t clampFactor(int factor) noexcept
    {
        if (factor >= 4) return 4;
        if (factor >= 2) return 2;
        return 1;
    }

    [[nodiscard]] static constexpr size_t latencySamples(int factor) noexcept
    {
        const size_t f = clampFactor(factor);
        if (f == 4) return 3;
        if (f == 2) return 1;
        return 0;
    }

    // Fn signature: void(size_t oversampledCount, float* bufL, float* bufR)
    template <typename Fn>
    void processStereo(int requestedFactor, size_t n, const float* inL, const float* inR,
                       float* outL, float* outR, Fn&& fn) noexcept
    {
        const size_t count = std::min(n, kSubBlockSize);
        const size_t factor = clampFactor(requestedFactor);

        if (factor == 1) {
            std::copy_n(inL, count, bufL1_.data());
            std::copy_n(inR, count, bufR1_.data());
            fn(count, bufL1_.data(), bufR1_.data());
            std::copy_n(bufL1_.data(), count, outL);
            std::copy_n(bufR1_.data(), count, outR);
            return;
        }

        if (factor == 2) {
            for (size_t i = 0; i < count; ++i) {
                stageL_[0].processUp2(inL[i], bufL1_[2 * i], bufL1_[2 * i + 1]);
                stageR_[0].processUp2(inR[i], bufR1_[2 * i], bufR1_[2 * i + 1]);
            }
            fn(count * 2, bufL1_.data(), bufR1_.data());
            for (size_t i = 0; i < count; ++i) {
                outL[i] = stageL_[0].processDown2(bufL1_[2 * i], bufL1_[2 * i + 1]);
                outR[i] = stageR_[0].processDown2(bufR1_[2 * i], bufR1_[2 * i + 1]);
            }
            return;
        }

        // 4x: 2x stage 0 -> 2x stage 1
        for (size_t i = 0; i < count; ++i) {
            stageL_[0].processUp2(inL[i], bufL1_[2 * i], bufL1_[2 * i + 1]);
            stageR_[0].processUp2(inR[i], bufR1_[2 * i], bufR1_[2 * i + 1]);
        }
        for (size_t i = 0; i < count * 2; ++i) {
            stageL_[1].processUp2(bufL1_[i], bufL2_[2 * i], bufL2_[2 * i + 1]);
            stageR_[1].processUp2(bufR1_[i], bufR2_[2 * i], bufR2_[2 * i + 1]);
        }
        fn(count * 4, bufL2_.data(), bufR2_.data());
        for (size_t i = 0; i < count * 2; ++i) {
            bufL1_[i] = stageL_[1].processDown2(bufL2_[2 * i], bufL2_[2 * i + 1]);
            bufR1_[i] = stageR_[1].processDown2(bufR2_[2 * i], bufR2_[2 * i + 1]);
        }
        for (size_t i = 0; i < count; ++i) {
            outL[i] = stageL_[0].processDown2(bufL1_[2 * i], bufL1_[2 * i + 1]);
            outR[i] = stageR_[0].processDown2(bufR1_[2 * i], bufR1_[2 * i + 1]);
        }
    }

private:
    std::array<PolyphaseHalfBandStage, 2> stageL_{};
    std::array<PolyphaseHalfBandStage, 2> stageR_{};
    std::array<float, kSubBlockSize * 2> bufL1_{};
    std::array<float, kSubBlockSize * 2> bufR1_{};
    std::array<float, kSubBlockSize * 4> bufL2_{};
    std::array<float, kSubBlockSize * 4> bufR2_{};
};

} // namespace plugit::core::dsp
