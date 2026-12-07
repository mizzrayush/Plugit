#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "plugit/core/scene/GameWorldEngine.h"
#include <array>
#include <functional>

namespace plugit::editor {

// Dedicated non-overlapping 16x16 / 32x32 Pixel Sprite Editor modal with 6 starter
// templates, Flood Fill, Mirror-X, 16-color palette, and live 1:1 preview (5.120).
class PixelSpriteEditorDialog final : public juce::Component {
public:
    explicit PixelSpriteEditorDialog(std::function<void(const core::scene::Sprite2DDesc&)> onApplied);

    static void launch(
        juce::Component* relativeTo,
        std::function<void(const core::scene::Sprite2DDesc&)> onApplied);

    void paint(juce::Graphics& g) override;
    void resized() override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseDrag(const juce::MouseEvent& e) override;

    [[nodiscard]] core::scene::PixelSpriteEngine& engine() noexcept { return engine_; }

private:
    enum class Tool { Pencil = 0, Eraser = 1, Fill = 2 };

    void paintCellAt(juce::Point<float> pos, bool initialClick);

    core::scene::PixelSpriteEngine engine_;
    std::function<void(const core::scene::Sprite2DDesc&)> onApplied_;
    Tool activeTool_ = Tool::Pencil;
    uint32_t selectedArgb_ = 0xff38bdf8u;
    std::array<uint32_t, 16> palette_{};

    juce::ComboBox templateCombo_;
    juce::ComboBox gridSizeCombo_;
    juce::TextButton pencilBtn_{"Pencil"};
    juce::TextButton eraserBtn_{"Eraser"};
    juce::TextButton fillBtn_{"Fill"};
    juce::TextButton mirrorBtn_{"Mirror X"};
    juce::TextButton clearBtn_{"Clear"};
    juce::TextButton applyBtn_{"Apply Sprite"};
    juce::Rectangle<int> canvasRect_;
    juce::Rectangle<int> paletteRect_;
    juce::Rectangle<int> previewRect_;
};

} // namespace plugit::editor
