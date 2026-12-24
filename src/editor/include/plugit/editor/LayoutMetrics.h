#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include <algorithm>
#include <vector>

namespace plugit::editor {

/**
 * @brief Calculated, zero-overlap responsive layout solver (ADR-005).
 * Ensures split panes, card grids, floating toolbars, and node header badges
 * never starve, squeeze, clip illegibly, or intersect at any window size (1024x640..4K).
 */
struct StudioLayoutBudget {
    static constexpr int kWindowMinW     = 1024;
    static constexpr int kWindowMinH     = 640;
    static constexpr int kHeaderBarH     = 42;
    static constexpr int kLeftRailW      = 54;
    static constexpr int kExplorerMinW   = 264;
    static constexpr int kExplorerMaxW   = 420;
    static constexpr int kInspectorMinW  = 288;
    static constexpr int kInspectorMaxW  = 440;
    static constexpr int kCanvasMinW     = 420; // Canvas never starved below 420px!
    static constexpr int kCanvasMinH     = 220;
    static constexpr int kSplitDividerH  = 6;
    static constexpr int kDockedBarH     = 32;
    static constexpr int kFrontPanelMinH = 164;
    static constexpr int kCardMinW       = 180;
    static constexpr int kCardGapPx      = 12;
    static constexpr int kBadgeGapPx     = 4;
};

struct SolvedWorkspaceRects {
    juce::Rectangle<int> headerBar;
    juce::Rectangle<int> leftRail;
    juce::Rectangle<int> explorerDrawer;
    juce::Rectangle<int> inspectorDrawer;
    juce::Rectangle<int> centerColumn;
    juce::Rectangle<int> canvasArea;
    juce::Rectangle<int> splitDivider;
    juce::Rectangle<int> dockedBar;
    juce::Rectangle<int> splitFrontPanel;
    bool explorerShown = false;
    bool inspectorShown = false;
    bool splitPanelShown = false;
};

class LayoutMetrics {
public:
    [[nodiscard]] static SolvedWorkspaceRects solveMainWorkspace(
        juce::Rectangle<int> totalBounds,
        bool wantExplorer,
        bool wantInspector,
        bool wantSplitFrontPanel,
        int desiredExplorerW = 280,
        int desiredInspectorW = 308,
        int desiredSplitH = 232) noexcept
    {
        SolvedWorkspaceRects out;
        auto area = totalBounds;

        out.headerBar = area.removeFromTop(StudioLayoutBudget::kHeaderBarH);
        out.leftRail = area.removeFromLeft(StudioLayoutBudget::kLeftRailW);

        int availW = area.getWidth();
        int expW = wantExplorer ? std::clamp(desiredExplorerW, StudioLayoutBudget::kExplorerMinW, StudioLayoutBudget::kExplorerMaxW) : 0;
        int inspW = wantInspector ? std::clamp(desiredInspectorW, StudioLayoutBudget::kInspectorMinW, StudioLayoutBudget::kInspectorMaxW) : 0;

        // Zero-starvation clamping: canvas ALWAYS retains >= kCanvasMinW (unless window itself < 500px)
        const int targetMinCanvas = std::min(StudioLayoutBudget::kCanvasMinW, std::max(180, availW));
        if (availW - expW - inspW < targetMinCanvas) {
            int deficit = targetMinCanvas - (availW - expW - inspW);
            if (inspW > 0) {
                const int minKeep = wantInspector ? StudioLayoutBudget::kInspectorMinW : 0;
                const int cut = std::min(deficit, std::max(0, inspW - minKeep));
                inspW -= cut;
                deficit -= cut;
            }
            if (deficit > 0 && expW > 0) {
                const int minKeep = wantExplorer ? StudioLayoutBudget::kExplorerMinW : 0;
                const int cut = std::min(deficit, std::max(0, expW - minKeep));
                expW -= cut;
                deficit -= cut;
            }
            // If still short, auto-collapse Explorer first so Inspector + Canvas stay overlap-free
            if (deficit > 0 && expW > 0) {
                expW = 0;
                deficit = std::max(0, targetMinCanvas - (availW - inspW));
            }
            if (deficit > 0 && inspW > 0 && (availW - inspW < targetMinCanvas))
                inspW = 0;
        }

        out.explorerShown = (expW > 0);
        out.inspectorShown = (inspW > 0);
        if (out.explorerShown)
            out.explorerDrawer = area.removeFromLeft(expW);
        if (out.inspectorShown)
            out.inspectorDrawer = area.removeFromRight(inspW);

        out.centerColumn = area;

        if (wantSplitFrontPanel && area.getHeight() >= (StudioLayoutBudget::kCanvasMinH + StudioLayoutBudget::kFrontPanelMinH)) {
            out.splitPanelShown = true;
            const int maxSplit = std::max(StudioLayoutBudget::kFrontPanelMinH,
                                          area.getHeight() - StudioLayoutBudget::kCanvasMinH);
            const int splitH = std::clamp(desiredSplitH, StudioLayoutBudget::kFrontPanelMinH, maxSplit);
            out.splitFrontPanel = area.removeFromBottom(splitH - StudioLayoutBudget::kDockedBarH);
            out.dockedBar = area.removeFromBottom(StudioLayoutBudget::kDockedBarH);
            out.splitDivider = area.removeFromBottom(StudioLayoutBudget::kSplitDividerH);
        }
        out.canvasArea = area;
        return out;
    }

    [[nodiscard]] static int computeGridColumns(int availableWidthPx, int targetCardWidthPx = 200, int gapPx = StudioLayoutBudget::kCardGapPx) noexcept
    {
        const int minW = std::max(StudioLayoutBudget::kCardMinW, targetCardWidthPx);
        const int denom = std::max(1, minW + gapPx);
        return std::max(1, (availableWidthPx - gapPx) / denom);
    }

    /**
     * @brief Places header badges strictly right-to-left without intersecting title bounds.
     * Returns left-most free X available for node title text.
     */
    [[nodiscard]] static int layoutRightAlignedBadges(
        juce::Rectangle<int> headerRect,
        const std::vector<int>& badgeWidthsPx,
        std::vector<juce::Rectangle<int>>& outRects) noexcept
    {
        outRects.clear();
        int cursorRight = headerRect.getRight() - 6;
        const int top = headerRect.getY() + 4;
        const int h = std::max(12, headerRect.getHeight() - 8);
        for (int bw : badgeWidthsPx) {
            const int w = std::max(14, bw);
            const int left = cursorRight - w;
            if (left < headerRect.getX() + 48 + StudioLayoutBudget::kBadgeGapPx) // Always reserve >= 48px for node title
                break;
            outRects.emplace_back(left, top, w, h);
            cursorRight = left - StudioLayoutBudget::kBadgeGapPx;
        }
        return cursorRight;
    }

    /**
     * @brief Lays out a horizontal toolbar row strictly within rowBounds.
     * Items that would overflow past the reserved right-side Overflow ("...") button
     * receive empty rectangles so zero items ever clip or overlap.
     */
    struct ToolbarRowResult {
        std::vector<juce::Rectangle<int>> visibleBounds;
        juce::Rectangle<int> overflowButtonBounds;
        int overflowCount = 0;
    };

    [[nodiscard]] static ToolbarRowResult layoutHorizontalRowWithOverflow(
        juce::Rectangle<int> rowBounds,
        const std::vector<int>& itemWidthsPx,
        int gapPx = 3,
        int overflowBtnW = 42) noexcept
    {
        ToolbarRowResult res;
        res.visibleBounds.resize(itemWidthsPx.size());
        if (itemWidthsPx.empty() || rowBounds.getWidth() <= 0 || rowBounds.getHeight() <= 0)
            return res;

        int totalW = 0;
        for (size_t i = 0; i < itemWidthsPx.size(); ++i) {
            totalW += std::max(16, itemWidthsPx[i]);
            if (i + 1 < itemWidthsPx.size())
                totalW += gapPx;
        }

        if (totalW <= rowBounds.getWidth()) {
            auto avail = rowBounds;
            for (size_t i = 0; i < itemWidthsPx.size(); ++i) {
                const int w = std::max(16, itemWidthsPx[i]);
                res.visibleBounds[i] = avail.removeFromLeft(w);
                if (i + 1 < itemWidthsPx.size())
                    avail.removeFromLeft(gapPx);
            }
            return res;
        }

        const int reservedOverflow = std::min(rowBounds.getWidth(), std::max(28, overflowBtnW));
        res.overflowButtonBounds = rowBounds.removeFromRight(reservedOverflow);
        if (rowBounds.getWidth() > gapPx)
            rowBounds.removeFromRight(gapPx);
        else
            rowBounds = {};

        bool overflowing = false;
        for (size_t i = 0; i < itemWidthsPx.size(); ++i) {
            const int w = std::max(16, itemWidthsPx[i]);
            if (!overflowing && rowBounds.getWidth() >= w) {
                res.visibleBounds[i] = rowBounds.removeFromLeft(w);
                if (rowBounds.getWidth() > gapPx)
                    rowBounds.removeFromLeft(gapPx);
                else
                    rowBounds = {};
            } else {
                overflowing = true;
                ++res.overflowCount;
            }
        }
        return res;
    }

    /**
     * @brief Verifies zero rectangle overlap among sibling bounds (used in UI Catch2 tests).
     */
    [[nodiscard]] static bool hasAnyOverlap(const std::vector<juce::Rectangle<int>>& rects) noexcept
    {
        for (size_t i = 0; i < rects.size(); ++i) {
            if (rects[i].isEmpty()) continue;
            for (size_t j = i + 1; j < rects.size(); ++j) {
                if (rects[j].isEmpty()) continue;
                if (rects[i].intersects(rects[j]))
                    return true;
            }
        }
        return false;
    }

    struct ChildOverlapReport {
        bool hasOverlap = false;
        std::string firstPair;
        juce::Rectangle<int> intersection;
    };

    /**
     * @brief Audits all direct visible children of parent for any positive-area bounding-box intersection.
     */
    [[nodiscard]] static ChildOverlapReport checkVisibleChildOverlaps(
        const juce::Component& parent,
        const std::vector<const juce::Component*>& ignoredChildren = {}) noexcept
    {
        ChildOverlapReport report;
        const int count = parent.getNumChildComponents();
        for (int i = 0; i < count; ++i) {
            const auto* a = parent.getChildComponent(i);
            if (!a || !a->isVisible()) continue;
            if (std::find(ignoredChildren.begin(), ignoredChildren.end(), a) != ignoredChildren.end())
                continue;
            const auto ba = a->getBounds();
            if (ba.getWidth() <= 0 || ba.getHeight() <= 0) continue;
            for (int j = i + 1; j < count; ++j) {
                const auto* b = parent.getChildComponent(j);
                if (!b || !b->isVisible()) continue;
                if (std::find(ignoredChildren.begin(), ignoredChildren.end(), b) != ignoredChildren.end())
                    continue;
                const auto bb = b->getBounds();
                if (bb.getWidth() <= 0 || bb.getHeight() <= 0) continue;
                const auto inter = ba.getIntersection(bb);
                if (inter.getWidth() > 0 && inter.getHeight() > 0) {
                    report.hasOverlap = true;
                    report.intersection = inter;
                    const juce::String na = a->getName().isNotEmpty() ? a->getName() : ("child#" + juce::String(i));
                    const juce::String nb = b->getName().isNotEmpty() ? b->getName() : ("child#" + juce::String(j));
                    report.firstPair = (na + " [" + ba.toString() + "] <-> " + nb + " [" + bb.toString() + "]").toStdString();
                    return report;
                }
            }
        }
        return report;
    }
};

} // namespace plugit::editor
