#include <catch2/catch_test_macros.hpp>
#include "plugit/editor/AssistDrawerComponent.h"
#include "plugit/editor/LocalGgufClient.h"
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
