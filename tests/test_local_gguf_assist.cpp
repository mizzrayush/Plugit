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

TEST_CASE("AssistDrawerComponent records Invalid response in chat without touching patch across all scopes",
          "[assist][local_llm]")
{
    juce::ScopedJuceInitialiser_GUI gui;
    plugit::runtime::PlugitAudioProcessor proc;
    plugit::nodes::registerAllBuiltinNodes(proc.registry());

    StudioPreferences prefs;
    prefs.suppressDiskSave = true;
    AssistDrawerComponent drawer(proc, prefs);
    drawer.setSize(320, 620);

    const uint64_t revBefore = proc.patchDocument().changeRevision();
    const size_t nodesBefore = proc.patchDocument().nodes().size();

    const AssistEditScope allScopes[] = {
        AssistEditScope::CreateNew,
        AssistEditScope::ModifyCurrent,
        AssistEditScope::UiAndShaderOnly,
        AssistEditScope::BackendDspOnly,
    };

    for (auto sc : allScopes) {
        AssistExecutionOptions opts;
        opts.scope = sc;
        ByokResponse badResp;
        badResp.usedRemote = true;
        badResp.success = false;
        badResp.diagnostic = "Model returned plain prose/hallucination";
        drawer.handleAsyncResponse("tweak cutoff", opts, false, false, badResp);

        REQUIRE(proc.patchDocument().changeRevision() == revBefore);
        REQUIRE(proc.patchDocument().nodes().size() == nodesBefore);
        REQUIRE_FALSE(drawer.history().empty());
        const auto& last = drawer.history().back();
        REQUIRE_FALSE(last.appliedToDocument);
        REQUIRE_FALSE(last.validation.valid);
        REQUIRE(last.summaryMarkdown.find("Invalid response") != std::string::npos);
        REQUIRE(last.summaryMarkdown.find("Local Model") != std::string::npos);
        REQUIRE(last.summaryMarkdown.find("Deterministic") != std::string::npos);
    }

    // Also reject structurally broken JSON even if extractCandidatePatchJson succeeded
    AssistExecutionOptions editOpts;
    editOpts.scope = AssistEditScope::ModifyCurrent;
    ByokResponse brokenJsonResp;
    brokenJsonResp.usedRemote = true;
    brokenJsonResp.success = true;
    brokenJsonResp.candidatePatchJson = {{"graph", {{"nodes", "not_an_array"}}}};
    drawer.handleAsyncResponse("broken graph json", editOpts, false, true, brokenJsonResp);

    REQUIRE(proc.patchDocument().changeRevision() == revBefore);
    REQUIRE(drawer.history().back().summaryMarkdown.find("Invalid response") != std::string::npos);
    REQUIRE(drawer.history().back().summaryMarkdown.find("Deterministic") != std::string::npos);
}
