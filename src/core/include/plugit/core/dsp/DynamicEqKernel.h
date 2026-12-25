#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <cstddef>
#include <cstdint>

namespace plugit::core::dsp {

inline constexpr size_t kDynamicEqMaxBands = 24;
inline constexpr size_t kDynamicEqMaxStages = 4;
inline constexpr double kDynEqPi = 3.14159265358979323846;

enum class DynEqBandType : uint8_t {
    Bell = 0,
    LowShelf = 1,
    HighShelf = 2,
    LowCut = 3,
    HighCut = 4,
    Notch = 5,
    BandPass = 6,
    TiltShelf = 7
};

enum class DynEqStereoMode : uint8_t {
    Stereo = 0,
    Left = 1,
    Right = 2,
    Mid = 3,
    Side = 4
};

enum class DynEqSlope : uint8_t {
    Db6 = 0,
    Db12 = 1,
    Db18 = 2,
    Db24 = 3,
    Db36 = 4,
    Db48 = 5
};

struct DynEqBandParams {
    bool enabled = false;
    DynEqBandType type = DynEqBandType::Bell;
    float freqHz = 1000.0f;
    float gainDb = 0.0f;
    float q = 1.0f;
    float dynRangeDb = 0.0f;
    float dynThreshDb = -18.0f;
    DynEqStereoMode stereoMode = DynEqStereoMode::Stereo;
    bool solo = false;
    DynEqSlope slope = DynEqSlope::Db12;
};

struct DynEqBiquadCoeffs {
    double b0 = 1.0, b1 = 0.0, b2 = 0.0;
    double a1 = 0.0, a2 = 0.0;
};

struct DynEqStagePlan {
    int numStages = 1;
    std::array<DynEqBiquadCoeffs, kDynamicEqMaxStages> stages{};
};

[[nodiscard]] inline DynEqBiquadCoeffs computeDynEq1stOrderCoeffs(
    DynEqBandType type,
    double freqHz,
    double gainDb,
    double sampleRate) noexcept
{
    const double sr = std::max(8000.0, sampleRate);
    const double fc = std::clamp(freqHz, 15.0, sr * 0.49);
    const double k = std::tan(kDynEqPi * fc / sr);
    const double clampedGain = std::clamp(gainDb, -24.0, 24.0);
    const double A = std::pow(10.0, clampedGain / 20.0);

    double b0 = 1.0, b1 = 0.0, a0 = 1.0, a1 = 0.0;
    if (type == DynEqBandType::LowCut) {
        a0 = 1.0 + k;
        b0 = 1.0;
        b1 = -1.0;
        a1 = k - 1.0;
    } else if (type == DynEqBandType::HighCut) {
        a0 = 1.0 + k;
        b0 = k;
        b1 = k;
        a1 = k - 1.0;
    } else if (type == DynEqBandType::LowShelf) {
        const double v = std::sqrt(A);
        b0 = k * v + 1.0 / v;
        b1 = k * v - 1.0 / v;
        a0 = k / v + v;
        a1 = k / v - v;
    } else if (type == DynEqBandType::HighShelf) {
        const double v = std::sqrt(A);
        b0 = v + k;
        b1 = k - v;
        a0 = 1.0 / v + k;
        a1 = k - 1.0 / v;
    } else {
        // Fallback: gentle 1st-order high/low pass isn't appropriate for Bell/Notch/BP/Tilt
        const double inv = 1.0;
        return DynEqBiquadCoeffs{inv, 0.0, 0.0, 0.0, 0.0};
    }

    const double invA0 = 1.0 / (std::abs(a0) > 1e-12 ? a0 : 1.0);
    return DynEqBiquadCoeffs{b0 * invA0, b1 * invA0, 0.0, a1 * invA0, 0.0};
}

[[nodiscard]] inline DynEqBiquadCoeffs computeDynEqCoeffs(
    DynEqBandType type,
    double freqHz,
    double gainDb,
    double q,
    double sampleRate) noexcept
{
    const double sr = std::max(8000.0, sampleRate);
    const double fc = std::clamp(freqHz, 15.0, sr * 0.49);
    const double safeQ = std::clamp(q, 0.1, 18.0);
    const double clampedGain = std::clamp(gainDb, -24.0, 24.0);

    const double w0 = 2.0 * kDynEqPi * fc / sr;
    const double cosW = std::cos(w0);
    const double sinW = std::sin(w0);
    const double alpha = sinW / (2.0 * safeQ);
    const double A = std::pow(10.0, clampedGain / 40.0);

    double b0 = 1.0, b1 = 0.0, b2 = 0.0;
    double a0 = 1.0, a1 = 0.0, a2 = 0.0;

    switch (type) {
    case DynEqBandType::Bell:
        b0 = 1.0 + alpha * A;
        b1 = -2.0 * cosW;
        b2 = 1.0 - alpha * A;
        a0 = 1.0 + alpha / A;
        a1 = -2.0 * cosW;
        a2 = 1.0 - alpha / A;
        break;
    case DynEqBandType::LowShelf: {
        const double sq = 2.0 * std::sqrt(A) * alpha;
        b0 = A * ((A + 1.0) - (A - 1.0) * cosW + sq);
        b1 = 2.0 * A * ((A - 1.0) - (A + 1.0) * cosW);
        b2 = A * ((A + 1.0) - (A - 1.0) * cosW - sq);
        a0 = (A + 1.0) + (A - 1.0) * cosW + sq;
        a1 = -2.0 * ((A - 1.0) + (A + 1.0) * cosW);
        a2 = (A + 1.0) + (A - 1.0) * cosW - sq;
        break;
    }
    case DynEqBandType::HighShelf: {
        const double sq = 2.0 * std::sqrt(A) * alpha;
        b0 = A * ((A + 1.0) + (A - 1.0) * cosW + sq);
        b1 = -2.0 * A * ((A - 1.0) + (A + 1.0) * cosW);
        b2 = A * ((A + 1.0) + (A - 1.0) * cosW - sq);
        a0 = (A + 1.0) - (A - 1.0) * cosW + sq;
        a1 = 2.0 * ((A - 1.0) - (A + 1.0) * cosW);
        a2 = (A + 1.0) - (A - 1.0) * cosW - sq;
        break;
    }
    case DynEqBandType::LowCut:
        b0 = (1.0 + cosW) * 0.5;
        b1 = -(1.0 + cosW);
        b2 = (1.0 + cosW) * 0.5;
        a0 = 1.0 + alpha;
        a1 = -2.0 * cosW;
        a2 = 1.0 - alpha;
        break;
    case DynEqBandType::HighCut:
        b0 = (1.0 - cosW) * 0.5;
        b1 = 1.0 - cosW;
        b2 = (1.0 - cosW) * 0.5;
        a0 = 1.0 + alpha;
        a1 = -2.0 * cosW;
        a2 = 1.0 - alpha;
        break;
    case DynEqBandType::Notch:
        b0 = 1.0;
        b1 = -2.0 * cosW;
        b2 = 1.0;
        a0 = 1.0 + alpha;
        a1 = -2.0 * cosW;
        a2 = 1.0 - alpha;
        break;
    case DynEqBandType::BandPass:
        b0 = alpha;
        b1 = 0.0;
        b2 = -alpha;
        a0 = 1.0 + alpha;
        a1 = -2.0 * cosW;
        a2 = 1.0 - alpha;
        break;
    case DynEqBandType::TiltShelf: {
        const double A_half = std::pow(10.0, (clampedGain * 0.5) / 40.0);
        const double sq = 2.0 * std::sqrt(A_half) * alpha;
        const double invA = 1.0 / std::sqrt(A_half);
        b0 = invA * A_half * ((A_half + 1.0) + (A_half - 1.0) * cosW + sq);
        b1 = invA * -2.0 * A_half * ((A_half - 1.0) + (A_half + 1.0) * cosW);
        b2 = invA * A_half * ((A_half + 1.0) + (A_half - 1.0) * cosW - sq);
        a0 = (A_half + 1.0) - (A_half - 1.0) * cosW + sq;
        a1 = 2.0 * ((A_half - 1.0) - (A_half + 1.0) * cosW);
        a2 = (A_half + 1.0) - (A_half - 1.0) * cosW - sq;
        break;
    }
    }

    const double invA0 = 1.0 / (std::abs(a0) > 1e-12 ? a0 : 1.0);
    return DynEqBiquadCoeffs{b0 * invA0, b1 * invA0, b2 * invA0, a1 * invA0, a2 * invA0};
}

[[nodiscard]] inline DynEqStagePlan computeDynEqStagePlan(
    DynEqBandType type,
    DynEqSlope slope,
    double freqHz,
    double gainDb,
    double q,
    double sampleRate) noexcept
{
    DynEqStagePlan plan{};
    const bool isCut = (type == DynEqBandType::LowCut || type == DynEqBandType::HighCut);
    const bool isShelf = (type == DynEqBandType::LowShelf || type == DynEqBandType::HighShelf);

    if (!isCut && !isShelf) {
        // Bell / Notch / BandPass / TiltShelf remain single-stage biquad with optional steeper cascade for 24-48 dB
        if (type == DynEqBandType::BandPass || type == DynEqBandType::Notch) {
            const int cnt = (slope == DynEqSlope::Db48) ? 4
                          : (slope == DynEqSlope::Db36) ? 3
                          : (slope == DynEqSlope::Db24) ? 2 : 1;
            plan.numStages = cnt;
            const auto c = computeDynEqCoeffs(type, freqHz, gainDb, q, sampleRate);
            for (int i = 0; i < cnt; ++i)
                plan.stages[static_cast<size_t>(i)] = c;
            return plan;
        }
        plan.numStages = 1;
        plan.stages[0] = computeDynEqCoeffs(type, freqHz, gainDb, q, sampleRate);
        return plan;
    }

    if (slope == DynEqSlope::Db6) {
        plan.numStages = 1;
        plan.stages[0] = computeDynEq1stOrderCoeffs(type, freqHz, gainDb, sampleRate);
        return plan;
    }
    if (slope == DynEqSlope::Db12) {
        plan.numStages = 1;
        plan.stages[0] = computeDynEqCoeffs(type, freqHz, gainDb, q, sampleRate);
        return plan;
    }
    if (slope == DynEqSlope::Db18) {
        plan.numStages = 2;
        if (isCut) {
            plan.stages[0] = computeDynEq1stOrderCoeffs(type, freqHz, 0.0, sampleRate);
            plan.stages[1] = computeDynEqCoeffs(type, freqHz, 0.0, std::max(0.5, q * 1.41421356), sampleRate);
        } else {
            plan.stages[0] = computeDynEq1stOrderCoeffs(type, freqHz, gainDb / 3.0, sampleRate);
            plan.stages[1] = computeDynEqCoeffs(type, freqHz, (gainDb * 2.0) / 3.0, q, sampleRate);
        }
        return plan;
    }

    // 24 / 36 / 48 dB/oct Butterworth-style cascaded biquad stages (2, 3, or 4 stages)
    static constexpr double kBwQ4[2] = {0.54119610, 1.30656296};
    static constexpr double kBwQ6[3] = {0.51763809, 0.70710678, 1.93185165};
    static constexpr double kBwQ8[4] = {0.50979558, 0.60134489, 0.89997622, 2.56291545};

    const int nStages = (slope == DynEqSlope::Db24) ? 2
                      : (slope == DynEqSlope::Db36) ? 3 : 4;
    plan.numStages = nStages;
    const double qScale = isCut ? std::clamp(q / 0.70710678, 0.25, 8.0) : 1.0;
    const double stageGain = isCut ? 0.0 : (gainDb / static_cast<double>(nStages));
    for (int i = 0; i < nStages; ++i) {
        const double bwQ = (nStages == 2) ? kBwQ4[i] : (nStages == 3 ? kBwQ6[i] : kBwQ8[i]);
        const double sq = isCut ? std::clamp(bwQ * qScale, 0.1, 18.0) : std::clamp(q, 0.1, 18.0);
        plan.stages[static_cast<size_t>(i)] = computeDynEqCoeffs(type, freqHz, stageGain, sq, sampleRate);
    }
    return plan;
}

struct DynEqBiquadState {
    double z1 = 0.0, z2 = 0.0;

    void reset() noexcept { z1 = z2 = 0.0; }

    [[nodiscard]] inline double process(const DynEqBiquadCoeffs& c, double x) noexcept
    {
        const double y = c.b0 * x + z1;
        z1 = c.b1 * x - c.a1 * y + z2;
        z2 = c.b2 * x - c.a2 * y;
        return y;
    }
};

struct DynEqBandDsp {
    std::array<DynEqBiquadState, kDynamicEqMaxStages> stL{};
    std::array<DynEqBiquadState, kDynamicEqMaxStages> stR{};
    DynEqBiquadState detL{};
    DynEqBiquadState detR{};
    DynEqStagePlan mainPlan{};
    DynEqBiquadCoeffs detCoeffs{};
    float env = 0.0f;
    float currentDynGainDb = 0.0f;
    float lastFreq = -1.0f;
    float lastQ = -1.0f;
    float lastGainDb = 999.0f;
    int lastType = -1;
    int lastSlope = -1;
    double lastSr = -1.0;

    void reset() noexcept
    {
        for (auto& s : stL) s.reset();
        for (auto& s : stR) s.reset();
        detL.reset();
        detR.reset();
        env = 0.0f;
        currentDynGainDb = 0.0f;
        lastFreq = -1.0f;
        lastGainDb = 999.0f;
        lastSlope = -1;
    }

    void updateCoeffsIfNeeded(
        const DynEqBandParams& p,
        float effectiveGainDb,
        double sampleRate) noexcept
    {
        const int t = static_cast<int>(p.type);
        const int sl = static_cast<int>(p.slope);
        if (lastSr != sampleRate || lastType != t
            || std::abs(lastFreq - p.freqHz) > 0.05f
            || std::abs(lastQ - p.q) > 0.002f) {
            detCoeffs = computeDynEqCoeffs(DynEqBandType::BandPass, p.freqHz, 0.0, std::max(0.5f, p.q), sampleRate);
        }
        if (lastSr != sampleRate || lastType != t || lastSlope != sl
            || std::abs(lastFreq - p.freqHz) > 0.05f
            || std::abs(lastQ - p.q) > 0.002f
            || std::abs(lastGainDb - effectiveGainDb) > 0.01f) {
            mainPlan = computeDynEqStagePlan(p.type, p.slope, p.freqHz, effectiveGainDb, p.q, sampleRate);
            lastFreq = p.freqHz;
            lastQ = p.q;
            lastGainDb = effectiveGainDb;
            lastType = t;
            lastSlope = sl;
            lastSr = sampleRate;
        }
    }

    [[nodiscard]] inline double processChain(std::array<DynEqBiquadState, kDynamicEqMaxStages>& chain, double x) noexcept
    {
        double y = x;
        for (int i = 0; i < mainPlan.numStages; ++i)
            y = chain[static_cast<size_t>(i)].process(mainPlan.stages[static_cast<size_t>(i)], y);
        return y;
    }

    inline void processStereoSample(
        const DynEqBandParams& p,
        float& l,
        float& r,
        float scL,
        float scR,
        float attCoeff,
        float relCoeff,
        double sampleRate) noexcept
    {
        if (!p.enabled) {
            currentDynGainDb = 0.0f;
            return;
        }
        if (lastSr <= 0.0)
            updateCoeffsIfNeeded(p, p.gainDb, sampleRate);

        float dynOffsetDb = 0.0f;
        if (std::abs(p.dynRangeDb) > 0.05f) {
            const float dL = static_cast<float>(detL.process(detCoeffs, scL));
            const float dR = static_cast<float>(detR.process(detCoeffs, scR));
            const float peak = std::max(std::abs(dL), std::abs(dR));
            const float c = (peak > env) ? attCoeff : relCoeff;
            env = peak + c * (env - peak);
            const float envDb = 20.0f * std::log10(std::max(env, 1.0e-6f));
            if (envDb > p.dynThreshDb) {
                const float over = std::min(1.0f, (envDb - p.dynThreshDb) / 18.0f);
                dynOffsetDb = p.dynRangeDb * over;
            }
        } else {
            env *= relCoeff;
        }
        currentDynGainDb = dynOffsetDb;

        const float effGain = std::clamp(p.gainDb + dynOffsetDb, -24.0f, 24.0f);
        updateCoeffsIfNeeded(p, effGain, sampleRate);

        constexpr double kInvSqrt2 = 0.7071067811865475;
        switch (p.stereoMode) {
        case DynEqStereoMode::Stereo:
            l = static_cast<float>(processChain(stL, l));
            r = static_cast<float>(processChain(stR, r));
            break;
        case DynEqStereoMode::Left:
            l = static_cast<float>(processChain(stL, l));
            break;
        case DynEqStereoMode::Right:
            r = static_cast<float>(processChain(stR, r));
            break;
        case DynEqStereoMode::Mid: {
            const double m = (static_cast<double>(l) + static_cast<double>(r)) * kInvSqrt2;
            const double s = (static_cast<double>(l) - static_cast<double>(r)) * kInvSqrt2;
            const double mOut = processChain(stL, m);
            l = static_cast<float>((mOut + s) * kInvSqrt2);
            r = static_cast<float>((mOut - s) * kInvSqrt2);
            break;
        }
        case DynEqStereoMode::Side: {
            const double m = (static_cast<double>(l) + static_cast<double>(r)) * kInvSqrt2;
            const double s = (static_cast<double>(l) - static_cast<double>(r)) * kInvSqrt2;
            const double sOut = processChain(stR, s);
            l = static_cast<float>((m + sOut) * kInvSqrt2);
            r = static_cast<float>((m - sOut) * kInvSqrt2);
            break;
        }
        }
    }
};

[[nodiscard]] inline double dynEqBandMagnitudeDb(
    const DynEqBandParams& band,
    double freqHz,
    double sampleRate,
    float dynamicOffsetDb = 0.0f) noexcept
{
    if (!band.enabled)
        return 0.0;
    const double effGain = std::clamp(static_cast<double>(band.gainDb + dynamicOffsetDb), -24.0, 24.0);
    const auto plan = computeDynEqStagePlan(band.type, band.slope, band.freqHz, effGain, band.q, sampleRate);
    const double sr = std::max(8000.0, sampleRate);
    const double w = 2.0 * kDynEqPi * std::clamp(freqHz, 15.0, sr * 0.49) / sr;
    const std::complex<double> ejw(std::cos(w), -std::sin(w));
    const std::complex<double> ej2w = ejw * ejw;
    double totalMag = 1.0;
    for (int i = 0; i < plan.numStages; ++i) {
        const auto& c = plan.stages[static_cast<size_t>(i)];
        const std::complex<double> num = c.b0 + c.b1 * ejw + c.b2 * ej2w;
        const std::complex<double> den = 1.0 + c.a1 * ejw + c.a2 * ej2w;
        totalMag *= std::abs(num) / std::max(1.0e-12, std::abs(den));
    }
    return std::clamp(20.0 * std::log10(std::max(totalMag, 1.0e-6)), -72.0, 36.0);
}

[[nodiscard]] inline double dynEqCompositeMagnitudeDb(
    const std::array<DynEqBandParams, kDynamicEqMaxBands>& bands,
    double freqHz,
    double sampleRate,
    const std::array<float, kDynamicEqMaxBands>* dynOffsets = nullptr) noexcept
{
    double sumDb = 0.0;
    for (size_t i = 0; i < kDynamicEqMaxBands; ++i) {
        if (!bands[i].enabled)
            continue;
        const float off = dynOffsets ? (*dynOffsets)[i] : 0.0f;
        sumDb += dynEqBandMagnitudeDb(bands[i], freqHz, sampleRate, off);
    }
    return std::clamp(sumDb, -72.0, 36.0);
}

} // namespace plugit::core::dsp
