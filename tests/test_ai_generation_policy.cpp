#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include "plugit/model/AiGenerationPolicy.h"
#include "plugit/model/AssistEngine.h"
#include "plugit/nodes/CoreNodes.h"
#include <cmath>
#include <limits>
#include <string>

using namespace plugit::model;

TEST_CASE("AiGenerationPolicy: samplingProfileFor tunes limits per scope and token override",
          "[ai_policy][assist]")
{
    const auto dsp = AiGenerationPolicy::samplingProfileFor(AssistEditScope::BackendDspOnly, 0);
    const auto edit = AiGenerationPolicy::samplingProfileFor(AssistEditScope::ModifyCurrent, 0);
    const auto ui = AiGenerationPolicy::samplingProfileFor(AssistEditScope::UiAndShaderOnly, 0);
    const auto createBig = AiGenerationPolicy::samplingProfileFor(AssistEditScope::CreateNew, 6144);

    REQUIRE(dsp.temperature == Catch::Approx(0.15f));
    REQUIRE(edit.temperature == Catch::Approx(0.15f));
    REQUIRE(ui.temperature == Catch::Approx(0.25f));
    REQUIRE(createBig.temperature == Catch::Approx(0.25f));
    REQUIRE(dsp.repeatPenalty >= 1.05f);
    REQUIRE(ui.repeatPenalty >= 1.08f);
    REQUIRE(dsp.minP > 0.0f);
    REQUIRE(dsp.maxPassSeconds == 180);
    REQUIRE(createBig.maxPassSeconds == 300);
}

TEST_CASE("AiGenerationPolicy: detectDegenerateRepetition catches loops without false positives",
          "[ai_policy][assist]")
{
    std::string reason;
    // 50 repeated spaces
    REQUIRE(AiGenerationPolicy::detectDegenerateRepetition(std::string(52, ' '), &reason));
    REQUIRE_FALSE(reason.empty());

    // Repeated 24-char JSON snippet x6
    const std::string unit = "{\"id\":1,\"kind\":\"Knob\"},";
    std::string loop;
    for (int i = 0; i < 6; ++i)
        loop += unit;
    reason.clear();
    REQUIRE(AiGenerationPolicy::detectDegenerateRepetition(loop, &reason));
    REQUIRE(reason.find("repeated") != std::string::npos);

    // Normal varied multi-widget JSON must pass cleanly
    const std::string normal = R"({"partial":true,"scene":{"widgets":[{"id":1,"kind":"RotaryKnob","label":"Cutoff"},{"id":2,"kind":"RotaryKnob","label":"Resonance"},{"id":3,"kind":"RotaryKnob","label":"Drive"},{"id":4,"kind":"LevelMeter","label":"Output VU"},{"id":5,"kind":"Keyboard","label":"Keys"}]}})";
    REQUIRE_FALSE(AiGenerationPolicy::detectDegenerateRepetition(normal));
}

TEST_CASE("AiGenerationPolicy: validateGlslFragmentShaderSafety enforces loop and size caps",
          "[ai_policy][assist][shader]")
{
    std::string reason;
    const std::string goodShader = R"(#version 330 core
out vec4 fragColor;
uniform vec3 u_accent;
void main() {
    vec3 col = vec3(0.05);
    for (int i = 0; i < 16; ++i) {
        col += u_accent * 0.02;
    }
    fragColor = vec4(col, 1.0);
})";
    REQUIRE(AiGenerationPolicy::validateGlslFragmentShaderSafety(goodShader, &reason));

    REQUIRE_FALSE(AiGenerationPolicy::validateGlslFragmentShaderSafety("", &reason));
    REQUIRE_FALSE(AiGenerationPolicy::validateGlslFragmentShaderSafety("void helper(){}", &reason));
    REQUIRE_FALSE(AiGenerationPolicy::validateGlslFragmentShaderSafety(
        "void main(){ while(true){} }", &reason));
    REQUIRE_FALSE(AiGenerationPolicy::validateGlslFragmentShaderSafety(
        "void main(){ do { } while(1); }", &reason));
    REQUIRE_FALSE(AiGenerationPolicy::validateGlslFragmentShaderSafety(
        "void main(){ for(;;){} }", &reason));
    REQUIRE_FALSE(AiGenerationPolicy::validateGlslFragmentShaderSafety(
        "void main(){ for(int i=0;i<256;++i){} }", &reason));
    // Nested 64 x 64 = 4096 > 192 product cap
    REQUIRE_FALSE(AiGenerationPolicy::validateGlslFragmentShaderSafety(
        "void main(){ for(int y=0;y<64;++y){ for(int x=0;x<64;++x){} } }", &reason));
    // Nesting depth > 3
    REQUIRE_FALSE(AiGenerationPolicy::validateGlslFragmentShaderSafety(
        "void main(){ for(int a=0;a<2;++a){ for(int b=0;b<2;++b){ for(int c=0;c<2;++c){ for(int d=0;d<2;++d){} } } } }", &reason));
    // Oversized > 32 KB
    std::string huge = "void main(){ fragColor = vec4(0.0); }\n" + std::string(AiGenerationLimits::kMaxGlslBytes + 64, ' ');
    REQUIRE_FALSE(AiGenerationPolicy::validateGlslFragmentShaderSafety(huge, &reason));
}

TEST_CASE("AiGenerationPolicy: sanitizeOfflineWebUiPayload strips CDN URLs and rejects stubs",
          "[ai_policy][assist][webview]")
{
    nlohmann::json stub = {
        {"useWebViewUi", true},
        {"webUiHtml", "<div>VU</div>"}
    };
    std::vector<std::string> warnings;
    REQUIRE_FALSE(AiGenerationPolicy::sanitizeOfflineWebUiPayload(stub, &warnings));
    REQUIRE_FALSE(stub.value("useWebViewUi", true));
    REQUIRE_FALSE(warnings.empty());

    nlohmann::json web = {
        {"useWebViewUi", true},
        {"webUiHtml", "<div id='app'><h1>Custom Synth</h1><script src=\"https://cdn.example.com/lib.js\"></script><link rel=\"stylesheet\" href=\"https://fonts.example.com/a.css\"></div>"},
        {"webUiCss", "@import url('https://cdn.example.com/reset.css'); body{background:#07130e url(https://cdn.example.com/bg.png);}"}
    };
    warnings.clear();
    REQUIRE(AiGenerationPolicy::sanitizeOfflineWebUiPayload(web, &warnings));
    REQUIRE(web.value("useWebViewUi", false));
    REQUIRE(web["webUiHtml"].get<std::string>().find("https://") == std::string::npos);
    REQUIRE(web["webUiCss"].get<std::string>().find("https://") == std::string::npos);
    REQUIRE_FALSE(warnings.empty());
}

TEST_CASE("AiGenerationPolicy: color contrast, widget/graph limits, and context compaction",
          "[ai_policy][assist]")
{
    // Color alpha & contrast repair
    nlohmann::json sc = {
        {"backgroundColor", 0x0007130eu}, // zero alpha -> fixed to 0xFF
        {"textColor", 0xff0d1812u},       // illegible dark-on-dark -> fixed to bright slate
        {"accentColor", 0x0010b981u}
    };
    AiGenerationPolicy::enforceColorAndContrastRules(sc);
    REQUIRE(sc["backgroundColor"].get<uint32_t>() == 0xff07130eu);
    REQUIRE(sc["accentColor"].get<uint32_t>() == 0xff10b981u);
    REQUIRE(sc["textColor"].get<uint32_t>() == 0xfff1f5f9u);

    plugit::nodes::NodeRegistry reg;
    plugit::nodes::registerAllBuiltinNodes(reg);

    // Widget caps & kind remapping
    sc["width"] = 99999.0f;
    sc["height"] = 10.0f;
    sc["widgets"] = nlohmann::json::array();
    for (int i = 0; i < 80; ++i) {
        sc["widgets"].push_back({
            {"id", i + 1},
            {"kind", i == 0 ? "Knob" : (i == 1 ? "VU" : "RotaryKnob")},
            {"x", 20.0f}, {"y", 20.0f}, {"w", 4.0f}, {"h", 2.0f}
        });
    }
    AiGenerationPolicy::enforceSceneAndWidgetLimits(sc, reg, nullptr);
    REQUIRE(sc["width"].get<float>() == Catch::Approx(AiGenerationLimits::kMaxPanelWidth));
    REQUIRE(sc["height"].get<float>() == Catch::Approx(AiGenerationLimits::kMinPanelHeight));
    REQUIRE(sc["widgets"].size() == AiGenerationLimits::kMaxAiWidgets);
    REQUIRE(sc["widgets"][0]["kind"] == "RotaryKnob");
    REQUIRE(sc["widgets"][1]["kind"] == "LevelMeter");
    REQUIRE(sc["widgets"][0]["w"].get<float>() == Catch::Approx(AiGenerationLimits::kMinWidgetWidth));

    // Graph caps & param clamping
    nlohmann::json g = {{"nodes", nlohmann::json::array()}, {"cables", nlohmann::json::array()}};
    for (int i = 0; i < 150; ++i) {
        g["nodes"].push_back({
            {"id", i + 1},
            {"typeId", i == 149 ? "core.audio_out" : "osc.basic"},
            {"pos", {{"x", 99999.0f}, {"y", -99999.0f}}},
            {"params", {{"detune", 9999.0f}}}
        });
    }
    AiGenerationPolicy::enforceGraphAndAudioSafetyLimits(g, reg);
    REQUIRE(g["nodes"].size() == AiGenerationLimits::kMaxAiNodes);
    bool keptAudioOut = false;
    for (const auto& n : g["nodes"]) {
        if (n["typeId"] == "core.audio_out") keptAudioOut = true;
        REQUIRE(n["pos"]["x"].get<float>() <= AiGenerationLimits::kMaxNodeCoordAbs);
        REQUIRE(n["pos"]["y"].get<float>() >= -AiGenerationLimits::kMaxNodeCoordAbs);
    }
    REQUIRE(keptAudioOut);

    // Context slice compaction
    nlohmann::json hugeCtx = {
        {"mode", "ui_and_shader"},
        {"scene", {
            {"customFragmentShader", std::string(10000, 'a')},
            {"webUiHtml", std::string(10000, 'b')},
            {"widgets", nlohmann::json::array()}
        }},
        {"nodes", nlohmann::json::array()},
        {"bindableParams", nlohmann::json::array()}
    };
    for (int i = 0; i < 40; ++i) {
        hugeCtx["nodes"].push_back({{"id", i + 1}, {"typeId", "datit.vm"}, {"source", std::string(1200, 'x')}});
        hugeCtx["bindableParams"].push_back({{"nodeId", i + 1}, {"label", "Param " + std::to_string(i)}});
    }
    const auto compacted = AiGenerationPolicy::compactContextSliceForBudget(hugeCtx, 9000);
    REQUIRE(compacted.dump().size() <= 9000u);
    REQUIRE(compacted.is_object());
}

TEST_CASE("AiGenerationPolicy: ApplyExternalPatchJson enforces scope locks, shader guard & mass-delete guard",
          "[ai_policy][assist][scope_lock]")
{
    plugit::nodes::NodeRegistry reg;
    plugit::nodes::registerAllBuiltinNodes(reg);

    PatchDocument doc;
    doc.meta().pluginRole = "instrument";
    const uint64_t midiId = doc.addNode(reg, "core.midi_in", 40.0f, 80.0f, false);
    const uint64_t polyId = doc.addNode(reg, "core.poly_container", 200.0f, 80.0f, false);
    const uint64_t satId = doc.addNode(reg, "fx.tape_sat", 360.0f, 80.0f, false);
    const uint64_t outId = doc.addNode(reg, "core.audio_out", 520.0f, 80.0f, false);
    doc.addCable(plugit::core::SignalType::Midi, midiId, 0, polyId, 0, false);
    doc.addCable(plugit::core::SignalType::Audio, polyId, 0, satId, 0, false);
    doc.addCable(plugit::core::SignalType::Audio, satId, 0, outId, 0, false);
    const size_t origNodes = doc.nodes().size();
    const size_t origCables = doc.cables().size();
    const float origDrive = doc.findNode(satId)->params.at("drive");

    // 1. UiAndShaderOnly hard-blocks removeNodeIds + paramUpdates and guards unsafe GLSL shader
    AssistExecutionOptions uiOpts;
    uiOpts.scope = AssistEditScope::UiAndShaderOnly;
    const nlohmann::json rogueUiDelta = {
        {"partial", true},
        {"removeNodeIds", nlohmann::json::array({satId})},
        {"paramUpdates", nlohmann::json::array({{{"nodeId", satId}, {"params", {{"drive", 9.9f}}}}})},
        {"scene", {
            {"accentColor", 0xff10b981u},
            {"customFragmentShader", "void main(){ while(true){} }"}
        }}
    };
    const auto uiRec = AssistEngine::applyExternalPatchJson(
        doc, rogueUiDelta, "Change theme color to green", uiOpts, reg);
    REQUIRE(uiRec.appliedToDocument);
    REQUIRE(doc.nodes().size() == origNodes);
    REQUIRE(doc.cables().size() == origCables);
    REQUIRE(doc.findNode(satId) != nullptr);
    REQUIRE(doc.findNode(satId)->params.at("drive") == Catch::Approx(origDrive));
    REQUIRE(doc.scene().customFragmentShader.empty());
    REQUIRE(doc.scene().shaderPresetId == "obsidian_grid");

    // 2. ModifyCurrent blocks mass deletion (>50% of >=4 nodes) unless prompt asks to rebuild/clear
    AssistExecutionOptions editOpts;
    editOpts.scope = AssistEditScope::ModifyCurrent;
    const nlohmann::json massDropDelta = {
        {"partial", true},
        {"removeNodeIds", nlohmann::json::array({midiId, polyId, satId})}
    };
    const auto editRec = AssistEngine::applyExternalPatchJson(
        doc, massDropDelta, "Make the saturation slightly warmer", editOpts, reg);
    REQUIRE(editRec.appliedToDocument);
    REQUIRE(doc.nodes().size() == origNodes);
}
