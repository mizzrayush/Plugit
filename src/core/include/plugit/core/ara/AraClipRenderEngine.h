#pragma once
#include "plugit/core/ara/AraTypes.h"
#include <atomic>
#include <memory>
#include <span>

namespace plugit::core::ara {

class AraClipRenderEngine {
public:
    static std::unique_ptr<AraRenderedClip> renderClip(
        const AraSourceAudio& source,
        const AraAnalysisResult& analysis,
        const AraMusicalContext& musicalCtx,
        const AraRenderSettings& settings,
        uint64_t newVersion,
        const std::atomic<bool>* cancelFlag = nullptr);

    static void buildWaveformPeaks(
        std::span<const float> left,
        std::span<const float> right,
        std::array<float, 512>& outMin,
        std::array<float, 512>& outMax) noexcept;
};

} // namespace plugit::core::ara
