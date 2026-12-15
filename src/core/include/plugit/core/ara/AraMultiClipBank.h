#pragma once
#include "plugit/core/ara/AraTypes.h"
#include <mutex>
#include <string>
#include <vector>

namespace plugit::core::ara {

struct AraClipSlot {
    std::string clipId;
    std::string clipName;
    std::string sourcePath;
    AraSourceAudio source;
    AraAnalysisResult analysis;
    AraRenderSettings settings;
    AraHarmonyConfig harmony;
    bool isGuideClip = false;
};

struct AraRegionSummaryEntry {
    std::string clipId;
    std::string clipName;
    double durationSec = 0.0;
    size_t noteCount = 0;
    size_t warpCount = 0;
    bool isGuide = false;
    bool isActive = false;
};

class AraMultiClipBank {
public:
    void clear();
    void upsertClip(AraClipSlot slot);
    bool removeClip(const std::string& clipId);

    [[nodiscard]] bool copyClipSlot(const std::string& clipId, AraClipSlot& outSlot) const;
    [[nodiscard]] bool containsClip(const std::string& clipId) const noexcept;
    [[nodiscard]] size_t clipCount() const noexcept;
    [[nodiscard]] std::vector<std::string> listClipIds() const;

    void setActiveClipId(std::string clipId);
    [[nodiscard]] std::string activeClipId() const;

    bool setGuideClipId(const std::string& clipId);
    [[nodiscard]] std::string guideClipId() const;

    bool alignClipToGuide(
        const std::string& dubClipId,
        const std::string& guideClipId,
        float tightness,
        std::vector<AraWarpMarker>& outAlignedMarkers);

    [[nodiscard]] std::vector<AraRegionSummaryEntry> buildRegionSummary() const;

private:
    mutable std::mutex mutex_;
    std::vector<AraClipSlot> clips_;
    std::string activeClipId_;
    std::string guideClipId_;
};

} // namespace plugit::core::ara
