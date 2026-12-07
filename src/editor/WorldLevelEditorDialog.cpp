#include "WorldLevelEditorInternal.h"
#include "plugit/core/scene/SceneGraphTypes.h"
#include "plugit/core/scene/SceneMath.h"
#include "plugit/runtime/SceneSoftwareRasterizer.h"
#include <algorithm>
#include <cstdio>
#include <sstream>

namespace plugit::editor {

using namespace plugit::core::scene;

WorldLevelEditorDialog::WorldLevelEditorDialog(
    runtime::PlugitAudioProcessor& processor,
    uint64_t targetNodeId,
    int initialTab,
    std::function<void()> onApplied)
    : processor_(processor)
    , targetNodeId_(targetNodeId)
    , onApplied_(std::move(onApplied))
    , activeTab_(std::clamp(initialTab, 0, 2))
{
    tilemap2D_.resize(16, 12);
    for (uint32_t x = 0; x < 16; ++x) tilemap2D_.setCell(x, 11, TileShape::Solid);
    for (uint32_t x = 4; x < 9; ++x) tilemap2D_.setCell(x, 8, TileShape::Platform);
    tilemap2D_.setCell(10, 10, TileShape::Spike);
    tilemap2D_.recomputeAutoTiles();

    pieceMask_.fill(1u);

    spriteEngine_.resize(16);
    spriteEngine_.loadTemplate("Hero");
    for (auto& fr : spriteFrames_)
        fr = spriteEngine_.desc().pixelsArgb;
    palette_ = {
        0xff0f172au, 0xff1e293bu, 0xff475569u, 0xffcbd5e1u,
        0xffffffffu, 0xfff87171u, 0xfffb923cu, 0xfffacc15u,
        0xff4ade80u, 0xff22d3eeu, 0xff38bdf8u, 0xff6366f1u,
        0xffa855f7u, 0xffec4899u, 0xff92400eu, 0xff14532du
    };

    loadStarterMap3D(0);

    // Load initial state from target node if present
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        for (const auto& n : processor_.patchDocument().nodes()) {
            const bool isTarget = (n.id == targetNodeId_);
            if ((isTarget && n.typeId == "scene3d.world") || (targetNodeId_ == 0 && n.typeId == "scene3d.world")) {
                if (n.processor && !n.processor->getProgramSource().empty()) {
                    const std::string src(n.processor->getProgramSource());
                    std::istringstream iss(src);
                    std::vector<std::string> rows;
                    std::string line;
                    while (std::getline(iss, line)) {
                        if (!line.empty() && line.back() == '\r') line.pop_back();
                        if (!line.empty()) rows.push_back(line);
                    }
                    if (!rows.empty()) {
                        gridRows3D_ = static_cast<int>(std::clamp<size_t>(rows.size(), 8, 24));
                        gridCols3D_ = static_cast<int>(std::clamp<size_t>(rows.front().size(), 8, 24));
                        cells3D_.assign(static_cast<size_t>(gridCols3D_) * gridRows3D_, '.');
                        for (int r = 0; r < gridRows3D_ && r < static_cast<int>(rows.size()); ++r)
                            for (int c = 0; c < gridCols3D_ && c < static_cast<int>(rows[static_cast<size_t>(r)].size()); ++c)
                                cells3D_[static_cast<size_t>(r) * gridCols3D_ + c] = rows[static_cast<size_t>(r)][static_cast<size_t>(c)];
                    }
                }
            } else if ((isTarget && n.typeId == "scene2d.world") || (targetNodeId_ == 0 && n.typeId == "scene2d.world")) {
                if (auto it = n.params.find("level"); it != n.params.end()) activeLevel2D_ = static_cast<uint32_t>(std::clamp(static_cast<int>(it->second), 1, 8));
                if (auto it = n.params.find("gravity"); it != n.params.end()) gravity2D_ = it->second;
                std::string spec = (n.processor && !n.processor->getProgramSource().empty())
                    ? std::string(n.processor->getProgramSource())
                    : (n.state.is_object() && n.state.contains("tilemap") && n.state["tilemap"].is_string()
                        ? n.state["tilemap"].get<std::string>() : std::string{});
                if (!spec.empty()) {
                    const size_t pipePos = spec.find('|');
                    const std::string mainPart = (pipePos == std::string::npos) ? spec : spec.substr(0, pipePos);
                    const size_t c1 = mainPart.find(':');
                    const size_t c2 = (c1 != std::string::npos) ? mainPart.find(':', c1 + 1) : std::string::npos;
                    if (c1 != std::string::npos && c2 != std::string::npos) {
                        const uint32_t cols = static_cast<uint32_t>(std::clamp(std::atoi(mainPart.substr(0, c1).c_str()), 1, 64));
                        const uint32_t rows = static_cast<uint32_t>(std::clamp(std::atoi(mainPart.substr(c1 + 1, c2 - c1 - 1).c_str()), 1, 32));
                        tilemap2D_.resize(cols, rows);
                        std::string_view rest = std::string_view(mainPart).substr(c2 + 1);
                        uint32_t idx = 0;
                        while (!rest.empty() && idx < cols * rows) {
                            const size_t cm = rest.find(',');
                            const std::string_view tok = (cm == std::string_view::npos) ? rest : rest.substr(0, cm);
                            const int val = std::clamp(std::atoi(std::string(tok).c_str()), 0, 10);
                            tilemap2D_.setCell(idx % cols, idx / cols, static_cast<TileShape>(val));
                            ++idx;
                            if (cm == std::string_view::npos) break;
                            rest.remove_prefix(cm + 1);
                        }
                        tilemap2D_.recomputeAutoTiles();
                    }
                    if (pipePos != std::string::npos) {
                        const std::string_view bits = std::string_view(spec).substr(pipePos + 1);
                        for (size_t bi = 0; bi < 64u && bi < bits.size(); ++bi)
                            pieceMask_[bi] = (bits[bi] == '1') ? 1u : 0u;
                    }
                }
            } else if ((isTarget && n.typeId == "scene2d.sprite") || (targetNodeId_ == 0 && n.typeId == "scene2d.sprite")) {
                if (n.processor && !n.processor->getProgramSource().empty()) {
                    const std::string src(n.processor->getProgramSource());
                    const size_t c1 = src.find(':');
                    const size_t c2 = (c1 != std::string::npos) ? src.find(':', c1 + 1) : std::string::npos;
                    if (c1 != std::string::npos && c2 != std::string::npos) {
                        const uint32_t gs = (std::atoi(src.substr(0, c1).c_str()) >= 24) ? 32u : 16u;
                        spriteEngine_.resize(gs);
                        spriteEngine_.mutableDesc().templateKind = src.substr(c1 + 1, c2 - c1 - 1);
                        std::string_view rest = std::string_view(src).substr(c2 + 1);
                        if (rest.size() >= 3 && rest[0] == 'F' && rest[2] == ':')
                            rest.remove_prefix(3);

                        auto parseFrameHex = [&](std::string_view fView, std::vector<uint32_t>& dstPx) {
                            dstPx.assign(static_cast<size_t>(gs) * gs, 0u);
                            size_t pi = 0;
                            while (!fView.empty() && pi < dstPx.size()) {
                                const size_t cm = fView.find(',');
                                const std::string_view tok = (cm == std::string_view::npos) ? fView : fView.substr(0, cm);
                                dstPx[pi++] = static_cast<uint32_t>(std::strtoul(std::string(tok).c_str(), nullptr, 16));
                                if (cm == std::string_view::npos) break;
                                fView.remove_prefix(cm + 1);
                            }
                        };

                        size_t fi = 0;
                        while (!rest.empty() && fi < 4u) {
                            const size_t bar = rest.find('|');
                            const std::string_view fSlice = (bar == std::string_view::npos) ? rest : rest.substr(0, bar);
                            parseFrameHex(fSlice, spriteFrames_[fi]);
                            ++fi;
                            if (bar == std::string_view::npos) break;
                            rest.remove_prefix(bar + 1);
                        }
                        for (; fi < 4u; ++fi)
                            spriteFrames_[fi] = spriteFrames_[0];
                        spriteEngine_.mutableDesc().pixelsArgb = spriteFrames_[0];
                    }
                }
            }
        }
    }

    tab3DBtn_.onClick     = [this]() { selectTab(0); };
    tab2DBtn_.onClick     = [this]() { selectTab(1); };
    tabSpriteBtn_.onClick = [this]() { selectTab(2); };
    addAndMakeVisible(tab3DBtn_);
    addAndMakeVisible(tab2DBtn_);
    addAndMakeVisible(tabSpriteBtn_);

    panel3D_     = std::make_unique<Tab3DPanel>(*this);
    panel2D_     = std::make_unique<Tab2DPanel>(*this);
    panelSprite_ = std::make_unique<TabSpritePanel>(*this);
    addChildComponent(*panel3D_);
    addChildComponent(*panel2D_);
    addChildComponent(*panelSprite_);

    refresh3DPreview();
    recomputeTilesetSliceCount();
    selectTab(activeTab_);
    setSize(980, 650);
}

WorldLevelEditorDialog::~WorldLevelEditorDialog() = default;

void WorldLevelEditorDialog::launch(
    runtime::PlugitAudioProcessor& processor,
    uint64_t targetNodeId,
    int initialTab,
    juce::Component* relativeTo,
    std::function<void()> onApplied)
{
    juce::DialogWindow::LaunchOptions opts;
    opts.dialogTitle = "Game World, Tilemap, Cutter & Sprite Studio";
    opts.dialogBackgroundColour = juce::Colour(0xff0d131a);
    opts.content.setOwned(new WorldLevelEditorDialog(processor, targetNodeId, initialTab, std::move(onApplied)));
    opts.componentToCentreAround = relativeTo;
    opts.resizable = true;
    opts.useNativeTitleBar = true;
    opts.launchAsync();
}

void WorldLevelEditorDialog::selectTab(int tabIdx)
{
    activeTab_ = std::clamp(tabIdx, 0, 2);
    panel3D_->setVisible(activeTab_ == 0);
    panel2D_->setVisible(activeTab_ == 1);
    panelSprite_->setVisible(activeTab_ == 2);
    tab3DBtn_.setColour(juce::TextButton::buttonColourId, juce::Colour(activeTab_ == 0 ? 0xff163b52 : 0xff161f2c));
    tab2DBtn_.setColour(juce::TextButton::buttonColourId, juce::Colour(activeTab_ == 1 ? 0xff163b52 : 0xff161f2c));
    tabSpriteBtn_.setColour(juce::TextButton::buttonColourId, juce::Colour(activeTab_ == 2 ? 0xff163b52 : 0xff161f2c));
    resized();
    repaint();
}

void WorldLevelEditorDialog::loadStarterMap3D(int idx)
{
    gridCols3D_ = 16;
    gridRows3D_ = 12;
    cells3D_.assign(static_cast<size_t>(gridCols3D_) * gridRows3D_, '.');
    for (int x = 0; x < gridCols3D_; ++x) {
        setGlyph3D(x, 0, '#');
        setGlyph3D(x, gridRows3D_ - 1, '#');
    }
    for (int y = 0; y < gridRows3D_; ++y) {
        setGlyph3D(0, y, '#');
        setGlyph3D(gridCols3D_ - 1, y, '#');
    }
    setGlyph3D(2, 2, 'P');
    setGlyph3D(gridCols3D_ - 3, gridRows3D_ - 3, 'G');
    setGlyph3D(5, 3, 'C');
    setGlyph3D(10, 8, 'C');
    if (idx == 1) { // Maze
        for (int y = 2; y < 9; ++y) setGlyph3D(6, y, '#');
        for (int x = 6; x < 12; ++x) setGlyph3D(x, 5, '#');
        setGlyph3D(9, 3, 'V');
    } else if (idx == 2) { // Parkour
        setGlyph3D(4, 5, '='); setGlyph3D(7, 5, 'A'); setGlyph3D(10, 5, '~'); setGlyph3D(8, 7, 'S');
    } else if (idx == 3) { // Slopes & Ice
        setGlyph3D(4, 6, '/'); setGlyph3D(5, 6, '\\'); setGlyph3D(7, 6, 'I'); setGlyph3D(9, 6, '^'); setGlyph3D(11, 6, 'o');
    } else { // Arena
        setGlyph3D(8, 6, 'o'); setGlyph3D(12, 3, 'V'); setGlyph3D(7, 8, 'I');
    }
    refresh3DPreview();
    if (panel3D_) panel3D_->repaint();
}

void WorldLevelEditorDialog::setGlyph3D(int gx, int gy, char ch)
{
    if (gx < 0 || gx >= gridCols3D_ || gy < 0 || gy >= gridRows3D_) return;
    cells3D_[static_cast<size_t>(gy) * gridCols3D_ + gx] = ch;
}

void WorldLevelEditorDialog::setHeightBrush3D(int height1To9)
{
    const int h = std::clamp(height1To9, 1, 9);
    selectedGlyph_ = static_cast<char>('0' + h);
    tool3D_ = Tool3D::Brush;
    if (panel3D_) panel3D_->repaint();
}

std::string WorldLevelEditorDialog::asciiLayout3D() const
{
    std::string out;
    for (int y = 0; y < gridRows3D_; ++y) {
        for (int x = 0; x < gridCols3D_; ++x)
            out += cells3D_[static_cast<size_t>(y) * gridCols3D_ + x];
        out += '\n';
    }
    return out;
}

void WorldLevelEditorDialog::refresh3DPreview()
{
    World3DBlockMapDesc desc;
    desc.width = static_cast<uint32_t>(gridCols3D_);
    desc.depth = static_cast<uint32_t>(gridRows3D_);
    desc.asciiLayout = asciiLayout3D();
    const auto built = World3DGameSim::buildFromAscii(desc, 1.5f);

    runtime::Scene3DRenderPacket pkt;
    pkt.width = 220;
    pkt.height = 170;
    pkt.cameraTarget = {gridCols3D_ * 0.75f, 0.4f, gridRows3D_ * 0.75f};
    pkt.cameraEye = pkt.cameraTarget + Vec3{11.0f, 11.5f, 13.0f};
    PbrMaterialDesc mat = calibratedPbrPreset(PbrMaterialPreset::Concrete);
    mat.albedo = {0.35f, 0.52f, 0.72f, 1.0f};
    pkt.objects.push_back({&built.geometry, Mat4::identity(), mat, std::nullopt, false, false});

    Light3DDesc l;
    l.kind = Light3DKind::Directional;
    l.direction = {-0.4f, -0.8f, -0.35f};
    l.intensity = 2.6f;
    pkt.lights.push_back(l);

    if (!preview3DImg_.isValid())
        preview3DImg_ = juce::Image(juce::Image::ARGB, 220, 170, true);
    runtime::SceneSoftwareRasterizer::renderFrame(pkt, preview3DImg_);
}

void WorldLevelEditorDialog::apply3DWorld()
{
    const std::string layout = asciiLayout3D();
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        auto& doc = processor_.patchDocument();
        doc.commitHistoryCheckpoint("Edit 3D Block World");
        for (const auto& n : doc.nodes()) {
            if (n.typeId == "scene3d.world" && (targetNodeId_ == 0 || n.id == targetNodeId_)) {
                if (auto* mn = doc.findNode(n.id)) {
                    if (mn->processor) mn->processor->setProgramSource(layout);
                    mn->state["asciiLayout"] = layout;
                }
            }
        }
    }
    if (onApplied_) onApplied_();
}

void WorldLevelEditorDialog::setTile2D(uint32_t tx, uint32_t ty, TileShape shape)
{
    tilemap2D_.setCell(tx, ty, shape);
    if (panel2D_) panel2D_->repaint();
}

TileShape WorldLevelEditorDialog::tile2DAt(uint32_t tx, uint32_t ty) const noexcept
{
    return static_cast<TileShape>(tilemap2D_.cellAt(tx, ty));
}

void WorldLevelEditorDialog::runAutoTile2D()
{
    tilemap2D_.recomputeAutoTiles();
    if (panel2D_) panel2D_->repaint();
}

void WorldLevelEditorDialog::setTilesetCutParams(int slicePx, int marginPx, int spacingPx)
{
    slicePx_ = std::clamp(slicePx, 8, 64);
    marginPx_ = std::clamp(marginPx, 0, 16);
    spacingPx_ = std::clamp(spacingPx, 0, 16);
    recomputeTilesetSliceCount();
    if (panel2D_) panel2D_->repaint();
}

void WorldLevelEditorDialog::recomputeTilesetSliceCount()
{
    constexpr int kAtlasW = 128;
    constexpr int kAtlasH = 128;
    const int step = std::max(1, slicePx_ + spacingPx_);
    const int cols = std::max(1, (kAtlasW - marginPx_ * 2 + spacingPx_) / step);
    const int rows = std::max(1, (kAtlasH - marginPx_ * 2 + spacingPx_) / step);
    slicedCount_ = cols * rows;
}

void WorldLevelEditorDialog::togglePieceMaskBit(int px, int py)
{
    if (px < 0 || px >= 8 || py < 0 || py >= 8) return;
    auto& cell = pieceMask_[static_cast<size_t>(py) * 8 + px];
    cell = (cell == 0u) ? 1u : 0u;
    if (panel2D_) panel2D_->repaint();
}

bool WorldLevelEditorDialog::pieceMaskBit(int px, int py) const noexcept
{
    if (px < 0 || px >= 8 || py < 0 || py >= 8) return false;
    return pieceMask_[static_cast<size_t>(py) * 8 + px] != 0u;
}

void WorldLevelEditorDialog::apply2DWorld()
{
    std::ostringstream ts;
    ts << tilemap2D_.cols << ":" << tilemap2D_.rows << ":";
    const size_t total = static_cast<size_t>(tilemap2D_.cols) * tilemap2D_.rows;
    for (size_t i = 0; i < total; ++i) {
        if (i > 0) ts << ',';
        const uint8_t v = (i < tilemap2D_.cells.size()) ? tilemap2D_.cells[i] : 0u;
        ts << static_cast<int>(v);
    }
    ts << '|';
    for (size_t i = 0; i < pieceMask_.size(); ++i)
        ts << (pieceMask_[i] ? '1' : '0');
    const std::string tileSpec = ts.str();

    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        auto& doc = processor_.patchDocument();
        doc.commitHistoryCheckpoint("Edit 2D Tilemap & World");
        for (const auto& n : doc.nodes()) {
            if (n.typeId == "scene2d.world" && (targetNodeId_ == 0 || n.id == targetNodeId_)) {
                doc.setNodeParam(n.id, "level", static_cast<float>(activeLevel2D_), false);
                doc.setNodeParam(n.id, "gravity", gravity2D_, false);
                if (auto* mn = doc.findNode(n.id)) {
                    if (mn->processor) mn->processor->setProgramSource(tileSpec);
                    mn->state["tilemap"] = tileSpec;
                    mn->state["slicedTileCount"] = slicedCount_;
                }
            } else if (n.typeId == "scene2d.background") {
                doc.setNodeParam(n.id, "layers", static_cast<float>(parallaxLayers_), false);
            }
        }
    }
    if (onApplied_) onApplied_();
}

void WorldLevelEditorDialog::loadSpriteTemplate(const std::string& name)
{
    spriteEngine_.loadTemplate(name);
    spriteFrames_[static_cast<size_t>(currentSpriteFrame_)] = spriteEngine_.desc().pixelsArgb;
    if (panelSprite_) {
        panelSprite_->syncCombosFromEngine();
        panelSprite_->repaint();
    }
}

void WorldLevelEditorDialog::selectSpriteFrame(int frameIdx0To3)
{
    const int nextIdx = std::clamp(frameIdx0To3, 0, 3);
    spriteFrames_[static_cast<size_t>(currentSpriteFrame_)] = spriteEngine_.desc().pixelsArgb;
    currentSpriteFrame_ = nextIdx;
    auto& target = spriteFrames_[static_cast<size_t>(currentSpriteFrame_)];
    const size_t need = static_cast<size_t>(spriteEngine_.gridSize()) * spriteEngine_.gridSize();
    if (target.size() != need)
        target.assign(need, 0u);
    spriteEngine_.mutableDesc().pixelsArgb = target;
    if (panelSprite_) {
        panelSprite_->syncCombosFromEngine();
        panelSprite_->repaint();
    }
}

void WorldLevelEditorDialog::applySprite()
{
    spriteFrames_[static_cast<size_t>(currentSpriteFrame_)] = spriteEngine_.desc().pixelsArgb;
    const auto& d = spriteEngine_.desc();
    auto encodeFrame = [](const std::vector<uint32_t>& px) {
        std::string s;
        s.reserve(px.size() * 9u);
        char buf[12]{};
        for (size_t i = 0; i < px.size(); ++i) {
            if (i > 0) s += ',';
            std::snprintf(buf, sizeof(buf), "%08x", px[i]);
            s += buf;
        }
        return s;
    };

    std::string ser = std::to_string(d.gridSize) + ":" + (d.templateKind.empty() ? "Hero" : d.templateKind)
                    + ":F4:" + encodeFrame(spriteFrames_[0]) + "|" + encodeFrame(spriteFrames_[1])
                    + "|" + encodeFrame(spriteFrames_[2]) + "|" + encodeFrame(spriteFrames_[3]);

    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        auto& doc = processor_.patchDocument();
        doc.commitHistoryCheckpoint("Edit Pixel Sprite");
        for (const auto& n : doc.nodes()) {
            if (n.typeId == "scene2d.sprite" && (targetNodeId_ == 0 || n.id == targetNodeId_)) {
                if (auto* mn = doc.findNode(n.id)) {
                    if (mn->processor) mn->processor->setProgramSource(ser);
                    mn->state["code"] = ser;
                    mn->state["gridSize"] = d.gridSize;
                    mn->state["template"] = d.templateKind;
                }
            }
        }
    }
    if (onApplied_) onApplied_();
}

void WorldLevelEditorDialog::paint(juce::Graphics& g)
{
    g.fillAll(juce::Colour(0xff0d131a));
}

void WorldLevelEditorDialog::resized()
{
    auto area = getLocalBounds().reduced(10);
    auto topTabs = area.removeFromTop(30);
    const int tabW = std::min(190, (topTabs.getWidth() - 12) / 3);
    tab3DBtn_.setBounds(topTabs.removeFromLeft(tabW));
    topTabs.removeFromLeft(6);
    tab2DBtn_.setBounds(topTabs.removeFromLeft(tabW));
    topTabs.removeFromLeft(6);
    tabSpriteBtn_.setBounds(topTabs.removeFromLeft(tabW));
    area.removeFromTop(8);

    panel3D_->setBounds(area);
    panel2D_->setBounds(area);
    panelSprite_->setBounds(area);
}

bool WorldLevelEditorDialog::verifyNonOverlappingLayout() const noexcept
{
    const juce::Component* tabs[3] = {&tab3DBtn_, &tab2DBtn_, &tabSpriteBtn_};
    for (int i = 0; i < 3; ++i) {
        if (tabs[i]->getWidth() <= 0 || tabs[i]->getHeight() <= 0) return false;
        for (int j = i + 1; j < 3; ++j)
            if (tabs[i]->getBounds().intersects(tabs[j]->getBounds())) return false;
    }
    if (activeTab_ == 0) return panel3D_ && panel3D_->verifyLayout();
    if (activeTab_ == 1) return panel2D_ && panel2D_->verifyLayout();
    return panelSprite_ && panelSprite_->verifyLayout();
}

} // namespace plugit::editor
