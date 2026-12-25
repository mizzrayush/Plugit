#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace plugit::core::datit {

namespace dsp_detail {

inline constexpr double kPi = 3.14159265358979323846;
inline constexpr double kTau = 6.28318530717958647692;

inline double sanitizeSample(double v) noexcept
{
    return (std::isfinite(v) && std::abs(v) < 1.0e9) ? v : 0.0;
}

inline double wrapRange(double x, double lo, double hi) noexcept
{
    const double span = hi - lo;
    if (span <= 1.0e-12) return lo;
    double norm = std::fmod(x - lo, span);
    if (norm < 0.0) norm += span;
    return lo + norm;
}

inline double foldRange(double x, double lo, double hi) noexcept
{
    const double span = hi - lo;
    if (span <= 1.0e-12) return lo;
    double p = std::fmod(x - lo, 2.0 * span);
    if (p < 0.0) p += 2.0 * span;
    return (p <= span) ? (lo + p) : (hi - (p - span));
}

} // namespace dsp_detail

struct RingBufferState {
    std::vector<float> samples;
    uint32_t writePos = 0;

    void prepare(uint32_t cap)
    {
        samples.assign(std::max<uint32_t>(4u, cap), 0.0f);
        writePos = 0;
    }

    void reset() noexcept
    {
        std::fill(samples.begin(), samples.end(), 0.0f);
        writePos = 0;
    }

    void writeNext(double val) noexcept
    {
        if (samples.empty()) return;
        samples[writePos] = static_cast<float>(dsp_detail::sanitizeSample(val));
        writePos = (writePos + 1u) % static_cast<uint32_t>(samples.size());
    }

    [[nodiscard]] double readLinear(double delaySamples) const noexcept
    {
        const uint32_t cap = static_cast<uint32_t>(samples.size());
        if (cap == 0) return 0.0;
        if (cap == 1) return static_cast<double>(samples[0]);
        const double maxD = static_cast<double>(cap - 2u);
        const double safeIn = std::isfinite(delaySamples) ? delaySamples : 0.0;
        const double d = std::clamp(safeIn, 0.0, std::max(0.0, maxD));
        const uint32_t dInt = static_cast<uint32_t>(d);
        const double frac = d - static_cast<double>(dInt);
        // writePos points to NEXT sample to overwrite, so most recent sample is writePos - 1
        const uint32_t idx0 = (writePos + cap - 1u - dInt) % cap;
        const uint32_t idx1 = (idx0 + cap - 1u) % cap;
        const double s0 = samples[idx0];
        const double s1 = samples[idx1];
        return s0 + (s1 - s0) * frac;
    }

    [[nodiscard]] double readLinearClamped(double delaySamples) const noexcept
    {
        const uint32_t cap = static_cast<uint32_t>(samples.size());
        if (cap == 0) return 0.0;
        const double maxD = static_cast<double>(cap - 1u);
        if (delaySamples >= maxD) {
            return static_cast<double>(samples[writePos]); // Oldest sample in circular buffer
        }
        if (delaySamples <= 0.0) {
            const uint32_t newest = (writePos + cap - 1u) % cap;
            return static_cast<double>(samples[newest]);
        }
        return readLinear(delaySamples);
    }

    [[nodiscard]] double readWrappedIndex(int64_t index) const noexcept
    {
        const int64_t cap = static_cast<int64_t>(samples.size());
        if (cap <= 0) return 0.0;
        int64_t wrapped = index % cap;
        if (wrapped < 0) wrapped += cap;
        return static_cast<double>(samples[static_cast<size_t>(wrapped)]);
    }

    [[nodiscard]] double lookupNormalized(double phase) const noexcept
    {
        const size_t cap = samples.size();
        if (cap == 0) return 0.0;
        double ph = std::fmod(phase, 1.0);
        if (ph < 0.0) ph += 1.0;
        const double fIdx = ph * static_cast<double>(cap);
        const size_t i0 = static_cast<size_t>(fIdx) % cap;
        const size_t i1 = (i0 + 1u) % cap;
        const double frac = fIdx - std::floor(fIdx);
        const double s0 = static_cast<double>(samples[i0]);
        const double s1 = static_cast<double>(samples[i1]);
        return s0 + (s1 - s0) * frac;
    }

    [[nodiscard]] double readCubic(double delaySamples) const noexcept
    {
        const uint32_t cap = static_cast<uint32_t>(samples.size());
        if (cap < 4) return readLinear(delaySamples);
        const double maxD = static_cast<double>(cap - 3u);
        const double safeIn = std::isfinite(delaySamples) ? delaySamples : 1.0;
        const double d = std::clamp(safeIn, 1.0, maxD);
        const uint32_t dInt = static_cast<uint32_t>(d);
        const double t = d - static_cast<double>(dInt);

        const uint32_t i1 = (writePos + cap - 1u - dInt) % cap;
        const uint32_t i0 = (i1 + 1u) % cap;
        const uint32_t i2 = (i1 + cap - 1u) % cap;
        const uint32_t i3 = (i2 + cap - 1u) % cap;

        const double ym1 = samples[i0];
        const double y0 = samples[i1];
        const double y1 = samples[i2];
        const double y2 = samples[i3];

        // 4-point Catmull-Rom cubic Hermite interpolation
        const double c0 = y0;
        const double c1 = 0.5 * (y1 - ym1);
        const double c2 = ym1 - 2.5 * y0 + 2.0 * y1 - 0.5 * y2;
        const double c3 = 0.5 * (y2 - ym1) + 1.5 * (y0 - y1);
        return ((c3 * t + c2) * t + c1) * t + c0;
    }

    [[nodiscard]] double readAtIndex(int64_t index, bool& outOfBounds) const noexcept
    {
        if (samples.empty()) {
            outOfBounds = true;
            return 0.0;
        }
        if (index < 0 || static_cast<size_t>(index) >= samples.size()) {
            outOfBounds = true;
            const int64_t safeIdx = std::clamp<int64_t>(index, 0, static_cast<int64_t>(samples.size()) - 1);
            return static_cast<double>(samples[static_cast<size_t>(safeIdx)]);
        }
        return static_cast<double>(samples[static_cast<size_t>(index)]);
    }

    void writeAtIndex(int64_t index, double val, bool& outOfBounds) noexcept
    {
        if (index < 0 || static_cast<size_t>(index) >= samples.size()) {
            outOfBounds = true;
            return;
        }
        samples[static_cast<size_t>(index)] = static_cast<float>(dsp_detail::sanitizeSample(val));
    }
};

struct ZdfSvfKernel {
    double ic1eq = 0.0;
    double ic2eq = 0.0;

    void reset() noexcept { ic1eq = ic2eq = 0.0; }

    // Modes: 0=LP, 1=BP, 2=HP, 3=Notch, 4=Peak
    double process(double x, double cutoffHz, double q, int64_t mode, double sampleRate) noexcept
    {
        const double fc = std::clamp(cutoffHz, 10.0, sampleRate * 0.45);
        const double g = std::tan(dsp_detail::kPi * fc / sampleRate);
        const double k = 1.0 / std::clamp(q, 0.2, 40.0);
        const double a1 = 1.0 / (1.0 + g * (g + k));
        const double a2 = g * a1;
        const double a3 = g * a2;
        const double v3 = x - ic2eq;
        const double v1 = a1 * ic1eq + a2 * v3;
        const double v2 = ic2eq + a2 * ic1eq + a3 * v3;
        ic1eq = 2.0 * v1 - ic1eq;
        ic2eq = 2.0 * v2 - ic2eq;
        switch (mode) {
        case 1:  return v1;
        case 2:  return x - k * v1 - v2;
        case 3:  return x - k * v1;
        case 4:  return x - k * v1 - 2.0 * v2;
        default: return v2;
        }
    }
};

struct BiquadKernel {
    double z1 = 0.0, z2 = 0.0;
    double b0 = 1.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0;
    double lastFreq = -1.0, lastQ = -1.0, lastGain = -999.0, lastSr = -1.0;
    int64_t lastMode = -1;

    void reset() noexcept { z1 = z2 = 0.0; }

    void updateCoeffs(double freqHz, double q, double gainDb, int64_t mode, double sampleRate) noexcept
    {
        if (freqHz == lastFreq && q == lastQ && gainDb == lastGain && mode == lastMode && sampleRate == lastSr)
            return;
        lastFreq = freqHz; lastQ = q; lastGain = gainDb; lastMode = mode; lastSr = sampleRate;

        const double fc = std::clamp(freqHz, 10.0, sampleRate * 0.45);
        const double safeQ = std::clamp(q, 0.1, 40.0);
        const double w0 = dsp_detail::kTau * fc / sampleRate;
        const double cs = std::cos(w0);
        const double sn = std::sin(w0);
        const double alpha = sn / (2.0 * safeQ);
        const double A = std::pow(10.0, gainDb / 40.0);

        double tb0 = 1.0, tb1 = 0.0, tb2 = 0.0, ta0 = 1.0, ta1 = 0.0, ta2 = 0.0;
        switch (mode) {
        case 1: // HPF
            tb0 = (1.0 + cs) * 0.5; tb1 = -(1.0 + cs); tb2 = (1.0 + cs) * 0.5;
            ta0 = 1.0 + alpha; ta1 = -2.0 * cs; ta2 = 1.0 - alpha;
            break;
        case 2: // BPF
            tb0 = alpha; tb1 = 0.0; tb2 = -alpha;
            ta0 = 1.0 + alpha; ta1 = -2.0 * cs; ta2 = 1.0 - alpha;
            break;
        case 3: // Notch
            tb0 = 1.0; tb1 = -2.0 * cs; tb2 = 1.0;
            ta0 = 1.0 + alpha; ta1 = -2.0 * cs; ta2 = 1.0 - alpha;
            break;
        case 4: // Peaking EQ
            tb0 = 1.0 + alpha * A; tb1 = -2.0 * cs; tb2 = 1.0 - alpha * A;
            ta0 = 1.0 + alpha / A; ta1 = -2.0 * cs; ta2 = 1.0 - alpha / A;
            break;
        case 5: { // LowShelf
            const double twoSqrtAAlpha = 2.0 * std::sqrt(A) * alpha;
            tb0 = A * ((A + 1.0) - (A - 1.0) * cs + twoSqrtAAlpha);
            tb1 = 2.0 * A * ((A - 1.0) - (A + 1.0) * cs);
            tb2 = A * ((A + 1.0) - (A - 1.0) * cs - twoSqrtAAlpha);
            ta0 = (A + 1.0) + (A - 1.0) * cs + twoSqrtAAlpha;
            ta1 = -2.0 * ((A - 1.0) + (A + 1.0) * cs);
            ta2 = (A + 1.0) + (A - 1.0) * cs - twoSqrtAAlpha;
            break;
        }
        case 6: { // HighShelf
            const double twoSqrtAAlpha = 2.0 * std::sqrt(A) * alpha;
            tb0 = A * ((A + 1.0) + (A - 1.0) * cs + twoSqrtAAlpha);
            tb1 = -2.0 * A * ((A - 1.0) + (A + 1.0) * cs);
            tb2 = A * ((A + 1.0) + (A - 1.0) * cs - twoSqrtAAlpha);
            ta0 = (A + 1.0) - (A - 1.0) * cs + twoSqrtAAlpha;
            ta1 = 2.0 * ((A - 1.0) - (A + 1.0) * cs);
            ta2 = (A + 1.0) - (A - 1.0) * cs - twoSqrtAAlpha;
            break;
        }
        default: // 0: LPF
            tb0 = (1.0 - cs) * 0.5; tb1 = 1.0 - cs; tb2 = (1.0 - cs) * 0.5;
            ta0 = 1.0 + alpha; ta1 = -2.0 * cs; ta2 = 1.0 - alpha;
            break;
        }

        const double invA0 = 1.0 / std::max(1.0e-12, ta0);
        b0 = tb0 * invA0; b1 = tb1 * invA0; b2 = tb2 * invA0;
        a1 = ta1 * invA0; a2 = ta2 * invA0;
    }

    double process(double x, double freqHz, double q, double gainDb, int64_t mode, double sampleRate) noexcept
    {
        updateCoeffs(freqHz, q, gainDb, mode, sampleRate);
        const double y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        return y;
    }
};

struct OnePoleKernel {
    double z = 0.0;
    void reset() noexcept { z = 0.0; }
    double process(double x, double cutoffHz, double sampleRate) noexcept
    {
        const double fc = std::clamp(cutoffHz, 0.5, sampleRate * 0.45);
        const double g = 1.0 - std::exp(-dsp_detail::kTau * fc / sampleRate);
        z += g * (x - z);
        return z;
    }
};

struct PhasorKernel {
    double phase = 0.0;
    bool prevReset = false;
    void reset() noexcept { phase = 0.0; prevReset = false; }
    double process(double freqHz, bool resetEdge, double sampleRate) noexcept
    {
        if (resetEdge && !prevReset)
            phase = 0.0;
        prevReset = resetEdge;
        const double out = phase;
        phase += freqHz / sampleRate;
        if (phase >= 1.0 || phase < 0.0)
            phase -= std::floor(phase);
        return out;
    }
};

struct SlewKernel {
    double y = 0.0;
    void reset() noexcept { y = 0.0; }
    double process(double x, double riseSec, double fallSec, double sampleRate) noexcept
    {
        const double tau = (x >= y) ? std::max(1.0e-5, riseSec) : std::max(1.0e-5, fallSec);
        const double coeff = 1.0 - std::exp(-1.0 / (tau * sampleRate));
        y += coeff * (x - y);
        return y;
    }
};

struct NoiseKernel {
    uint32_t state = 0x9E3779B9u;
    void reset(uint32_t seed = 0x9E3779B9u) noexcept { state = seed ? seed : 0x9E3779B9u; }
    double nextWhite() noexcept
    {
        uint32_t x = state;
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        state = x;
        return (static_cast<double>(x) / 2147483647.5) - 1.0;
    }
};

struct SahKernel {
    double held = 0.0;
    bool prevTrig = false;
    void reset() noexcept { held = 0.0; prevTrig = false; }
    double process(double x, bool trig) noexcept
    {
        if (trig && !prevTrig)
            held = x;
        prevTrig = trig;
        return held;
    }
};

struct DcBlockKernel {
    double x1 = 0.0;
    double y1 = 0.0;
    void reset() noexcept { x1 = y1 = 0.0; }
    double process(double x, double sampleRate) noexcept
    {
        const double r = std::clamp(1.0 - (dsp_detail::kTau * 10.0 / std::max(8000.0, sampleRate)), 0.99, 0.9999);
        const double y = x - x1 + r * y1;
        x1 = x;
        y1 = dsp_detail::sanitizeSample(y);
        return y1;
    }
};

struct DeltaKernel {
    double prev = 0.0;
    void reset() noexcept { prev = 0.0; }
    double process(double x) noexcept
    {
        const double d = x - prev;
        prev = x;
        return d;
    }
};

struct CycleKernel {
    double phase = 0.0;
    void reset() noexcept { phase = 0.0; }
    double process(double freqHz, double sampleRate) noexcept
    {
        const double out = std::sin(dsp_detail::kTau * phase);
        phase += freqHz / std::max(8000.0, sampleRate);
        if (phase >= 1.0 || phase < 0.0)
            phase -= std::floor(phase);
        return out;
    }
};

struct OnePoleHpKernel {
    double z = 0.0;
    void reset() noexcept { z = 0.0; }
    double process(double x, double cutoffHz, double sampleRate) noexcept
    {
        const double fc = std::clamp(cutoffHz, 0.5, sampleRate * 0.45);
        const double g = 1.0 - std::exp(-dsp_detail::kTau * fc / sampleRate);
        z += g * (x - z);
        return x - z;
    }
};

// Lightweight 2-stage allpass halfband polyphase decimator/interpolator for 2x/4x oversampling
struct HalfbandStage {
    // 4-pole polyphase HIIR coefficients (clean -70dB alias attenuation)
    static constexpr double c0a = 0.0771150798, c1a = 0.2659685265, c2a = 0.5620798842, c3a = 0.8726675187;
    std::array<double, 4> u0{}, u1{}, d0{}, d1{};

    void reset() noexcept { u0.fill(0.0); u1.fill(0.0); d0.fill(0.0); d1.fill(0.0); }

    static double apStep(double x, double c, double& s) noexcept
    {
        const double v = c * (x - s);
        const double y = v + s;
        s = x - v;
        return y;
    }

    void upsample2(double in, double& out0, double& out1) noexcept
    {
        double e = apStep(in, c0a, u0[0]);
        e = apStep(e, c2a, u0[2]);
        double o = apStep(in, c1a, u1[1]);
        o = apStep(o, c3a, u1[3]);
        out0 = e;
        out1 = o;
    }

    double downsample2(double in0, double in1) noexcept
    {
        double e = apStep(in0, c0a, d0[0]);
        e = apStep(e, c2a, d0[2]);
        double o = apStep(in1, c1a, d1[1]);
        o = apStep(o, c3a, d1[3]);
        return 0.5 * (e + o);
    }
};

} // namespace plugit::core::datit
