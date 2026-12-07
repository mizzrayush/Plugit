#pragma once
#include "plugit/editor/WorldLevelEditorDialog.h"
#include "plugit/editor/PlugitLookAndFeel.h"

namespace plugit::editor {

class WorldLevelEditorDialog::Tab3DPanel final : public juce::Component {
public:
    explicit Tab3DPanel(WorldLevelEditorDialog& owner);
    void paint(juce::Graphics& g) override;
    void resized() override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseDrag(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;
    [[nodiscard]] bool verifyLayout() const noexcept;

private:
    bool cellFromPoint(juce::Point<float> p, int& outGx, int& outGy) const noexcept;
    void floodFill3D(int gx, int gy, char target, char replacement);

    WorldLevelEditorDialog& owner_;
    juce::ComboBox starterMapBox_;
    juce::ComboBox gridSizeBox_;
    juce::ComboBox heightBrushBox_;
    std::array<juce::TextButton, 4> toolBtns_{
        juce::TextButton{"Brush"}, juce::TextButton{"Rect"},
        juce::TextButton{"Fill"}, juce::TextButton{"Erase"}
    };
    juce::TextButton applyBtn_{"Apply 3D World"};

    juce::Rectangle<int> toolbarRect_;
    juce::Rectangle<int> glyphPaletteRect_;
    juce::Rectangle<int> gridRect_;
    juce::Rectangle<int> previewRect_;
    bool dragging_ = false;
    int dragStartGx_ = -1, dragStartGy_ = -1;
};

class WorldLevelEditorDialog::Tab2DPanel final : public juce::Component {
public:
    explicit Tab2DPanel(WorldLevelEditorDialog& owner);
    void paint(juce::Graphics& g) override;
    void resized() override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseDrag(const juce::MouseEvent& e) override;
    [[nodiscard]] bool verifyLayout() const noexcept;

private:
    WorldLevelEditorDialog& owner_;
    juce::ComboBox levelBox_;
    juce::Slider layersSlider_;
    juce::Slider gravitySlider_;
    juce::TextButton autoTileBtn_{"Auto-Tile"};
    juce::TextButton applyBtn_{"Apply 2D World"};

    juce::ComboBox sliceBox_;
    juce::Slider marginSlider_;
    juce::Slider spacingSlider_;
    juce::ToggleButton solidBtn_{"Solid Piece"};
    juce::ToggleButton hazardBtn_{"Hazard Piece"};

    juce::Rectangle<int> paletteRect_;
    juce::Rectangle<int> tileGridRect_;
    juce::Rectangle<int> cutterRect_;
    juce::Rectangle<int> pieceRect_;
};

class WorldLevelEditorDialog::TabSpritePanel final : public juce::Component {
public:
    explicit TabSpritePanel(WorldLevelEditorDialog& owner);
    void paint(juce::Graphics& g) override;
    void resized() override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseDrag(const juce::MouseEvent& e) override;
    [[nodiscard]] bool verifyLayout() const noexcept;

    void syncCombosFromEngine();

private:
    void paintPixelAt(juce::Point<float> p, bool initialClick);

    WorldLevelEditorDialog& owner_;
    juce::ComboBox templateBox_;
    juce::ComboBox gridBox_;
    juce::ComboBox frameBox_;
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
