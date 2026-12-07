#include "plugit/model/AssistEngine.h"
#include "plugit/model/SceneModel.h"
#include <unordered_map>
#include <unordered_set>

namespace plugit::model {

nlohmann::json AssistEngine::buildStructuralOutline(const PatchDocument& doc)
{
    auto outlineGraph = [](auto&& self, const PatchDocument& d) -> nlohmann::json {
        nlohmann::json nodesArr = nlohmann::json::array();
        for (const auto& n : d.nodes()) {
            nlohmann::json jn = {
                {"id", n.id},
                {"typeId", n.typeId},
                {"label", n.label},
                {"bypassed", n.bypassed},
                {"params", n.params}
            };
            std::string src;
            if (n.state.is_object()) {
                if (n.state.contains("source") && n.state["source"].is_string()) src = n.state["source"].get<std::string>();
                else if (n.state.contains("code") && n.state["code"].is_string()) src = n.state["code"].get<std::string>();
            }
            if (src.empty() && n.processor && !n.processor->getProgramSource().empty())
                src = std::string(n.processor->getProgramSource());
            if (!src.empty()) {
                if (src.size() > 1600) src.resize(1600);
                jn["source"] = std::move(src);
            }
            if (n.subgraph)
                jn["subgraph"] = self(self, *n.subgraph);
            nodesArr.push_back(std::move(jn));
        }

        nlohmann::json cablesArr = nlohmann::json::array();
        for (const auto& c : d.cables()) {
            cablesArr.push_back({
                {"id", c.id},
                {"signalType", static_cast<int>(c.signalType)},
                {"srcNodeId", c.srcNodeId}, {"srcPort", c.srcPort},
                {"dstNodeId", c.dstNodeId}, {"dstPort", c.dstPort}
            });
        }
        return nlohmann::json{{"nodes", std::move(nodesArr)}, {"cables", std::move(cablesArr)}};
    };

    const auto rootGraph = outlineGraph(outlineGraph, doc);

    nlohmann::json widgetsArr = nlohmann::json::array();
    for (const auto& w : doc.scene().widgets) {
        widgetsArr.push_back({
            {"id", w.id},
            {"kind", widgetKindToStr(w.kind)},
            {"label", w.label},
            {"targetNodeId", w.binding.targetNodeId},
            {"targetParamName", w.binding.targetParamName},
            {"dawSlotIndex", w.binding.dawSlotIndex}
        });
    }

    nlohmann::json out = {
        {"name", doc.name()},
        {"author", doc.meta().author},
        {"role", doc.meta().pluginRole},
        {"nodeCount", doc.nodes().size()},
        {"cableCount", doc.cables().size()},
        {"widgetCount", doc.scene().widgets.size()},
        {"statesCount", doc.scene().states.size()},
        {"panelTitle", doc.scene().panelTitle},
        {"lookMode", doc.scene().lookMode},
        {"knobStyle", doc.scene().knobStyle},
        {"meterStyle", doc.scene().meterStyle},
        {"fontName", doc.scene().fontName},
        {"hasWoodCheeks", doc.scene().hasWoodCheeks},
        {"backgroundColor", doc.scene().backgroundColor},
        {"accentColor", doc.scene().accentColor},
        {"nodes", rootGraph["nodes"]},
        {"cables", rootGraph["cables"]},
        {"widgets", std::move(widgetsArr)}
    };
    if (!doc.scene().customFragmentShader.empty())
        out["customFragmentShader"] = doc.scene().customFragmentShader.substr(0, 1600);
    return out;
}

AssistDiffSummary AssistEngine::computeDiffSummary(
    const PatchDocument& beforeDoc,
    const PatchDocument& afterDoc,
    const nodes::NodeRegistry& /*registry*/)
{
    AssistDiffSummary diff;
    std::unordered_map<uint64_t, const NodeModel*> beforeMap;
    for (const auto& n : beforeDoc.nodes())
        beforeMap[n.id] = &n;
    std::unordered_set<uint64_t> afterIds;
    for (const auto& n : afterDoc.nodes()) {
        afterIds.insert(n.id);
        const auto it = beforeMap.find(n.id);
        if (it == beforeMap.end()) {
            ++diff.nodesAdded;
            diff.highlights.push_back("+ Node: " + n.typeId);
        } else if (it->second->typeId != n.typeId || it->second->params != n.params || it->second->bypassed != n.bypassed) {
            ++diff.nodesModified;
        }
    }
    for (const auto& n : beforeDoc.nodes()) {
        if (!afterIds.contains(n.id))
            ++diff.nodesRemoved;
    }

    if (afterDoc.cables().size() > beforeDoc.cables().size())
        diff.cablesAdded = afterDoc.cables().size() - beforeDoc.cables().size();
    if (afterDoc.scene().widgets.size() > beforeDoc.scene().widgets.size())
        diff.widgetsAdded = afterDoc.scene().widgets.size() - beforeDoc.scene().widgets.size();

    diff.widgetsStyled = afterDoc.scene().widgets.size();
    return diff;
}

AssistTurnRecord AssistEngine::applyExternalPatchJson(
    PatchDocument& targetDoc,
    const nlohmann::json& candidatePatchJson,
    std::string_view promptLabel,
    const AssistExecutionOptions& options,
    const nodes::NodeRegistry& registry)
{
    AssistTurnRecord rec;
    rec.userPrompt = std::string(promptLabel);
    rec.effort = options.effort;
    rec.parsed = parsePrompt(promptLabel, &targetDoc);

    PatchDocument beforeClone;
    beforeClone.fromJson(targetDoc.toJson(), registry);

    PatchDocument candidate;
    std::string parseErr;
    if (!candidate.fromJson(candidatePatchJson, registry, &parseErr)) {
        rec.validation.valid = false;
        rec.validation.diagnostics.push_back({ValidationSeverity::Error, "JSON_PARSE", 0, 0, 0, {}, parseErr, false});
        rec.summaryMarkdown = "Candidate patch JSON failed schema load: " + parseErr;
        return rec;
    }

    rec.validation = PatchValidator::validateAndRepair(candidate, registry, true, 3);
    rec.diff = computeDiffSummary(beforeClone, candidate, registry);

    if (!options.dryRunDiffOnly && rec.validation.sanity.compiledOk) {
        if (options.recordUndo)
            targetDoc.commitHistoryCheckpoint("Assist BYOK: " + std::string(promptLabel));
        targetDoc.fromJson(candidate.toJson(), registry);
        rec.appliedToDocument = true;
    }
    rec.summaryMarkdown = "Applied external candidate patch (" + std::to_string(candidate.nodes().size()) + " nodes, repaired "
        + std::to_string(rec.validation.autoFixedCount) + " items).";
    return rec;
}

} // namespace plugit::model
