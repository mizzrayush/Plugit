#pragma once
#include "plugit/core/datit/DatitCompilerFrontend.h"
#include "plugit/model/PatchDocument.h"
#include "plugit/nodes/NodeRegistry.h"
#include <string>
#include <string_view>
#include <vector>

namespace plugit::model {

struct DatitSyncReport {
    bool success = false;
    bool fullSync = true;
    size_t nodesSynced = 0;
    size_t cablesSynced = 0;
    std::vector<std::string> warnings;
    std::string datitSource;
};

// Bidirectional AST <-> Visual Subgraph synchronization between Datit code and PatchDocument graphs.
class DatitAstSync {
public:
    [[nodiscard]] static DatitSyncReport exportGraphToDatit(const PatchDocument& doc);

    [[nodiscard]] static DatitSyncReport importDatitToGraph(
        std::string_view source,
        PatchDocument& targetDoc,
        const nodes::NodeRegistry& registry,
        bool replaceDocument = true);
};

} // namespace plugit::model
