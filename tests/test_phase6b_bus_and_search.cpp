#include <catch2/catch_test_macros.hpp>
#include <juce_events/juce_events.h>
#include "plugit/editor/BusMonitorDrawer.h"
#include "plugit/editor/NodeCatalogSearchFilter.h"
#include "plugit/model/PatchDocument.h"
#include "plugit/nodes/CoreNodes.h"
#include <memory>

using namespace plugit::core;
using namespace plugit::editor;
using namespace plugit::model;
using namespace plugit::nodes;

namespace {
struct BusSearchJuceGuard {
    std::unique_ptr<juce::ScopedJuceInitialiser_GUI> init;
    BusSearchJuceGuard()
    {
        if (juce::MessageManager::getInstanceWithoutCreating() == nullptr)
            init = std::make_unique<juce::ScopedJuceInitialiser_GUI>();
    }
};
} // namespace

TEST_CASE("Phase 6B Search: NodeCatalogSearchFilter fuzzy ranking & facet partitioning across 591 nodes", "[phase6b][search]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    const auto allHits = NodeCatalogSearchFilter::search(reg, "", NodeCatalogFacet::All);
    REQUIRE(allHits.size() >= 590);

    // Every facet matches a clean non-empty subset
    for (const auto facet : {
             NodeCatalogFacet::ContainersAndPoly,
             NodeCatalogFacet::WirelessBuses,
             NodeCatalogFacet::OscAndInstruments,
             NodeCatalogFacet::FiltersAndEq,
             NodeCatalogFacet::EffectsAndReverb,
             NodeCatalogFacet::ModAndMicrotonal,
             NodeCatalogFacet::MidiAndGenerative,
             NodeCatalogFacet::CompositionAndSeq,
             NodeCatalogFacet::RoutingAndLogic,
             NodeCatalogFacet::AnalysisAndSystem,
         }) {
        const auto hits = NodeCatalogSearchFilter::search(reg, "", facet);
        REQUIRE_FALSE(hits.empty());
    }

    // Specific fuzzy queries rank expected nodes cleanly near top
    const auto convHits = NodeCatalogSearchFilter::search(reg, "convolver", NodeCatalogFacet::EffectsAndReverb);
    REQUIRE_FALSE(convHits.empty());
    REQUIRE(convHits[0].meta->typeId == "fx.convolver");

    const auto shimHits = NodeCatalogSearchFilter::search(reg, "shimmer", NodeCatalogFacet::All);
    REQUIRE_FALSE(shimHits.empty());

    const auto busHits = NodeCatalogSearchFilter::search(reg, "send_audio", NodeCatalogFacet::WirelessBuses);
    REQUIRE(busHits.size() >= 2);
}

TEST_CASE("Phase 6B BusMonitor: Detects paired global/local buses & orphan transmitters/receivers", "[phase6b][busmonitor]")
{
    BusSearchJuceGuard juceGuard;
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    PatchDocument doc;
    const uint64_t txA = doc.addNode(reg, "bus.send_audio", 80, 80, false);
    const uint64_t rxA = doc.addNode(reg, "bus.recv_audio", 240, 80, false);
    const uint64_t orphanCv = doc.addNode(reg, "bus.send_cv", 80, 220, false);
    doc.setNodeParam(txA, "channel", 2.0f, false);
    doc.setNodeParam(rxA, "channel", 2.0f, false);
    doc.setNodeParam(orphanCv, "channel", 5.0f, false);

    // Nested local sub-bus inside mod.module
    const uint64_t modId = doc.addNode(reg, "mod.module", 400, 120, false);
    if (auto* mn = doc.findNode(modId); mn && mn->subgraph) {
        mn->subgraph->addNode(reg, "sub.send_midi", 80, 80, false);
        mn->subgraph->addNode(reg, "sub.recv_midi", 240, 80, false);
    }

    const auto rows = BusMonitorDrawer::analyzeDocument(doc);
    REQUIRE(rows.size() == 3);

    int pairedCount = 0;
    int orphanCount = 0;
    for (const auto& r : rows) {
        if (r.isPaired()) ++pairedCount;
        if (r.isOrphan()) ++orphanCount;
    }
    REQUIRE(pairedCount == 2); // bus.send/recv_audio ch 2 + sub.send/recv_midi ch 0
    REQUIRE(orphanCount == 1); // bus.send_cv ch 5 has 0 receivers

    BusMonitorDrawer drawer(doc);
    drawer.setSize(320, 400);
    drawer.refreshFromDocument(doc);
}
