#include "plugit/runtime/LiveScene2DRenderer.h"
#include "plugit/core/scene/SvgPathTessellator.h"
#include "plugit/nodes/SceneNodes.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <sstream>
#include <unordered_set>

namespace plugit::runtime {
namespace {

using namespace plugit::core::scene;

float getNodeParamOrDefault(const model::NodeModel& n, const char* id, float defVal) noexcept
{
    if (auto it = n.params.find(id); it != n.params.end())
        return it->second;
    if (n.processor) {
        for (const auto& pd : n.processor->getParameters()) {
            if (std::string_view(pd.id) == id) return pd.defaultValue;
        }
    }
    return defVal;
}

juce::Rectangle<float> resolve2DRect(const Scene2DNodeDesc& d, juce::Rectangle<float> bounds) noexcept
{
    float px = d.x, py = d.y, pw = d.w, ph = d.h;
    if (d.coordUnit == SceneCoordUnit::Percent) {
        px = bounds.getX() + d.x * bounds.getWidth();
        py = bounds.getY() + d.y * bounds.getHeight();
        pw = d.w * bounds.getWidth();
        ph = d.h * bounds.getHeight();
    } else {
        px = bounds.getX() + d.x;
        py = bounds.getY() + d.y;
    }
    return {px - pw * 0.5f, py - ph * 0.5f, std::max(2.0f, pw), std::max(2.0f, ph)};
}

std::vector<uint64_t> collectUpstreamObjectInputs(
    const model::PatchDocument& doc,
    uint64_t targetNodeId,
    int filterDstPort = -1)
{
    std::vector<uint64_t> srcNodes;
    for (const auto& c : doc.cables()) {
        if (c.dstNodeId != targetNodeId) continue;
        if (c.signalType != core::SignalType::SceneObject) continue;
        if (filterDstPort >= 0 && static_cast<int>(c.dstPort) != filterDstPort) continue;
        srcNodes.push_back(c.srcNodeId);
    }
    // Resolve wireless scene.receive <- scene.send bridges matching wire channel
    if (const auto* dstNode = doc.findNode(targetNodeId)) {
        if (dstNode->typeId == "scene.receive" || dstNode->typeId == "scene.sub_receive") {
            const float chan = getNodeParamOrDefault(*dstNode, "channel", 0.0f);
            for (const auto& n : doc.nodes()) {
                if (n.id == targetNodeId) continue;
                if (n.typeId == "scene.send" || n.typeId == "scene.sub_send") {
                    if (std::abs(getNodeParamOrDefault(n, "channel", 0.0f) - chan) < 0.25f) {
                        for (const auto& c : doc.cables()) {
                            if (c.dstNodeId == n.id && c.signalType == core::SignalType::SceneObject)
                                srcNodes.push_back(c.srcNodeId);
                        }
                    }
                }
            }
        }
    }
    return srcNodes;
}

std::string trimCopy(std::string_view sv)
{
    while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.front()))) sv.remove_prefix(1);
    while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.back()))) sv.remove_suffix(1);
    return std::string(sv);
}

} // namespace

void LiveScene2DRenderer::clearCaches()
{
    imageCache_.clear();
    groupTrailBuffers_.clear();
    lastControls_.clear();
}

juce::Image LiveScene2DRenderer::loadCachedImage(const std::string& path)
{
    if (path.empty()) return {};
    if (auto it = imageCache_.find(path); it != imageCache_.end())
        return it->second;
    juce::Image img;
    const juce::File f(path);
    if (f.existsAsFile())
        img = juce::ImageFileFormat::loadFrom(f);
    imageCache_.emplace(path, img);
    return img;
}

std::vector<LiveScene2DRenderer::GameMenuItem> LiveScene2DRenderer::parseGameMenuSpec(std::string_view spec)
{
    std::vector<GameMenuItem> items;
    if (spec.empty()) spec = "Resume|Restart|Music: 0 to 10 (8)|Difficulty: Easy / Normal / Hard|Back";

    std::string norm(spec);
    std::replace(norm.begin(), norm.end(), '\n', '|');
    std::replace(norm.begin(), norm.end(), ',', '|');
    std::istringstream iss(norm);
    std::string tok;
    while (std::getline(iss, tok, '|')) {
        tok = trimCopy(tok);
        if (tok.empty()) continue;

        GameMenuItem item;
        const size_t colon = tok.find(':');
        if (colon != std::string::npos) {
            item.label = trimCopy(std::string_view(tok).substr(0, colon));
            const std::string rhs = trimCopy(std::string_view(tok).substr(colon + 1));
            const size_t toPos = rhs.find(" to ");
            if (toPos != std::string::npos) {
                item.kind = GameMenuItem::Kind::Range;
                try {
                    item.minVal = std::stof(rhs.substr(0, toPos));
                    std::string rest = rhs.substr(toPos + 4);
                    const size_t par = rest.find('(');
                    if (par != std::string::npos) {
                        item.maxVal = std::stof(rest.substr(0, par));
                        item.currentVal = std::stof(rest.substr(par + 1));
                    } else {
                        item.maxVal = std::stof(rest);
                        item.currentVal = item.minVal;
                    }
                } catch (...) {
                    item.kind = GameMenuItem::Kind::Action;
                }
            } else if (rhs.find('/') != std::string::npos) {
                item.kind = GameMenuItem::Kind::Choice;
                std::istringstream cs(rhs);
                std::string ch;
                while (std::getline(cs, ch, '/')) {
                    ch = trimCopy(ch);
                    if (!ch.empty()) item.choices.push_back(std::move(ch));
                }
                if (item.choices.empty()) item.kind = GameMenuItem::Kind::Action;
            } else {
                item.label = tok;
            }
        } else {
            item.label = tok;
        }
        items.push_back(std::move(item));
    }
    return items;
}

bool LiveScene2DRenderer::has2DOrGameContent(const model::PatchDocument& doc, uint64_t rootNodeId) const noexcept
{
    std::unordered_set<uint64_t> visited;
    std::vector<uint64_t> stack = {rootNodeId};
    while (!stack.empty()) {
        const uint64_t id = stack.back();
        stack.pop_back();
        if (!visited.insert(id).second) continue;
        const auto* n = doc.findNode(id);
        if (n == nullptr) continue;
        if (const auto* sn = dynamic_cast<const nodes::SceneGraphNodeBase*>(n->processor.get())) {
            if (sn->asScene2DDesc() || sn->asSceneControlDesc() || sn->asWorld2D())
                return true;
        }
        for (uint64_t up : collectUpstreamObjectInputs(doc, id))
            stack.push_back(up);
    }
    return false;
}

void LiveScene2DRenderer::paintSubgraph(
    juce::Graphics& g,
    juce::Rectangle<float> bounds,
    const model::PatchDocument& doc,
    uint64_t rootNodeId,
    const core::VisualTelemetryFrame& tele,
    const SceneInputStateBank* inputBank,
    float animPhaseSec,
    bool skip2DWorldPlaceholder,
    int gameMenuSelectedRow,
    const std::vector<GameMenuItem>* gameMenuItemsOverride)
{
    lastControls_.clear();
    skip2DWorldPlaceholder_ = skip2DWorldPlaceholder;
    gameMenuSelectedRow_ = gameMenuSelectedRow;
    gameMenuItemsOverride_ = gameMenuItemsOverride;

    if (bounds.isEmpty()) return;
    const auto* root = doc.findNode(rootNodeId);
    if (root == nullptr) return;

    if (!skip2DWorldPlaceholder_) {
        if (const auto* sn = dynamic_cast<const nodes::SceneGraphNodeBase*>(root->processor.get())) {
            if (const auto* w2 = sn->asWorld2D()) {
                paintWorld2DNode(g, bounds, *w2, animPhaseSec);
            }
        }
    }

    const int portFilter = (root->typeId == "scene.root") ? 4 : -1;
    const auto topUps = collectUpstreamObjectInputs(doc, rootNodeId, portFilter);
    regularControlCount_ = 0;
    for (uint64_t up : topUps) {
        if (const auto* un = doc.findNode(up); un && !un->bypassed && un->processor) {
            if (const auto* sn = dynamic_cast<const nodes::SceneGraphNodeBase*>(un->processor.get())) {
                if (const auto* sc = sn->asSceneControlDesc()) {
                    if (sc->kind != SceneControlKind::GameMenu)
                        ++regularControlCount_;
                }
            }
        }
    }
    for (uint64_t up : topUps) {
        paintObjectNode(g, bounds, doc, up, tele, inputBank, animPhaseSec, 0);
    }
}

void LiveScene2DRenderer::paintWorld2DNode(
    juce::Graphics& g,
    juce::Rectangle<float> bounds,
    const World2DDesc& w2,
    float animPhaseSec)
{
    uint64_t h = (static_cast<uint64_t>(w2.widthTiles) << 16) ^ (static_cast<uint64_t>(w2.heightTiles) << 8) ^ w2.activeLevel;
    for (char c : w2.tilemapSerialized)
        h = (h * 1315423911ULL) ^ static_cast<uint64_t>(static_cast<unsigned char>(c));
    if (configuredWorldHash_ != h) {
        world2dSim_.configure(w2);
        if (!World2DSim::applySerializedTilemap(world2dSim_, w2.tilemapSerialized)) {
            for (uint32_t x = 4; x < std::min(w2.widthTiles, 10u); ++x)
                world2dSim_.setTile(x, w2.heightTiles > 6 ? w2.heightTiles - 5 : 2, 1);
            for (uint32_t x = 14; x < std::min(w2.widthTiles, 20u); ++x)
                world2dSim_.setTile(x, w2.heightTiles > 8 ? w2.heightTiles - 7 : 1, 1);
        }
        configuredWorldHash_ = h;
    }

    // 6-layer parallax hills backdrop
    g.setGradientFill(juce::ColourGradient(juce::Colour(0xff0b132b), bounds.getX(), bounds.getY(),
                                           juce::Colour(0xff1c2541), bounds.getX(), bounds.getBottom(), false));
    g.fillRect(bounds);

    const float camX = std::sin(animPhaseSec * 0.4f) * 3.0f;
    for (uint32_t layer = 0; layer < std::min(w2.parallaxLayers, 6u); ++layer) {
        const float off = world2dSim_.parallaxLayerOffset(layer, camX) * 14.0f;
        const float baseY = bounds.getBottom() - bounds.getHeight() * (0.22f + static_cast<float>(5 - layer) * 0.08f);
        const uint8_t shade = static_cast<uint8_t>(26 + layer * 14);
        g.setColour(juce::Colour::fromRGBA(shade, static_cast<uint8_t>(shade + 18), static_cast<uint8_t>(shade + 44), 165));
        juce::Path p;
        p.startNewSubPath(bounds.getX(), bounds.getBottom());
        for (int s = 0; s <= 12; ++s) {
            const float fx = bounds.getX() + (static_cast<float>(s) / 12.0f) * bounds.getWidth();
            const float fy = baseY - std::abs(std::sin((static_cast<float>(s) * 0.55f) + off * 0.05f + static_cast<float>(layer))) * (bounds.getHeight() * 0.14f);
            p.lineTo(fx, fy);
        }
        p.lineTo(bounds.getRight(), bounds.getBottom());
        p.closeSubPath();
        g.fillPath(p);
    }

    // Tiles + animated hero preview
    const float tw = bounds.getWidth() / static_cast<float>(std::max(1u, w2.widthTiles));
    const float th = bounds.getHeight() / static_cast<float>(std::max(1u, w2.heightTiles));
    for (uint32_t y = 0; y < w2.heightTiles; ++y) {
        for (uint32_t x = 0; x < w2.widthTiles; ++x) {
            if (!world2dSim_.isSolidTile(x, y)) continue;
            const juce::Rectangle<float> tr(bounds.getX() + static_cast<float>(x) * tw,
                                            bounds.getY() + static_cast<float>(y) * th, tw, th);
            g.setColour(juce::Colour(0xff334155));
            g.fillRect(tr);
            g.setColour(juce::Colour(0xff22c55e));
            g.fillRect(tr.getX(), tr.getY(), tw, std::max(2.0f, th * 0.22f));
        }
    }

    const float heroX = bounds.getX() + (3.5f + std::fmod(animPhaseSec * 1.2f, 4.0f)) * tw;
    const float heroY = bounds.getBottom() - 2.0f * th;
    g.setColour(juce::Colour(0xff38bdf8));
    g.fillRoundedRectangle(heroX, heroY, tw * 0.85f, th, 3.0f);
    g.setColour(juce::Colour(0xfffbbf24));
    g.fillEllipse(heroX + tw * 0.2f, heroY + th * 0.2f, tw * 0.2f, tw * 0.2f);
}

void LiveScene2DRenderer::paintControlNode(
    juce::Graphics& g,
    juce::Rectangle<float> bounds,
    const model::PatchDocument& doc,
    const model::NodeModel& node,
    const SceneControlDesc& ctrl,
    const core::VisualTelemetryFrame& tele,
    const SceneInputStateBank* inputBank,
    float animPhaseSec,
    int depth)
{
    const float val = getNodeParamOrDefault(node, "value", ctrl.value);
    const float valY = getNodeParamOrDefault(node, "valueY", ctrl.valueY);
    size_t ctrlIdx = 0;
    for (const auto& prev : lastControls_) {
        if (prev.kind != SceneControlKind::GameMenu)
            ++ctrlIdx;
    }
    const float cellW = std::clamp(bounds.getWidth() * 0.21f, 54.0f, 150.0f);
    const float cellH = std::clamp(bounds.getHeight() * 0.22f, 44.0f, 110.0f);
    const float gap = 10.0f;
    const size_t cols = static_cast<size_t>(std::max(1, static_cast<int>((bounds.getWidth() - 24.0f) / (cellW + gap))));
    const float autoX = bounds.getX() + 14.0f + static_cast<float>(ctrlIdx % cols) * (cellW + gap);
    const float autoY = bounds.getY() + 14.0f + static_cast<float>(ctrlIdx / cols) * (cellH + gap);

    juce::Rectangle<float> ctrlRect = (regularControlCount_ <= 1 && ctrl.kind != SceneControlKind::GameMenu)
        ? juce::Rectangle<float>(bounds.getCentreX() - cellW * 0.5f, bounds.getCentreY() - cellH * 0.5f, cellW, cellH)
        : juce::Rectangle<float>(autoX, autoY, cellW, cellH);
    if (node.state.is_object()) {
        const float px = node.state.value("posX", -1.0f);
        const float py = node.state.value("posY", -1.0f);
        const float pw = node.state.value("width", 0.0f);
        const float ph = node.state.value("height", 0.0f);
        if (px >= 0.0f && py >= 0.0f) {
            const float rw = (pw > 1.0f) ? pw : ((pw > 0.0f) ? pw * bounds.getWidth() : cellW);
            const float rh = (ph > 1.0f) ? ph : ((ph > 0.0f) ? ph * bounds.getHeight() : cellH);
            const float rx = (px <= 1.0f) ? (bounds.getX() + px * bounds.getWidth()) : (bounds.getX() + px);
            const float ry = (py <= 1.0f) ? (bounds.getY() + py * bounds.getHeight()) : (bounds.getY() + py);
            ctrlRect = juce::Rectangle<float>(rx, ry, rw, rh);
        }
    }
    const auto hitRect = (ctrl.kind == SceneControlKind::GameMenu)
        ? bounds.reduced(bounds.getWidth() * 0.22f, bounds.getHeight() * 0.16f)
        : ctrlRect;
    lastControls_.push_back(ControlHitRect{node.id, node.typeId, ctrl.kind, hitRect, ctrl.menuSpec});

    const auto bodySubs = collectUpstreamObjectInputs(doc, node.id, 0);
    const auto ptrSubs = collectUpstreamObjectInputs(doc, node.id, 1);
    const auto trackSubs = collectUpstreamObjectInputs(doc, node.id, 2);
    const auto fillSubs = collectUpstreamObjectInputs(doc, node.id, 3);
    const auto thumbSubs = collectUpstreamObjectInputs(doc, node.id, 4);
    const bool hasCustomParts = !bodySubs.empty() || !ptrSubs.empty() || !trackSubs.empty() || !fillSubs.empty() || !thumbSubs.empty();

    if (hasCustomParts) {
        for (uint64_t sid : bodySubs) paintObjectNode(g, ctrlRect, doc, sid, tele, inputBank, animPhaseSec, depth + 1);
        for (uint64_t sid : trackSubs) paintObjectNode(g, ctrlRect, doc, sid, tele, inputBank, animPhaseSec, depth + 1);
        if (!fillSubs.empty()) {
            g.saveState();
            g.reduceClipRegion(ctrlRect.withWidth(ctrlRect.getWidth() * std::clamp(val, 0.0f, 1.0f)).toNearestInt());
            for (uint64_t sid : fillSubs) paintObjectNode(g, ctrlRect, doc, sid, tele, inputBank, animPhaseSec, depth + 1);
            g.restoreState();
        }
        if (!ptrSubs.empty()) {
            g.saveState();
            const float ang = (-135.0f + val * 270.0f) * kDegToRad;
            g.addTransform(juce::AffineTransform::rotation(ang, ctrlRect.getCentreX(), ctrlRect.getCentreY()));
            for (uint64_t sid : ptrSubs) paintObjectNode(g, ctrlRect, doc, sid, tele, inputBank, animPhaseSec, depth + 1);
            g.restoreState();
        }
        if (!thumbSubs.empty()) {
            g.saveState();
            const float tx = (val - 0.5f) * (ctrlRect.getWidth() * 0.7f);
            g.addTransform(juce::AffineTransform::translation(tx, 0.0f));
            for (uint64_t sid : thumbSubs) paintObjectNode(g, ctrlRect, doc, sid, tele, inputBank, animPhaseSec, depth + 1);
            g.restoreState();
        }
        return;
    }

    if (ctrl.kind == SceneControlKind::GameMenu) {
        const auto& menuBox = hitRect;
        g.setColour(juce::Colour(0xba090d16));
        g.fillRoundedRectangle(bounds, 4.0f);
        g.setColour(juce::Colour(0xee161b26));
        g.fillRoundedRectangle(menuBox, 8.0f);
        g.setColour(juce::Colour(0xff22d3ee));
        g.drawRoundedRectangle(menuBox, 8.0f, 1.5f);

        const auto parsedItems = (gameMenuItemsOverride_ != nullptr && !gameMenuItemsOverride_->empty())
            ? *gameMenuItemsOverride_
            : parseGameMenuSpec(ctrl.menuSpec);
        const int selRow = parsedItems.empty()
            ? 0
            : std::clamp(gameMenuSelectedRow_, 0, static_cast<int>(parsedItems.size()) - 1);
        const float rowH = std::min(26.0f, (menuBox.getHeight() - 16.0f) / static_cast<float>(std::max<size_t>(1, parsedItems.size())));
        for (size_t i = 0; i < parsedItems.size(); ++i) {
            const auto& it = parsedItems[i];
            const juce::Rectangle<float> rr(menuBox.getX() + 10.0f, menuBox.getY() + 8.0f + static_cast<float>(i) * rowH,
                                            menuBox.getWidth() - 20.0f, rowH - 2.0f);
            if (static_cast<int>(i) == selRow) {
                g.setColour(juce::Colour(0x3322d3ee));
                g.fillRoundedRectangle(rr, 4.0f);
            }
            std::string txt = it.label;
            if (it.kind == GameMenuItem::Kind::Range) {
                txt += ": " + std::to_string(static_cast<int>(std::round(it.currentVal)));
            } else if (it.kind == GameMenuItem::Kind::Choice && !it.choices.empty()) {
                const int ci = std::clamp(static_cast<int>(std::lround(it.currentVal)), 0, static_cast<int>(it.choices.size()) - 1);
                txt += ": " + it.choices[static_cast<size_t>(ci)];
            }
            g.setColour(juce::Colours::white);
            g.setFont(11.5f);
            g.drawText(txt, rr.reduced(6.0f, 0.0f), juce::Justification::centredLeft, true);
        }
        return;
    }

    const juce::String caption = node.label.empty() ? juce::String("Control") : juce::String::fromUTF8(node.label.c_str());

    if (ctrl.kind == SceneControlKind::Knob) {
        const auto bodyArea = ctrlRect.withTrimmedBottom(14.0f);
        const float d = std::min(bodyArea.getWidth(), bodyArea.getHeight()) - 4.0f;
        const auto sq = bodyArea.withSizeKeepingCentre(std::max(16.0f, d), std::max(16.0f, d));
        g.setColour(juce::Colour(0xff1e293b));
        g.fillEllipse(sq);
        g.setColour(juce::Colour(0xff334155));
        g.drawEllipse(sq, 1.0f);
        juce::Path arc;
        arc.addCentredArc(sq.getCentreX(), sq.getCentreY(), sq.getWidth() * 0.44f, sq.getHeight() * 0.44f,
                          0.0f, -2.356f, -2.356f + val * 4.712f, true);
        g.setColour(juce::Colour(0xff22d3ee));
        g.strokePath(arc, juce::PathStrokeType(2.5f));
        const float ang = -2.356f + val * 4.712f;
        g.setColour(juce::Colours::white);
        g.drawLine(sq.getCentreX(), sq.getCentreY(),
                   sq.getCentreX() + std::sin(ang) * sq.getWidth() * 0.36f,
                   sq.getCentreY() - std::cos(ang) * sq.getHeight() * 0.36f, 1.6f);
        g.setColour(juce::Colour(0xffcbd5e1));
        g.setFont(10.0f);
        g.drawText(caption, ctrlRect.removeFromBottom(14.0f), juce::Justification::centred, true);
    } else if (ctrl.kind == SceneControlKind::Slider) {
        auto bodyArea = ctrlRect.withTrimmedBottom(14.0f);
        auto track = bodyArea.withSizeKeepingCentre(std::max(28.0f, bodyArea.getWidth() - 10.0f), 8.0f);
        g.setColour(juce::Colour(0xff1e293b));
        g.fillRoundedRectangle(track, 4.0f);
        g.setColour(juce::Colour(0xff22d3ee));
        const float fillW = std::max(4.0f, track.getWidth() * std::clamp(val, 0.0f, 1.0f));
        g.fillRoundedRectangle(track.withWidth(fillW), 4.0f);
        const float tx = track.getX() + track.getWidth() * std::clamp(val, 0.0f, 1.0f);
        g.setColour(juce::Colours::white);
        g.fillEllipse(tx - 5.5f, track.getCentreY() - 5.5f, 11.0f, 11.0f);
        g.setColour(juce::Colour(0xffcbd5e1));
        g.setFont(10.0f);
        g.drawText(caption, ctrlRect.removeFromBottom(14.0f), juce::Justification::centred, true);
    } else if (ctrl.kind == SceneControlKind::Toggle) {
        const bool on = (val >= 0.5f);
        auto bodyArea = ctrlRect.withTrimmedBottom(14.0f);
        const auto pill = bodyArea.withSizeKeepingCentre(44.0f, 22.0f);
        g.setColour(on ? juce::Colour(0xff10b981) : juce::Colour(0xff1e293b));
        g.fillRoundedRectangle(pill, 11.0f);
        g.setColour(on ? juce::Colour(0xff6ee7b7) : juce::Colour(0xff475569));
        g.drawRoundedRectangle(pill, 11.0f, 1.2f);
        const float thumbX = on ? (pill.getRight() - 19.0f) : (pill.getX() + 3.0f);
        g.setColour(juce::Colours::white);
        g.fillEllipse(thumbX, pill.getY() + 3.0f, 16.0f, 16.0f);
        g.setColour(juce::Colour(0xffcbd5e1));
        g.setFont(10.0f);
        g.drawText(caption, ctrlRect.removeFromBottom(14.0f), juce::Justification::centred, true);
    } else if (ctrl.kind == SceneControlKind::Button) {
        const bool active = (val >= 0.5f);
        const auto btnBox = ctrlRect.reduced(4.0f, 6.0f);
        g.setColour(active ? juce::Colour(0xff0ea5e9) : juce::Colour(0xff1e293b));
        g.fillRoundedRectangle(btnBox, 6.0f);
        g.setColour(juce::Colour(0xff38bdf8));
        g.drawRoundedRectangle(btnBox, 6.0f, 1.4f);
        g.setColour(juce::Colours::white);
        g.setFont(juce::FontOptions(11.0f, juce::Font::bold));
        g.drawText(caption, btnBox, juce::Justification::centred, true);
    } else if (ctrl.kind == SceneControlKind::Menu) {
        auto bodyArea = ctrlRect.withTrimmedBottom(14.0f);
        const auto box = bodyArea.withSizeKeepingCentre(std::max(40.0f, bodyArea.getWidth() - 6.0f), 24.0f);
        g.setColour(juce::Colour(0xff0f172a));
        g.fillRoundedRectangle(box, 5.0f);
        g.setColour(juce::Colour(0xff38bdf8));
        g.drawRoundedRectangle(box, 5.0f, 1.2f);
        std::vector<std::string> items;
        std::string cur;
        for (char ch : ctrl.menuSpec) {
            if (ch == '|') { if (!cur.empty()) items.push_back(cur); cur.clear(); }
            else cur.push_back(ch);
        }
        if (!cur.empty()) items.push_back(cur);
        std::string chosen = caption.toStdString();
        if (!items.empty()) {
            const size_t idx = static_cast<size_t>(std::clamp(static_cast<int>(std::round(val * static_cast<float>(items.size() - 1))), 0, static_cast<int>(items.size() - 1)));
            chosen = items[idx];
        }
        g.setColour(juce::Colours::white);
        g.setFont(10.5f);
        g.drawText(juce::String::fromUTF8(chosen.c_str()), box.reduced(6.0f, 0.0f).withTrimmedRight(12.0f), juce::Justification::centredLeft, true);
        g.drawText("v", box.reduced(4.0f, 0.0f), juce::Justification::centredRight);
        g.setColour(juce::Colour(0xffcbd5e1));
        g.setFont(9.5f);
        g.drawText(caption, ctrlRect.removeFromBottom(14.0f), juce::Justification::centred, true);
    } else if (ctrl.kind == SceneControlKind::XyPad) {
        const auto padBox = ctrlRect.withTrimmedBottom(14.0f);
        g.setColour(juce::Colour(0xff0f172a));
        g.fillRoundedRectangle(padBox, 6.0f);
        g.setColour(juce::Colour(0xff22d3ee));
        g.drawRoundedRectangle(padBox, 6.0f, 1.2f);
        g.setColour(juce::Colour(0x3322d3ee));
        g.drawLine(padBox.getCentreX(), padBox.getY(), padBox.getCentreX(), padBox.getBottom(), 0.8f);
        g.drawLine(padBox.getX(), padBox.getCentreY(), padBox.getRight(), padBox.getCentreY(), 0.8f);
        const float px = padBox.getX() + val * padBox.getWidth();
        const float py = padBox.getBottom() - valY * padBox.getHeight();
        g.setColour(juce::Colour(0xff22d3ee));
        g.fillEllipse(px - 5.0f, py - 5.0f, 10.0f, 10.0f);
        g.setColour(juce::Colour(0xffcbd5e1));
        g.setFont(10.0f);
        g.drawText(caption, ctrlRect.removeFromBottom(14.0f), juce::Justification::centred, true);
    }
}

void LiveScene2DRenderer::paintObjectNode(
    juce::Graphics& g,
    juce::Rectangle<float> bounds,
    const model::PatchDocument& doc,
    uint64_t nodeId,
    const core::VisualTelemetryFrame& tele,
    const SceneInputStateBank* inputBank,
    float animPhaseSec,
    int depth)
{
    if (depth > 16) return;
    const auto* node = doc.findNode(nodeId);
    if (node == nullptr || node->bypassed) return;

    const auto* sn = dynamic_cast<const nodes::SceneGraphNodeBase*>(node->processor.get());
    if (sn == nullptr) {
        for (uint64_t up : collectUpstreamObjectInputs(doc, nodeId))
            paintObjectNode(g, bounds, doc, up, tele, inputBank, animPhaseSec, depth + 1);
        return;
    }

    if (const auto* w2 = sn->asWorld2D()) {
        if (!skip2DWorldPlaceholder_)
            paintWorld2DNode(g, bounds, *w2, animPhaseSec);
        return;
    }

    if (const auto* ctrl = sn->asSceneControlDesc()) {
        paintControlNode(g, bounds, doc, *node, *ctrl, tele, inputBank, animPhaseSec, depth + 1);
        return;
    }

    const auto* d = sn->asScene2DDesc();
    if (d == nullptr) {
        for (uint64_t up : collectUpstreamObjectInputs(doc, nodeId))
            paintObjectNode(g, bounds, doc, up, tele, inputBank, animPhaseSec, depth + 1);
        return;
    }

    if (d->kind == Scene2DPrimKind::Group) {
        if (d->trailSeconds > 0.05f) {
            const int iw = std::clamp(static_cast<int>(bounds.getWidth()), 32, 640);
            const int ih = std::clamp(static_cast<int>(bounds.getHeight()), 32, 480);
            auto& buf = groupTrailBuffers_[nodeId];
            if (!buf.isValid() || buf.getWidth() != iw || buf.getHeight() != ih)
                buf = juce::Image(juce::Image::ARGB, iw, ih, true);
            const float fadeAlpha = std::clamp(1.0f / (std::max(0.2f, d->trailSeconds) * 20.0f), 0.02f, 0.35f);
            {
                juce::Graphics tg(buf);
                tg.setColour(juce::Colour::fromFloatRGBA(0.03f, 0.05f, 0.09f, fadeAlpha));
                tg.fillAll();
                for (uint64_t up : collectUpstreamObjectInputs(doc, nodeId))
                    paintObjectNode(tg, {0.0f, 0.0f, static_cast<float>(iw), static_cast<float>(ih)},
                                    doc, up, tele, inputBank, animPhaseSec, depth + 1);
            }
            g.drawImage(buf, bounds);
            return;
        }
        g.saveState();
        const float cx = bounds.getCentreX(), cy = bounds.getCentreY();
        if (std::abs(d->rotationDeg) > 0.01f)
            g.addTransform(juce::AffineTransform::rotation(d->rotationDeg * kDegToRad, cx, cy));
        for (uint64_t up : collectUpstreamObjectInputs(doc, nodeId))
            paintObjectNode(g, bounds, doc, up, tele, inputBank, animPhaseSec, depth + 1);
        g.restoreState();
        return;
    }

    const auto rect = resolve2DRect(*d, bounds);
    g.saveState();
    if (std::abs(d->rotationDeg) > 0.01f)
        g.addTransform(juce::AffineTransform::rotation(d->rotationDeg * kDegToRad, rect.getCentreX(), rect.getCentreY()));

    const juce::Colour fillCol(d->fillArgb);
    const juce::Colour strokeCol(d->strokeArgb);

    switch (d->kind) {
    case Scene2DPrimKind::Rect:
    case Scene2DPrimKind::ObjectJson:
        g.setColour(fillCol);
        g.fillRoundedRectangle(rect, d->cornerRadius);
        if (d->strokeWidth > 0.1f) {
            g.setColour(strokeCol);
            g.drawRoundedRectangle(rect, d->cornerRadius, d->strokeWidth);
        }
        break;
    case Scene2DPrimKind::Circle:
        g.setColour(fillCol);
        g.fillEllipse(rect);
        if (d->strokeWidth > 0.1f) {
            g.setColour(strokeCol);
            g.drawEllipse(rect, d->strokeWidth);
        }
        break;
    case Scene2DPrimKind::Line:
        g.setColour(strokeCol);
        g.drawLine(rect.getX(), rect.getY(), rect.getRight(), rect.getBottom(), std::max(1.0f, d->strokeWidth));
        break;
    case Scene2DPrimKind::Arc: {
        juce::Path p;
        p.addCentredArc(rect.getCentreX(), rect.getCentreY(), rect.getWidth() * 0.48f, rect.getHeight() * 0.48f,
                        0.0f, d->startAngleDeg * kDegToRad, d->endAngleDeg * kDegToRad, true);
        g.setColour(fillCol);
        g.strokePath(p, juce::PathStrokeType(std::max(2.0f, d->strokeWidth)));
        break;
    }
    case Scene2DPrimKind::Polygon: {
        const int sides = std::clamp(d->sides, 3, 24);
        const float cx = rect.getCentreX(), cy = rect.getCentreY();
        const float rOuter = std::min(rect.getWidth(), rect.getHeight()) * 0.48f;
        const float rInner = rOuter * std::clamp(d->innerRadiusRatio, 0.1f, 0.95f);
        const int verts = d->starMode ? (sides * 2) : sides;
        juce::Path p;
        for (int i = 0; i < verts; ++i) {
            const float rad = (d->starMode && (i & 1)) ? rInner : rOuter;
            const float ang = (static_cast<float>(i) / static_cast<float>(verts)) * 6.2831853f - 1.570796f;
            const float vx = cx + std::cos(ang) * rad;
            const float vy = cy + std::sin(ang) * rad;
            if (i == 0) p.startNewSubPath(vx, vy);
            else p.lineTo(vx, vy);
        }
        p.closeSubPath();
        g.setColour(fillCol);
        g.fillPath(p);
        if (d->strokeWidth > 0.1f) { g.setColour(strokeCol); g.strokePath(p, juce::PathStrokeType(d->strokeWidth)); }
        break;
    }
    case Scene2DPrimKind::PathSvg: {
        const std::string_view svgD = d->textOrSvgOrPath.empty()
            ? std::string_view("M 10 80 L 50 10 L 90 80 Z")
            : std::string_view(d->textOrSvgOrPath);
        const auto tess = SvgPathTessellator::tessellate(svgD, 0.75f);
        if (tess.valid) {
            const float bw = std::max(1.0f, tess.boundsMax.x - tess.boundsMin.x);
            const float bh = std::max(1.0f, tess.boundsMax.y - tess.boundsMin.y);
            const float sx = rect.getWidth() / bw;
            const float sy = rect.getHeight() / bh;
            juce::Path jp;
            for (const auto& sp : tess.subpaths) {
                for (size_t i = 0; i < sp.points.size(); ++i) {
                    const float vx = rect.getX() + (sp.points[i].x - tess.boundsMin.x) * sx;
                    const float vy = rect.getY() + (sp.points[i].y - tess.boundsMin.y) * sy;
                    if (i == 0) jp.startNewSubPath(vx, vy);
                    else jp.lineTo(vx, vy);
                }
                if (sp.closed) jp.closeSubPath();
            }
            g.setColour(fillCol);
            g.fillPath(jp);
            if (d->strokeWidth > 0.1f) { g.setColour(strokeCol); g.strokePath(jp, juce::PathStrokeType(d->strokeWidth)); }
        }
        break;
    }
    case Scene2DPrimKind::Text: {
        std::string txt = d->textOrSvgOrPath.empty() ? std::string("Plugit Scene") : d->textOrSvgOrPath;
        if (d->rtlLayout) {
            const juce::String u = juce::String::fromUTF8(txt.c_str());
            std::vector<juce::juce_wchar> cps;
            cps.reserve(static_cast<size_t>(u.length()));
            for (int ci = 0; ci < u.length(); ++ci)
                cps.push_back(u[ci]);
            juce::String rev;
            for (auto it = cps.rbegin(); it != cps.rend(); ++it)
                rev << juce::String::charToString(*it);
            txt = rev.toStdString();
        }
        g.setColour(fillCol);
        float fontSize = std::clamp(rect.getHeight() * 0.45f, 10.0f, 36.0f);
        if (d->maxTextWidth > 10.0f && static_cast<float>(txt.size()) * fontSize * 0.55f > d->maxTextWidth)
            fontSize *= (d->maxTextWidth / std::max(1.0f, static_cast<float>(txt.size()) * fontSize * 0.55f));
        g.setFont(juce::FontOptions(fontSize));
        g.drawText(txt, rect, juce::Justification::centred, true);
        break;
    }
    case Scene2DPrimKind::Wave: {
        g.setColour(juce::Colour(0x880a0f18));
        g.fillRoundedRectangle(rect, 4.0f);
        g.setColour(fillCol);
        if (d->waveSpectrumMode) {
            const int bands = std::clamp(d->spectrumBands, 8, 256);
            const float bw = rect.getWidth() / static_cast<float>(bands);
            for (int b = 0; b < bands; ++b) {
                const size_t binIdx = (static_cast<size_t>(b) * 63u) / static_cast<size_t>(std::max(1, bands - 1));
                const float amp = std::clamp(tele.spectrumBins[binIdx], 0.0f, 1.0f);
                const float bh = std::max(2.0f, amp * rect.getHeight() * 0.9f);
                if (d->waveStyle == 3 /*Mirror*/) {
                    g.fillRect(rect.getX() + static_cast<float>(b) * bw, rect.getCentreY() - bh * 0.5f,
                               std::max(1.0f, bw - 1.0f), bh);
                } else {
                    g.fillRect(rect.getX() + static_cast<float>(b) * bw, rect.getBottom() - bh,
                               std::max(1.0f, bw - 1.0f), bh);
                }
            }
        } else {
            juce::Path wp;
            for (size_t i = 0; i < 128; ++i) {
                const float px = rect.getX() + (static_cast<float>(i) / 127.0f) * rect.getWidth();
                const float py = rect.getCentreY() - std::clamp(tele.waveformSamples[i], -1.0f, 1.0f) * (rect.getHeight() * 0.44f);
                if (i == 0) wp.startNewSubPath(px, py);
                else wp.lineTo(px, py);
            }
            g.strokePath(wp, juce::PathStrokeType(std::max(1.4f, d->strokeWidth)));
        }
        break;
    }
    case Scene2DPrimKind::Image: {
        const auto img = loadCachedImage(d->textOrSvgOrPath);
        if (img.isValid()) {
            g.drawImage(img, rect, juce::RectanglePlacement::centred);
        } else {
            g.setColour(juce::Colour(0xff1e293b));
            g.fillRoundedRectangle(rect, 4.0f);
            g.setColour(fillCol);
            g.drawRoundedRectangle(rect, 4.0f, 1.0f);
            g.drawText("Image", rect, juce::Justification::centred);
        }
        break;
    }
    default:
        break;
    }

    g.restoreState();
    for (uint64_t up : collectUpstreamObjectInputs(doc, nodeId))
        paintObjectNode(g, bounds, doc, up, tele, inputBank, animPhaseSec, depth + 1);
}

static std::string formatHexColor(uint32_t argb)
{
    char buf[16]{};
    const uint32_t rgb = argb & 0x00ffffffu;
    std::snprintf(buf, sizeof(buf), "#%06x", rgb);
    return std::string(buf);
}

static std::string escapeJsString(std::string_view s)
{
    std::string out;
    out.reserve(s.size() + 4);
    for (char ch : s) {
        if (ch == '\\' || ch == '"') out.push_back('\\');
        if (ch == '\n') { out += "\\n"; continue; }
        if (ch == '\r') continue;
        out.push_back(ch);
    }
    return out;
}

std::string LiveScene2DRenderer::copySubtreeAsScript(const model::PatchDocument& doc, uint64_t rootNodeId)
{
    std::ostringstream js;
    js << "const c = scene(1);\n";
    std::unordered_set<uint64_t> visited;
    std::vector<uint64_t> stack = {rootNodeId};

    auto fmtCoord = [](float val, SceneCoordUnit unit) {
        std::ostringstream cs;
        if (unit == SceneCoordUnit::Percent)
            cs << "\"" << (val * 100.0f) << "%\"";
        else
            cs << val;
        return cs.str();
    };

    while (!stack.empty()) {
        const uint64_t id = stack.back();
        stack.pop_back();
        if (!visited.insert(id).second) continue;
        const auto* n = doc.findNode(id);
        if (n == nullptr) continue;

        if (id != rootNodeId) {
            const auto* sn = dynamic_cast<const nodes::SceneGraphNodeBase*>(n->processor.get());
            const auto* d2 = sn ? sn->asScene2DDesc() : nullptr;
            const auto* ctrl = sn ? sn->asSceneControlDesc() : nullptr;

            if (d2 != nullptr) {
                const std::string fillHex = formatHexColor(d2->fillArgb);
                const std::string strokeHex = formatHexColor(d2->strokeArgb);
                const std::string cx = fmtCoord(d2->x, d2->coordUnit);
                const std::string cy = fmtCoord(d2->y, d2->coordUnit);
                const std::string cw = fmtCoord(d2->w, d2->coordUnit);
                const std::string ch = fmtCoord(d2->h, d2->coordUnit);

                if (n->typeId == "scene.rect") {
                    js << "c.rect({ x: " << cx << ", y: " << cy << ", w: " << cw << ", h: " << ch
                       << ", fill: \"" << fillHex << "\", stroke: \"" << strokeHex
                       << "\", strokeWidth: " << d2->strokeWidth << ", rot: " << d2->rotationDeg << " });\n";
                } else if (n->typeId == "scene.circle") {
                    js << "c.circle({ x: " << cx << ", y: " << cy << ", r: " << (d2->w * 0.5f)
                       << ", fill: \"" << fillHex << "\", stroke: \"" << strokeHex << "\" });\n";
                } else if (n->typeId == "scene.line") {
                    js << "c.line({ x1: " << (d2->x - d2->w * 0.5f) << ", y1: " << (d2->y - d2->h * 0.5f)
                       << ", x2: " << (d2->x + d2->w * 0.5f) << ", y2: " << (d2->y + d2->h * 0.5f)
                       << ", stroke: \"" << strokeHex << "\", width: " << std::max(1.0f, d2->strokeWidth) << " });\n";
                } else if (n->typeId == "scene.arc") {
                    js << "c.arc({ x: " << cx << ", y: " << cy << ", r: " << (d2->w * 0.5f)
                       << ", start: " << d2->startAngleDeg << ", end: " << d2->endAngleDeg
                       << ", stroke: \"" << strokeHex << "\", width: " << std::max(1.0f, d2->strokeWidth) << " });\n";
                } else if (n->typeId == "scene.polygon") {
                    js << "c." << (d2->starMode ? "star" : "polygon") << "({ x: " << cx << ", y: " << cy
                       << ", r: " << (d2->w * 0.5f) << ", sides: " << d2->sides
                       << ", inner: " << d2->innerRadiusRatio << ", fill: \"" << fillHex << "\" });\n";
                } else if (n->typeId == "scene.path") {
                    const std::string pathData = d2->textOrSvgOrPath.empty() ? "M 10 80 L 50 10 L 90 80 Z" : escapeJsString(d2->textOrSvgOrPath);
                    js << "c.path({ d: \"" << pathData << "\", fill: \"" << fillHex << "\" });\n";
                } else if (n->typeId == "scene.text") {
                    const std::string txt = d2->textOrSvgOrPath.empty() ? "Plugit" : escapeJsString(d2->textOrSvgOrPath);
                    js << "c.text({ x: " << cx << ", y: " << cy << ", text: \"" << txt
                       << "\", size: " << std::clamp(d2->h * 45.0f, 12.0f, 36.0f) << ", fill: \"" << fillHex << "\" });\n";
                } else if (n->typeId == "scene.wave") {
                    const char* styleNames[4] = {"line", "fill", "bars", "mirror"};
                    js << "c.wave({ x: " << cx << ", y: " << cy << ", w: " << cw << ", h: " << ch
                       << ", shows: \"" << (d2->waveSpectrumMode ? "spectrum" : "waveform")
                       << "\", style: \"" << styleNames[std::clamp(d2->waveStyle, 0, 3)]
                       << "\", bands: " << d2->spectrumBands << " });\n";
                }
            } else if (ctrl != nullptr) {
                js << "// Control value=" << getNodeParamOrDefault(*n, "value", ctrl->value) << "\n";
            } else if (n->typeId == "scene3d.shape") {
                const char* sNames[7] = {"box", "sphere", "cylinder", "cone", "torus", "plane", "mirror"};
                const int sIdx = std::clamp(static_cast<int>(std::round(getNodeParamOrDefault(*n, "shape", 1.0f))), 0, 6);
                js << "const v = c.view3d({ w: \"100%\", h: \"100%\" }); v." << sNames[sIdx]
                   << "({ x: " << getNodeParamOrDefault(*n, "x", 0.0f)
                   << ", y: " << getNodeParamOrDefault(*n, "y", 0.0f)
                   << ", z: " << getNodeParamOrDefault(*n, "z", 0.0f)
                   << ", r: " << (0.5f * getNodeParamOrDefault(*n, "scale", 1.0f)) << " });\n";
            }
        }
        for (uint64_t up : collectUpstreamObjectInputs(doc, id))
            stack.push_back(up);
    }
    return js.str();
}

} // namespace plugit::runtime
