#pragma once
#include "plugit/core/ara/AraTypes.h"
#include <deque>
#include <mutex>
#include <string>

namespace plugit::core::ara {

struct AraEditSnapshot {
    std::string label;
    AraAnalysisResult analysis;
    AraRenderSettings settings;
    AraHarmonyConfig harmony;
};

class AraEditHistory {
public:
    static constexpr size_t kMaxHistoryEntries = 128;

    void clear();
    void resetBaseline(
        const AraAnalysisResult& analysis,
        const AraRenderSettings& settings,
        const AraHarmonyConfig& harmony);

    void recordMutation(
        std::string label,
        const AraAnalysisResult& beforeAnalysis,
        const AraRenderSettings& beforeSettings,
        const AraHarmonyConfig& beforeHarmony,
        const AraAnalysisResult& afterAnalysis,
        const AraRenderSettings& afterSettings,
        const AraHarmonyConfig& afterHarmony,
        bool coalesceSameLabel = false);

    [[nodiscard]] bool canUndo() const noexcept;
    [[nodiscard]] bool canRedo() const noexcept;
    [[nodiscard]] std::string undoLabel() const;
    [[nodiscard]] std::string redoLabel() const;
    [[nodiscard]] size_t undoDepth() const noexcept;
    [[nodiscard]] size_t redoDepth() const noexcept;

    [[nodiscard]] bool undo(AraEditSnapshot& outRestoredState);
    [[nodiscard]] bool redo(AraEditSnapshot& outRestoredState);

private:
    mutable std::mutex mutex_;
    AraEditSnapshot current_;
    bool hasCurrent_ = false;
    std::deque<AraEditSnapshot> undoStack_;
    std::deque<AraEditSnapshot> redoStack_;
    std::string activeCoalesceLabel_;
};

} // namespace plugit::core::ara
