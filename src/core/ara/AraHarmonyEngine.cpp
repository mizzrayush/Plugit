#include "plugit/core/ara/AraHarmonyEngine.h"
#include "plugit/core/ara/AraPitchAnalyzer.h"
#include "plugit/core/dsp/DspMath.h"
#include "signalsmith-stretch/signalsmith-stretch.h"
#include <algorithm>
#include <array>
#include <cmath>

namespace plugit::core::ara {

namespace {

std::vector<int> buildScaleIntervals(AraScaleType scale)
{
    switch (scale) {
    case AraScaleType::Chromatic:     return {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11};
    case AraScaleType::Major:         return {0, 2, 4, 5, 7, 9, 11};
    case AraScaleType::Minor:         return {0, 2, 3, 5, 7, 8, 10};
    case AraScaleType::Pentatonic:    return {0, 2, 4, 7, 9};
    case AraScaleType::Dorian:        return {0, 2, 3, 5, 7, 9, 10};
    case AraScaleType::Mixolydian:    return {0, 2, 4, 5, 7, 9, 10};
    case AraScaleType::HarmonicMinor: return {0, 2, 3, 5, 7, 8, 11};
    }
    return {0, 2, 4, 5, 7, 9, 11};
}

int findMaskPitchNearest(int midiInt, uint16_t mask, int stepOffset) noexcept
{
    std::array<int, 12> pcs{};
    int count = 0;
    for (int pc = 0; pc < 12; ++pc) {
        if ((mask & (1u << pc)) != 0u)
            pcs[static_cast<size_t>(count++)] = pc;
    }
    if (count == 0)
        return midiInt + stepOffset;

    std::vector<int> ladder;
    ladder.reserve(static_cast<size_t>(count * 10));
    for (int oct = 0; oct < 10; ++oct) {
        for (int i = 0; i < count; ++i)
            ladder.push_back(oct * 12 + pcs[static_cast<size_t>(i)]);
    }

    int bestIdx = 0;
    int bestDist = 9999;
    for (int i = 0; i < static_cast<int>(ladder.size()); ++i) {
        const int d = std::abs(ladder[static_cast<size_t>(i)] - midiInt);
        if (d < bestDist) {
            bestDist = d;
            bestIdx = i;
        }
    }
    const int tgtIdx = std::clamp(bestIdx + stepOffset, 0, static_cast<int>(ladder.size()) - 1);
    return ladder[static_cast<size_t>(tgtIdx)];
}

void stretchVoiceSegment(
    signalsmith::stretch::SignalsmithStretch<float>& stretch,
    const float* inL,
    const float* inR,
    int nSamples,
    float* outL,
    float* outR)
{
    constexpr int kChunk = 256;
    std::array<const float*, 2> inPtrs{};
    std::array<float*, 2> outPtrs{};
    std::array<float, kChunk> tmpInL{}, tmpInR{}, tmpOutL{}, tmpOutR{};

    int pos = 0;
    while (pos < nSamples) {
        const int block = std::min(kChunk, nSamples - pos);
        for (int i = 0; i < block; ++i) {
            tmpInL[static_cast<size_t>(i)] = inL[pos + i];
            tmpInR[static_cast<size_t>(i)] = inR[pos + i];
        }
        inPtrs = {tmpInL.data(), tmpInR.data()};
        outPtrs = {tmpOutL.data(), tmpOutR.data()};
        stretch.process(inPtrs, block, outPtrs, block);
        for (int i = 0; i < block; ++i) {
            outL[pos + i] = dsp::sanitizeAudio(tmpOutL[static_cast<size_t>(i)]);
            outR[pos + i] = dsp::sanitizeAudio(tmpOutR[static_cast<size_t>(i)]);
        }
        pos += block;
    }
}

} // namespace

AraHarmonyConfig AraHarmonyEngine::makePresetConfig(
    AraHarmonyVoicingMode mode,
    float wetMix,
    float stereoWidth) noexcept
{
    AraHarmonyConfig cfg;
    cfg.mode = mode;
    cfg.wetMix = std::clamp(wetMix, 0.0f, 1.0f);
    cfg.stereoWidth = std::clamp(stereoWidth, 0.0f, 1.0f);
    cfg.formantTrack = 0.85f;
    cfg.humanizeAmount = 0.35f;
    cfg.followDetectedChords = true;

    for (auto& v : cfg.voices)
        v = AraHarmonyVoice{};

    switch (mode) {
    case AraHarmonyVoicingMode::Off:
        cfg.wetMix = 0.0f;
        break;
    case AraHarmonyVoicingMode::ThirdAbove:
        cfg.voices[0] = {true, 2, 0, -0.8f, -3.5f, -0.35f, 6.0f, 4.0f};
        cfg.voices[1] = {true, 2, 0, -0.5f, -5.5f,  0.35f, 9.0f, 7.0f};
        break;
    case AraHarmonyVoicingMode::FifthAbove:
        cfg.voices[0] = {true, 4, 0, -1.5f, -4.5f, -0.40f, 7.0f, 4.0f};
        cfg.voices[1] = {true, -3, 0, 1.2f, -5.5f,  0.40f, 8.0f, 5.0f};
        break;
    case AraHarmonyVoicingMode::Triad:
        cfg.voices[0] = {true, 2, 0, -0.8f, -4.0f, -0.55f, 6.0f, 4.0f};
        cfg.voices[1] = {true, 4, 0, -1.6f, -5.0f,  0.55f, 9.0f, 5.0f};
        cfg.voices[2] = {true, -2, 0, 1.0f, -6.5f,  0.00f, 11.0f, 6.0f};
        break;
    case AraHarmonyVoicingMode::Octaves:
        cfg.voices[0] = {true, 0,  1, -3.0f, -5.0f, -0.50f, 5.0f, 4.0f};
        cfg.voices[1] = {true, 0, -1,  2.5f, -4.0f,  0.50f, 7.0f, 5.0f};
        break;
    case AraHarmonyVoicingMode::Gospel4:
        cfg.voices[0] = {true,  2,  0, -0.7f, -4.0f, -0.65f,  5.0f,  3.5f};
        cfg.voices[1] = {true,  4,  0, -1.4f, -4.8f,  0.65f,  8.0f,  4.5f};
        cfg.voices[2] = {true, -2,  0,  1.2f, -5.0f, -0.30f, 10.0f,  5.5f};
        cfg.voices[3] = {true,  0, -1,  2.8f, -6.5f,  0.30f, 13.0f,  6.0f};
        break;
    case AraHarmonyVoicingMode::ChordFollow:
        cfg.voices[0] = {true, 1, 0, -0.6f, -3.8f, -0.50f, 6.0f, 4.0f};
        cfg.voices[1] = {true, 2, 0, -1.3f, -4.6f,  0.50f, 9.0f, 5.0f};
        cfg.voices[2] = {true, -1, 0, 1.0f, -5.8f, -0.25f, 11.0f, 6.0f};
        break;
    }
    return cfg;
}

float AraHarmonyEngine::computeDiatonicIntervalSemis(
    float baseMidi,
    int rootPitchClass,
    AraScaleType scale,
    int diatonicSteps,
    int octaveOffset) noexcept
{
    const auto intervals = buildScaleIntervals(scale);
    const int nSteps = static_cast<int>(intervals.size());
    const int baseInt = static_cast<int>(std::lround(baseMidi));
    const int root = ((rootPitchClass % 12) + 12) % 12;

    std::vector<int> ladder;
    ladder.reserve(static_cast<size_t>(nSteps * 10));
    for (int oct = 0; oct < 10; ++oct) {
        for (int iv : intervals)
            ladder.push_back(oct * 12 + root + iv);
    }
    std::sort(ladder.begin(), ladder.end());

    int nearest = 0;
    int minDist = 9999;
    for (int i = 0; i < static_cast<int>(ladder.size()); ++i) {
        const int d = std::abs(ladder[static_cast<size_t>(i)] - baseInt);
        if (d < minDist) {
            minDist = d;
            nearest = i;
        }
    }

    const int tgt = std::clamp(nearest + diatonicSteps, 0, static_cast<int>(ladder.size()) - 1);
    const float targetMidi = static_cast<float>(ladder[static_cast<size_t>(tgt)] + octaveOffset * 12);
    return std::clamp(targetMidi - baseMidi, -24.0f, 24.0f);
}

float AraHarmonyEngine::resolveVoiceIntervalSemitones(
    const AraNoteSegment& note,
    const std::vector<AraChordEvent>& chords,
    const AraMusicalContext& ctx,
    const AraHarmonyConfig& config,
    const AraHarmonyVoice& voice) noexcept
{
    const float editedBase = note.detectedMidiPitch + note.pitchOffsetSemitones + note.fineTuneCents * 0.01f;
    if (config.followDetectedChords && !chords.empty()) {
        const int64_t midSample = (note.startSample + note.endSample) / 2;
        for (const auto& ch : chords) {
            if (midSample >= ch.startSample && midSample <= ch.endSample && ch.pitchMask != 0) {
                const int targetMidi = findMaskPitchNearest(
                    static_cast<int>(std::lround(editedBase)), ch.pitchMask, voice.diatonicSteps)
                    + voice.octaveOffset * 12;
                return std::clamp(static_cast<float>(targetMidi) - editedBase, -24.0f, 24.0f);
            }
        }
    }
    return computeDiatonicIntervalSemis(
        editedBase, ctx.rootPitchClass, ctx.scale, voice.diatonicSteps, voice.octaveOffset);
}

void AraHarmonyEngine::renderHarmonyOverlay(
    const AraSourceAudio& source,
    const AraAnalysisResult& analysis,
    const AraMusicalContext& ctx,
    const AraHarmonyConfig& config,
    std::vector<float>& outLeft,
    std::vector<float>& outRight,
    const std::atomic<bool>* cancelFlag)
{
    const int64_t nSamples = source.numSamples();
    outLeft.assign(static_cast<size_t>(std::max<int64_t>(0, nSamples)), 0.0f);
    outRight.assign(static_cast<size_t>(std::max<int64_t>(0, nSamples)), 0.0f);

    if (nSamples <= 0 || config.mode == AraHarmonyVoicingMode::Off || config.wetMix <= 0.001f)
        return;

    const double sr = std::max(8000.0, source.sampleRate);
    const int blockSamples = std::max(256, static_cast<int>(std::lround(sr * 0.055)));
    const int intervalSamples = std::max(64, static_cast<int>(std::lround(sr * 0.014)));
    signalsmith::stretch::SignalsmithStretch<float> stretch{91};
    stretch.configure(2, blockSamples, intervalSamples, false);

    const int fadeLen = std::max(32, static_cast<int>(sr * 0.015));

    for (size_t vIdx = 0; vIdx < config.voices.size(); ++vIdx) {
        const auto& voice = config.voices[vIdx];
        if (!voice.enabled)
            continue;
        if (cancelFlag != nullptr && cancelFlag->load(std::memory_order_relaxed))
            return;

        const float voiceGain = dsp::dbToGain(std::clamp(voice.gainDb, -36.0f, 6.0f)) * config.wetMix;
        const float pan = std::clamp(voice.pan * config.stereoWidth, -1.0f, 1.0f);
        const float angle = (pan * 0.5f + 0.5f) * 1.57079632679f;
        const float gainL = voiceGain * std::cos(angle);
        const float gainR = voiceGain * std::sin(angle);
        const int64_t humanDelay = static_cast<int64_t>(std::llround(
            voice.timingHumanizeMs * config.humanizeAmount * 0.001 * sr));

        for (const auto& note : analysis.notes) {
            if (note.muted || note.sibilanceRatio > 0.72f)
                continue;
            const int64_t s0 = std::clamp<int64_t>(note.startSample, 0, nSamples - 1);
            const int64_t s1 = std::clamp<int64_t>(note.endSample, s0 + 1, nSamples);
            const int segLen = static_cast<int>(s1 - s0);
            if (segLen < 32)
                continue;

            const float semis = resolveVoiceIntervalSemitones(note, analysis.chords, ctx, config, voice)
                + (voice.detuneCents * config.humanizeAmount * 0.01f);
            const float formant = voice.formantShiftSemis * config.formantTrack;

            std::vector<float> tmpL(static_cast<size_t>(segLen), 0.0f);
            std::vector<float> tmpR(static_cast<size_t>(segLen), 0.0f);
            stretch.reset();
            stretch.setTransposeSemitones(semis, 0.33f);
            stretch.setFormantSemitones(formant, true);
            stretchVoiceSegment(stretch,
                source.left.data() + s0, source.right.data() + s0, segLen,
                tmpL.data(), tmpR.data());

            const int xf = std::min(fadeLen, segLen / 4);
            const float voiceSibilanceAtten = 1.0f - std::clamp(note.sibilanceRatio, 0.0f, 0.75f);
            for (int j = 0; j < segLen; ++j) {
                const int64_t dst = s0 + note.timeOffsetSamples + humanDelay + j;
                if (dst < 0 || dst >= nSamples)
                    continue;
                float env = voiceSibilanceAtten;
                if (xf > 0 && j < xf)
                    env *= 0.5f * (1.0f - std::cos(3.14159265f * static_cast<float>(j) / static_cast<float>(xf)));
                else if (xf > 0 && j >= segLen - xf)
                    env *= 0.5f * (1.0f - std::cos(3.14159265f * static_cast<float>(segLen - 1 - j) / static_cast<float>(xf)));

                outLeft[static_cast<size_t>(dst)] = dsp::sanitizeAudio(
                    outLeft[static_cast<size_t>(dst)] + tmpL[static_cast<size_t>(j)] * gainL * env);
                outRight[static_cast<size_t>(dst)] = dsp::sanitizeAudio(
                    outRight[static_cast<size_t>(dst)] + tmpR[static_cast<size_t>(j)] * gainR * env);
            }
        }
    }
}

} // namespace plugit::core::ara
