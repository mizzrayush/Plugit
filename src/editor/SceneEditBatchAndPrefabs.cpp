#include "plugit/editor/SceneEditComponent.h"
#include <algorithm>
#include <fstream>

namespace plugit::editor {

bool SceneEditComponent::saveSelectionAsUiPrefab(const std::filesystem::path& filePath) const
{
    std::vector<uint64_t> ids(selectedWidgetIds_.begin(), selectedWidgetIds_.end());
    if (ids.empty() && selectedWidgetId_ != 0)
        ids.push_back(selectedWidgetId_);
    if (ids.empty())
        return false;

    std::lock_guard<std::mutex> lock(processor_.modelMutex());
    const auto& doc = processor_.patchDocument();
    const auto fullJson = doc.toJson();
    if (!fullJson.contains("scene") || !fullJson["scene"].contains("widgets"))
        return false;

    float minX = 1.0e6f, minY = 1.0e6f;
    nlohmann::json arr = nlohmann::json::array();
    for (const auto& jw : fullJson["scene"]["widgets"]) {
        const uint64_t wid = jw.value("id", uint64_t{0});
        if (std::find(ids.begin(), ids.end(), wid) == ids.end())
            continue;
        if (jw.contains("bounds") && jw["bounds"].is_object()) {
            minX = std::min(minX, jw["bounds"].value("x", 0.0f));
            minY = std::min(minY, jw["bounds"].value("y", 0.0f));
        }
        arr.push_back(jw);
    }
    if (arr.empty())
        return false;

    for (auto& jw : arr) {
        if (jw.contains("bounds") && jw["bounds"].is_object()) {
            jw["bounds"]["x"] = jw["bounds"].value("x", 0.0f) - minX;
            jw["bounds"]["y"] = jw["bounds"].value("y", 0.0f) - minY;
        }
    }

    nlohmann::json prefab = {
        {"format", "plugit.ui_prefab"},
        {"version", 1},
        {"widgets", std::move(arr)},
    };
    std::error_code ec;
    if (filePath.has_parent_path())
        std::filesystem::create_directories(filePath.parent_path(), ec);
    std::ofstream os(filePath, std::ios::binary);
    if (!os) return false;
    os << prefab.dump(2);
    return true;
}

size_t SceneEditComponent::insertUiPrefab(const std::filesystem::path& filePath, float offsetX, float offsetY)
{
    std::ifstream is(filePath, std::ios::binary);
    if (!is) return 0;
    nlohmann::json prefab;
    try {
        is >> prefab;
    } catch (...) {
        return 0;
    }
    if (!prefab.is_object() || !prefab.contains("widgets") || !prefab["widgets"].is_array())
        return 0;

    size_t inserted = 0;
    selectedWidgetIds_.clear();
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        auto& doc = processor_.patchDocument();
        doc.commitHistoryCheckpoint("Insert UI Prefab");
        const float maxW = std::max(120.0f, doc.scene().width);
        const float maxH = std::max(120.0f, doc.scene().height);
        for (const auto& jw : prefab["widgets"]) {
            if (!jw.is_object()) continue;
            model::SceneWidgetModel w;
            w.kind = model::strToWidgetKind(jw.value("kind", "RotaryKnob"));
            w.label = jw.value("label", "Control");
            w.tooltip = jw.value("tooltip", "");
            if (jw.contains("bounds") && jw["bounds"].is_object()) {
                w.w = std::max(16.0f, jw["bounds"].value("w", 88.0f));
                w.h = std::max(16.0f, jw["bounds"].value("h", 96.0f));
                w.x = std::clamp(jw["bounds"].value("x", 0.0f) + offsetX, 0.0f, std::max(0.0f, maxW - w.w));
                w.y = std::clamp(jw["bounds"].value("y", 0.0f) + offsetY, 0.0f, std::max(0.0f, maxH - w.h));
            }
            if (jw.contains("style") && jw["style"].is_object()) {
                const auto& st = jw["style"];
                w.accentColor = st.value("accentColor", uint32_t{0xff38bdf8u});
                w.bgColor = st.value("bgColor", uint32_t{0xff1c222eu});
                w.textColor = st.value("textColor", uint32_t{0xfff0f6fcu});
                w.fontSize = st.value("fontSize", 13.0f);
                w.cornerRadius = st.value("cornerRadius", 8.0f);
                w.widgetStyle = st.value("widgetStyle", "");
                w.bgGradientEndColor = st.value("bgGradientEndColor", uint32_t{0});
                w.audioReactiveTarget = st.value("audioReactiveTarget", "");
            }
            const uint64_t newId = doc.addSceneWidget(std::move(w), false);
            if (newId != 0) {
                selectedWidgetIds_.insert(newId);
                selectedWidgetId_ = newId;
                ++inserted;
            }
        }
    }
    if (inserted > 0) {
        notifySelectionChanged();
        refreshInspector();
        canvasArea_.repaint();
        if (onSceneChanged) onSceneChanged();
    }
    return inserted;
}

size_t SceneEditComponent::applyBatchWidgetStyle(uint32_t accentArgb, uint32_t bgArgb, uint32_t gradEndArgb, const std::string& audioTarget)
{
    std::vector<uint64_t> ids(selectedWidgetIds_.begin(), selectedWidgetIds_.end());
    if (ids.empty() && selectedWidgetId_ != 0) ids.push_back(selectedWidgetId_);
    if (ids.empty()) return 0;

    size_t updated = 0;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        auto& doc = processor_.patchDocument();
        doc.commitHistoryCheckpoint("Batch Style Widgets");
        for (uint64_t id : ids) {
            if (auto* w = doc.scene().findWidget(id)) {
                if (accentArgb != 0) w->accentColor = accentArgb;
                if (bgArgb != 0) w->bgColor = bgArgb;
                w->bgGradientEndColor = gradEndArgb;
                w->audioReactiveTarget = audioTarget;
                ++updated;
            }
        }
    }
    if (updated > 0) {
        canvasArea_.repaint();
        if (onSceneChanged) onSceneChanged();
    }
    return updated;
}

} // namespace plugit::editor
