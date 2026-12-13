#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "plugit/core/SignalTypes.h"
#include "plugit/editor/InlineNodeEditors.h"
#include "plugit/editor/StudioTheme.h"
#include "plugit/model/PatchDocument.h"
#include <algorithm>
#include <vector>

namespace plugit::editor {

inline constexpr float kNodeWidth = 204.0f;
inline constexpr float kNodeHeaderHeight = 26.0f;
inline constexpr float kPortRowHeight = 20.0f;
inline constexpr float kParamRowHeight = 22.0f;
inline constexpr float kNodePaddingBottom = 8.0f;
inline constexpr float kPortRadius = 5.5f;
inline constexpr float kWrappedPinColWidth = 18.0f;

[[nodiscard]] inline juce::Colour colourForSignal(core::SignalType t) noexcept
{
    switch (t) {
    case core::SignalType::Audio:         return StudioTheme::instance().colour(ThemeToken::WireAudio);
    case core::SignalType::CV:            return StudioTheme::instance().colour(ThemeToken::WireCv);
    case core::SignalType::Midi:          return StudioTheme::instance().colour(ThemeToken::WireMidi);
    case core::SignalType::Data:          return StudioTheme::instance().colour(ThemeToken::WireData);
    case core::SignalType::SceneObject:   return StudioTheme::instance().colour(ThemeToken::WireObjects);
    case core::SignalType::SceneMaterial: return StudioTheme::instance().colour(ThemeToken::WireMaterial);
    case core::SignalType::SceneSurface:  return StudioTheme::instance().colour(ThemeToken::WireSurface);
    }
    return StudioTheme::instance().colour(ThemeToken::InterfaceText);
}

struct NodeLayoutInfo {
    juce::Rectangle<float> bounds;
    juce::Rectangle<float> closeButton;
    juce::Rectangle<float> bypassBadge;
    juce::Rectangle<float> hiddenDotsBadge;
    struct PortSlot {
        uint32_t localIndex = 0;
        bool isOutput = false;
        core::SignalType type = core::SignalType::Audio;
        const char* name = "";
        juce::Point<float> center;
        bool wrappedColumn = false;
    };
    struct ParamSlot {
        uint32_t paramIndex = 0;
        core::ParameterDescriptor desc{};
        juce::Rectangle<float> barBounds;
    };
    juce::Rectangle<float> inlineEditorBounds;
    std::vector<PortSlot> ports;
    std::vector<ParamSlot> params;
    int leftPinCols = 1;
    int rightPinCols = 1;
};

[[nodiscard]] inline bool isPortConnectedInDoc(
    const model::PatchDocument& doc, uint64_t nodeId, uint32_t localIdx, bool isOutput) noexcept
{
    for (const auto& c : doc.cables()) {
        if (isOutput && c.srcNodeId == nodeId && c.srcPort == localIdx)
            return true;
        if (!isOutput && c.dstNodeId == nodeId && c.dstPort == localIdx)
            return true;
    }
    return false;
}

[[nodiscard]] inline bool isExplicitlyVisible(const model::NodeModel& node, const char* name) noexcept
{
    if (!name) return false;
    for (const auto& ep : node.explicitVisiblePins) {
        if (ep == name)
            return true;
    }
    return false;
}

[[nodiscard]] inline NodeLayoutInfo computeNodeLayout(
    const model::NodeModel& node, const model::PatchDocument* ownerDoc = nullptr, bool forceShowHidden = false)
{
    NodeLayoutInfo info;
    std::vector<std::pair<uint32_t, core::PortDescriptor>> visibleIns, visibleOuts;
    if (node.processor) {
        uint32_t inIdx = 0, outIdx = 0;
        for (const auto& p : node.processor->getPorts()) {
            const uint32_t loc = p.isOutput ? outIdx++ : inIdx++;
            bool keep = true;
            if (node.hiddenUnconnected && !forceShowHidden && ownerDoc != nullptr) {
                keep = isPortConnectedInDoc(*ownerDoc, node.id, loc, p.isOutput)
                    || isExplicitlyVisible(node, p.name);
            }
            if (keep) {
                if (p.isOutput) visibleOuts.emplace_back(loc, p);
                else visibleIns.emplace_back(loc, p);
            }
        }
    }

    const size_t portRows = std::max(visibleIns.size(), visibleOuts.size());
    const bool showParams = (node.viewMode == model::NodeViewMode::ShowParams);
    const bool showBody = (node.viewMode != model::NodeViewMode::Compact);

    std::vector<std::pair<uint32_t, core::ParameterDescriptor>> visibleParams;
    if (showParams && node.processor) {
        const auto allP = node.processor->getParameters();
        for (uint32_t i = 0; i < allP.size(); ++i) {
            if (node.hiddenUnconnected && !forceShowHidden && ownerDoc != nullptr) {
                // In H-hide mode, show param row only if explicitly pinned or matches connected modulation port
                if (!isExplicitlyVisible(node, allP[i].id) && !isExplicitlyVisible(node, allP[i].displayName))
                    continue;
            }
            visibleParams.emplace_back(i, allP[i]);
        }
    }

    const bool isDatitExp = (showBody && node.typeId == "datit.vm"
        && node.state.is_object() && node.state.value("datitLiveExpanded", false));
    const float extraScopeHeight = (showBody && node.typeId == "util.scope_tap") ? 36.0f : 0.0f;
    const float inlineH = showBody ? (isDatitExp ? 304.0f : inlineHeightForNode(node.typeId)) : 0.0f;

    float minContentH = kNodeHeaderHeight
                      + static_cast<float>(portRows) * kPortRowHeight
                      + static_cast<float>(visibleParams.size()) * kParamRowHeight
                      + (inlineH > 0.0f ? (inlineH + 6.0f) : 0.0f)
                      + extraScopeHeight
                      + kNodePaddingBottom;

    // Compact or user-shortened ShowUiOnly allows wrapping pins into extra columns!
    float finalH = (node.customHeight > 10.0f) ? std::max(54.0f, node.customHeight) : std::max(54.0f, minContentH);
    if (!showBody)
        finalH = std::max(54.0f, kNodeHeaderHeight + static_cast<float>(std::min<size_t>(portRows, 6)) * kPortRowHeight + 8.0f);

    const int maxRowsPerCol = std::max(1, static_cast<int>(std::floor((finalH - kNodeHeaderHeight - 6.0f) / kPortRowHeight)));
    info.leftPinCols = std::max(1, (static_cast<int>(visibleIns.size()) + maxRowsPerCol - 1) / maxRowsPerCol);
    info.rightPinCols = std::max(1, (static_cast<int>(visibleOuts.size()) + maxRowsPerCol - 1) / maxRowsPerCol);

    const float pinMargins = static_cast<float>(std::max(0, info.leftPinCols - 1) + std::max(0, info.rightPinCols - 1)) * kWrappedPinColWidth;
    float baseW = showBody ? ((inlineH > 0.0f) ? 222.0f : kNodeWidth) : 138.0f;
    if (isDatitExp)
        baseW = 620.0f;
    else if (showBody && node.typeId == "util.audio_player")
        baseW = 336.0f;
    else if (showBody && node.typeId == "host.vst3")
        baseW = 248.0f;
    const float nodeW = baseW + pinMargins;

    info.bounds = juce::Rectangle<float>(node.x, node.y, nodeW, finalH);
    info.closeButton = juce::Rectangle<float>(node.x + nodeW - 20.0f, node.y + 4.0f, 16.0f, 18.0f);
    info.hiddenDotsBadge = juce::Rectangle<float>(node.x + nodeW - 40.0f, node.y + 4.0f, 18.0f, 18.0f);

    // Place left inputs (col 0 on left border, col 1.. step inward cleanly)
    for (size_t i = 0; i < visibleIns.size(); ++i) {
        const int col = static_cast<int>(i) / maxRowsPerCol;
        const int row = static_cast<int>(i) % maxRowsPerCol;
        NodeLayoutInfo::PortSlot slot{};
        slot.isOutput = false;
        slot.localIndex = visibleIns[i].first;
        slot.type = visibleIns[i].second.type;
        slot.name = visibleIns[i].second.name;
        slot.wrappedColumn = (col > 0);
        slot.center = {
            node.x + static_cast<float>(col) * kWrappedPinColWidth,
            node.y + kNodeHeaderHeight + (static_cast<float>(row) + 0.5f) * kPortRowHeight
        };
        info.ports.push_back(slot);
    }

    // Place right outputs (col 0 on right border, col 1.. step inward cleanly)
    for (size_t i = 0; i < visibleOuts.size(); ++i) {
        const int col = static_cast<int>(i) / maxRowsPerCol;
        const int row = static_cast<int>(i) % maxRowsPerCol;
        NodeLayoutInfo::PortSlot slot{};
        slot.isOutput = true;
        slot.localIndex = visibleOuts[i].first;
        slot.type = visibleOuts[i].second.type;
        slot.name = visibleOuts[i].second.name;
        slot.wrappedColumn = (col > 0);
        slot.center = {
            node.x + nodeW - static_cast<float>(col) * kWrappedPinColWidth,
            node.y + kNodeHeaderHeight + (static_cast<float>(row) + 0.5f) * kPortRowHeight
        };
        info.ports.push_back(slot);
    }

    const float safeLeft = node.x + 8.0f + static_cast<float>(std::max(0, info.leftPinCols - 1)) * kWrappedPinColWidth;
    const float safeRight = node.x + nodeW - 8.0f - static_cast<float>(std::max(0, info.rightPinCols - 1)) * kWrappedPinColWidth;
    const float safeW = std::max(64.0f, safeRight - safeLeft);

    const float usedPortH = static_cast<float>(std::min<size_t>(portRows, static_cast<size_t>(maxRowsPerCol))) * kPortRowHeight;
    const float paramsTop = node.y + kNodeHeaderHeight + usedPortH + 2.0f;
    for (size_t i = 0; i < visibleParams.size(); ++i) {
        NodeLayoutInfo::ParamSlot ps{};
        ps.paramIndex = visibleParams[i].first;
        ps.desc = visibleParams[i].second;
        ps.barBounds = juce::Rectangle<float>(safeLeft, paramsTop + static_cast<float>(i) * kParamRowHeight, safeW, kParamRowHeight - 4.0f);
        info.params.push_back(ps);
    }

    if (showBody && inlineH > 0.0f) {
        const float inlineTop = showParams
            ? (paramsTop + static_cast<float>(visibleParams.size()) * kParamRowHeight + 4.0f)
            : (node.y + kNodeHeaderHeight + 4.0f);
        const float availInlineH = std::max(42.0f, node.y + finalH - inlineTop - 6.0f);
        const float editorX = showParams ? safeLeft : (node.x + 12.0f + static_cast<float>(info.leftPinCols - 1) * kWrappedPinColWidth + 8.0f);
        const float editorRight = showParams ? safeRight : (node.x + nodeW - 12.0f - static_cast<float>(info.rightPinCols - 1) * kWrappedPinColWidth - 8.0f);
        info.inlineEditorBounds = juce::Rectangle<float>(editorX, inlineTop, std::max(56.0f, editorRight - editorX), std::min(inlineH, availInlineH));
    }
    return info;
}

} // namespace plugit::editor
