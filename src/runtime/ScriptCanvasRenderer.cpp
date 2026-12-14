#include "plugit/runtime/ScriptCanvasRenderer.h"
#include "plugit/runtime/MNodesWidgetPainters.h"
#include "plugit/runtime/SceneSoftwareRasterizer.h"
#include "plugit/core/scene/MeshGeometry.h"
#include <algorithm>
#include <cmath>
#include <mutex>
#include <unordered_map>
#include <vector>

namespace plugit::runtime {
namespace {

using namespace plugit::core::scene;

const MeshData& unitShapeMesh(const std::string& kind)
{
    static const MeshData kSphere = MeshGenerator::createParametric(Shape3DKind::Sphere, 1.0f, 18);
    static const MeshData kBox    = MeshGenerator::createParametric(Shape3DKind::Box, 1.0f, 4);
    static const MeshData kCone   = MeshGenerator::createParametric(Shape3DKind::Cone, 1.0f, 18);
    static const MeshData kTorus  = MeshGenerator::createParametric(Shape3DKind::Torus, 1.0f, 18);
    if (kind == "box") return kBox;
    if (kind == "cone") return kCone;
    if (kind == "torus") return kTorus;
    return kSphere;
}

uint64_t hashFrostedSource(const juce::Image& halfImg, uint64_t elId, int blurPx) noexcept
{
    uint64_t h = 14695981039346656037ull ^ (elId * 0x9e3779b97f4a7c15ull);
    h = (h ^ static_cast<uint64_t>(halfImg.getWidth())) * 1099511628211ull;
    h = (h ^ static_cast<uint64_t>(halfImg.getHeight())) * 1099511628211ull;
    h = (h ^ static_cast<uint64_t>(blurPx)) * 1099511628211ull;
    const juce::Image::BitmapData bd(halfImg, juce::Image::BitmapData::readOnly);
    const int stepX = std::max(1, halfImg.getWidth() / 8);
    const int stepY = std::max(1, halfImg.getHeight() / 8);
    for (int y = 0; y < halfImg.getHeight(); y += stepY) {
        const auto* line = bd.getLinePointer(y);
        for (int x = 0; x < halfImg.getWidth(); x += stepX) {
            const auto* px = reinterpret_cast<const juce::PixelARGB*>(line + x * bd.pixelStride);
            const uint32_t pix = (static_cast<uint32_t>(px->getAlpha()) << 24)
                               | (static_cast<uint32_t>(px->getRed()) << 16)
                               | (static_cast<uint32_t>(px->getGreen()) << 8)
                               | static_cast<uint32_t>(px->getBlue());
            h = (h ^ static_cast<uint64_t>(pix)) * 1099511628211ull;
        }
    }
    return h;
}

struct FrostedCacheSlot {
    uint64_t key = 0;
    juce::Image blurred;
};

juce::Image blurFrostedCropCached(const juce::Image& cropSrc, uint64_t elId, float blurRadius)
{
    const int halfW = std::max(2, cropSrc.getWidth() / 2);
    const int halfH = std::max(2, cropSrc.getHeight() / 2);
    const float effBlur = (blurRadius > 0.5f) ? blurRadius : 12.0f;
    const int blurPx = std::clamp(static_cast<int>(std::lround(effBlur * 0.5f)), 2, 20);

    juce::Image halfImg(juce::Image::ARGB, halfW, halfH, true, juce::SoftwareImageType());
    {
        juce::Graphics hg(halfImg);
        hg.setImageResamplingQuality(juce::Graphics::mediumResamplingQuality);
        hg.drawImage(cropSrc, halfImg.getBounds().toFloat(), juce::RectanglePlacement::stretchToFit, false);
    }

    const uint64_t key = hashFrostedSource(halfImg, elId, blurPx);
    static std::mutex cacheMutex;
    static std::vector<FrostedCacheSlot> cacheSlots;
    {
        std::lock_guard<std::mutex> lock(cacheMutex);
        for (const auto& s : cacheSlots) {
            if (s.key == key && s.blurred.isValid())
                return s.blurred;
        }
    }

    ScriptCanvasRenderer::applyFastGaussianBlur(halfImg, blurPx);

    {
        std::lock_guard<std::mutex> lock(cacheMutex);
        if (cacheSlots.size() >= 16)
            cacheSlots.erase(cacheSlots.begin());
        cacheSlots.push_back({key, halfImg});
    }
    return halfImg;
}

juce::Image lookupCachedScriptImage(const std::string& path)
{
    if (path.empty()) return {};
    static std::mutex m;
    static std::unordered_map<std::string, juce::Image> cache;
    std::lock_guard<std::mutex> lock(m);
    if (auto it = cache.find(path); it != cache.end())
        return it->second;
    const juce::File f(path);
    juce::Image img = f.existsAsFile() ? juce::ImageFileFormat::loadFrom(f) : juce::Image{};
    if (cache.size() > 64) cache.clear();
    cache[path] = img;
    return img;
}

void paintView3DElement(
    juce::Graphics& g,
    juce::Rectangle<float> rect,
    const ScriptElement& el,
    juce::Colour fillCol,
    juce::Colour,
    float alpha,
    bool gpuView3DActive)
{
    const bool hasGeo = std::any_of(el.scene3dPrims.begin(), el.scene3dPrims.end(), [](const auto& p) {
        return p.kind != "cam" && p.kind != "light";
    });
    if (gpuView3DActive && hasGeo) {
        // Interior is punched out by paintCanvas; keep crisp rounded bezel frame
        g.setColour(fillCol.withAlpha(0.60f * alpha));
        g.drawRoundedRectangle(rect, 6.0f, 1.3f);
        return;
    }

    g.setColour(juce::Colour(0xff0b1624).withMultipliedAlpha(alpha));
    g.fillRoundedRectangle(rect, 6.0f);

    const int pw = std::clamp(static_cast<int>(std::round(rect.getWidth())), 32, 640);
    const int ph = std::clamp(static_cast<int>(std::round(rect.getHeight())), 32, 480);
    const Scene3DRenderPacket pkt = ScriptCanvasRenderer::buildView3DPacket(el, pw, ph);

    g.saveState();
    g.reduceClipRegion(rect.reduced(2.0f).toNearestInt());
    if (!pkt.objects.empty()) {
        juce::Image rasterImg(juce::Image::ARGB, pkt.width, pkt.height, true, juce::SoftwareImageType());
        SceneSoftwareRasterizer::renderFrame(pkt, rasterImg);
        if (alpha < 0.999f)
            g.setOpacity(alpha);
        g.drawImage(rasterImg, rect);
    } else {
        g.setColour(fillCol.withAlpha(0.55f * alpha));
        g.setFont(11.0f);
        g.drawText("3D View (empty scene)", rect, juce::Justification::centred, true);
    }
    g.restoreState();

    g.setColour(fillCol.withAlpha(0.55f * alpha));
    g.drawRoundedRectangle(rect, 6.0f, 1.3f);
}

juce::Rectangle<float> mapElementBounds(
    const ScriptElement& el,
    float scaleX,
    float scaleY,
    juce::Point<float> origin) noexcept
{
    const float sc = std::max(0.05f, el.scale);
    if (std::abs(sc - 1.0f) < 1e-4f) {
        return {
            origin.x + el.x * scaleX,
            origin.y + el.y * scaleY,
            std::max(1.0f, el.w * scaleX),
            std::max(1.0f, el.h * scaleY)
        };
    }
    const float w = std::max(1.0f, el.w * sc * scaleX);
    const float h = std::max(1.0f, el.h * sc * scaleY);
    const float cx = origin.x + (el.x + el.w * 0.5f) * scaleX;
    const float cy = origin.y + (el.y + el.h * 0.5f) * scaleY;
    return {cx - w * 0.5f, cy - h * 0.5f, w, h};
}

void paintTilemapElement(
    juce::Graphics& g,
    juce::Rectangle<float> rect,
    const ScriptElement& el,
    juce::Colour fillCol,
    juce::Colour strokeCol)
{
    if (!el.tilemap || el.tilemap->cols == 0 || el.tilemap->rows == 0)
        return;

    const float cw = rect.getWidth() / static_cast<float>(el.tilemap->cols);
    const float ch = rect.getHeight() / static_cast<float>(el.tilemap->rows);

    for (uint32_t row = 0; row < el.tilemap->rows; ++row) {
        for (uint32_t col = 0; col < el.tilemap->cols; ++col) {
            const uint8_t raw = el.tilemap->cellAt(col, row);
            if (raw == static_cast<uint8_t>(TileShape::Empty))
                continue;
            const auto shape = static_cast<TileShape>(raw);
            const juce::Rectangle<float> cell(
                rect.getX() + static_cast<float>(col) * cw,
                rect.getY() + static_cast<float>(row) * ch,
                cw, ch);

            const uint8_t mask = (static_cast<size_t>(row) * el.tilemap->cols + col < el.tilemap->autoTileMasks.size())
                ? el.tilemap->autoTileMasks[static_cast<size_t>(row) * el.tilemap->cols + col] : 0u;

            g.setColour(fillCol);
            switch (shape) {
            case TileShape::Solid:
                g.fillRect(cell);
                // Auto-tile exposed edge highlight (top if no North neighbor, etc.)
                g.setColour(strokeCol.withAlpha(0.75f));
                if ((mask & 1u) == 0u) g.fillRect(cell.withHeight(std::max(1.5f, ch * 0.14f)));
                if ((mask & 4u) == 0u) g.fillRect(cell.withTop(cell.getBottom() - 1.5f));
                if ((mask & 8u) == 0u) g.fillRect(cell.withWidth(1.5f));
                if ((mask & 2u) == 0u) g.fillRect(cell.withLeft(cell.getRight() - 1.5f));
                break;
            case TileShape::HalfTop:
                g.fillRect(cell.withHeight(ch * 0.5f));
                break;
            case TileShape::HalfBottom:
                g.fillRect(cell.withTop(cell.getCentreY()));
                break;
            case TileShape::HalfLeft:
                g.fillRect(cell.withWidth(cw * 0.5f));
                break;
            case TileShape::HalfRight:
                g.fillRect(cell.withLeft(cell.getCentreX()));
                break;
            case TileShape::SlopeLeft: {
                juce::Path p;
                p.addTriangle(cell.getX(), cell.getY(), cell.getX(), cell.getBottom(), cell.getRight(), cell.getBottom());
                g.fillPath(p);
                break;
            }
            case TileShape::SlopeRight: {
                juce::Path p;
                p.addTriangle(cell.getRight(), cell.getY(), cell.getX(), cell.getBottom(), cell.getRight(), cell.getBottom());
                g.fillPath(p);
                break;
            }
            case TileShape::Platform:
                g.fillRoundedRectangle(cell.withHeight(std::max(3.0f, ch * 0.28f)), 2.0f);
                break;
            case TileShape::Spike: {
                juce::Path p;
                p.addTriangle(cell.getCentreX(), cell.getY() + 1.0f, cell.getX() + 1.0f, cell.getBottom(), cell.getRight() - 1.0f, cell.getBottom());
                g.setColour(juce::Colour(0xffef4444));
                g.fillPath(p);
                break;
            }
            case TileShape::Checker: {
                const bool alt = ((row + col) & 1u) != 0u;
                g.setColour(alt ? fillCol : fillCol.darker(0.35f));
                g.fillRect(cell);
                break;
            }
            case TileShape::Empty:
            default:
                break;
            }
        }
    }
}

void paintSingleElement(
    juce::Graphics& g,
    const ScriptCanvasState& canvas,
    const ScriptElement& el,
    float sx,
    float sy,
    juce::Point<float> origin,
    const core::VisualTelemetryFrame* tele,
    bool gpuView3DActive,
    const juce::Image* frostedBlurImg)
{
    const auto rect = mapElementBounds(el, sx, sy, origin);
    const float a = std::clamp(el.alpha, 0.0f, 1.0f);
    if (a <= 1.0e-3f)
        return;

    // Inherit Group reveal mask if element belongs to a Group parent
    float groupReveal = 1.0f;
    std::string groupDir = "left";
    juce::Rectangle<float> groupBounds;
    bool hasGroupMask = false;
    if (el.parentId != 0) {
        for (const auto& candidate : canvas.elements) {
            if (candidate.id == el.parentId && candidate.kind == ScriptElemKind::Group) {
                hasGroupMask = true;
                groupReveal = std::clamp(candidate.revealFrac, 0.0f, 1.0f);
                groupDir = candidate.revealFrom;
                groupBounds = mapElementBounds(candidate, sx, sy, origin);
                break;
            }
        }
    } else if (el.kind == ScriptElemKind::Group && el.revealFrac < 0.999f) {
        hasGroupMask = true;
        groupReveal = std::clamp(el.revealFrac, 0.0f, 1.0f);
        groupDir = el.revealFrom;
        groupBounds = rect;
    }

    g.saveState();
    if (hasGroupMask) {
        juce::Rectangle<float> clipR = groupBounds;
        if (groupDir == "right") clipR.removeFromLeft(groupBounds.getWidth() * (1.0f - groupReveal));
        else if (groupDir == "top") clipR.setHeight(groupBounds.getHeight() * groupReveal);
        else if (groupDir == "bottom") clipR.removeFromTop(groupBounds.getHeight() * (1.0f - groupReveal));
        else clipR.setWidth(groupBounds.getWidth() * groupReveal);
        g.reduceClipRegion(clipR.toNearestInt());
    }
    if (std::abs(el.rotationDeg) > 0.05f) {
        g.addTransform(juce::AffineTransform::rotation(
            el.rotationDeg * kDegToRad, rect.getCentreX(), rect.getCentreY()));
    }

    const juce::Colour fillCol = juce::Colour(el.fillArgb).withMultipliedAlpha(a);
    const juce::Colour strokeCol = juce::Colour(el.strokeArgb).withMultipliedAlpha(a);
    const bool hasGrad = (el.gradientEndArgb & 0xff000000u) != 0u;
    const juce::Colour gradEndCol = juce::Colour(el.gradientEndArgb).withMultipliedAlpha(a);
    auto applyFillStyle = [&]() {
        if (!hasGrad) {
            g.setColour(fillCol);
            return;
        }
        const auto c = rect.getCentre();
        if (el.radialGradient) {
            const float rad = std::max(4.0f, std::min(rect.getWidth(), rect.getHeight()) * 0.5f);
            juce::ColourGradient grad(fillCol, c.x, c.y, gradEndCol, c.x + rad, c.y + rad, true);
            g.setGradientFill(grad);
        } else {
            const float ang = el.gradientAngleDeg * kDegToRad;
            const float dx = std::cos(ang) * rect.getWidth() * 0.5f;
            const float dy = std::sin(ang) * rect.getHeight() * 0.5f;
            juce::ColourGradient grad(fillCol, c.x - dx, c.y - dy, gradEndCol, c.x + dx, c.y + dy, false);
            g.setGradientFill(grad);
        }
    };
    auto drawShapeGlow = [&](const juce::Path& path, bool isStroke) {
        if (el.glowRadius <= 0.5f) return;
        const int passes = 3;
        for (int p = passes; p >= 1; --p) {
            const float width = (el.glowRadius / static_cast<float>(passes)) * static_cast<float>(p) * 1.4f;
            g.setColour(fillCol.withAlpha(a * (0.20f / static_cast<float>(p))));
            g.strokePath(path, juce::PathStrokeType(std::max(1.5f, isStroke ? width : (width * 0.8f)),
                                                    juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }
    };

    switch (el.kind) {
    case ScriptElemKind::Group:
        break;
    case ScriptElemKind::Rect: {
        if (el.glowRadius > 0.5f) {
            juce::Path gp;
            gp.addRoundedRectangle(rect, std::max(0.0f, el.cornerRadius));
            drawShapeGlow(gp, false);
        }
        applyFillStyle();
        g.fillRoundedRectangle(rect, std::max(0.0f, el.cornerRadius));
        break;
    }
    case ScriptElemKind::Circle: {
        if (el.glowRadius > 0.5f) {
            juce::Path gp;
            gp.addEllipse(rect);
            drawShapeGlow(gp, false);
        }
        applyFillStyle();
        g.fillEllipse(rect);
        break;
    }
    case ScriptElemKind::Triangle: {
        juce::Path p;
        p.addTriangle(rect.getCentreX(), rect.getY(), rect.getX(), rect.getBottom(), rect.getRight(), rect.getBottom());
        drawShapeGlow(p, false);
        applyFillStyle();
        g.fillPath(p);
        break;
    }
    case ScriptElemKind::Star: {
        const int nPts = std::clamp(el.points, 3, 24);
        const float rx = rect.getWidth() * 0.5f, ry = rect.getHeight() * 0.5f;
        const auto c = rect.getCentre();
        juce::Path p;
        for (int i = 0; i < nPts * 2; ++i) {
            const float ang = static_cast<float>(i) * kPiF / static_cast<float>(nPts) - kPiF * 0.5f;
            const float sc = ((i & 1) == 0) ? 1.0f : 0.44f;
            const float px = c.x + std::cos(ang) * rx * sc;
            const float py = c.y + std::sin(ang) * ry * sc;
            if (i == 0) p.startNewSubPath(px, py);
            else p.lineTo(px, py);
        }
        p.closeSubPath();
        g.setColour(fillCol);
        g.fillPath(p);
        break;
    }
    case ScriptElemKind::Ngon: {
        const int nPts = std::clamp(el.points, 3, 24);
        const float rx = rect.getWidth() * 0.5f, ry = rect.getHeight() * 0.5f;
        const auto c = rect.getCentre();
        juce::Path p;
        for (int i = 0; i < nPts; ++i) {
            const float ang = static_cast<float>(i) * (2.0f * kPiF) / static_cast<float>(nPts) - kPiF * 0.5f;
            const float px = c.x + std::cos(ang) * rx;
            const float py = c.y + std::sin(ang) * ry;
            if (i == 0) p.startNewSubPath(px, py);
            else p.lineTo(px, py);
        }
        p.closeSubPath();
        g.setColour(fillCol);
        g.fillPath(p);
        break;
    }
    case ScriptElemKind::Polyline: {
        juce::Path p;
        if (!el.polyPts.empty()) {
            for (size_t i = 0; i < el.polyPts.size(); ++i) {
                const float px = origin.x + el.polyPts[i].x * sx;
                const float py = origin.y + el.polyPts[i].y * sy;
                if (i == 0) p.startNewSubPath(px, py);
                else p.lineTo(px, py);
            }
        } else {
            p.startNewSubPath(rect.getX(), rect.getBottom());
            p.lineTo(rect.getCentreX(), rect.getY());
            p.lineTo(rect.getRight(), rect.getBottom());
        }
        g.setColour(strokeCol);
        g.strokePath(p, juce::PathStrokeType(2.2f));
        break;
    }
    case ScriptElemKind::Text:
        g.setColour(fillCol);
        g.setFont(juce::FontOptions(std::clamp(rect.getHeight() * 0.6f, 10.0f, 40.0f), juce::Font::bold));
        g.drawText(el.text.empty() ? el.tag : el.text, rect, juce::Justification::centredLeft, true);
        break;
    case ScriptElemKind::Image: {
        const auto img = lookupCachedScriptImage(el.text);
        if (img.isValid()) {
            g.setOpacity(a);
            g.drawImage(img, rect, juce::RectanglePlacement::centred);
        } else {
            g.setColour(juce::Colour(0xff1e293b).withMultipliedAlpha(a));
            g.fillRoundedRectangle(rect, 4.0f);
            g.setColour(strokeCol.withAlpha(0.45f * a));
            g.drawRoundedRectangle(rect, 4.0f, 1.2f);
            g.drawLine(rect.getX() + 4.0f, rect.getY() + 4.0f, rect.getRight() - 4.0f, rect.getBottom() - 4.0f, 1.0f);
            if (!el.text.empty() || !el.tag.empty()) {
                g.setFont(10.0f);
                g.drawText(el.text.empty() ? el.tag : juce::File(el.text).getFileName(), rect.reduced(4.0f), juce::Justification::centred, true);
            }
        }
        break;
    }
    case ScriptElemKind::Meter: {
        const float lvl = std::clamp(tele ? std::max(el.value, 0.5f * (tele->rmsL + tele->rmsR)) : el.value, 0.0f, 1.0f);
        g.setColour(juce::Colour(0xff0f172a).withMultipliedAlpha(a));
        g.fillRoundedRectangle(rect, 3.0f);
        g.setColour(fillCol);
        if (rect.getWidth() >= rect.getHeight())
            g.fillRoundedRectangle(rect.withWidth(rect.getWidth() * lvl), 3.0f);
        else
            g.fillRoundedRectangle(rect.withTop(rect.getBottom() - rect.getHeight() * lvl), 3.0f);
        break;
    }
    case ScriptElemKind::Steps: {
        const int count = std::clamp(el.points, 2, 32);
        const float sw = rect.getWidth() / static_cast<float>(count);
        for (int i = 0; i < count; ++i) {
            const bool active = static_cast<float>(i) / static_cast<float>(count) <= el.value;
            g.setColour(active ? fillCol : juce::Colour(0xff1e293b).withMultipliedAlpha(a));
            g.fillRoundedRectangle(rect.getX() + static_cast<float>(i) * sw + 1.0f, rect.getY(),
                                   std::max(2.0f, sw - 2.0f), rect.getHeight(), 2.0f);
        }
        break;
    }
    case ScriptElemKind::Select:
        g.setColour(juce::Colour(0xff111c28).withMultipliedAlpha(a));
        g.fillRoundedRectangle(rect, 4.0f);
        g.setColour(fillCol);
        g.drawRoundedRectangle(rect, 4.0f, 1.3f);
        g.drawText(el.text.empty() ? el.tag : el.text, rect.reduced(6.0f, 0.0f), juce::Justification::centredLeft, true);
        break;
    case ScriptElemKind::Tilemap:
        paintTilemapElement(g, rect, el, fillCol, strokeCol);
        break;
    case ScriptElemKind::View3D:
        paintView3DElement(g, rect, el, fillCol, strokeCol, a, gpuView3DActive);
        break;
    case ScriptElemKind::Arc: {
        juce::Path arcP;
        const float rx = std::max(2.0f, rect.getWidth() * 0.5f);
        const float ry = std::max(2.0f, rect.getHeight() * 0.5f);
        arcP.addCentredArc(
            rect.getCentreX(), rect.getCentreY(), rx, ry, 0.0f,
            el.startAngleDeg * kDegToRad, el.endAngleDeg * kDegToRad, true);
        drawShapeGlow(arcP, true);
        g.setColour(fillCol);
        g.strokePath(arcP, juce::PathStrokeType(std::max(1.5f, el.cornerRadius), juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        break;
    }
    case ScriptElemKind::Polygon: {
        juce::Path polyP;
        if (!el.polyPts.empty()) {
            for (size_t i = 0; i < el.polyPts.size(); ++i) {
                const float px = origin.x + el.polyPts[i].x * sx;
                const float py = origin.y + el.polyPts[i].y * sy;
                if (i == 0) polyP.startNewSubPath(px, py);
                else polyP.lineTo(px, py);
            }
            polyP.closeSubPath();
        } else {
            polyP.addPolygon(rect.getCentre(), std::clamp(el.points, 3, 16), std::min(rect.getWidth(), rect.getHeight()) * 0.48f);
        }
        drawShapeGlow(polyP, false);
        applyFillStyle();
        g.fillPath(polyP);
        if ((el.strokeArgb & 0xff000000u) != 0u) {
            g.setColour(strokeCol);
            g.strokePath(polyP, juce::PathStrokeType(1.6f));
        }
        break;
    }
    case ScriptElemKind::Bezier: {
        juce::Path bp;
        const float x1 = (!el.polyPts.empty()) ? (origin.x + el.polyPts.front().x * sx) : rect.getX();
        const float y1 = (!el.polyPts.empty()) ? (origin.y + el.polyPts.front().y * sy) : rect.getBottom();
        const float x2 = (el.polyPts.size() >= 2) ? (origin.x + el.polyPts.back().x * sx) : rect.getRight();
        const float y2 = (el.polyPts.size() >= 2) ? (origin.y + el.polyPts.back().y * sy) : rect.getY();
        const float cx1 = origin.x + el.bezierCp1.x * sx;
        const float cy1 = origin.y + el.bezierCp1.y * sy;
        const float cx2 = origin.x + el.bezierCp2.x * sx;
        const float cy2 = origin.y + el.bezierCp2.y * sy;
        bp.startNewSubPath(x1, y1);
        bp.cubicTo(cx1, cy1, cx2, cy2, x2, y2);
        drawShapeGlow(bp, true);
        g.setColour(strokeCol.getAlpha() > 0 ? strokeCol : fillCol);
        g.strokePath(bp, juce::PathStrokeType(std::max(1.5f, el.cornerRadius), juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        break;
    }
    case ScriptElemKind::FrostedPanel: {
        const float rad = std::max(2.0f, el.cornerRadius);
        const float frostOpacity = std::clamp(0.16f + (el.blurRadius * 0.012f), 0.14f, 0.56f);
        g.setColour(juce::Colour(0x28080e18).withMultipliedAlpha(a));
        g.fillRoundedRectangle(rect.translated(0.0f, 3.0f), rad);
        if (frostedBlurImg != nullptr && frostedBlurImg->isValid()) {
            g.saveState();
            juce::Path clip;
            clip.addRoundedRectangle(rect, rad);
            g.reduceClipRegion(clip);
            g.setOpacity(a);
            g.setImageResamplingQuality(juce::Graphics::mediumResamplingQuality);
            g.drawImage(*frostedBlurImg, rect, juce::RectanglePlacement::stretchToFit, false);
            g.restoreState();
        }
        juce::ColourGradient frost(
            fillCol.withAlpha(frostOpacity * a), rect.getX(), rect.getY(),
            (hasGrad ? gradEndCol : fillCol.darker(0.35f)).withAlpha(frostOpacity * 0.85f * a), rect.getX(), rect.getBottom(), false);
        g.setGradientFill(frost);
        g.fillRoundedRectangle(rect, rad);
        // Translucent frosted grain highlight band at top edge
        g.setColour(juce::Colours::white.withAlpha(0.16f * a));
        g.fillRoundedRectangle(rect.withHeight(std::min(rect.getHeight() * 0.38f, 24.0f)).reduced(1.5f, 1.0f), rad);
        g.setColour(strokeCol.withAlpha(0.45f * a));
        g.drawRoundedRectangle(rect, rad, 1.1f);
        break;
    }
    case ScriptElemKind::Knob: {
        const float v = std::clamp(el.value, 0.0f, 1.0f);
        const bool hasLbl = !el.text.empty() || !el.tag.empty();
        const float dia = std::max(14.0f, std::min(rect.getWidth(), rect.getHeight() - (hasLbl ? 16.0f : 2.0f)));
        const auto dial = juce::Rectangle<float>(rect.getCentreX() - dia * 0.5f, rect.getY() + 1.0f, dia, dia);
        g.setColour(juce::Colour(0xff0f172a).withMultipliedAlpha(a));
        g.fillEllipse(dial);
        constexpr float kA0 = -2.35619f;
        constexpr float kA1 =  2.35619f;
        const float aVal = kA0 + v * (kA1 - kA0);
        juce::Path trk, arcP;
        trk.addCentredArc(dial.getCentreX(), dial.getCentreY(), dia * 0.44f, dia * 0.44f, 0.0f, kA0, kA1, true);
        arcP.addCentredArc(dial.getCentreX(), dial.getCentreY(), dia * 0.44f, dia * 0.44f, 0.0f, kA0, aVal, true);
        g.setColour(juce::Colour(0xff233144).withMultipliedAlpha(a));
        g.strokePath(trk, juce::PathStrokeType(2.5f));
        g.setColour(fillCol);
        g.strokePath(arcP, juce::PathStrokeType(2.8f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        g.setColour(strokeCol);
        g.drawLine(dial.getCentreX(), dial.getCentreY(),
                   dial.getCentreX() + std::sin(aVal) * (dia * 0.36f),
                   dial.getCentreY() - std::cos(aVal) * (dia * 0.36f), 2.0f);
        if (hasLbl) {
            g.setColour(strokeCol);
            g.setFont(10.5f);
            g.drawText(el.text.empty() ? el.tag : el.text, rect.withTop(dial.getBottom() + 1.0f), juce::Justification::centred, true);
        }
        break;
    }
    case ScriptElemKind::Slider: {
        const float v = std::clamp(el.value, 0.0f, 1.0f);
        g.setColour(juce::Colour(0xff0f172a).withMultipliedAlpha(a));
        g.fillRoundedRectangle(rect, 4.0f);
        const bool horiz = (rect.getWidth() >= rect.getHeight());
        g.setColour(fillCol);
        if (horiz) {
            const float fw = rect.getWidth() * v;
            g.fillRoundedRectangle(rect.withWidth(fw), 4.0f);
            g.setColour(strokeCol);
            g.fillRoundedRectangle(rect.getX() + fw - 3.0f, rect.getY() - 1.0f, 6.0f, rect.getHeight() + 2.0f, 2.0f);
        } else {
            const float fh = rect.getHeight() * v;
            g.fillRoundedRectangle(rect.withTop(rect.getBottom() - fh), 4.0f);
            g.setColour(strokeCol);
            g.fillRoundedRectangle(rect.getX() - 1.0f, rect.getBottom() - fh - 3.0f, rect.getWidth() + 2.0f, 6.0f, 2.0f);
        }
        if (!el.text.empty() || !el.tag.empty()) {
            g.setColour(strokeCol);
            g.setFont(10.0f);
            g.drawText(el.text.empty() ? el.tag : el.text, rect.reduced(4.0f, 0.0f), juce::Justification::centred, true);
        }
        break;
    }
    }
    g.restoreState();
}

} // namespace

void ScriptCanvasRenderer::applyFastGaussianBlur(juce::Image& img, int radiusPx) noexcept
{
    if (!img.isValid() || img.getFormat() != juce::Image::ARGB)
        return;
    const int w = img.getWidth();
    const int h = img.getHeight();
    const int r = std::clamp(radiusPx, 1, 24);
    if (w < 2 || h < 2)
        return;

    const int win = 2 * r + 1;
    std::vector<juce::PixelARGB> rowBuf(static_cast<size_t>(w));
    std::vector<juce::PixelARGB> colBuf(static_cast<size_t>(h));

    juce::Image::BitmapData bd(img, juce::Image::BitmapData::readWrite);
    for (int pass = 0; pass < 3; ++pass) {
        // Horizontal sliding box pass
        for (int y = 0; y < h; ++y) {
            auto* line = bd.getLinePointer(y);
            auto readX = [&](int x) noexcept {
                const int cx = std::clamp(x, 0, w - 1);
                return *reinterpret_cast<const juce::PixelARGB*>(line + cx * bd.pixelStride);
            };
            int sumA = 0, sumR = 0, sumG = 0, sumB = 0;
            for (int dx = -r; dx <= r; ++dx) {
                const auto p = readX(dx);
                sumA += p.getAlpha();
                sumR += p.getRed();
                sumG += p.getGreen();
                sumB += p.getBlue();
            }
            for (int x = 0; x < w; ++x) {
                rowBuf[static_cast<size_t>(x)].setARGB(
                    static_cast<uint8_t>((sumA + r) / win),
                    static_cast<uint8_t>((sumR + r) / win),
                    static_cast<uint8_t>((sumG + r) / win),
                    static_cast<uint8_t>((sumB + r) / win));
                const auto outP = readX(x - r);
                const auto inP  = readX(x + r + 1);
                sumA += static_cast<int>(inP.getAlpha()) - static_cast<int>(outP.getAlpha());
                sumR += static_cast<int>(inP.getRed())   - static_cast<int>(outP.getRed());
                sumG += static_cast<int>(inP.getGreen()) - static_cast<int>(outP.getGreen());
                sumB += static_cast<int>(inP.getBlue())  - static_cast<int>(outP.getBlue());
            }
            for (int x = 0; x < w; ++x)
                *reinterpret_cast<juce::PixelARGB*>(line + x * bd.pixelStride) = rowBuf[static_cast<size_t>(x)];
        }
        // Vertical sliding box pass
        for (int x = 0; x < w; ++x) {
            auto readY = [&](int y) noexcept {
                const int cy = std::clamp(y, 0, h - 1);
                return *reinterpret_cast<const juce::PixelARGB*>(bd.getLinePointer(cy) + x * bd.pixelStride);
            };
            int sumA = 0, sumR = 0, sumG = 0, sumB = 0;
            for (int dy = -r; dy <= r; ++dy) {
                const auto p = readY(dy);
                sumA += p.getAlpha();
                sumR += p.getRed();
                sumG += p.getGreen();
                sumB += p.getBlue();
            }
            for (int y = 0; y < h; ++y) {
                colBuf[static_cast<size_t>(y)].setARGB(
                    static_cast<uint8_t>((sumA + r) / win),
                    static_cast<uint8_t>((sumR + r) / win),
                    static_cast<uint8_t>((sumG + r) / win),
                    static_cast<uint8_t>((sumB + r) / win));
                const auto outP = readY(y - r);
                const auto inP  = readY(y + r + 1);
                sumA += static_cast<int>(inP.getAlpha()) - static_cast<int>(outP.getAlpha());
                sumR += static_cast<int>(inP.getRed())   - static_cast<int>(outP.getRed());
                sumG += static_cast<int>(inP.getGreen()) - static_cast<int>(outP.getGreen());
                sumB += static_cast<int>(inP.getBlue())  - static_cast<int>(outP.getBlue());
            }
            for (int y = 0; y < h; ++y)
                *reinterpret_cast<juce::PixelARGB*>(bd.getLinePointer(y) + x * bd.pixelStride) = colBuf[static_cast<size_t>(y)];
        }
    }
}

Scene3DRenderPacket ScriptCanvasRenderer::buildView3DPacket(
    const ScriptElement& el,
    int width,
    int height)
{
    Scene3DRenderPacket pkt;
    pkt.width = std::clamp(width, 16, 2048);
    pkt.height = std::clamp(height, 16, 2048);
    pkt.cameraEye = {0.0f, 1.6f, 4.5f};
    pkt.cameraTarget = {0.0f, 0.0f, 0.0f};
    pkt.cameraUp = {0.0f, 1.0f, 0.0f};
    pkt.fovDeg = 48.0f;

    bool hasCustomLight = false;
    for (const auto& p : el.scene3dPrims) {
        if (p.kind == "cam") {
            pkt.cameraEye = {p.x, p.y, p.z};
            pkt.fovDeg = std::clamp(p.r, 15.0f, 120.0f);
        } else if (p.kind == "light") {
            Light3DDesc l;
            l.kind = Light3DKind::Point;
            l.position = {p.x, p.y, p.z};
            l.direction = (Vec3{0.0f, 0.0f, 0.0f} - l.position).normalized();
            l.intensity = std::clamp(p.r, 0.1f, 20.0f);
            l.color = ColorRgba::fromArgb(p.colorArgb);
            pkt.lights.push_back(l);
            hasCustomLight = true;
        } else {
            Scene3DRenderObject obj;
            obj.mesh = &unitShapeMesh(p.kind);
            const float rad = std::max(0.05f, p.r);
            obj.model = Mat4::fromTrs({p.x, p.y, p.z}, {0.0f, 0.0f, 0.0f}, {rad, rad, rad});
            obj.material.albedo = ColorRgba::fromArgb(p.colorArgb);
            obj.material.metallic = std::clamp(p.metallic, 0.0f, 1.0f);
            obj.material.roughness = std::clamp(p.roughness, 0.04f, 1.0f);
            pkt.objects.push_back(obj);
        }
    }
    if (!hasCustomLight) {
        Light3DDesc defL;
        defL.kind = Light3DKind::Directional;
        defL.direction = Vec3{-0.45f, -0.75f, -0.45f}.normalized();
        defL.intensity = 2.6f;
        pkt.lights.push_back(defL);
    }
    return pkt;
}

void ScriptCanvasRenderer::paintCanvas(
    juce::Graphics& g,
    juce::Rectangle<float> bounds,
    const ScriptCanvasState& canvas,
    const core::VisualTelemetryFrame* tele,
    bool fillBackground,
    const juce::Image* backdropImage,
    bool gpuView3DActive,
    juce::Image* overlayCutoutTarget,
    juce::AffineTransform cutoutToOverlayPx)
{
    const float sx = bounds.getWidth() / std::max(16.0f, canvas.width);
    const float sy = bounds.getHeight() / std::max(16.0f, canvas.height);
    const auto origin = bounds.getTopLeft();

    const bool hasFrosted = std::any_of(canvas.elements.begin(), canvas.elements.end(), [](const ScriptElement& el) {
        return el.kind == ScriptElemKind::FrostedPanel && el.alpha > 1.0e-3f;
    });

    if (!hasFrosted) {
        if (fillBackground) {
            g.setColour(juce::Colour(canvas.bgArgb));
            g.fillRect(bounds);
        }
        if (canvas.elements.empty())
            return;

        for (const auto& el : canvas.elements) {
            paintSingleElement(g, canvas, el, sx, sy, origin, tele, gpuView3DActive, nullptr);
            if (gpuView3DActive && el.kind == ScriptElemKind::View3D && el.alpha > 1.0e-3f
                && overlayCutoutTarget != nullptr && overlayCutoutTarget->isValid())
            {
                const bool hasGeo = std::any_of(el.scene3dPrims.begin(), el.scene3dPrims.end(), [](const auto& p) {
                    return p.kind != "cam" && p.kind != "light";
                });
                if (hasGeo) {
                    const auto er = mapElementBounds(el, sx, sy, origin);
                    const float pxScale = std::max(0.5f, std::hypot(cutoutToOverlayPx.mat00, cutoutToOverlayPx.mat10));
                    MNodesWidgetPainters::punchRoundedRectCutout(
                        *overlayCutoutTarget, er.transformedBy(cutoutToOverlayPx), 6.0f * pxScale);
                }
            }
        }
        return;
    }

    // Offscreen SoftwareImageType scratch pass so FrostedPanel blurs real underlying canvas & backdrop pixels
    const int scratchW = std::clamp(static_cast<int>(std::lround(bounds.getWidth())), 2, 2048);
    const int scratchH = std::clamp(static_cast<int>(std::lround(bounds.getHeight())), 2, 2048);
    const float scSx = static_cast<float>(scratchW) / std::max(16.0f, canvas.width);
    const float scSy = static_cast<float>(scratchH) / std::max(16.0f, canvas.height);
    const juce::Point<float> scOrigin(0.0f, 0.0f);

    juce::Image scratch(juce::Image::ARGB, scratchW, scratchH, true, juce::SoftwareImageType());
    if (backdropImage != nullptr && backdropImage->isValid()) {
        juce::Graphics bgG(scratch);
        bgG.drawImage(*backdropImage, scratch.getBounds().toFloat(), juce::RectanglePlacement::stretchToFit, false);
    }
    if (fillBackground) {
        juce::Graphics fgG(scratch);
        fgG.setColour(juce::Colour(canvas.bgArgb));
        fgG.fillRect(scratch.getBounds());
    }

    std::vector<juce::Rectangle<float>> gpu3dCutoutRects;
    for (const auto& el : canvas.elements) {
        if (el.kind == ScriptElemKind::FrostedPanel && el.alpha > 1.0e-3f) {
            const auto scRect = mapElementBounds(el, scSx, scSy, scOrigin);
            const auto cropRect = scRect.toNearestInt().getIntersection(scratch.getBounds());
            juce::Image blurred;
            if (!cropRect.isEmpty()) {
                const juce::Image cropImg = scratch.getClippedImage(cropRect);
                blurred = blurFrostedCropCached(cropImg, el.id, el.blurRadius);
            }
            juce::Graphics eg(scratch);
            paintSingleElement(eg, canvas, el, scSx, scSy, scOrigin, tele, gpuView3DActive, blurred.isValid() ? &blurred : nullptr);
        } else {
            {
                juce::Graphics eg(scratch);
                paintSingleElement(eg, canvas, el, scSx, scSy, scOrigin, tele, gpuView3DActive, nullptr);
            }
            if (gpuView3DActive && el.kind == ScriptElemKind::View3D && el.alpha > 1.0e-3f) {
                const bool hasGeo = std::any_of(el.scene3dPrims.begin(), el.scene3dPrims.end(), [](const auto& p) {
                    return p.kind != "cam" && p.kind != "light";
                });
                if (hasGeo) {
                    MNodesWidgetPainters::punchRoundedRectCutout(scratch, mapElementBounds(el, scSx, scSy, scOrigin), 6.0f);
                    gpu3dCutoutRects.push_back(mapElementBounds(el, sx, sy, origin));
                }
            }
        }
    }

    g.drawImage(scratch, bounds, juce::RectanglePlacement::stretchToFit, false);

    if (overlayCutoutTarget != nullptr && overlayCutoutTarget->isValid()) {
        const float pxScale = std::max(0.5f, std::hypot(cutoutToOverlayPx.mat00, cutoutToOverlayPx.mat10));
        for (const auto& er : gpu3dCutoutRects) {
            MNodesWidgetPainters::punchRoundedRectCutout(
                *overlayCutoutTarget, er.transformedBy(cutoutToOverlayPx), 6.0f * pxScale);
        }
    }
}

uint64_t ScriptCanvasRenderer::hitTestElement(
    const ScriptCanvasState& canvas,
    juce::Point<float> localPt,
    juce::Rectangle<float> bounds) noexcept
{
    if (!bounds.contains(localPt) || canvas.elements.empty())
        return 0;

    const float sx = bounds.getWidth() / std::max(16.0f, canvas.width);
    const float sy = bounds.getHeight() / std::max(16.0f, canvas.height);
    const auto origin = bounds.getTopLeft();

    for (auto it = canvas.elements.rbegin(); it != canvas.elements.rend(); ++it) {
        if (it->kind == ScriptElemKind::Group || it->alpha <= 1.0e-3f)
            continue;
        const auto rect = mapElementBounds(*it, sx, sy, origin);
        juce::Point<float> testPt = localPt;
        if (std::abs(it->rotationDeg) > 0.05f) {
            const float rad = -it->rotationDeg * kDegToRad;
            const auto c = rect.getCentre();
            const float dx = localPt.x - c.x;
            const float dy = localPt.y - c.y;
            const float cs = std::cos(rad);
            const float sn = std::sin(rad);
            testPt = {c.x + dx * cs - dy * sn, c.y + dx * sn + dy * cs};
        }
        if (it->usePolarHitTest) {
            const auto c = rect.getCentre();
            const float dx = testPt.x - c.x;
            const float dy = testPt.y - c.y;
            const float dist = std::hypot(dx, dy);
            const float outerR = std::max(2.0f, std::min(rect.getWidth(), rect.getHeight()) * 0.5f);
            const float innerR = std::max(0.0f, it->innerRadius * std::min(sx, sy));
            if (dist < innerR || dist > outerR)
                continue;
            // Polar clock angle matching JUCE addCentredArc (0 deg = 12 o'clock, +CW)
            float deg = std::atan2(dx, -dy) * (180.0f / kPiF);
            float a0 = it->startAngleDeg;
            float a1 = it->endAngleDeg;
            while (a1 < a0) a1 += 360.0f;
            float dNorm = deg;
            while (dNorm < a0) dNorm += 360.0f;
            while (dNorm - 360.0f >= a0) dNorm -= 360.0f;
            if (dNorm >= a0 && dNorm <= a1)
                return it->id;
            continue;
        }
        if (rect.contains(testPt))
            return it->id;
    }
    return 0;
}

} // namespace plugit::runtime
