#include <catch2/catch_test_macros.hpp>
#include "plugit/editor/AssistByokClient.h"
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
#include "plugit/runtime/WidgetRenderer.h"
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

TEST_CASE("Wave 3 rectification: Sel mode locks unselected widgets/nodes and payloads carry context", "[wave3][assist][sel]")
{
    juce::ScopedJuceInitialiser_GUI gui;
    runtime::PlugitAudioProcessor proc;
    nodes::registerAllBuiltinNodes(proc.registry());

    // 1. AssistDrawerComponent keeps node and widget selections independent
    editor::StudioPreferences prefs;
    prefs.suppressDiskSave = true;
    editor::AssistDrawerComponent drawer(proc, prefs);
    drawer.setRestrictToSelection(true);
    drawer.setSelectedNodeIds({1, 2});
    drawer.setSelectedWidgetIds({10, 20, 30});
    REQUIRE(drawer.lastSwatchActionText().contains("2 node(s)"));
    REQUIRE(drawer.lastSwatchActionText().contains("3 widget(s)"));
    drawer.setSelectedNodeIds({});
    REQUIRE(drawer.lastSwatchActionText().contains("3 widget(s)"));
    REQUIRE_FALSE(drawer.lastSwatchActionText().contains("node(s)"));

    // 2. Build a patch with 2 nodes + 2 widgets for hard Sel-mode isolation tests
    model::PatchDocument doc;
    doc.clear(false);
    const uint64_t n1 = doc.addNode(proc.registry(), "osc.basic", 60.0f, 80.0f, false);
    const uint64_t n2 = doc.addNode(proc.registry(), "core.audio_out", 280.0f, 80.0f, false);
    doc.addCable(core::SignalType::Audio, n1, 0, n2, 0, false);
    doc.setNodeParam(n1, "level", 0.5f);

    model::SceneWidgetModel w1;
    w1.id = 101; w1.kind = model::SceneWidgetKind::RotaryKnob; w1.label = "KeepMe";
    w1.x = 40; w1.y = 60; w1.w = 88; w1.h = 104; w1.accentColor = 0xff38bdf8u;
    model::SceneWidgetModel w2 = w1;
    w2.id = 102; w2.label = "EditMe"; w2.x = 180;
    doc.scene().widgets = {w1, w2};

    // 2a. Widget-only Sel lock: AI tries to rename both widgets and delete n1
    const nlohmann::json badWidgetDelta = nlohmann::json::parse(R"json({
        "partial": true,
        "removeNodeIds": [1],
        "scene": {
            "widgets": [
                {"id": 101, "kind": "RotaryKnob", "label": "HACKED", "bounds": {"x": 40, "y": 60, "w": 88, "h": 104}},
                {"id": 102, "kind": "RotaryKnob", "label": "Renamed", "bounds": {"x": 180, "y": 60, "w": 88, "h": 104}}
            ]
        }
    })json");
    model::AssistExecutionOptions wOpts;
    wOpts.scope = model::AssistEditScope::UiAndShaderOnly;
    wOpts.restrictToSelection = true;
    wOpts.selectedWidgetIds = {102};
    model::PatchDocument wDoc;
    REQUIRE(wDoc.fromJson(doc.toJson(), proc.registry()));
    const auto wRec = model::AssistEngine::applyExternalPatchJson(wDoc, badWidgetDelta, "rename selected knob", wOpts, proc.registry());
    REQUIRE(wRec.appliedToDocument);
    REQUIRE(wDoc.findNode(n1) != nullptr);
    REQUIRE(wDoc.scene().findWidget(101)->label == "KeepMe");
    REQUIRE(wDoc.scene().findWidget(102)->label == "Renamed");

    // 2b. Node-only Sel lock (BackendDspOnly graph swap): AI tries to modify both nodes and wipe scene widgets
    const std::string nodeDeltaStr = std::string(R"json({"partial":true,"graph":{"nodes":[{"id":)json")
        + std::to_string(n1) + R"json(,"typeId":"osc.basic","label":"OscNew","pos":{"x":60,"y":80},"params":{"level":0.9}},{"id":)json"
        + std::to_string(n2) + R"json(,"typeId":"core.audio_out","label":"OutHacked","pos":{"x":280,"y":80}}]},"scene":{"widgets":[]}})json";
    const nlohmann::json nodeDelta = nlohmann::json::parse(nodeDeltaStr);
    model::AssistExecutionOptions nOpts;
    nOpts.scope = model::AssistEditScope::BackendDspOnly;
    nOpts.restrictToSelection = true;
    nOpts.selectedNodeIds = {n1};
    model::PatchDocument nDoc;
    REQUIRE(nDoc.fromJson(doc.toJson(), proc.registry()));
    const auto nRec = model::AssistEngine::applyExternalPatchJson(nDoc, nodeDelta, "boost osc level", nOpts, proc.registry());
    REQUIRE(nRec.appliedToDocument);
    REQUIRE(nDoc.findNode(n1)->label == "OscNew");
    REQUIRE(nDoc.findNode(n2)->label == "Audio Out");
    REQUIRE(nDoc.scene().widgets.size() == 2u);

    // 2c. Node-only Sel lock (ModifyCurrent paramUpdates): only selected n1 updates; unselected n2 stays unchanged
    const std::string puStr = std::string(R"json({"partial":true,"paramUpdates":[{"id":)json")
        + std::to_string(n1) + R"json(,"params":{"level":0.9}},{"id":)json"
        + std::to_string(n2) + R"json(,"params":{"gain":0.1}}]})json";
    const nlohmann::json puDelta = nlohmann::json::parse(puStr);
    model::AssistExecutionOptions puOpts;
    puOpts.scope = model::AssistEditScope::ModifyCurrent;
    puOpts.restrictToSelection = true;
    puOpts.selectedNodeIds = {n1};
    model::PatchDocument puDoc;
    REQUIRE(puDoc.fromJson(doc.toJson(), proc.registry()));
    const float origOutGain = puDoc.findNode(n2)->params.at("gain");
    const auto puRec = model::AssistEngine::applyExternalPatchJson(puDoc, puDelta, "boost osc level", puOpts, proc.registry());
    REQUIRE(puRec.appliedToDocument);
    REQUIRE(std::abs(puDoc.findNode(n1)->params.at("level") - 0.9f) < 0.01f);
    REQUIRE(std::abs(puDoc.findNode(n2)->params.at("gain") - origOutGain) < 0.001f);

    // 3. AssistByokClient payload carries selectionScope, attachedAudioRef, recentTurns
    model::AssistExecutionOptions pOpts;
    pOpts.scope = model::AssistEditScope::ModifyCurrent;
    pOpts.restrictToSelection = true;
    pOpts.selectedNodeIds = {n1};
    pOpts.selectedWidgetIds = {102};
    pOpts.attachedAudioDescriptor = "warm analog bass, centroid 420Hz";
    pOpts.conversationHistory = {{"make pad", "Added pad"}};
    const auto payload = editor::AssistByokClient::buildStructuredRequestPayload(prefs, "tweak cutoff", doc, pOpts);
    REQUIRE(payload.contains("selectionScope"));
    REQUIRE(payload["selectionScope"]["nodeIds"].size() == 1u);
    REQUIRE(payload["selectionScope"]["widgetIds"].size() == 1u);
    REQUIRE(payload.value("attachedAudioRef", "") == "warm analog bass, centroid 420Hz");
    REQUIRE(payload.contains("recentTurns"));
    REQUIRE(payload["recentTurns"].size() == 1u);
}

TEST_CASE("Wave 3 rectification: WidgetRenderer paints gradient and audio-reactive targets cleanly", "[wave3][ui][render]")
{
    juce::ScopedJuceInitialiser_GUI gui;
    runtime::PlugitAudioProcessor proc;
    nodes::registerAllBuiltinNodes(proc.registry());

    core::VisualTelemetryFrame tele{};
    tele.peakL = 0.85f;
    tele.peakR = 0.72f;

    model::SceneWidgetModel kw;
    kw.id = 1;
    kw.kind = model::SceneWidgetKind::RotaryKnob;
    kw.label = "React";
    kw.x = 20; kw.y = 20; kw.w = 88; kw.h = 104;
    kw.bgColor = 0xff142030u;
    kw.bgGradientEndColor = 0xff0d3b4cu;
    kw.accentColor = 0xff38bdf8u;

    for (const char* target : {"", "glow", "accent", "scale"}) {
        kw.audioReactiveTarget = target;
        juce::Image img(juce::Image::ARGB, 140, 150, true);
        {
            juce::Graphics g(img);
            runtime::ScenePaintContext ctx{proc, proc.patchDocument(), false, 0, -1, &tele, 0.25f};
            runtime::paintSceneWidget(g, kw, ctx);
        }
        bool drewAny = false;
        const juce::Image::BitmapData bd(img, juce::Image::BitmapData::readOnly);
        for (int y = 20; y < 124 && !drewAny; y += 8)
            for (int x = 20; x < 108 && !drewAny; x += 8)
                if (bd.getPixelColour(x, y).getAlpha() > 0) drewAny = true;
        REQUIRE(drewAny);
    }

    // Utility bar armed-mod hint path renders cleanly at wide width without throwing
    runtime::ScenePerformComponent perf(proc);
    perf.setUtilityBarEnabled(true);
    perf.setSize(920, 520);
    REQUIRE(perf.utilityBarHeight() == 26);
    juce::Image barImg(juce::Image::ARGB, 920, 40, true);
    juce::Graphics bg(barImg);
    perf.paint(bg);
}
