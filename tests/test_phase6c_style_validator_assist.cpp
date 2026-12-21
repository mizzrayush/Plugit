#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include "plugit/model/AssistEngine.h"
#include "plugit/model/PatchValidator.h"
#include "plugit/model/StyleProfile.h"
#include "plugit/nodes/CoreNodes.h"
#include <filesystem>
#include <fstream>
#include <unordered_set>
#include <vector>

using namespace plugit::core;
using namespace plugit::model;
using namespace plugit::nodes;

namespace {

void writeTestPpm(const std::filesystem::path& p, uint8_t r, uint8_t g, uint8_t b, uint8_t ar, uint8_t ag, uint8_t ab)
{
    std::ofstream ofs(p, std::ios::binary | std::ios::trunc);
    ofs << "P3\n8 8\n255\n";
    for (int y = 0; y < 8; ++y) {
        for (int x = 0; x < 8; ++x) {
            const bool acc = (x >= 2 && x <= 5 && y >= 2 && y <= 5);
            ofs << static_cast<int>(acc ? ar : r) << ' '
                << static_cast<int>(acc ? ag : g) << ' '
                << static_cast<int>(acc ? ab : b) << '\n';
        }
    }
}

} // namespace

TEST_CASE("Phase 6C StyleProfile: parses plain header keys, strips HTML comments, caps 6000 chars & rejects YAML fences", "[phase6c][style]")
{
    // 1. Plain header-first style.md with partial colors & HTML comment
    const std::string md =
        "<!-- hidden draft notes -->\n"
        "background: #0A1410\n"
        "light: #10B981\n"
        "font: JetBrains Mono\n"
        "\n"
        "Use emerald hardware aesthetics <!-- ignore this comment --> with tactile plates.\n";
    const auto p = StyleProfileParser::parseStyleMarkdown(md, "EmeraldStyle");
    REQUIRE(p.hasExplicitBackground);
    REQUIRE(p.hasExplicitLight);
    REQUIRE(p.backgroundColor == 0xff0a1410u);
    REQUIRE(p.lightColor == 0xff10b981u);
    REQUIRE(p.fontName == "JetBrains Mono");
    REQUIRE(p.rulesText.find("ignore this comment") == std::string::npos);
    REQUIRE(p.rulesText.find("emerald hardware aesthetics") != std::string::npos);
    // Harmonious derived plates & readable text when omitted
    REQUIRE_FALSE(p.hasExplicitPlates);
    REQUIRE(p.textColor == 0xffe6edf3u);

    // 2. Rejects YAML frontmatter fences explicitly
    const auto yamlWarn = StyleProfileParser::parseStyleMarkdown("---\nbackground: #111111\n---\nBody text");
    REQUIRE_FALSE(yamlWarn.warnings.empty());
    REQUIRE_FALSE(yamlWarn.hasExplicitBackground);

    // 3. Caps prose rules at 6,000 chars
    std::string huge = "background: #101010\n\n" + std::string(7200, 'x');
    const auto capped = StyleProfileParser::parseStyleMarkdown(huge);
    REQUIRE(capped.rulesTruncated);
    REQUIRE(capped.rulesText.size() <= StyleProfile::kMaxRulesChars);

    // 4. Built-in 3 starter examples exist
    REQUIRE(StyleProfileParser::builtInExamples().size() == 3);
}

TEST_CASE("Phase 6C References Analyzer: loads max 4 sorted images (ignores 5th & examples/) & extracts K-Means palette", "[phase6c][references]")
{
    const auto tmp = std::filesystem::temp_directory_path() / "plugit_test_style_6c";
    std::error_code ec;
    std::filesystem::remove_all(tmp, ec);
    REQUIRE(StyleProfileParser::createStyleFolderWithExample(tmp, "warm_hardware"));
    std::filesystem::create_directories(tmp / "references", ec);
    std::filesystem::create_directories(tmp / "examples", ec);

    // Write 5 sorted reference images (only first 4 alphabetically may be loaded; #5 bright red ignored!)
    writeTestPpm(tmp / "references" / "01_a.ppm", 16, 28, 22, 16, 185, 129);
    writeTestPpm(tmp / "references" / "02_b.ppm", 18, 30, 24, 34, 211, 238);
    writeTestPpm(tmp / "references" / "03_c.ppm", 14, 24, 20, 16, 185, 129);
    writeTestPpm(tmp / "references" / "04_d.ppm", 20, 32, 26, 56, 189, 248);
    writeTestPpm(tmp / "references" / "05_e_ignored.ppm", 255, 0, 0, 255, 255, 0);
    writeTestPpm(tmp / "examples" / "ignored_example.ppm", 255, 0, 255, 0, 255, 0);

    const auto sorted = ReferenceImageAnalyzer::findSortedReferenceImages(tmp);
    REQUIRE(sorted.size() == 4);
    REQUIRE(sorted.back().filename() == "04_d.ppm");

    const auto prof = StyleProfileParser::loadFromStyleFolder(tmp);
    REQUIRE(prof.folderExists);
    REQUIRE(prof.styleFileFound);
    REQUIRE(prof.referenceAnalysis.valid);
    REQUIRE(prof.referenceAnalysis.imagesAnalyzed == 4);
    REQUIRE(prof.referenceAnalysis.dominantColorsArgb.size() >= 2);

    std::filesystem::remove_all(tmp, ec);
}

TEST_CASE("Phase 6C PatchValidator: catches missed-clock-pulse, unclosed env, bad GLSL/JS & auto-repairs cleanly", "[phase6c][validator]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    PatchDocument doc;
    const uint64_t metroId = doc.addNode(reg, "data.metro", 60.0f, 100.0f, false);
    const uint64_t adsrId = doc.addNode(reg, "mod.adsr", 260.0f, 100.0f, false);
    const uint64_t oscId = doc.addNode(reg, "osc.basic", 260.0f, 240.0f, false);
    const uint64_t vcaId = doc.addNode(reg, "util.gain", 480.0f, 180.0f, false);
    const uint64_t outId = doc.addNode(reg, "core.audio_out", 700.0f, 180.0f, false);
    const uint64_t jsId = doc.addNode(reg, "scene.script", 100.0f, 400.0f, false);
    const uint64_t glslId = doc.addNode(reg, "scene.shader_code", 300.0f, 400.0f, false);

    // Deliberate defects:
    // 1. Out-of-range param (raw malformed JSON/preset injection before clamping)
    if (auto* oscNode = doc.findNode(oscId))
        oscNode->params["freqHz"] = 99999.0f;
    // 2. Unclosed VCA gain >= 0.8 with no CV wire to modCv
    doc.setNodeParam(vcaId, "gain", 0.9f, false);
    // 3. MISSED_CLOCK_PULSE: clock Data output (data.metro bangOut) wired directly into adsr (CV gate)
    doc.addCable(SignalType::Data, metroId, 0, adsrId, 0, false);
    doc.addCable(SignalType::Audio, oscId, 0, vcaId, 0, false);
    // 4. Disconnected audio out (no wire from vcaId to outId!)
    // 5. Broken QuickJS + GLSL syntax
    doc.findNode(jsId)->state["source"] = "function onTick( { broken ;";
    doc.findNode(glslId)->state["source"] = "#pass A\nvoid mainImage() { unmatched();\n";

    const auto pre = PatchValidator::inspectOnly(doc, reg);
    bool hasOutOfRange = false, hasUnclosed = false, hasMissedClock = false, hasDisconnected = false, hasJsErr = false, hasGlslErr = false;
    for (const auto& d : pre.diagnostics) {
        if (d.code == "PARAM_OUT_OF_RANGE") hasOutOfRange = true;
        if (d.code == "UNCLOSED_ENV") hasUnclosed = true;
        if (d.code == "MISSED_CLOCK_PULSE") hasMissedClock = true;
        if (d.code == "DISCONNECTED_AUDIO_OUT") hasDisconnected = true;
        if (d.code == "JS_SYNTAX") hasJsErr = true;
        if (d.code == "GLSL_SYNTAX") hasGlslErr = true;
    }
    REQUIRE(hasOutOfRange);
    REQUIRE(hasUnclosed);
    REQUIRE(hasMissedClock);
    REQUIRE(hasDisconnected);
    REQUIRE(hasJsErr);
    REQUIRE(hasGlslErr);

    // Clear script/shader syntax errors and run auto-repair -> cures range, missed clock, unclosed VCA & out wire
    doc.findNode(jsId)->state["source"] = "function onTick(dt) { return dt; }";
    doc.findNode(glslId)->state["source"] = "void mainImage(out vec4 c, in vec2 uv) { c = vec4(uv, 0.5, 1.0); }";
    const auto rep = PatchValidator::validateAndRepair(doc, reg, true, 3);
    REQUIRE(rep.valid);
    REQUIRE(rep.autoFixedCount >= 3);
    REQUIRE(rep.sanity.compiledOk);
    REQUIRE(rep.sanity.finiteOutput);
    REQUIRE(rep.sanity.withinBounds);
}

TEST_CASE("Phase 6C AssistEngine: offline Quick/Standard/Crafted + emerald style prompt & surgical delta edit", "[phase6c][assist]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    PatchDocument doc;
    AssistExecutionOptions opts;
    opts.effort = AssistEffortTier::Crafted;
    opts.applyStyle = true;

    const auto rec1 = AssistEngine::executeOffline(
        doc, "Build a warm tape lo-fi keys synth with deep emerald hardware panel", opts, reg);
    REQUIRE(rec1.appliedToDocument);
    REQUIRE(rec1.validation.valid);
    REQUIRE(rec1.validation.sanity.nonSilent);
    REQUIRE(doc.scene().accentColor == 0xff10b981u);
    REQUIRE_FALSE(doc.scene().states.empty()); // Crafted adds States + ShaderOrb

    // Surgical Edit preserves manual node coordinates while adding chorus!
    const float origX = doc.nodes().front().x;
    const size_t beforeNodes = doc.nodes().size();
    const auto rec2 = AssistEngine::executeOffline(doc, "add chorus to current patch", opts, reg);
    REQUIRE(rec2.appliedToDocument);
    REQUIRE(rec2.parsed.action == AssistActionIntent::SurgicalEdit);
    REQUIRE(doc.nodes().size() > beforeNodes);
    REQUIRE(doc.nodes().front().x == Catch::Approx(origX));

    // Restyle explicit command changes panel accents cleanly
    const auto rec3 = AssistEngine::executeOffline(doc, "restyle this open project in #F59E0B amber", opts, reg);
    REQUIRE(rec3.appliedToDocument);
    REQUIRE(doc.scene().accentColor == 0xfff59e0bu);
}

TEST_CASE("AssistEngine dreamy bells synth releases cleanly to silence with zero stuck or recursive playback", "[phase6c][assist]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    PatchDocument doc;
    AssistExecutionOptions opts;
    opts.effort = AssistEffortTier::Crafted;
    opts.applyStyle = true;

    const auto rec = AssistEngine::executeOffline(
        doc, "Build a warm dreamy bells synth", opts, reg);
    REQUIRE(rec.appliedToDocument);

    auto compiled = doc.compile(48000.0, plugit::core::kSubBlockSize, reg);
    REQUIRE(compiled.success);
    REQUIRE(compiled.tape != nullptr);

    std::array<float, 64> outL{}, outR{};
    auto runSec = [&](float sec, bool sendOn, bool sendOff) -> float {
        const int blocks = static_cast<int>(sec * 48000.0f / 64.0f);
        float maxAbs = 0.0f;
        for (int b = 0; b < blocks; ++b) {
            outL.fill(0.0f);
            outR.fill(0.0f);
            std::array<plugit::core::MidiEvent, 1> ev{};
            plugit::core::ProcessContext ctx{};
            ctx.sampleRate = 48000.0;
            ctx.numSamples = 64;
            ctx.samplePosition = static_cast<uint64_t>(b) * 64u;
            ctx.hostAudioOutLeft = outL.data();
            ctx.hostAudioOutRight = outR.data();
            ctx.hostAudioOut[0] = outL.data();
            ctx.hostAudioOut[1] = outR.data();
            ctx.hostNumAudioOutChannels = 2;
            if (sendOn && b == 0) {
                ev[0] = {0x90, 60, 100, 0};
                ctx.hostMidiIn = ev;
            } else if (sendOff && b == 80) {
                ev[0] = {0x80, 60, 0, 0};
                ctx.hostMidiIn = ev;
            }
            compiled.tape->executeSubBlock(ctx);
            for (int i = 0; i < 64; ++i)
                maxAbs = std::max(maxAbs, std::max(std::abs(outL[i]), std::abs(outR[i])));
        }
        return maxAbs;
    };

    const float idlePeak = runSec(0.5f, false, false);
    INFO("idlePeak=" << idlePeak);
    REQUIRE(idlePeak < 1.0e-5f);

    const float notePeak = runSec(0.3f, true, true);
    REQUIRE(notePeak > 0.01f);

    for (const auto& n : doc.nodes()) {
        if ((n.typeId == "mod.poly_module" || n.typeId == "core.poly_container") && n.subgraph) {
            for (const auto& sn : n.subgraph->nodes())
                REQUIRE(sn.typeId != "core.audio_out");
        }
    }

    const float tail2s = runSec(2.0f, false, false);
    const float tail6s = runSec(4.0f, false, false);
    INFO("notePeak=" << notePeak << " tail2s=" << tail2s << " tail6s=" << tail6s);
    REQUIRE(tail6s < 1.0e-3f);
}

TEST_CASE("AssistEngine buildPromptContextSlice & applyExternalPatchJson preserve wiring on UI/Modify delta",
          "[phase6c][assist][local_llm]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    PatchDocument doc;
    AssistExecutionOptions opts;
    opts.effort = AssistEffortTier::Standard;
    const auto rec0 = AssistEngine::executeOffline(doc, "Build a warm pluck synth", opts, reg);
    REQUIRE(rec0.appliedToDocument);
    const size_t baseNodes = doc.nodes().size();
    const size_t baseCables = doc.cables().size();

    const auto uiSlice = AssistEngine::buildPromptContextSlice(doc, AssistEditScope::UiAndShaderOnly);
    REQUIRE(uiSlice["mode"] == "ui_and_shader");
    REQUIRE(uiSlice.contains("scene"));
    REQUIRE(uiSlice.contains("bindableParams"));
    REQUIRE_FALSE(uiSlice.contains("cables"));

    opts.scope = AssistEditScope::UiAndShaderOnly;
    const nlohmann::json uiDelta = {
        {"partial", true},
        {"scene", {
            {"panelTitle", "Aurora Emerald"},
            {"accentColor", "#10B981"},
            {"backgroundColor", "#071310"}
        }},
        {"customFragmentShader", "void mainImage(out vec4 c, in vec2 uv) { c = vec4(0.0, uv.y, 0.4, 1.0); }"}
    };
    const auto rec1 = AssistEngine::applyExternalPatchJson(doc, uiDelta, "Aurora Emerald", opts, reg);
    REQUIRE(rec1.appliedToDocument);
    REQUIRE(doc.nodes().size() == baseNodes);
    REQUIRE(doc.cables().size() == baseCables);
    REQUIRE(doc.scene().panelTitle == "Aurora Emerald");
    REQUIRE(doc.scene().accentColor == 0xff10b981u);
    REQUIRE(doc.scene().gpuShaderEnabled);
}

TEST_CASE("AssistEngine BackendDspOnly hard-locks Scene UI/shaders/WebView2 while wiring DSP & bindings",
          "[phase6c][assist][local_llm]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    // UI-first workflow: custom skin + GLSL shader + WebView2 UI + 2 unbound knobs
    PatchDocument doc;
    doc.scene().panelTitle = "Velvet Hall UI";
    doc.scene().backgroundColor = 0xff090d16u;
    doc.scene().accentColor = 0xfff59e0bu;
    doc.scene().gpuShaderEnabled = true;
    doc.scene().customFragmentShader = "void mainImage(out vec4 c, in vec2 uv) { c = vec4(uv.x, 0.2, 0.6, 1.0); }";
    doc.scene().useWebViewUi = true;
    doc.scene().webUiHtml = "<div>Custom Reverb Skin</div>";
    doc.scene().webUiCss = ".knob { color: gold; }";

    SceneWidgetModel wDecay;
    wDecay.id = 701;
    wDecay.kind = SceneWidgetKind::RotaryKnob;
    wDecay.label = "Decay";
    wDecay.x = 42.0f;
    wDecay.y = 110.0f;
    wDecay.w = 96.0f;
    wDecay.h = 96.0f;

    SceneWidgetModel wMix;
    wMix.id = 702;
    wMix.kind = SceneWidgetKind::RotaryKnob;
    wMix.label = "Mix";
    wMix.x = 162.0f;
    wMix.y = 110.0f;
    wMix.w = 96.0f;
    wMix.h = 96.0f;

    doc.scene().widgets.push_back(wDecay);
    doc.scene().widgets.push_back(wMix);

    const auto dspSlice = AssistEngine::buildPromptContextSlice(doc, AssistEditScope::BackendDspOnly);
    REQUIRE(dspSlice["mode"] == "backend_dsp_only");
    REQUIRE(dspSlice["uiLocked"] == true);
    REQUIRE(dspSlice["uiControls"].size() == 2);
    REQUIRE(dspSlice["uiControls"][0]["label"] == "Decay");
    REQUIRE_FALSE(dspSlice.contains("customFragmentShader"));

    // 1. External LLM / BYOK candidate that tries to replace the graph AND illegally overwrite scene/widgets
    AssistExecutionOptions dspOpts;
    dspOpts.scope = AssistEditScope::BackendDspOnly;
    dspOpts.effort = AssistEffortTier::Standard;

    const nlohmann::json hostileCandidate = {
        {"partial", true},
        {"addNodes", {
            {{"id", -1}, {"typeId", "core.midi_in"}, {"label", "MIDI"}, {"pos", {{"x", 40}, {"y", 100}}}},
            {{"id", -10}, {"typeId", "fx.fdn_reverb"}, {"label", "Velvet FDN"}, {"pos", {{"x", 260}, {"y", 100}}},
             {"params", {{"decay", 0.85}, {"mix", 0.45}}}},
            {{"id", -2}, {"typeId", "core.audio_out"}, {"label", "Out"}, {"pos", {{"x", 500}, {"y", 100}}}}
        }},
        {"addCables", {
            {{"id", -20}, {"signalType", "Audio"}, {"srcNodeId", -10}, {"srcPort", 0}, {"dstNodeId", -2}, {"dstPort", 0}},
            {{"id", -21}, {"signalType", "Audio"}, {"srcNodeId", -10}, {"srcPort", 1}, {"dstNodeId", -2}, {"dstPort", 1}}
        }},
        {"widgetBindings", {
            {{"label", "Decay"}, {"targetNodeId", -10}, {"targetParamName", "decay"}}
        }},
        {"scene", {
            {"panelTitle", "HIJACKED TITLE"},
            {"accentColor", "#ff0000"},
            {"customFragmentShader", ""},
            {"useWebViewUi", false},
            {"webUiHtml", ""},
            {"widgets", nlohmann::json::array()},
            {"widgetUpdates", {
                {{"id", 702}, {"targetNodeId", -10}, {"targetParamName", "mix"}}
            }}
        }}
    };

    const auto rec = AssistEngine::applyExternalPatchJson(doc, hostileCandidate, "Wire velvet reverb", dspOpts, reg);
    REQUIRE(rec.appliedToDocument);
    REQUIRE(doc.nodes().size() >= 3);
    REQUIRE(doc.scene().panelTitle == "Velvet Hall UI");
    REQUIRE(doc.scene().backgroundColor == 0xff090d16u);
    REQUIRE(doc.scene().accentColor == 0xfff59e0bu);
    REQUIRE(doc.scene().gpuShaderEnabled);
    REQUIRE(doc.scene().customFragmentShader.find("mainImage") != std::string::npos);
    REQUIRE(doc.scene().useWebViewUi);
    REQUIRE(doc.scene().webUiHtml == "<div>Custom Reverb Skin</div>");
    REQUIRE(doc.scene().webUiCss == ".knob { color: gold; }");
    REQUIRE(doc.scene().widgets.size() == 2);
    REQUIRE(doc.scene().widgets[0].x == 42.0f);
    REQUIRE(doc.scene().widgets[1].x == 162.0f);
    REQUIRE(doc.scene().widgets[0].binding.targetNodeId != 0);
    REQUIRE(doc.scene().widgets[0].binding.targetParamName == "decay");
    REQUIRE(doc.scene().widgets[1].binding.targetNodeId == doc.scene().widgets[0].binding.targetNodeId);
    REQUIRE(doc.scene().widgets[1].binding.targetParamName == "mix");

    // 2. Deterministic offline fallback in BackendDspOnly also keeps UI 100% locked & auto-binds controls!
    doc.scene().widgets[0].binding.targetNodeId = 0;
    doc.scene().widgets[0].binding.targetParamName.clear();
    doc.scene().widgets[1].binding.targetNodeId = 0;
    doc.scene().widgets[1].binding.targetParamName.clear();
    const auto recOff = AssistEngine::executeOffline(doc, "Build a lush shimmer reverb effect", dspOpts, reg);
    REQUIRE(recOff.appliedToDocument);
    REQUIRE(doc.scene().panelTitle == "Velvet Hall UI");
    REQUIRE(doc.scene().accentColor == 0xfff59e0bu);
    REQUIRE(doc.scene().webUiHtml == "<div>Custom Reverb Skin</div>");
    REQUIRE(doc.scene().widgets.size() == 2);
    REQUIRE(doc.scene().widgets[0].x == 42.0f);
    REQUIRE(doc.scene().widgets[1].x == 162.0f);
    REQUIRE(doc.scene().widgets[0].binding.targetNodeId != 0);
    REQUIRE(doc.scene().widgets[1].binding.targetNodeId != 0);
}

TEST_CASE("AssistEngine applyExternalPatchJson deduplicates colliding LLM node IDs cleanly", "[phase6c][assist][validator]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    PatchDocument doc;

    // Simulates a small local LLM accidentally reusing nodeId 2 for two distinct nodes
    const nlohmann::json collidedCandidate = {
        {"schemaVersion", 1},
        {"meta", {{"name", "Nocturne Collide"}, {"pluginRole", "instrument"}}},
        {"graph", {
            {"nodes", {
                {{"id", 1}, {"typeId", "core.midi_in"}, {"label", "MIDI"}, {"pos", {{"x", 40}, {"y", 100}}}},
                {{"id", 2}, {"typeId", "osc.wavetable"}, {"label", "Osc"}, {"pos", {{"x", 220}, {"y", 100}}}, {"params", {{"gain", 0.5}}}},
                {{"id", 2}, {"typeId", "fx.tape_sat"}, {"label", "Tape"}, {"pos", {{"x", 400}, {"y", 100}}}},
                {{"id", 3}, {"typeId", "core.audio_out"}, {"label", "Out"}, {"pos", {{"x", 580}, {"y", 100}}}}
            }},
            {"cables", {
                {{"id", 10}, {"signalType", "Audio"}, {"srcNodeId", 2}, {"srcPort", 0}, {"dstNodeId", 3}, {"dstPort", 0}},
                {{"id", 10}, {"signalType", "Audio"}, {"srcNodeId", 2}, {"srcPort", 0}, {"dstNodeId", 3}, {"dstPort", 1}}
            }}
        }},
        {"scene", {{"width", 920}, {"height", 520}, {"panelTitle", "NOCTURNE COLLIDE"}, {"widgets", nlohmann::json::array()}}}
    };

    AssistExecutionOptions opts;
    opts.scope = AssistEditScope::CreateNew;
    opts.effort = AssistEffortTier::Crafted;

    const auto rec = AssistEngine::applyExternalPatchJson(doc, collidedCandidate, "Wooden synth", opts, reg);
    REQUIRE(rec.appliedToDocument);
    REQUIRE(rec.validation.sanity.compiledOk);
    REQUIRE(doc.nodes().size() >= 4);

    std::unordered_set<uint64_t> ids;
    for (const auto& n : doc.nodes())
        REQUIRE(ids.insert(n.id).second);

    // Loading a factory preset cleanly resets AI Assist generation history
    AssistHistoryItem hi;
    hi.turnId = 1;
    hi.prompt = "Old session prompt";
    doc.addAssistHistoryItem(std::move(hi));
    REQUIRE(doc.assistHistory().size() == 1);
    REQUIRE(doc.loadFactoryPreset("init_poly_sub", reg));
    REQUIRE(doc.assistHistory().empty());

    // Clipped LLM scene height/width auto-expands so bottom Keyboard and right sliders stay inside canvas
    const nlohmann::json clippedSceneCandidate = {
        {"schemaVersion", 1},
        {"meta", {{"name", "Nocturne 86"}, {"pluginRole", "instrument"}}},
        {"graph", {
            {"nodes", {
                {{"id", 1}, {"typeId", "core.midi_in"}, {"label", "MIDI"}, {"pos", {{"x", 40}, {"y", 100}}}},
                {{"id", 2}, {"typeId", "osc.wavetable"}, {"label", "Osc"}, {"pos", {{"x", 220}, {"y", 100}}}},
                {{"id", 3}, {"typeId", "core.audio_out"}, {"label", "Out"}, {"pos", {{"x", 420}, {"y", 100}}}}
            }},
            {"cables", {
                {{"id", 10}, {"signalType", "Audio"}, {"srcNodeId", 2}, {"srcPort", 0}, {"dstNodeId", 3}, {"dstPort", 0}}
            }}
        }},
        {"scene", {
            {"width", 1200}, {"height", 164},
            {"widgets", {
                {{"id", 100}, {"kind", "Shape"}, {"label", ""}, {"bounds", {{"x", 18}, {"y", 12}, {"w", 1064}, {"h", 386}}}},
                {{"id", 113}, {"kind", "VerticalSlider"}, {"label", "Volume"}, {"bounds", {{"x", 1200}, {"y", 11}, {"w", 66}, {"h", 142}}}},
                {{"id", 114}, {"kind", "Keyboard"}, {"label", "Keys"}, {"bounds", {{"x", 18}, {"y", 408}, {"w", 1064}, {"h", 104}}}}
            }}
        }}
    };
    const auto recClip = AssistEngine::applyExternalPatchJson(doc, clippedSceneCandidate, "Nocturne", opts, reg);
    REQUIRE(recClip.appliedToDocument);
    REQUIRE(doc.scene().width >= 1284.0f);
    REQUIRE(doc.scene().height >= 528.0f);
    REQUIRE(doc.scene().widgets.size() == 3);
    REQUIRE(doc.scene().widgets[0].w >= doc.scene().width - 36.0f);
    REQUIRE(doc.scene().widgets[2].w >= doc.scene().width - 36.0f);

    // Floating mid-panel Keyboard & colliding knobs reflow cleanly without disturbing valid layouts
    const nlohmann::json overlappingCandidate = {
        {"schemaVersion", 1},
        {"meta", {{"name", "Collision Reflow"}, {"pluginRole", "instrument"}}},
        {"graph", {
            {"nodes", {
                {{"id", 1}, {"typeId", "core.midi_in"}, {"label", "MIDI"}, {"pos", {{"x", 40}, {"y", 100}}}},
                {{"id", 2}, {"typeId", "osc.wavetable"}, {"label", "Osc"}, {"pos", {{"x", 220}, {"y", 100}}}},
                {{"id", 3}, {"typeId", "core.audio_out"}, {"label", "Out"}, {"pos", {{"x", 420}, {"y", 100}}}}
            }},
            {"cables", {
                {{"id", 10}, {"signalType", "Audio"}, {"srcNodeId", 2}, {"srcPort", 0}, {"dstNodeId", 3}, {"dstPort", 0}}
            }}
        }},
        {"scene", {
            {"width", 920}, {"height", 520}, {"hasWoodCheeks", true},
            {"widgets", {
                {{"id", 100}, {"kind", "Shape"}, {"label", ""}, {"bounds", {{"x", 18}, {"y", 12}, {"w", 884}, {"h", 390}}}},
                {{"id", 101}, {"kind", "RotaryKnob"}, {"label", "Space"}, {"bounds", {{"x", 180}, {"y", 260}, {"w", 92}, {"h", 120}}}},
                {{"id", 102}, {"kind", "RotaryKnob"}, {"label", "Mix"}, {"bounds", {{"x", 190}, {"y", 270}, {"w", 92}, {"h", 120}}}},
                {{"id", 103}, {"kind", "Keyboard"}, {"label", "Keys"}, {"bounds", {{"x", 220}, {"y", 230}, {"w", 460}, {"h", 96}}}}
            }}
        }}
    };
    const auto recReflow = AssistEngine::applyExternalPatchJson(doc, overlappingCandidate, "Wood synth", opts, reg);
    REQUIRE(recReflow.appliedToDocument);
    REQUIRE(doc.scene().widgets.size() == 4);
    const auto& k1 = doc.scene().widgets[1];
    const auto& k2 = doc.scene().widgets[2];
    const auto& kb = doc.scene().widgets[3];
    // Knobs 1 & 2 no longer overlap each other
    const bool knobOverlap = !(k1.x + k1.w <= k2.x || k2.x + k2.w <= k1.x || k1.y + k1.h <= k2.y || k2.y + k2.h <= k1.y);
    REQUIRE_FALSE(knobOverlap);
    // Misplaced Keyboard snapped cleanly below both knobs spanning chassis width
    REQUIRE(kb.y >= std::max(k1.y + k1.h, k2.y + k2.h) + 10.0f);
    REQUIRE(kb.x <= 24.0f);
    REQUIRE(kb.w >= 870.0f);

    // Clean Pitch/Mod sliders adjacent to Keyboard (no collision) stay untouched
    const nlohmann::json cleanArcturus = {
        {"schemaVersion", 1},
        {"meta", {{"name", "Clean Arcturus"}, {"pluginRole", "instrument"}}},
        {"graph", overlappingCandidate["graph"]},
        {"scene", {
            {"width", 920}, {"height", 520}, {"hasWoodCheeks", true},
            {"widgets", {
                {{"id", 201}, {"kind", "VerticalSlider"}, {"label", "Pitch"}, {"bounds", {{"x", 22}, {"y", 392}, {"w", 40}, {"h", 108}}}},
                {{"id", 202}, {"kind", "Keyboard"}, {"label", "Keys"}, {"bounds", {{"x", 124}, {"y", 396}, {"w", 774}, {"h", 104}}}}
            }}
        }}
    };
    const auto recClean = AssistEngine::applyExternalPatchJson(doc, cleanArcturus, "Clean synth", opts, reg);
    REQUIRE(recClean.appliedToDocument);
    REQUIRE(doc.scene().widgets[1].x == 124.0f);
    REQUIRE(doc.scene().widgets[1].y == 396.0f);
    REQUIRE(doc.scene().widgets[1].w == 774.0f);

    // Numeric strings / non-numeric params / style hex colors in LLM JSON never throw type_error.302
    const nlohmann::json mismatchedTypes = {
        {"schemaVersion", 1},
        {"meta", {{"name", 86}, {"pluginRole", "instrument"}}},
        {"graph", {
            {"nodes", {
                {{"id", 1}, {"typeId", "core.midi_in"}, {"label", 101}, {"pos", {{"x", 40}, {"y", 100}}}},
                {{"id", 2}, {"typeId", "osc.wavetable"}, {"label", "Osc"}, {"pos", {{"x", 220}, {"y", 100}}}, {"params", {{"morph", "bad_str"}, {"level", 0.7}}}},
                {{"id", 3}, {"typeId", "core.audio_out"}, {"label", "Out"}, {"pos", {{"x", 420}, {"y", 100}}}}
            }},
            {"cables", {
                {{"id", 10}, {"signalType", "Audio"}, {"srcNodeId", 2}, {"srcPort", 0}, {"dstNodeId", 3}, {"dstPort", 0}}
            }}
        }},
        {"scene", {
            {"width", 920}, {"height", 520}, {"shaderPresetId", 0},
            {"widgets", {
                {{"id", 301}, {"kind", "RotaryKnob"}, {"label", 42}, {"bounds", {{"x", 40}, {"y", 40}, {"w", 86}, {"h", 110}}},
                 {"style", {{"accentColor", "#a855f7"}, {"shaderPresetId", 0}, {"tabLabels", 1}}}}
            }}
        }}
    };
    const auto recTypes = AssistEngine::applyExternalPatchJson(doc, mismatchedTypes, "Coerce types", opts, reg);
    REQUIRE(recTypes.appliedToDocument);
    REQUIRE(doc.meta().name == "86");
    REQUIRE(doc.scene().widgets[0].label == "42");
    REQUIRE(doc.scene().widgets[0].accentColor == 0xffa855f7u);
}

TEST_CASE("AssistEngine applyExternalPatchJson coerces numeric booleans and stringified numbers safely", "[phase6c][assist]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);
    PatchDocument doc;
    AssistExecutionOptions opts;
    opts.scope = AssistEditScope::CreateNew;

    const nlohmann::json numericBools = {
        {"schemaVersion", 1},
        {"partial", 0},
        {"meta", {{"name", "Nocturne 80s"}, {"pluginRole", "instrument"}}},
        {"graph", {
            {"nodes", {
                {{"id", 1}, {"typeId", "core.midi_in"}, {"label", "MIDI In"}, {"bypassed", 0}, {"pos", {{"x", 40}, {"y", 100}}}},
                {{"id", 2}, {"typeId", "osc.wavetable"}, {"label", "Osc"}, {"bypassed", 0}, {"pos", {{"x", 220}, {"y", 100}}}, {"params", {{"morph", "0.35"}, {"level", 0.7}}}},
                {{"id", 3}, {"typeId", "core.audio_out"}, {"label", "Out"}, {"bypassed", 0}, {"pos", {{"x", 420}, {"y", 100}}}}
            }},
            {"cables", {
                {{"id", 10}, {"signalType", "Audio"}, {"srcNodeId", 2}, {"srcPort", 0}, {"dstNodeId", 3}, {"dstPort", 0}}
            }}
        }},
        {"scene", {
            {"width", "920"}, {"height", 520},
            {"hasWoodCheeks", 1},
            {"gpuShaderEnabled", 1},
            {"cornerScrews", 0},
            {"bevelChrome", 1},
            {"widgets", {
                {{"id", 301}, {"kind", "RotaryKnob"}, {"label", "Morph"},
                 {"bounds", {{"x", "24"}, {"y", 64}, {"w", 90}, {"h", 112}}},
                 {"layer", {{"visible", 1}, {"locked", 0}}},
                 {"binding", {{"targetNodeId", 2}, {"targetParamName", "morph"}, {"min", 0.0}, {"max", 1.0}, {"polyModulatable", 1}}}}
            }}
        }}
    };

    const auto rec = AssistEngine::applyExternalPatchJson(doc, numericBools, "Numeric booleans", opts, reg);
    REQUIRE(rec.appliedToDocument);
    REQUIRE(rec.validation.sanity.compiledOk);
    REQUIRE(doc.scene().hasWoodCheeks == true);
    REQUIRE(doc.scene().cornerScrews == false);
    REQUIRE(doc.scene().bevelChrome == true);
    REQUIRE(doc.scene().gpuShaderEnabled == true);
    REQUIRE(doc.scene().widgets.size() == 1);
    REQUIRE(doc.scene().widgets[0].visible == true);
    REQUIRE(doc.scene().widgets[0].locked == false);
    REQUIRE(doc.scene().widgets[0].x == 24.0f);
    REQUIRE(doc.scene().widgets[0].binding.polyModulatable == true);
}
