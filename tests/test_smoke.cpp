#include <catch2/catch_test_macros.hpp>
#include "plugit/core/CoreVersion.h"
#include "plugit/nodes/NodeRegistry.h"
#include "plugit/model/PatchDocument.h"
#include "plugit/export/ExportPlanner.h"

TEST_CASE("Phase 0 core layers link and expose invariants", "[phase0][smoke]")
{
    REQUIRE(plugit::core::getCoreAbiVersion() == 1);
    REQUIRE(plugit::core::kSubBlockSize == 64);
    REQUIRE(plugit::core::kMaxPolyVoices == 128);
    REQUIRE(plugit::core::kMaxStudioDawParameters == 128);

    plugit::nodes::NodeRegistry registry;
    REQUIRE(registry.count() == 0);

    plugit::model::PatchDocument doc;
    REQUIRE(doc.schemaVersion() == 1);

    plugit::exporter::ExportPlanner planner;
    REQUIRE(planner.isReady());
}
