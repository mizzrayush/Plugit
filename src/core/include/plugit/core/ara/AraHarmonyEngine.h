#pragma once
#include "plugit/core/ara/AraTypes.h"
#include <array>
#include <atomic>
#include <vector>

namespace plugit::core::ara {

class AraHarmonyEngine {
public:
    [[nodiscard]] static AraHarmonyConfig makePresetConfig(
        AraHarmonyVoicingMode mode,
        float wetMix = 0.38f,
        float stereoWidth = 0.78f) noexcept;

    [[nodiscard]] static float computeDiatonicIntervalSemis(
        float baseMidi,
        int rootPitchClass,
        AraScaleType scale,
        int diatonicSteps,
        int octaveOffset) noexcept;

    [[nodiscard]] static float resolveVoiceIntervalSemitones(
        const AraNoteSegment& note,
        const std::vector<AraChordEvent>& chords,
        const AraMusicalContext& ctx,
        const AraHarmonyConfig& config,
        const AraHarmonyVoice& voice) noexcept;

    static void renderHarmonyOverlay(
        const AraSourceAudio& source,
        const AraAnalysisResult& analysis,
        const AraMusicalContext& ctx,
        const AraHarmonyConfig& config,
        std::vector<float>& outLeft,
        std::vector<float>& outRight,
        const std::atomic<bool>* cancelFlag = nullptr);
};

} // namespace plugit::core::ara
