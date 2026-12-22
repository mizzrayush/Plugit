#include <catch2/catch_test_macros.hpp>
#include "plugit/editor/AssistDrawerComponent.h"
#include "plugit/editor/LocalGgufClient.h"
#include "plugit/editor/LocalGgufLoraOrchestrator.h"
#include "plugit/editor/SettingsAiAssistTab.h"
#include "plugit/model/McpDocsIndex.h"
#include "plugit/nodes/CoreNodes.h"
#include <fstream>
#include <filesystem>

using namespace plugit::editor;
using namespace plugit::model;

namespace {
std::filesystem::path writeDummyGgufTemp()
{
    const auto p = std::filesystem::temp_directory_path() / "plugit_dummy_placeholder_test.gguf";
    std::ofstream ofs(p, std::ios::binary | std::ios::trunc);
    // "GGUF", version=3, tensor_count=0, kv_count=0
    const uint8_t hdr[24] = { 'G','G','U','F', 3,0,0,0, 0,0,0,0,0,0,0,0, 0,0,0,0,0,0,0,0 };
    ofs.write(reinterpret_cast<const char*>(hdr), sizeof(hdr));
    return p;
}
} // namespace

TEST_CASE("LocalGgufClient inspects GGUF files cleanly and probes GPU/CPU hardware", "[assist][local_llm]")
{
    const auto dummyModel = writeDummyGgufTemp();
    const auto dInfo = LocalGgufClient::inspectModelFile(dummyModel);
    REQUIRE(dInfo.exists);
    REQUIRE(dInfo.validMagic);
    REQUIRE(dInfo.version == 3);
    REQUIRE(dInfo.tensorCount == 0);
    REQUIRE(dInfo.isPlaceholder);

    StudioPreferences prefs;
    prefs.assistLocalModelPath = dummyModel.string();
    REQUIRE_FALSE(LocalGgufClient::isRealModelReady(prefs));

    const auto repoModel = std::filesystem::path(PLUGIT_REPO_ROOT) / "assets" / "models" / "model.gguf";
    const auto rInfo = LocalGgufClient::inspectModelFile(repoModel);
    REQUIRE(rInfo.exists);
    REQUIRE(rInfo.validMagic);
    prefs.assistLocalModelPath = repoModel.string();
    REQUIRE(LocalGgufClient::isRealModelReady(prefs) == !rInfo.isPlaceholder);
    INFO("assets/models/model.gguf -> version=" << rInfo.version << " tensors=" << rInfo.tensorCount << " real=" << !rInfo.isPlaceholder);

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
    prefs.assistLocalModelPath = writeDummyGgufTemp().string();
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
    prefs.assistLocalModelPath = writeDummyGgufTemp().string();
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

TEST_CASE("LocalGgufClient hasCompleteTopLevelJsonObject handles braces inside strings and partial JSON", "[assist][local_llm]")
{
    REQUIRE_FALSE(LocalGgufClient::hasCompleteTopLevelJsonObject(""));
    REQUIRE_FALSE(LocalGgufClient::hasCompleteTopLevelJsonObject("{\"schemaVersion\":1,\"meta\":{\"name\":\"A\"}"));
    // Braces inside GLSL shader strings must not close the outer JSON object early
    REQUIRE_FALSE(LocalGgufClient::hasCompleteTopLevelJsonObject(
        "{\"scene\":{\"customFragmentShader\":\"void mainImage(){ return vec4(1.0); }\",\"widgets\":[]"));
    REQUIRE(LocalGgufClient::hasCompleteTopLevelJsonObject(
        "```json\n{\"scene\":{\"customFragmentShader\":\"void mainImage(){ return vec4(1.0); } \\\"}\\\"\",\"widgets\":[]}}\n```"));
}

TEST_CASE("PatchValidator::resolveBestTypeId maps common LLM audio-out aliases cleanly", "[assist][local_llm]")
{
    plugit::nodes::NodeRegistry reg;
    plugit::nodes::registerAllBuiltinNodes(reg);

    REQUIRE(PatchValidator::resolveBestTypeId("util.null_audio_out", reg) == "core.audio_out");
    REQUIRE(PatchValidator::resolveBestTypeId("core.audio_output", reg) == "core.audio_out");
    REQUIRE(PatchValidator::resolveBestTypeId("poly.out", reg) == "poly.audio_out");
    REQUIRE(PatchValidator::resolveBestTypeId("bogus.nonexistent_xyz_node", reg).empty());
}

TEST_CASE("LocalGgufClient system instructions match training Built-in Nodes format and PatchValidator heals bad ports",
          "[assist][local_llm]")
{
    AssistExecutionOptions synthOpts;
    synthOpts.scope = AssistEditScope::CreateNew;
    const std::string synthSys = LocalGgufClient::buildLocalSystemInstructions(
        synthOpts, "Build a Nebula midnight cosmic polysynth with glowing nebula shader and aligned keyboard with #A78BFA accent");
    REQUIRE(synthSys.find("Built-in Nodes:\n") != std::string::npos);
    REQUIRE(synthSys.find("- core.midi_in (midiOut)\n") != std::string::npos);
    REQUIRE(synthSys.find("- mod.poly_module (") != std::string::npos);
    REQUIRE(synthSys.find("- osc.wavetable (") != std::string::npos);
    REQUIRE(synthSys.find("- fx.shimmer_fdn (") != std::string::npos);

    AssistExecutionOptions fxOpts;
    fxOpts.scope = AssistEditScope::CreateNew;
    const std::string fxSys = LocalGgufClient::buildLocalSystemInstructions(
        fxOpts, "Create a warm tape echo shimmer reverb FX rack");
    REQUIRE(fxSys.find("- core.audio_in (") != std::string::npos);
    REQUIRE(fxSys.find("- core.audio_out (") != std::string::npos);

    // Multi-word McpDocsIndex search returns hits cleanly
    plugit::nodes::NodeRegistry reg;
    plugit::nodes::registerAllBuiltinNodes(reg);
    REQUIRE_FALSE(McpDocsIndex::searchAll(reg, "shimmer reverb delay", "node", 5).empty());

    // PatchValidator removes out-of-range cable port indices loaded from JSON and heals audio chain cleanly
    PatchDocument doc;
    const nlohmann::json badJson = {
        {"schemaVersion", 1},
        {"meta", {{"name", "PortRepair"}, {"pluginRole", "instrument"}}},
        {"graph", {
            {"masterAudioOutNodeId", 2},
            {"nodes", {
                {{"id", 1}, {"typeId", "osc.basic"}, {"label", "Osc"}, {"pos", {{"x", 100}, {"y", 100}}}},
                {{"id", 2}, {"typeId", "core.audio_out"}, {"label", "Out"}, {"pos", {{"x", 300}, {"y", 100}}}}
            }},
            {"cables", {
                {{"id", 10}, {"signalType", "Audio"}, {"srcNodeId", 1}, {"srcPort", 99}, {"dstNodeId", 2}, {"dstPort", 0}},
                {{"id", 11}, {"signalType", "Audio"}, {"srcNodeId", 1}, {"srcPort", 0}, {"dstNodeId", 2}, {"dstPort", 99}}
            }}
        }}
    };
    std::string jsonErr;
    REQUIRE(doc.fromJson(badJson, reg, &jsonErr));
    const auto rep = PatchValidator::validateAndRepair(doc, reg, true, 3);
    REQUIRE(rep.sanity.compiledOk);
    REQUIRE(rep.sanity.nonSilent);
    REQUIRE(rep.autoFixedCount >= 2);
}

TEST_CASE("LocalGgufClient resolveMaxGenerationTokens & SettingsAiAssistTab token cap override work cleanly", "[assist][local_llm]")
{
    juce::ScopedJuceInitialiser_GUI gui;
    plugit::runtime::PlugitAudioProcessor proc;
    plugit::nodes::registerAllBuiltinNodes(proc.registry());

    StudioPreferences prefs;
    prefs.suppressDiskSave = true;
    prefs.assistLocalMaxTokensOverride = 0;

    AssistExecutionOptions opts;
    opts.scope = AssistEditScope::CreateNew;
    opts.effort = AssistEffortTier::Quick;
    REQUIRE(LocalGgufClient::resolveMaxGenerationTokens(prefs, opts) == 2560);
    opts.effort = AssistEffortTier::Standard;
    REQUIRE(LocalGgufClient::resolveMaxGenerationTokens(prefs, opts) == 3072);
    opts.effort = AssistEffortTier::Crafted;
    REQUIRE(LocalGgufClient::resolveMaxGenerationTokens(prefs, opts) == 3584);

    opts.scope = AssistEditScope::UiAndShaderOnly;
    REQUIRE(LocalGgufClient::resolveMaxGenerationTokens(prefs, opts) == 2048);

    prefs.assistLocalMaxTokensOverride = 8192;
    REQUIRE(LocalGgufClient::resolveMaxGenerationTokens(prefs, opts) == 8192);

    // SettingsAiAssistTab persists override & stays within 640x440 bounds cleanly
    SettingsAiAssistTab tab(prefs, proc);
    tab.setSize(640, 440);
    for (int i = 0; i < tab.getNumChildComponents(); ++i) {
        const auto* c = tab.getChildComponent(i);
        REQUIRE(c->getY() >= 0);
        REQUIRE(c->getBottom() <= tab.getHeight());
    }

    juce::ComboBox* tokCombo = nullptr;
    juce::Label* warnLbl = nullptr;
    for (int i = 0; i < tab.getNumChildComponents(); ++i) {
        if (auto* cb = dynamic_cast<juce::ComboBox*>(tab.getChildComponent(i))) {
            if (cb->getNumItems() == 4 && cb->getItemText(0).contains("Trained Default"))
                tokCombo = cb;
        }
        if (auto* lb = dynamic_cast<juce::Label*>(tab.getChildComponent(i))) {
            if (lb->getText().contains("Warning: model was not trained"))
                warnLbl = lb;
        }
    }
    REQUIRE(tokCombo != nullptr);
    REQUIRE(warnLbl != nullptr);
    REQUIRE(tokCombo->getSelectedId() == 4);

    tokCombo->setSelectedId(1, juce::sendNotificationSync);
    tab.applyPreferences();
    REQUIRE(prefs.assistLocalMaxTokensOverride == 0);
    REQUIRE(warnLbl->getText().contains("Default uses trained budgets"));

    tokCombo->setSelectedId(3, juce::sendNotificationSync);
    tab.applyPreferences();
    REQUIRE(prefs.assistLocalMaxTokensOverride == 6144);
    REQUIRE(warnLbl->getText().contains("Warning: model was not trained"));

    // PatchValidatorRepair moves CV envelope cables miswired onto util.gain port 0 (in) to port 1 (modCv)
    PatchDocument vcaDoc;
    const nlohmann::json badVcaJson = {
        {"schemaVersion", 1},
        {"meta", {{"name", "VcaRepair"}, {"pluginRole", "instrument"}}},
        {"graph", {
            {"masterAudioOutNodeId", 4},
            {"nodes", {
                {{"id", 1}, {"typeId", "osc.basic"}, {"label", "Osc"}, {"pos", {{"x", 80}, {"y", 100}}}},
                {{"id", 2}, {"typeId", "mod.adsr"}, {"label", "Env"}, {"pos", {{"x", 80}, {"y", 220}}}},
                {{"id", 3}, {"typeId", "util.gain"}, {"label", "VCA"}, {"pos", {{"x", 240}, {"y", 100}}}, {"params", {{"gain", 0.0}}}},
                {{"id", 4}, {"typeId", "core.audio_out"}, {"label", "Out"}, {"pos", {{"x", 420}, {"y", 100}}}}
            }},
            {"cables", {
                {{"id", 10}, {"signalType", "Audio"}, {"srcNodeId", 1}, {"srcPort", 0}, {"dstNodeId", 3}, {"dstPort", 0}},
                {{"id", 11}, {"signalType", "CV"}, {"srcNodeId", 2}, {"srcPort", 0}, {"dstNodeId", 3}, {"dstPort", 0}},
                {{"id", 12}, {"signalType", "Audio"}, {"srcNodeId", 3}, {"srcPort", 0}, {"dstNodeId", 4}, {"dstPort", 0}}
            }}
        }}
    };
    std::string verr;
    REQUIRE(vcaDoc.fromJson(badVcaJson, proc.registry(), &verr));
    const auto vrep = PatchValidator::validateAndRepair(vcaDoc, proc.registry(), true, 3);
    REQUIRE(vrep.sanity.compiledOk);
    bool movedToModCv = false;
    for (const auto& c : vcaDoc.cables()) {
        if (c.srcNodeId == 2 && c.dstNodeId == 3 && c.dstPort == 1)
            movedToModCv = true;
    }
    REQUIRE(movedToModCv);

    // Wavetable + tape saturation + shimmer prompt receives wavetable, tape_sat, shimmer_fdn, and audio_out hints
    AssistExecutionOptions wopts;
    wopts.scope = AssistEditScope::CreateNew;
    const std::string wtSys = LocalGgufClient::buildLocalSystemInstructions(
        wopts, "wooden analog synth with warm wavetable pad, tape saturation, shimmer reverb");
    REQUIRE(wtSys.find("osc.wavetable") != std::string::npos);
    REQUIRE(wtSys.find("fx.tape_sat") != std::string::npos);
    REQUIRE(wtSys.find("fx.shimmer_fdn") != std::string::npos);
    REQUIRE(wtSys.find("core.audio_out") != std::string::npos);

    // Unquoted LLM GLSL/theme identifiers (u_textColor, u_plateColor) and 0x hex ARGB tokens repair cleanly
    const std::string raw3BStyle =
        R"({"schemaVersion":1,"meta":{"name":"Velvet Drift","pluginRole":"instrument"},)"
        R"("graph":{"nodes":[{"id":1,"typeId":"osc.wavetable","label":"Osc","pos":{"x":100,"y":100}},)"
        R"({"id":2,"typeId":"core.audio_out","label":"Out","pos":{"x":320,"y":100}}],)"
        R"("cables":[{"id":10,"signalType":"Audio","srcNodeId":1,"srcPort":0,"dstNodeId":2,"dstPort":0}]},)"
        R"("scene":{"width":920,"height":520,"accentColor":0xffa855f7,"widgets":[)"
        R"({"id":303,"kind":"Label","label":"VELVET DRIFT","bounds":{"x":478,"y":24,"w":296,"h":32},"style":{"textColor":u_textColor,"bgColor":u_plateColor}}]}})";
    nlohmann::json parsedJson;
    std::string perr;
    REQUIRE(AssistByokClient::extractCandidatePatchJson(raw3BStyle, parsedJson, perr));
    REQUIRE(parsedJson["scene"]["accentColor"].get<uint64_t>() == 0xffa855f7ull);
    REQUIRE(parsedJson["scene"]["widgets"][0]["style"]["textColor"].is_number_unsigned());
    REQUIRE(parsedJson["scene"]["widgets"][0]["style"]["bgColor"].is_number_unsigned());
}

TEST_CASE("Multi-LoRA discovery, dummy fallback, GBNF loading & 2-Stage Orchestrator work end-to-end",
          "[assist][local_llm][multilora]")
{
    plugit::nodes::NodeRegistry reg;
    plugit::nodes::registerAllBuiltinNodes(reg);

    // 1. Repository assets/models/ has tracked plugit_json.gbnf; lora_*.gguf are gitignored on clean CI checkouts
    StudioPreferences prefs;
    prefs.suppressDiskSave = true;
    prefs.assistLocalModelPath = (std::filesystem::path(PLUGIT_REPO_ROOT) / "assets" / "models" / "model.gguf").string();

    const auto repoSuite = LocalGgufClient::inspectMultiLoraSuite(prefs);
    REQUIRE(repoSuite.grammarReady);
    REQUIRE(repoSuite.placeholderCount + repoSuite.readyCount <= 4);
    for (const auto& ad : repoSuite.adapters) {
        if (ad.fileInfo.exists) {
            REQUIRE(ad.fileInfo.validMagic);
            REQUIRE(ad.ready == !ad.fileInfo.isPlaceholder);
        } else {
            REQUIRE_FALSE(ad.ready);
            REQUIRE_FALSE(ad.fileInfo.diagnostic.empty());
        }
    }
    const std::string grammarTxt = LocalGgufClient::loadGrammarTextOrFallback(prefs);
    REQUIRE(grammarTxt.find("root") != std::string::npos);
    REQUIRE(grammarTxt.find("object") != std::string::npos);

    // 1b. Isolated temp folder with dummy placeholders cleanly falls back to LocalLoraRole::None (no crash)
    const auto tempDummyDir = std::filesystem::temp_directory_path() / "plugit_test_dummy_loras";
    std::filesystem::create_directories(tempDummyDir);
    auto writeDummyLora = [&](const char* name) {
        std::ofstream ofs(tempDummyDir / name, std::ios::binary | std::ios::trunc);
        uint8_t hdr[24] = { 'G','G','U','F', 3,0,0,0, 0,0,0,0,0,0,0,0, 0,0,0,0,0,0,0,0 };
        ofs.write(reinterpret_cast<const char*>(hdr), sizeof(hdr));
    };
    writeDummyLora("model.gguf");
    writeDummyLora("lora_dsp.gguf");
    writeDummyLora("lora_ui.gguf");
    writeDummyLora("lora_edit.gguf");
    writeDummyLora("lora_game.gguf");

    StudioPreferences dummyPrefs;
    dummyPrefs.suppressDiskSave = true;
    dummyPrefs.assistLocalModelPath = (tempDummyDir / "model.gguf").string();
    const auto dummySuite = LocalGgufClient::inspectMultiLoraSuite(dummyPrefs);
    REQUIRE(dummySuite.placeholderCount == 4);
    REQUIRE(dummySuite.readyCount == 0);
    REQUIRE_FALSE(dummySuite.twoStageCreateReady);

    AssistExecutionOptions opts;
    opts.scope = AssistEditScope::CreateNew;
    bool twoStage = true;
    REQUIRE(LocalGgufClient::selectLoraForRequest(dummyPrefs, opts, "build a synth", nlohmann::json::object(), &twoStage)
            == LocalLoraRole::None);
    REQUIRE_FALSE(twoStage);
    {
        std::error_code dummyEc;
        std::filesystem::remove_all(tempDummyDir, dummyEc);
    }

    // 2. Temp folder with mock non-dummy LoRA headers (>= 64 KB, tensorCount=8) routes cleanly to all 4 roles + 2-Stage
    const auto tempLoraDir = std::filesystem::temp_directory_path() / "plugit_test_real_loras";
    std::filesystem::create_directories(tempLoraDir);
    auto writeRealMockLora = [&](const char* name) {
        std::ofstream ofs(tempLoraDir / name, std::ios::binary | std::ios::trunc);
        uint8_t hdr[24] = { 'G','G','U','F', 3,0,0,0, 8,0,0,0,0,0,0,0, 1,0,0,0,0,0,0,0 };
        ofs.write(reinterpret_cast<const char*>(hdr), sizeof(hdr));
        std::vector<char> pad(70 * 1024, 0);
        ofs.write(pad.data(), static_cast<std::streamsize>(pad.size()));
    };
    writeRealMockLora("lora_dsp.gguf");
    writeRealMockLora("lora_ui.gguf");
    writeRealMockLora("lora_edit.gguf");
    writeRealMockLora("lora_game.gguf");

    prefs.assistLocalLoraDir = tempLoraDir.string();
    const auto activeSuite = LocalGgufClient::inspectMultiLoraSuite(prefs);
    REQUIRE(activeSuite.readyCount == 4);
    REQUIRE(activeSuite.twoStageCreateReady);

    opts.scope = AssistEditScope::CreateNew;
    REQUIRE(LocalGgufClient::selectLoraForRequest(prefs, opts, "Dreamy wavetable synth with tube shader", {}, &twoStage)
            == LocalLoraRole::Dsp);
    REQUIRE(twoStage);
    REQUIRE(LocalGgufClient::selectLoraForRequest(prefs, opts, "3D Jolt physics marble arena game no synth", {}, &twoStage)
            == LocalLoraRole::Game);
    REQUIRE_FALSE(twoStage);

    opts.scope = AssistEditScope::UiAndShaderOnly;
    REQUIRE(LocalGgufClient::selectLoraForRequest(prefs, opts, "Restyle neon glass", {}, &twoStage)
            == LocalLoraRole::Ui);
    opts.scope = AssistEditScope::ModifyCurrent;
    REQUIRE(LocalGgufClient::selectLoraForRequest(prefs, opts, "Increase filter resonance", {}, &twoStage)
            == LocalLoraRole::Edit);
    opts.scope = AssistEditScope::BackendDspOnly;
    REQUIRE(LocalGgufClient::selectLoraForRequest(prefs, opts, "Wire reverb to Decay knob", {}, &twoStage)
            == LocalLoraRole::Dsp);

    // 3. Verify 2-Stage Orchestrator extracts deep subgraph params and merges Stage 1 DSP + Stage 2 UI validly
    const nlohmann::json stage1Dsp = {
        {"graph", {
            {"masterAudioOutNodeId", 3},
            {"nodes", {
                {{"id", 1}, {"typeId", "core.midi_in"}, {"label", "MIDI In"}, {"pos", {{"x", 60}, {"y", 140}}}},
                {{"id", 2}, {"typeId", "mod.poly_module"}, {"label", "Poly"}, {"pos", {{"x", 260}, {"y", 140}}},
                 {"params", {{"voices", 8.0}, {"gain", 0.72}}},
                 {"subgraph", {
                     {"nodes", {
                         {{"id", 11}, {"typeId", "poly.voice_info"}, {"label", "Voice"}, {"pos", {{"x", 40}, {"y", 80}}}},
                         {{"id", 12}, {"typeId", "osc.wavetable"}, {"label", "Wave"}, {"pos", {{"x", 220}, {"y", 60}}}, {"params", {{"morph", 0.4}, {"level", 0.85}}}},
                         {{"id", 13}, {"typeId", "flt.moog_ladder_nl"}, {"label", "Ladder"}, {"pos", {{"x", 420}, {"y", 60}}}, {"params", {{"cutoffHz", 2400.0}, {"resonance", 0.32}}}},
                         {{"id", 14}, {"typeId", "mod.adsr"}, {"label", "Env"}, {"pos", {{"x", 220}, {"y", 220}}}, {"params", {{"attack", 0.04}, {"release", 0.65}}}},
                         {{"id", 15}, {"typeId", "util.gain"}, {"label", "VCA"}, {"pos", {{"x", 580}, {"y", 100}}}, {"params", {{"gain", 0.0}}}},
                         {{"id", 16}, {"typeId", "poly.audio_out"}, {"label", "Voice Out"}, {"pos", {{"x", 740}, {"y", 100}}}}
                     }},
                     {"cables", {
                         {{"id", 101}, {"signalType", "CV"}, {"srcNodeId", 11}, {"srcPort", 0}, {"dstNodeId", 12}, {"dstPort", 0}},
                         {{"id", 102}, {"signalType", "Audio"}, {"srcNodeId", 12}, {"srcPort", 0}, {"dstNodeId", 13}, {"dstPort", 0}},
                         {{"id", 103}, {"signalType", "Audio"}, {"srcNodeId", 13}, {"srcPort", 0}, {"dstNodeId", 15}, {"dstPort", 0}},
                         {{"id", 104}, {"signalType", "CV"}, {"srcNodeId", 11}, {"srcPort", 2}, {"dstNodeId", 14}, {"dstPort", 0}},
                         {{"id", 105}, {"signalType", "CV"}, {"srcNodeId", 14}, {"srcPort", 0}, {"dstNodeId", 15}, {"dstPort", 1}},
                         {{"id", 106}, {"signalType", "Audio"}, {"srcNodeId", 15}, {"srcPort", 0}, {"dstNodeId", 16}, {"dstPort", 0}},
                         {{"id", 107}, {"signalType", "Audio"}, {"srcNodeId", 15}, {"srcPort", 0}, {"dstNodeId", 16}, {"dstPort", 1}}
                     }}
                 }}},
                {{"id", 3}, {"typeId", "core.audio_out"}, {"label", "Audio Out"}, {"pos", {{"x", 560}, {"y", 140}}}}
            }},
            {"cables", {
                {{"id", 201}, {"signalType", "Midi"}, {"srcNodeId", 1}, {"srcPort", 0}, {"dstNodeId", 2}, {"dstPort", 0}},
                {{"id", 202}, {"signalType", "Audio"}, {"srcNodeId", 2}, {"srcPort", 0}, {"dstNodeId", 3}, {"dstPort", 0}},
                {{"id", 203}, {"signalType", "Audio"}, {"srcNodeId", 2}, {"srcPort", 1}, {"dstNodeId", 3}, {"dstPort", 1}}
            }}
        }},
        {"widgetBindings", {
            {{"id", 501}, {"targetNodeId", 13}, {"targetParamName", "cutoffHz"}}
        }}
    };

    opts.scope = AssistEditScope::CreateNew;
    const auto stage2Ctx = LocalGgufLoraOrchestrator::buildStage2UiContextSlice(
        "Build 'NOCTURNE 86' wavetable synth", stage1Dsp, opts);
    REQUIRE(stage2Ctx["mode"] == "ui_and_shader");
    REQUIRE(stage2Ctx["bindableParams"].size() >= 3);
    REQUIRE(stage2Ctx["scene"].contains("backgroundColor"));
    REQUIRE(stage2Ctx["scene"].contains("accentColor"));

    const std::string synthPrompt = LocalGgufLoraOrchestrator::buildStage2UiPrompt("warm 80s pad", stage2Ctx);
    REQUIRE(synthPrompt.find("front panel") != std::string::npos);
    REQUIRE(synthPrompt.find("keyboard") != std::string::npos);

    nlohmann::json fxCtx = stage2Ctx;
    fxCtx["role"] = "effect";
    const std::string fxPrompt = LocalGgufLoraOrchestrator::buildStage2UiPrompt("tape reverb rack", fxCtx);
    REQUIRE(fxPrompt.find("FX rack panel") != std::string::npos);
    REQUIRE(fxPrompt.find("no keyboard") != std::string::npos);

    const std::string webPrompt = LocalGgufLoraOrchestrator::buildStage2UiPrompt("make a webview2 neon synth", stage2Ctx);
    REQUIRE(webPrompt.find("WebView2") != std::string::npos);

    const nlohmann::json stage2Ui = {
        {"partial", true},
        {"scene", {
            {"width", 920}, {"height", 520}, {"panelTitle", "NOCTURNE 86"},
            {"lookMode", "Glass"}, {"knobStyle", "ceramic_3d"},
            {"backgroundColor", 4279046684u}, {"accentColor", 4280472558u},
            {"widgets", {
                {{"id", 501}, {"kind", "RotaryKnob"}, {"label", "Cutoff"}, {"bounds", {{"x", 40}, {"y", 80}, {"w", 84}, {"h", 104}}}},
                {{"id", 502}, {"kind", "Keyboard"}, {"label", "Keys"}, {"bounds", {{"x", 20}, {"y", 406}, {"w", 880}, {"h", 96}}}}
            }}
        }}
    };

    nlohmann::json mergedPatch;
    std::string mergeErr;
    REQUIRE(LocalGgufLoraOrchestrator::mergeTwoStageCreateResults(
        "Build 'NOCTURNE 86' wavetable synth", stage1Dsp, stage2Ui, opts, mergedPatch, mergeErr));
    REQUIRE(mergedPatch["scene"]["widgets"][0]["binding"]["targetNodeId"] == 13);
    REQUIRE(mergedPatch["scene"]["widgets"][0]["binding"]["targetParamName"] == "cutoffHz");

    PatchDocument doc;
    std::string docErr;
    REQUIRE(doc.fromJson(mergedPatch, reg, &docErr));
    const auto rep = PatchValidator::validateAndRepair(doc, reg, true, 3);
    REQUIRE(rep.sanity.compiledOk);

    // Restyle-only Stage 2 response (no widgets, not WebView2) triggers zero-overlap safety-net layout
    const nlohmann::json restyleOnlyUi = {
        {"partial", true},
        {"scene", {
            {"lookMode", "Day"},
            {"cornerScrews", true},
            {"customFragmentShader", "#version 330 core\nin vec2 v_uv;\nout vec4 fragColor;\nvoid main(){fragColor=vec4(v_uv,0.5,1.0);}"}
        }}
    };
    nlohmann::json fallbackMerged;
    REQUIRE(LocalGgufLoraOrchestrator::mergeTwoStageCreateResults(
        "warm dreamy 80s analog polysynth pad", stage1Dsp, restyleOnlyUi, opts, fallbackMerged, mergeErr));
    REQUIRE(fallbackMerged["scene"]["lookMode"] == "Day");
    REQUIRE(fallbackMerged["scene"]["cornerScrews"] == true);
    REQUIRE(fallbackMerged["scene"]["customFragmentShader"].get<std::string>().find("#version 330 core") != std::string::npos);
    const auto& fbWidgets = fallbackMerged["scene"]["widgets"];
    REQUIRE(fbWidgets.size() >= 4);
    bool hasKb = false;
    bool hasBoundKnob = false;
    for (const auto& w : fbWidgets) {
        if (w["kind"] == "Keyboard") hasKb = true;
        if (w["kind"] == "RotaryKnob" && w.contains("binding") && w["binding"].value("targetNodeId", 0) > 0)
            hasBoundKnob = true;
    }
    REQUIRE(hasKb);
    REQUIRE(hasBoundKnob);

    // WebView2 UI leaves native widgets array empty
    const nlohmann::json webViewUi = {
        {"partial", true},
        {"scene", {
            {"useWebViewUi", true},
            {"webUiHtml", "<div class='app'>Hello Synth</div>"},
            {"widgets", nlohmann::json::array()}
        }}
    };
    nlohmann::json wvMerged;
    REQUIRE(LocalGgufLoraOrchestrator::mergeTwoStageCreateResults(
        "make a webview2 synth", stage1Dsp, webViewUi, opts, wvMerged, mergeErr));
    REQUIRE(wvMerged["scene"]["widgets"].empty());

    std::error_code ec;
    std::filesystem::remove_all(tempLoraDir, ec);
}

TEST_CASE("LocalGgufClient idle RAM auto-unload policy adapts to system memory pressure", "[assist][local_llm]")
{
    REQUIRE(LocalGgufClient::computeIdleUnloadDelayMs(2048, 50) == 5000);
    REQUIRE(LocalGgufClient::computeIdleUnloadDelayMs(8192, 80) == 5000);
    REQUIRE(LocalGgufClient::computeIdleUnloadDelayMs(8192, 45) == 45000);

    REQUIRE_FALSE(LocalGgufClient::isModelLoadedInMemory());
    LocalGgufClient::unloadCachedModel();
    LocalGgufClient::unloadCachedModelAsync();
    REQUIRE_FALSE(LocalGgufClient::isModelLoadedInMemory());
}

TEST_CASE("UI edit scope prevents spurious WebView2 hijack and rescues single-meter/color edits",
          "[assist][local_llm][ui_guard]")
{
    plugit::model::AssistExecutionOptions uiOpts;
    uiOpts.scope = plugit::model::AssistEditScope::UiAndShaderOnly;
    uiOpts.effort = plugit::model::AssistEffortTier::Standard;

    const std::string nativeSys = LocalGgufClient::buildLocalSystemInstructions(
        uiOpts, "Replace Output VU with a single needle_vu LevelMeter and emerald green theme", false);
    REQUIRE(nativeSys.find("webUiHtml") != std::string::npos); // Forbidden notice is ok, verify exact prohibition
    REQUIRE(nativeSys.find("Do NOT output webUiHtml") != std::string::npos);
    REQUIRE(nativeSys.find("widgetUpdates") != std::string::npos);

    const std::string webSys = LocalGgufClient::buildLocalSystemInstructions(
        uiOpts, "Build a webview2 HTML skin with emerald accent", false);
    REQUIRE(webSys.find("Do NOT output webUiHtml") == std::string::npos);
    REQUIRE(webSys.find("\"webUiHtml\":\"...\"") != std::string::npos);

    plugit::nodes::NodeRegistry reg;
    plugit::nodes::registerAllBuiltinNodes(reg);

    plugit::model::PatchDocument doc;
    doc.meta().pluginRole = "instrument";
    const uint64_t midiId = doc.addNode(reg, "core.midi_in", 40.0f, 80.0f, false);
    const uint64_t polyId = doc.addNode(reg, "core.poly_container", 200.0f, 80.0f, false);
    const uint64_t outId = doc.addNode(reg, "core.audio_out", 400.0f, 80.0f, false);
    doc.addCable(plugit::core::SignalType::Midi, midiId, 0, polyId, 0, false);
    doc.addCable(plugit::core::SignalType::Audio, polyId, 0, outId, 0, false);

    auto& sc = doc.scene();
    sc.useWebViewUi = false;
    sc.gpuShaderEnabled = true;
    sc.backgroundColor = 0xff18100au;
    sc.accentColor = 0xff38bdf8u;
    sc.customFragmentShader = "#version 330 core\nout vec4 fragColor;\nvoid main(){ fragColor = vec4(0.6,0.3,0.1,1.0); }\n";
    sc.widgets.clear();

    plugit::model::SceneWidgetModel k1;
    k1.id = 1; k1.kind = plugit::model::SceneWidgetKind::RotaryKnob; k1.label = "Cutoff Hz";
    k1.x = 420; k1.y = 60; k1.w = 100; k1.h = 100;
    sc.widgets.push_back(k1);
    plugit::model::SceneWidgetModel k2 = k1;
    k2.id = 2; k2.label = "Resonance"; k2.x = 540;
    sc.widgets.push_back(k2);
    plugit::model::SceneWidgetModel vu;
    vu.id = 3; vu.kind = plugit::model::SceneWidgetKind::AnalogVuDual; vu.label = "Output VU";
    vu.x = 420; vu.y = 280; vu.w = 460; vu.h = 100;
    sc.widgets.push_back(vu);
    plugit::model::SceneWidgetModel kb;
    kb.id = 4; kb.kind = plugit::model::SceneWidgetKind::Keyboard; kb.label = "Keys";
    kb.x = 20; kb.y = 400; kb.w = 880; kb.h = 100;
    sc.widgets.push_back(kb);

    // Simulate lora_ui returning a broken empty WebView2 HTML stub
    const nlohmann::json badWebStub = {
        {"partial", true},
        {"scene", {
            {"useWebViewUi", true},
            {"webUiHtml", "<div class='vu'>NEEDLE VU</div>"},
            {"webUiCss", "body{background:#07130E;color:#10B981;}"},
            {"widgets", nlohmann::json::array({{{"id", 3}, {"kind", "LevelMeter"}}})}
        }}
    };

    const auto rec = plugit::model::AssistEngine::applyExternalPatchJson(
        doc, badWebStub,
        "Replace the Output VU AnalogVuDual widget with a single LevelMeter using needle_vu meterStyle, and change the plugin theme to emerald green (#10B981) on dark forest green (#07130E).",
        uiOpts, reg);
    REQUIRE(rec.appliedToDocument);
    REQUIRE_FALSE(doc.scene().useWebViewUi);
    REQUIRE(doc.scene().webUiHtml.empty());
    REQUIRE(doc.scene().widgets.size() == 4u);
    REQUIRE(doc.scene().widgets[2].kind == plugit::model::SceneWidgetKind::LevelMeter);
    REQUIRE(doc.scene().widgets[2].widgetStyle == "needle_vu");
    REQUIRE(doc.scene().meterStyle == "needle_vu");
    REQUIRE(doc.scene().accentColor == 0xff10b981u);
    REQUIRE(doc.scene().backgroundColor == 0xff07130eu);
    REQUIRE(doc.scene().customFragmentShader.empty());
    REQUIRE(doc.scene().shaderPresetId == "obsidian_grid");

    // Explicit webview2 html request preserves WebView2 fields
    const nlohmann::json goodWeb = {
        {"partial", true},
        {"scene", {
            {"useWebViewUi", true},
            {"webUiHtml", "<div id='app'>Custom Skin</div>"}
        }}
    };
    const auto recWeb = plugit::model::AssistEngine::applyExternalPatchJson(
        doc, goodWeb, "Build a webview2 html skin for this synth", uiOpts, reg);
    REQUIRE(recWeb.appliedToDocument);
    REQUIRE(doc.scene().useWebViewUi);
    REQUIRE(doc.scene().webUiHtml == "<div id='app'>Custom Skin</div>");

    // AssistByokClient also respects native-vs-WebView system prompt and passes scope
    StudioPreferences prefs;
    prefs.suppressDiskSave = true;
    doc.scene().useWebViewUi = false;
    doc.scene().webUiHtml.clear();
    const auto byokPayload = AssistByokClient::buildStructuredRequestPayload(
        prefs, "Replace Output VU with a single needle_vu meter and green theme", doc, uiOpts);
    REQUIRE(byokPayload.value("scope", "") == "UiAndShaderOnly");
    REQUIRE(byokPayload["system"].get<std::string>().find("Do NOT output webUiHtml") != std::string::npos);
}
