#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include <juce_events/juce_events.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include "AllocGuard.h"
#include "plugit/core/GraphCompiler.h"
#include "plugit/core/VisualTelemetry.h"
#include "plugit/core/scene/GameWorldEngine.h"
#include "plugit/core/scene/MeshGeometry.h"
#include "plugit/core/scene/MultipassShaderParser.h"
#include "plugit/core/scene/SceneGraphTypes.h"
#include "plugit/core/scene/SceneMath.h"
#include "plugit/core/scene/SceneScriptEngine.h"
#include "plugit/core/scene/SurfaceShaderCompiler.h"
#include "plugit/editor/ExportDialogComponent.h"
#include "plugit/export/ExportBuilder.h"
#include "plugit/model/PatchDocument.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/NodeRegistry.h"
#include "plugit/nodes/SceneNodes.h"
#include "plugit/runtime/LiveScene2DRenderer.h"
#include "plugit/runtime/LiveSceneRuntime.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include "plugit/runtime/PlugitExportedProcessor.h"
#include "plugit/runtime/SceneGpuRenderer.h"
#include "plugit/runtime/ScriptCanvasRenderer.h"
#include "plugit/runtime/ShaderPresets.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

using namespace plugit;

namespace {

struct OptionalJuceGuiGuard {
    std::unique_ptr<juce::ScopedJuceInitialiser_GUI> init;
    OptionalJuceGuiGuard()
    {
        if (juce::MessageManager::getInstanceWithoutCreating() == nullptr)
            init = std::make_unique<juce::ScopedJuceInitialiser_GUI>();
    }
};

} // namespace

TEST_CASE("Wave 7 P0: GraphCompiler input probes, zero-alloc Scene2DSpriteNode & pendulum_wave_3d RMS",
          "[wave7][p0][graph][alloc]")
{
    OptionalJuceGuiGuard gui;
    nodes::NodeRegistry reg;
    nodes::registerAllBuiltinNodes(reg);

    // P0 #1: GraphCompiler input-pin portProbe nodeId matches topological nodeId cleanly
    {
        auto osc = reg.create("osc.basic");
        auto gain = reg.create("util.gain");
        auto out = reg.create("core.audio_out");
        REQUIRE(osc != nullptr);
        REQUIRE(gain != nullptr);
        REQUIRE(out != nullptr);
        std::array<core::GraphNodeDesc, 3> gn{{
            {400u, out.get(), false},
            {200u, osc.get(), false},
            {300u, gain.get(), false}
        }};
        std::array<core::GraphCableDesc, 2> gc{{
            {200u, 0u, 300u, 0u},
            {300u, 0u, 400u, 0u}
        }};
        auto cr = core::GraphCompiler::compile(gn, gc, 400u);
        REQUIRE(cr.success);
        REQUIRE(cr.tape != nullptr);
        bool foundGainInputProbe = false;
        for (const auto& pr : cr.tape->portProbes) {
            if (!pr.isOutput && pr.nodeId == 300u && pr.portIndex == 0u)
                foundGainInputProbe = true;
        }
        REQUIRE(foundGainInputProbe);
    }

    // P0 #2: Scene2DSpriteNode::setParameter performs ZERO heap allocations on audio thread
    {
        auto spr = reg.create("scene2d.sprite");
        REQUIRE(spr != nullptr);
        spr->prepare(48000.0, core::kSubBlockSize);
        {
            testing::ScopedNoAllocs guard;
            spr->setParameter(0, 1.0f);
            spr->setParameter(1, 2.0f);
            REQUIRE(guard.count() == 0);
        }
        auto* sn = dynamic_cast<nodes::SceneGraphNodeBase*>(spr.get());
        REQUIRE(sn != nullptr);
        sn->applyPendingUiUpdates();
        REQUIRE(sn->asSprite2D() != nullptr);
        REQUIRE(sn->asSprite2D()->gridSize == 32u);
    }

    // P0 #6: pendulum_wave_3d factory preset is silent when no MIDI is held and renders non-zero RMS on NoteOn
    {
        runtime::PlugitAudioProcessor proc;
        nodes::registerAllBuiltinNodes(proc.registry());
        {
            std::lock_guard<std::mutex> lock(proc.modelMutex());
            REQUIRE(proc.patchDocument().loadFactoryPreset("pendulum_wave_3d", proc.registry()));
        }
        proc.prepareToPlay(48000.0, 256);
        juce::AudioBuffer<float> buf(2, 256);
        juce::MidiBuffer emptyMidi;
        float idleEnergy = 0.0f;
        for (int b = 0; b < 8; ++b) {
            buf.clear();
            proc.processBlock(buf, emptyMidi);
            for (int i = 0; i < 256; ++i)
                idleEnergy += buf.getSample(0, i) * buf.getSample(0, i);
        }
        REQUIRE(idleEnergy < 1.0e-6f);

        juce::MidiBuffer noteMidi;
        noteMidi.addEvent(juce::MidiMessage::noteOn(1, 60, static_cast<juce::uint8>(110)), 0);
        float playedEnergy = 0.0f;
        for (int b = 0; b < 8; ++b) {
            buf.clear();
            proc.processBlock(buf, b == 0 ? noteMidi : emptyMidi);
            for (int i = 0; i < 256; ++i)
                playedEnergy += buf.getSample(0, i) * buf.getSample(0, i);
        }
        REQUIRE(playedEnergy > 1.0e-4f);
    }
}

TEST_CASE("Wave 7 P0: scene.zone, scene.shader_code & Scene3DShapeNode rotX/Y/Z sync cleanly",
          "[wave7][p0][scene]")
{
    OptionalJuceGuiGuard gui;
    runtime::PlugitAudioProcessor proc;
    nodes::registerAllBuiltinNodes(proc.registry());

    uint64_t zoneId = 0, shCodeId = 0, shapeId = 0, viewId = 0, rootId = 0;
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        auto& doc = proc.patchDocument();
        doc.clear(false);
        zoneId = doc.addNode(proc.registry(), "scene.zone", 100.0f, 100.0f, false);
        shCodeId = doc.addNode(proc.registry(), "scene.shader_code", 100.0f, 220.0f, false);
        shapeId = doc.addNode(proc.registry(), "scene3d.shape", 250.0f, 100.0f, false);
        viewId = doc.addNode(proc.registry(), "scene3d.view", 420.0f, 100.0f, false);
        rootId = doc.addNode(proc.registry(), "scene.root", 620.0f, 100.0f, false);

        doc.setNodeParam(zoneId, "showZones", 1.0f, false);
        doc.setNodeParam(zoneId, "type", 2.0f, false);
        doc.setNodeParam(zoneId, "x", 0.25f, false);
        doc.setNodeParam(zoneId, "y", 0.25f, false);
        doc.setNodeParam(zoneId, "w", 0.45f, false);
        doc.setNodeParam(zoneId, "h", 0.45f, false);

        doc.setNodeParam(shapeId, "rotX", 30.0f, false);
        doc.setNodeParam(shapeId, "rotY", 45.0f, false);
        doc.setNodeParam(shapeId, "rotZ", 60.0f, false);

        if (auto* sn = dynamic_cast<nodes::SceneGraphNodeBase*>(doc.findNode(shCodeId)->processor.get())) {
            sn->setProgramSource("#pass Image\nvoid mainImage(out vec4 c, vec2 u) { c = vec4(u, 0.5, 1.0); }");
        }

        doc.addCable(core::SignalType::SceneObject, zoneId, 0, rootId, 4, false);
        doc.addCable(core::SignalType::SceneObject, shCodeId, 0, rootId, 4, false);
        doc.addCable(core::SignalType::SceneObject, shapeId, 0, viewId, 0, false);
        doc.addCable(core::SignalType::SceneObject, viewId, 0, rootId, 4, false);
    }

    proc.prepareToPlay(48000.0, 256);
    runtime::LiveSceneRuntime rt;
    core::VisualTelemetryFrame tele{};
    rt.tickAndRender(proc, tele, 320, 200, 1.0f / 60.0f);

    // scene.shader_code propagated to LiveSceneRuntime
    REQUIRE(rt.getActiveShaderCode().find("mainImage") != std::string::npos);

    // scene.zone synced into LiveSceneZones and bank receives zone state on click (default rect: x=0.1..0.3, y=0.1..0.3 bottom-left)
    REQUIRE(rt.zones().zones().size() == 1);
    const auto bounds = juce::Rectangle<float>(0.0f, 0.0f, 320.0f, 200.0f);
    REQUIRE(rt.handleMouseDown(proc, {64.0f, 160.0f}, bounds, false, false));
    REQUIRE(proc.spatialAudioEngine().inputBank()->zoneValue(0) == Catch::Approx(1.0f).margin(0.05f));
    rt.handleMouseUp(proc, false);

    // Scene3DShapeNode rotX/Y/Z stays constant across time without forced auto-spin
    const auto m1 = rt.lastPacket().objects[0].model.m;
    rt.tickAndRender(proc, tele, 320, 200, 0.25f);
    const auto m2 = rt.lastPacket().objects[0].model.m;
    for (size_t i = 0; i < 16; ++i)
        REQUIRE(m1[i] == Catch::Approx(m2[i]).margin(1.0e-4f));
}

TEST_CASE("Wave 7 P1: 8-channel audio, core.midi_out, DynamicSlotParameter & Named Datit Library Params",
          "[wave7][p1][audio][midi][slots]")
{
    OptionalJuceGuiGuard gui;
    runtime::PlugitAudioProcessor proc;
    nodes::registerAllBuiltinNodes(proc.registry());

    uint64_t ainId = 0, aoutId = 0, mgenId = 0, moutId = 0, oscId = 0;
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        auto& doc = proc.patchDocument();
        doc.clear(false);
        ainId = doc.addNode(proc.registry(), "core.audio_in", 40.0f, 80.0f, false);
        aoutId = doc.addNode(proc.registry(), "core.audio_out", 400.0f, 80.0f, false);
        doc.setNodeParam(aoutId, "gain", 1.0f, false);
        mgenId = doc.addNode(proc.registry(), "midi.note_gen", 40.0f, 240.0f, false);
        moutId = doc.addNode(proc.registry(), "core.midi_out", 400.0f, 240.0f, false);
        oscId = doc.addNode(proc.registry(), "osc.basic", 40.0f, 380.0f, false);
        const uint64_t osc2Id = doc.addNode(proc.registry(), "osc.basic", 180.0f, 380.0f, false);

        // Route channels 2 & 7 directly through 8ch AudioIn -> AudioOut
        doc.addCable(core::SignalType::Audio, ainId, 2, aoutId, 2, false);
        doc.addCable(core::SignalType::Audio, ainId, 7, aoutId, 7, false);
        doc.addCable(core::SignalType::Midi, mgenId, 0, moutId, 0, false);

        // Expose two identical param names to test [2] disambiguation in Studio mode
        doc.addOrUpdateBinding({1001u, oscId, "freq", "pitch_1", "Pitch", 0, 20.0f, 20000.0f, 440.0f, 1.0f, "Hz"}, false);
        doc.addOrUpdateBinding({1002u, osc2Id, "freq", "pitch_2", "Pitch", 1, 20.0f, 20000.0f, 880.0f, 1.0f, "Hz"}, false);
    }

    proc.recompileGraph();
    const auto& params = proc.getParameters();
    REQUIRE(params.size() >= 2);
    REQUIRE(params[0]->getName(64).toStdString() == "Pitch");
    REQUIRE(params[1]->getName(64).toStdString() == "Pitch [2]");

    proc.setMasterVolume(1.0f);
    proc.setPlayConfigDetails(8, 8, 48000.0, 256);
    proc.prepareToPlay(48000.0, 256);

    juce::AudioBuffer<float> buf(8, 256);
    buf.clear();
    for (int i = 0; i < 256; ++i) {
        buf.setSample(2, i, 0.35f);
        buf.setSample(7, i, -0.55f);
    }
    juce::MidiBuffer midi;
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        proc.patchDocument().setNodeParam(mgenId, "trigger", 1.0f, false);
    }
    proc.processBlock(buf, midi);
    REQUIRE(buf.getSample(2, 128) == Catch::Approx(0.35f).margin(1e-4f));
    REQUIRE(buf.getSample(7, 128) == Catch::Approx(-0.55f).margin(1e-4f));

    // Named Datit Library Params (no generic "Param 1" fallback on curated library nodes)
    auto diode = proc.registry().create("datit.diode_ladder");
    REQUIRE(diode != nullptr);
    REQUIRE(diode->getParameters().size() >= 2);
    REQUIRE(std::string(diode->getParameters()[0].displayName) == "Cutoff");
    REQUIRE(std::string(diode->getParameters()[0].unit) == "Hz");
}

TEST_CASE("Wave 7 P1: Multipass Shared Header & QuickJS global functions + View3D ScriptCanvasRenderer",
          "[wave7][p1][shader][quickjs]")
{
    // Multipass shared header prepended + PASS_A / PASS_IMAGE + Zone/Key helpers
    const std::string shaderSrc =
        "vec3 palette(float t) { return vec3(t, 0.5, 1.0 - t); }\n"
        "#pass A\n"
        "void mainImage(out vec4 o, vec2 u) { float z = zoneValue(0); o = vec4(palette(z), 1.0); }\n"
        "#pass Image\n"
        "void mainImage(out vec4 o, vec2 u) { o = texture(iChannel0, u) + float(keyDown(65)) * 0.1; }\n";
    const auto parsed = core::scene::MultipassShaderParser::parse(shaderSrc);
    REQUIRE(parsed.valid);
    REQUIRE(parsed.hasPassA);
    REQUIRE(parsed.hasPassImage);
    REQUIRE(parsed.passes[0].synthesizedGlsl.find("palette(float t)") != std::string::npos);
    REQUIRE(parsed.passes[0].synthesizedGlsl.find("#define PASS_A 1") != std::string::npos);
    REQUIRE(parsed.passes[1].synthesizedGlsl.find("#define PASS_IMAGE 1") != std::string::npos);

    // QuickJS MNodes-style global onStart / onTick / onKey, o.set(), save.game bool/string, View3D draw
    const auto tmpSave = (std::filesystem::temp_directory_path() / "plugit_wave7_qjs.json").string();
    std::error_code ec;
    std::filesystem::remove(tmpSave, ec);

    {
        core::scene::SceneScriptEngine eng;
        eng.setSaveFilePath(tmpSave);
        constexpr std::string_view kJs = R"JS(
            const c = canvas(1).size(320, 200);
            const r = c.rect(10, 10, 40, 20, "#ff0000");
            const v = c.view3d(80, 10, 200, 160);
            v.sphere({ x: 0, y: 1, z: 0, r: 0.7, color: "#38bdf8" });
            function onStart() {
                r.set({ x: 30, w: 60 });
                save.game().slot(2).set("hero", "Nova");
                save.game().slot(2).set("cleared", true);
                cv(1, 0.75);
            }
            function onTick(dt, t) {
                cv(2, cv(2) + dt);
            }
            function onKey(name, down) {
                if (name === "Left" && down) cv(3, 9.0);
            }
        )JS";
        std::atomic<bool> abortFlag{false};
        REQUIRE(eng.executeScript(kJs, 0.1, 1500, abortFlag));
        REQUIRE(eng.readOutput(1) == Catch::Approx(0.75f).margin(1e-4f));
        eng.stepTick(0.05f);
        REQUIRE(eng.readOutput(2) >= 0.049f);
        REQUIRE(eng.dispatchInputEvent("keyDown", 0x81, 0.0f, 0.0f, true));
        REQUIRE(eng.readOutput(3) == Catch::Approx(9.0f).margin(1e-4f));

        // Render ScriptCanvas including View3D non-crash check
        juce::Image outImg(juce::Image::ARGB, 320, 200, true);
        juce::Graphics g(outImg);
        runtime::ScriptCanvasRenderer::paintCanvas(g, {0.0f, 0.0f, 320.0f, 200.0f}, eng.canvas(1), nullptr, true);
    }

    {
        core::scene::SceneScriptEngine eng2;
        eng2.setSaveFilePath(tmpSave);
        constexpr std::string_view kJs2 = R"JS(
            function onStart() {
                const slot = save.game().slot(2);
                cv(1, slot.get("hero") === "Nova" ? 1.0 : 0.0);
                cv(2, slot.get("cleared") === true ? 1.0 : 0.0);
            }
        )JS";
        std::atomic<bool> abortFlag{false};
        REQUIRE(eng2.executeScript(kJs2, 0.0, 1500, abortFlag));
        REQUIRE(eng2.readOutput(1) == Catch::Approx(1.0f));
        REQUIRE(eng2.readOutput(2) == Catch::Approx(1.0f));
    }
    std::filesystem::remove(tmpSave, ec);
}

TEST_CASE("Wave 7 P1: Composable Surface 9 ops & FBM/Ridged, Interactive GameMenu, MNodes 3D Glyphs & Typed Game Metadata",
          "[wave7][p1][surface][game]")
{
    OptionalJuceGuiGuard gui;

    // 1. Composable Surface FBM/Ridged + 9 Math Ops + Orthographic Mat4
    {
        const auto ortho = core::scene::Mat4::orthographic(-2.0f, 2.0f, -2.0f, 2.0f, 0.1f, 50.0f);
        REQUIRE(ortho.m[0] == Catch::Approx(0.5f));
        REQUIRE(ortho.m[15] == Catch::Approx(1.0f));

        core::scene::SurfaceProgramDesc prog{};
        prog.opCount = 4;
        prog.ops[0] = {core::scene::SurfaceOpKind::Coords, 0, 0, 0};
        prog.ops[1] = {core::scene::SurfaceOpKind::Noise, 0, static_cast<uint8_t>(core::scene::SurfaceNoiseKind::FractalFbm), 0, 2.5f};
        prog.ops[2] = {core::scene::SurfaceOpKind::ConstScalar, 0, 0, 0, 0.25f};
        prog.ops[3] = {core::scene::SurfaceOpKind::MathSub, 1, 2, 0};

        const auto v = core::scene::SurfaceShaderCompiler::evaluateCpu(prog, {0.4f, 0.8f, 1.2f}, {0, 1, 0}, {0, 0, 1}, {0.5f, 0.5f});
        REQUIRE(std::isfinite(v.x));
        const auto glsl = core::scene::SurfaceShaderCompiler::compileToGlsl(prog, core::scene::calibratedPbrPreset(core::scene::PbrMaterialPreset::Chrome));
        REQUIRE(glsl.fragmentShader.find("sFbm(") != std::string::npos);
        REQUIRE(glsl.fragmentShader.find("sRidged(") != std::string::npos);
    }

    // 2. Interactive Scene Controls + GameMenu Key Routing + AsyncSdfJoinWorker + Typed Game Metadata + 3D Hazard
    nodes::NodeRegistry reg;
    nodes::registerAllBuiltinNodes(reg);

    static constexpr const char* kGameIds[8] = {
        "scene2d.character", "scene2d.enemy", "scene2d.item", "scene2d.camera",
        "scene3d.world", "scene3d.character", "scene3d.enemy", "scene3d.item"
    };
    for (const char* id : kGameIds) {
        const auto* meta = reg.find(id);
        REQUIRE(meta != nullptr);
        REQUIRE(meta->ports.size() == 5);
        REQUIRE(meta->parameters.size() >= 2);
    }

    // MNodes 3D glyphs ('o' coin, '^' hazard damage, 'C' checkpoint, 'V' ramp-down, 'E' enemy)
    {
        core::scene::World3DBlockMapDesc md;
        md.asciiLayout =
            "#####\n"
            "#Po.#\n"
            "#^CE#\n"
            "#V.G#\n"
            "#####\n";
        const auto bw = core::scene::World3DGameSim::buildFromAscii(md, 2.0f);
        REQUIRE(bw.coinPositions.size() == 1);
        REQUIRE(bw.hazardPositions.size() == 1);
        REQUIRE(bw.checkpointPositions.size() == 1);
        REQUIRE(bw.enemyPositions.size() == 1);
    }

    // Interactive Scene Game Menu + Toggle inside LiveSceneRuntime
    runtime::PlugitAudioProcessor proc;
    nodes::registerAllBuiltinNodes(proc.registry());
    uint64_t gmId = 0, togId = 0, rootId = 0;
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        auto& doc = proc.patchDocument();
        doc.clear(false);
        gmId = doc.addNode(proc.registry(), "scene.game_menu", 100.0f, 100.0f, false);
        togId = doc.addNode(proc.registry(), "scene.toggle", 100.0f, 220.0f, false);
        rootId = doc.addNode(proc.registry(), "scene.root", 340.0f, 140.0f, false);
        doc.setNodeParam(togId, "value", 0.0f, false);
        REQUIRE(doc.addCable(core::SignalType::SceneObject, gmId, 4, rootId, 4, false) != 0);
        REQUIRE(doc.addCable(core::SignalType::SceneObject, togId, 4, rootId, 4, false) != 0);
    }

    runtime::LiveSceneRuntime rt;
    core::VisualTelemetryFrame tele{};
    rt.tickAndRender(proc, tele, 320, 200, 1.0f / 60.0f);

    const auto bounds = juce::Rectangle<float>(0.0f, 0.0f, 320.0f, 200.0f);
    // ArrowDown navigates GameMenu row 0 -> row 1
    REQUIRE(rt.handleKeyEvent(proc, juce::KeyPress::downKey, true));
    REQUIRE(proc.patchDocument().findNode(gmId)->params.at("value") == Catch::Approx(1.0f));
    // Clicking centered Toggle flips its value 0 -> 1
    REQUIRE(rt.handleMouseDown(proc, {160.0f, 100.0f}, bounds, false, false));
    REQUIRE(proc.patchDocument().findNode(togId)->params.at("value") == Catch::Approx(1.0f));
    rt.handleMouseUp(proc, false);
}

TEST_CASE("Pre-6A DAW Stability: MIDI-gated 3D presets, balanced VST3 gestures, Core 3.2 shaders & GPU overlay staging",
          "[pre6a][daw][stability]")
{
    OptionalJuceGuiGuard gui;

    // 1. Both orbits_3d_physics and pendulum_wave_3d stay silent when idle and play polyphonic MIDI cleanly
    for (const char* pid : {"orbits_3d_physics", "pendulum_wave_3d"}) {
        runtime::PlugitAudioProcessor proc;
        nodes::registerAllBuiltinNodes(proc.registry());
        {
            std::lock_guard<std::mutex> lock(proc.modelMutex());
            REQUIRE(proc.patchDocument().loadFactoryPreset(pid, proc.registry()));
        }
        proc.prepareToPlay(48000.0, 256);

        juce::AudioBuffer<float> buf(2, 256);
        juce::MidiBuffer emptyMidi;
        float idleEnergy = 0.0f;
        for (int b = 0; b < 8; ++b) {
            buf.clear();
            proc.processBlock(buf, emptyMidi);
            for (int ch = 0; ch < 2; ++ch) {
                for (int i = 0; i < 256; ++i) {
                    const float s = buf.getSample(ch, i);
                    REQUIRE(std::isfinite(s));
                    idleEnergy += s * s;
                }
            }
        }
        REQUIRE(idleEnergy < 1.0e-6f);

        juce::MidiBuffer playMidi;
        playMidi.addEvent(juce::MidiMessage::noteOn(1, 64, static_cast<juce::uint8>(108)), 0);
        float playedEnergy = 0.0f;
        for (int b = 0; b < 8; ++b) {
            buf.clear();
            proc.processBlock(buf, b == 0 ? playMidi : emptyMidi);
            for (int ch = 0; ch < 2; ++ch) {
                for (int i = 0; i < 256; ++i) {
                    const float s = buf.getSample(ch, i);
                    REQUIRE(std::isfinite(s));
                    playedEnergy += s * s;
                }
            }
        }
        REQUIRE(playedEnergy > 1.0e-4f);
    }

    // 2. Exported PlugitExportedProcessor balanced gesture + normalized host parameter sync
    {
        nodes::NodeRegistry reg;
        nodes::registerAllBuiltinNodes(reg);
        model::PatchDocument doc;
        REQUIRE(doc.loadFactoryPreset("orbits_3d_physics", reg));
        const auto jsonStr = doc.toJson().dump();

        model::ParameterBindingModel reverbBinding{};
        for (const auto& w : doc.scene().widgets) {
            if (w.binding.targetParamName == "mix") {
                reverbBinding = w.binding;
                break;
            }
        }
        REQUIRE(reverbBinding.targetNodeId != 0);

        runtime::ExportedPluginSpec spec;
        spec.pluginName = "OrbitsGestureTest";
        spec.isSynth = true;
        spec.acceptsMidi = true;
        spec.patchJson = jsonStr;
        spec.registerNodesFn = &nodes::registerAllBuiltinNodes;
        spec.parameters.push_back(runtime::ExportedParamDesc{
            reverbBinding.exposedParamId.c_str(),
            reverbBinding.label.c_str(),
            reverbBinding.targetNodeId,
            reverbBinding.targetParamName.c_str(),
            reverbBinding.minValue,
            reverbBinding.maxValue,
            reverbBinding.defaultValue,
            reverbBinding.skew,
            "",
            0.0f
        });

        runtime::PlugitExportedProcessor expProc(std::move(spec));
        const int32_t slot = expProc.resolveSlotForBinding(reverbBinding);
        REQUIRE(slot == 0);

        expProc.beginWidgetParamGesture(reverbBinding);
        for (int step = 1; step <= 20; ++step) {
            const float val = static_cast<float>(step) / 20.0f;
            expProc.setWidgetParamValueDuringGesture(reverbBinding, val);
        }
        expProc.endWidgetParamGesture(reverbBinding);

        REQUIRE(expProc.getSlotNormalizedValue(slot) == Catch::Approx(1.0f).margin(1e-4f));
        const auto* revNode = expProc.patchDocument().findNodeRecursive(reverbBinding.targetNodeId);
        REQUIRE(revNode != nullptr);
        REQUIRE(revNode->params.at("mix") == Catch::Approx(1.0f).margin(1e-4f));
    }

    // 3. Every preset GLSL vertex/fragment shader strictly targets OpenGL 3.2+ (#version 330 core)
    {
        const std::string vs = runtime::ShaderPresets::sharedVertexShader();
        REQUIRE(vs.find("#version 330 core") != std::string::npos);
        REQUIRE(vs.find("#version 120") == std::string::npos);
        REQUIRE(vs.find("attribute ") == std::string::npos);

        for (const auto& p : runtime::ShaderPresets::catalog()) {
            REQUIRE(p.fragmentSource.find("#version 330 core") != std::string::npos);
            REQUIRE(p.fragmentSource.find("#version 120") == std::string::npos);
            REQUIRE(p.fragmentSource.find("gl_FragColor") == std::string::npos);
            REQUIRE(p.fragmentSource.find("varying ") == std::string::npos);
            const auto val = runtime::ShaderPresets::validateFragmentSource(p.fragmentSource);
            REQUIRE(val.valid);
        }
    }

    // 4. SceneGpuRenderer overlay staging + idempotent headless detach & LiveSceneRuntime skipSoftware3DRaster
    {
        runtime::PlugitAudioProcessor proc;
        nodes::registerAllBuiltinNodes(proc.registry());
        {
            std::lock_guard<std::mutex> lock(proc.modelMutex());
            REQUIRE(proc.patchDocument().loadFactoryPreset("orbits_3d_physics", proc.registry()));
        }

        runtime::SceneGpuRenderer gpu(proc);
        gpu.updateViewportSize(640, 360, 1.0f);

        juce::Image overlay(juce::Image::ARGB, 128, 64, true);
        {
            juce::Graphics g(overlay);
            g.setColour(juce::Colour(0xff38bdf8));
            g.fillRect(10, 10, 40, 20);
        }
        gpu.uploadUiOverlay(overlay);
        REQUIRE(gpu.hasOverlayPixelsForTest());
        gpu.detach();
        gpu.detach(); // Idempotent safe close

        core::VisualTelemetryFrame tele{};
        proc.liveSceneRuntime().setPausedWhenHidden(false);
        proc.liveSceneRuntime().tickAndRender(proc, tele, 640, 360, 1.0f / 30.0f, true);
        runtime::Scene3DRenderSnapshot snap;
        REQUIRE(proc.liveSceneRuntime().copy3DRenderSnapshot(snap));
        REQUIRE_FALSE(snap.packet.objects.empty());
    }
}

TEST_CASE("Pre-6A Exporter UX: Live Ninja/CMake progress parsing, SDK detection & ExportDialogComponent layout",
          "[pre6a][export][ui]")
{
    OptionalJuceGuiGuard gui;

    // 1. Live log parsing advances progress & stage monotonically
    exporter::ExportProgressInfo st;
    exporter::ExportBuilder::parseBuildLogLine("-- Configuring juceaide", st);
    REQUIRE(st.stage == "Configuring CMake");
    REQUIRE(st.progress == Catch::Approx(0.13f).margin(1e-3f));

    exporter::ExportBuilder::parseBuildLogLine("-- Building CLAP with CLAP_CXX_STANDARD=20", st);
    REQUIRE(st.progress == Catch::Approx(0.21f).margin(1e-3f));

    exporter::ExportBuilder::parseBuildLogLine("-- Configuring done (12.1s)", st);
    REQUIRE(st.progress == Catch::Approx(0.24f).margin(1e-3f));

    exporter::ExportBuilder::parseBuildLogLine("[1/312] Building CXX object src/runtime/SceneGpuRenderer.cpp.obj", st);
    REQUIRE(st.stage == "Compiling");
    REQUIRE(st.completedSteps == 1);
    REQUIRE(st.totalSteps == 312);
    REQUIRE(st.progress > 0.25f);
    const float p1 = st.progress;

    exporter::ExportBuilder::parseBuildLogLine("[156/312] Building CXX object src/core/GraphCompiler.cpp.obj", st);
    REQUIRE(st.completedSteps == 156);
    REQUIRE(st.progress > p1);
    const float pHalf = st.progress;

    exporter::ExportBuilder::parseBuildLogLine("[310/312] Linking CXX shared module Release\\VST3\\Orbits3DPhysics.vst3", st);
    REQUIRE(st.stage == "Linking");
    REQUIRE(st.progress > pHalf);

    exporter::ExportBuilder::parseBuildLogLine("creating D:/MyApps/Plugit/exports/Orbits3DPhysics.vst3/Contents/Resources/moduleinfo.json", st);
    REQUIRE(st.stage == "Linking");
    REQUIRE(st.progress >= 0.96f);

    // 2. SDK auto-detection finds repo root cleanly
    const auto sdk = exporter::ExportBuilder::detectSdkRoot();
    REQUIRE_FALSE(sdk.empty());
    REQUIRE(std::filesystem::exists(sdk / "CMakeLists.txt"));

    // 3. ExportDialogComponent instantiates, lays out, paints progress banner, and closes cleanly
    runtime::PlugitAudioProcessor proc;
    nodes::registerAllBuiltinNodes(proc.registry());
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        REQUIRE(proc.patchDocument().loadFactoryPreset("init_poly_sub", proc.registry()));
    }
    editor::ExportDialogComponent dlg(proc);
    dlg.setBounds(0, 0, 1280, 760);
    dlg.resized();
    juce::Image img(juce::Image::ARGB, 1280, 760, true);
    juce::Graphics g(img);
    dlg.paintEntireComponent(g, true);
    REQUIRE(img.isValid());
}
