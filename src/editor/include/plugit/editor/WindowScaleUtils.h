#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include <algorithm>
#include <cmath>

namespace plugit::editor {

// Sizes a floating DocumentWindow's content component to logical dimensions (avail / scale)
// when an AffineTransform scale is applied so 125%-200% HiDPI never clips right/bottom edges.
inline void applyScaledDocumentWindowContent(juce::DocumentWindow& win, float scale)
{
    const float s = std::clamp(scale, 0.90f, 2.0f);
    if (auto* c = win.getContentComponent()) {
        const auto border = win.getBorderThickness();
        const int availW = std::max(64, win.getWidth() - border.getLeftAndRight());
        const int availH = std::max(64, win.getHeight() - border.getTopAndBottom() - win.getTitleBarHeight());
        const int logicalW = std::max(64, static_cast<int>(std::ceil(static_cast<float>(availW) / s)));
        const int logicalH = std::max(64, static_cast<int>(std::ceil(static_cast<float>(availH) / s)));
        c->setTransform(juce::AffineTransform::scale(s));
        c->setBounds(border.getLeft(), border.getTop() + win.getTitleBarHeight(), logicalW, logicalH);
    }
}

} // namespace plugit::editor
