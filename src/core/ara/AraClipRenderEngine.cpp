#include "plugit/core/ara/AraClipRenderEngine.h"
#include "plugit/core/ara/AraPitchAnalyzer.h"
#include "plugit/core/dsp/DspMath.h"
#include "signalsmith-stretch/signalsmith-stretch.h"
#include <algorithm>
#include <array>
#include <cmath>

namespace plugit::core::ara {

namespace {

int64_t warpSourceToTarget(int64_t srcSample, const std::vector<AraWarpMarker>& markers, float globalStretch) noexcept
{
    const double baseScale = 1.0 / std::clamp(static_cast<double>(globalStretch), 0.25, 4.0);
    if (markers.empty())
        return static_cast<int64_t>(std::llround(static_cast<double>(srcSample) * baseScale));

    if (srcSample <= markers.front().sourceSample) {
        const int64_t delta = markers.front().targetSample - markers.front().sourceSample;
        return std::max<int64_t>(0, static_cast<int64_t>(std::llround(static_cast<double>(srcSample + delta) * baseScale)));
    }
    for (size_t i = 0; i + 1 < markers.size(); ++i) {
        const auto& a = markers[i];
        const auto& b = markers[i + 1];
        if (srcSample >= a.sourceSample && srcSample <= b.sourceSample) {
            const double span = static_cast<double>(std::max<int64_t>(1, b.sourceSample - a.sourceSample));
            const double frac = static_cast<double>(srcSample - a.sourceSample) / span;
            const double tgt = static_cast<double>(a.targetSample) + frac * static_cast<double>(b.targetSample - a.targetSample);
            return std::max<int64_t>(0, static_cast<int64_t>(std::llround(tgt * baseScale)));
        }
    }
    const auto& last = markers.back();
    const int64_t tailDelta = last.targetSample - last.sourceSample;
    return std::max<int64_t>(0, static_cast<int64_t>(std::llround(static_cast<double>(srcSample + tailDelta) * baseScale)));
}

void processStretchSegment(
    signalsmith::stretch::SignalsmithStretch<float>& stretch,
    const float* inL,
    const float* inR,
    int inCount,
    float* outL,
    float* outR,
    int outCount)
{
    constexpr int kChunk = 256;
    std::array<const float*, 2> inPtrs{};
    std::array<float*, 2> outPtrs{};
    std::array<float, kChunk> padInL{};
    std::array<float, kChunk> padInR{};
    std::array<float, kChunk> tmpOutL{};
    std::array<float, kChunk> tmpOutR{};

    int inCursor = 0;
    int outCursor = 0;
    while (outCursor < outCount) {
        const int wantOut = std::min(kChunk, outCount - outCursor);
        const double ratio = (outCount > 0) ? (static_cast<double>(inCount) / static_cast<double>(outCount)) : 1.0;
        const int wantIn = std::clamp(static_cast<int>(std::lround(static_cast<double>(wantOut) * ratio)), 1, kChunk);

        for (int i = 0; i < wantIn; ++i) {
            const int srcIdx = std::min(inCount - 1, inCursor + i);
            padInL[static_cast<size_t>(i)] = inL[srcIdx];
            padInR[static_cast<size_t>(i)] = inR[srcIdx];
        }
        inCursor += wantIn;

        inPtrs = {padInL.data(), padInR.data()};
        outPtrs = {tmpOutL.data(), tmpOutR.data()};
        stretch.process(inPtrs, wantIn, outPtrs, wantOut);

        for (int i = 0; i < wantOut; ++i) {
            outL[outCursor + i] = dsp::sanitizeAudio(tmpOutL[static_cast<size_t>(i)]);
            outR[outCursor + i] = dsp::sanitizeAudio(tmpOutR[static_cast<size_t>(i)]);
        }
        outCursor += wantOut;
    }
}

} // namespace

void AraClipRenderEngine::buildWaveformPeaks(
    std::span<const float> left,
    std::span<const float> right,
    std::array<float, 512>& outMin,
    std::array<float, 512>& outMax) noexcept
{
    outMin.fill(0.0f);
    outMax.fill(0.0f);
    const size_t n = std::min(left.size(), right.size());
    if (n == 0)
        return;

    for (size_t b = 0; b < 512; ++b) {
        const size_t s0 = (b * n) / 512;
        const size_t s1 = std::max(s0 + 1, ((b + 1) * n) / 512);
        float mn = 1.0f;
        float mx = -1.0f;
        for (size_t i = s0; i < std::min(n, s1); ++i) {
            const float m = 0.5f * (left[i] + right[i]);
            mn = std::min(mn, m);
            mx = std::max(mx, m);
        }
        outMin[b] = mn;
        outMax[b] = mx;
    }
}

std::unique_ptr<AraRenderedClip> AraClipRenderEngine::renderClip(
    const AraSourceAudio& source,
    const AraAnalysisResult& analysis,
    const AraMusicalContext& musicalCtx,
    const AraRenderSettings& settings,
    uint64_t newVersion,
    const std::atomic<bool>* cancelFlag)
{
    auto clip = std::make_unique<AraRenderedClip>();
    clip->clipId = source.clipId;
    clip->clipName = source.clipName;
    clip->sampleRate = std::max(8000.0, source.sampleRate);
    clip->version = newVersion;
    clip->notes = analysis.notes;
    clip->warpMarkers = analysis.warpMarkers;
    clip->chords = analysis.chords;
    clip->musicalContext = musicalCtx;

    const int64_t srcLen = source.numSamples();
    if (srcLen <= 0)
        return clip;

    const double stretchScale = 1.0 / std::clamp(static_cast<double>(settings.globalStretchFactor), 0.25, 4.0);
    int64_t outLen = std::max<int64_t>(srcLen, warpSourceToTarget(srcLen, clip->warpMarkers, settings.globalStretchFactor));
    for (const auto& note : clip->notes) {
        const int64_t baseEnd = warpSourceToTarget(note.endSample, clip->warpMarkers, settings.globalStretchFactor);
        const int64_t noteLen = std::max<int64_t>(1, baseEnd - warpSourceToTarget(note.startSample, clip->warpMarkers, settings.globalStretchFactor));
        const int64_t shiftedEnd = note.timeOffsetSamples + warpSourceToTarget(note.startSample, clip->warpMarkers, settings.globalStretchFactor)
            + static_cast<int64_t>(std::llround(static_cast<double>(noteLen) / std::clamp(static_cast<double>(note.stretchRatio), 0.25, 4.0)));
        outLen = std::max(outLen, shiftedEnd);
    }
    outLen = std::clamp<int64_t>(outLen, 64, static_cast<int64_t>(clip->sampleRate * 180.0));

    // Start with unedited stereo bed (attenuated in regions owned by note blobs so non-pitched consonants/breaths stay natural)
    clip->left.assign(static_cast<size_t>(outLen), 0.0f);
    clip->right.assign(static_cast<size_t>(outLen), 0.0f);
    for (int64_t i = 0; i < outLen; ++i) {
        const double srcPos = static_cast<double>(i) / stretchScale;
        const int64_t idx = std::clamp<int64_t>(static_cast<int64_t>(srcPos), 0, srcLen - 1);
        clip->left[static_cast<size_t>(i)] = dsp::sanitizeAudio(source.left[static_cast<size_t>(idx)]);
        clip->right[static_cast<size_t>(i)] = dsp::sanitizeAudio(source.right[static_cast<size_t>(idx)]);
    }

    // Check whether any pitch/formant/time edits or global pitch snap are active
    const int blockSamples = std::max(256, static_cast<int>(std::lround(clip->sampleRate * 0.055)));
    const int intervalSamples = std::max(64, static_cast<int>(std::lround(clip->sampleRate * 0.014)));
    signalsmith::stretch::SignalsmithStretch<float> stretch{77};
    stretch.configure(2, blockSamples, intervalSamples, false);

    const int fadeLen = std::max(32, static_cast<int>(clip->sampleRate * 0.012));

    for (const auto& note : clip->notes) {
        if (cancelFlag != nullptr && cancelFlag->load(std::memory_order_relaxed))
            break;

        const float snappedMidi = AraPitchAnalyzer::quantizeMidiToScale(
            note.detectedMidiPitch, settings.rootPitchClass, settings.scale);
        const float autoDelta = (snappedMidi - note.detectedMidiPitch) * std::clamp(settings.globalPitchSnap, 0.0f, 1.0f);
        const float totalSemis = std::clamp(
            autoDelta + note.pitchOffsetSemitones + note.fineTuneCents * 0.01f, -24.0f, 24.0f);
        const float formantSemis = std::clamp(
            (settings.preserveFormants ? 0.0f : totalSemis) + settings.globalFormantShift + note.formantShiftSemitones,
            -24.0f, 24.0f);

        const int64_t sStart = std::clamp<int64_t>(note.startSample, 0, srcLen - 1);
        const int64_t sEnd = std::clamp<int64_t>(note.endSample, sStart + 1, srcLen);
        const int srcCount = static_cast<int>(sEnd - sStart);

        const int64_t wStart = warpSourceToTarget(sStart, clip->warpMarkers, settings.globalStretchFactor) + note.timeOffsetSamples;
        const int64_t wEnd = warpSourceToTarget(sEnd, clip->warpMarkers, settings.globalStretchFactor) + note.timeOffsetSamples;
        const double noteStretch = std::clamp(static_cast<double>(note.stretchRatio), 0.25, 4.0);
        const int dstCount = std::max(32, static_cast<int>(std::llround(static_cast<double>(std::max<int64_t>(32, wEnd - wStart)) / noteStretch)));

        const bool hasPitchOrTimeEdit = note.muted
            || std::abs(totalSemis) > 0.01f
            || std::abs(formantSemis) > 0.01f
            || std::abs(note.gainDb) > 0.05f
            || std::abs(note.sibilanceGainDb) > 0.05f
            || note.timeOffsetSamples != 0
            || std::abs(noteStretch - 1.0) > 0.01
            || std::abs(settings.globalStretchFactor - 1.0f) > 0.01f;
        if (!hasPitchOrTimeEdit || wStart >= outLen)
            continue;

        // Clear original bed slice smoothly if note was time-shifted/stretched or muted
        const int64_t clearStart = std::max<int64_t>(0, sStart);
        const int64_t clearEnd = std::min<int64_t>(outLen, sEnd);
        for (int64_t k = clearStart; k < clearEnd; ++k) {
            clip->left[static_cast<size_t>(k)] = 0.0f;
            clip->right[static_cast<size_t>(k)] = 0.0f;
        }
        if (note.muted)
            continue;

        // Protect high-sibilance fricatives from metallic pitch-warping artifacts
        const float voicedFraction = 1.0f - std::clamp(note.sibilanceRatio, 0.0f, 0.85f);
        const float effectiveSemis = totalSemis * (note.sibilanceRatio > 0.65f ? 0.15f : (0.5f + 0.5f * voicedFraction));
        const float effectiveFormant = formantSemis * (note.sibilanceRatio > 0.65f ? 0.25f : 1.0f);

        std::vector<float> segL(static_cast<size_t>(dstCount), 0.0f);
        std::vector<float> segR(static_cast<size_t>(dstCount), 0.0f);
        stretch.reset();
        stretch.setTransposeSemitones(effectiveSemis, 0.33f);
        stretch.setFormantSemitones(effectiveFormant, settings.preserveFormants);
        processStretchSegment(stretch,
            source.left.data() + sStart, source.right.data() + sStart, srcCount,
            segL.data(), segR.data(), dstCount);

        const float sibTrim = dsp::dbToGain(std::clamp(note.sibilanceGainDb, -24.0f, 12.0f) * std::clamp(note.sibilanceRatio, 0.0f, 1.0f));
        const float noteGain = dsp::dbToGain(std::clamp(note.gainDb, -48.0f, 12.0f)) * sibTrim;
        const int xf = std::min(fadeLen, dstCount / 4);
        for (int j = 0; j < dstCount; ++j) {
            const int64_t dstIdx = wStart + j;
            if (dstIdx < 0 || dstIdx >= outLen)
                continue;
            float w = 1.0f;
            if (xf > 0 && j < xf)
                w = 0.5f * (1.0f - std::cos(3.14159265f * static_cast<float>(j) / static_cast<float>(xf)));
            else if (xf > 0 && j >= dstCount - xf)
                w = 0.5f * (1.0f - std::cos(3.14159265f * static_cast<float>(dstCount - 1 - j) / static_cast<float>(xf)));

            const float addL = segL[static_cast<size_t>(j)] * noteGain * w;
            const float addR = segR[static_cast<size_t>(j)] * noteGain * w;
            clip->left[static_cast<size_t>(dstIdx)] = dsp::sanitizeAudio(
                clip->left[static_cast<size_t>(dstIdx)] * (1.0f - w) + addL);
            clip->right[static_cast<size_t>(dstIdx)] = dsp::sanitizeAudio(
                clip->right[static_cast<size_t>(dstIdx)] * (1.0f - w) + addR);
        }
    }

    buildWaveformPeaks(clip->left, clip->right, clip->peaksMin, clip->peaksMax);
    return clip;
}

} // namespace plugit::core::ara
