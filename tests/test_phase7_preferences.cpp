#include <catch2/catch_test_macros.hpp>
#include "plugit/editor/StudioPreferences.h"

using namespace plugit::editor;

TEST_CASE("Phase 7: every feature flag defaults match shipped section state (7.9, 7.85)", "[phase7][prefs]")
{
    const Phase7FeatureFlags flags{};
    REQUIRE(flags.factoryPresetBank);
    REQUIRE(flags.recorder);
    REQUIRE_FALSE(flags.audioPlayer);
    REQUIRE_FALSE(flags.folderList);
    REQUIRE_FALSE(flags.mpeOut);
    REQUIRE_FALSE(flags.renderCli);
    REQUIRE_FALSE(flags.updateCheck);
    REQUIRE_FALSE(flags.crashReporter);
    REQUIRE(flags.anyEnabled());
    REQUIRE_FALSE(flags.anyUnreleasedEnabled());
}
