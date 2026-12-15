#pragma once
#include "plugit/core/ara/AraTypes.h"
#include <atomic>
#include <functional>
#include <span>

namespace plugit::core::ara {

struct PitchFrame {
    int64_t centerSample = 0;
    float freqHz = 0.0f;
    float midiPitch = 0.0f;
    float confidence = 0.0f;
    float rmsEnergy = 0.0f;
};

class AraPitchAnalyzer {
public:
    static std::vector<PitchFrame> extractPitchTrack(
        std::span<const float> mono,
        double sampleRate,
        const std::atomic<bool>* cancelFlag = nullptr,
        const std::function<void(float)>& onProgress = {});

    static std::vector<AraNoteSegment> segmentNotes(
        std::span<const float> mono,
        const std::vector<PitchFrame>& frames,
        double sampleRate);

    static void estimateKeyAndScale(
        const std::vector<AraNoteSegment>& notes,
        int& outRootPitchClass,
        AraScaleType& outScale);

    static std::vector<AraChordEvent> detectChords(
        const std::vector<AraNoteSegment>& notes,
        int64_t totalSamples,
        double sampleRate,
        double tempoBpm);

    [[nodiscard]] static float quantizeMidiToScale(
        float midiNote,
        int rootPitchClass,
        AraScaleType scale) noexcept;

    [[nodiscard]] static AraSourceAudio generateSyntheticVocalClip(
        double sampleRate = 48000.0,
        double durationSec = 4.0);
};

} // namespace plugit::core::ara
