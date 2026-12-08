#include "plugit/model/PatchDocument.h"
#include "plugit/model/ShowcasePanelBuilder.h"

namespace plugit::model::detail {
namespace {

SceneWidgetModel makeShowcaseKnob(uint64_t wid, std::string label, float x, float y, uint32_t accent,
                                  uint64_t nodeId, std::string paramName, std::string exposedId,
                                  int32_t slot, float minV, float maxV, float defV, float skew, std::string unit)
{
    SceneWidgetModel w;
    w.id = wid;
    w.kind = SceneWidgetKind::RotaryKnob;
    w.label = std::move(label);
    w.x = x; w.y = y; w.w = 96.0f; w.h = 112.0f;
    w.accentColor = accent;
    w.binding = {wid, nodeId, std::move(paramName), std::move(exposedId), w.label, slot, minV, maxV, defV, skew, std::move(unit)};
    return w;
}

void addShowcaseChrome(PatchDocument& doc, uint64_t scopeId, std::string title, uint32_t accent)
{
    ShowcasePanelBuilder::polishLegacyChrome(doc, scopeId, title, accent, true, true);
}

} // namespace

bool loadSceneAndGameShowcasePreset(PatchDocument& doc, const std::string& presetId, const nodes::NodeRegistry& registry)
{
    if (presetId == "orbits_3d_physics") {
        doc.meta() = {"factory_orbits_3d", "Orbits 3D Physics", "Plugit Factory", "3D Physics", "instrument"};
        auto& ec = doc.exportConfig();
        ec.pluginName = "Orbits3DPhysics"; ec.pluginCode = "Orb3"; ec.isSynth = true; ec.needsMidiInput = true;

        const uint64_t physId  = doc.addNode(registry, "scene3d.physics", 40.0f, 40.0f, false);
        const uint64_t skyId   = doc.addNode(registry, "scene3d.sky", 240.0f, 40.0f, false);
        const uint64_t lightId = doc.addNode(registry, "scene3d.light", 440.0f, 40.0f, false);

        const uint64_t matA    = doc.addNode(registry, "scene3d.material", 40.0f, 170.0f, false);
        const uint64_t shpA    = doc.addNode(registry, "scene3d.shape", 220.0f, 170.0f, false);
        const uint64_t bodyA   = doc.addNode(registry, "scene3d.body", 400.0f, 170.0f, false);
        const uint64_t jntA    = doc.addNode(registry, "scene3d.joint", 580.0f, 170.0f, false);

        const uint64_t matB    = doc.addNode(registry, "scene3d.material", 40.0f, 290.0f, false);
        const uint64_t shpB    = doc.addNode(registry, "scene3d.shape", 220.0f, 290.0f, false);
        const uint64_t bodyB   = doc.addNode(registry, "scene3d.body", 400.0f, 290.0f, false);
        const uint64_t jntB    = doc.addNode(registry, "scene3d.joint", 580.0f, 290.0f, false);

        const uint64_t matC    = doc.addNode(registry, "scene3d.material", 40.0f, 410.0f, false);
        const uint64_t shpC    = doc.addNode(registry, "scene3d.shape", 220.0f, 410.0f, false);
        const uint64_t bodyC   = doc.addNode(registry, "scene3d.body", 400.0f, 410.0f, false);

        const uint64_t viewId  = doc.addNode(registry, "scene3d.view", 820.0f, 190.0f, false);
        const uint64_t rootId  = doc.addNode(registry, "scene.root", 1040.0f, 190.0f, false);

        const uint64_t midiId  = doc.addNode(registry, "core.midi_in", 40.0f, 540.0f, false);
        const uint64_t polyId  = doc.addNode(registry, "core.poly_container", 260.0f, 520.0f, false);
        const uint64_t sndId   = doc.addNode(registry, "scene3d.sound", 560.0f, 520.0f, false);
        const uint64_t revId   = doc.addNode(registry, "fx.reverb", 800.0f, 520.0f, false);
        const uint64_t tapId   = doc.addNode(registry, "util.scope_tap", 1040.0f, 520.0f, false);
        const uint64_t outId   = doc.addNode(registry, "core.audio_out", 1280.0f, 520.0f, false);

        uint64_t svfId = 0;
        if (auto* polyNode = doc.findNode(polyId); polyNode != nullptr && polyNode->subgraph != nullptr) {
            polyNode->subgraph->clear(false);
            const uint64_t vInfo = polyNode->subgraph->addNode(registry, "poly.voice_info", 40.0f, 140.0f, false);
            const uint64_t osc1  = polyNode->subgraph->addNode(registry, "osc.basic", 290.0f, 60.0f, false);
            const uint64_t subId = polyNode->subgraph->addNode(registry, "osc.sub", 290.0f, 220.0f, false);
            const uint64_t envId = polyNode->subgraph->addNode(registry, "mod.adsr", 290.0f, 380.0f, false);
            svfId                = polyNode->subgraph->addNode(registry, "flt.svf", 540.0f, 120.0f, false);
            const uint64_t vcaId = polyNode->subgraph->addNode(registry, "util.gain", 760.0f, 160.0f, false);
            const uint64_t pOut  = polyNode->subgraph->addNode(registry, "poly.audio_out", 980.0f, 160.0f, false);

            polyNode->subgraph->setNodeParam(osc1, "waveform", 2.0f, false);
            polyNode->subgraph->setNodeParam(subId, "level", 0.35f, false);
            polyNode->subgraph->setNodeParam(svfId, "cutoffHz", 1800.0f, false);
            polyNode->subgraph->setNodeParam(svfId, "resonance", 0.35f, false);
            polyNode->subgraph->setNodeParam(envId, "attack", 0.01f, false);
            polyNode->subgraph->setNodeParam(envId, "decay", 0.30f, false);
            polyNode->subgraph->setNodeParam(envId, "sustain", 0.62f, false);
            polyNode->subgraph->setNodeParam(envId, "release", 0.45f, false);
            polyNode->subgraph->setNodeParam(vcaId, "gain", 0.0f, false);

            polyNode->subgraph->addCable(core::SignalType::CV, vInfo, 0, osc1, 0, false);
            polyNode->subgraph->addCable(core::SignalType::CV, vInfo, 0, subId, 0, false);
            polyNode->subgraph->addCable(core::SignalType::CV, vInfo, 2, envId, 0, false);
            polyNode->subgraph->addCable(core::SignalType::Audio, osc1, 0, svfId, 0, false);
            polyNode->subgraph->addCable(core::SignalType::Audio, subId, 0, svfId, 0, false);
            polyNode->subgraph->addCable(core::SignalType::CV, envId, 0, svfId, 1, false);
            polyNode->subgraph->addCable(core::SignalType::Audio, svfId, 0, vcaId, 0, false);
            polyNode->subgraph->addCable(core::SignalType::CV, envId, 0, vcaId, 1, false);
            polyNode->subgraph->addCable(core::SignalType::Audio, vcaId, 0, pOut, 0, false);
            polyNode->subgraph->addCable(core::SignalType::Audio, vcaId, 0, pOut, 1, false);
        }

        doc.setNodeParam(physId, "gravity", -4.5f, false);
        doc.setNodeParam(matA, "preset", 0.0f, false); // Gold
        doc.setNodeParam(shpA, "shape", 1.0f, false);
        doc.setNodeParam(shpA, "scale", 1.15f, false);
        doc.setNodeParam(bodyA, "bounce", 0.85f, false);
        doc.setNodeParam(jntA, "kind", 1.0f, false); // Spring

        doc.setNodeParam(matB, "preset", 1.0f, false); // Silver
        doc.setNodeParam(shpB, "shape", 1.0f, false);
        doc.setNodeParam(shpB, "x", 1.6f, false);
        doc.setNodeParam(shpB, "y", 1.4f, false);
        doc.setNodeParam(shpB, "scale", 0.72f, false);
        doc.setNodeParam(bodyB, "bounce", 0.9f, false);
        doc.setNodeParam(jntB, "kind", 1.0f, false);

        doc.setNodeParam(matC, "preset", 3.0f, false); // Copper
        doc.setNodeParam(shpC, "shape", 1.0f, false);
        doc.setNodeParam(shpC, "x", -1.5f, false);
        doc.setNodeParam(shpC, "y", 1.8f, false);
        doc.setNodeParam(shpC, "scale", 0.65f, false);

        doc.setNodeParam(revId, "mix", 0.30f, false);

        doc.addCable(core::SignalType::SceneMaterial, matA, 0, shpA, 0, false);
        doc.addCable(core::SignalType::SceneObject, shpA, 0, bodyA, 0, false);
        doc.addCable(core::SignalType::SceneObject, bodyA, 0, jntA, 0, false);
        doc.addCable(core::SignalType::SceneObject, jntA, 0, viewId, 0, false);

        doc.addCable(core::SignalType::SceneMaterial, matB, 0, shpB, 0, false);
        doc.addCable(core::SignalType::SceneObject, shpB, 0, bodyB, 0, false);
        doc.addCable(core::SignalType::SceneObject, bodyB, 0, jntB, 0, false);
        doc.addCable(core::SignalType::SceneObject, jntB, 0, viewId, 0, false);

        doc.addCable(core::SignalType::SceneMaterial, matC, 0, shpC, 0, false);
        doc.addCable(core::SignalType::SceneObject, shpC, 0, bodyC, 0, false);
        doc.addCable(core::SignalType::SceneObject, bodyC, 0, viewId, 0, false);

        doc.addCable(core::SignalType::SceneObject, physId, 0, viewId, 0, false);
        doc.addCable(core::SignalType::SceneObject, lightId, 0, viewId, 0, false);
        doc.addCable(core::SignalType::SceneObject, skyId, 0, viewId, 2, false);
        doc.addCable(core::SignalType::SceneObject, viewId, 0, rootId, 4, false);

        doc.addCable(core::SignalType::Midi, midiId, 0, polyId, 0, false);
        doc.addCable(core::SignalType::Audio, polyId, 0, sndId, 0, false);
        doc.addCable(core::SignalType::Audio, polyId, 1, sndId, 1, false);
        doc.addCable(core::SignalType::SceneObject, sndId, 2, viewId, 0, false);
        doc.addCable(core::SignalType::Audio, sndId, 0, revId, 0, false);
        doc.addCable(core::SignalType::Audio, sndId, 1, revId, 1, false);
        doc.addCable(core::SignalType::Audio, revId, 0, tapId, 0, false);
        doc.addCable(core::SignalType::Audio, tapId, 0, outId, 0, false);
        doc.addCable(core::SignalType::Audio, revId, 1, outId, 1, false);

        constexpr uint32_t kAccent = 0xfff59e0bu;
        doc.addSceneWidget(makeShowcaseKnob(doc.allocateId(), "Gravity", 36, 68, kAccent, physId, "gravity", "gravity", 0, -30.0f, 30.0f, -4.5f, 1.0f, "m/s2"), false);
        doc.addSceneWidget(makeShowcaseKnob(doc.allocateId(), "Cutoff", 148, 68, kAccent, svfId, "cutoffHz", "cutoff", 1, 60.0f, 16000.0f, 1800.0f, 0.35f, "Hz"), false);
        doc.addSceneWidget(makeShowcaseKnob(doc.allocateId(), "Resonance", 260, 68, kAccent, svfId, "resonance", "resonance", 2, 0.0f, 0.92f, 0.35f, 1.0f, ""), false);
        doc.addSceneWidget(makeShowcaseKnob(doc.allocateId(), "Reverb", 372, 68, kAccent, revId, "mix", "reverbMix", 3, 0.0f, 1.0f, 0.30f, 1.0f, ""), false);
        doc.addSceneWidget(makeShowcaseKnob(doc.allocateId(), "Master", 484, 68, kAccent, outId, "gain", "masterGain", 4, 0.0f, 2.0f, 0.85f, 1.0f, ""), false);
        addShowcaseChrome(doc, tapId, "ORBITS 3D PHYSICS  —  3-Body Jolt + 16-Voice Synth", kAccent);
        return true;
    }

    if (presetId == "pendulum_wave_3d") {
        doc.meta() = {"factory_pendulum_3d", "Pendulum Wave 3D", "Plugit Factory", "3D Physics", "instrument"};
        auto& ec = doc.exportConfig();
        ec.pluginName = "PendulumWave3D"; ec.pluginCode = "Pnd3"; ec.isSynth = true; ec.needsMidiInput = true;

        const uint64_t physId = doc.addNode(registry, "scene3d.physics", 40.0f, 60.0f, false);
        const uint64_t envMap = doc.addNode(registry, "scene3d.env_map", 240.0f, 60.0f, false);
        const uint64_t viewId = doc.addNode(registry, "scene3d.view", 900.0f, 220.0f, false);
        const uint64_t rootId = doc.addNode(registry, "scene.root", 1120.0f, 220.0f, false);
        doc.setNodeParam(physId, "tempoSync", 1.0f, false);
        doc.addCable(core::SignalType::SceneObject, physId, 0, viewId, 0, false);
        doc.addCable(core::SignalType::SceneObject, envMap, 0, viewId, 0, false);

        static constexpr float kPresets[3] = {2.0f, 8.0f, 0.0f}; // Chrome, Glass, Gold
        for (int i = 0; i < 3; ++i) {
            const float ry = 150.0f + static_cast<float>(i) * 110.0f;
            const uint64_t mId = doc.addNode(registry, "scene3d.material", 40.0f, ry, false);
            const uint64_t sId = doc.addNode(registry, "scene3d.shape", 220.0f, ry, false);
            const uint64_t bId = doc.addNode(registry, "scene3d.body", 400.0f, ry, false);
            const uint64_t jId = doc.addNode(registry, "scene3d.joint", 580.0f, ry, false);
            doc.setNodeParam(mId, "preset", kPresets[i], false);
            doc.setNodeParam(sId, "shape", 1.0f, false);
            doc.setNodeParam(sId, "x", (static_cast<float>(i) - 1.0f) * 1.4f, false);
            doc.setNodeParam(sId, "y", 1.5f + static_cast<float>(i) * 0.25f, false);
            doc.setNodeParam(jId, "kind", 0.0f, false);
            doc.setNodeParam(jId, "motorVel", 1.8f + 0.45f * static_cast<float>(i), false);
            doc.addCable(core::SignalType::SceneMaterial, mId, 0, sId, 0, false);
            doc.addCable(core::SignalType::SceneObject, sId, 0, bId, 0, false);
            doc.addCable(core::SignalType::SceneObject, bId, 0, jId, 0, false);
            doc.addCable(core::SignalType::SceneObject, jId, 0, viewId, 0, false);
        }
        doc.addCable(core::SignalType::SceneObject, viewId, 0, rootId, 4, false);

        const uint64_t midiId = doc.addNode(registry, "core.midi_in", 40.0f, 500.0f, false);
        const uint64_t polyId = doc.addNode(registry, "core.poly_container", 260.0f, 500.0f, false);
        const uint64_t sndId  = doc.addNode(registry, "scene3d.sound", 560.0f, 500.0f, false);
        const uint64_t revId  = doc.addNode(registry, "fx.reverb", 800.0f, 500.0f, false);
        const uint64_t tapId  = doc.addNode(registry, "util.scope_tap", 1040.0f, 500.0f, false);
        const uint64_t outId  = doc.addNode(registry, "core.audio_out", 1280.0f, 500.0f, false);

        uint64_t fmId = 0, envId = 0;
        if (auto* polyNode = doc.findNode(polyId); polyNode != nullptr && polyNode->subgraph != nullptr) {
            polyNode->subgraph->clear(false);
            const uint64_t vInfo = polyNode->subgraph->addNode(registry, "poly.voice_info", 40.0f, 140.0f, false);
            fmId                 = polyNode->subgraph->addNode(registry, "osc.fm2", 300.0f, 80.0f, false);
            envId                = polyNode->subgraph->addNode(registry, "mod.adsr", 300.0f, 280.0f, false);
            const uint64_t vcaId = polyNode->subgraph->addNode(registry, "util.gain", 560.0f, 140.0f, false);
            const uint64_t pOut  = polyNode->subgraph->addNode(registry, "poly.audio_out", 800.0f, 140.0f, false);

            polyNode->subgraph->setNodeParam(fmId, "ratio", 3.0f, false);
            polyNode->subgraph->setNodeParam(fmId, "index", 2.2f, false);
            polyNode->subgraph->setNodeParam(envId, "attack", 0.003f, false);
            polyNode->subgraph->setNodeParam(envId, "decay", 0.55f, false);
            polyNode->subgraph->setNodeParam(envId, "sustain", 0.12f, false);
            polyNode->subgraph->setNodeParam(envId, "release", 0.65f, false);
            polyNode->subgraph->setNodeParam(vcaId, "gain", 0.0f, false);

            polyNode->subgraph->addCable(core::SignalType::CV, vInfo, 0, fmId, 0, false);
            polyNode->subgraph->addCable(core::SignalType::CV, vInfo, 2, envId, 0, false);
            polyNode->subgraph->addCable(core::SignalType::CV, envId, 0, fmId, 1, false);
            polyNode->subgraph->addCable(core::SignalType::Audio, fmId, 0, vcaId, 0, false);
            polyNode->subgraph->addCable(core::SignalType::CV, envId, 0, vcaId, 1, false);
            polyNode->subgraph->addCable(core::SignalType::Audio, vcaId, 0, pOut, 0, false);
            polyNode->subgraph->addCable(core::SignalType::Audio, vcaId, 0, pOut, 1, false);
        }

        doc.setNodeParam(revId, "mix", 0.35f, false);
        doc.addCable(core::SignalType::Midi, midiId, 0, polyId, 0, false);
        doc.addCable(core::SignalType::Audio, polyId, 0, sndId, 0, false);
        doc.addCable(core::SignalType::Audio, polyId, 1, sndId, 1, false);
        doc.addCable(core::SignalType::SceneObject, sndId, 2, viewId, 0, false);
        doc.addCable(core::SignalType::Audio, sndId, 0, revId, 0, false);
        doc.addCable(core::SignalType::Audio, sndId, 1, revId, 1, false);
        doc.addCable(core::SignalType::Audio, revId, 0, tapId, 0, false);
        doc.addCable(core::SignalType::Audio, tapId, 0, outId, 0, false);
        doc.addCable(core::SignalType::Audio, revId, 1, outId, 1, false);

        constexpr uint32_t kAccent = 0xff38bdf8u;
        doc.addSceneWidget(makeShowcaseKnob(doc.allocateId(), "FM Ratio", 36, 68, kAccent, fmId, "ratio", "fmRatio", 0, 0.25f, 12.0f, 3.0f, 0.5f, ""), false);
        doc.addSceneWidget(makeShowcaseKnob(doc.allocateId(), "FM Index", 148, 68, kAccent, fmId, "index", "fmIndex", 1, 0.0f, 8.0f, 2.2f, 0.5f, ""), false);
        doc.addSceneWidget(makeShowcaseKnob(doc.allocateId(), "Decay", 260, 68, kAccent, envId, "decay", "decay", 2, 0.02f, 3.0f, 0.55f, 0.4f, "s"), false);
        doc.addSceneWidget(makeShowcaseKnob(doc.allocateId(), "Reverb", 372, 68, kAccent, revId, "mix", "reverbMix", 3, 0.0f, 1.0f, 0.35f, 1.0f, ""), false);
        doc.addSceneWidget(makeShowcaseKnob(doc.allocateId(), "Master", 484, 68, kAccent, outId, "gain", "masterGain", 4, 0.0f, 2.0f, 0.85f, 1.0f, ""), false);
        addShowcaseChrome(doc, tapId, "PENDULUM WAVE 3D  —  16-Voice Harmonic FM Bells", kAccent);
        return true;
    }

    if (presetId == "pluja_3d_rain") {
        doc.meta() = {"factory_pluja_3d", "Pluja 3D Rain", "Plugit Factory", "3D Ambient", "instrument"};
        auto& ec = doc.exportConfig();
        ec.pluginName = "Pluja3DRain"; ec.pluginCode = "Plj3"; ec.isSynth = true; ec.needsMidiInput = true;

        const uint64_t partId   = doc.addNode(registry, "scene3d.particles", 40.0f, 80.0f, false);
        const uint64_t skyId    = doc.addNode(registry, "scene3d.sky", 240.0f, 80.0f, false);
        const uint64_t fogId    = doc.addNode(registry, "scene3d.fog", 440.0f, 80.0f, false);
        const uint64_t mirrorId = doc.addNode(registry, "scene3d.shape", 240.0f, 190.0f, false);
        const uint64_t hudJsId  = doc.addNode(registry, "scene.script", 440.0f, 190.0f, false);
        const uint64_t viewId   = doc.addNode(registry, "scene3d.view", 700.0f, 120.0f, false);
        const uint64_t rootId   = doc.addNode(registry, "scene.root", 920.0f, 120.0f, false);

        const uint64_t midiId = doc.addNode(registry, "core.midi_in", 40.0f, 340.0f, false);
        const uint64_t noteCv = doc.addNode(registry, "midi.note_to_cv", 150.0f, 340.0f, false);
        const uint64_t noiId = doc.addNode(registry, "osc.noise", 260.0f, 340.0f, false);
        const uint64_t envId = doc.addNode(registry, "mod.adsr", 260.0f, 430.0f, false);
        const uint64_t vcaId = doc.addNode(registry, "util.gain", 370.0f, 410.0f, false);
        const uint64_t svfId = doc.addNode(registry, "flt.svf", 480.0f, 340.0f, false);
        const uint64_t rzId  = doc.addNode(registry, "scene3d.reverb_zone", 700.0f, 340.0f, false);
        const uint64_t sndId = doc.addNode(registry, "scene3d.sound", 920.0f, 340.0f, false);
        const uint64_t revId = doc.addNode(registry, "fx.reverb", 1140.0f, 340.0f, false);
        const uint64_t tapId = doc.addNode(registry, "util.scope_tap", 1360.0f, 340.0f, false);
        const uint64_t outId = doc.addNode(registry, "core.audio_out", 1560.0f, 340.0f, false);

        doc.setNodeParam(partId, "emitRate", 800.0f, false);
        doc.setNodeParam(fogId, "density", 0.045f, false);
        doc.setNodeParam(mirrorId, "shape", 6.0f, false); // Planar Mirror water
        doc.setNodeParam(mirrorId, "y", -0.6f, false);
        doc.setNodeParam(mirrorId, "scale", 4.0f, false);
        doc.setNodeParam(noiId, "level", 0.28f, false);
        doc.setNodeParam(vcaId, "gain", 0.0f, false);
        doc.setNodeParam(svfId, "cutoffHz", 1800.0f, false);
        doc.setNodeParam(revId, "mix", 0.45f, false);
        if (auto* sn = doc.findNode(hudJsId); sn && sn->processor)
            sn->processor->setProgramSource("const c=canvas(1);c.size(320,200);c.text(10,18,\"PLUJA RAIN 3D\",14,\"hud\");");

        doc.addCable(core::SignalType::SceneObject, partId, 0, viewId, 0, false);
        doc.addCable(core::SignalType::SceneObject, mirrorId, 0, viewId, 0, false);
        doc.addCable(core::SignalType::SceneObject, fogId, 0, viewId, 0, false);
        doc.addCable(core::SignalType::SceneObject, skyId, 0, viewId, 2, false);
        doc.addCable(core::SignalType::SceneObject, viewId, 0, rootId, 4, false);
        doc.addCable(core::SignalType::SceneObject, hudJsId, 0, rootId, 4, false);

        doc.addCable(core::SignalType::Midi, midiId, 0, noteCv, 0, false);
        doc.addCable(core::SignalType::CV, noteCv, 2, envId, 0, false);
        doc.addCable(core::SignalType::Audio, noiId, 0, vcaId, 0, false);
        doc.addCable(core::SignalType::CV, envId, 0, vcaId, 1, false);
        doc.addCable(core::SignalType::Audio, vcaId, 0, svfId, 0, false);
        doc.addCable(core::SignalType::Audio, svfId, 0, rzId, 0, false);
        doc.addCable(core::SignalType::Audio, rzId, 1, sndId, 0, false);
        doc.addCable(core::SignalType::Audio, sndId, 0, revId, 0, false);
        doc.addCable(core::SignalType::Audio, sndId, 1, revId, 1, false);
        doc.addCable(core::SignalType::Audio, revId, 0, tapId, 0, false);
        doc.addCable(core::SignalType::Audio, tapId, 0, outId, 0, false);
        doc.addCable(core::SignalType::Audio, revId, 1, outId, 1, false);

        constexpr uint32_t kAccent = 0xff22d3eeu;
        doc.addSceneWidget(makeShowcaseKnob(doc.allocateId(), "Rain Rate", 36, 68, kAccent, partId, "emitRate", "rainRate", 0, 1.0f, 5000.0f, 800.0f, 0.5f, "/s"), false);
        doc.addSceneWidget(makeShowcaseKnob(doc.allocateId(), "Fog Density", 148, 68, kAccent, fogId, "density", "fogDensity", 1, 0.0f, 0.25f, 0.045f, 1.0f, ""), false);
        doc.addSceneWidget(makeShowcaseKnob(doc.allocateId(), "Rain Tone", 260, 68, kAccent, svfId, "cutoffHz", "rainCutoff", 2, 200.0f, 12000.0f, 1800.0f, 0.4f, "Hz"), false);
        doc.addSceneWidget(makeShowcaseKnob(doc.allocateId(), "Zone Wet", 372, 68, kAccent, rzId, "wetLevel", "zoneWet", 3, 0.0f, 1.0f, 0.35f, 1.0f, ""), false);
        addShowcaseChrome(doc, tapId, "PLUJA 3D RAIN  —  Particles, Mirror Water, Fog & Reverb", kAccent);
        return true;
    }

    if (presetId == "pixel_platformer_2d") {
        doc.meta() = {"factory_platformer_2d", "Pixel Platformer 2D", "Plugit Factory", "2D Game", "instrument"};
        auto& ec = doc.exportConfig();
        ec.pluginName = "PixelPlatformer2D"; ec.pluginCode = "Pl2D"; ec.isSynth = true; ec.needsMidiInput = true;

        const uint64_t bgId   = doc.addNode(registry, "scene2d.background", 40.0f, 80.0f, false);
        const uint64_t sprId  = doc.addNode(registry, "scene2d.sprite", 40.0f, 190.0f, false);
        const uint64_t chId   = doc.addNode(registry, "scene2d.character", 240.0f, 190.0f, false);
        const uint64_t enId   = doc.addNode(registry, "scene2d.enemy", 240.0f, 300.0f, false);
        const uint64_t wId    = doc.addNode(registry, "scene2d.world", 460.0f, 160.0f, false);
        const uint64_t rootId = doc.addNode(registry, "scene.root", 700.0f, 160.0f, false);

        const uint64_t midiId = doc.addNode(registry, "core.midi_in", 40.0f, 440.0f, false);
        const uint64_t noteCv = doc.addNode(registry, "midi.note_to_cv", 130.0f, 440.0f, false);
        const uint64_t oscId  = doc.addNode(registry, "osc.basic", 240.0f, 440.0f, false);
        const uint64_t envId  = doc.addNode(registry, "mod.adsr", 240.0f, 520.0f, false);
        const uint64_t vcaId  = doc.addNode(registry, "util.gain", 460.0f, 440.0f, false);
        const uint64_t tapId  = doc.addNode(registry, "util.scope_tap", 680.0f, 440.0f, false);
        const uint64_t outId  = doc.addNode(registry, "core.audio_out", 900.0f, 440.0f, false);

        doc.setNodeParam(oscId, "waveform", 1.0f, false); // Square chiptune
        doc.setNodeParam(vcaId, "gain", 0.0f, false);

        doc.addCable(core::SignalType::SceneObject, bgId, 0, wId, 0, false);
        doc.addCable(core::SignalType::SceneObject, sprId, 0, wId, 0, false);
        doc.addCable(core::SignalType::SceneObject, chId, 0, wId, 0, false);
        doc.addCable(core::SignalType::SceneObject, enId, 0, wId, 0, false);
        doc.addCable(core::SignalType::SceneObject, wId, 0, rootId, 4, false);
        doc.addCable(core::SignalType::Midi, midiId, 0, noteCv, 0, false);
        doc.addCable(core::SignalType::CV, noteCv, 0, oscId, 0, false);
        doc.addCable(core::SignalType::CV, noteCv, 2, envId, 0, false);
        doc.addCable(core::SignalType::Audio, oscId, 0, vcaId, 0, false);
        doc.addCable(core::SignalType::CV, envId, 0, vcaId, 1, false);
        doc.addCable(core::SignalType::Audio, vcaId, 0, tapId, 0, false);
        doc.addCable(core::SignalType::Audio, tapId, 0, outId, 0, false);
        doc.addCable(core::SignalType::Audio, tapId, 0, outId, 1, false);

        constexpr uint32_t kAccent = 0xff22c55eu;
        doc.addSceneWidget(makeShowcaseKnob(doc.allocateId(), "Level", 36, 68, kAccent, wId, "level", "level", 0, 1.0f, 8.0f, 1.0f, 1.0f, ""), false);
        doc.addSceneWidget(makeShowcaseKnob(doc.allocateId(), "Gravity", 148, 68, kAccent, wId, "gravity", "gravity", 1, 5.0f, 50.0f, 28.0f, 1.0f, ""), false);
        addShowcaseChrome(doc, tapId, "PIXEL PLATFORMER 2D  —  WASD + Space + QuickJS Audio", kAccent);
        return true;
    }

    if (presetId == "voxel_maze_3d") {
        doc.meta() = {"factory_voxel_3d", "Voxel Maze 3D", "Plugit Factory", "3D Game", "instrument"};
        auto& ec = doc.exportConfig();
        ec.pluginName = "VoxelMaze3D"; ec.pluginCode = "Vx3D"; ec.isSynth = true; ec.needsMidiInput = true;

        const uint64_t w3Id   = doc.addNode(registry, "scene3d.world", 40.0f, 120.0f, false);
        const uint64_t chId   = doc.addNode(registry, "scene3d.character", 240.0f, 120.0f, false);
        const uint64_t enId   = doc.addNode(registry, "scene3d.enemy", 240.0f, 230.0f, false);
        const uint64_t skyId  = doc.addNode(registry, "scene3d.sky", 240.0f, 340.0f, false);
        const uint64_t viewId = doc.addNode(registry, "scene3d.view", 480.0f, 160.0f, false);
        const uint64_t rootId = doc.addNode(registry, "scene.root", 700.0f, 160.0f, false);

        const uint64_t midiId = doc.addNode(registry, "core.midi_in", 40.0f, 480.0f, false);
        const uint64_t noteCv = doc.addNode(registry, "midi.note_to_cv", 130.0f, 480.0f, false);
        const uint64_t oscId  = doc.addNode(registry, "osc.basic", 240.0f, 480.0f, false);
        const uint64_t envId  = doc.addNode(registry, "mod.adsr", 240.0f, 560.0f, false);
        const uint64_t vcaId  = doc.addNode(registry, "util.gain", 460.0f, 480.0f, false);
        const uint64_t revId  = doc.addNode(registry, "fx.reverb", 680.0f, 480.0f, false);
        const uint64_t tapId  = doc.addNode(registry, "util.scope_tap", 900.0f, 480.0f, false);
        const uint64_t outId  = doc.addNode(registry, "core.audio_out", 1120.0f, 480.0f, false);

        doc.setNodeParam(vcaId, "gain", 0.0f, false);
        doc.setNodeParam(revId, "mix", 0.35f, false);

        doc.addCable(core::SignalType::SceneObject, w3Id, 0, viewId, 0, false);
        doc.addCable(core::SignalType::SceneObject, chId, 0, viewId, 0, false);
        doc.addCable(core::SignalType::SceneObject, enId, 0, viewId, 0, false);
        doc.addCable(core::SignalType::SceneObject, skyId, 0, viewId, 2, false);
        doc.addCable(core::SignalType::SceneObject, viewId, 0, rootId, 4, false);

        doc.addCable(core::SignalType::Midi, midiId, 0, noteCv, 0, false);
        doc.addCable(core::SignalType::CV, noteCv, 0, oscId, 0, false);
        doc.addCable(core::SignalType::CV, noteCv, 2, envId, 0, false);
        doc.addCable(core::SignalType::Audio, oscId, 0, vcaId, 0, false);
        doc.addCable(core::SignalType::CV, envId, 0, vcaId, 1, false);
        doc.addCable(core::SignalType::Audio, vcaId, 0, revId, 0, false);
        doc.addCable(core::SignalType::Audio, vcaId, 0, revId, 1, false);
        doc.addCable(core::SignalType::Audio, revId, 0, tapId, 0, false);
        doc.addCable(core::SignalType::Audio, tapId, 0, outId, 0, false);
        doc.addCable(core::SignalType::Audio, revId, 1, outId, 1, false);

        constexpr uint32_t kAccent = 0xffa855f7u;
        doc.addSceneWidget(makeShowcaseKnob(doc.allocateId(), "Tile Size", 36, 68, kAccent, w3Id, "tileSize", "tileSize", 0, 0.5f, 8.0f, 2.0f, 1.0f, "m"), false);
        doc.addSceneWidget(makeShowcaseKnob(doc.allocateId(), "Reverb", 148, 68, kAccent, revId, "mix", "reverbMix", 1, 0.0f, 1.0f, 0.35f, 1.0f, ""), false);
        addShowcaseChrome(doc, tapId, "VOXEL MAZE 3D  —  15-Glyph Block World & Coins", kAccent);
        return true;
    }

    return false;
}

} // namespace plugit::model::detail
