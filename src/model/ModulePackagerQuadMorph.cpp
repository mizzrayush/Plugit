#include "plugit/model/ModulePackager.h"
#include "plugit/model/PatchDocument.h"
#include <algorithm>
#include <array>
#include <string_view>

namespace plugit::model {
namespace {

bool isModContainerEquiv(std::string_view a, std::string_view b) noexcept
{
    if (a == b) return true;
    auto isContainer = [](std::string_view t) noexcept {
        return t == "mod.module" || t == "mod.macro" || t == "mod.poly_module" || t == "mod.poly";
    };
    return isContainer(a) && isContainer(b);
}

bool isDiscreteParamForMorph(const core::NodeProcessor* proc, std::string_view key) noexcept
{
    if (proc) {
        const auto params = proc->getParameters();
        for (const auto& pd : params) {
            if (pd.id && key == pd.id)
                return pd.step >= 0.99f;
        }
    }
    return key == "waveform" || key == "mode" || key == "voices" || key == "type"
        || key == "scale" || key == "sync" || key == "quantize" || key == "bypass"
        || key == "mute" || key == "steps" || key == "enabled";
}

float clampParamForNode(const core::NodeProcessor* proc, std::string_view key, float v) noexcept
{
    if (!proc) return v;
    const auto params = proc->getParameters();
    for (const auto& pd : params) {
        if (pd.id && key == pd.id)
            return std::clamp(v, pd.minValue, pd.maxValue);
    }
    return v;
}

const std::unordered_map<std::string, float>* findChildParamMap(
    const ModulePresetArchive& arc,
    size_t childIdx,
    std::string_view typeId)
{
    const std::string exactKey = std::to_string(childIdx) + ":" + std::string(typeId);
    if (const auto it = arc.childParams.find(exactKey); it != arc.childParams.end())
        return &it->second;
    const std::string suffix = ":" + std::string(typeId);
    for (const auto& [k, m] : arc.childParams) {
        if (k.size() >= suffix.size() && k.compare(k.size() - suffix.size(), suffix.size(), suffix) == 0)
            return &m;
    }
    return nullptr;
}

template <typename KeyCollectionFn>
void collectUnionKeysQuad(
    const std::unordered_map<std::string, float>* mA,
    const std::unordered_map<std::string, float>* mB,
    const std::unordered_map<std::string, float>* mC,
    const std::unordered_map<std::string, float>* mD,
    KeyCollectionFn&& fn)
{
    std::vector<std::string> keys;
    auto pushFrom = [&](const std::unordered_map<std::string, float>* m) {
        if (!m) return;
        for (const auto& [k, _] : *m) {
            if (std::find(keys.begin(), keys.end(), k) == keys.end())
                keys.push_back(k);
        }
    };
    pushFrom(mA);
    pushFrom(mB);
    pushFrom(mC);
    pushFrom(mD);
    for (const auto& k : keys)
        fn(k);
}

float lookupOrFallback(
    const std::unordered_map<std::string, float>* m,
    const std::string& key,
    float fallback) noexcept
{
    if (!m) return fallback;
    if (const auto it = m->find(key); it != m->end())
        return it->second;
    return fallback;
}

} // namespace

bool ModulePackager::morphModulePresetsQuad(
    PatchDocument& ownerDoc,
    uint64_t targetNodeId,
    const ModulePresetArchive& cornerA,
    const ModulePresetArchive& cornerB,
    const ModulePresetArchive& cornerC,
    const ModulePresetArchive& cornerD,
    float morphX,
    float morphY,
    bool respectLocks)
{
    auto* targetNode = ownerDoc.findNodeRecursive(targetNodeId);
    if (!targetNode) return false;
    if (!isModContainerEquiv(targetNode->typeId, cornerA.targetTypeId)
        || !isModContainerEquiv(targetNode->typeId, cornerB.targetTypeId)
        || !isModContainerEquiv(targetNode->typeId, cornerC.targetTypeId)
        || !isModContainerEquiv(targetNode->typeId, cornerD.targetTypeId))
        return false;

    const float tx = std::clamp(morphX, 0.0f, 1.0f);
    const float ty = std::clamp(morphY, 0.0f, 1.0f);
    const float wA = (1.0f - tx) * (1.0f - ty);
    const float wB = tx * (1.0f - ty);
    const float wC = (1.0f - tx) * ty;
    const float wD = tx * ty;
    const std::array<float, 4> weights{wA, wB, wC, wD};
    const size_t domCorner = static_cast<size_t>(
        std::max_element(weights.begin(), weights.end()) - weights.begin());

    auto evalQuad = [&](const std::string& key,
                        const core::NodeProcessor* proc,
                        float currentVal,
                        const std::unordered_map<std::string, float>* mA,
                        const std::unordered_map<std::string, float>* mB,
                        const std::unordered_map<std::string, float>* mC,
                        const std::unordered_map<std::string, float>* mD) -> float {
        const float def = lookupOrFallback(mA, key,
            lookupOrFallback(mB, key,
                lookupOrFallback(mC, key,
                    lookupOrFallback(mD, key, currentVal))));
        const std::array<float, 4> vals{
            lookupOrFallback(mA, key, def),
            lookupOrFallback(mB, key, def),
            lookupOrFallback(mC, key, def),
            lookupOrFallback(mD, key, def),
        };
        if (isDiscreteParamForMorph(proc, key))
            return clampParamForNode(proc, key, vals[domCorner]);
        const float blended = vals[0] * wA + vals[1] * wB + vals[2] * wC + vals[3] * wD;
        return clampParamForNode(proc, key, blended);
    };

    collectUnionKeysQuad(&cornerA.params, &cornerB.params, &cornerC.params, &cornerD.params,
        [&](const std::string& key) {
            if (respectLocks && targetNode->isParamLocked(key))
                return;
            const auto itCur = targetNode->params.find(key);
            const float cur = (itCur != targetNode->params.end()) ? itCur->second : 0.0f;
            const float next = evalQuad(key, targetNode->processor.get(), cur,
                &cornerA.params, &cornerB.params, &cornerC.params, &cornerD.params);
            ownerDoc.setNodeParam(targetNodeId, key, next, false);
        });

    if (targetNode->subgraph) {
        const auto& cNodes = targetNode->subgraph->nodes();
        for (size_t i = 0; i < cNodes.size(); ++i) {
            const auto& cn = cNodes[i];
            const auto* mA = findChildParamMap(cornerA, i, cn.typeId);
            const auto* mB = findChildParamMap(cornerB, i, cn.typeId);
            const auto* mC = findChildParamMap(cornerC, i, cn.typeId);
            const auto* mD = findChildParamMap(cornerD, i, cn.typeId);
            if (!mA && !mB && !mC && !mD) continue;

            collectUnionKeysQuad(mA, mB, mC, mD, [&](const std::string& pk) {
                if (respectLocks && cn.isParamLocked(pk))
                    return;
                const auto itCur = cn.params.find(pk);
                const float cur = (itCur != cn.params.end()) ? itCur->second : 0.0f;
                const float next = evalQuad(pk, cn.processor.get(), cur, mA, mB, mC, mD);
                targetNode->subgraph->setNodeParam(cn.id, pk, next, false);
            });
        }
    }
    return true;
}

} // namespace plugit::model
