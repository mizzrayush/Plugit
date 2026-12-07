#pragma once
#include <algorithm>
#include <array>
#include <cmath>

namespace plugit::core::dsp {

// 4th-order Linkwitz-Riley (LR4 = cascaded 2nd-order Butterworth) Stereo 3-Band Crossover + OTT Dynamics.
class MultibandOttEngine {
public:
    struct Lr2Section {
        double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
        double z1 = 0, z2 = 0;

        void reset() noexcept { z1 = z2 = 0.0; }
        void configure(double fc, double sr, bool highpass) noexcept
        {
            const double safeFc = std::clamp(fc, 25.0, sr * 0.42);
            const double k = std::tan(3.14159265358979323846 * safeFc / sr);
            const double norm = 1.0 / (1.0 + 1.41421356237 * k + k * k);
            if (!highpass) {
                b0 = k * k * norm; b1 = 2.0 * b0; b2 = b0;
            } else {
                b0 = 1.0 * norm; b1 = -2.0 * b0; b2 = b0;
            }
            a1 = 2.0 * (k * k - 1.0) * norm;
            a2 = (1.0 - 1.41421356237 * k + k * k) * norm;
        }
        double process(double x) noexcept
        {
            const double y = b0 * x + z1;
            z1 = b1 * x - a1 * y + z2;
            z2 = b2 * x - a2 * y;
            return y;
        }
    };

    struct Lr4Pair {
        Lr2Section lp1, lp2, hp1, hp2, ap1, ap2;
        void reset() noexcept { lp1.reset(); lp2.reset(); hp1.reset(); hp2.reset(); ap1.reset(); ap2.reset(); }
        void configure(double fc, double sr) noexcept
        {
            lp1.configure(fc, sr, false); lp2.configure(fc, sr, false);
            hp1.configure(fc, sr, true);  hp2.configure(fc, sr, true);
        }
        void split(double x, double& low, double& high) noexcept
        {
            low = lp2.process(lp1.process(x));
            high = hp2.process(hp1.process(x));
        }
    };

    struct BandCompressor {
        double env = 0.0;
        void reset() noexcept { env = 0.0; }

        double computeGain(double inL, double inR, double attCoeff, double relCoeff,
                           double downThreshDb, double upThreshDb, double depth) noexcept
        {
            const double det = std::max(std::abs(inL), std::abs(inR));
            env = (det > env) ? (attCoeff * env + (1.0 - attCoeff) * det)
                              : (relCoeff * env + (1.0 - relCoeff) * det);
            const double db = 20.0 * std::log10(std::max(1.0e-5, env));
            double gainDb = 0.0;
            if (db > downThreshDb) {
                gainDb = (downThreshDb + (db - downThreshDb) * 0.15) - db; // Strong downward OTT squash
            } else if (db < upThreshDb) {
                const double boost = (upThreshDb - db) * 0.55;
                gainDb = std::min(18.0, boost); // Bounded upward compression
            }
            return std::pow(10.0, (gainDb * depth) / 20.0);
        }
    };

    void prepare(double sampleRate) noexcept
    {
        sampleRate_ = std::max(8000.0, sampleRate);
        xLowL_.configure(160.0, sampleRate_);
        xLowR_.configure(160.0, sampleRate_);
        xHighL_.configure(2400.0, sampleRate_);
        xHighR_.configure(2400.0, sampleRate_);
        reset();
    }

    void reset() noexcept
    {
        xLowL_.reset(); xLowR_.reset(); xHighL_.reset(); xHighR_.reset();
        for (auto& b : bands_) b.reset();
    }

    void processSample(float inL, float inR, float depth, float timeScale,
                       float lowGain, float midGain, float highGain,
                       float& outL, float& outR) noexcept
    {
        const double ts = std::clamp<double>(timeScale, 0.1, 4.0);
        const double attC = std::exp(-1.0 / (0.005 * ts * sampleRate_));
        const double relC = std::exp(-1.0 / (0.090 * ts * sampleRate_));

        double lowL = 0, midHighL = 0, lowR = 0, midHighR = 0;
        xLowL_.split(inL, lowL, midHighL);
        xLowR_.split(inR, lowR, midHighR);

        double midL = 0, highL = 0, midR = 0, highR = 0;
        xHighL_.split(midHighL, midL, highL);
        xHighR_.split(midHighR, midR, highR);

        const double gLow  = bands_[0].computeGain(lowL,  lowR,  attC, relC, -16.0, -34.0, depth) * lowGain;
        const double gMid  = bands_[1].computeGain(midL,  midR,  attC, relC, -14.0, -34.0, depth) * midGain;
        const double gHigh = bands_[2].computeGain(highL, highR, attC, relC, -15.0, -36.0, depth) * highGain;

        const double wetL = lowL * gLow + midL * gMid + highL * gHigh;
        const double wetR = lowR * gLow + midR * gMid + highR * gHigh;
        outL = static_cast<float>(std::clamp(wetL, -2.0, 2.0));
        outR = static_cast<float>(std::clamp(wetR, -2.0, 2.0));
    }

private:
    double sampleRate_ = 48000.0;
    Lr4Pair xLowL_, xLowR_, xHighL_, xHighR_;
    std::array<BandCompressor, 3> bands_{};
};

} // namespace plugit::core::dsp
