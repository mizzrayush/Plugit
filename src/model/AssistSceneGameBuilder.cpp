#include "plugit/model/AssistEngine.h"
#include "PatchBuilderHelper.h"
#include <algorithm>
#include <cctype>

namespace plugit::model::detail {

namespace {

std::string toLowerScene(std::string_view s)
{
    std::string out;
    out.reserve(s.size());
    for (char c : s)
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    return out;
}

} // namespace

void buildSceneOrGamePatch(
    PatchDocument& doc,
    const AssistParsedIntent& intent,
    const AssistExecutionOptions& options,
    const nodes::NodeRegistry& registry)
{
    const std::string lc = toLowerScene(intent.rawPrompt);
    const bool want2dGame = (lc.find("2d") != std::string::npos || lc.find("pong") != std::string::npos
                          || lc.find("game") != std::string::npos || lc.find("arcade") != std::string::npos);
    const bool wantPhysics = (lc.find("orbit") != std::string::npos || lc.find("pendulum") != std::string::npos
                           || lc.find("physics") != std::string::npos || lc.find("collision") != std::string::npos);

    doc.clear(false);
    doc.meta().name = intent.normalizedTitle;
    doc.meta().pluginRole = "instrument";

    const uint32_t accCol = intent.hasRequestedColors ? intent.requestedAccentArgb
        : ((options.applyStyle && options.activeStyle.styleFileFound) ? options.activeStyle.lightColor : 0xff22d3eeu);
    const uint32_t bgCol = intent.hasRequestedColors ? intent.requestedPanelBgArgb
        : ((options.applyStyle && options.activeStyle.styleFileFound) ? options.activeStyle.backgroundColor : 0xff090f18u);
    const uint32_t plateCol = (options.applyStyle && options.activeStyle.styleFileFound)
        ? options.activeStyle.platesColor : 0xff131c28u;
    const uint32_t txtCol = (options.applyStyle && options.activeStyle.styleFileFound)
        ? options.activeStyle.textColor : 0xffe6edf3u;

    auto& sc = doc.scene();
    sc.width = 960.0f;
    sc.height = 540.0f;
    sc.backgroundColor = bgCol;
    sc.accentColor = accCol;
    sc.panelTitle = intent.normalizedTitle;
    sc.panelLocked = true;
    sc.gpuShaderEnabled = true;
    sc.shaderPresetId = "obsidian_grid";

    // Common playable + autonomous audio synthesis backbone: Poly Modal Percussion + Stereo Reverb + Master Out
    const uint64_t midiId = doc.addNode(registry, "core.midi_in", 40.0f, 60.0f, false);
    const uint64_t seqId = doc.addNode(registry, "seq.step_seq16", 40.0f, 170.0f, false);
    doc.setNodeParam(seqId, "steps", 16.0f, false);
    doc.setNodeParam(seqId, "rateDiv", 4.0f, false);

    const uint64_t polyId = doc.addNode(registry, "mod.poly_module", 250.0f, 80.0f, false);
    doc.setNodeParam(polyId, "voices", 8.0f, false);
    uint64_t modalProxyTarget = polyId;
    if (auto* pn = doc.findNode(polyId)) {
        pn->label = "Modal Resonators";
        if (!pn->subgraph)
            pn->subgraph = std::make_unique<PatchDocument>();
        pn->subgraph->clear(false);
        auto& sub = *pn->subgraph;
        const uint64_t vi = sub.addNode(registry, "poly.voice_info", 40.0f, 90.0f, false);
        const uint64_t mId = sub.addNode(registry, "inst.modal_perc", 260.0f, 90.0f, false);
        sub.setNodeParam(mId, "hardness", 0.72f, false);
        sub.setNodeParam(mId, "decay", 1.85f, false);
        const uint64_t pOut = sub.addNode(registry, "poly.audio_out", 500.0f, 90.0f, false);
        connectNodes(sub, registry, vi, "pitchCv", core::SignalType::CV, mId, "pitchCv");
        connectNodes(sub, registry, vi, "gateCv", core::SignalType::CV, mId, "trigCv");
        connectAudioPair(sub, registry, mId, pOut);
        modalProxyTarget = mId;
    }
    connectNodes(doc, registry, midiId, "midiOut", core::SignalType::Midi, polyId, "midiIn");
    connectNodes(doc, registry, seqId, "midiOut", core::SignalType::Midi, polyId, "midiIn");

    const uint64_t revId = doc.addNode(registry, "fx.fdn_reverb", 500.0f, 80.0f, false);
    doc.setNodeParam(revId, "mix", 0.38f, false);
    doc.setNodeParam(revId, "size", 0.78f, false);
    connectAudioPair(doc, registry, polyId, revId);

    const uint64_t lufsId = doc.addNode(registry, "ana.lufs_meter", 710.0f, 80.0f, false);
    connectAudioPair(doc, registry, revId, lufsId);

    const uint64_t tapId = doc.addNode(registry, "util.scope_tap", 880.0f, 80.0f, false);
    connectAudioPair(doc, registry, revId, tapId);

    const uint64_t outId = doc.addNode(registry, "core.audio_out", 1060.0f, 80.0f, false);
    doc.setNodeParam(outId, "gain", 0.85f, false);
    connectAudioPair(doc, registry, tapId, outId);

    uint64_t shapeId = 0;
    uint64_t revKnobTarget = revId;
    uint64_t primaryShaderId = 0;

    if (want2dGame) {
        const uint64_t world2d = doc.addNode(registry, "scene2d.world", 480.0f, 280.0f, false);
        doc.setNodeParam(world2d, "gravity", 24.0f, false);

        const uint64_t scriptId = doc.addNode(registry, "scene.script", 250.0f, 280.0f, false);
        if (auto* sn = doc.findNode(scriptId)) {
            sn->label = "Arcade Synth Script";
            sn->state["source"] =
                "var phase = 0;\n"
                "function onStart() { phase = 0; }\n"
                "function onTick(dt, inCv) {\n"
                "  phase += dt * (1.2 + Math.abs(inCv) * 2.0);\n"
                "  var y = Math.sin(phase) * 0.6;\n"
                "  return { out1: y, out2: Math.cos(phase * 0.5) };\n"
                "}\n";
        }
        connectNodes(doc, registry, lufsId, "", core::SignalType::CV, scriptId, "inCv");
        connectNodes(doc, registry, scriptId, "objects", core::SignalType::SceneObject, world2d, "layersIn");
        (void)world2d;
    } else {
        // Full 3D PBR Stage (zero orphan 3D objects — all linked cleanly into scene3d.view)
        const uint64_t viewId = doc.addNode(registry, "scene3d.view", 860.0f, 300.0f, false);
        doc.setNodeParam(viewId, "bloom", 0.85f, false);

        const uint64_t camId = doc.addNode(registry, "scene3d.camera", 620.0f, 220.0f, false);
        doc.setNodeParam(camId, "distance", 5.8f, false);
        doc.setNodeParam(camId, "turntable", 0.55f, false);
        connectNodes(doc, registry, camId, "cameraOut", core::SignalType::SceneObject, viewId, "cameraIn");

        const uint64_t lightId = doc.addNode(registry, "scene3d.light", 620.0f, 340.0f, false);
        doc.setNodeParam(lightId, "intensity", 3.2f, false);
        connectNodes(doc, registry, lufsId, "", core::SignalType::CV, lightId, "intensityCv");
        connectNodes(doc, registry, lightId, "lightOut", core::SignalType::SceneObject, viewId, "objectsIn");

        const uint64_t shaderId = doc.addNode(registry, "scene.shader_code", 60.0f, 280.0f, false);
        primaryShaderId = shaderId;
        const std::string shaderSrc =
            "void mainImage(out vec4 fragColor, in vec2 uv) {\n"
            "  float ring = abs(sin(length(uv - 0.5) * 14.0 - iTime * 2.0));\n"
            "  fragColor = vec4(0.15 + ring * 0.7, 0.75 * ring, 0.95, 1.0);\n"
            "}\n";
        if (auto* shn = doc.findNode(shaderId)) {
            shn->label = "Spectral Surface Shader";
            shn->state["source"] = shaderSrc;
            if (shn->processor)
                shn->processor->setProgramSource(shaderSrc);
        }
        sc.shaderPresetId = "custom_glsl";
        sc.customFragmentShader = shaderSrc;

        const uint64_t matId = doc.addNode(registry, "scene3d.material", 220.0f, 280.0f, false);
        doc.setNodeParam(matId, "preset", 2.0f, false); // Chrome
        doc.setNodeParam(matId, "metallic", 0.92f, false);
        doc.setNodeParam(matId, "roughness", 0.14f, false);
        doc.setNodeParam(matId, "emission", 1.25f, false);

        shapeId = doc.addNode(registry, "scene3d.shape", 410.0f, 280.0f, false);
        doc.setNodeParam(shapeId, "shape", wantPhysics ? 1.0f : 4.0f, false); // Sphere or Torus
        doc.setNodeParam(shapeId, "scale", 1.35f, false);
        connectNodes(doc, registry, matId, "materialOut", core::SignalType::SceneMaterial, shapeId, "materialIn");
        connectNodes(doc, registry, lufsId, "", core::SignalType::CV, shapeId, "posY");

        if (wantPhysics) {
            const uint64_t physId = doc.addNode(registry, "scene3d.physics", 620.0f, 450.0f, false);
            doc.setNodeParam(physId, "gravity", -6.5f, false);
            doc.setNodeParam(physId, "bounce", 0.72f, false);
            const uint64_t bodyId = doc.addNode(registry, "scene3d.body", 460.0f, 450.0f, false);
            connectNodes(doc, registry, shapeId, "objectOut", core::SignalType::SceneObject, bodyId, "shapeIn");
            connectNodes(doc, registry, bodyId, "bodyOut", core::SignalType::SceneObject, viewId, "objectsIn");
            connectNodes(doc, registry, physId, "worldOut", core::SignalType::SceneObject, viewId, "objectsIn");
        } else {
            connectNodes(doc, registry, shapeId, "objectOut", core::SignalType::SceneObject, viewId, "objectsIn");
        }

        const uint64_t partId = doc.addNode(registry, "scene3d.particles", 620.0f, 560.0f, false);
        doc.setNodeParam(partId, "emitRate", 180.0f, false);
        connectNodes(doc, registry, lufsId, "", core::SignalType::CV, partId, "rateCv");
        connectNodes(doc, registry, matId, "materialOut", core::SignalType::SceneMaterial, partId, "matIn");
        connectNodes(doc, registry, partId, "objectOut", core::SignalType::SceneObject, viewId, "objectsIn");

        const uint64_t sceneRootId = doc.addNode(registry, "scene.root", 1040.0f, 300.0f, false);
        connectNodes(doc, registry, shaderId, "codeOut", core::SignalType::Data, sceneRootId, "code");
        connectNodes(doc, registry, viewId, "objectOut", core::SignalType::SceneObject, sceneRootId, "objects");
    }

    // Build Perform Front Panel with interactive 3D/ShaderOrb + Audio controls (knobs DAW exposed)
    SceneWidgetModel plate;
    plate.id = doc.allocateId();
    plate.kind = SceneWidgetKind::Shape;
    plate.cornerRadius = 12.0f;
    plate.label = want2dGame ? "ARCADE SYNTH STAGE" : "INTERACTIVE 3D STAGE";
    plate.x = 24.0f;
    plate.y = 54.0f;
    plate.w = 912.0f;
    plate.h = 462.0f;
    plate.bgColor = plateCol;
    plate.accentColor = accCol;
    plate.textColor = txtCol;
    plate.binding.dawSlotIndex = -1;
    doc.addSceneWidget(std::move(plate), false);

    SceneWidgetModel titleW;
    titleW.id = doc.allocateId();
    titleW.kind = SceneWidgetKind::Label;
    titleW.label = intent.normalizedTitle;
    titleW.x = 24.0f;
    titleW.y = 14.0f;
    titleW.w = 600.0f;
    titleW.h = 32.0f;
    titleW.fontSize = 15.5f;
    titleW.textColor = txtCol;
    titleW.accentColor = accCol;
    titleW.bgColor = bgCol;
    titleW.binding.dawSlotIndex = -1;
    doc.addSceneWidget(std::move(titleW), false);

    SceneWidgetModel orb;
    orb.id = doc.allocateId();
    orb.kind = SceneWidgetKind::ShaderOrb;
    orb.label = want2dGame ? "Audio Core" : "Shader Sphere";
    orb.x = 46.0f;
    orb.y = 80.0f;
    orb.w = 240.0f;
    orb.h = 240.0f;
    orb.accentColor = accCol;
    orb.bgColor = bgCol;
    orb.binding.dawSlotIndex = -1;
    doc.addSceneWidget(std::move(orb), false);

    SceneWidgetModel scope;
    scope.id = doc.allocateId();
    scope.kind = SceneWidgetKind::ScopeDisplay;
    scope.label = "Telemetry";
    scope.x = 308.0f;
    scope.y = 80.0f;
    scope.w = 340.0f;
    scope.h = 160.0f;
    scope.scopeNodeId = tapId;
    scope.accentColor = accCol;
    scope.bgColor = bgCol;
    scope.textColor = txtCol;
    scope.binding.dawSlotIndex = -1;
    doc.addSceneWidget(std::move(scope), false);

    int32_t slot = 0;
    doc.addSceneWidget(makePanelKnob(doc.allocateId(), "Resonator", 308.0f, 260.0f, accCol, plateCol, txtCol,
                                     modalProxyTarget, registry, "inst.modal_perc", "hardness", 0.72f, slot++, 96.0f, 108.0f), false);
    doc.addSceneWidget(makePanelKnob(doc.allocateId(), "Decay", 418.0f, 260.0f, accCol, plateCol, txtCol,
                                     modalProxyTarget, registry, "inst.modal_perc", "decay", 1.85f, slot++, 96.0f, 108.0f), false);
    doc.addSceneWidget(makePanelKnob(doc.allocateId(), "Space Mix", 528.0f, 260.0f, accCol, plateCol, txtCol,
                                     revKnobTarget, registry, "fx.fdn_reverb", "mix", 0.38f, slot++, 96.0f, 108.0f), false);
    if (shapeId != 0) {
        doc.addSceneWidget(makePanelKnob(doc.allocateId(), "Object Scale", 638.0f, 260.0f, accCol, plateCol, txtCol,
                                         shapeId, registry, "scene3d.shape", "scale", 1.35f, slot++, 96.0f, 108.0f), false);
    }
    doc.addSceneWidget(makePanelKnob(doc.allocateId(), "Output Gain", 748.0f, 260.0f, accCol, plateCol, txtCol,
                                     outId, registry, "core.audio_out", "gain", 0.85f, slot++, 96.0f, 108.0f), false);

    SceneWidgetModel kb;
    kb.id = doc.allocateId();
    kb.kind = SceneWidgetKind::Keyboard;
    kb.label = "Keys";
    kb.x = 46.0f;
    kb.y = 408.0f;
    kb.w = 824.0f;
    kb.h = 92.0f;
    kb.accentColor = accCol;
    kb.binding.dawSlotIndex = -1;
    doc.addSceneWidget(std::move(kb), false);

    SceneWidgetModel meter;
    meter.id = doc.allocateId();
    meter.kind = SceneWidgetKind::LevelMeter;
    meter.label = "Level";
    meter.x = 890.0f;
    meter.y = 80.0f;
    meter.w = 24.0f;
    meter.h = 310.0f;
    meter.accentColor = accCol;
    meter.bgColor = bgCol;
    meter.binding.dawSlotIndex = -1;
    doc.addSceneWidget(std::move(meter), false);

    if (doc.scene().states.empty()) {
        doc.captureStatesSnapshot("Ambient Orbit", false);
        doc.captureStatesSnapshot("Bright Hyperion", false);
    }
}

} // namespace plugit::model::detail
