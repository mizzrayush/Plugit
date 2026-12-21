#include <catch2/catch_test_macros.hpp>
#include <juce_events/juce_events.h>
#include "AllocGuard.h"
#include "plugit/core/VisualTelemetry.h"
#include "plugit/model/PatchDocument.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/runtime/HardwareSkinRenderer.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include "plugit/runtime/SceneGpuRenderer.h"
#include "plugit/runtime/ScenePerformComponent.h"
#include "plugit/runtime/ShaderPresets.h"
#include <array>
#include <cmath>

using namespace plugit::core;
using namespace plugit::model;
using namespace plugit::nodes;
using namespace plugit::runtime;

TEST_CASE("ShaderPresets catalog contains 35 valid GLSL shaders and validator rejects invalid GLSL", "[phase5c][shaders]")
{
    const auto& cat = ShaderPresets::catalog();
    REQUIRE(cat.size() >= 8);
    REQUIRE(cat.size() == 35);
    for (const auto& s : cat) {
        REQUIRE(ShaderPresets::find(s.id) != nullptr);
        const auto res = ShaderPresets::validateFragmentSource(s.fragmentSource);
        REQUIRE(res.valid);
    }
    REQUIRE_FALSE(ShaderPresets::validateFragmentSource("").valid);
    REQUIRE_FALSE(ShaderPresets::validateFragmentSource("void main() { int x = 1; }").valid);
    REQUIRE_FALSE(ShaderPresets::validateFragmentSource("void main() { gl_FragColor = vec4(1.0);").valid);
}

TEST_CASE("VisualTelemetryBridge computes 64-bin spectrum and RMS with ZERO heap allocations", "[phase5c][telemetry]")
{
    VisualTelemetryBridge bridge;
    bridge.prepare(48000.0);

    std::array<float, 64> left{}, right{}, cv{};
    cv[0] = 0.77f;
    for (size_t i = 0; i < 64; ++i) {
        const float v = 0.6f * std::sin(6.2831853f * 1000.0f * static_cast<float>(i) / 48000.0f);
        left[i] = v;
        right[i] = v;
    }

    {
        plugit::testing::ScopedNoAllocs guard;
        for (int b = 0; b < 6; ++b)
            bridge.pushAudioSubBlock(left, right, cv);
        REQUIRE(guard.count() == 0);
    }

    VisualTelemetryFrame frame{};
    bridge.readLatest(frame);
    REQUIRE(frame.rmsL > 0.3f);
    REQUIRE(frame.peakR > 0.5f);
    REQUIRE(frame.stereoCorrelation > 0.9f);
    REQUIRE(frame.cvUniforms[0] == 0.77f);

    float specEnergy = 0.0f;
    for (float b : frame.spectrumBins) specEnergy += b;
    REQUIRE(specEnergy > 0.5f);
}

TEST_CASE("PlugitAudioProcessor pushes VisualTelemetry in processBlock with zero allocs & Scene skins render cleanly", "[phase5c][runtime][skins]")
{
    juce::ScopedJuceInitialiser_GUI juceInit;
    PlugitAudioProcessor proc;
    if (proc.registry().count() == 0)
        registerAllBuiltinNodes(proc.registry());

    uint64_t oscId = 0;
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        REQUIRE(proc.patchDocument().loadFactoryPreset("init_poly_sub", proc.registry()));
        auto& doc = proc.patchDocument();
        auto& sc = doc.scene();
        sc.skin = SceneSkinPreset::NacrePearl;
        sc.shaderPresetId = "nacre_pearl";
        sc.customFragmentShader = "void main() { gl_FragColor = vec4(0.2, 0.4, 0.5, 1.0); }";
        sc.gpuShaderEnabled = true;

        for (const auto& n : doc.nodes()) {
            if (n.typeId == "osc.basic") { oscId = n.id; break; }
        }

        SceneWidgetModel orb;
        orb.kind = SceneWidgetKind::ShaderOrb;
        orb.label = "Shimmer";
        orb.x = 360.0f; orb.y = 80.0f; orb.w = 200.0f; orb.h = 200.0f;
        orb.binding.targetNodeId = oscId;
        doc.addSceneWidget(orb, false);

        SceneWidgetModel spec;
        spec.kind = SceneWidgetKind::SpectrumAnalyzer;
        spec.label = "Spectrum";
        spec.x = 40.0f; spec.y = 320.0f; spec.w = 260.0f; spec.h = 110.0f;
        doc.addSceneWidget(spec, false);

        SceneWidgetModel tabs;
        tabs.kind = SceneWidgetKind::TabRack;
        tabs.tabLabels = "REVERB|DELAY|TONE";
        tabs.tabGroupIndex = 0;
        tabs.x = 340.0f; tabs.y = 300.0f; tabs.w = 240.0f; tabs.h = 34.0f;
        doc.addSceneWidget(tabs, false);

        SceneWidgetModel dice;
        dice.kind = SceneWidgetKind::DiceButton;
        dice.x = 620.0f; dice.y = 300.0f; dice.w = 48.0f; dice.h = 48.0f;
        doc.addSceneWidget(dice, false);
    }

    proc.prepareToPlay(48000.0, 256);
    proc.pushEditorMidi(0x90u, 60, 120);

    juce::AudioBuffer<float> buf(2, 256);
    juce::MidiBuffer midi;
    {
        plugit::testing::ScopedNoAllocs guard;
        for (int b = 0; b < 4; ++b) {
            buf.clear();
            proc.processBlock(buf, midi);
        }
        REQUIRE(guard.count() == 0);
    }

    VisualTelemetryFrame tel{};
    proc.readVisualTelemetry(tel);
    REQUIRE(tel.elapsedSeconds > 0.004);

    // JSON roundtrip check for Phase 5C SceneModel fields
    nlohmann::json saved;
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        saved = proc.patchDocument().toJson();
    }
    PatchDocument reloaded;
    REQUIRE(reloaded.fromJson(saved, proc.registry()));
    REQUIRE(reloaded.scene().skin == SceneSkinPreset::NacrePearl);
    REQUIRE(reloaded.scene().shaderPresetId == "nacre_pearl");
    REQUIRE(reloaded.scene().gpuShaderEnabled);

    // Offscreen paint check across all 5 hardware skin presets
    ScenePerformComponent perform(proc);
    perform.setSize(920, 520);
    juce::Image img(juce::Image::ARGB, 920, 520, true);
    for (int s = 0; s < 5; ++s) {
        {
            std::lock_guard<std::mutex> lock(proc.modelMutex());
            proc.patchDocument().scene().skin = static_cast<SceneSkinPreset>(s);
        }
        juce::Graphics g(img);
        perform.paint(g);
    }

    proc.releaseResources();
}

TEST_CASE("SceneGpuRenderer::validateFragmentShaderSafety permits all built-in presets and rejects GPU-hang loops",
          "[phase5c][shaders][safety]")
{
    std::string reason;
    for (const auto& s : ShaderPresets::catalog()) {
        INFO("preset=" << s.id);
        REQUIRE(SceneGpuRenderer::validateFragmentShaderSafety(s.fragmentSource, reason));
        REQUIRE(reason.empty());
    }

    const std::string validCustom =
        "#version 330 core\n"
        "// while we wait for inspiration\n"
        "/* do something nice */\n"
        "out vec4 fragColor;\n"
        "void main() {\n"
        "    float acc = 0.0;\n"
        "    for (int i = 0; i < 64; ++i) { acc += 0.01; }\n"
        "    fragColor = vec4(acc, acc, acc, 1.0);\n"
        "}\n";
    REQUIRE(SceneGpuRenderer::validateFragmentShaderSafety(validCustom, reason));

    REQUIRE_FALSE(SceneGpuRenderer::validateFragmentShaderSafety(
        "void main() { while (true) {} }", reason));
    REQUIRE_FALSE(SceneGpuRenderer::validateFragmentShaderSafety(
        "void main() { float x = 0.0; do { x += 1.0; } while (x < 10.0); }", reason));
    REQUIRE_FALSE(SceneGpuRenderer::validateFragmentShaderSafety(
        "void main() { for (;;) {} }", reason));
    REQUIRE_FALSE(SceneGpuRenderer::validateFragmentShaderSafety(
        "void main() { for (int i = 0; i < 512; ++i) {} }", reason));
    REQUIRE_FALSE(SceneGpuRenderer::validateFragmentShaderSafety(
        "void main() { for (int a=0;a<2;++a) { for (int b=0;b<2;++b) { for (int c=0;c<2;++c) { for (int d=0;d<2;++d) {} } } } }",
        reason));
    REQUIRE_FALSE(SceneGpuRenderer::validateFragmentShaderSafety(
        "void main() { for (int i=0;i<64;++i) { for (int j=0;j<64;++j) {} } }",
        reason));
    REQUIRE(SceneGpuRenderer::validateFragmentShaderSafety(
        "void main() { for (int y=-1;y<=1;++y) { for (int x=-1;x<=1;++x) {} } }",
        reason));
}
