#pragma once
#include "plugit/model/PatchDocument.h"
#include <nlohmann/json.hpp>
#include <cstdint>
#include <string>
#include <vector>

namespace plugit::model {

struct PatchParamChange {
    uint64_t nodeId = 0;
    std::string nodeLabel;
    std::string typeId;
    std::string paramName;
    float beforeValue = 0.0f;
    float afterValue = 0.0f;
};

struct PatchNodeSummary {
    uint64_t nodeId = 0;
    std::string typeId;
    std::string label;
};

struct PatchCableSummary {
    uint64_t cableId = 0;
    core::SignalType signalType = core::SignalType::Audio;
    uint64_t srcNodeId = 0;
    uint32_t srcPort = 0;
    uint64_t dstNodeId = 0;
    uint32_t dstPort = 0;
};

struct PatchDiffReport {
    bool identical = true;
    std::string beforeName;
    std::string afterName;
    std::vector<PatchNodeSummary> addedNodes;
    std::vector<PatchNodeSummary> removedNodes;
    std::vector<PatchParamChange> paramChanges;
    std::vector<PatchCableSummary> addedCables;
    std::vector<PatchCableSummary> removedCables;
    size_t sceneWidgetsBefore = 0;
    size_t sceneWidgetsAfter = 0;
    int busNodesDelta = 0;

    [[nodiscard]] nlohmann::json toJson() const;
    [[nodiscard]] std::string formatSummary() const;
};

class PatchDiffEngine6B {
public:
    [[nodiscard]] static PatchDiffReport diff(
        const PatchDocument& before,
        const PatchDocument& after);
};

} // namespace plugit::model
