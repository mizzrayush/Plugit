#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "plugit/core/scene/GameWorldEngine.h"
#include "plugit/core/scene/SceneScriptEngine.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace plugit::editor {

// 3-Tab Split 2D/3D Game World & Asset Studio (Wave 7):
// Tab 0: 3D Block-Terrain Editor (all 15 ASCII glyphs, starter maps, Brush/Rect/Fill/Erase, live 3D preview)
// Tab 1: 2D Tilemap Painter (11 TileShapes + Auto-Tile) + Tileset Cutter + Piece Editor
// Tab 2: Persisted Pixel Sprite Editor (6 starter templates, 16x16/32x32, Fill, Mirror X)
class WorldLevelEditorDialog final : public juce::Component {
public:
    enum class Tool3D : uint8_t { Brush = 0, Rect = 1, FloodFill = 2, Erase = 3 };

    WorldLevelEditorDialog(
        runtime::PlugitAudioProcessor& processor,
        uint64_t targetNodeId,
        int initialTab,
        std::function<void()> onApplied);
    ~WorldLevelEditorDialog() override;

    static void launch(
        runtime::PlugitAudioProcessor& processor,
        uint64_t targetNodeId,
        int initialTab,
        juce::Component* relativeTo,
        std::function<void()> onApplied);

    void paint(juce::Graphics& g) override;
    void resized() override;

    // Programmatic APIs for Studio integration & Catch2 tests
    void selectTab(int tabIdx);
    [[nodiscard]] int currentTab() const noexcept { return activeTab_; }
    void loadStarterMap3D(int idx);
    void setGlyph3D(int gx, int gy, char ch);
    void setHeightBrush3D(int height1To9);
    [[nodiscard]] std::string asciiLayout3D() const;
    void apply3DWorld();

    void setTile2D(uint32_t tx, uint32_t ty, core::scene::TileShape shape);
    [[nodiscard]] core::scene::TileShape tile2DAt(uint32_t tx, uint32_t ty) const noexcept;
    void runAutoTile2D();
    void setTilesetCutParams(int slicePx, int marginPx, int spacingPx);
    [[nodiscard]] int slicedTileCount() const noexcept { return slicedCount_; }
    void togglePieceMaskBit(int px, int py);
    [[nodiscard]] bool pieceMaskBit(int px, int py) const noexcept;
    void apply2DWorld();

    void loadSpriteTemplate(const std::string& name);
    void selectSpriteFrame(int frameIdx0To3);
    [[nodiscard]] int currentSpriteFrame() const noexcept { return currentSpriteFrame_; }
    void applySprite();
    [[nodiscard]] const core::scene::PixelSpriteEngine& spriteEngine() const noexcept { return spriteEngine_; }

    [[nodiscard]] bool verifyNonOverlappingLayout() const noexcept;

private:
    class Tab3DPanel;
    class Tab2DPanel;
    class TabSpritePanel;

    void refresh3DPreview();
    void recomputeTilesetSliceCount();

    runtime::PlugitAudioProcessor& processor_;
    uint64_t targetNodeId_ = 0;
    std::function<void()> onApplied_;
    int activeTab_ = 0;

    juce::TextButton tab3DBtn_{"3D Block-Terrain"};
    juce::TextButton tab2DBtn_{"2D Tilemap & Cutter"};
    juce::TextButton tabSpriteBtn_{"Pixel Sprite"};

    // 3D Terrain model
    int gridCols3D_ = 16;
    int gridRows3D_ = 16;
    std::vector<char> cells3D_;
    char selectedGlyph_ = '#';
    Tool3D tool3D_ = Tool3D::Brush;
    juce::Image preview3DImg_;

    // 2D Tilemap, Tileset Cutter & Piece model
    core::scene::ScriptTilemap tilemap2D_;
    core::scene::TileShape selectedTileShape_ = core::scene::TileShape::Solid;
    int slicePx_ = 16;
    int marginPx_ = 0;
    int spacingPx_ = 2;
    int slicedCount_ = 16;
    std::array<uint8_t, 64> pieceMask_{};
    bool pieceSolid_ = true;
    bool pieceHazard_ = false;
    uint32_t activeLevel2D_ = 1;
    uint32_t parallaxLayers_ = 6;
    float gravity2D_ = 24.0f;

    // Sprite model (up to 4 animation frames persisted together)
    core::scene::PixelSpriteEngine spriteEngine_;
    std::array<std::vector<uint32_t>, 4> spriteFrames_{};
    int currentSpriteFrame_ = 0;
    uint32_t spriteBrushArgb_ = 0xff38bdf8u;
    int spriteTool_ = 0; // 0=Pencil, 1=Eraser, 2=Fill
    std::array<uint32_t, 16> palette_{};

    std::unique_ptr<Tab3DPanel> panel3D_;
    std::unique_ptr<Tab2DPanel> panel2D_;
    std::unique_ptr<TabSpritePanel> panelSprite_;
};

} // namespace plugit::editor
