#include "plugit/core/ara/AraTransientDetector.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace plugit::core::ara {

namespace {

std::vector<float> computeOnsetEnvelope(
    std::span<const float> mono,
    double sampleRate,
    int& outHopSamples,
    const std::atomic<bool>* cancelFlag)
{
    outHopSamples = std::max(128, static_cast<int>(std::lround(sampleRate * 0.010))); // ~10ms frames
    const int win = outHopSamples * 2;
    if (static_cast<int>(mono.size()) < win)
        return {};

    const size_t numFrames = (mono.size() - static_cast<size_t>(win)) / static_cast<size_t>(outHopSamples) + 1;
    std::vector<float> novelty(numFrames, 0.0f);
    double prevHfc = 0.0;
    double prevLow = 0.0;

    for (size_t fi = 0; fi < numFrames; ++fi) {
        if (cancelFlag != nullptr && cancelFlag->load(std::memory_order_relaxed))
            break;
        const size_t base = fi * static_cast<size_t>(outHopSamples);
        double lowE = 0.0;
        double hfcE = 0.0;
        float prevS = 0.0f;
        for (int j = 0; j < win; ++j) {
            const float s = mono[base + static_cast<size_t>(j)];
            const float diff = s - prevS;
            prevS = s;
            lowE += static_cast<double>(s) * static_cast<double>(s);
            hfcE += static_cast<double>(diff) * static_cast<double>(diff);
        }
        const double curLow = std::sqrt(lowE / static_cast<double>(win));
        const double curHfc = std::sqrt(hfcE / static_cast<double>(win));
        const double dLow = std::max(0.0, curLow - prevLow);
        const double dHfc = std::max(0.0, curHfc - prevHfc);
        novelty[fi] = static_cast<float>(dLow * 0.45 + dHfc * 0.75);
        prevLow = curLow;
        prevHfc = curHfc;
    }
    return novelty;
}

} // namespace

std::vector<AraWarpMarker> AraTransientDetector::detectTransients(
    std::span<const float> mono,
    double sampleRate,
    float sensitivity,
    const std::atomic<bool>* cancelFlag)
{
    std::vector<AraWarpMarker> markers;
    if (mono.empty() || sampleRate < 8000.0)
        return markers;

    int hop = 480;
    const auto novelty = computeOnsetEnvelope(mono, sampleRate, hop, cancelFlag);
    if (novelty.size() < 5)
        return markers;

    float globalMax = 0.0f;
    for (float v : novelty)
        globalMax = std::max(globalMax, v);
    if (globalMax <= 1.0e-5f)
        return markers;

    const float sensClamped = std::clamp(sensitivity, 0.05f, 0.98f);
    const float mult = 2.6f - sensClamped * 1.75f;
    const int minGapFrames = std::max(3, static_cast<int>(std::lround((sampleRate * 0.075) / static_cast<double>(hop))));

    int lastPicked = -minGapFrames;
    uint64_t nextId = 1;
    std::array<float, 9> localBuf{};

    for (int i = 1; i + 1 < static_cast<int>(novelty.size()); ++i) {
        if (i - lastPicked < minGapFrames)
            continue;
        const float v = novelty[static_cast<size_t>(i)];
        if (v < novelty[static_cast<size_t>(i - 1)] || v < novelty[static_cast<size_t>(i + 1)])
            continue;

        int cnt = 0;
        for (int k = -4; k <= 4; ++k) {
            const int idx = std::clamp(i + k, 0, static_cast<int>(novelty.size()) - 1);
            localBuf[static_cast<size_t>(cnt++)] = novelty[static_cast<size_t>(idx)];
        }
        std::nth_element(localBuf.begin(), localBuf.begin() + 4, localBuf.begin() + cnt);
        const float median = localBuf[4];
        const float floorThresh = globalMax * (0.14f - sensClamped * 0.10f);

        if (v > median * mult + floorThresh) {
            const int64_t samplePos = std::clamp<int64_t>(
                static_cast<int64_t>(i) * static_cast<int64_t>(hop),
                0, static_cast<int64_t>(mono.size()) - 1);
            markers.push_back(AraWarpMarker{nextId++, samplePos, samplePos, 1.0f, false});
            lastPicked = i;
        }
    }
    return markers;
}

double AraTransientDetector::estimateTempoBpm(
    const std::vector<AraWarpMarker>& markers,
    int64_t totalSamples,
    double sampleRate) noexcept
{
    if (markers.size() < 3 || totalSamples <= 0 || sampleRate < 8000.0)
        return 120.0;

    std::array<double, 121> bpmHist{}; // 60..180 BPM buckets
    for (size_t i = 0; i < markers.size(); ++i) {
        for (size_t j = i + 1; j < std::min(markers.size(), i + 6); ++j) {
            const double dtSec = static_cast<double>(markers[j].sourceSample - markers[i].sourceSample) / sampleRate;
            if (dtSec < 0.25 || dtSec > 2.2)
                continue;
            double bpm = 60.0 / dtSec;
            while (bpm < 65.0) bpm *= 2.0;
            while (bpm > 175.0) bpm *= 0.5;
            const int bin = std::clamp(static_cast<int>(std::lround(bpm)) - 60, 0, 120);
            bpmHist[static_cast<size_t>(bin)] += 1.0;
        }
    }

    int bestBin = 60; // 120 BPM fallback
    double bestVotes = 0.0;
    for (int b = 0; b <= 120; ++b) {
        if (bpmHist[static_cast<size_t>(b)] > bestVotes) {
            bestVotes = bpmHist[static_cast<size_t>(b)];
            bestBin = b;
        }
    }
    return bestVotes > 0.0 ? static_cast<double>(60 + bestBin) : 120.0;
}

void AraTransientDetector::quantizeWarpMarkersToGrid(
    std::vector<AraWarpMarker>& markers,
    double sampleRate,
    double tempoBpm,
    int gridDiv,
    float strength) noexcept
{
    if (markers.empty() || sampleRate < 8000.0)
        return;

    const double div = static_cast<double>(std::clamp(gridDiv, 1, 16));
    const double stepSamples = (60.0 / std::clamp(tempoBpm, 40.0, 240.0)) * sampleRate / div;
    const float str = std::clamp(strength, 0.0f, 1.0f);

    for (auto& m : markers) {
        if (m.locked)
            continue;
        const double gridPos = std::round(static_cast<double>(m.sourceSample) / stepSamples) * stepSamples;
        const double blended = static_cast<double>(m.sourceSample) + static_cast<double>(str) * (gridPos - static_cast<double>(m.sourceSample));
        m.targetSample = std::max<int64_t>(0, static_cast<int64_t>(std::llround(blended)));
        m.strength = str;
    }
    // Keep target positions monotonic
    int64_t prevTarget = 0;
    for (auto& m : markers) {
        if (m.targetSample < prevTarget)
            m.targetSample = prevTarget;
        prevTarget = m.targetSample;
    }
}

std::vector<AraWarpMarker> AraTransientDetector::alignDubToGuide(
    std::span<const float> guideMono,
    std::span<const float> dubMono,
    double sampleRate,
    float tightness)
{
    auto guideMarkers = detectTransients(guideMono, sampleRate, 0.55f);
    auto dubMarkers = detectTransients(dubMono, sampleRate, 0.55f);
    if (dubMarkers.empty() || guideMarkers.empty())
        return dubMarkers;

    const int64_t maxMatchDist = static_cast<int64_t>(std::lround(sampleRate * 0.22));
    const float str = std::clamp(tightness, 0.0f, 1.0f);

    for (auto& dm : dubMarkers) {
        int64_t bestGuide = dm.sourceSample;
        int64_t bestDist = maxMatchDist + 1;
        for (const auto& gm : guideMarkers) {
            const int64_t d = std::abs(gm.sourceSample - dm.sourceSample);
            if (d < bestDist) {
                bestDist = d;
                bestGuide = gm.sourceSample;
            }
        }
        if (bestDist <= maxMatchDist) {
            dm.targetSample = static_cast<int64_t>(std::llround(
                static_cast<double>(dm.sourceSample) * (1.0 - str) + static_cast<double>(bestGuide) * str));
            dm.strength = str;
        }
    }
    return dubMarkers;
}

} // namespace plugit::core::ara
