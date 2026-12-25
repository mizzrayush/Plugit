#include "plugit/core/ara/AraMultiClipBank.h"
#include "plugit/core/ara/AraTransientDetector.h"
#include <algorithm>

namespace plugit::core::ara {

void AraMultiClipBank::clear()
{
    std::lock_guard<std::mutex> lock(mutex_);
    clips_.clear();
    activeClipId_.clear();
    guideClipId_.clear();
}

void AraMultiClipBank::upsertClip(AraClipSlot slot)
{
    if (slot.clipId.empty())
        slot.clipId = "default";

    std::lock_guard<std::mutex> lock(mutex_);
    for (auto& existing : clips_) {
        if (existing.clipId == slot.clipId) {
            existing = std::move(slot);
            if (activeClipId_.empty())
                activeClipId_ = existing.clipId;
            return;
        }
    }
    const std::string addedId = slot.clipId;
    const bool isGuide = slot.isGuideClip;
    clips_.push_back(std::move(slot));
    if (activeClipId_.empty())
        activeClipId_ = addedId;
    if (isGuide && guideClipId_.empty())
        guideClipId_ = addedId;
}

bool AraMultiClipBank::removeClip(const std::string& clipId)
{
    std::lock_guard<std::mutex> lock(mutex_);
    for (auto it = clips_.begin(); it != clips_.end(); ++it) {
        if (it->clipId == clipId) {
            clips_.erase(it);
            if (activeClipId_ == clipId)
                activeClipId_ = clips_.empty() ? std::string{} : clips_.front().clipId;
            if (guideClipId_ == clipId)
                guideClipId_.clear();
            return true;
        }
    }
    return false;
}

bool AraMultiClipBank::copyClipSlot(const std::string& clipId, AraClipSlot& outSlot) const
{
    std::lock_guard<std::mutex> lock(mutex_);
    for (const auto& c : clips_) {
        if (c.clipId == clipId) {
            outSlot = c;
            return true;
        }
    }
    return false;
}

bool AraMultiClipBank::containsClip(const std::string& clipId) const noexcept
{
    std::lock_guard<std::mutex> lock(mutex_);
    for (const auto& c : clips_) {
        if (c.clipId == clipId)
            return true;
    }
    return false;
}

size_t AraMultiClipBank::clipCount() const noexcept
{
    std::lock_guard<std::mutex> lock(mutex_);
    return clips_.size();
}

std::vector<std::string> AraMultiClipBank::listClipIds() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<std::string> ids;
    ids.reserve(clips_.size());
    for (const auto& c : clips_)
        ids.push_back(c.clipId);
    return ids;
}

void AraMultiClipBank::setActiveClipId(std::string clipId)
{
    std::lock_guard<std::mutex> lock(mutex_);
    activeClipId_ = std::move(clipId);
}

std::string AraMultiClipBank::activeClipId() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return activeClipId_;
}

bool AraMultiClipBank::setGuideClipId(const std::string& clipId)
{
    std::lock_guard<std::mutex> lock(mutex_);
    bool found = false;
    for (auto& c : clips_) {
        c.isGuideClip = (c.clipId == clipId);
        if (c.isGuideClip)
            found = true;
    }
    if (found)
        guideClipId_ = clipId;
    return found;
}

std::string AraMultiClipBank::guideClipId() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return guideClipId_;
}

bool AraMultiClipBank::alignClipToGuide(
    const std::string& dubClipId,
    const std::string& guideClipId,
    float tightness,
    std::vector<AraWarpMarker>& outAlignedMarkers)
{
    AraSourceAudio dubSrc;
    AraSourceAudio guideSrc;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        bool hasDub = false;
        bool hasGuide = false;
        for (const auto& c : clips_) {
            if (c.clipId == dubClipId) {
                dubSrc = c.source;
                hasDub = !dubSrc.empty();
            }
            if (c.clipId == guideClipId) {
                guideSrc = c.source;
                hasGuide = !guideSrc.empty();
            }
        }
        if (!hasDub || !hasGuide)
            return false;
    }

    const size_t guideLen = std::min(guideSrc.left.size(), guideSrc.right.size());
    std::vector<float> guideMono(guideLen, 0.0f);
    for (size_t i = 0; i < guideLen; ++i)
        guideMono[i] = 0.5f * (guideSrc.left[i] + guideSrc.right[i]);

    const size_t dubLen = std::min(dubSrc.left.size(), dubSrc.right.size());
    std::vector<float> dubMono(dubLen, 0.0f);
    for (size_t i = 0; i < dubLen; ++i)
        dubMono[i] = 0.5f * (dubSrc.left[i] + dubSrc.right[i]);

    auto aligned = AraTransientDetector::alignDubToGuide(
        guideMono, dubMono, dubSrc.sampleRate, std::clamp(tightness, 0.0f, 1.0f));
    if (aligned.empty())
        return false;

    outAlignedMarkers = aligned;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        for (auto& c : clips_) {
            if (c.clipId == dubClipId) {
                c.analysis.warpMarkers = std::move(aligned);
                break;
            }
        }
    }
    return true;
}

std::vector<AraRegionSummaryEntry> AraMultiClipBank::buildRegionSummary() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<AraRegionSummaryEntry> out;
    out.reserve(clips_.size());
    for (const auto& c : clips_) {
        AraRegionSummaryEntry entry;
        entry.clipId = c.clipId;
        entry.clipName = c.clipName;
        const double sr = std::max(8000.0, c.source.sampleRate);
        entry.durationSec = static_cast<double>(c.source.numSamples()) / sr;
        entry.noteCount = c.analysis.notes.size();
        entry.warpCount = c.analysis.warpMarkers.size();
        entry.isGuide = (c.clipId == guideClipId_) || c.isGuideClip;
        entry.isActive = (c.clipId == activeClipId_);
        out.push_back(std::move(entry));
    }
    return out;
}

} // namespace plugit::core::ara
