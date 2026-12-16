#include <catch2/catch_test_macros.hpp>
#include "plugit/editor/AssistDrawerComponent.h"
#include "plugit/editor/LocalGgufClient.h"
#include "plugit/editor/SettingsAiAssistTab.h"
#include "plugit/nodes/CoreNodes.h"
#include <filesystem>

using namespace plugit::editor;
using namespace plugit::model;

TEST_CASE("LocalGgufClient detects placeholder model.gguf safely and probes GPU/CPU hardware", "[assist][local_llm]")
{
    const auto repoModel = std::filesystem::path(PLUGIT_REPO_ROOT) / "assets" / "models" / "model.gguf";
    const auto info = LocalGgufClient::inspectModelFile(repoModel);
    REQUIRE(info.exists);
    REQUIRE(info.validMagic);
    REQUIRE(info.version == 3);
    REQUIRE(info.tensorCount == 0);
    REQUIRE(info.isPlaceholder);

    StudioPreferences prefs;
    prefs.assistLocalModelPath = repoModel.string();
    REQUIRE_FALSE(LocalGgufClient::isRealModelReady(prefs));

    prefs.assistLocalGpuMode = "Auto";
    const auto hwAuto = LocalGgufClient::probeHardwareStatus(prefs);
    REQUIRE(hwAuto.cpuThreads >= 2);
    REQUIRE_FALSE(hwAuto.summaryText.empty());

    prefs.assistLocalGpuMode = "CPU";
    const auto hwCpu = LocalGgufClient::probeHardwareStatus(prefs);
    REQUIRE_FALSE(hwCpu.willUseGpu);
    REQUIRE(hwCpu.effectiveGpuLayers == 0);
}

TEST_CASE("AssistDrawerComponent & SettingsAiAssistTab support Local/Det/Cloud and New/Edit/UI cleanly without clutter",
          "[assist][local_llm]")
{
    juce::ScopedJuceInitialiser_GUI gui;
    plugit::runtime::PlugitAudioProcessor proc;
    plugit::nodes::registerAllBuiltinNodes(proc.registry());

    StudioPreferences prefs;
    prefs.suppressDiskSave = true;
    const auto repoModel = std::filesystem::path(PLUGIT_REPO_ROOT) / "assets" / "models" / "model.gguf";
    prefs.assistLocalModelPath = repoModel.string();
    prefs.assistEngineMode = "Local";
    prefs.assistEditScope = static_cast<int>(AssistEditScope::UiAndShaderOnly);

    AssistDrawerComponent drawer(proc, prefs);
    drawer.setSize(320, 620);
    REQUIRE(drawer.getWidth() == 320);
    REQUIRE(drawer.getHeight() == 620);

    drawer.setEngineMode("Local");
    REQUIRE(prefs.assistEngineMode == "Local");
    drawer.setEditScope(AssistEditScope::BackendDspOnly);
    REQUIRE(prefs.assistEditScope == static_cast<int>(AssistEditScope::BackendDspOnly));
    drawer.setEditScope(AssistEditScope::ModifyCurrent);
    REQUIRE(prefs.assistEditScope == static_cast<int>(AssistEditScope::ModifyCurrent));

    // Verify all bottom drawer controls have readable non-overlapping bounds at standard narrow drawer width (284px)
    drawer.setSize(284, 640);
    std::vector<juce::Rectangle<int>> visibleBoxes;
    for (int i = 0; i < drawer.getNumChildComponents(); ++i) {
        const auto* c = drawer.getChildComponent(i);
        if (c && c->isVisible() && !c->getBounds().isEmpty()) {
            REQUIRE(c->getX() >= 0);
            REQUIRE(c->getRight() <= drawer.getWidth());
            REQUIRE(c->getY() >= 0);
            REQUIRE(c->getBottom() <= drawer.getHeight());
            if (c->getHeight() <= 30) {
                for (const auto& prev : visibleBoxes)
                    REQUIRE_FALSE(c->getBounds().intersects(prev));
                visibleBoxes.push_back(c->getBounds());
            }
        }
    }
    drawer.setSize(320, 620);

    // Submitting a prompt in Local mode with dummy placeholder falls back cleanly to Deterministic without crash!
    drawer.setPromptText("Build a glassy ambient pad");
    drawer.submitPrompt(false);
    REQUIRE_FALSE(drawer.history().empty());

    SettingsAiAssistTab settingsTab(prefs, proc);
    settingsTab.setSize(640, 440);
    for (int i = 0; i < settingsTab.getNumChildComponents(); ++i) {
        const auto* c = settingsTab.getChildComponent(i);
        REQUIRE(c->getY() >= 0);
        REQUIRE(c->getBottom() <= settingsTab.getHeight());
    }
    settingsTab.applyPreferences();
}
