#include "plugit/model/AraDocumentState.h"
#include <algorithm>

namespace plugit::model {

bool AraClipEditRecord::isDefault() const noexcept
{
    return sourcePath.empty()
        && editedNotes.empty()
        && editedWarpMarkers.empty()
        && renderSettings.globalPitchSnap == 0.0f
        && renderSettings.globalDriftFlatten == 0.0f
        && renderSettings.globalFormantShift == 0.0f
        && renderSettings.globalStretchFactor == 1.0f
        && renderSettings.globalWarpQuantize == 0.0f;
}

void AraDocumentState::clear() noexcept
{
    archiveId.clear();
    pitchViewMode = true;
    timelineViewMode = 0;
    clips.clear();
}

bool AraDocumentState::isEmpty() const noexcept
{
    if (!archiveId.empty() || !pitchViewMode || timelineViewMode != 0)
        return false;
    for (const auto& c : clips) {
        if (!c.isDefault())
            return false;
    }
    return clips.empty();
}

AraClipEditRecord* AraDocumentState::findClip(const std::string& clipId) noexcept
{
    for (auto& c : clips) {
        if (c.clipId == clipId)
            return &c;
    }
    return nullptr;
}

const AraClipEditRecord* AraDocumentState::findClip(const std::string& clipId) const noexcept
{
    for (const auto& c : clips) {
        if (c.clipId == clipId)
            return &c;
    }
    return nullptr;
}

AraClipEditRecord& AraDocumentState::findOrCreateClip(const std::string& clipId)
{
    if (auto* existing = findClip(clipId))
        return *existing;
    AraClipEditRecord rec;
    rec.clipId = clipId.empty() ? "default" : clipId;
    clips.push_back(std::move(rec));
    return clips.back();
}

nlohmann::json AraDocumentState::toJson() const
{
    nlohmann::json jClips = nlohmann::json::array();
    for (const auto& c : clips) {
        nlohmann::json jNotes = nlohmann::json::array();
        for (const auto& n : c.editedNotes) {
            jNotes.push_back({
                {"id", n.id},
                {"startSample", n.startSample},
                {"endSample", n.endSample},
                {"detectedMidiPitch", n.detectedMidiPitch},
                {"detectedFreqHz", n.detectedFreqHz},
                {"pitchOffsetSemitones", n.pitchOffsetSemitones},
                {"fineTuneCents", n.fineTuneCents},
                {"pitchDriftScale", n.pitchDriftScale},
                {"vibratoScale", n.vibratoScale},
                {"formantShiftSemitones", n.formantShiftSemitones},
                {"gainDb", n.gainDb},
                {"sibilanceRatio", n.sibilanceRatio},
                {"sibilanceGainDb", n.sibilanceGainDb},
                {"timeOffsetSamples", n.timeOffsetSamples},
                {"stretchRatio", n.stretchRatio},
                {"muted", n.muted},
                {"confidence", n.confidence},
            });
        }
        nlohmann::json jWarps = nlohmann::json::array();
        for (const auto& w : c.editedWarpMarkers) {
            jWarps.push_back({
                {"id", w.id},
                {"sourceSample", w.sourceSample},
                {"targetSample", w.targetSample},
                {"strength", w.strength},
                {"locked", w.locked},
            });
        }
        jClips.push_back({
            {"clipId", c.clipId},
            {"clipName", c.clipName},
            {"sourcePath", c.sourcePath},
            {"settings", {
                {"rootPitchClass", c.renderSettings.rootPitchClass},
                {"scale", static_cast<int>(c.renderSettings.scale)},
                {"globalPitchSnap", c.renderSettings.globalPitchSnap},
                {"globalDriftFlatten", c.renderSettings.globalDriftFlatten},
                {"globalFormantShift", c.renderSettings.globalFormantShift},
                {"globalStretchFactor", c.renderSettings.globalStretchFactor},
                {"globalWarpQuantize", c.renderSettings.globalWarpQuantize},
                {"preserveFormants", c.renderSettings.preserveFormants},
                {"loopStartSample", c.renderSettings.loopStartSample},
                {"loopEndSample", c.renderSettings.loopEndSample},
                {"loopEnabled", c.renderSettings.loopEnabled},
            }},
            {"notes", std::move(jNotes)},
            {"warpMarkers", std::move(jWarps)},
        });
    }
    return {
        {"archiveId", archiveId},
        {"pitchViewMode", pitchViewMode},
        {"timelineViewMode", timelineViewMode},
        {"clips", std::move(jClips)},
    };
}

void AraDocumentState::fromJson(const nlohmann::json& j)
{
    clear();
    if (!j.is_object())
        return;
    archiveId = j.value("archiveId", std::string{});
    pitchViewMode = j.value("pitchViewMode", true);
    timelineViewMode = j.value("timelineViewMode", 0);

    if (!j.contains("clips") || !j["clips"].is_array())
        return;
    for (const auto& jc : j["clips"]) {
        if (!jc.is_object())
            continue;
        AraClipEditRecord rec;
        rec.clipId = jc.value("clipId", std::string("default"));
        rec.clipName = jc.value("clipName", std::string("Vocal Clip"));
        rec.sourcePath = jc.value("sourcePath", std::string{});
        if (jc.contains("settings") && jc["settings"].is_object()) {
            const auto& js = jc["settings"];
            rec.renderSettings.rootPitchClass = std::clamp(js.value("rootPitchClass", 0), 0, 11);
            rec.renderSettings.scale = static_cast<core::ara::AraScaleType>(std::clamp(js.value("scale", 1), 0, 6));
            rec.renderSettings.globalPitchSnap = js.value("globalPitchSnap", 0.0f);
            rec.renderSettings.globalDriftFlatten = js.value("globalDriftFlatten", 0.0f);
            rec.renderSettings.globalFormantShift = js.value("globalFormantShift", 0.0f);
            rec.renderSettings.globalStretchFactor = js.value("globalStretchFactor", 1.0f);
            rec.renderSettings.globalWarpQuantize = js.value("globalWarpQuantize", 0.0f);
            rec.renderSettings.preserveFormants = js.value("preserveFormants", true);
            rec.renderSettings.loopStartSample = js.value("loopStartSample", int64_t{0});
            rec.renderSettings.loopEndSample = js.value("loopEndSample", int64_t{0});
            rec.renderSettings.loopEnabled = js.value("loopEnabled", true);
        }
        if (jc.contains("notes") && jc["notes"].is_array()) {
            for (const auto& jn : jc["notes"]) {
                if (!jn.is_object()) continue;
                core::ara::AraNoteSegment n;
                n.id = jn.value("id", uint64_t{0});
                n.startSample = jn.value("startSample", int64_t{0});
                n.endSample = jn.value("endSample", int64_t{0});
                n.detectedMidiPitch = jn.value("detectedMidiPitch", 60.0f);
                n.detectedFreqHz = jn.value("detectedFreqHz", 261.6256f);
                n.pitchOffsetSemitones = jn.value("pitchOffsetSemitones", 0.0f);
                n.fineTuneCents = jn.value("fineTuneCents", 0.0f);
                n.pitchDriftScale = jn.value("pitchDriftScale", 1.0f);
                n.vibratoScale = jn.value("vibratoScale", 1.0f);
                n.formantShiftSemitones = jn.value("formantShiftSemitones", 0.0f);
                n.gainDb = jn.value("gainDb", 0.0f);
                n.sibilanceRatio = jn.value("sibilanceRatio", 0.0f);
                n.sibilanceGainDb = jn.value("sibilanceGainDb", 0.0f);
                n.timeOffsetSamples = jn.value("timeOffsetSamples", int64_t{0});
                n.stretchRatio = jn.value("stretchRatio", 1.0f);
                n.muted = jn.value("muted", false);
                n.confidence = jn.value("confidence", 0.0f);
                rec.editedNotes.push_back(std::move(n));
            }
        }
        if (jc.contains("warpMarkers") && jc["warpMarkers"].is_array()) {
            for (const auto& jw : jc["warpMarkers"]) {
                if (!jw.is_object()) continue;
                core::ara::AraWarpMarker w;
                w.id = jw.value("id", uint64_t{0});
                w.sourceSample = jw.value("sourceSample", int64_t{0});
                w.targetSample = jw.value("targetSample", int64_t{0});
                w.strength = jw.value("strength", 1.0f);
                w.locked = jw.value("locked", false);
                rec.editedWarpMarkers.push_back(std::move(w));
            }
        }
        clips.push_back(std::move(rec));
    }
}

} // namespace plugit::model
