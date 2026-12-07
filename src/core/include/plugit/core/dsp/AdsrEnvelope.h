#pragma once
#include <algorithm>
#include <cmath>

namespace plugit::core::dsp {

class AdsrEnvelope {
public:
    enum class Stage : int { Idle = 0, Attack, Decay, Sustain, Release };

    void prepare(double sampleRate) noexcept
    {
        sampleRate_ = std::max(1.0, sampleRate);
    }

    void reset() noexcept
    {
        stage_ = Stage::Idle;
        level_ = 0.0f;
        prevGate_ = false;
    }

    void setParams(float attackSec, float decaySec, float sustain01, float releaseSec) noexcept
    {
        attackRate_ = calcRate(attackSec);
        decayRate_ = calcRate(decaySec);
        sustain_ = std::clamp(sustain01, 0.0f, 1.0f);
        releaseRate_ = calcRate(releaseSec);
    }

    // Returns envelope value [0..1]; sets eocTrigger true on the sample it reaches Idle.
    [[nodiscard]] float process(bool gateHigh, bool& eocTrigger) noexcept
    {
        eocTrigger = false;
        if (gateHigh && !prevGate_) {
            stage_ = Stage::Attack;
        } else if (!gateHigh && prevGate_ && stage_ != Stage::Idle) {
            stage_ = Stage::Release;
        }
        prevGate_ = gateHigh;

        switch (stage_) {
        case Stage::Idle:
            level_ = 0.0f;
            break;
        case Stage::Attack:
            level_ += attackRate_ * (1.15f - level_);
            if (level_ >= 1.0f) {
                level_ = 1.0f;
                stage_ = Stage::Decay;
            }
            break;
        case Stage::Decay:
            level_ += decayRate_ * (sustain_ - level_);
            if (std::abs(level_ - sustain_) < 1.0e-4f) {
                level_ = sustain_;
                stage_ = Stage::Sustain;
            }
            break;
        case Stage::Sustain:
            level_ = sustain_;
            break;
        case Stage::Release:
            level_ -= releaseRate_ * level_;
            if (level_ <= 1.0e-4f) {
                level_ = 0.0f;
                stage_ = Stage::Idle;
                eocTrigger = true;
            }
            break;
        }
        return level_;
    }

private:
    [[nodiscard]] float calcRate(float sec) const noexcept
    {
        const float samples = std::max(1.0f, std::clamp(sec, 0.0005f, 30.0f) * static_cast<float>(sampleRate_));
        return 1.0f - std::exp(-3.5f / samples);
    }

    double sampleRate_ = 48000.0;
    Stage stage_ = Stage::Idle;
    float level_ = 0.0f;
    float attackRate_ = 0.01f;
    float decayRate_ = 0.002f;
    float sustain_ = 0.7f;
    float releaseRate_ = 0.002f;
    bool prevGate_ = false;
};

} // namespace plugit::core::dsp
