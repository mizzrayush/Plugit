#include "plugit/model/PatchDiffEngine6B.h"
#include <cmath>
#include <sstream>
#include <unordered_map>

namespace plugit::model {
namespace {

bool isWirelessBusType(const std::string& typeId)
{
    return typeId.rfind("bus.send_", 0) == 0 || typeId.rfind("bus.recv_", 0) == 0
        || typeId.rfind("sub.send_", 0) == 0 || typeId.rfind("sub.recv_", 0) == 0;
}

std::string cableSigKey(const CableModel& c)
{
    return std::to_string(static_cast<int>(c.signalType)) + ":"
         + std::to_string(c.srcNodeId) + "." + std::to_string(c.srcPort)
         + "->" + std::to_string(c.dstNodeId) + "." + std::to_string(c.dstPort);
}

} // namespace

nlohmann::json PatchDiffReport::toJson() const
{
    nlohmann::json addN = nlohmann::json::array();
    for (const auto& n : addedNodes)
        addN.push_back({{"id", n.nodeId}, {"typeId", n.typeId}, {"label", n.label}});

    nlohmann::json remN = nlohmann::json::array();
    for (const auto& n : removedNodes)
        remN.push_back({{"id", n.nodeId}, {"typeId", n.typeId}, {"label", n.label}});

    nlohmann::json pChg = nlohmann::json::array();
    for (const auto& p : paramChanges) {
        pChg.push_back({
            {"nodeId", p.nodeId}, {"typeId", p.typeId}, {"param", p.paramName},
            {"before", p.beforeValue}, {"after", p.afterValue}
        });
    }

    nlohmann::json addC = nlohmann::json::array();
    for (const auto& c : addedCables) {
        addC.push_back({
            {"id", c.cableId}, {"srcNode", c.srcNodeId}, {"srcPort", c.srcPort},
            {"dstNode", c.dstNodeId}, {"dstPort", c.dstPort}
        });
    }

    nlohmann::json remC = nlohmann::json::array();
    for (const auto& c : removedCables) {
        remC.push_back({
            {"id", c.cableId}, {"srcNode", c.srcNodeId}, {"srcPort", c.srcPort},
            {"dstNode", c.dstNodeId}, {"dstPort", c.dstPort}
        });
    }

    return nlohmann::json{
        {"identical", identical},
        {"beforeName", beforeName},
        {"afterName", afterName},
        {"addedNodes", std::move(addN)},
        {"removedNodes", std::move(remN)},
        {"paramChanges", std::move(pChg)},
        {"addedCables", std::move(addC)},
        {"removedCables", std::move(remC)},
        {"sceneWidgetsBefore", sceneWidgetsBefore},
        {"sceneWidgetsAfter", sceneWidgetsAfter},
        {"busNodesDelta", busNodesDelta}
    };
}

std::string PatchDiffReport::formatSummary() const
{
    std::ostringstream os;
    os << "Patch Diff: '" << beforeName << "' -> '" << afterName << "'\n";
    os << "  Status: " << (identical ? "IDENTICAL" : "CHANGED")
       << " | +Nodes: " << addedNodes.size()
       << " | -Nodes: " << removedNodes.size()
       << " | Params Changed: " << paramChanges.size()
       << " | +Cables: " << addedCables.size()
       << " | -Cables: " << removedCables.size()
       << " | Scene Widgets: " << sceneWidgetsBefore << " -> " << sceneWidgetsAfter
       << " | Bus Delta: " << busNodesDelta << "\n";
    for (const auto& n : addedNodes)
        os << "  + Node #" << n.nodeId << " (" << n.typeId << ")\n";
    for (const auto& n : removedNodes)
        os << "  - Node #" << n.nodeId << " (" << n.typeId << ")\n";
    for (const auto& p : paramChanges) {
        os << "  ~ Param #" << p.nodeId << " " << p.typeId << "." << p.paramName
           << ": " << p.beforeValue << " -> " << p.afterValue << "\n";
    }
    return os.str();
}

PatchDiffReport PatchDiffEngine6B::diff(
    const PatchDocument& before,
    const PatchDocument& after)
{
    PatchDiffReport rep;
    rep.beforeName = before.meta().name;
    rep.afterName = after.meta().name;
    rep.sceneWidgetsBefore = before.scene().widgets.size();
    rep.sceneWidgetsAfter = after.scene().widgets.size();

    std::unordered_map<uint64_t, const NodeModel*> beforeNodes, afterNodes;
    int busBefore = 0, busAfter = 0;
    for (const auto& n : before.nodes()) {
        beforeNodes[n.id] = &n;
        if (isWirelessBusType(n.typeId)) ++busBefore;
    }
    for (const auto& n : after.nodes()) {
        afterNodes[n.id] = &n;
        if (isWirelessBusType(n.typeId)) ++busAfter;
    }
    rep.busNodesDelta = busAfter - busBefore;

    for (const auto& n : after.nodes()) {
        auto it = beforeNodes.find(n.id);
        if (it == beforeNodes.end() || it->second->typeId != n.typeId) {
            rep.addedNodes.push_back({n.id, n.typeId, n.label});
        } else {
            const auto* oldN = it->second;
            for (const auto& [k, vNew] : n.params) {
                const auto oit = oldN->params.find(k);
                if (oit == oldN->params.end()) {
                    rep.paramChanges.push_back({n.id, n.label, n.typeId, k, 0.0f, vNew});
                } else if (std::abs(oit->second - vNew) > 1.0e-5f) {
                    rep.paramChanges.push_back({n.id, n.label, n.typeId, k, oit->second, vNew});
                }
            }
            for (const auto& [k, vOld] : oldN->params) {
                if (n.params.find(k) == n.params.end())
                    rep.paramChanges.push_back({n.id, n.label, n.typeId, k, vOld, 0.0f});
            }
        }
    }

    for (const auto& n : before.nodes()) {
        auto it = afterNodes.find(n.id);
        if (it == afterNodes.end() || it->second->typeId != n.typeId)
            rep.removedNodes.push_back({n.id, n.typeId, n.label});
    }

    std::unordered_map<std::string, const CableModel*> beforeCables, afterCables;
    for (const auto& c : before.cables()) beforeCables[cableSigKey(c)] = &c;
    for (const auto& c : after.cables()) afterCables[cableSigKey(c)] = &c;

    for (const auto& c : after.cables()) {
        if (beforeCables.find(cableSigKey(c)) == beforeCables.end())
            rep.addedCables.push_back({c.id, c.signalType, c.srcNodeId, c.srcPort, c.dstNodeId, c.dstPort});
    }
    for (const auto& c : before.cables()) {
        if (afterCables.find(cableSigKey(c)) == afterCables.end())
            rep.removedCables.push_back({c.id, c.signalType, c.srcNodeId, c.srcPort, c.dstNodeId, c.dstPort});
    }

    rep.identical = rep.addedNodes.empty() && rep.removedNodes.empty()
                 && rep.paramChanges.empty() && rep.addedCables.empty()
                 && rep.removedCables.empty()
                 && rep.sceneWidgetsBefore == rep.sceneWidgetsAfter;
    return rep;
}

} // namespace plugit::model
