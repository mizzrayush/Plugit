#pragma once
#include "plugit/nodes/NodeRegistry.h"
#include <string>
#include <string_view>
#include <vector>

namespace plugit::editor {

enum class NodeCatalogFacet : uint8_t {
    All = 0,
    ContainersAndPoly,
    WirelessBuses,
    OscAndInstruments,
    FiltersAndEq,
    EffectsAndReverb,
    ModAndMicrotonal,
    MidiAndGenerative,
    CompositionAndSeq,
    RoutingAndLogic,
    AnalysisAndSystem
};

struct RankedNodeHit {
    const nodes::NodeMetadata* meta = nullptr;
    int score = 0;
};

class NodeCatalogSearchFilter {
public:
    [[nodiscard]] static bool matchesFacet(const nodes::NodeMetadata& meta, NodeCatalogFacet facet) noexcept;
    [[nodiscard]] static int fuzzyScore(std::string_view query, const nodes::NodeMetadata& meta) noexcept;

    [[nodiscard]] static std::vector<RankedNodeHit> search(
        const nodes::NodeRegistry& registry,
        std::string_view query,
        NodeCatalogFacet facet = NodeCatalogFacet::All);
};

} // namespace plugit::editor
