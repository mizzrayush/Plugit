#pragma once
#include "plugit/core/ara/AraTypes.h"
#include <atomic>
#include <span>

namespace plugit::core::ara {

class AraTransientDetector {
public:
    static std::vector<AraWarpMarker> detectTransients(
        std::span<const float> mono,
        double sampleRate,
        float sensitivity = 0.5f,
        const std::atomic<bool>* cancelFlag = nullptr);

    [[nodiscard]] static double estimateTempoBpm(
        const std::vector<AraWarpMarker>& markers,
        int64_t totalSamples,
        double sampleRate) noexcept;

    static void quantizeWarpMarkersToGrid(
        std::vector<AraWarpMarker>& markers,
        double sampleRate,
        double tempoBpm,
        int gridDiv = 4, // 1=beat, 2=8th, 4=16th
        float strength = 1.0f) noexcept;

    static std::vector<AraWarpMarker> alignDubToGuide(
        std::span<const float> guideMono,
        std::span<const float> dubMono,
        double sampleRate,
        float tightness = 0.85f);
};

} // namespace plugit::core::ara
