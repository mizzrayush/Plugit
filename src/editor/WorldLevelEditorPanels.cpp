#include "WorldLevelEditorInternal.h"
#include <algorithm>
#include <array>
#include <cmath>

namespace plugit::editor {
namespace {

using namespace plugit::core::scene;

struct GlyphInfo {
    char ch;
    const char* label;
    uint32_t col;
};

static constexpr std::array<GlyphInfo, 16> kGlyphTable = {{
    {'.', ". Empty",      0xff1e293bu},
    {'#', "# Wall",       0xff64748bu},
    {'/', "/ Slope Up",   0xff38bdf8u},
    {'\\',"\\ Slope Dn",  0xff0ea5e9u},
    {'A', "A Arch",       0xff94a3b8u},
    {'V', "V Ramp/Dip",   0xff0284c7u},
    {'E', "E Enemy",      0xfff43f5eu},
    {'=', "= Bridge",     0xffa16207u},
    {'~', "~ Water",      0xff0ea5e9u},
    {'I', "I Ice",        0xffbae6fdu},
    {'S', "S Switch",     0xffa855f7u},
    {'^', "^ Spike",      0xffef4444u},
    {'o', "o Coin",       0xfffacc15u},
    {'C', "C Checkpoint", 0xff22d3eeu},
    {'G', "G Goal",       0xff10b981u},
    {'P', "P Spawn",      0xff22c55eu},
}};

static constexpr const char* kTileNames[11] = {
    "Empty", "Solid", "HalfTop", "HalfBot", "HalfL", "HalfR",
    "SlopeL", "SlopeR", "Platform", "Spike", "Checker"
};

bool rectsDisjointAndPositive(std::span<const juce::Rectangle<int>> rects) noexcept
{
    for (size_t i = 0; i < rects.size(); ++i) {
        if (rects[i].getWidth() <= 0 || rects[i].getHeight() <= 0)
            return false;
        for (size_t j = i + 1; j < rects.size(); ++j) {
            if (rects[i].intersects(rects[j]))
                return false;
        }
    }
    return true;
}

} // namespace

// =============================================================================
// Tab3DPanel (3D Block-Terrain Editor)
// =============================================================================
WorldLevelEditorDialog::Tab3DPanel::Tab3DPanel(WorldLevelEditorDialog& owner) : owner_(owner)
{
    starterMapBox_.addItem("Starter: Arena", 1);
    starterMapBox_.addItem("Starter: Maze", 2);
    starterMapBox_.addItem("Starter: Parkour", 3);
    starterMapBox_.addItem("Starter: Slopes & Ice", 4);
    starterMapBox_.setSelectedId(1, juce::dontSendNotification);
    starterMapBox_.onChange = [this]() {
        owner_.loadStarterMap3D(std::max(0, starterMapBox_.getSelectedId() - 1));
    };
    addAndMakeVisible(starterMapBox_);

    gridSizeBox_.addItem("Grid 12x12", 1);
    gridSizeBox_.addItem("Grid 16x12", 2);
    gridSizeBox_.addItem("Grid 24x16", 3);
    gridSizeBox_.setSelectedId(2, juce::dontSendNotification);
    gridSizeBox_.onChange = [this]() {
        const int id = gridSizeBox_.getSelectedId();
        owner_.gridCols3D_ = (id == 1) ? 12 : (id == 3 ? 24 : 16);
        owner_.gridRows3D_ = (id == 1) ? 12 : (id == 3 ? 16 : 12);
        owner_.cells3D_.assign(static_cast<size_t>(owner_.gridCols3D_) * owner_.gridRows3D_, '.');
        owner_.setGlyph3D(1, 1, 'P');
        owner_.setGlyph3D(owner_.gridCols3D_ - 2, owner_.gridRows3D_ - 2, 'G');
        owner_.refresh3DPreview();
        repaint();
    };
    addAndMakeVisible(gridSizeBox_);

    for (int h = 1; h <= 9; ++h) heightBrushBox_.addItem("Height " + juce::String(h), h);
    heightBrushBox_.setTextWhenNothingSelected("Heights 1..9");
    heightBrushBox_.onChange = [this]() {
        const int h = heightBrushBox_.getSelectedId();
        if (h >= 1 && h <= 9) owner_.setHeightBrush3D(h);
    };
    addAndMakeVisible(heightBrushBox_);

    for (size_t i = 0; i < toolBtns_.size(); ++i) {
        toolBtns_[i].onClick = [this, i]() {
            owner_.tool3D_ = static_cast<Tool3D>(i);
            repaint();
        };
        addAndMakeVisible(toolBtns_[i]);
    }

    applyBtn_.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff103d52));
    applyBtn_.setColour(juce::TextButton::textColourOffId, juce::Colour(theme::kAccentCyan));
    applyBtn_.onClick = [this]() { owner_.apply3DWorld(); };
    addAndMakeVisible(applyBtn_);
}

bool WorldLevelEditorDialog::Tab3DPanel::cellFromPoint(juce::Point<float> p, int& outGx, int& outGy) const noexcept
{
    if (!gridRect_.toFloat().contains(p)) return false;
    const float cw = static_cast<float>(gridRect_.getWidth()) / static_cast<float>(owner_.gridCols3D_);
    const float ch = static_cast<float>(gridRect_.getHeight()) / static_cast<float>(owner_.gridRows3D_);
    outGx = std::clamp(static_cast<int>((p.x - gridRect_.getX()) / cw), 0, owner_.gridCols3D_ - 1);
    outGy = std::clamp(static_cast<int>((p.y - gridRect_.getY()) / ch), 0, owner_.gridRows3D_ - 1);
    return true;
}

void WorldLevelEditorDialog::Tab3DPanel::floodFill3D(int gx, int gy, char target, char replacement)
{
    if (target == replacement) return;
    std::vector<std::pair<int, int>> stack = {{gx, gy}};
    while (!stack.empty()) {
        const auto [x, y] = stack.back();
        stack.pop_back();
        if (x < 0 || x >= owner_.gridCols3D_ || y < 0 || y >= owner_.gridRows3D_) continue;
        char& c = owner_.cells3D_[static_cast<size_t>(y) * owner_.gridCols3D_ + x];
        if (c != target) continue;
        c = replacement;
        stack.push_back({x + 1, y}); stack.push_back({x - 1, y});
        stack.push_back({x, y + 1}); stack.push_back({x, y - 1});
    }
}

void WorldLevelEditorDialog::Tab3DPanel::mouseDown(const juce::MouseEvent& e)
{
    if (glyphPaletteRect_.toFloat().contains(e.position)) {
        const float nGlyphs = static_cast<float>(kGlyphTable.size());
        const float rowH = static_cast<float>(glyphPaletteRect_.getHeight()) / nGlyphs;
        const int idx = std::clamp(static_cast<int>((e.position.y - glyphPaletteRect_.getY()) / rowH),
                                   0, static_cast<int>(kGlyphTable.size()) - 1);
        owner_.selectedGlyph_ = kGlyphTable[static_cast<size_t>(idx)].ch;
        repaint();
        return;
    }
    int gx = 0, gy = 0;
    if (!cellFromPoint(e.position, gx, gy)) return;
    const char paintCh = (e.mods.isRightButtonDown() || owner_.tool3D_ == Tool3D::Erase) ? '.' : owner_.selectedGlyph_;
    if (owner_.tool3D_ == Tool3D::FloodFill) {
        const char tgt = owner_.cells3D_[static_cast<size_t>(gy) * owner_.gridCols3D_ + gx];
        floodFill3D(gx, gy, tgt, paintCh);
        owner_.refresh3DPreview();
    } else if (owner_.tool3D_ == Tool3D::Rect) {
        dragging_ = true;
        dragStartGx_ = gx;
        dragStartGy_ = gy;
    } else {
        dragging_ = true;
        owner_.setGlyph3D(gx, gy, paintCh);
        owner_.refresh3DPreview();
    }
    repaint();
}

void WorldLevelEditorDialog::Tab3DPanel::mouseDrag(const juce::MouseEvent& e)
{
    if (!dragging_ || owner_.tool3D_ == Tool3D::Rect) return;
    int gx = 0, gy = 0;
    if (cellFromPoint(e.position, gx, gy)) {
        const char paintCh = (e.mods.isRightButtonDown() || owner_.tool3D_ == Tool3D::Erase) ? '.' : owner_.selectedGlyph_;
        owner_.setGlyph3D(gx, gy, paintCh);
        repaint();
    }
}

void WorldLevelEditorDialog::Tab3DPanel::mouseUp(const juce::MouseEvent& e)
{
    if (!dragging_) return;
    dragging_ = false;
    if (owner_.tool3D_ == Tool3D::Rect) {
        int gx = 0, gy = 0;
        if (cellFromPoint(e.position, gx, gy)) {
            for (int y = std::min(dragStartGy_, gy); y <= std::max(dragStartGy_, gy); ++y)
                for (int x = std::min(dragStartGx_, gx); x <= std::max(dragStartGx_, gx); ++x)
                    owner_.setGlyph3D(x, y, owner_.selectedGlyph_);
        }
    }
    owner_.refresh3DPreview();
    repaint();
}

void WorldLevelEditorDialog::Tab3DPanel::paint(juce::Graphics& g)
{
    g.fillAll(juce::Colour(0xff0b1016));

    // Left 16-glyph palette
    const float rh = static_cast<float>(glyphPaletteRect_.getHeight()) / static_cast<float>(kGlyphTable.size());
    for (int i = 0; i < static_cast<int>(kGlyphTable.size()); ++i) {
        const auto& gi = kGlyphTable[static_cast<size_t>(i)];
        const juce::Rectangle<float> r(
            static_cast<float>(glyphPaletteRect_.getX()),
            static_cast<float>(glyphPaletteRect_.getY()) + i * rh,
            static_cast<float>(glyphPaletteRect_.getWidth()), rh - 1.5f);
        const bool sel = (owner_.selectedGlyph_ == gi.ch);
        g.setColour(sel ? juce::Colour(0xff14293d) : juce::Colour(0xff121923));
        g.fillRoundedRectangle(r, 4.0f);
        g.setColour(juce::Colour(gi.col));
        g.fillRoundedRectangle(r.getX() + 4.0f, r.getY() + 4.0f, 12.0f, r.getHeight() - 8.0f, 2.0f);
        g.setColour(sel ? juce::Colour(theme::kAccentCyan) : juce::Colour(0xffe2e8f0));
        g.setFont(11.0f);
        g.drawText(gi.label, r.withTrimmedLeft(22.0f), juce::Justification::centredLeft);
    }

    // Center ASCII Grid
    const float cw = static_cast<float>(gridRect_.getWidth()) / static_cast<float>(owner_.gridCols3D_);
    const float ch = static_cast<float>(gridRect_.getHeight()) / static_cast<float>(owner_.gridRows3D_);
    for (int y = 0; y < owner_.gridRows3D_; ++y) {
        for (int x = 0; x < owner_.gridCols3D_; ++x) {
            const char c = owner_.cells3D_[static_cast<size_t>(y) * owner_.gridCols3D_ + x];
            uint32_t col = 0xff1e293bu;
            if (c >= '1' && c <= '9') {
                const uint32_t lum = 40u + static_cast<uint32_t>(c - '0') * 20u;
                col = 0xff000000u | (lum << 16) | ((lum + 30u) << 8) | 0xb0u;
            } else {
                for (const auto& gi : kGlyphTable) if (gi.ch == c) { col = gi.col; break; }
            }
            const juce::Rectangle<float> cr(gridRect_.getX() + x * cw, gridRect_.getY() + y * ch, cw - 1.0f, ch - 1.0f);
            g.setColour(juce::Colour(col));
            g.fillRect(cr);
            if (c != '.') {
                g.setColour(juce::Colours::white.withAlpha(0.85f));
                g.setFont(juce::jmin(12.0f, ch * 0.65f));
                g.drawText(juce::String::charToString(c), cr, juce::Justification::centred);
            }
        }
    }

    // Right 3D Live Preview
    auto pv = previewRect_.toFloat();
    g.setColour(juce::Colour(0xff111824));
    g.fillRoundedRectangle(pv, 6.0f);
    if (owner_.preview3DImg_.isValid())
        g.drawImage(owner_.preview3DImg_, pv.reduced(4.0f).removeFromTop(170.0f));
    g.setColour(juce::Colour(0xff94a3b8));
    g.setFont(11.5f);
    g.drawText("Live 3D Terrain Isometric Preview\n" + juce::String(owner_.gridCols3D_) + "x" + juce::String(owner_.gridRows3D_) + " glyphs",
               pv.reduced(8.0f).removeFromBottom(44.0f), juce::Justification::centredLeft);
}

void WorldLevelEditorDialog::Tab3DPanel::resized()
{
    auto area = getLocalBounds();
    toolbarRect_ = area.removeFromTop(28);
    auto tb = toolbarRect_;
    starterMapBox_.setBounds(tb.removeFromLeft(155));
    tb.removeFromLeft(6);
    gridSizeBox_.setBounds(tb.removeFromLeft(104));
    tb.removeFromLeft(6);
    heightBrushBox_.setBounds(tb.removeFromLeft(102));
    tb.removeFromLeft(6);
    applyBtn_.setBounds(tb.removeFromRight(120));
    tb.removeFromRight(6);
    for (size_t i = 0; i < toolBtns_.size(); ++i) {
        toolBtns_[i].setBounds(tb.removeFromLeft(52));
        tb.removeFromLeft(3);
    }

    area.removeFromTop(8);
    glyphPaletteRect_ = area.removeFromLeft(156);
    area.removeFromLeft(8);
    previewRect_ = area.removeFromRight(228);
    area.removeFromRight(8);
    gridRect_ = area;
}

bool WorldLevelEditorDialog::Tab3DPanel::verifyLayout() const noexcept
{
    std::vector<juce::Rectangle<int>> rects = {
        starterMapBox_.getBounds(), gridSizeBox_.getBounds(), heightBrushBox_.getBounds(), applyBtn_.getBounds(),
        glyphPaletteRect_, gridRect_, previewRect_
    };
    for (const auto& b : toolBtns_) rects.push_back(b.getBounds());
    return rectsDisjointAndPositive(rects);
}

// =============================================================================
// Tab2DPanel (2D Tilemap + Tileset Cutter + Piece Editor)
// =============================================================================
WorldLevelEditorDialog::Tab2DPanel::Tab2DPanel(WorldLevelEditorDialog& owner) : owner_(owner)
{
    for (int l = 1; l <= 8; ++l) levelBox_.addItem("Level " + juce::String(l), l);
    levelBox_.setSelectedId(static_cast<int>(owner_.activeLevel2D_), juce::dontSendNotification);
    levelBox_.onChange = [this]() { owner_.activeLevel2D_ = static_cast<uint32_t>(std::max(1, levelBox_.getSelectedId())); };
    addAndMakeVisible(levelBox_);

    layersSlider_.setSliderStyle(juce::Slider::LinearHorizontal);
    layersSlider_.setRange(1.0, 6.0, 1.0);
    layersSlider_.setValue(owner_.parallaxLayers_, juce::dontSendNotification);
    layersSlider_.onValueChange = [this]() { owner_.parallaxLayers_ = static_cast<uint32_t>(layersSlider_.getValue()); };
    addAndMakeVisible(layersSlider_);

    gravitySlider_.setSliderStyle(juce::Slider::LinearHorizontal);
    gravitySlider_.setRange(5.0, 45.0, 1.0);
    gravitySlider_.setValue(owner_.gravity2D_, juce::dontSendNotification);
    gravitySlider_.onValueChange = [this]() { owner_.gravity2D_ = static_cast<float>(gravitySlider_.getValue()); };
    addAndMakeVisible(gravitySlider_);

    autoTileBtn_.onClick = [this]() { owner_.runAutoTile2D(); };
    addAndMakeVisible(autoTileBtn_);

    applyBtn_.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff103d52));
    applyBtn_.setColour(juce::TextButton::textColourOffId, juce::Colour(theme::kAccentCyan));
    applyBtn_.onClick = [this]() { owner_.apply2DWorld(); };
    addAndMakeVisible(applyBtn_);

    sliceBox_.addItem("Slice 8px", 8);
    sliceBox_.addItem("Slice 16px", 16);
    sliceBox_.addItem("Slice 32px", 32);
    sliceBox_.setSelectedId(16, juce::dontSendNotification);
    sliceBox_.onChange = [this]() { owner_.setTilesetCutParams(sliceBox_.getSelectedId(), owner_.marginPx_, owner_.spacingPx_); };
    addAndMakeVisible(sliceBox_);

    marginSlider_.setSliderStyle(juce::Slider::LinearHorizontal);
    marginSlider_.setRange(0.0, 12.0, 1.0);
    marginSlider_.setValue(owner_.marginPx_, juce::dontSendNotification);
    marginSlider_.onValueChange = [this]() { owner_.setTilesetCutParams(owner_.slicePx_, static_cast<int>(marginSlider_.getValue()), owner_.spacingPx_); };
    addAndMakeVisible(marginSlider_);

    spacingSlider_.setSliderStyle(juce::Slider::LinearHorizontal);
    spacingSlider_.setRange(0.0, 12.0, 1.0);
    spacingSlider_.setValue(owner_.spacingPx_, juce::dontSendNotification);
    spacingSlider_.onValueChange = [this]() { owner_.setTilesetCutParams(owner_.slicePx_, owner_.marginPx_, static_cast<int>(spacingSlider_.getValue())); };
    addAndMakeVisible(spacingSlider_);

    solidBtn_.setToggleState(owner_.pieceSolid_, juce::dontSendNotification);
    solidBtn_.onClick = [this]() { owner_.pieceSolid_ = solidBtn_.getToggleState(); };
    addAndMakeVisible(solidBtn_);

    hazardBtn_.setToggleState(owner_.pieceHazard_, juce::dontSendNotification);
    hazardBtn_.onClick = [this]() { owner_.pieceHazard_ = hazardBtn_.getToggleState(); };
    addAndMakeVisible(hazardBtn_);
}

void WorldLevelEditorDialog::Tab2DPanel::mouseDown(const juce::MouseEvent& e)
{
    const auto palShapeRect = juce::Rectangle<int>(paletteRect_.getX(), paletteRect_.getY() + 148, paletteRect_.getWidth(), std::max(80, paletteRect_.getHeight() - 148));
    if (palShapeRect.toFloat().contains(e.position)) {
        const float rh = static_cast<float>(palShapeRect.getHeight()) / 11.0f;
        const int idx = std::clamp(static_cast<int>((e.position.y - palShapeRect.getY()) / rh), 0, 10);
        owner_.selectedTileShape_ = static_cast<TileShape>(idx);
        repaint();
        return;
    }
    if (tileGridRect_.toFloat().contains(e.position)) {
        const float cw = static_cast<float>(tileGridRect_.getWidth()) / static_cast<float>(owner_.tilemap2D_.cols);
        const float ch = static_cast<float>(tileGridRect_.getHeight()) / static_cast<float>(owner_.tilemap2D_.rows);
        const uint32_t tx = static_cast<uint32_t>(std::clamp(static_cast<int>((e.position.x - tileGridRect_.getX()) / cw), 0, static_cast<int>(owner_.tilemap2D_.cols) - 1));
        const uint32_t ty = static_cast<uint32_t>(std::clamp(static_cast<int>((e.position.y - tileGridRect_.getY()) / ch), 0, static_cast<int>(owner_.tilemap2D_.rows) - 1));
        owner_.setTile2D(tx, ty, e.mods.isRightButtonDown() ? TileShape::Empty : owner_.selectedTileShape_);
        owner_.runAutoTile2D();
        return;
    }
    const auto maskBox = pieceRect_.withTrimmedTop(56).reduced(12, 8);
    if (maskBox.toFloat().contains(e.position)) {
        const float mw = static_cast<float>(maskBox.getWidth()) / 8.0f;
        const float mh = static_cast<float>(maskBox.getHeight()) / 8.0f;
        const int px = std::clamp(static_cast<int>((e.position.x - maskBox.getX()) / mw), 0, 7);
        const int py = std::clamp(static_cast<int>((e.position.y - maskBox.getY()) / mh), 0, 7);
        owner_.togglePieceMaskBit(px, py);
    }
}

void WorldLevelEditorDialog::Tab2DPanel::mouseDrag(const juce::MouseEvent& e)
{
    if (tileGridRect_.toFloat().contains(e.position)) {
        const float cw = static_cast<float>(tileGridRect_.getWidth()) / static_cast<float>(owner_.tilemap2D_.cols);
        const float ch = static_cast<float>(tileGridRect_.getHeight()) / static_cast<float>(owner_.tilemap2D_.rows);
        const uint32_t tx = static_cast<uint32_t>(std::clamp(static_cast<int>((e.position.x - tileGridRect_.getX()) / cw), 0, static_cast<int>(owner_.tilemap2D_.cols) - 1));
        const uint32_t ty = static_cast<uint32_t>(std::clamp(static_cast<int>((e.position.y - tileGridRect_.getY()) / ch), 0, static_cast<int>(owner_.tilemap2D_.rows) - 1));
        owner_.setTile2D(tx, ty, e.mods.isRightButtonDown() ? TileShape::Empty : owner_.selectedTileShape_);
    }
}

void WorldLevelEditorDialog::Tab2DPanel::paint(juce::Graphics& g)
{
    g.fillAll(juce::Colour(0xff0b1016));

    // Left TileShape palette (11 shapes)
    const auto palShapeRect = juce::Rectangle<int>(paletteRect_.getX(), paletteRect_.getY() + 148, paletteRect_.getWidth(), std::max(80, paletteRect_.getHeight() - 148));
    const float rh = static_cast<float>(palShapeRect.getHeight()) / 11.0f;
    for (int i = 0; i < 11; ++i) {
        const juce::Rectangle<float> r(static_cast<float>(palShapeRect.getX()), palShapeRect.getY() + i * rh, static_cast<float>(palShapeRect.getWidth()), rh - 2.0f);
        const bool sel = (static_cast<int>(owner_.selectedTileShape_) == i);
        g.setColour(sel ? juce::Colour(0xff14293d) : juce::Colour(0xff121923));
        g.fillRoundedRectangle(r, 4.0f);
        g.setColour(sel ? juce::Colour(theme::kAccentCyan) : juce::Colour(0xffe2e8f0));
        g.setFont(11.0f);
        g.drawText(kTileNames[i], r.reduced(6.0f, 0.0f), juce::Justification::centredLeft);
    }

    // Center Tilemap Grid
    const float cw = static_cast<float>(tileGridRect_.getWidth()) / static_cast<float>(owner_.tilemap2D_.cols);
    const float ch = static_cast<float>(tileGridRect_.getHeight()) / static_cast<float>(owner_.tilemap2D_.rows);
    for (uint32_t y = 0; y < owner_.tilemap2D_.rows; ++y) {
        for (uint32_t x = 0; x < owner_.tilemap2D_.cols; ++x) {
            const uint8_t s = owner_.tilemap2D_.cellAt(x, y);
            const juce::Rectangle<float> cr(tileGridRect_.getX() + x * cw, tileGridRect_.getY() + y * ch, cw - 1.0f, ch - 1.0f);
            g.setColour(s == 0u ? juce::Colour(0xff141c26) : (s == static_cast<uint8_t>(TileShape::Spike) ? juce::Colour(0xffef4444) : juce::Colour(0xff22d3ee)));
            g.fillRect(cr);
        }
    }

    // Right Top: Tileset Cutter overlay readout
    g.setColour(juce::Colour(0xff111824));
    g.fillRoundedRectangle(cutterRect_.toFloat(), 6.0f);
    g.setColour(juce::Colours::white);
    g.setFont(11.5f);
    g.drawText("Tileset Cutter (" + juce::String(owner_.slicedCount_) + " tiles)", cutterRect_.withHeight(20).reduced(8, 2), juce::Justification::centredLeft);
    const auto slicePreview = cutterRect_.withTrimmedTop(84).reduced(10, 6);
    g.setColour(juce::Colour(0xff090e14));
    g.fillRect(slicePreview);
    g.setColour(juce::Colour(0x8838bdf8));
    const int step = std::max(6, owner_.slicePx_ + owner_.spacingPx_);
    for (int sx = slicePreview.getX() + owner_.marginPx_; sx <= slicePreview.getRight(); sx += step)
        g.drawVerticalLine(sx, static_cast<float>(slicePreview.getY()), static_cast<float>(slicePreview.getBottom()));
    for (int sy = slicePreview.getY() + owner_.marginPx_; sy <= slicePreview.getBottom(); sy += step)
        g.drawHorizontalLine(sy, static_cast<float>(slicePreview.getX()), static_cast<float>(slicePreview.getRight()));

    // Right Bottom: Piece Editor 8x8 bitmask
    g.setColour(juce::Colour(0xff111824));
    g.fillRoundedRectangle(pieceRect_.toFloat(), 6.0f);
    g.setColour(juce::Colours::white);
    g.drawText("Piece Editor (8x8)", pieceRect_.withHeight(20).reduced(8, 2), juce::Justification::centredLeft);
    const auto maskBox = pieceRect_.withTrimmedTop(56).reduced(12, 8);
    const float mw = static_cast<float>(maskBox.getWidth()) / 8.0f;
    const float mh = static_cast<float>(maskBox.getHeight()) / 8.0f;
    for (int py = 0; py < 8; ++py) {
        for (int px = 0; px < 8; ++px) {
            const bool on = owner_.pieceMaskBit(px, py);
            g.setColour(on ? juce::Colour(theme::kAccentCyan) : juce::Colour(0xff1e293b));
            g.fillRect(maskBox.getX() + px * mw, maskBox.getY() + py * mh, mw - 1.5f, mh - 1.5f);
        }
    }
}

void WorldLevelEditorDialog::Tab2DPanel::resized()
{
    auto area = getLocalBounds();
    paletteRect_ = area.removeFromLeft(166);
    auto leftControls = paletteRect_.withHeight(142);
    levelBox_.setBounds(leftControls.removeFromTop(24)); leftControls.removeFromTop(4);
    layersSlider_.setBounds(leftControls.removeFromTop(22)); leftControls.removeFromTop(4);
    gravitySlider_.setBounds(leftControls.removeFromTop(22)); leftControls.removeFromTop(4);
    autoTileBtn_.setBounds(leftControls.removeFromTop(26)); leftControls.removeFromTop(4);
    applyBtn_.setBounds(leftControls.removeFromTop(28));

    area.removeFromLeft(8);
    auto rightCol = area.removeFromRight(246);
    area.removeFromRight(8);
    tileGridRect_ = area;

    cutterRect_ = rightCol.removeFromTop(rightCol.getHeight() / 2 - 4);
    auto cutCtl = cutterRect_.withTrimmedTop(22).reduced(8, 0);
    sliceBox_.setBounds(cutCtl.removeFromTop(22)); cutCtl.removeFromTop(2);
    marginSlider_.setBounds(cutCtl.removeFromTop(18));
    spacingSlider_.setBounds(cutCtl.removeFromTop(18));

    rightCol.removeFromTop(8);
    pieceRect_ = rightCol;
    auto pcCtl = pieceRect_.withTrimmedTop(22).reduced(8, 0);
    solidBtn_.setBounds(pcCtl.removeFromTop(16));
    hazardBtn_.setBounds(pcCtl.removeFromTop(16));
}

bool WorldLevelEditorDialog::Tab2DPanel::verifyLayout() const noexcept
{
    const juce::Rectangle<int> rects[] = {
        levelBox_.getBounds(), layersSlider_.getBounds(), gravitySlider_.getBounds(),
        autoTileBtn_.getBounds(), applyBtn_.getBounds(),
        sliceBox_.getBounds(), marginSlider_.getBounds(), spacingSlider_.getBounds(),
        solidBtn_.getBounds(), hazardBtn_.getBounds(), tileGridRect_
    };
    return rectsDisjointAndPositive(rects) && !cutterRect_.intersects(pieceRect_);
}

// =============================================================================
// TabSpritePanel (Persisted 16x16 / 32x32 Pixel Sprite Editor)
// =============================================================================
WorldLevelEditorDialog::TabSpritePanel::TabSpritePanel(WorldLevelEditorDialog& owner) : owner_(owner)
{
    static constexpr const char* kTmpl[] = {"Hero", "Knight", "Wizard", "Slime", "Robot", "Cat"};
    for (int i = 0; i < 6; ++i) templateBox_.addItem(kTmpl[i], i + 1);
    syncCombosFromEngine();
    templateBox_.onChange = [this]() { owner_.loadSpriteTemplate(templateBox_.getText().toStdString()); };
    addAndMakeVisible(templateBox_);

    gridBox_.addItem("16x16", 1);
    gridBox_.addItem("32x32", 2);
    gridBox_.setSelectedId(owner_.spriteEngine_.gridSize() == 32u ? 2 : 1, juce::dontSendNotification);
    gridBox_.onChange = [this]() {
        const uint32_t g = (gridBox_.getSelectedId() == 2) ? 32u : 16u;
        owner_.spriteEngine_.resize(g);
        owner_.spriteEngine_.loadTemplate(owner_.spriteEngine_.desc().templateKind);
        repaint();
    };
    addAndMakeVisible(gridBox_);

    for (int f = 0; f < 4; ++f) frameBox_.addItem("Frame " + juce::String(f + 1), f + 1);
    frameBox_.setSelectedId(owner_.currentSpriteFrame() + 1, juce::dontSendNotification);
    frameBox_.onChange = [this]() { owner_.selectSpriteFrame(frameBox_.getSelectedId() - 1); };
    addAndMakeVisible(frameBox_);

    pencilBtn_.onClick = [this]() { owner_.spriteTool_ = 0; repaint(); };
    eraserBtn_.onClick = [this]() { owner_.spriteTool_ = 1; repaint(); };
    fillBtn_.onClick   = [this]() { owner_.spriteTool_ = 2; repaint(); };
    mirrorBtn_.onClick = [this]() { owner_.spriteEngine_.mirrorHorizontal(); repaint(); };
    clearBtn_.onClick  = [this]() { owner_.spriteEngine_.clear(0u); repaint(); };
    addAndMakeVisible(pencilBtn_); addAndMakeVisible(eraserBtn_); addAndMakeVisible(fillBtn_);
    addAndMakeVisible(mirrorBtn_); addAndMakeVisible(clearBtn_);

    applyBtn_.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff103d52));
    applyBtn_.setColour(juce::TextButton::textColourOffId, juce::Colour(theme::kAccentCyan));
    applyBtn_.onClick = [this]() { owner_.applySprite(); };
    addAndMakeVisible(applyBtn_);
}

void WorldLevelEditorDialog::TabSpritePanel::syncCombosFromEngine()
{
    const auto& k = owner_.spriteEngine_.desc().templateKind;
    static constexpr const char* kTmpl[] = {"Hero", "Knight", "Wizard", "Slime", "Robot", "Cat"};
    for (int i = 0; i < 6; ++i)
        if (k == kTmpl[i]) templateBox_.setSelectedId(i + 1, juce::dontSendNotification);
    gridBox_.setSelectedId(owner_.spriteEngine_.gridSize() == 32u ? 2 : 1, juce::dontSendNotification);
    frameBox_.setSelectedId(owner_.currentSpriteFrame() + 1, juce::dontSendNotification);
}

void WorldLevelEditorDialog::TabSpritePanel::paintPixelAt(juce::Point<float> p, bool initialClick)
{
    if (paletteRect_.toFloat().contains(p)) {
        const int col = std::clamp(static_cast<int>((p.x - paletteRect_.getX()) / (paletteRect_.getWidth() / 4.0f)), 0, 3);
        const int row = std::clamp(static_cast<int>((p.y - paletteRect_.getY()) / (paletteRect_.getHeight() / 4.0f)), 0, 3);
        owner_.spriteBrushArgb_ = owner_.palette_[static_cast<size_t>(row * 4 + col)];
        repaint();
        return;
    }
    if (!canvasRect_.toFloat().contains(p)) return;
    const int gs = static_cast<int>(owner_.spriteEngine_.gridSize());
    const int px = std::clamp(static_cast<int>((p.x - canvasRect_.getX()) / (static_cast<float>(canvasRect_.getWidth()) / gs)), 0, gs - 1);
    const int py = std::clamp(static_cast<int>((p.y - canvasRect_.getY()) / (static_cast<float>(canvasRect_.getHeight()) / gs)), 0, gs - 1);
    if (owner_.spriteTool_ == 2 && initialClick) owner_.spriteEngine_.floodFill(px, py, owner_.spriteBrushArgb_);
    else if (owner_.spriteTool_ == 1) owner_.spriteEngine_.setPixel(px, py, 0u);
    else owner_.spriteEngine_.setPixel(px, py, owner_.spriteBrushArgb_);
    repaint();
}

void WorldLevelEditorDialog::TabSpritePanel::mouseDown(const juce::MouseEvent& e) { paintPixelAt(e.position, true); }
void WorldLevelEditorDialog::TabSpritePanel::mouseDrag(const juce::MouseEvent& e) { paintPixelAt(e.position, false); }

void WorldLevelEditorDialog::TabSpritePanel::paint(juce::Graphics& g)
{
    g.fillAll(juce::Colour(0xff0b1016));
    const int gs = static_cast<int>(owner_.spriteEngine_.gridSize());
    const float cw = static_cast<float>(canvasRect_.getWidth()) / static_cast<float>(gs);
    const float ch = static_cast<float>(canvasRect_.getHeight()) / static_cast<float>(gs);

    for (int y = 0; y < gs; ++y) {
        for (int x = 0; x < gs; ++x) {
            const bool chk = ((x + y) & 1) != 0;
            g.setColour(chk ? juce::Colour(0xff18202c) : juce::Colour(0xff131a24));
            g.fillRect(canvasRect_.getX() + x * cw, canvasRect_.getY() + y * ch, cw, ch);
            const uint32_t col = owner_.spriteEngine_.getPixel(x, y);
            if ((col >> 24u) != 0u) {
                g.setColour(juce::Colour(col));
                g.fillRect(canvasRect_.getX() + x * cw, canvasRect_.getY() + y * ch, cw - 0.5f, ch - 0.5f);
            }
        }
    }

    const float pw = paletteRect_.getWidth() / 4.0f, ph = paletteRect_.getHeight() / 4.0f;
    for (int i = 0; i < 16; ++i) {
        const juce::Rectangle<float> r(paletteRect_.getX() + (i % 4) * pw, paletteRect_.getY() + (i / 4) * ph, pw - 2.0f, ph - 2.0f);
        g.setColour(juce::Colour(owner_.palette_[static_cast<size_t>(i)]));
        g.fillRoundedRectangle(r, 3.0f);
        if (owner_.palette_[static_cast<size_t>(i)] == owner_.spriteBrushArgb_) {
            g.setColour(juce::Colours::white);
            g.drawRoundedRectangle(r, 3.0f, 1.8f);
        }
    }

    g.setColour(juce::Colour(0xff111824));
    g.fillRoundedRectangle(previewRect_.toFloat(), 6.0f);
    const float side = static_cast<float>(std::min(previewRect_.getWidth(), previewRect_.getHeight()) - 24);
    const float sc = side / static_cast<float>(gs);
    const float ox = previewRect_.getCentreX() - side * 0.5f;
    const float oy = previewRect_.getCentreY() - side * 0.5f;
    for (int y = 0; y < gs; ++y) {
        for (int x = 0; x < gs; ++x) {
            const uint32_t col = owner_.spriteEngine_.getPixel(x, y);
            if ((col >> 24u) == 0u) continue;
            g.setColour(juce::Colour(col));
            g.fillRect(ox + x * sc, oy + y * sc, sc + 0.5f, sc + 0.5f);
        }
    }
}

void WorldLevelEditorDialog::TabSpritePanel::resized()
{
    auto area = getLocalBounds();
    auto top = area.removeFromTop(28);
    templateBox_.setBounds(top.removeFromLeft(118)); top.removeFromLeft(5);
    gridBox_.setBounds(top.removeFromLeft(78)); top.removeFromLeft(5);
    frameBox_.setBounds(top.removeFromLeft(86)); top.removeFromLeft(5);
    applyBtn_.setBounds(top.removeFromRight(106)); top.removeFromRight(5);
    juce::TextButton* btns[] = {&pencilBtn_, &eraserBtn_, &fillBtn_, &mirrorBtn_, &clearBtn_};
    for (auto* b : btns) { b->setBounds(top.removeFromLeft(58)); top.removeFromLeft(4); }

    area.removeFromTop(8);
    auto rightCol = area.removeFromRight(200);
    area.removeFromRight(10);
    const int sq = std::min(area.getWidth(), area.getHeight());
    canvasRect_ = area.withSizeKeepingCentre(sq, sq);
    paletteRect_ = rightCol.removeFromTop(140);
    rightCol.removeFromTop(10);
    previewRect_ = rightCol;
}

bool WorldLevelEditorDialog::TabSpritePanel::verifyLayout() const noexcept
{
    const juce::Rectangle<int> rects[] = {
        templateBox_.getBounds(), gridBox_.getBounds(), frameBox_.getBounds(), pencilBtn_.getBounds(), eraserBtn_.getBounds(),
        fillBtn_.getBounds(), mirrorBtn_.getBounds(), clearBtn_.getBounds(), applyBtn_.getBounds(),
        canvasRect_, paletteRect_, previewRect_
    };
    return rectsDisjointAndPositive(rects);
}

} // namespace plugit::editor
