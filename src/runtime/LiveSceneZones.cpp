#include "plugit/runtime/LiveSceneZones.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cmath>
#include <sstream>

namespace plugit::runtime {
namespace {

using namespace plugit::core::scene;

constexpr float kTwoPiF = 6.28318530717958647692f;

float mapNormToPlain(float norm, float minV, float maxV, ZoneScaleMode scale, float step) noexcept
{
    const float t = std::clamp(norm, 0.0f, 1.0f);
    float val = minV;
    if (scale == ZoneScaleMode::Log && minV > 0.0f && maxV > minV) {
        val = minV * std::pow(maxV / minV, t);
    } else {
        val = minV + (maxV - minV) * t;
    }
    if (step > 1.0e-6f) {
        val = std::round((val - minV) / step) * step + minV;
        const float lo = std::min(minV, maxV), hi = std::max(minV, maxV);
        val = std::clamp(val, lo, hi);
    }
    return val;
}

float mapPlainToNorm(float plain, float minV, float maxV, ZoneScaleMode scale) noexcept
{
    const float lo = std::min(minV, maxV), hi = std::max(minV, maxV);
    const float clamped = std::clamp(plain, lo, hi);
    if (scale == ZoneScaleMode::Log && minV > 0.0f && maxV > minV) {
        return std::clamp(std::log(clamped / minV) / std::log(maxV / minV), 0.0f, 1.0f);
    }
    const float span = maxV - minV;
    if (std::abs(span) < 1.0e-6f) return 0.0f;
    return std::clamp((clamped - minV) / span, 0.0f, 1.0f);
}

ZoneType parseZoneTypeStr(std::string_view s) noexcept
{
    if (s == "knob") return ZoneType::Knob;
    if (s == "slider") return ZoneType::Slider;
    if (s == "button") return ZoneType::Button;
    if (s == "toggle") return ZoneType::Toggle;
    if (s == "radio") return ZoneType::Radio;
    if (s == "xy" || s == "XY") return ZoneType::XY;
    if (s == "rotate") return ZoneType::Rotate;
    if (s == "drag") return ZoneType::Drag;
    return ZoneType::Button;
}

const char* zoneTypeToStr(ZoneType t) noexcept
{
    switch (t) {
    case ZoneType::Knob:   return "knob";
    case ZoneType::Slider: return "slider";
    case ZoneType::Button: return "button";
    case ZoneType::Toggle: return "toggle";
    case ZoneType::Radio:  return "radio";
    case ZoneType::XY:     return "xy";
    case ZoneType::Rotate: return "rotate";
    case ZoneType::Drag:   return "drag";
    }
    return "button";
}

ZoneHitShape parseZoneShapeStr(std::string_view s) noexcept
{
    if (s == "circle") return ZoneHitShape::Circle;
    if (s == "ring") return ZoneHitShape::Ring;
    return ZoneHitShape::Rect;
}

const char* zoneShapeToStr(ZoneHitShape s) noexcept
{
    switch (s) {
    case ZoneHitShape::Circle: return "circle";
    case ZoneHitShape::Ring:   return "ring";
    case ZoneHitShape::Rect:   return "rect";
    }
    return "rect";
}

juce::Rectangle<float> toTopLeftRect(const SceneZoneRuntime& z, juce::Rectangle<float> bounds) noexcept
{
    const float px = bounds.getX() + z.x * bounds.getWidth();
    const float pw = z.w * bounds.getWidth();
    const float ph = z.h * bounds.getHeight();
    const float py = bounds.getBottom() - (z.y + z.h) * bounds.getHeight();
    return {px, py, std::max(4.0f, pw), std::max(4.0f, ph)};
}

} // namespace

float SceneZoneRuntime::plainValue() const noexcept
{
    return mapNormToPlain(normValue, minVal, maxVal, scale, step);
}

float SceneZoneRuntime::plainValueY() const noexcept
{
    return mapNormToPlain(normValueY, minValY, maxValY, scaleY, step);
}

void SceneZoneRuntime::setPlainValue(float plain) noexcept
{
    normValue = mapPlainToNorm(plain, minVal, maxVal, scale);
}

void SceneZoneRuntime::setPlainValueY(float plainY) noexcept
{
    normValueY = mapPlainToNorm(plainY, minValY, maxValY, scaleY);
}

bool SceneZoneRuntime::containsBottomLeftNorm(float nx, float ny) const noexcept
{
    if (w <= 1.0e-5f || h <= 1.0e-5f) return false;
    if (nx < x || nx > x + w || ny < y || ny > y + h) return false;
    if (shape == ZoneHitShape::Rect) return true;

    const float u = ((nx - x) / w) * 2.0f - 1.0f;
    const float v = ((ny - y) / h) * 2.0f - 1.0f;
    const float r = std::hypot(u, v);
    if (r > 1.0f) return false;
    if (shape == ZoneHitShape::Ring && r < std::clamp(innerRatio, 0.05f, 0.95f))
        return false; // Ring inner hole passes clicks through to underlying zones
    return true;
}

bool LiveSceneZones::parseZonesJson(std::string_view jsonText, std::string& outError)
{
    outError.clear();
    if (jsonText.empty()) {
        zones_.clear();
        return true;
    }

    nlohmann::json arr;
    try {
        arr = nlohmann::json::parse(jsonText);
    } catch (const std::exception& ex) {
        outError = std::string("Invalid Zones JSON: ") + ex.what();
        return false; // Preserve existing valid zones cleanly (5.78)
    }
    if (!arr.is_array()) {
        outError = "Zones JSON must be an array of zone objects.";
        return false;
    }

    int maxUsedId = 0;
    for (const auto& oz : zones_) maxUsedId = std::max(maxUsedId, oz.id);
    for (const auto& item : arr) {
        if (item.is_object() && item.contains("id") && item["id"].is_number_integer())
            maxUsedId = std::max(maxUsedId, item["id"].get<int>());
    }

    std::vector<SceneZoneRuntime> parsed;
    const size_t limit = std::min(arr.size(), kMaxZones);
    parsed.reserve(limit);

    for (size_t i = 0; i < limit; ++i) {
        const auto& item = arr[i];
        if (!item.is_object()) {
            outError = "Zone entry must be a JSON object.";
            return false;
        }
        SceneZoneRuntime z;
        z.id = item.value("id", 0);
        if (z.id <= 0) z.id = ++maxUsedId;
        z.name = item.value("name", "Zone " + std::to_string(i + 1));
        z.type = parseZoneTypeStr(item.value("type", std::string("button")));
        z.shape = parseZoneShapeStr(item.value("shape", std::string("rect")));
        z.x = item.value("x", 0.4f);
        z.y = item.value("y", 0.4f);
        z.w = item.value("w", 0.2f);
        z.h = item.value("h", 0.2f);
        z.minVal = item.value("min", 0.0f);
        z.maxVal = item.value("max", 1.0f);
        z.defaultVal = item.value("default", z.minVal);
        z.minValY = item.value("minY", z.minVal);
        z.maxValY = item.value("maxY", z.maxVal);
        z.defaultValY = item.value("defaultY", z.minValY);
        z.step = std::max(0.0f, item.value("step", 0.0f));
        z.sensitivity = std::max(0.05f, item.value("sensitivity", 1.0f));
        z.vertical = item.value("vertical", z.h >= z.w);
        z.group = item.value("group", std::string());
        z.glissandoGroup = item.contains("glissando")
            ? item.value("glissando", std::string())
            : item.value("glissandoGroup", std::string());
        z.innerRatio = std::clamp(
            item.contains("inner") ? item.value("inner", 0.6f) : item.value("innerRatio", 0.6f),
            0.05f, 0.95f);
        z.scale = (item.value("scale", std::string("linear")) == "log") ? ZoneScaleMode::Log : ZoneScaleMode::Linear;
        z.scaleY = (item.value("scaleY", std::string("linear")) == "log") ? ZoneScaleMode::Log : ZoneScaleMode::Linear;
        z.unit = item.value("unit", std::string());
        z.decimals = std::clamp(item.value("decimals", 2), 0, 6);
        z.tooltip = item.value("tooltip", std::string());

        z.setPlainValue(z.defaultVal);
        z.setPlainValueY(z.defaultValY);

        // Preserve stored runtime value if matching zone ID already existed
        for (const auto& prev : zones_) {
            if (prev.id == z.id) {
                z.normValue = prev.normValue;
                z.normValueY = prev.normValueY;
                z.pressed = prev.pressed;
                break;
            }
        }
        parsed.push_back(std::move(z));
    }

    zones_ = std::move(parsed);
    return true;
}

void LiveSceneZones::setFromZoneDescs(const std::vector<ZoneDesc>& descs)
{
    std::vector<SceneZoneRuntime> next;
    next.reserve(std::min(descs.size(), kMaxZones));
    for (size_t i = 0; i < descs.size() && i < kMaxZones; ++i) {
        const auto& d = descs[i];
        SceneZoneRuntime z;
        z.id = static_cast<int>(d.zoneIndex + 1);
        z.name = d.name;
        z.type = d.type;
        z.x = d.x;
        z.y = d.y;
        z.w = d.w;
        z.h = d.h;
        z.minVal = d.minValue;
        z.maxVal = d.maxValue;
        z.defaultVal = d.defaultValue;
        z.step = d.step;
        z.vertical = d.h >= d.w;
        z.setPlainValue(d.defaultValue);
        z.normValueY = std::clamp(d.positionY, 0.0f, 1.0f);
        for (const auto& prev : zones_) {
            if (prev.id == z.id) {
                z.normValue = prev.normValue;
                z.normValueY = prev.normValueY;
                break;
            }
        }
        next.push_back(std::move(z));
    }
    zones_ = std::move(next);
}

std::string LiveSceneZones::toJsonString() const
{
    nlohmann::json arr = nlohmann::json::array();
    for (const auto& z : zones_) {
        nlohmann::json o;
        o["id"] = z.id;
        o["name"] = z.name;
        o["type"] = zoneTypeToStr(z.type);
        o["shape"] = zoneShapeToStr(z.shape);
        o["x"] = z.x;
        o["y"] = z.y;
        o["w"] = z.w;
        o["h"] = z.h;
        o["min"] = z.minVal;
        o["max"] = z.maxVal;
        o["default"] = z.defaultVal;
        if (z.type == ZoneType::XY || z.type == ZoneType::Drag) {
            o["minY"] = z.minValY;
            o["maxY"] = z.maxValY;
            o["defaultY"] = z.defaultValY;
        }
        if (z.step > 0.0f) o["step"] = z.step;
        if (std::abs(z.sensitivity - 1.0f) > 1.0e-4f) o["sensitivity"] = z.sensitivity;
        if (z.type == ZoneType::Slider) o["vertical"] = z.vertical;
        if (!z.group.empty()) o["group"] = z.group;
        if (!z.glissandoGroup.empty()) o["glissando"] = z.glissandoGroup;
        if (z.shape == ZoneHitShape::Ring) o["inner"] = z.innerRatio;
        if (z.scale == ZoneScaleMode::Log) o["scale"] = "log";
        if (!z.unit.empty()) o["unit"] = z.unit;
        if (z.decimals != 2) o["decimals"] = z.decimals;
        if (!z.tooltip.empty()) o["tooltip"] = z.tooltip;
        arr.push_back(std::move(o));
    }
    return arr.dump(2);
}

bool LiveSceneZones::applySilentSet(std::string_view textOrJson)
{
    if (textOrJson.empty()) return false;
    bool appliedAny = false;

    // Try JSON object format first: {"Cutoff": 0.7, "Space": [0.3, 0.8]}
    auto trim = [](std::string_view s) {
        while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.remove_prefix(1);
        while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.remove_suffix(1);
        return s;
    };
    const std::string_view trimmed = trim(textOrJson);
    if (!trimmed.empty() && trimmed.front() == '{') {
        try {
            const auto j = nlohmann::json::parse(trimmed);
            if (j.is_object()) {
                for (auto& z : zones_) {
                    if (!j.contains(z.name)) continue;
                    const auto& val = j[z.name];
                    if (val.is_number()) {
                        z.setPlainValue(val.get<float>());
                        appliedAny = true;
                    } else if (val.is_array() && val.size() >= 2 && val[0].is_number() && val[1].is_number()) {
                        z.setPlainValue(val[0].get<float>());
                        z.setPlainValueY(val[1].get<float>());
                        appliedAny = true;
                    }
                }
                return appliedAny;
            }
        } catch (...) {
            return false;
        }
    }

    // Semicolon/newline text syntax: "Cutoff 0.7; Space 0.3 0.8"
    std::string normalized(trimmed);
    std::replace(normalized.begin(), normalized.end(), ';', '\n');
    std::istringstream iss(normalized);
    std::string line;
    while (std::getline(iss, line)) {
        std::istringstream ls(line);
        std::string name;
        float v0 = 0.0f;
        if (!(ls >> name >> v0)) continue;
        float v1 = 0.0f;
        const bool hasY = static_cast<bool>(ls >> v1);
        for (auto& z : zones_) {
            if (z.name == name) {
                z.setPlainValue(v0);
                if (hasY) z.setPlainValueY(v1);
                appliedAny = true;
            }
        }
    }
    return appliedAny;
}

void LiveSceneZones::selectZone(int idx) noexcept
{
    selectedZoneIndex_ = (idx >= 0 && idx < static_cast<int>(zones_.size())) ? idx : -1;
}

int LiveSceneZones::hitTestBottomLeftNorm(float nx, float ny) const noexcept
{
    for (int i = static_cast<int>(zones_.size()) - 1; i >= 0; --i) {
        if (zones_[static_cast<size_t>(i)].containsBottomLeftNorm(nx, ny))
            return i;
    }
    return -1;
}

float LiveSceneZones::quantizeNorm(const SceneZoneRuntime& z, float norm, bool isY) const noexcept
{
    const float lo = isY ? z.minValY : z.minVal;
    const float hi = isY ? z.maxValY : z.maxVal;
    const ZoneScaleMode sc = isY ? z.scaleY : z.scale;
    const float plain = mapNormToPlain(norm, lo, hi, sc, z.step);
    return mapPlainToNorm(plain, lo, hi, sc);
}

void LiveSceneZones::emitChange(int idx)
{
    if (idx < 0 || idx >= static_cast<int>(zones_.size())) return;
    if (onZoneEmitted)
        onZoneEmitted(idx, zones_[static_cast<size_t>(idx)]);
}

void LiveSceneZones::activateGlissandoAt(int targetIdx)
{
    if (targetIdx == activePlayIndex_) return;
    if (activePlayIndex_ >= 0 && activePlayIndex_ < static_cast<int>(zones_.size())) {
        const auto& prev = zones_[static_cast<size_t>(activePlayIndex_)];
        const bool shareGliss = !prev.glissandoGroup.empty()
            && targetIdx >= 0 && targetIdx < static_cast<int>(zones_.size())
            && prev.glissandoGroup == zones_[static_cast<size_t>(targetIdx)].glissandoGroup;
        if (!prev.glissandoGroup.empty() || shareGliss) {
            releasePressedButton(activePlayIndex_);
        }
    }
    if (targetIdx >= 0 && targetIdx < static_cast<int>(zones_.size())) {
        auto& next = zones_[static_cast<size_t>(targetIdx)];
        if (next.type == ZoneType::Button && !next.glissandoGroup.empty()) {
            activePlayIndex_ = targetIdx;
            next.pressed = true;
            next.normValue = 1.0f;
            emitChange(targetIdx);
        }
    } else {
        activePlayIndex_ = -1;
    }
}

void LiveSceneZones::releasePressedButton(int idx)
{
    if (idx < 0 || idx >= static_cast<int>(zones_.size())) return;
    auto& z = zones_[static_cast<size_t>(idx)];
    if (z.pressed) {
        z.pressed = false;
        if (z.type == ZoneType::Button) {
            z.normValue = 0.0f;
            emitChange(idx);
        }
    }
}

LiveSceneZones::EditHandle LiveSceneZones::hitEditHandle(
    const SceneZoneRuntime& z,
    juce::Point<float> localPt,
    juce::Rectangle<float> bounds) const noexcept
{
    const auto r = toTopLeftRect(z, bounds);
    constexpr float kTol = 7.0f;
    const bool nearL = std::abs(localPt.x - r.getX()) <= kTol;
    const bool nearR = std::abs(localPt.x - r.getRight()) <= kTol;
    const bool nearT = std::abs(localPt.y - r.getY()) <= kTol;
    const bool nearB = std::abs(localPt.y - r.getBottom()) <= kTol;
    const bool inX = localPt.x >= r.getX() - kTol && localPt.x <= r.getRight() + kTol;
    const bool inY = localPt.y >= r.getY() - kTol && localPt.y <= r.getBottom() + kTol;
    if (!inX || !inY) return EditHandle::None;
    if (nearT && nearL) return EditHandle::TL;
    if (nearT && nearR) return EditHandle::TR;
    if (nearB && nearL) return EditHandle::BL;
    if (nearB && nearR) return EditHandle::BR;
    if (nearL) return EditHandle::Left;
    if (nearR) return EditHandle::Right;
    if (nearT) return EditHandle::Top;
    if (nearB) return EditHandle::Bottom;
    if (r.contains(localPt)) return EditHandle::Move;
    return EditHandle::None;
}

bool LiveSceneZones::onMouseMove(juce::Point<float> localPt, juce::Rectangle<float> bounds)
{
    if (bounds.getWidth() <= 1.0f || bounds.getHeight() <= 1.0f) return false;
    const float nx = (localPt.x - bounds.getX()) / bounds.getWidth();
    const float ny = (bounds.getBottom() - localPt.y) / bounds.getHeight();
    const int hit = hitTestBottomLeftNorm(nx, ny);
    bool changed = false;
    for (int i = 0; i < static_cast<int>(zones_.size()); ++i) {
        const bool nextHov = (i == hit);
        if (zones_[static_cast<size_t>(i)].hovered != nextHov) {
            zones_[static_cast<size_t>(i)].hovered = nextHov;
            changed = true;
        }
    }
    return changed;
}

bool LiveSceneZones::onMouseDown(juce::Point<float> localPt, juce::Rectangle<float> bounds, bool rightClick)
{
    if (bounds.getWidth() <= 1.0f || bounds.getHeight() <= 1.0f) return false;
    const float nx = (localPt.x - bounds.getX()) / bounds.getWidth();
    const float ny = (bounds.getBottom() - localPt.y) / bounds.getHeight();

    if (editZonesMode_) {
        if (selectedZoneIndex_ >= 0 && selectedZoneIndex_ < static_cast<int>(zones_.size())) {
            const auto h = hitEditHandle(zones_[static_cast<size_t>(selectedZoneIndex_)], localPt, bounds);
            if (h != EditHandle::None) {
                activeEditHandle_ = h;
                dragStartLocal_ = localPt;
                dragStartZone_ = zones_[static_cast<size_t>(selectedZoneIndex_)];
                return true;
            }
        }
        const int hit = hitTestBottomLeftNorm(nx, ny);
        selectZone(hit);
        if (hit >= 0) {
            activeEditHandle_ = EditHandle::Move;
            dragStartLocal_ = localPt;
            dragStartZone_ = zones_[static_cast<size_t>(hit)];
            return true;
        }
        return false;
    }

    if (rightClick) return false;
    const int hit = hitTestBottomLeftNorm(nx, ny);
    if (hit < 0) return false;

    activePlayIndex_ = hit;
    dragStartLocal_ = localPt;
    auto& z = zones_[static_cast<size_t>(hit)];
    startValNorm_ = z.normValue;
    startValNormY_ = z.normValueY;
    z.pressed = true;

    const auto r = toTopLeftRect(z, bounds);
    startAngleRad_ = std::atan2(localPt.y - r.getCentreY(), localPt.x - r.getCentreX());

    switch (z.type) {
    case ZoneType::Button:
        z.normValue = 1.0f;
        emitChange(hit);
        break;
    case ZoneType::Toggle:
        z.normValue = (z.normValue >= 0.5f) ? 0.0f : 1.0f;
        emitChange(hit);
        break;
    case ZoneType::Radio:
        for (int j = 0; j < static_cast<int>(zones_.size()); ++j) {
            auto& peer = zones_[static_cast<size_t>(j)];
            if (j != hit && peer.type == ZoneType::Radio && peer.group == z.group) {
                if (peer.normValue > 0.0f) {
                    peer.normValue = 0.0f;
                    emitChange(j);
                }
            }
        }
        z.normValue = 1.0f;
        emitChange(hit);
        break;
    case ZoneType::Slider: {
        const float raw = z.vertical
            ? std::clamp((r.getBottom() - localPt.y) / std::max(1.0f, r.getHeight()), 0.0f, 1.0f)
            : std::clamp((localPt.x - r.getX()) / std::max(1.0f, r.getWidth()), 0.0f, 1.0f);
        z.normValue = quantizeNorm(z, raw, false);
        emitChange(hit);
        break;
    }
    case ZoneType::XY:
        z.normValue = quantizeNorm(z, std::clamp((localPt.x - r.getX()) / std::max(1.0f, r.getWidth()), 0.0f, 1.0f), false);
        z.normValueY = quantizeNorm(z, std::clamp((r.getBottom() - localPt.y) / std::max(1.0f, r.getHeight()), 0.0f, 1.0f), true);
        emitChange(hit);
        break;
    default:
        break;
    }
    return true;
}

bool LiveSceneZones::onMouseDrag(juce::Point<float> localPt, juce::Rectangle<float> bounds, bool shiftDown)
{
    if (editZonesMode_) {
        if (selectedZoneIndex_ < 0 || selectedZoneIndex_ >= static_cast<int>(zones_.size()) || activeEditHandle_ == EditHandle::None)
            return false;
        auto& z = zones_[static_cast<size_t>(selectedZoneIndex_)];
        const float dx = (localPt.x - dragStartLocal_.x) / std::max(1.0f, bounds.getWidth());
        const float dyBl = -(localPt.y - dragStartLocal_.y) / std::max(1.0f, bounds.getHeight());
        constexpr float kMinSize = 0.02f;

        z = dragStartZone_;
        if (activeEditHandle_ == EditHandle::Move) {
            z.x = std::clamp(dragStartZone_.x + dx, 0.0f, 1.0f - z.w);
            z.y = std::clamp(dragStartZone_.y + dyBl, 0.0f, 1.0f - z.h);
            return true;
        }
        if (activeEditHandle_ == EditHandle::Left || activeEditHandle_ == EditHandle::TL || activeEditHandle_ == EditHandle::BL) {
            const float newX = std::clamp(dragStartZone_.x + dx, 0.0f, dragStartZone_.x + dragStartZone_.w - kMinSize);
            z.w = (dragStartZone_.x + dragStartZone_.w) - newX;
            z.x = newX;
        }
        if (activeEditHandle_ == EditHandle::Right || activeEditHandle_ == EditHandle::TR || activeEditHandle_ == EditHandle::BR) {
            z.w = std::clamp(dragStartZone_.w + dx, kMinSize, 1.0f - dragStartZone_.x);
        }
        if (activeEditHandle_ == EditHandle::Bottom || activeEditHandle_ == EditHandle::BL || activeEditHandle_ == EditHandle::BR) {
            const float newY = std::clamp(dragStartZone_.y + dyBl, 0.0f, dragStartZone_.y + dragStartZone_.h - kMinSize);
            z.h = (dragStartZone_.y + dragStartZone_.h) - newY;
            z.y = newY;
        }
        if (activeEditHandle_ == EditHandle::Top || activeEditHandle_ == EditHandle::TL || activeEditHandle_ == EditHandle::TR) {
            z.h = std::clamp(dragStartZone_.h + dyBl, kMinSize, 1.0f - dragStartZone_.y);
        }
        if (shiftDown && dragStartZone_.h > 1.0e-4f) {
            const float aspect = dragStartZone_.w / dragStartZone_.h;
            z.h = std::clamp(z.w / std::max(0.05f, aspect), kMinSize, 1.0f - z.y);
        }
        return true;
    }

    const float nx = (localPt.x - bounds.getX()) / std::max(1.0f, bounds.getWidth());
    const float ny = (bounds.getBottom() - localPt.y) / std::max(1.0f, bounds.getHeight());

    // Momentary Glissando Group swipe across adjacent keys
    if (activePlayIndex_ >= 0 && activePlayIndex_ < static_cast<int>(zones_.size())) {
        const auto& cur = zones_[static_cast<size_t>(activePlayIndex_)];
        if (cur.type == ZoneType::Button && !cur.glissandoGroup.empty()) {
            const int hovIdx = hitTestBottomLeftNorm(nx, ny);
            activateGlissandoAt(hovIdx);
            return true;
        }
    }

    if (activePlayIndex_ < 0 || activePlayIndex_ >= static_cast<int>(zones_.size())) return false;
    auto& z = zones_[static_cast<size_t>(activePlayIndex_)];
    const auto r = toTopLeftRect(z, bounds);
    const float fine = shiftDown ? 0.2f : 1.0f; // Shift = 5x finer for Knob / Rotate / Drag

    switch (z.type) {
    case ZoneType::Knob: {
        const float dy = dragStartLocal_.y - localPt.y; // Up increases
        const float next = std::clamp(startValNorm_ + (dy / 200.0f) * z.sensitivity * fine, 0.0f, 1.0f);
        z.normValue = quantizeNorm(z, next, false);
        emitChange(activePlayIndex_);
        return true;
    }
    case ZoneType::Slider: {
        const float raw = z.vertical
            ? std::clamp((r.getBottom() - localPt.y) / std::max(1.0f, r.getHeight()), 0.0f, 1.0f)
            : std::clamp((localPt.x - r.getX()) / std::max(1.0f, r.getWidth()), 0.0f, 1.0f);
        z.normValue = quantizeNorm(z, raw, false);
        emitChange(activePlayIndex_);
        return true;
    }
    case ZoneType::XY: {
        const float rx = std::clamp((localPt.x - r.getX()) / std::max(1.0f, r.getWidth()), 0.0f, 1.0f);
        const float ry = std::clamp((r.getBottom() - localPt.y) / std::max(1.0f, r.getHeight()), 0.0f, 1.0f);
        z.normValue = quantizeNorm(z, rx, false);
        z.normValueY = quantizeNorm(z, ry, true);
        emitChange(activePlayIndex_);
        return true;
    }
    case ZoneType::Rotate: {
        const float ang = std::atan2(localPt.y - r.getCentreY(), localPt.x - r.getCentreX());
        float dAng = ang - startAngleRad_;
        while (dAng > 3.14159265f) dAng -= kTwoPiF;
        while (dAng < -3.14159265f) dAng += kTwoPiF;
        startAngleRad_ = ang;
        float wrapped = std::fmod(z.normValue + (dAng / kTwoPiF) * z.sensitivity * fine, 1.0f);
        if (wrapped < 0.0f) wrapped += 1.0f;
        z.normValue = quantizeNorm(z, wrapped, false);
        z.angleRad = z.normValue * kTwoPiF;
        emitChange(activePlayIndex_);
        return true;
    }
    case ZoneType::Drag: {
        const float dx = (localPt.x - dragStartLocal_.x) / std::max(4.0f, r.getWidth());
        const float dy = (dragStartLocal_.y - localPt.y) / std::max(4.0f, r.getHeight());
        z.normValue = quantizeNorm(z, std::clamp(startValNorm_ + dx * z.sensitivity * fine, 0.0f, 1.0f), false);
        z.normValueY = quantizeNorm(z, std::clamp(startValNormY_ + dy * z.sensitivity * fine, 0.0f, 1.0f), true);
        emitChange(activePlayIndex_);
        return true;
    }
    default:
        return false;
    }
}

void LiveSceneZones::onMouseUp(bool cancelEscape)
{
    if (editZonesMode_) {
        if (cancelEscape && selectedZoneIndex_ >= 0 && selectedZoneIndex_ < static_cast<int>(zones_.size()))
            zones_[static_cast<size_t>(selectedZoneIndex_)] = dragStartZone_;
        activeEditHandle_ = EditHandle::None;
        return;
    }
    if (activePlayIndex_ >= 0 && activePlayIndex_ < static_cast<int>(zones_.size())) {
        releasePressedButton(activePlayIndex_);
    }
    activePlayIndex_ = -1;
}

bool LiveSceneZones::onMouseDoubleClick(juce::Point<float> localPt, juce::Rectangle<float> bounds)
{
    if (editZonesMode_) return false;
    const float nx = (localPt.x - bounds.getX()) / std::max(1.0f, bounds.getWidth());
    const float ny = (bounds.getBottom() - localPt.y) / std::max(1.0f, bounds.getHeight());
    const int hit = hitTestBottomLeftNorm(nx, ny);
    if (hit < 0) return false;

    auto& z = zones_[static_cast<size_t>(hit)];
    if (z.type == ZoneType::Knob || z.type == ZoneType::Slider || z.type == ZoneType::XY
        || z.type == ZoneType::Rotate || z.type == ZoneType::Drag)
    {
        z.setPlainValue(z.defaultVal);
        z.setPlainValueY(z.defaultValY);
        z.angleRad = z.normValue * kTwoPiF;
        emitChange(hit);
        return true;
    }
    return false;
}

bool LiveSceneZones::onMouseWheel(juce::Point<float> localPt, juce::Rectangle<float> bounds, float wheelDeltaY, bool shiftDown)
{
    if (editZonesMode_) return false;
    const float nx = (localPt.x - bounds.getX()) / std::max(1.0f, bounds.getWidth());
    const float ny = (bounds.getBottom() - localPt.y) / std::max(1.0f, bounds.getHeight());
    const int hit = hitTestBottomLeftNorm(nx, ny);
    if (hit < 0) return false;

    auto& z = zones_[static_cast<size_t>(hit)];
    if (z.type != ZoneType::Knob && z.type != ZoneType::Slider && z.type != ZoneType::Rotate)
        return false;

    const float sign = (wheelDeltaY >= 0.0f) ? 1.0f : -1.0f;
    if (z.step > 1.0e-6f) {
        const float nextPlain = z.plainValue() + sign * z.step;
        z.setPlainValue(nextPlain);
    } else {
        const float inc = sign * 0.03f * z.sensitivity * (shiftDown ? 0.2f : 1.0f);
        float nxt = z.normValue + inc;
        if (z.type == ZoneType::Rotate) {
            nxt = std::fmod(nxt, 1.0f);
            if (nxt < 0.0f) nxt += 1.0f;
        } else {
            nxt = std::clamp(nxt, 0.0f, 1.0f);
        }
        z.normValue = nxt;
    }
    z.angleRad = z.normValue * kTwoPiF;
    emitChange(hit);
    return true;
}

void LiveSceneZones::onPointerLostOrHidden()
{
    for (int i = 0; i < static_cast<int>(zones_.size()); ++i) {
        zones_[static_cast<size_t>(i)].hovered = false;
        if (zones_[static_cast<size_t>(i)].pressed)
            releasePressedButton(i);
    }
    activePlayIndex_ = -1;
}

int LiveSceneZones::addZone(ZoneType type, float normBlX, float normBlY)
{
    if (zones_.size() >= kMaxZones) return -1;
    int maxId = 0;
    for (const auto& oz : zones_) maxId = std::max(maxId, oz.id);
    SceneZoneRuntime z;
    z.id = maxId + 1;
    z.name = "Zone " + std::to_string(z.id);
    z.type = type;
    z.x = std::clamp(normBlX - 0.1f, 0.0f, 0.8f);
    z.y = std::clamp(normBlY - 0.1f, 0.0f, 0.8f);
    z.w = 0.2f;
    z.h = 0.2f;
    z.setPlainValue(z.defaultVal);
    zones_.push_back(std::move(z));
    selectedZoneIndex_ = static_cast<int>(zones_.size()) - 1;
    return selectedZoneIndex_;
}

int LiveSceneZones::duplicateSelectedZone()
{
    if (selectedZoneIndex_ < 0 || selectedZoneIndex_ >= static_cast<int>(zones_.size()) || zones_.size() >= kMaxZones)
        return -1;
    int maxId = 0;
    for (const auto& oz : zones_) maxId = std::max(maxId, oz.id);
    SceneZoneRuntime copy = zones_[static_cast<size_t>(selectedZoneIndex_)];
    copy.id = maxId + 1;
    copy.name += " Copy";
    copy.x = std::clamp(copy.x + 0.04f, 0.0f, 1.0f - copy.w);
    copy.y = std::clamp(copy.y - 0.04f, 0.0f, 1.0f - copy.h);
    zones_.push_back(std::move(copy));
    selectedZoneIndex_ = static_cast<int>(zones_.size()) - 1;
    return selectedZoneIndex_;
}

bool LiveSceneZones::deleteSelectedZone()
{
    if (selectedZoneIndex_ < 0 || selectedZoneIndex_ >= static_cast<int>(zones_.size())) return false;
    zones_.erase(zones_.begin() + selectedZoneIndex_);
    selectedZoneIndex_ = -1;
    return true;
}

bool LiveSceneZones::bringSelectedToFront()
{
    if (selectedZoneIndex_ < 0 || selectedZoneIndex_ + 1 >= static_cast<int>(zones_.size())) return false;
    auto copy = std::move(zones_[static_cast<size_t>(selectedZoneIndex_)]);
    zones_.erase(zones_.begin() + selectedZoneIndex_);
    zones_.push_back(std::move(copy));
    selectedZoneIndex_ = static_cast<int>(zones_.size()) - 1;
    return true;
}

bool LiveSceneZones::sendSelectedToBack()
{
    if (selectedZoneIndex_ <= 0 || selectedZoneIndex_ >= static_cast<int>(zones_.size())) return false;
    auto copy = std::move(zones_[static_cast<size_t>(selectedZoneIndex_)]);
    zones_.erase(zones_.begin() + selectedZoneIndex_);
    zones_.insert(zones_.begin(), std::move(copy));
    selectedZoneIndex_ = 0;
    return true;
}

void LiveSceneZones::nudgeSelectedZone(float dxNorm, float dyNorm)
{
    if (selectedZoneIndex_ < 0 || selectedZoneIndex_ >= static_cast<int>(zones_.size())) return;
    auto& z = zones_[static_cast<size_t>(selectedZoneIndex_)];
    z.x = std::clamp(z.x + dxNorm, 0.0f, 1.0f - z.w);
    z.y = std::clamp(z.y + dyNorm, 0.0f, 1.0f - z.h);
}

void LiveSceneZones::publishToBank(SceneInputStateBank& bank) const noexcept
{
    const size_t n = std::min(zones_.size(), kMaxZones);
    for (size_t i = 0; i < n; ++i) {
        const auto& z = zones_[i];
        const uint32_t slot = (z.id > 0 && static_cast<size_t>(z.id - 1) < kMaxZones)
            ? static_cast<uint32_t>(z.id - 1)
            : static_cast<uint32_t>(i);
        bank.setZoneState(slot, z.plainValue(), z.normValue, z.normValueY);
        bank.setZonePressed(slot, z.pressed);
    }
}

void LiveSceneZones::paintZonesOverlay(
    juce::Graphics& g,
    juce::Rectangle<float> bounds,
    bool showOutlines,
    bool editMode,
    juce::Colour accent) const
{
    if (!showOutlines && !editMode) return;
    for (int i = 0; i < static_cast<int>(zones_.size()); ++i) {
        const auto& z = zones_[static_cast<size_t>(i)];
        const auto r = toTopLeftRect(z, bounds);
        const bool selected = (editMode && i == selectedZoneIndex_);
        const auto strokeCol = selected ? juce::Colours::white : (z.hovered || z.pressed ? accent.brighter(0.3f) : accent.withAlpha(0.75f));

        g.setColour(strokeCol.withAlpha(z.pressed ? 0.22f : 0.08f));
        if (z.shape == ZoneHitShape::Rect) {
            g.fillRoundedRectangle(r, 4.0f);
            g.setColour(strokeCol);
            g.drawRoundedRectangle(r, 4.0f, selected ? 2.0f : 1.1f);
        } else {
            g.fillEllipse(r);
            g.setColour(strokeCol);
            g.drawEllipse(r, selected ? 2.0f : 1.1f);
            if (z.shape == ZoneHitShape::Ring) {
                const float ir = z.innerRatio;
                const auto hole = r.withSizeKeepingCentre(r.getWidth() * ir, r.getHeight() * ir);
                g.drawEllipse(hole, 1.0f);
            }
        }

        if (selected) {
            for (auto pt : {r.getTopLeft(), r.getTopRight(), r.getBottomLeft(), r.getBottomRight()}) {
                g.setColour(juce::Colours::white);
                g.fillRect(pt.x - 3.5f, pt.y - 3.5f, 7.0f, 7.0f);
            }
        }

        g.setColour(juce::Colours::white.withAlpha(0.92f));
        g.setFont(10.5f);
        g.drawText(juce::String(z.name), r.reduced(3.0f), juce::Justification::centred, true);
    }
}

const SceneZoneRuntime* LiveSceneZones::findZoneByName(std::string_view name) const noexcept
{
    for (const auto& z : zones_) {
        if (z.name == name) return &z;
    }
    return nullptr;
}

std::string LiveSceneZones::hoveredTooltip() const
{
    for (const auto& z : zones_) {
        if (z.hovered && !z.tooltip.empty())
            return z.tooltip;
    }
    return {};
}

} // namespace plugit::runtime
