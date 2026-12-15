#include "plugit/core/ara/AraNoteOperations.h"
#include "plugit/core/ara/AraPitchAnalyzer.h"
#include "plugit/core/dsp/DspMath.h"
#include <algorithm>
#include <cmath>
#include <numeric>

namespace plugit::core::ara {

namespace {

int findSegmentIndexById(const std::vector<AraNoteSegment>& notes, uint64_t id) noexcept
{
    for (size_t i = 0; i < notes.size(); ++i) {
        if (notes[i].id == id)
            return static_cast<int>(i);
    }
    return -1;
}

std::array<float, 32> resampleCurve(const std::array<float, 32>& src, float startFrac, float endFrac) noexcept
{
    std::array<float, 32> out{};
    const float span = std::max(0.01f, endFrac - startFrac);
    for (size_t i = 0; i < out.size(); ++i) {
        const float t = startFrac + (static_cast<float>(i) / 31.0f) * span;
        const float pos = std::clamp(t, 0.0f, 1.0f) * 31.0f;
        const size_t i0 = static_cast<size_t>(pos);
        const size_t i1 = std::min<size_t>(31, i0 + 1);
        const float frac = pos - static_cast<float>(i0);
        out[i] = src[i0] + (src[i1] - src[i0]) * frac;
    }
    return out;
}

} // namespace

float AraNoteOperations::computeSibilanceRatio(
    std::span<const float> mono,
    int64_t startSample,
    int64_t endSample,
    double sampleRate) noexcept
{
    const int64_t nTotal = static_cast<int64_t>(mono.size());
    if (nTotal <= 2 || sampleRate <= 1000.0)
        return 0.0f;

    const int64_t s0 = std::clamp<int64_t>(startSample, 0, nTotal - 2);
    const int64_t s1 = std::clamp<int64_t>(endSample, s0 + 2, nTotal);
    const int64_t len = s1 - s0;
    if (len < 16)
        return 0.0f;

    double energy = 0.0;
    double hfEnergy = 0.0;
    int64_t zcr = 0;
    float prevHp = 0.0f;
    float prevX = mono[static_cast<size_t>(s0)];
    // Simple 1st-order ~4.5 kHz high-pass difference energy + ZCR
    const float alpha = static_cast<float>(std::exp(-2.0 * 3.14159265358979 * 4200.0 / sampleRate));

    for (int64_t i = s0 + 1; i < s1; ++i) {
        const float x = mono[static_cast<size_t>(i)];
        energy += static_cast<double>(x) * static_cast<double>(x);
        const float hp = alpha * (prevHp + x - prevX);
        prevHp = hp;
        prevX = x;
        hfEnergy += static_cast<double>(hp) * static_cast<double>(hp);
        if ((mono[static_cast<size_t>(i - 1)] < 0.0f && x >= 0.0f)
            || (mono[static_cast<size_t>(i - 1)] >= 0.0f && x < 0.0f)) {
            ++zcr;
        }
    }

    if (energy < 1.0e-7)
        return 0.0f;

    const double durationSec = static_cast<double>(len) / sampleRate;
    const double zcrHz = (static_cast<double>(zcr) * 0.5) / std::max(0.005, durationSec);
    const double hfRatio = hfEnergy / std::max(1.0e-9, energy);

    const float zcrNorm = std::clamp(static_cast<float>((zcrHz - 1800.0) / 4200.0), 0.0f, 1.0f);
    const float hfNorm = std::clamp(static_cast<float>(hfRatio * 1.45), 0.0f, 1.0f);
    return std::clamp(0.45f * zcrNorm + 0.55f * hfNorm, 0.0f, 1.0f);
}

void AraNoteOperations::classifyClipSibilance(
    std::span<const float> mono,
    std::vector<AraNoteSegment>& notes,
    double sampleRate)
{
    for (auto& n : notes)
        n.sibilanceRatio = computeSibilanceRatio(mono, n.startSample, n.endSample, sampleRate);
}

uint64_t AraNoteOperations::allocateNextNoteId(const std::vector<AraNoteSegment>& notes) noexcept
{
    uint64_t maxId = 0;
    for (const auto& n : notes)
        maxId = std::max(maxId, n.id);
    return maxId + 1;
}

uint64_t AraNoteOperations::allocateNextWarpId(const std::vector<AraWarpMarker>& markers) noexcept
{
    uint64_t maxId = 0;
    for (const auto& w : markers)
        maxId = std::max(maxId, w.id);
    return maxId + 1;
}

uint64_t AraNoteOperations::splitNoteAtSample(
    std::vector<AraNoteSegment>& notes,
    uint64_t noteId,
    int64_t splitSample,
    std::span<const float> mono,
    double sampleRate)
{
    const int idx = findSegmentIndexById(notes, noteId);
    if (idx < 0)
        return 0;

    AraNoteSegment& left = notes[static_cast<size_t>(idx)];
    const int64_t minHalf = std::max<int64_t>(256, static_cast<int64_t>(sampleRate * 0.025));
    if (left.endSample - left.startSample < minHalf * 2)
        return 0;

    const int64_t clampedSplit = std::clamp(splitSample, left.startSample + minHalf, left.endSample - minHalf);
    const float splitFrac = static_cast<float>(clampedSplit - left.startSample)
        / static_cast<float>(std::max<int64_t>(1, left.endSample - left.startSample));

    AraNoteSegment right = left;
    right.id = allocateNextNoteId(notes);
    right.startSample = clampedSplit;
    right.endSample = left.endSample;
    left.endSample = clampedSplit;

    const auto origCurve = left.pitchCurve;
    left.pitchCurve = resampleCurve(origCurve, 0.0f, splitFrac);
    right.pitchCurve = resampleCurve(origCurve, splitFrac, 1.0f);

    // Refine split MIDI centers slightly if mono waveform is available
    if (!mono.empty() && sampleRate > 1000.0) {
        left.sibilanceRatio = computeSibilanceRatio(mono, left.startSample, left.endSample, sampleRate);
        right.sibilanceRatio = computeSibilanceRatio(mono, right.startSample, right.endSample, sampleRate);

        float leftMeanDev = 0.0f;
        float rightMeanDev = 0.0f;
        for (size_t k = 0; k < 32; ++k) {
            leftMeanDev += left.pitchCurve[k];
            rightMeanDev += right.pitchCurve[k];
        }
        leftMeanDev /= 32.0f;
        rightMeanDev /= 32.0f;
        left.detectedMidiPitch = std::clamp(left.detectedMidiPitch + leftMeanDev * 0.25f, 24.0f, 108.0f);
        right.detectedMidiPitch = std::clamp(right.detectedMidiPitch + rightMeanDev * 0.25f, 24.0f, 108.0f);
        left.detectedFreqHz = static_cast<float>(440.0 * std::pow(2.0, (left.detectedMidiPitch - 69.0) / 12.0));
        right.detectedFreqHz = static_cast<float>(440.0 * std::pow(2.0, (right.detectedMidiPitch - 69.0) / 12.0));
    }

    const uint64_t newId = right.id;
    notes.insert(notes.begin() + idx + 1, std::move(right));
    return newId;
}

bool AraNoteOperations::joinAdjacentNotes(
    std::vector<AraNoteSegment>& notes,
    uint64_t firstNoteId,
    uint64_t secondNoteId,
    std::span<const float> mono,
    double sampleRate)
{
    if (firstNoteId == 0 || secondNoteId == 0 || firstNoteId == secondNoteId)
        return false;

    const int iA = findSegmentIndexById(notes, firstNoteId);
    const int iB = findSegmentIndexById(notes, secondNoteId);
    if (iA < 0 || iB < 0)
        return false;

    const int firstIdx = (notes[static_cast<size_t>(iA)].startSample <= notes[static_cast<size_t>(iB)].startSample) ? iA : iB;
    const int secondIdx = (firstIdx == iA) ? iB : iA;

    AraNoteSegment a = notes[static_cast<size_t>(firstIdx)];
    const AraNoteSegment b = notes[static_cast<size_t>(secondIdx)];

    const float lenA = static_cast<float>(std::max<int64_t>(1, a.endSample - a.startSample));
    const float lenB = static_cast<float>(std::max<int64_t>(1, b.endSample - b.startSample));
    const float sumLen = lenA + lenB;
    const float wA = lenA / sumLen;
    const float wB = lenB / sumLen;

    a.startSample = std::min(a.startSample, b.startSample);
    a.endSample = std::max(a.endSample, b.endSample);
    a.detectedMidiPitch = a.detectedMidiPitch * wA + b.detectedMidiPitch * wB;
    a.detectedFreqHz = static_cast<float>(440.0 * std::pow(2.0, (a.detectedMidiPitch - 69.0) / 12.0));
    a.pitchOffsetSemitones = a.pitchOffsetSemitones * wA + b.pitchOffsetSemitones * wB;
    a.fineTuneCents = a.fineTuneCents * wA + b.fineTuneCents * wB;
    a.pitchDriftScale = a.pitchDriftScale * wA + b.pitchDriftScale * wB;
    a.vibratoScale = a.vibratoScale * wA + b.vibratoScale * wB;
    a.formantShiftSemitones = a.formantShiftSemitones * wA + b.formantShiftSemitones * wB;
    a.gainDb = a.gainDb * wA + b.gainDb * wB;
    a.sibilanceGainDb = a.sibilanceGainDb * wA + b.sibilanceGainDb * wB;
    a.confidence = std::max(a.confidence, b.confidence);
    a.muted = a.muted && b.muted;

    for (size_t k = 0; k < 16; ++k)
        a.pitchCurve[k] = a.pitchCurve[std::min<size_t>(31, k * 2)];
    for (size_t k = 16; k < 32; ++k)
        a.pitchCurve[k] = b.pitchCurve[std::min<size_t>(31, (k - 16) * 2)];

    if (!mono.empty() && sampleRate > 1000.0)
        a.sibilanceRatio = computeSibilanceRatio(mono, a.startSample, a.endSample, sampleRate);
    else
        a.sibilanceRatio = a.sibilanceRatio * wA + b.sibilanceRatio * wB;

    notes[static_cast<size_t>(firstIdx)] = std::move(a);
    notes.erase(notes.begin() + secondIdx);
    return true;
}

uint64_t AraNoteOperations::findAdjacentRightNoteId(
    const std::vector<AraNoteSegment>& notes,
    uint64_t noteId) noexcept
{
    const int idx = findSegmentIndexById(notes, noteId);
    if (idx < 0)
        return 0;

    const int64_t curEnd = notes[static_cast<size_t>(idx)].startSample;
    uint64_t bestId = 0;
    int64_t bestStart = std::numeric_limits<int64_t>::max();
    for (const auto& candidate : notes) {
        if (candidate.id != noteId && candidate.startSample >= curEnd && candidate.startSample < bestStart) {
            bestStart = candidate.startSample;
            bestId = candidate.id;
        }
    }
    return bestId;
}

void AraNoteOperations::normalizeNoteGainToTargetRms(
    std::span<const float> mono,
    std::vector<AraNoteSegment>& notes,
    float targetRmsDb)
{
    const int64_t total = static_cast<int64_t>(mono.size());
    if (total <= 0)
        return;

    for (auto& n : notes) {
        if (n.sibilanceRatio > 0.65f)
            continue;
        const int64_t s0 = std::clamp<int64_t>(n.startSample, 0, total - 1);
        const int64_t s1 = std::clamp<int64_t>(n.endSample, s0 + 1, total);
        double sq = 0.0;
        for (int64_t i = s0; i < s1; ++i) {
            const double x = mono[static_cast<size_t>(i)];
            sq += x * x;
        }
        const float rms = static_cast<float>(std::sqrt(sq / static_cast<double>(s1 - s0)));
        if (rms > 0.004f) {
            const float curDb = 20.0f * std::log10(rms);
            const float delta = std::clamp(targetRmsDb - curDb, -10.0f, 10.0f);
            n.gainDb = std::clamp(delta * 0.65f, -12.0f, 12.0f);
        }
    }
}

} // namespace plugit::core::ara
