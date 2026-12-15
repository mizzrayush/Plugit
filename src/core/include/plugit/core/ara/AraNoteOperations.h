#pragma once
#include "plugit/core/ara/AraTypes.h"
#include <span>
#include <vector>

namespace plugit::core::ara {

class AraNoteOperations {
public:
    [[nodiscard]] static float computeSibilanceRatio(
        std::span<const float> mono,
        int64_t startSample,
        int64_t endSample,
        double sampleRate) noexcept;

    static void classifyClipSibilance(
        std::span<const float> mono,
        std::vector<AraNoteSegment>& notes,
        double sampleRate);

    [[nodiscard]] static uint64_t allocateNextNoteId(const std::vector<AraNoteSegment>& notes) noexcept;
    [[nodiscard]] static uint64_t allocateNextWarpId(const std::vector<AraWarpMarker>& markers) noexcept;

    [[nodiscard]] static uint64_t splitNoteAtSample(
        std::vector<AraNoteSegment>& notes,
        uint64_t noteId,
        int64_t splitSample,
        std::span<const float> mono = {},
        double sampleRate = 48000.0);

    [[nodiscard]] static bool joinAdjacentNotes(
        std::vector<AraNoteSegment>& notes,
        uint64_t firstNoteId,
        uint64_t secondNoteId,
        std::span<const float> mono = {},
        double sampleRate = 48000.0);

    [[nodiscard]] static uint64_t findAdjacentRightNoteId(
        const std::vector<AraNoteSegment>& notes,
        uint64_t noteId) noexcept;

    static void normalizeNoteGainToTargetRms(
        std::span<const float> mono,
        std::vector<AraNoteSegment>& notes,
        float targetRmsDb = -16.0f);
};

} // namespace plugit::core::ara
