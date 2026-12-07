#include "plugit/editor/PixelSpriteEditorModal.h"
#include <algorithm>

namespace plugit::editor {

PixelSpriteEditorDialog::PixelSpriteEditorDialog(std::function<void(const core::scene::Sprite2DDesc&)> onApplied)
    : onApplied_(std::move(onApplied))
{
    palette_ = {
        0xff0f172au, 0xfff8fafcu, 0xffef4444u, 0xfff97316u,
        0xfffacc15u, 0xff22c55eu, 0xff14b8a6u, 0xff38bdf8u,
        0xff3b82f6u, 0xff6366f1u, 0xffa855f7u, 0xffec4899u,
        0xff94a3b8u, 0xff475569u, 0xffb45309u, 0xffbbf7d0u
    };
    engine_.resize(16);
    engine_.loadTemplate("Hero");

    static constexpr const char* kTemplates[] = {"Hero", "Knight", "Wizard", "Slime", "Robot", "Cat"};
    for (int i = 0; i < 6; ++i)
        templateCombo_.addItem(kTemplates[i], i + 1);
    templateCombo_.setSelectedId(1, juce::dontSendNotification);
    templateCombo_.onChange = [this]() {
        const int idx = std::clamp(templateCombo_.getSelectedId() - 1, 0, 5);
        engine_.loadTemplate(kTemplates[idx]);
        repaint();
    };
    addAndMakeVisible(templateCombo_);

    gridSizeCombo_.addItem("16 x 16", 1);
    gridSizeCombo_.addItem("32 x 32", 2);
    gridSizeCombo_.setSelectedId(1, juce::dontSendNotification);
    gridSizeCombo_.onChange = [this]() {
        engine_.resize(gridSizeCombo_.getSelectedId() == 2 ? 32u : 16u);
        engine_.loadTemplate(engine_.desc().templateKind);
        repaint();
    };
    addAndMakeVisible(gridSizeCombo_);

    auto wireTool = [this](juce::TextButton& btn, Tool t) {
        btn.onClick = [this, t]() {
            activeTool_ = t;
            repaint();
        };
        addAndMakeVisible(btn);
    };
    wireTool(pencilBtn_, Tool::Pencil);
    wireTool(eraserBtn_, Tool::Eraser);
    wireTool(fillBtn_, Tool::Fill);

    mirrorBtn_.onClick = [this]() { engine_.mirrorHorizontal(); repaint(); };
    clearBtn_.onClick = [this]() { engine_.clear(0u); repaint(); };
    applyBtn_.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff0e7490));
    applyBtn_.onClick = [this]() {
        if (onApplied_) onApplied_(engine_.desc());
        if (auto* dw = findParentComponentOfClass<juce::DialogWindow>())
            dw->exitModalState(1);
    };
    addAndMakeVisible(mirrorBtn_);
    addAndMakeVisible(clearBtn_);
    addAndMakeVisible(applyBtn_);

    setSize(680, 500);
}

void PixelSpriteEditorDialog::launch(
    juce::Component* relativeTo,
    std::function<void(const core::scene::Sprite2DDesc&)> onApplied)
{
    auto content = std::make_unique<PixelSpriteEditorDialog>(std::move(onApplied));
    juce::DialogWindow::LaunchOptions opt;
    opt.content.setOwned(content.release());
    opt.dialogTitle = "Plugit Pixel Sprite Editor (16x16 / 32x32)";
    opt.dialogBackgroundColour = juce::Colour(0xff0d1117);
    opt.componentToCentreAround = relativeTo;
    opt.useNativeTitleBar = true;
    opt.resizable = true;
    opt.launchAsync();
}

void PixelSpriteEditorDialog::resized()
{
    auto area = getLocalBounds().reduced(12);
    auto topBar = area.removeFromTop(30);
    templateCombo_.setBounds(topBar.removeFromLeft(110));
    topBar.removeFromLeft(6);
    gridSizeCombo_.setBounds(topBar.removeFromLeft(90));
    topBar.removeFromLeft(6);
    pencilBtn_.setBounds(topBar.removeFromLeft(62));
    topBar.removeFromLeft(4);
    eraserBtn_.setBounds(topBar.removeFromLeft(62));
    topBar.removeFromLeft(4);
    fillBtn_.setBounds(topBar.removeFromLeft(50));
    topBar.removeFromLeft(4);
    mirrorBtn_.setBounds(topBar.removeFromLeft(72));
    topBar.removeFromLeft(4);
    clearBtn_.setBounds(topBar.removeFromLeft(56));
    applyBtn_.setBounds(topBar.removeFromRight(104));

    area.removeFromTop(10);
    auto sidePane = area.removeFromRight(140);
    area.removeFromRight(12);
    canvasRect_ = area;
    previewRect_ = sidePane.removeFromTop(120);
    sidePane.removeFromTop(12);
    paletteRect_ = sidePane;
}

void PixelSpriteEditorDialog::paint(juce::Graphics& g)
{
    g.fillAll(juce::Colour(0xff0d1117));
    const int n = static_cast<int>(engine_.gridSize());
    if (n <= 0 || canvasRect_.isEmpty()) return;

    const int cellPx = std::max(4, std::min(canvasRect_.getWidth(), canvasRect_.getHeight()) / n);
    const int gridPx = cellPx * n;
    const int gx = canvasRect_.getCentreX() - gridPx / 2;
    const int gy = canvasRect_.getCentreY() - gridPx / 2;

    for (int y = 0; y < n; ++y) {
        for (int x = 0; x < n; ++x) {
            const auto r = juce::Rectangle<int>(gx + x * cellPx, gy + y * cellPx, cellPx, cellPx);
            const bool alt = ((x + y) & 1) != 0;
            g.setColour(juce::Colour(alt ? 0xff161b22u : 0xff1f242du));
            g.fillRect(r);
            const uint32_t c = engine_.getPixel(x, y);
            if ((c >> 24) != 0) {
                g.setColour(juce::Colour(c));
                g.fillRect(r);
            }
            g.setColour(juce::Colour(0x28ffffffu));
            g.drawRect(r, 1);
        }
    }

    // Live 1:1 + 4x preview
    g.setColour(juce::Colour(0xff161b22));
    g.fillRoundedRectangle(previewRect_.toFloat(), 6.0f);
    const int ps = 4;
    const int pw = n * ps;
    const int px0 = previewRect_.getCentreX() - pw / 2;
    const int py0 = previewRect_.getCentreY() - pw / 2;
    for (int y = 0; y < n; ++y) {
        for (int x = 0; x < n; ++x) {
            const uint32_t c = engine_.getPixel(x, y);
            if ((c >> 24) == 0) continue;
            g.setColour(juce::Colour(c));
            g.fillRect(px0 + x * ps, py0 + y * ps, ps, ps);
        }
    }

    // 16-color palette (2 columns x 8 rows)
    const int swW = std::max(24, (paletteRect_.getWidth() - 8) / 2);
    const int swH = 26;
    for (size_t i = 0; i < palette_.size(); ++i) {
        const int col = static_cast<int>(i % 2);
        const int row = static_cast<int>(i / 2);
        const auto sr = juce::Rectangle<int>(
            paletteRect_.getX() + col * (swW + 8),
            paletteRect_.getY() + row * (swH + 6),
            swW, swH);
        g.setColour(juce::Colour(palette_[i]));
        g.fillRoundedRectangle(sr.toFloat(), 4.0f);
        if (palette_[i] == selectedArgb_) {
            g.setColour(juce::Colours::white);
            g.drawRoundedRectangle(sr.toFloat(), 4.0f, 2.0f);
        }
    }
}

void PixelSpriteEditorDialog::paintCellAt(juce::Point<float> pos, bool initialClick)
{
    const int n = static_cast<int>(engine_.gridSize());
    const int cellPx = std::max(4, std::min(canvasRect_.getWidth(), canvasRect_.getHeight()) / n);
    const int gridPx = cellPx * n;
    const int gx = canvasRect_.getCentreX() - gridPx / 2;
    const int gy = canvasRect_.getCentreY() - gridPx / 2;
    const int cx = static_cast<int>(std::floor((pos.x - static_cast<float>(gx)) / static_cast<float>(cellPx)));
    const int cy = static_cast<int>(std::floor((pos.y - static_cast<float>(gy)) / static_cast<float>(cellPx)));
    if (cx < 0 || cx >= n || cy < 0 || cy >= n) return;

    if (activeTool_ == Tool::Fill && initialClick)
        engine_.floodFill(cx, cy, selectedArgb_);
    else if (activeTool_ == Tool::Eraser)
        engine_.setPixel(cx, cy, 0u);
    else if (activeTool_ == Tool::Pencil)
        engine_.setPixel(cx, cy, selectedArgb_);
    repaint();
}

void PixelSpriteEditorDialog::mouseDown(const juce::MouseEvent& e)
{
    if (paletteRect_.contains(e.position.toInt())) {
        const int swW = std::max(24, (paletteRect_.getWidth() - 8) / 2);
        const int swH = 26;
        for (size_t i = 0; i < palette_.size(); ++i) {
            const int col = static_cast<int>(i % 2);
            const int row = static_cast<int>(i / 2);
            const auto sr = juce::Rectangle<int>(
                paletteRect_.getX() + col * (swW + 8),
                paletteRect_.getY() + row * (swH + 6),
                swW, swH);
            if (sr.contains(e.position.toInt())) {
                selectedArgb_ = palette_[i];
                repaint();
                return;
            }
        }
    }
    paintCellAt(e.position, true);
}

void PixelSpriteEditorDialog::mouseDrag(const juce::MouseEvent& e)
{
    paintCellAt(e.position, false);
}

} // namespace plugit::editor
