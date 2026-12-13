#include "plugit/model/FactoryPresetCapture.h"
#include "plugit/model/ExposedParameterBindings.h"
#include <algorithm>
#include <cmath>
#include <string>
#include <unordered_map>
#include <unordered_set>

// Factory Preset capture / apply (Phase 7 tasks 7.15, 7.17).
//
// Capture and apply run on the message thread only. B2 wraps them in single
// undoable commands; nothing here touches the audio thread, and apply hands
// values to the engine through the existing `PatchDocument::setNodeParam`
// path (atomic parameter slots downstream), never through a new channel.

namespace plugit::model {

namespace {

// Mirrors normToPlain() / plainToNorm() in `PlugitAudioProcessor.cpp` so a
// stored normalized value maps through the exact binding range and skew that
// the exported parameter slot uses (7.11: presets survive binding range
// edits because they store 0..1, not raw values).
float normToPlain(float norm, float minVal, float maxVal, float skew) noexcept
{
    const float clamped = std::clamp(norm, 0.0f, 1.0f);
    const float safeSkew = std::max(0.05f, skew);
    const float proportion = std::pow(clamped, 1.0f / safeSkew);
    return minVal + (maxVal - minVal) * proportion;
}

float plainToNorm(float plain, float minVal, float maxVal, float skew) noexcept
{
    const float range = std::max(1.0e-6f, maxVal - minVal);
    const float prop = std::clamp((plain - minVal) / range, 0.0f, 1.0f);
    const float safeSkew = std::max(0.05f, skew);
    return std::clamp(std::pow(prop, safeSkew), 0.0f, 1.0f);
}

std::string widgetValueKey(uint64_t widgetId, const std::string& paramName)
{
    return std::to_string(widgetId) + "\x1f" + paramName;
}

// Human-readable name for one dropped parameter: the stable exposed id when
// the binding carries one, otherwise the raw parameter name.
std::string droppedLabelOf(const ParameterBindingModel& b)
{
    return b.exposedParamId.empty() ? b.targetParamName : b.exposedParamId;
}

} // namespace

FactoryPresetCaptureReport captureFactoryPreset(const PatchDocument& doc, FactoryPresetSpec& preset)
{
    FactoryPresetCaptureReport report;
    preset.params.clear();
    preset.widgets.clear();

    // Same collector the export validator and ManifestCodegen use, so the
    // stored `exposedId`s are exactly the ids the exported binary exposes
    // (7.17). A preset written against a different graph simply will not
    // match at apply time and is reported as missing instead of guessed.
    const auto collected = collectExposedParameterBindings(doc);

    std::unordered_set<std::string> exposedKeys;
    exposedKeys.reserve(collected.parameters.size());
    for (const auto& b : collected.parameters)
        exposedKeys.insert(exposedParameterKey(b.targetNodeId, b.targetParamName));

    // ---------------------------------------------------- exposed parameters
    for (const auto& b : collected.parameters) {
        const auto* node = doc.findNodeRecursive(b.targetNodeId);
        if (node == nullptr)
            continue; // the collector already reported the orphan binding
        const auto it = node->params.find(b.targetParamName);
        if (it == node->params.end())
            continue;
        const double normalized = plainToNorm(it->second, b.minValue, b.maxValue, b.skew);
        preset.params.push_back(FactoryPresetParamValue{b.exposedParamId, normalized});
        ++report.exposedCaptured;
    }

    // ------------------------------------------- widget state + dropped list
    std::unordered_set<std::string> droppedKeys;
    std::unordered_set<std::string> widgetKeys;
    std::vector<std::string> droppedLabels;

    auto considerBinding = [&](const SceneWidgetModel* widget, const ParameterBindingModel& b) {
        if (b.targetNodeId == 0 || b.targetParamName.empty())
            return;
        const auto key = exposedParameterKey(b.targetNodeId, b.targetParamName);
        if (exposedKeys.contains(key))
            return; // already carried, normalized, in preset.params

        // Hidden parameter: never reaches `params[]`. Record it once so the
        // report can explain the gap in a single line (7.17).
        if (droppedKeys.insert(key).second) {
            droppedLabels.push_back(droppedLabelOf(b));
            ++report.nonExposedDropped;
        }

        if (widget == nullptr)
            return; // legacy binding with no front panel widget: nothing to keep
        const auto* node = doc.findNodeRecursive(b.targetNodeId);
        if (node == nullptr)
            return;
        const auto it = node->params.find(b.targetParamName);
        if (it == node->params.end())
            return;
        const auto wKey = widgetValueKey(widget->id, b.targetParamName);
        if (!widgetKeys.insert(wKey).second)
            return; // same widget + parameter already captured
        preset.widgets.push_back(FactoryPresetWidgetValue{
            widget->id, b.targetParamName, static_cast<double>(it->second), {}, false});
        ++report.widgetsCaptured;
    };

    for (const auto& w : doc.scene().widgets) {
        considerBinding(&w, w.binding);
        if (w.kind == SceneWidgetKind::XYPad || w.kind == SceneWidgetKind::ShaderOrb)
            considerBinding(&w, w.bindingY);

        // Text widgets keep their literal string in `label`; it is widget
        // state, not a parameter, so it rides along regardless of exposure.
        if (w.kind == SceneWidgetKind::TextInput) {
            const auto wKey = widgetValueKey(w.id, {});
            if (widgetKeys.insert(wKey).second) {
                preset.widgets.push_back(FactoryPresetWidgetValue{w.id, {}, 0.0, w.label, true});
                ++report.widgetsCaptured;
            }
        }
    }
    for (const auto& b : doc.bindings())
        considerBinding(nullptr, b);

    if (!droppedLabels.empty()) {
        std::string line = "Dropped " + std::to_string(report.nonExposedDropped)
            + " non-exposed parameter(s) from the preset's parameter list: '";
        for (size_t i = 0; i < droppedLabels.size(); ++i) {
            if (i != 0)
                line += "', '";
            line += droppedLabels[i];
        }
        line += "'.";
        report.lines.push_back(std::move(line));
    }

    return report;
}

FactoryPresetApplyReport applyFactoryPreset(const FactoryPresetSpec& preset, PatchDocument& doc)
{
    FactoryPresetApplyReport report;

    const auto collected = collectExposedParameterBindings(doc);
    std::unordered_map<std::string, const ParameterBindingModel*> byExposedId;
    byExposedId.reserve(collected.parameters.size());
    for (const auto& b : collected.parameters)
        byExposedId.emplace(b.exposedParamId, &b);

    // ---------------------------------------------------- exposed parameters
    for (const auto& pv : preset.params) {
        const auto it = byExposedId.find(pv.exposedId);
        if (it == byExposedId.end() || it->second == nullptr) {
            ++report.paramsMissing; // id the current graph does not expose
            continue;
        }
        const auto& b = *it->second;
        const float plain = normToPlain(static_cast<float>(pv.normalizedValue),
                                        b.minValue, b.maxValue, b.skew);
        if (doc.setNodeParam(b.targetNodeId, b.targetParamName, plain, false))
            ++report.paramsApplied;
        else
            ++report.paramsMissing;
    }

    // ------------------------------------------------------------- widgets
    for (const auto& wv : preset.widgets) {
        auto* w = doc.scene().findWidget(wv.widgetId);
        if (w == nullptr) {
            ++report.widgetsMissing;
            continue;
        }

        bool ok = true;
        if (wv.hasTextValue)
            w->label = wv.textValue;

        if (!wv.targetParamName.empty()) {
            uint64_t nodeId = 0;
            if (w->binding.targetNodeId != 0 && w->binding.targetParamName == wv.targetParamName)
                nodeId = w->binding.targetNodeId;
            else if (w->bindingY.targetNodeId != 0 && w->bindingY.targetParamName == wv.targetParamName)
                nodeId = w->bindingY.targetNodeId;
            ok = nodeId != 0
                && doc.setNodeParam(nodeId, wv.targetParamName, static_cast<float>(wv.value), false);
        }

        if (ok)
            ++report.widgetsApplied;
        else
            ++report.widgetsMissing;
    }

    return report;
}

} // namespace plugit::model
