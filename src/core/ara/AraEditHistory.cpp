#include "plugit/core/ara/AraEditHistory.h"

namespace plugit::core::ara {

void AraEditHistory::clear()
{
    std::lock_guard<std::mutex> lock(mutex_);
    hasCurrent_ = false;
    undoStack_.clear();
    redoStack_.clear();
    activeCoalesceLabel_.clear();
}

void AraEditHistory::resetBaseline(
    const AraAnalysisResult& analysis,
    const AraRenderSettings& settings,
    const AraHarmonyConfig& harmony)
{
    std::lock_guard<std::mutex> lock(mutex_);
    undoStack_.clear();
    redoStack_.clear();
    activeCoalesceLabel_.clear();
    current_.label = "Baseline";
    current_.analysis = analysis;
    current_.settings = settings;
    current_.harmony = harmony;
    hasCurrent_ = true;
}

void AraEditHistory::recordMutation(
    std::string label,
    const AraAnalysisResult& beforeAnalysis,
    const AraRenderSettings& beforeSettings,
    const AraHarmonyConfig& beforeHarmony,
    const AraAnalysisResult& afterAnalysis,
    const AraRenderSettings& afterSettings,
    const AraHarmonyConfig& afterHarmony,
    bool coalesceSameLabel)
{
    std::lock_guard<std::mutex> lock(mutex_);
    const bool coalesce = coalesceSameLabel
        && !undoStack_.empty()
        && !activeCoalesceLabel_.empty()
        && activeCoalesceLabel_ == label;

    if (!coalesce) {
        AraEditSnapshot beforeSnap;
        beforeSnap.label = label.empty() ? "Edit ARA2" : label;
        beforeSnap.analysis = hasCurrent_ ? current_.analysis : beforeAnalysis;
        beforeSnap.settings = hasCurrent_ ? current_.settings : beforeSettings;
        beforeSnap.harmony = hasCurrent_ ? current_.harmony : beforeHarmony;
        undoStack_.push_back(std::move(beforeSnap));
        while (undoStack_.size() > kMaxHistoryEntries)
            undoStack_.pop_front();
        redoStack_.clear();
        activeCoalesceLabel_ = coalesceSameLabel ? label : std::string{};
    }

    current_.label = std::move(label);
    current_.analysis = afterAnalysis;
    current_.settings = afterSettings;
    current_.harmony = afterHarmony;
    hasCurrent_ = true;
}

bool AraEditHistory::canUndo() const noexcept
{
    std::lock_guard<std::mutex> lock(mutex_);
    return !undoStack_.empty();
}

bool AraEditHistory::canRedo() const noexcept
{
    std::lock_guard<std::mutex> lock(mutex_);
    return !redoStack_.empty();
}

std::string AraEditHistory::undoLabel() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return undoStack_.empty() ? std::string{} : undoStack_.back().label;
}

std::string AraEditHistory::redoLabel() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return redoStack_.empty() ? std::string{} : redoStack_.back().label;
}

size_t AraEditHistory::undoDepth() const noexcept
{
    std::lock_guard<std::mutex> lock(mutex_);
    return undoStack_.size();
}

size_t AraEditHistory::redoDepth() const noexcept
{
    std::lock_guard<std::mutex> lock(mutex_);
    return redoStack_.size();
}

bool AraEditHistory::undo(AraEditSnapshot& outRestoredState)
{
    std::lock_guard<std::mutex> lock(mutex_);
    if (undoStack_.empty())
        return false;

    AraEditSnapshot prev = std::move(undoStack_.back());
    undoStack_.pop_back();

    if (hasCurrent_) {
        AraEditSnapshot redoSnap = current_;
        redoSnap.label = prev.label;
        redoStack_.push_back(std::move(redoSnap));
        while (redoStack_.size() > kMaxHistoryEntries)
            redoStack_.pop_front();
    }

    current_ = prev;
    hasCurrent_ = true;
    activeCoalesceLabel_.clear();
    outRestoredState = std::move(prev);
    return true;
}

bool AraEditHistory::redo(AraEditSnapshot& outRestoredState)
{
    std::lock_guard<std::mutex> lock(mutex_);
    if (redoStack_.empty())
        return false;

    AraEditSnapshot next = std::move(redoStack_.back());
    redoStack_.pop_back();

    if (hasCurrent_) {
        AraEditSnapshot undoSnap = current_;
        undoSnap.label = next.label;
        undoStack_.push_back(std::move(undoSnap));
        while (undoStack_.size() > kMaxHistoryEntries)
            undoStack_.pop_front();
    }

    current_ = next;
    hasCurrent_ = true;
    activeCoalesceLabel_.clear();
    outRestoredState = std::move(next);
    return true;
}

} // namespace plugit::core::ara
