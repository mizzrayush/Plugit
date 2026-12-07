#pragma once
#include "plugit/core/dsp/DspMath.h"
#include "plugit/core/dsp/DynamicsAndTapeKernels.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string_view>

namespace plugit::core::dsp {

// Zero-allocation Adaptive Just-Intonation & Microtonal Scale Table (32-step custom ratio/cent table)
// Distinct from ScalaTuningTable: dynamically snaps bass/melody degrees to pure 5-limit or Pythagorean ratios.
class AdaptiveJustIntonationTable {
public:
    enum class Temperament : uint8_t {
        Just5Limit = 0,
        Pythagorean = 1,
        QuarterCommaMeantone = 2,
        Equal19Edo = 3,
        BohlenPierce = 4
    };

    void setTemperament(Temperament t) noexcept
    {
        static constexpr std::array<double, 12> kJust5 = {
            1.0, 16.0 / 15.0, 9.0 / 8.0, 6.0 / 5.0, 5.0 / 4.0, 4.0 / 3.0,
            45.0 / 32.0, 3.0 / 2.0, 8.0 / 5.0, 5.0 / 3.0, 9.0 / 5.0, 15.0 / 8.0
        };
        static constexpr std::array<double, 12> kPyth = {
            1.0, 256.0 / 243.0, 9.0 / 8.0, 32.0 / 27.0, 81.0 / 64.0, 4.0 / 3.0,
            729.0 / 512.0, 3.0 / 2.0, 128.0 / 81.0, 27.0 / 16.0, 16.0 / 9.0, 243.0 / 128.0
        };
        static constexpr std::array<double, 12> kMeantoneCents = {
            0.0, 76.049, 193.157, 310.265, 386.314, 503.422,
            579.471, 696.578, 772.627, 889.735, 1006.843, 1082.892
        };

        temperament_ = t;
        for (size_t i = 0; i < 12; ++i) {
            if (t == Temperament::Just5Limit) ratios_[i] = kJust5[i];
            else if (t == Temperament::Pythagorean) ratios_[i] = kPyth[i];
            else if (t == Temperament::QuarterCommaMeantone) ratios_[i] = std::pow(2.0, kMeantoneCents[i] / 1200.0);
            else if (t == Temperament::Equal19Edo) ratios_[i] = std::pow(2.0, (static_cast<double>(i) * 1.5) / 19.0);
            else ratios_[i] = std::pow(3.0, static_cast<double>(i) / 13.0); // Bohlen-Pierce tritave steps
        }
    }

    AdaptiveJustIntonationTable() noexcept { setTemperament(Temperament::Just5Limit); }

    [[nodiscard]] double midiToFrequencyHz(int midiNote, int tonicPitchClass = 0, double a4Hz = 440.0) const noexcept
    {
        const int clampedNote = std::clamp(midiNote, 0, 127);
        const int rel = clampedNote - (60 + std::clamp(tonicPitchClass, 0, 11));
        int octave = rel / 12;
        int deg = rel % 12;
        if (deg < 0) { deg += 12; octave -= 1; }
        const double tonicHz = a4Hz * std::pow(2.0, (60 + std::clamp(tonicPitchClass, 0, 11) - 69) / 12.0);
        const double octBase = (temperament_ == Temperament::BohlenPierce) ? 3.0 : 2.0;
        return tonicHz * std::pow(octBase, static_cast<double>(octave)) * ratios_[static_cast<size_t>(deg)];
    }

    [[nodiscard]] float snapPitchCv1VOct(float rawOctaveCv, int tonicPitchClass = 0) const noexcept
    {
        const double midiFloat = 60.0 + static_cast<double>(rawOctaveCv) * 12.0;
        const int note = std::clamp(static_cast<int>(std::lround(midiFloat)), 0, 127);
        const double hz = midiToFrequencyHz(note, tonicPitchClass, 440.0);
        return static_cast<float>(std::log2(std::max(1.0, hz) / 261.6255653005986));
    }

private:
    Temperament temperament_ = Temperament::Just5Limit;
    std::array<double, 12> ratios_{};
};

// Zero-allocation 6-string Sympathetic Harp/Sitar Resonator bank driven by acoustic bridge energy.
class SympatheticStringBank6 {
public:
    static constexpr size_t kMaxStringLen = 1024;

    void prepare(double sampleRate) noexcept
    {
        sr_ = std::max(8000.0, sampleRate);
        reset();
    }

    void reset() noexcept
    {
        for (auto& s : lines_) s.fill(0.0f);
        writePos_.fill(0);
        lpState_.fill(0.0f);
    }

    float processSample(float bridgeInput, float coupling, float decay, float rootHz) noexcept
    {
        static constexpr std::array<float, 6> kHarmonicRatios = {1.0f, 1.5f, 2.0f, 2.5f, 3.0f, 4.0f};
        const float srF = static_cast<float>(sr_);
        const float couple = std::clamp(coupling, 0.0f, 0.4f);
        const float dec = std::clamp(decay, 0.90f, 0.9992f);

        float sum = 0.0f;
        for (size_t s = 0; s < 6; ++s) {
            const float targetHz = std::clamp(rootHz * kHarmonicRatios[s], 55.0f, 2400.0f);
            const size_t delayLen = std::clamp(static_cast<size_t>(std::lround(srF / targetHz)), size_t{8}, kMaxStringLen - 2);
            const size_t rIdx = (writePos_[s] + kMaxStringLen - delayLen) % kMaxStringLen;
            const float tap = lines_[s][rIdx];
            lpState_[s] = 0.65f * tap + 0.35f * lpState_[s];
            const float next = std::clamp(lpState_[s] * dec + bridgeInput * couple * 0.16f, -1.5f, 1.5f);
            lines_[s][writePos_[s]] = next;
            writePos_[s] = (writePos_[s] + 1) % kMaxStringLen;
            sum += tap;
        }
        return sanitizeSample(sum * 0.22f);
    }

private:
    double sr_ = 48000.0;
    std::array<std::array<float, kMaxStringLen>, 6> lines_{};
    std::array<size_t, 6> writePos_{};
    std::array<float, 6> lpState_{};
};

// Zero-allocation 4-Mode Wood Acoustic Body Equalizer (Violin/Harp/Marimba/Guitar formants).
class AcousticBodyResonator4 {
public:
    enum class WoodPreset : uint8_t { Harp = 0, Violin = 1, AcousticGuitar = 2, MarimbaBar = 3 };

    void prepare(double sampleRate, WoodPreset preset = WoodPreset::Harp) noexcept
    {
        sr_ = std::max(8000.0, sampleRate);
        setPreset(preset);
        reset();
    }

    void reset() noexcept
    {
        for (auto& b : modes_) b.reset();
    }

    void setPreset(WoodPreset preset) noexcept
    {
        static constexpr float kFreqs[4][4] = {
            {115.0f, 238.0f, 512.0f, 1180.0f},
            {278.0f, 465.0f, 540.0f, 1950.0f},
            {98.0f,  212.0f, 445.0f, 1420.0f},
            {145.0f, 380.0f, 920.0f, 2400.0f},
        };
        static constexpr float kGains[4][4] = {
            {4.5f, 3.2f, 2.5f, -1.8f},
            {5.0f, 4.2f, 3.5f, 2.2f},
            {5.5f, 3.8f, 2.0f, 1.5f},
            {3.5f, 6.0f, 2.8f, -2.5f},
        };
        const size_t p = static_cast<size_t>(std::clamp(static_cast<int>(preset), 0, 3));
        for (size_t i = 0; i < 4; ++i)
            modes_[i].setPeak(sr_, kFreqs[p][i], 3.2f, kGains[p][i]);
    }

    float processSample(float in, float mix) noexcept
    {
        float y = in;
        for (auto& b : modes_) y = b.process(y);
        const float m = std::clamp(mix, 0.0f, 1.0f);
        return sanitizeSample(in * (1.0f - m) + y * m);
    }

private:
    double sr_ = 48000.0;
    std::array<BiquadCore, 4> modes_{};
};

} // namespace plugit::core::dsp
