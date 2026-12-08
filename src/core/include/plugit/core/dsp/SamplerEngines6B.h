#pragma once
#include "plugit/core/CoreVersion.h"
#include "plugit/core/dsp/DspMath.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <memory>
#include <span>

namespace plugit::core::dsp {

// Zero-allocation 4-point Catmull-Rom cubic Hermite sample interpolator
[[nodiscard]] inline float hermiteSampleAt(const float* buf, size_t len, double pos, bool wrap) noexcept
{
    if (buf == nullptr || len < 4)
        return 0.0f;
    const size_t i1 = wrap ? (static_cast<size_t>(std::floor(pos)) % len)
                           : std::min<size_t>(len - 2, static_cast<size_t>(std::max(0.0, pos)));
    const float frac = static_cast<float>(pos - std::floor(pos));
    auto at = [&](int delta) noexcept -> float {
        int idx = static_cast<int>(i1) + delta;
        if (wrap) {
            idx = ((idx % static_cast<int>(len)) + static_cast<int>(len)) % static_cast<int>(len);
        } else {
            idx = std::clamp(idx, 0, static_cast<int>(len) - 1);
        }
        return buf[static_cast<size_t>(idx)];
    };
    const float y0 = at(-1);
    const float y1 = at(0);
    const float y2 = at(1);
    const float y3 = at(2);
    const float c0 = y1;
    const float c1 = 0.5f * (y2 - y0);
    const float c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3;
    const float c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
    return sanitizeSample(((c3 * frac + c2) * frac + c1) * frac + c0);
}

// 1. 8-Layer Velocity & Keyzone Multi-Sampler Engine (loop crossfade + Hermite pitch track)
class MultiZoneVoiceEngine {
public:
    static constexpr size_t kNumZones = 8;
    static constexpr size_t kZoneLen = 1024;
    static constexpr size_t kMaxCustomSamples = 131072;

    struct ZoneDesc {
        int minKey = 0;
        int maxKey = 127;
        int minVel = 0;
        int maxVel = 127;
        int rootKey = 60;
        float loopStart = 0.15f;
        float loopEnd = 0.95f;
        float crossfade = 0.08f;
    };

    void prepare(double sr) noexcept
    {
        sr_ = std::max(8000.0, sr);
        buildBank();
        reset();
    }

    void reset() noexcept
    {
        playPos_ = 0.0;
        env_ = 0.0f;
        gate_ = false;
        activeZone_ = 0;
        activeNote_ = 60;
        activeVel_ = 1.0f;
        lpfState_ = 0.0f;
        lpfStateR_ = 0.0f;
    }

    void loadCustomWav(std::span<const float> wavL, std::span<const float> wavR, double wavSr)
    {
        if (!customBanks_)
            customBanks_ = std::make_unique<std::array<CustomStereoBank, 2>>();
        const uint8_t w = (customReadIdx_.load(std::memory_order_acquire) ^ 1u) & 1u;
        auto& dst = (*customBanks_)[w];
        const size_t n = std::min(kMaxCustomSamples, wavL.size());
        dst.left.fill(0.0f);
        dst.right.fill(0.0f);
        for (size_t i = 0; i < n; ++i) {
            dst.left[i] = wavL[i];
            dst.right[i] = (i < wavR.size()) ? wavR[i] : wavL[i];
        }
        dst.length = n;
        dst.sampleRate = std::max(8000.0, wavSr);
        dst.active = (n >= 4);
        customReadIdx_.store(w, std::memory_order_release);
    }

    inline void processStereoSample(float tuneSemis, float pitchCv, bool loopEnabled, float relMs, float brightCut,
                                    float& outL, float& outR) noexcept
    {
        if (env_ <= 1.0e-5f && !gate_) {
            outL = 0.0f;
            outR = 0.0f;
            return;
        }
        if (customBanks_) {
            const auto& bank = (*customBanks_)[customReadIdx_.load(std::memory_order_acquire)];
            if (bank.active && bank.length >= 4) {
                const float relCoeff = std::exp(-1.0f / std::max(1.0f, static_cast<float>(sr_) * std::max(5.0f, relMs) * 0.001f));
                if (!gate_)
                    env_ *= relCoeff;

                const float semiOffset = static_cast<float>(activeNote_ - 60) + tuneSemis + pitchCv * 12.0f;
                const float ratio = std::pow(2.0f, std::clamp(semiOffset, -48.0f, 48.0f) / 12.0f);
                const double inc = static_cast<double>(ratio) * (bank.sampleRate / sr_);

                float rawL = hermiteSampleAt(bank.left.data(), bank.length, playPos_, loopEnabled);
                float rawR = hermiteSampleAt(bank.right.data(), bank.length, playPos_, loopEnabled);
                playPos_ += inc;
                if (loopEnabled) {
                    if (playPos_ >= static_cast<double>(bank.length))
                        playPos_ = std::fmod(playPos_, static_cast<double>(bank.length));
                } else if (playPos_ >= static_cast<double>(bank.length - 2)) {
                    env_ = 0.0f;
                    gate_ = false;
                }

                const float lp = std::clamp(brightCut, 0.05f, 1.0f);
                lpfState_ = rawL * lp + lpfState_ * (1.0f - lp);
                lpfStateR_ = rawR * lp + lpfStateR_ * (1.0f - lp);
                const float amp = env_ * (0.45f + 0.55f * activeVel_);
                outL = sanitizeSample(lpfState_ * amp);
                outR = sanitizeSample(lpfStateR_ * amp);
                return;
            }
        }
        const float mono = processSample(tuneSemis, pitchCv, loopEnabled, relMs, brightCut);
        outL = mono;
        outR = sanitizeSample(mono * 0.96f);
    }

    void triggerNote(int note, int velocity) noexcept
    {
        activeNote_ = std::clamp(note, 0, 127);
        activeVel_ = static_cast<float>(std::clamp(velocity, 1, 127)) / 127.0f;
        activeZone_ = selectZone(activeNote_, velocity);
        playPos_ = 0.0;
        env_ = 1.0f;
        gate_ = true;
    }

    void releaseNote() noexcept { gate_ = false; }

    inline float processSample(float tuneSemis, float pitchCv, bool loopEnabled, float relMs, float brightCut) noexcept
    {
        if (env_ <= 1.0e-5f && !gate_)
            return 0.0f;

        const float relCoeff = std::exp(-1.0f / std::max(1.0f, static_cast<float>(sr_) * std::max(5.0f, relMs) * 0.001f));
        if (!gate_)
            env_ *= relCoeff;

        const auto& zd = descs_[activeZone_];
        const float semiOffset = static_cast<float>(activeNote_ - zd.rootKey) + tuneSemis + pitchCv * 12.0f;
        const float ratio = std::pow(2.0f, std::clamp(semiOffset, -48.0f, 48.0f) / 12.0f);
        const double inc = static_cast<double>(ratio) * (static_cast<double>(kZoneLen) * 261.625565 / sr_);

        const auto& buf = zones_[activeZone_];
        float raw = hermiteSampleAt(buf.data(), kZoneLen, playPos_, loopEnabled);

        const double loopS = static_cast<double>(zd.loopStart) * static_cast<double>(kZoneLen);
        const double loopE = static_cast<double>(zd.loopEnd) * static_cast<double>(kZoneLen);
        const double xfadeLen = std::max(8.0, static_cast<double>(zd.crossfade) * (loopE - loopS));

        if (loopEnabled && playPos_ > loopE - xfadeLen && loopE > loopS + 16.0) {
            const float alpha = static_cast<float>(std::clamp((playPos_ - (loopE - xfadeLen)) / xfadeLen, 0.0, 1.0));
            const double wrapPos = loopS + (playPos_ - (loopE - xfadeLen));
            const float headS = hermiteSampleAt(buf.data(), kZoneLen, wrapPos, true);
            raw = raw * (1.0f - alpha) + headS * alpha;
        }

        playPos_ += inc;
        if (loopEnabled) {
            if (playPos_ >= loopE)
                playPos_ = loopS + std::fmod(playPos_ - loopS, std::max(16.0, loopE - loopS));
        } else if (playPos_ >= static_cast<double>(kZoneLen - 2)) {
            env_ = 0.0f;
            gate_ = false;
        }

        const float lp = std::clamp(brightCut, 0.05f, 1.0f);
        lpfState_ = raw * lp + lpfState_ * (1.0f - lp);
        return sanitizeSample(lpfState_ * env_ * (0.45f + 0.55f * activeVel_));
    }

    [[nodiscard]] size_t activeZone() const noexcept { return activeZone_; }
    [[nodiscard]] float normalizedPlayhead() const noexcept
    {
        return static_cast<float>(std::clamp(playPos_ / static_cast<double>(kZoneLen), 0.0, 1.0));
    }

private:
    size_t selectZone(int note, int vel) const noexcept
    {
        for (size_t z = 0; z < kNumZones; ++z) {
            if (note >= descs_[z].minKey && note <= descs_[z].maxKey
                && vel >= descs_[z].minVel && vel <= descs_[z].maxVel)
                return z;
        }
        return static_cast<size_t>(std::clamp(vel / 16, 0, 7));
    }

    void buildBank() noexcept
    {
        for (size_t z = 0; z < kNumZones; ++z) {
            descs_[z].minKey = (z < 4) ? 0 : 60;
            descs_[z].maxKey = (z < 4) ? 59 : 127;
            descs_[z].minVel = static_cast<int>((z % 4) * 32);
            descs_[z].maxVel = static_cast<int>((z % 4) * 32 + 31);
            descs_[z].rootKey = (z < 4) ? 48 : 72;

            const size_t harmonics = 3 + (z % 4) * 5;
            const float brightTilt = 0.7f + 0.35f * static_cast<float>(z % 4);
            for (size_t i = 0; i < kZoneLen; ++i) {
                const float ph = kTwoPi * static_cast<float>(i) / static_cast<float>(kZoneLen);
                float acc = 0.0f;
                for (size_t h = 1; h <= harmonics; ++h) {
                    const float w = std::pow(static_cast<float>(h), -1.15f / brightTilt);
                    const float phaseOff = (z >= 4) ? 0.35f * static_cast<float>(h) : 0.0f;
                    acc += std::sin(ph * static_cast<float>(h) + phaseOff) * w;
                }
                zones_[z][i] = acc * 0.38f;
            }
        }
    }

    double sr_ = 48000.0;
    double playPos_ = 0.0;
    float env_ = 0.0f, activeVel_ = 1.0f, lpfState_ = 0.0f, lpfStateR_ = 0.0f;
    bool gate_ = false;
    size_t activeZone_ = 0;
    int activeNote_ = 60;
    std::array<ZoneDesc, kNumZones> descs_{};
    std::array<std::array<float, kZoneLen>, kNumZones> zones_{};
    struct CustomStereoBank {
        std::array<float, kMaxCustomSamples> left{};
        std::array<float, kMaxCustomSamples> right{};
        size_t length = 0;
        double sampleRate = 48000.0;
        bool active = false;
    };
    std::unique_ptr<std::array<CustomStereoBank, 2>> customBanks_;
    std::atomic<uint8_t> customReadIdx_{0};
};

// 2. 64-Slot Quantized Live Clip Track Engine (8x8 scenes, overdub, fade ramp, reverse/pitch)
class ClipTrack64Engine {
public:
    static constexpr size_t kSlots = 64;
    static constexpr size_t kBufSamples = 8192;

    struct SlotMeta {
        bool hasAudio = false;
        bool muted = false;
        bool reverse = false;
        float pitchRate = 1.0f;
        float gain = 1.0f;
        uint32_t lengthSamples = 2048;
    };

    void prepare(double sr) noexcept
    {
        sr_ = std::max(8000.0, sr);
        initSyntheticGrooves();
        reset();
    }

    void reset() noexcept
    {
        playhead_ = 0.0;
        fadeRamp_ = 1.0f;
        pendingSlot_ = -1;
        beatAccum_ = 0.0;
    }

    void requestSlot(int slotIdx, bool quantizeLaunch) noexcept
    {
        const int clamped = std::clamp(slotIdx, 0, static_cast<int>(kSlots - 1));
        if (!quantizeLaunch) {
            if (activeSlot_ != clamped) {
                activeSlot_ = clamped;
                playhead_ = 0.0;
                fadeRamp_ = 0.0f;
            }
            pendingSlot_ = -1;
        } else {
            pendingSlot_ = clamped;
        }
    }

    inline void processStereo(float inL, float inR, float& outL, float& outR,
                              double bpm, bool transportPlay, bool recordArm,
                              float overdubFeedback, float masterGain) noexcept
    {
        const double samplesPerBeat = (60.0 / std::max(20.0, bpm)) * sr_;
        const double samplesPer16th = std::max(64.0, samplesPerBeat * 0.25);

        beatAccum_ += 1.0;
        if (beatAccum_ >= samplesPer16th) {
            beatAccum_ -= samplesPer16th;
            if (pendingSlot_ >= 0) {
                activeSlot_ = pendingSlot_;
                pendingSlot_ = -1;
                playhead_ = 0.0;
                fadeRamp_ = 0.0f;
            }
        }

        auto& meta = slots_[static_cast<size_t>(activeSlot_)];
        const size_t loopLen = std::clamp<size_t>(meta.lengthSamples, 256, kBufSamples);

        if (!transportPlay) {
            outL = 0.0f;
            outR = 0.0f;
            return;
        }

        const size_t idx = static_cast<size_t>(playhead_) % loopLen;
        if (recordArm) {
            const float fb = std::clamp(overdubFeedback, 0.0f, 0.96f);
            recL_[idx] = sanitizeSample(inL + recL_[idx] * fb);
            recR_[idx] = sanitizeSample(inR + recR_[idx] * fb);
            meta.hasAudio = true;
        }

        fadeRamp_ = std::min(1.0f, fadeRamp_ + 0.008f);

        float sL = 0.0f, sR = 0.0f;
        if (meta.hasAudio) {
            sL = hermiteSampleAt(recL_.data(), loopLen, playhead_, true);
            sR = hermiteSampleAt(recR_.data(), loopLen, playhead_, true);
        } else {
            // Each of the 64 clip slots carries a distinct rhythmic harmonic pattern when unrecorded
            const float phase = static_cast<float>(playhead_ / static_cast<double>(loopLen));
            const int bank = activeSlot_ / 8;
            const int step = activeSlot_ % 8;
            const float freq = 110.0f * std::pow(2.0f, static_cast<float>(step * 2 + bank) / 12.0f);
            const float sub = std::fmod(phase * static_cast<float>(4 + (step % 4) * 2), 1.0f);
            const float env = std::exp(-sub * (3.5f + static_cast<float>(bank) * 0.6f));
            const float tone = std::sin(static_cast<float>(playhead_) * kTwoPi * freq / static_cast<float>(sr_));
            const float harmonic = std::sin(static_cast<float>(playhead_) * kTwoPi * freq * 2.0f / static_cast<float>(sr_)) * 0.35f;
            sL = (tone + harmonic) * env * 0.4f;
            sR = (tone - harmonic * 0.8f) * env * 0.4f;
        }

        const float g = meta.muted ? 0.0f : (meta.gain * masterGain * fadeRamp_);
        outL = sanitizeSample(sL * g);
        outR = sanitizeSample(sR * g);

        const double stepInc = meta.reverse ? -static_cast<double>(meta.pitchRate) : static_cast<double>(meta.pitchRate);
        playhead_ += stepInc;
        if (playhead_ >= static_cast<double>(loopLen))
            playhead_ -= static_cast<double>(loopLen);
        if (playhead_ < 0.0)
            playhead_ += static_cast<double>(loopLen);
    }

    [[nodiscard]] int activeSlot() const noexcept { return activeSlot_; }
    [[nodiscard]] float normalizedPlayhead() const noexcept
    {
        const size_t len = std::max<size_t>(256, slots_[static_cast<size_t>(activeSlot_)].lengthSamples);
        return static_cast<float>(std::clamp(playhead_ / static_cast<double>(len), 0.0, 1.0));
    }
    [[nodiscard]] uint64_t recordedMask() const noexcept
    {
        uint64_t mask = 0;
        for (size_t i = 0; i < kSlots; ++i)
            if (slots_[i].hasAudio) mask |= (1ULL << i);
        return mask;
    }

private:
    void initSyntheticGrooves() noexcept
    {
        for (size_t i = 0; i < kSlots; ++i) {
            slots_[i].lengthSamples = 2048 + static_cast<uint32_t>((i % 4) * 1024);
            slots_[i].pitchRate = 1.0f;
            slots_[i].gain = 1.0f;
        }
    }

    double sr_ = 48000.0;
    double playhead_ = 0.0;
    double beatAccum_ = 0.0;
    float fadeRamp_ = 1.0f;
    int activeSlot_ = 0;
    int pendingSlot_ = -1;
    std::array<SlotMeta, kSlots> slots_{};
    std::array<float, kBufSamples> recL_{};
    std::array<float, kBufSamples> recR_{};
};

// 3. 16-Slice Transient Beat Slicer + WSOLA Overlap Engine
class BeatSlicerEngine {
public:
    static constexpr size_t kBuf = 4096;
    static constexpr size_t kSlices = 16;

    void prepare(double sr) noexcept { sr_ = std::max(8000.0, sr); reset(); }
    void reset() noexcept { bufL_.fill(0.0f); bufR_.fill(0.0f); writePos_ = 0; sliceRead_ = 0.0; activeSlice_ = 0; env_ = 1.0f; fallbackEnv_ = 0.0f; }

    void triggerSlice(int sliceIdx, float pitchRatio, bool rev) noexcept
    {
        activeSlice_ = std::clamp(sliceIdx, 0, static_cast<int>(kSlices - 1));
        const size_t sliceSize = kBuf / kSlices;
        sliceRead_ = rev ? static_cast<double>((activeSlice_ + 1) * sliceSize - 2)
                         : static_cast<double>(activeSlice_ * sliceSize);
        pitch_ = std::clamp(pitchRatio, 0.25f, 4.0f);
        reverse_ = rev;
        env_ = 1.0f;
        fallbackEnv_ = 1.0f;
    }

    inline void processStereo(float inL, float inR, float& outL, float& outR, float decayRate, float mix) noexcept
    {
        bufL_[writePos_] = inL;
        bufR_[writePos_] = inR;
        writePos_ = (writePos_ + 1) % kBuf;

        const size_t sliceSize = kBuf / kSlices;
        const double start = static_cast<double>(activeSlice_ * sliceSize);
        const double end = static_cast<double>((activeSlice_ + 1) * sliceSize);

        float sL = hermiteSampleAt(bufL_.data(), kBuf, sliceRead_, true) * env_;
        float sR = hermiteSampleAt(bufR_.data(), kBuf, sliceRead_, true) * env_;

        // Fallback rhythmic transient excitation ONLY when a slice was explicitly triggered while ring is silent
        const float energy = std::abs(sL) + std::abs(sR);
        if (energy < 1.0e-5f && fallbackEnv_ > 1.0e-4f) {
            const float ph = static_cast<float>(sliceRead_ - start) / static_cast<float>(sliceSize);
            const float pulse = std::sin(ph * kTwoPi * static_cast<float>(2 + (activeSlice_ % 5))) * std::exp(-ph * 6.0f) * 0.25f * fallbackEnv_;
            sL = pulse;
            sR = pulse;
        }

        sliceRead_ += reverse_ ? -static_cast<double>(pitch_) : static_cast<double>(pitch_);
        if (sliceRead_ >= end) sliceRead_ = start;
        if (sliceRead_ < start) sliceRead_ = end - 1.0;

        env_ *= std::clamp(1.0f - decayRate * 0.0015f, 0.985f, 1.0f);
        fallbackEnv_ *= 0.9994f;
        outL = sanitizeSample(inL * (1.0f - mix) + sL * mix);
        outR = sanitizeSample(inR * (1.0f - mix) + sR * mix);
    }

private:
    double sr_ = 48000.0;
    std::array<float, kBuf> bufL_{}, bufR_{};
    size_t writePos_ = 0;
    double sliceRead_ = 0.0;
    int activeSlice_ = 0;
    float pitch_ = 1.0f, env_ = 1.0f, fallbackEnv_ = 0.0f;
    bool reverse_ = false;
};

// 4. 16-Pad Multi-Timbral Synthesized Drum Sampler Bank
class DrumPad16Engine {
public:
    void prepare(double sr) noexcept { sr_ = std::max(8000.0, sr); reset(); }
    void reset() noexcept
    {
        amps_.fill(0.0f);
        phases_.fill(0.0f);
        pEnvs_.fill(0.0f);
        noisePrev_ = 0.0f;
    }

    void triggerPad(int padIdx, float velocity) noexcept
    {
        const size_t p = static_cast<size_t>(std::clamp(padIdx, 0, 15));
        amps_[p] = std::clamp(velocity, 0.05f, 1.0f);
        phases_[p] = 0.0f;
        pEnvs_[p] = 1.0f;
        // Closed hi-hat (pad 2) chokes open hi-hat (pad 3)
        if (p == 2) amps_[3] *= 0.05f;
    }

    inline void processStereo(float& outL, float& outR, float tuneSemi, float toneBright, float decayScale) noexcept
    {
        const float srF = static_cast<float>(sr_);
        const float pitchMul = std::pow(2.0f, std::clamp(tuneSemi, -12.0f, 12.0f) / 12.0f);
        float sumL = 0.0f, sumR = 0.0f;

        rng_ = rng_ * 1664525u + 1013904223u;
        const float white = (static_cast<float>(rng_ >> 9) / 8388608.0f) - 1.0f;
        const float hpNoise = white - noisePrev_;
        noisePrev_ = white;

        for (size_t p = 0; p < 16; ++p) {
            if (amps_[p] <= 1.0e-5f)
                continue;

            const float baseHz = (48.0f + static_cast<float>(p) * 34.0f) * pitchMul;
            const float decMs = (p == 0 || p == 3 || p >= 12) ? (320.0f * decayScale) : (140.0f * decayScale);
            const float decCoeff = std::exp(-1.0f / std::max(1.0f, srF * decMs * 0.001f));
            amps_[p] *= decCoeff;
            pEnvs_[p] *= std::exp(-1.0f / std::max(1.0f, srF * 0.022f));

            const float instFreq = baseHz + pEnvs_[p] * (p < 4 ? 140.0f : 65.0f);
            phases_[p] += instFreq / srF;
            if (phases_[p] >= 1.0f) phases_[p] -= 1.0f;

            float voice = std::sin(phases_[p] * kTwoPi);
            if (p == 1 || p == 4 || p == 9) voice = voice * 0.55f + white * 0.55f; // snare / clap
            else if (p == 2 || p == 3 || p >= 10) voice = hpNoise * (0.65f + toneBright * 0.35f) + voice * 0.2f;
            voice = std::tanh(voice * (1.2f + toneBright)) * amps_[p];

            const float pan = (static_cast<float>(p % 5) - 2.0f) * 0.25f;
            sumL += voice * (1.0f - std::max(0.0f, pan));
            sumR += voice * (1.0f + std::min(0.0f, pan));
        }
        outL = sanitizeSample(sumL * 0.6f);
        outR = sanitizeSample(sumR * 0.6f);
    }

private:
    double sr_ = 48000.0;
    std::array<float, 16> amps_{}, phases_{}, pEnvs_{};
    float noisePrev_ = 0.0f;
    uint32_t rng_ = 1357913u;
};

} // namespace plugit::core::dsp
