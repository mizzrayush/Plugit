#include "plugit/core/ara/AraPitchAnalyzer.h"
#include "plugit/core/dsp/StretchPitchEngine.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <numeric>

namespace plugit::core::ara {

namespace {

constexpr double kTwoPi = 6.28318530717958647692;

float yinFramePitch(
    const float* window,
    int frameSize,
    double sampleRate,
    float& outConf) noexcept
{
    const int half = frameSize / 2;
    const int minLag = std::max(8, static_cast<int>(sampleRate / 1100.0));
    const int maxLag = std::min(half - 2, static_cast<int>(sampleRate / 55.0));
    if (maxLag <= minLag + 2) {
        outConf = 0.0f;
        return 0.0f;
    }

    std::array<float, 2048> cmndf{};
    cmndf[0] = 1.0f;
    double runningSum = 0.0;
    const int capLag = std::min(maxLag, static_cast<int>(cmndf.size()) - 2);

    for (int tau = 1; tau <= capLag; ++tau) {
        double diffSum = 0.0;
        for (int j = 0; j < half; ++j) {
            const double d = static_cast<double>(window[j]) - static_cast<double>(window[j + tau]);
            diffSum += d * d;
        }
        runningSum += diffSum;
        cmndf[static_cast<size_t>(tau)] = (runningSum > 1.0e-12)
            ? static_cast<float>(diffSum * static_cast<double>(tau) / runningSum)
            : 1.0f;
    }

    int bestTau = -1;
    float bestVal = 1.0f;
    constexpr float kThreshold = 0.16f;

    for (int tau = minLag; tau <= capLag; ++tau) {
        const float v = cmndf[static_cast<size_t>(tau)];
        if (v < kThreshold) {
            while (tau + 1 <= capLag && cmndf[static_cast<size_t>(tau + 1)] < cmndf[static_cast<size_t>(tau)])
                ++tau;
            bestTau = tau;
            bestVal = cmndf[static_cast<size_t>(tau)];
            break;
        }
        if (v < bestVal) {
            bestVal = v;
            bestTau = tau;
        }
    }

    if (bestTau < minLag) {
        outConf = 0.0f;
        return 0.0f;
    }

    // Parabolic interpolation around bestTau
    float refinedTau = static_cast<float>(bestTau);
    if (bestTau > 1 && bestTau < capLag) {
        const float y0 = cmndf[static_cast<size_t>(bestTau - 1)];
        const float y1 = cmndf[static_cast<size_t>(bestTau)];
        const float y2 = cmndf[static_cast<size_t>(bestTau + 1)];
        const float denom = 2.0f * (2.0f * y1 - y0 - y2);
        if (std::abs(denom) > 1.0e-7f)
            refinedTau += std::clamp((y0 - y2) / denom, -0.5f, 0.5f);
    }

    outConf = std::clamp(1.0f - bestVal, 0.0f, 1.0f);
    return (refinedTau > 1.0f) ? static_cast<float>(sampleRate / static_cast<double>(refinedTau)) : 0.0f;
}

float hzToMidi(float hz) noexcept
{
    return (hz > 20.0f) ? (69.0f + 12.0f * std::log2(hz / 440.0f)) : 0.0f;
}

float midiToHz(float midi) noexcept
{
    return 440.0f * std::pow(2.0f, (midi - 69.0f) / 12.0f);
}

const char* pitchClassName(int pc) noexcept
{
    static constexpr const char* kNames[12] = {
        "C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B"
    };
    return kNames[((pc % 12) + 12) % 12];
}

} // namespace

std::vector<PitchFrame> AraPitchAnalyzer::extractPitchTrack(
    std::span<const float> mono,
    double sampleRate,
    const std::atomic<bool>* cancelFlag,
    const std::function<void(float)>& onProgress)
{
    std::vector<PitchFrame> frames;
    if (mono.empty() || sampleRate < 8000.0)
        return frames;

    const int frameSize = std::clamp(static_cast<int>(std::lround(sampleRate * 0.042)), 512, 4096);
    const int hopSize = std::max(128, frameSize / 4);
    if (static_cast<int>(mono.size()) < frameSize)
        return frames;

    const size_t totalHops = (mono.size() - static_cast<size_t>(frameSize)) / static_cast<size_t>(hopSize) + 1;
    frames.reserve(totalHops);

    size_t stepIdx = 0;
    for (size_t pos = 0; pos + static_cast<size_t>(frameSize) <= mono.size(); pos += static_cast<size_t>(hopSize)) {
        if (cancelFlag != nullptr && cancelFlag->load(std::memory_order_relaxed))
            break;

        double sq = 0.0;
        for (int i = 0; i < frameSize; ++i) {
            const float s = mono[pos + static_cast<size_t>(i)];
            sq += static_cast<double>(s) * static_cast<double>(s);
        }
        const float rms = static_cast<float>(std::sqrt(sq / static_cast<double>(frameSize)));

        PitchFrame f;
        f.centerSample = static_cast<int64_t>(pos) + frameSize / 2;
        f.rmsEnergy = rms;
        if (rms > 0.0045f) {
            float conf = 0.0f;
            const float hz = yinFramePitch(mono.data() + pos, frameSize, sampleRate, conf);
            if (hz >= 55.0f && hz <= 1150.0f && conf >= 0.55f) {
                f.freqHz = hz;
                f.midiPitch = hzToMidi(hz);
                f.confidence = conf;
            }
        }
        frames.push_back(f);

        ++stepIdx;
        if (onProgress && (stepIdx % 16 == 0 || stepIdx == totalHops))
            onProgress(static_cast<float>(stepIdx) / static_cast<float>(std::max<size_t>(1, totalHops)));
    }
    return frames;
}

std::vector<AraNoteSegment> AraPitchAnalyzer::segmentNotes(
    std::span<const float> mono,
    const std::vector<PitchFrame>& frames,
    double sampleRate)
{
    std::vector<AraNoteSegment> notes;
    if (frames.empty() || sampleRate < 8000.0)
        return notes;

    const int64_t minLenSamples = static_cast<int64_t>(sampleRate * 0.065);
    const int64_t totalLen = static_cast<int64_t>(mono.size());

    size_t i = 0;
    uint64_t nextId = 1;
    while (i < frames.size()) {
        if (frames[i].confidence < 0.55f || frames[i].midiPitch <= 0.0f) {
            ++i;
            continue;
        }

        double pitchSum = frames[i].midiPitch;
        int pitchCount = 1;
        size_t j = i + 1;
        int unvoicedRun = 0;
        while (j < frames.size()) {
            const auto& cur = frames[j];
            const float meanPitch = static_cast<float>(pitchSum / static_cast<double>(pitchCount));
            if (cur.confidence >= 0.52f && cur.midiPitch > 0.0f) {
                if (std::abs(cur.midiPitch - meanPitch) > 0.85f)
                    break;
                pitchSum += cur.midiPitch;
                ++pitchCount;
                unvoicedRun = 0;
            } else {
                ++unvoicedRun;
                if (unvoicedRun > 2)
                    break;
            }
            ++j;
        }

        const size_t endIdx = (j > unvoicedRun + 1) ? (j - 1 - static_cast<size_t>(unvoicedRun)) : i;
        const int64_t hopHalf = (frames.size() >= 2)
            ? std::max<int64_t>(64, (frames[1].centerSample - frames[0].centerSample) / 2)
            : 256;
        const int64_t sStart = std::max<int64_t>(0, frames[i].centerSample - hopHalf);
        const int64_t sEnd = std::min<int64_t>(totalLen, frames[endIdx].centerSample + hopHalf);

        if (sEnd - sStart >= minLenSamples && pitchCount >= 2) {
            std::vector<float> pitches;
            pitches.reserve(endIdx - i + 1);
            float confSum = 0.0f;
            for (size_t k = i; k <= endIdx; ++k) {
                if (frames[k].midiPitch > 0.0f) {
                    pitches.push_back(frames[k].midiPitch);
                    confSum += frames[k].confidence;
                }
            }
            if (!pitches.empty()) {
                std::vector<float> sorted = pitches;
                std::nth_element(sorted.begin(), sorted.begin() + sorted.size() / 2, sorted.end());
                const float medianMidi = sorted[sorted.size() / 2];

                AraNoteSegment seg;
                seg.id = nextId++;
                seg.startSample = sStart;
                seg.endSample = sEnd;
                seg.detectedMidiPitch = medianMidi;
                seg.detectedFreqHz = midiToHz(medianMidi);
                seg.confidence = confSum / static_cast<float>(pitches.size());

                for (size_t b = 0; b < seg.pitchCurve.size(); ++b) {
                    const size_t idx = std::min(pitches.size() - 1,
                        (b * pitches.size()) / seg.pitchCurve.size());
                    seg.pitchCurve[b] = std::clamp(pitches[idx] - medianMidi, -2.0f, 2.0f);
                }
                notes.push_back(std::move(seg));
            }
        }
        i = std::max(i + 1, endIdx + 1);
    }
    return notes;
}

void AraPitchAnalyzer::estimateKeyAndScale(
    const std::vector<AraNoteSegment>& notes,
    int& outRootPitchClass,
    AraScaleType& outScale)
{
    outRootPitchClass = 0;
    outScale = AraScaleType::Major;
    if (notes.empty())
        return;

    // Krumhansl-Schmuckler pitch-class profiles (duration-weighted)
    static constexpr double kMaj[12] = {6.35, 2.23, 3.48, 2.33, 4.38, 4.09, 2.52, 5.19, 2.39, 3.66, 2.29, 2.88};
    static constexpr double kMin[12] = {6.33, 2.68, 3.52, 5.38, 2.60, 3.53, 2.54, 4.75, 3.98, 2.69, 3.34, 3.17};

    std::array<double, 12> hist{};
    for (const auto& n : notes) {
        const int midi = static_cast<int>(std::lround(n.detectedMidiPitch));
        const int pc = ((midi % 12) + 12) % 12;
        const double dur = static_cast<double>(std::max<int64_t>(1, n.endSample - n.startSample));
        hist[static_cast<size_t>(pc)] += dur * std::max(0.2, static_cast<double>(n.confidence));
    }

    auto corrScore = [&hist](int root, const double (&prof)[12]) {
        double meanH = 0.0, meanP = 0.0;
        for (int i = 0; i < 12; ++i) {
            meanH += hist[static_cast<size_t>((root + i) % 12)];
            meanP += prof[i];
        }
        meanH /= 12.0;
        meanP /= 12.0;
        double num = 0.0, denH = 0.0, denP = 0.0;
        for (int i = 0; i < 12; ++i) {
            const double dh = hist[static_cast<size_t>((root + i) % 12)] - meanH;
            const double dp = prof[i] - meanP;
            num += dh * dp;
            denH += dh * dh;
            denP += dp * dp;
        }
        const double den = std::sqrt(std::max(1.0e-12, denH * denP));
        return num / den;
    };

    double bestScore = -1.0e9;
    for (int r = 0; r < 12; ++r) {
        const double sMaj = corrScore(r, kMaj);
        if (sMaj > bestScore) {
            bestScore = sMaj;
            outRootPitchClass = r;
            outScale = AraScaleType::Major;
        }
        const double sMin = corrScore(r, kMin);
        if (sMin > bestScore) {
            bestScore = sMin;
            outRootPitchClass = r;
            outScale = AraScaleType::Minor;
        }
    }
}

std::vector<AraChordEvent> AraPitchAnalyzer::detectChords(
    const std::vector<AraNoteSegment>& notes,
    int64_t totalSamples,
    double sampleRate,
    double tempoBpm)
{
    std::vector<AraChordEvent> chords;
    if (totalSamples <= 0 || sampleRate < 8000.0)
        return chords;

    const double barSec = (240.0 / std::clamp(tempoBpm, 40.0, 240.0));
    const int64_t barSamples = std::max<int64_t>(1, static_cast<int64_t>(std::lround(barSec * sampleRate)));

    for (int64_t bStart = 0; bStart < totalSamples; bStart += barSamples) {
        const int64_t bEnd = std::min(totalSamples, bStart + barSamples);
        std::array<double, 12> pcWeight{};
        double totalW = 0.0;
        for (const auto& n : notes) {
            const int64_t ov = std::min(bEnd, n.endSample) - std::max(bStart, n.startSample);
            if (ov > 0) {
                const int pc = ((static_cast<int>(std::lround(n.detectedMidiPitch)) % 12) + 12) % 12;
                pcWeight[static_cast<size_t>(pc)] += static_cast<double>(ov);
                totalW += static_cast<double>(ov);
            }
        }
        if (totalW <= 0.0)
            continue;

        int bestRoot = 0;
        bool bestMinor = false;
        double bestMatch = -1.0;
        for (int r = 0; r < 12; ++r) {
            const double majScore = pcWeight[static_cast<size_t>(r)]
                + 0.7 * pcWeight[static_cast<size_t>((r + 4) % 12)]
                + 0.6 * pcWeight[static_cast<size_t>((r + 7) % 12)];
            if (majScore > bestMatch) {
                bestMatch = majScore;
                bestRoot = r;
                bestMinor = false;
            }
            const double minScore = pcWeight[static_cast<size_t>(r)]
                + 0.7 * pcWeight[static_cast<size_t>((r + 3) % 12)]
                + 0.6 * pcWeight[static_cast<size_t>((r + 7) % 12)];
            if (minScore > bestMatch) {
                bestMatch = minScore;
                bestRoot = r;
                bestMinor = true;
            }
        }
        AraChordEvent ev;
        ev.startSample = bStart;
        ev.endSample = bEnd;
        ev.rootPitchClass = static_cast<uint8_t>(bestRoot);
        ev.pitchMask = static_cast<uint16_t>((1u << bestRoot)
            | (1u << ((bestRoot + (bestMinor ? 3 : 4)) % 12))
            | (1u << ((bestRoot + 7) % 12)));
        ev.label = std::string(pitchClassName(bestRoot)) + (bestMinor ? "m" : "maj");
        chords.push_back(std::move(ev));
    }
    return chords;
}

float AraPitchAnalyzer::quantizeMidiToScale(
    float midiNote,
    int rootPitchClass,
    AraScaleType scale) noexcept
{
    return dsp::StretchPitchEngine::nearestScaleMidi(
        midiNote, static_cast<int>(scale), rootPitchClass);
}

AraSourceAudio AraPitchAnalyzer::generateSyntheticVocalClip(
    double sampleRate,
    double durationSec)
{
    AraSourceAudio clip;
    clip.clipId = "demo_vocal";
    clip.clipName = "Demo Synth Vocal";
    clip.sampleRate = std::max(8000.0, sampleRate);
    const int64_t totalSamples = std::max<int64_t>(4096, static_cast<int64_t>(std::lround(clip.sampleRate * durationSec)));
    clip.left.assign(static_cast<size_t>(totalSamples), 0.0f);
    clip.right.assign(static_cast<size_t>(totalSamples), 0.0f);

    // 8 expressive melodic notes (C4 D4 E4 G4 F4 E4 D4 C4) with realistic vibrato & slight sharp/flat human drift
    static constexpr float kMidis[8] = {60.15f, 62.35f, 64.08f, 67.28f, 65.18f, 63.85f, 62.10f, 60.05f};
    const double noteDur = static_cast<double>(totalSamples) / 8.0;
    double phase = 0.0;

    for (int64_t i = 0; i < totalSamples; ++i) {
        const int noteIdx = std::clamp(static_cast<int>(static_cast<double>(i) / noteDur), 0, 7);
        const double localPos = (static_cast<double>(i) - static_cast<double>(noteIdx) * noteDur) / noteDur;
        const float envAttack = static_cast<float>(std::min(1.0, localPos / 0.08));
        const float envRelease = static_cast<float>(std::min(1.0, (1.0 - localPos) / 0.14));
        const float env = envAttack * envRelease;

        const float vib = 0.18f * std::sin(static_cast<float>(kTwoPi * 5.2 * static_cast<double>(i) / clip.sampleRate))
            * static_cast<float>(std::clamp((localPos - 0.12) * 3.0, 0.0, 1.0));
        const float hz = midiToHz(kMidis[noteIdx] + vib);
        phase += static_cast<double>(hz) / clip.sampleRate;
        if (phase >= 1.0)
            phase -= std::floor(phase);

        // Rich formant-like harmonic stack (fundamental + 2nd + 3rd + 4th partial)
        const double p = phase * kTwoPi;
        const float sig = (0.58f * static_cast<float>(std::sin(p))
            + 0.28f * static_cast<float>(std::sin(2.0 * p))
            + 0.14f * static_cast<float>(std::sin(3.0 * p))
            + 0.06f * static_cast<float>(std::sin(4.0 * p))) * env * 0.45f;

        const float pan = 0.08f * static_cast<float>(std::sin(static_cast<double>(noteIdx) * 1.1));
        clip.left[static_cast<size_t>(i)] = sig * (1.0f - pan);
        clip.right[static_cast<size_t>(i)] = sig * (1.0f + pan);
    }
    return clip;
}

} // namespace plugit::core::ara
