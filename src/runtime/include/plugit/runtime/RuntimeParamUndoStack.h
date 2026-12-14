#pragma once
#include <algorithm>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace plugit::runtime {

struct RuntimeControlSnapshot {
    bool valid = false;
    std::vector<float> slotNorms;
    struct NodeParamState {
        uint64_t nodeId = 0;
        std::string paramName;
        float plainValue = 0.0f;
    };
    std::vector<NodeParamState> nodeParams;
    struct WidgetTextState {
        uint64_t widgetId = 0;
        std::string label;
    };
    std::vector<WidgetTextState> widgetTexts;

    [[nodiscard]] bool equals(const RuntimeControlSnapshot& o) const noexcept
    {
        if (valid != o.valid || slotNorms.size() != o.slotNorms.size()
            || nodeParams.size() != o.nodeParams.size()
            || widgetTexts.size() != o.widgetTexts.size())
            return false;
        for (size_t i = 0; i < slotNorms.size(); ++i) {
            if (std::abs(slotNorms[i] - o.slotNorms[i]) > 1.0e-5f)
                return false;
        }
        for (size_t i = 0; i < nodeParams.size(); ++i) {
            if (nodeParams[i].nodeId != o.nodeParams[i].nodeId
                || nodeParams[i].paramName != o.nodeParams[i].paramName
                || std::abs(nodeParams[i].plainValue - o.nodeParams[i].plainValue) > 1.0e-5f)
                return false;
        }
        for (size_t i = 0; i < widgetTexts.size(); ++i) {
            if (widgetTexts[i].widgetId != o.widgetTexts[i].widgetId
                || widgetTexts[i].label != o.widgetTexts[i].label)
                return false;
        }
        return true;
    }
};

/**
 * @brief Coalesced message-thread Undo/Redo stack for Perform mode and exported plugins (7.149).
 */
class RuntimeParamUndoStack final {
public:
    static constexpr size_t kMaxEntries = 64;

    struct Entry {
        std::string label;
        RuntimeControlSnapshot before;
        RuntimeControlSnapshot after;
    };

    void clear()
    {
        history_.clear();
        cursor_ = 0;
        gestureActive_ = false;
        pendingLabel_.clear();
        pendingBefore_ = {};
    }

    void beginGesture(std::string label, RuntimeControlSnapshot before)
    {
        gestureActive_ = true;
        pendingLabel_ = std::move(label);
        pendingBefore_ = std::move(before);
    }

    void commitGesture(const RuntimeControlSnapshot& after)
    {
        if (!gestureActive_)
            return;
        gestureActive_ = false;
        if (!pendingBefore_.valid || !after.valid || pendingBefore_.equals(after))
            return;
        recordEntry(std::move(pendingLabel_), std::move(pendingBefore_), after);
    }

    void cancelGesture() noexcept { gestureActive_ = false; }

    void pushEdit(std::string label, RuntimeControlSnapshot before, RuntimeControlSnapshot after)
    {
        gestureActive_ = false;
        if (!before.valid || !after.valid || before.equals(after))
            return;
        recordEntry(std::move(label), std::move(before), std::move(after));
    }

    [[nodiscard]] bool canUndo() const noexcept { return cursor_ > 0; }
    [[nodiscard]] bool canRedo() const noexcept { return cursor_ < history_.size(); }
    [[nodiscard]] size_t size() const noexcept { return history_.size(); }
    [[nodiscard]] size_t cursor() const noexcept { return cursor_; }

    [[nodiscard]] const RuntimeControlSnapshot* stepUndo() noexcept
    {
        if (!canUndo())
            return nullptr;
        --cursor_;
        return &history_[cursor_].before;
    }

    [[nodiscard]] const RuntimeControlSnapshot* stepRedo() noexcept
    {
        if (!canRedo())
            return nullptr;
        const auto* snap = &history_[cursor_].after;
        ++cursor_;
        return snap;
    }

private:
    void recordEntry(std::string label, RuntimeControlSnapshot before, RuntimeControlSnapshot after)
    {
        if (cursor_ < history_.size())
            history_.erase(history_.begin() + static_cast<std::ptrdiff_t>(cursor_), history_.end());
        history_.push_back(Entry{std::move(label), std::move(before), std::move(after)});
        if (history_.size() > kMaxEntries)
            history_.erase(history_.begin());
        cursor_ = history_.size();
    }

    std::vector<Entry> history_;
    size_t cursor_ = 0;
    bool gestureActive_ = false;
    std::string pendingLabel_;
    RuntimeControlSnapshot pendingBefore_;
};

} // namespace plugit::runtime
