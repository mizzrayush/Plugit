#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace plugit::core::dsp {

// Zero-allocation 32-grain stereo granular synthesizer / live texture cloud engine.
class GranularCloudEngine {
public:
    static constexpr size_t kMaxGrains = 32;

    struct Grain {
        bool active = false;
        double readPos = 0.0;
        double rate = 1.0;
        double phase = 0.0;
        double phaseInc = 0.0;
        float panL = 0.7071f;
        float panR = 0.7071f;
        float amp = 1.0f;
    };

    void prepare(double sampleRate, double maxBufferSeconds = 2.5, bool preseedDemoPad = false)
    {
        sampleRate_ = std::max(8000.0, sampleRate);
        const size_t cap = std::clamp<size_t>(static_cast<size_t>(sampleRate_ * maxBufferSeconds), 8192, 262144);
        bufL_.assign(cap, 0.0f);
        bufR_.assign(cap, 0.0f);
        preseeded_ = preseedDemoPad;
        if (preseedDemoPad) {
            // Pre-seed soft harmonic pad waveform so standalone synth mode sounds immediately rich before capture
            constexpr double kTwoPi = 6.28318530717958647692;
            for (size_t i = 0; i < cap; ++i) {
                const double t = static_cast<double>(i) / sampleRate_;
                const float v = static_cast<float>(
                    0.45 * std::sin(kTwoPi * 220.0 * t)
                    + 0.25 * std::sin(kTwoPi * 330.0 * t)
                    + 0.15 * std::sin(kTwoPi * 440.0 * t));
                bufL_[i] = v;
                bufR_[i] = v * 0.9f;
            }
        }
        reset();
    }

    void reset() noexcept
    {
        writePos_ = 0;
        filledCount_ = preseeded_ ? bufL_.size() : 0;
        spawnAccum_ = 1.0;
        rng_ = 0x1234567u;
        for (auto& g : grains_) g = Grain{};
    }

    void processSample(
        float inL, float inR,
        float positionNorm, float sizeSec, float densityHz, float pitchSt, float spread, bool freeze,
        float& outL, float& outR) noexcept
    {
        const size_t cap = bufL_.size();
        if (cap < 8) { outL = inL; outR = inR; return; }

        if (!freeze) {
            bufL_[writePos_] = std::isfinite(inL) ? inL : 0.0f;
            bufR_[writePos_] = std::isfinite(inR) ? inR : 0.0f;
            writePos_ = (writePos_ + 1) % cap;
            if (filledCount_ < cap)
                ++filledCount_;
        }

        const double dens = std::clamp<double>(densityHz, 1.0, 90.0);
        spawnAccum_ += dens / sampleRate_;
        if (spawnAccum_ >= 1.0) {
            spawnAccum_ -= 1.0;
            spawnGrain(positionNorm, sizeSec, pitchSt, spread);
        }

        float sumL = 0.0f;
        float sumR = 0.0f;
        constexpr float kPi = 3.14159265358979323846f;
        for (auto& g : grains_) {
            if (!g.active) continue;
            const float win = 0.5f * (1.0f - std::cos(2.0f * kPi * static_cast<float>(g.phase)));
            const float sL = readCubic(bufL_, g.readPos) * win * g.amp;
            const float sR = readCubic(bufR_, g.readPos) * win * g.amp;
            sumL += sL * g.panL;
            sumR += sR * g.panR;

            g.readPos += g.rate;
            while (g.readPos >= static_cast<double>(cap)) g.readPos -= static_cast<double>(cap);
            while (g.readPos < 0.0) g.readPos += static_cast<double>(cap);

            g.phase += g.phaseInc;
            if (g.phase >= 1.0) g.active = false;
        }

        outL = sumL;
        outR = sumR;
    }

private:
    float nextRand01() noexcept
    {
        uint32_t x = rng_;
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        rng_ = x;
        return static_cast<float>(x) / 4294967295.0f;
    }

    void spawnGrain(float posNorm, float sizeSec, float pitchSt, float spread) noexcept
    {
        const size_t cap = bufL_.size();
        if (filledCount_ < 8)
            return;
        for (auto& g : grains_) {
            if (g.active) continue;
            const double durSamples = std::clamp(static_cast<double>(sizeSec) * sampleRate_, 128.0, static_cast<double>(cap) * 0.45);
            const double avail = static_cast<double>(filledCount_);
            const double spanMax = std::min(static_cast<double>(cap) * 0.75, std::max(8.0, avail * 0.85));
            const double jitter = (static_cast<double>(nextRand01()) - 0.5) * static_cast<double>(spread) * spanMax * 0.35;
            double startOffset = static_cast<double>(std::clamp(posNorm, 0.02f, 0.98f)) * spanMax + jitter;
            startOffset = std::clamp(startOffset, 4.0, std::max(4.0, avail - 2.0));

            double pos = static_cast<double>(writePos_) - startOffset;
            while (pos < 0.0) pos += static_cast<double>(cap);

            const float pan = std::clamp(0.5f + (nextRand01() - 0.5f) * spread, 0.0f, 1.0f);
            constexpr float kHalfPi = 1.57079632679f;
            g.active = true;
            g.readPos = pos;
            g.rate = std::pow(2.0, std::clamp(static_cast<double>(pitchSt), -24.0, 24.0) / 12.0);
            g.phase = 0.0;
            g.phaseInc = 1.0 / durSamples;
            g.panL = std::cos(pan * kHalfPi);
            g.panR = std::sin(pan * kHalfPi);
            g.amp = 0.35f;
            return;
        }
    }

    static float readCubic(const std::vector<float>& buf, double pos) noexcept
    {
        const size_t cap = buf.size();
        const size_t i1 = static_cast<size_t>(pos) % cap;
        const size_t i0 = (i1 + cap - 1) % cap;
        const size_t i2 = (i1 + 1) % cap;
        const size_t i3 = (i2 + 1) % cap;
        const float t = static_cast<float>(pos - std::floor(pos));

        const float ym1 = buf[i0], y0 = buf[i1], y1 = buf[i2], y2 = buf[i3];
        const float c0 = y0;
        const float c1 = 0.5f * (y1 - ym1);
        const float c2 = ym1 - 2.5f * y0 + 2.0f * y1 - 0.5f * y2;
        const float c3 = 0.5f * (y2 - ym1) + 1.5f * (y0 - y1);
        return ((c3 * t + c2) * t + c1) * t + c0;
    }

    double sampleRate_ = 48000.0;
    std::vector<float> bufL_;
    std::vector<float> bufR_;
    size_t writePos_ = 0;
    size_t filledCount_ = 0;
    bool preseeded_ = false;
    double spawnAccum_ = 1.0;
    uint32_t rng_ = 0x1234567u;
    std::array<Grain, kMaxGrains> grains_{};
};

} // namespace plugit::core::dsp
