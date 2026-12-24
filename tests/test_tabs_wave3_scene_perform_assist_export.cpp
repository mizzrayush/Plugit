#include <catch2/catch_test_macros.hpp>
#include "plugit/editor/AssistDrawerComponent.h"
#include "plugit/editor/ExportDialogComponent.h"
#include "plugit/editor/LayoutMetrics.h"
#include "plugit/editor/SceneEditComponent.h"
#include "plugit/editor/StudioPreferences.h"
#include "plugit/export/BatchSuiteExporter.h"
#include "plugit/model/ReferenceAudioAnalyzer.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include "plugit/runtime/ScenePerformComponent.h"
#include <cmath>
#include <filesystem>
#include <vector>

using namespace plugit;

TEST_CASE("Wave 3: Scene .plugui prefab save/insert & gradient/reactive serialization", "[wave3][scene]")
{
    juce::ScopedJuceInitialiser_GUI guiInit;
    runtime::PlugitAudioProcessor proc;
    nodes::registerAllBuiltinNodes(proc.registry());

    model::SceneWidgetModel w;
    w.kind = model::SceneWidgetKind::RotaryKnob;
    w.label = "Drive";
    w.bgGradientEndColor = 0xff0d3b4cu;
    w.audioReactiveTarget = "glow";
    const uint64_t wid = proc.patchDocument().addSceneWidget(w, false);
    REQUIRE(wid != 0);

    const auto j = proc.patchDocument().toJson();
    model::PatchDocument loaded;
    std::string err;
    REQUIRE(loaded.fromJson(j, proc.registry(), &err));
    const auto* lw = loaded.scene().findWidget(wid);
    REQUIRE(lw != nullptr);
    REQUIRE(lw->bgGradientEndColor == 0xff0d3b4cu);
    REQUIRE(lw->audioReactiveTarget == "glow");

    editor::SceneEditComponent edit(proc);
    edit.setSize(1024, 640);
    const auto rep = editor::LayoutMetrics::checkVisibleChildOverlaps(edit);
    INFO("SceneEditComponent 1024x640: " << rep.firstPair);
    REQUIRE_FALSE(rep.hasOverlap);
}

TEST_CASE("Wave 3: Perform utility bar toggle & drag-to-modulate ring", "[wave3][perform]")
{
    juce::ScopedJuceInitialiser_GUI guiInit;
    runtime::PlugitAudioProcessor proc;
    nodes::registerAllBuiltinNodes(proc.registry());

    model::SceneWidgetModel knob;
    knob.kind = model::SceneWidgetKind::RotaryKnob;
    knob.label = "Cutoff";
    knob.modulationDisplay = false;
    const uint64_t wid = proc.patchDocument().addSceneWidget(knob, false);

    runtime::ScenePerformComponent perf(proc);
    perf.setSize(920, 520);
    REQUIRE(perf.utilityBarHeight() == 0); // Default OFF keeps exact viewport coords!

    perf.setUtilityBarEnabled(true);
    REQUIRE(perf.utilityBarHeight() == 26);

    REQUIRE(perf.applyPerformModDrop("LFO 1", wid));
    const auto* updated = proc.patchDocument().scene().findWidget(wid);
    REQUIRE(updated != nullptr);
    REQUIRE(updated->modulationDisplay);
}

TEST_CASE("Wave 3: ReferenceAudioAnalyzer & Assist A/B/C + selection scope", "[wave3][assist]")
{
    std::vector<float> l(4800, 0.0f), r(4800, 0.0f);
    for (size_t i = 0; i < l.size(); ++i) {
        const float env = std::exp(-static_cast<float>(i) / 1200.0f);
        l[i] = env * std::sin(static_cast<float>(6.2831853 * 440.0 * i / 48000.0));
        r[i] = -l[i] * 0.5f;
    }
    const auto feat = model::ReferenceAudioAnalyzer::analyzeStereoSamples(l.data(), r.data(), l.size(), 48000.0);
    REQUIRE(feat.valid);
    REQUIRE(feat.peak > 0.5f);
    REQUIRE(!feat.descriptorSummary.empty());

    juce::ScopedJuceInitialiser_GUI guiInit;
    runtime::PlugitAudioProcessor proc;
    nodes::registerAllBuiltinNodes(proc.registry());
    editor::StudioPreferences prefs;
    prefs.suppressDiskSave = true;

    editor::AssistDrawerComponent assist(proc, prefs);
    assist.setSize(284, 640);
    const auto rep = editor::LayoutMetrics::checkVisibleChildOverlaps(assist);
    INFO("AssistDrawer 284x640: " << rep.firstPair);
    REQUIRE_FALSE(rep.hasOverlap);

    assist.setPromptText("warm analog pad");
    assist.generateThreeCandidates();
    REQUIRE(assist.candidateCount() == 3);
    const auto repCand = editor::LayoutMetrics::checkVisibleChildOverlaps(assist);
    INFO("AssistDrawer(ABC) 284x640: " << repCand.firstPair);
    REQUIRE_FALSE(repCand.hasOverlap);
    REQUIRE(assist.applySelectedCandidate());
    REQUIRE(assist.candidateCount() == 0);
}

TEST_CASE("Wave 3: BatchSuiteExporter & ExportDialog zero-overlap check", "[wave3][export]")
{
    juce::ScopedJuceInitialiser_GUI guiInit;
    runtime::PlugitAudioProcessor proc;
    nodes::registerAllBuiltinNodes(proc.registry());

    const auto tmpDir = std::filesystem::temp_directory_path() / "plugit_wave3_suite_test";
    std::error_code ec;
    std::filesystem::remove_all(tmpDir, ec);
    std::filesystem::create_directories(tmpDir, ec);

    model::PatchDocument d;
    d.loadDefaultSubtractiveSynth(proc.registry());
    d.exportConfig().pluginName = "SuiteSynthA";
    d.exportConfig().manufacturerCode = "Plgt";
    d.exportConfig().pluginCode = "SsyA";
    const auto p1 = tmpDir / "synth_a.plugit";
    REQUIRE(d.saveToFile(p1.string()));

    const auto res = exporter::BatchSuiteExporter::exportSuite(
        {p1}, tmpDir / "out", "TestSuite", "Plugit", proc.registry());
    REQUIRE(std::filesystem::exists(res.suiteIssPath));
    std::filesystem::remove_all(tmpDir, ec);

    editor::ExportDialogComponent dlg(proc);
    dlg.setSize(960, 720);
    REQUIRE_FALSE(dlg.hasVisibleChildOverlap());
    dlg.setPackagingPanelExpanded(true);
    dlg.setSize(960, 760);
    REQUIRE_FALSE(dlg.hasVisibleChildOverlap());
}
