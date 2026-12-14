#pragma once
#include "plugit/core/CoreVersion.h"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace plugit::core::dsp {

enum class OversampleFilterMode : uint8_t {
    MinimumPhaseIIR = 0,
    LinearPhaseFIR  = 1,
};

// Zero-allocation HIIR-style polyphase half-band IIR oversampler (1x / 2x / 4x / 8x).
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
    static constexpr std::array<float, 4> kCoeffsA = {0.0292248479f, 0.2303456968f,
                                                       0.5132320321f, 0.7897876920f};
    static constexpr std::array<float, 4> kCoeffsB = {0.1110063302f, 0.3693459951f,
                                                       0.6537278572f, 0.9271638358f};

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

// Zero-allocation 63-tap Kaiser (beta=9.0) symmetric linear-phase halfband FIR stage.
// Provides >94 dB stopband attenuation and exact integer roundtrip group delay of 32 input samples
// (when cascaded up -> down across 2x/4x/8x stages, roundtrip latencies are exactly 32 / 48 / 56 samples).
class FirHalfBandStage {
public:
    static constexpr size_t kHalfPairs = 16;
    static constexpr size_t kUpRingSize = 32;
    static constexpr size_t kDownRingSize = 33;

    void reset() noexcept
    {
        upHist_.fill(0.0f);
        downEvenHist_.fill(0.0f);
        downOddHist_.fill(0.0f);
        upWr_ = 0;
        downWr_ = 0;
    }

    inline void processUp2(float in, float& out0, float& out1) noexcept
    {
        upHist_[upWr_] = in;

        float acc = 0.0f;
        for (size_t j = 0; j < kHalfPairs; ++j) {
            const size_t idxA = (upWr_ + kUpRingSize - (15u - j)) & 31u;
            const size_t idxB = (upWr_ + kUpRingSize - (16u + j)) & 31u;
            acc += kHalfBandPairs[j] * (upHist_[idxA] + upHist_[idxB]);
        }
        out0 = 2.0f * acc;
        out1 = upHist_[(upWr_ + kUpRingSize - 15u) & 31u];
        upWr_ = (upWr_ + 1u) & 31u;
    }

    inline float processDown2(float in0, float in1) noexcept
    {
        downEvenHist_[downWr_] = in0;
        downOddHist_[downWr_] = in1;

        float acc = 0.0f;
        for (size_t j = 0; j < kHalfPairs; ++j) {
            const size_t idxA = (downWr_ + kDownRingSize - (16u - j)) % kDownRingSize;
            const size_t idxB = (downWr_ + kDownRingSize - (17u + j)) % kDownRingSize;
            acc += kHalfBandPairs[j] * (downEvenHist_[idxA] + downEvenHist_[idxB]);
        }
        const float center = 0.5f * downOddHist_[(downWr_ + kDownRingSize - 17u) % kDownRingSize];
        downWr_ = (downWr_ + 1u) % kDownRingSize;
        return acc + center;
    }

private:
    static constexpr std::array<float, kHalfPairs> kHalfBandPairs = {
        0.31690689798593075f,
        -0.10196148881866066f,
        0.056971316252498128f,
        -0.036531174570313067f,
        0.024554242336781797f,
        -0.016680226481742066f,
        0.011228384473108132f,
        -0.0073904716214952164f,
        0.00470394337127974f,
        -0.0028635174313489009f,
        0.001645846551686076f,
        -0.00087787092095691814f,
        0.00042322866901646462f,
        -0.00017597211797689902f,
        5.6757171546194715e-05f,
        -9.3893100074124437e-06f,
    };

    std::array<float, kUpRingSize> upHist_{};
    std::array<float, kDownRingSize> downEvenHist_{};
    std::array<float, kDownRingSize> downOddHist_{};
    size_t upWr_ = 0;
    size_t downWr_ = 0;
};

// Stereo 1x / 2x / 4x / 8x zero-allocation oversampler for kSubBlockSize buffers.
// Supports selectable minimum-phase HIIR IIR or linear-phase Kaiser FIR halfband stages.
class StereoOversampler {
public:
    static constexpr size_t kMaxFactor = 8;

    void setFilterMode(OversampleFilterMode mode) noexcept
    {
        if (filterMode_ != mode) {
            filterMode_ = mode;
            reset();
        }
    }

    [[nodiscard]] OversampleFilterMode filterMode() const noexcept { return filterMode_; }

    void reset() noexcept
    {
        for (auto& s : stageL_) s.reset();
        for (auto& s : stageR_) s.reset();
        for (auto& s : firL_) s.reset();
        for (auto& s : firR_) s.reset();
        bufL1_.fill(0.0f);
        bufR1_.fill(0.0f);
        bufL2_.fill(0.0f);
        bufR2_.fill(0.0f);
        bufL3_.fill(0.0f);
        bufR3_.fill(0.0f);
    }

    [[nodiscard]] static constexpr size_t clampFactor(int factor) noexcept
    {
        if (factor >= 8) return 8;
        if (factor >= 4) return 4;
        if (factor >= 2) return 2;
        return 1;
    }

    [[nodiscard]] static constexpr size_t latencySamples(
        int factor,
        OversampleFilterMode mode = OversampleFilterMode::MinimumPhaseIIR) noexcept
    {
        const size_t f = clampFactor(factor);
        if (mode == OversampleFilterMode::LinearPhaseFIR) {
            if (f == 8) return 56;
            if (f == 4) return 48;
            if (f == 2) return 32;
            return 0;
        }
        if (f == 8) return 7;
        if (f == 4) return 3;
        if (f == 2) return 1;
        return 0;
    }

    [[nodiscard]] size_t latencyForFactor(int factor) const noexcept
    {
        return latencySamples(factor, filterMode_);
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

        if (filterMode_ == OversampleFilterMode::LinearPhaseFIR) {
            processWithStages(firL_, firR_, factor, count, inL, inR, outL, outR, std::forward<Fn>(fn));
        } else {
            processWithStages(stageL_, stageR_, factor, count, inL, inR, outL, outR, std::forward<Fn>(fn));
        }
    }

    // Decimate an already-oversampled buffer (length baseCount * factor) back to 1x (length baseCount).
    void decimateStereo(int requestedFactor, size_t baseCount, const float* osL, const float* osR,
                        float* outL, float* outR) noexcept
    {
        const size_t count = std::min(baseCount, kSubBlockSize);
        const size_t factor = clampFactor(requestedFactor);
        if (factor == 1) {
            std::copy_n(osL, count, outL);
            std::copy_n(osR, count, outR);
            return;
        }
        if (filterMode_ == OversampleFilterMode::LinearPhaseFIR) {
            decimateWithStages(firL_, firR_, factor, count, osL, osR, outL, outR);
        } else {
            decimateWithStages(stageL_, stageR_, factor, count, osL, osR, outL, outR);
        }
    }

private:
    template <typename StageT>
    void decimateWithStages(
        std::array<StageT, 3>& sL,
        std::array<StageT, 3>& sR,
        size_t factor,
        size_t count,
        const float* osL,
        const float* osR,
        float* outL,
        float* outR) noexcept
    {
        if (factor == 2) {
            for (size_t i = 0; i < count; ++i) {
                outL[i] = sL[0].processDown2(osL[2 * i], osL[2 * i + 1]);
                outR[i] = sR[0].processDown2(osR[2 * i], osR[2 * i + 1]);
            }
            return;
        }
        if (factor == 4) {
            for (size_t i = 0; i < count * 2; ++i) {
                bufL1_[i] = sL[1].processDown2(osL[2 * i], osL[2 * i + 1]);
                bufR1_[i] = sR[1].processDown2(osR[2 * i], osR[2 * i + 1]);
            }
            for (size_t i = 0; i < count; ++i) {
                outL[i] = sL[0].processDown2(bufL1_[2 * i], bufL1_[2 * i + 1]);
                outR[i] = sR[0].processDown2(bufR1_[2 * i], bufR1_[2 * i + 1]);
            }
            return;
        }
        for (size_t i = 0; i < count * 4; ++i) {
            bufL2_[i] = sL[2].processDown2(osL[2 * i], osL[2 * i + 1]);
            bufR2_[i] = sR[2].processDown2(osR[2 * i], osR[2 * i + 1]);
        }
        for (size_t i = 0; i < count * 2; ++i) {
            bufL1_[i] = sL[1].processDown2(bufL2_[2 * i], bufL2_[2 * i + 1]);
            bufR1_[i] = sR[1].processDown2(bufR2_[2 * i], bufR2_[2 * i + 1]);
        }
        for (size_t i = 0; i < count; ++i) {
            outL[i] = sL[0].processDown2(bufL1_[2 * i], bufL1_[2 * i + 1]);
            outR[i] = sR[0].processDown2(bufR1_[2 * i], bufR1_[2 * i + 1]);
        }
    }
    template <typename StageT, typename Fn>
    void processWithStages(
        std::array<StageT, 3>& sL,
        std::array<StageT, 3>& sR,
        size_t factor,
        size_t count,
        const float* inL,
        const float* inR,
        float* outL,
        float* outR,
        Fn&& fn) noexcept
    {
        if (factor == 2) {
            for (size_t i = 0; i < count; ++i) {
                sL[0].processUp2(inL[i], bufL1_[2 * i], bufL1_[2 * i + 1]);
                sR[0].processUp2(inR[i], bufR1_[2 * i], bufR1_[2 * i + 1]);
            }
            fn(count * 2, bufL1_.data(), bufR1_.data());
            for (size_t i = 0; i < count; ++i) {
                outL[i] = sL[0].processDown2(bufL1_[2 * i], bufL1_[2 * i + 1]);
                outR[i] = sR[0].processDown2(bufR1_[2 * i], bufR1_[2 * i + 1]);
            }
            return;
        }

        if (factor == 4) {
            for (size_t i = 0; i < count; ++i) {
                sL[0].processUp2(inL[i], bufL1_[2 * i], bufL1_[2 * i + 1]);
                sR[0].processUp2(inR[i], bufR1_[2 * i], bufR1_[2 * i + 1]);
            }
            for (size_t i = 0; i < count * 2; ++i) {
                sL[1].processUp2(bufL1_[i], bufL2_[2 * i], bufL2_[2 * i + 1]);
                sR[1].processUp2(bufR1_[i], bufR2_[2 * i], bufR2_[2 * i + 1]);
            }
            fn(count * 4, bufL2_.data(), bufR2_.data());
            for (size_t i = 0; i < count * 2; ++i) {
                bufL1_[i] = sL[1].processDown2(bufL2_[2 * i], bufL2_[2 * i + 1]);
                bufR1_[i] = sR[1].processDown2(bufR2_[2 * i], bufR2_[2 * i + 1]);
            }
            for (size_t i = 0; i < count; ++i) {
                outL[i] = sL[0].processDown2(bufL1_[2 * i], bufL1_[2 * i + 1]);
                outR[i] = sR[0].processDown2(bufR1_[2 * i], bufR1_[2 * i + 1]);
            }
            return;
        }

        // 8x: stage 0 (2x) -> stage 1 (4x) -> stage 2 (8x)
        for (size_t i = 0; i < count; ++i) {
            sL[0].processUp2(inL[i], bufL1_[2 * i], bufL1_[2 * i + 1]);
            sR[0].processUp2(inR[i], bufR1_[2 * i], bufR1_[2 * i + 1]);
        }
        for (size_t i = 0; i < count * 2; ++i) {
            sL[1].processUp2(bufL1_[i], bufL2_[2 * i], bufL2_[2 * i + 1]);
            sR[1].processUp2(bufR1_[i], bufR2_[2 * i], bufR2_[2 * i + 1]);
        }
        for (size_t i = 0; i < count * 4; ++i) {
            sL[2].processUp2(bufL2_[i], bufL3_[2 * i], bufL3_[2 * i + 1]);
            sR[2].processUp2(bufR2_[i], bufR3_[2 * i], bufR3_[2 * i + 1]);
        }
        fn(count * 8, bufL3_.data(), bufR3_.data());
        for (size_t i = 0; i < count * 4; ++i) {
            bufL2_[i] = sL[2].processDown2(bufL3_[2 * i], bufL3_[2 * i + 1]);
            bufR2_[i] = sR[2].processDown2(bufR3_[2 * i], bufR3_[2 * i + 1]);
        }
        for (size_t i = 0; i < count * 2; ++i) {
            bufL1_[i] = sL[1].processDown2(bufL2_[2 * i], bufL2_[2 * i + 1]);
            bufR1_[i] = sR[1].processDown2(bufR2_[2 * i], bufR2_[2 * i + 1]);
        }
        for (size_t i = 0; i < count; ++i) {
            outL[i] = sL[0].processDown2(bufL1_[2 * i], bufL1_[2 * i + 1]);
            outR[i] = sR[0].processDown2(bufR1_[2 * i], bufR1_[2 * i + 1]);
        }
    }

    OversampleFilterMode filterMode_ = OversampleFilterMode::MinimumPhaseIIR;
    std::array<PolyphaseHalfBandStage, 3> stageL_{};
    std::array<PolyphaseHalfBandStage, 3> stageR_{};
    std::array<FirHalfBandStage, 3> firL_{};
    std::array<FirHalfBandStage, 3> firR_{};
    std::array<float, kSubBlockSize * 2> bufL1_{};
    std::array<float, kSubBlockSize * 2> bufR1_{};
    std::array<float, kSubBlockSize * 4> bufL2_{};
    std::array<float, kSubBlockSize * 4> bufR2_{};
    std::array<float, kSubBlockSize * 8> bufL3_{};
    std::array<float, kSubBlockSize * 8> bufR3_{};
};

} // namespace plugit::core::dsp