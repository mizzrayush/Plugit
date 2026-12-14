#include "plugit/model/ExposedParameterBindings.h"
#include <algorithm>
#include <cctype>
#include <unordered_set>

namespace plugit::model {

std::string makeParamSlug(const std::string& seed)
{
    std::string slug;
    slug.reserve(seed.size());
    for (unsigned char c : seed) {
        if (std::isalnum(c))
            slug.push_back(static_cast<char>(c));
        else if ((c == ' ' || c == '-' || c == '_') && !slug.empty() && slug.back() != '_')
            slug.push_back('_');
    }
    while (!slug.empty() && slug.back() == '_')
        slug.pop_back();
    if (slug.empty() || std::isdigit(static_cast<unsigned char>(slug.front())))
        slug = "Plugit_" + slug;
    return slug;
}

std::string exposedParameterKey(uint64_t nodeId, const std::string& paramName)
{
    return std::to_string(nodeId) + "\x1f" + paramName;
}

ExposedParameterCollection collectExposedParameterBindings(const PatchDocument& doc)
{
    ExposedParameterCollection out;
    std::unordered_set<std::string> usedParamIds;

    auto tryAddBinding = [&](ParameterBindingModel b) {
        if (b.targetNodeId == 0 || b.targetParamName.empty())
            return;

        const auto* targetNode = doc.findNodeRecursive(b.targetNodeId);
        if (!targetNode || !targetNode->processor) {
            out.notes.push_back({
                "ORPHAN_PARAM_BINDING",
                "Parameter binding '" + b.label + "' references missing node.",
                b.targetNodeId,
            });
            return;
        }

        bool foundParam = false;
        float nodeStep = 0.0f;
        std::string nodeChoiceLabels;
        for (const auto& pd : targetNode->processor->getParameters()) {
            if (b.targetParamName == pd.id) {
                foundParam = true;
                nodeStep = pd.step;
                if (pd.choiceLabels != nullptr)
                    nodeChoiceLabels = pd.choiceLabels;
                break;
            }
        }
        if (!foundParam)
            return;

        if (b.minValue >= b.maxValue)
            b.maxValue = b.minValue + 1.0f;
        if (b.step <= 0.0f && nodeStep > 0.0f)
            b.step = nodeStep;
        if (b.choiceLabels.empty() && !nodeChoiceLabels.empty())
            b.choiceLabels = std::move(nodeChoiceLabels);
        b.step = std::max(0.0f, b.step);
        b.defaultValue = std::clamp(b.defaultValue, b.minValue, b.maxValue);
        if (b.label.empty())
            b.label = b.targetParamName;
        if (b.exposedParamId.empty())
            b.exposedParamId = makeParamSlug(b.label);

        if (usedParamIds.contains(b.exposedParamId)) {
            const std::string base = b.exposedParamId;
            int suffix = 2;
            while (usedParamIds.contains(base + "_" + std::to_string(suffix)))
                ++suffix;
            b.exposedParamId = base + "_" + std::to_string(suffix);
            out.notes.push_back({
                "DUPLICATE_PARAM_ID",
                "Duplicate exposedParamId '" + base + "' disambiguated to '" + b.exposedParamId + "'.",
                b.targetNodeId,
            });
        }
        usedParamIds.insert(b.exposedParamId);
        out.parameters.push_back(std::move(b));
    };

    bool hasExplicitDawSlots = false;
    for (const auto& w : doc.scene().widgets) {
        if ((w.binding.targetNodeId != 0 && w.binding.dawSlotIndex >= 0)
            || ((w.kind == SceneWidgetKind::XYPad || w.kind == SceneWidgetKind::ShaderOrb)
                && w.bindingY.targetNodeId != 0 && w.bindingY.dawSlotIndex >= 0)) {
            hasExplicitDawSlots = true;
            break;
        }
    }

    if (hasExplicitDawSlots) {
        struct SlottedBinding {
            int32_t slot = 0;
            size_t order = 0;
            ParameterBindingModel binding;
        };
        std::vector<SlottedBinding> slotted;
        size_t ord = 0;
        for (const auto& w : doc.scene().widgets) {
            if (w.binding.targetNodeId != 0 && w.binding.dawSlotIndex >= 0)
                slotted.push_back({w.binding.dawSlotIndex, ord++, w.binding});
            if ((w.kind == SceneWidgetKind::XYPad || w.kind == SceneWidgetKind::ShaderOrb)
                && w.bindingY.targetNodeId != 0 && w.bindingY.dawSlotIndex >= 0)
                slotted.push_back({w.bindingY.dawSlotIndex, ord++, w.bindingY});
        }
        std::stable_sort(slotted.begin(), slotted.end(), [](const SlottedBinding& a, const SlottedBinding& b) {
            return (a.slot != b.slot) ? (a.slot < b.slot) : (a.order < b.order);
        });
        for (const auto& s : slotted)
            tryAddBinding(s.binding);
    } else {
        for (const auto& w : doc.scene().widgets) {
            if (w.binding.targetNodeId != 0)
                tryAddBinding(w.binding);
            if ((w.kind == SceneWidgetKind::XYPad || w.kind == SceneWidgetKind::ShaderOrb)
                && w.bindingY.targetNodeId != 0)
                tryAddBinding(w.bindingY);
        }
    }
    for (const auto& b : doc.bindings()) {
        if (!hasExplicitDawSlots || b.dawSlotIndex >= 0)
            tryAddBinding(b);
    }

    return out;
}

} // namespace plugit::model
