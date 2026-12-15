#pragma once
#include "plugit/core/ara/AraTypes.h"
#include <nlohmann/json.hpp>
#include <string>
#include <vector>

namespace plugit::model {

struct AraClipEditRecord {
    std::string clipId{"default"};
    std::string clipName{"Vocal Clip"};
    std::string sourcePath;
    core::ara::AraRenderSettings renderSettings{};
    std::vector<core::ara::AraNoteSegment> editedNotes;
    std::vector<core::ara::AraWarpMarker> editedWarpMarkers;

    [[nodiscard]] bool isDefault() const noexcept;
};

struct AraDocumentState {
    std::string archiveId;
    bool pitchViewMode = true;
    int timelineViewMode = 0; // 0=Pitch, 1=Warp, 2=Split
    std::vector<AraClipEditRecord> clips;

    void clear() noexcept;
    [[nodiscard]] bool isEmpty() const noexcept;
    [[nodiscard]] AraClipEditRecord* findClip(const std::string& clipId) noexcept;
    [[nodiscard]] const AraClipEditRecord* findClip(const std::string& clipId) const noexcept;
    AraClipEditRecord& findOrCreateClip(const std::string& clipId);

    [[nodiscard]] nlohmann::json toJson() const;
    void fromJson(const nlohmann::json& j);
};

} // namespace plugit::model
