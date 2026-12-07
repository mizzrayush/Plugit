#pragma once
#include "plugit/model/PatchDocument.h"
#include "plugit/model/SceneModel.h"
#include "plugit/nodes/NodeRegistry.h"
#include <algorithm>
#include <cctype>
#include <string>
#include <string_view>

namespace plugit::model::detail {

inline int findPortIndex(const nodes::NodeRegistry& reg, std::string_view typeId, std::string_view portName, bool isOutput) noexcept
{
    const auto* meta = reg.find(typeId);
    if (!meta)
        return -1;
    uint32_t dirIdx = 0;
    for (const auto& p : meta->ports) {
        if (p.isOutput != isOutput)
            continue;
        if (std::string_view(p.name) == portName)
            return static_cast<int>(dirIdx);
        ++dirIdx;
    }
    return -1;
}

inline int findNthPortBySignal(const nodes::NodeRegistry& reg, std::string_view typeId, core::SignalType sig, bool isOutput, uint32_t nth = 0) noexcept
{
    const auto* meta = reg.find(typeId);
    if (!meta)
        return -1;
    uint32_t dirIdx = 0;
    uint32_t matchCount = 0;
    for (const auto& p : meta->ports) {
        if (p.isOutput != isOutput)
            continue;
        if (p.type == sig) {
            if (matchCount == nth)
                return static_cast<int>(dirIdx);
            ++matchCount;
        }
        ++dirIdx;
    }
    return -1;
}

inline uint32_t countPortsBySignal(const nodes::NodeRegistry& reg, std::string_view typeId, core::SignalType sig, bool isOutput) noexcept
{
    const auto* meta = reg.find(typeId);
    if (!meta)
        return 0;
    uint32_t count = 0;
    for (const auto& p : meta->ports) {
        if (p.isOutput == isOutput && p.type == sig)
            ++count;
    }
    return count;
}

inline bool connectNodes(
    PatchDocument& doc,
    const nodes::NodeRegistry& reg,
    uint64_t srcId,
    std::string_view preferredSrcPort,
    core::SignalType sig,
    uint64_t dstId,
    std::string_view preferredDstPort,
    uint32_t srcNth = 0,
    uint32_t dstNth = 0)
{
    const auto* src = doc.findNode(srcId);
    const auto* dst = doc.findNode(dstId);
    if (!src || !dst)
        return false;

    int sp = preferredSrcPort.empty() ? -1 : findPortIndex(reg, src->typeId, preferredSrcPort, true);
    if (sp < 0)
        sp = findNthPortBySignal(reg, src->typeId, sig, true, srcNth);

    int dp = preferredDstPort.empty() ? -1 : findPortIndex(reg, dst->typeId, preferredDstPort, false);
    if (dp < 0)
        dp = findNthPortBySignal(reg, dst->typeId, sig, false, dstNth);

    if (sp < 0 || dp < 0)
        return false;
    return doc.addCable(sig, srcId, static_cast<uint32_t>(sp), dstId, static_cast<uint32_t>(dp), false) != 0;
}

inline void connectAudioPair(
    PatchDocument& doc,
    const nodes::NodeRegistry& reg,
    uint64_t srcId,
    uint64_t dstId)
{
    const auto* src = doc.findNode(srcId);
    const auto* dst = doc.findNode(dstId);
    if (!src || !dst)
        return;

    const uint32_t sAud = countPortsBySignal(reg, src->typeId, core::SignalType::Audio, true);
    const uint32_t dAud = countPortsBySignal(reg, dst->typeId, core::SignalType::Audio, false);
    if (sAud == 0 || dAud == 0)
        return;

    const int s0 = findNthPortBySignal(reg, src->typeId, core::SignalType::Audio, true, 0);
    const int d0 = findNthPortBySignal(reg, dst->typeId, core::SignalType::Audio, false, 0);
    if (s0 >= 0 && d0 >= 0)
        doc.addCable(core::SignalType::Audio, srcId, static_cast<uint32_t>(s0), dstId, static_cast<uint32_t>(d0), false);

    if (dAud >= 2) {
        const uint32_t rightSrcNth = (sAud >= 2) ? 1u : 0u;
        const int s1 = findNthPortBySignal(reg, src->typeId, core::SignalType::Audio, true, rightSrcNth);
        const int d1 = findNthPortBySignal(reg, dst->typeId, core::SignalType::Audio, false, 1);
        if (s1 >= 0 && d1 >= 0)
            doc.addCable(core::SignalType::Audio, srcId, static_cast<uint32_t>(s1), dstId, static_cast<uint32_t>(d1), false);
    }
}

inline void connectAudioIntoMonoOrStereo(
    PatchDocument& doc,
    const nodes::NodeRegistry& reg,
    uint64_t srcId,
    uint64_t dstId)
{
    connectAudioPair(doc, reg, srcId, dstId);
}

inline SceneWidgetModel makePanelKnob(
    uint64_t widgetId,
    std::string label,
    float x,
    float y,
    uint32_t accentArgb,
    uint32_t bgArgb,
    uint32_t textArgb,
    uint64_t nodeId,
    const nodes::NodeRegistry& reg,
    const std::string& typeId,
    const std::string& paramId,
    float curValue,
    int32_t dawSlot,
    float w = 88.0f,
    float h = 100.0f)
{
    SceneWidgetModel sw;
    sw.id = widgetId;
    sw.kind = SceneWidgetKind::RotaryKnob;
    sw.label = std::move(label);
    sw.x = x;
    sw.y = y;
    sw.w = w;
    sw.h = h;
    sw.accentColor = accentArgb;
    sw.bgColor = bgArgb;
    sw.textColor = textArgb;
    sw.fontSize = 11.5f;
    sw.cornerRadius = 10.0f;

    float minV = 0.0f, maxV = 1.0f, skew = 1.0f, step = 0.0f;
    std::string unit;
    if (const auto* meta = reg.find(typeId)) {
        for (const auto& pd : meta->parameters) {
            if (std::string_view(pd.id) == paramId) {
                minV = pd.minValue;
                maxV = pd.maxValue;
                skew = pd.skew;
                step = pd.step;
                unit = pd.unit ? pd.unit : "";
                break;
            }
        }
    }
    std::string exposed = (dawSlot >= 0) ? (paramId + "_" + std::to_string(dawSlot)) : "";
    sw.binding = {
        widgetId, nodeId, paramId, std::move(exposed), sw.label,
        dawSlot, minV, maxV, std::clamp(curValue, minV, maxV), skew,
        std::move(unit), {}, {}, step
    };
    return sw;
}

inline void computeMaxNodeExtents(const PatchDocument& doc, float& outMaxX, float& outMaxY) noexcept
{
    outMaxX = 40.0f;
    outMaxY = 60.0f;
    for (const auto& n : doc.nodes()) {
        outMaxX = std::max(outMaxX, n.x + 240.0f);
        outMaxY = std::max(outMaxY, n.y + 180.0f);
    }
}

} // namespace plugit::model::detail
