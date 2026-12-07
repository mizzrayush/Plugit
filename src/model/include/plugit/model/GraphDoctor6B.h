#pragma once
#include "plugit/model/PatchDocument.h"
#include "plugit/nodes/NodeRegistry.h"
#include <cstdint>
#include <string>
#include <vector>

namespace plugit::model {

struct GraphDoctorIssue {
    enum class Severity : uint8_t { Info = 0, Warning = 1, Error = 2 };

    Severity severity = Severity::Warning;
    std::string code;
    uint64_t nodeId = 0;
    uint64_t cableId = 0;
    std::string title;
    std::string detail;
    bool fixable = false;
};

struct GraphBusPairingSummary {
    bool isLocalSubBus = false;
    core::SignalType signalType = core::SignalType::Audio;
    int channel = 0;
    int senderCount = 0;
    int receiverCount = 0;
};

struct GraphDoctorReport {
    bool healthy = true;
    size_t nodeCount = 0;
    size_t cableCount = 0;
    size_t errorCount = 0;
    size_t warningCount = 0;
    size_t infoCount = 0;
    size_t fixableCount = 0;
    int estimatedTotalVoices = 0;
    int maxOversampleFactor = 1;
    double estimatedCpuWeight = 0.0;
    uint32_t feedbackCycleCount = 0;
    std::vector<GraphDoctorIssue> issues;
    std::vector<GraphBusPairingSummary> busPairings;

    [[nodiscard]] std::string formatTextReport() const;
};

struct GraphAutoFixResult {
    size_t duplicateCablesRemoved = 0;
    size_t paramsClamped = 0;
    size_t audioOutWired = 0;
    bool modified = false;
};

class GraphDoctor6B {
public:
    [[nodiscard]] static GraphDoctorReport analyze(
        const PatchDocument& doc,
        const nodes::NodeRegistry& registry);

    static GraphAutoFixResult applyAutoFixes(
        PatchDocument& doc,
        const nodes::NodeRegistry& registry,
        bool recordUndo = true);
};

} // namespace plugit::model
