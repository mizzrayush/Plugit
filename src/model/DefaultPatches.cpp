#include "plugit/model/PatchDocument.h"
#include "plugit/model/ShowcasePanelBuilder.h"

namespace plugit::model {

namespace detail {
bool loadAraVocalStudioShowcase(PatchDocument& doc, const std::string& presetId, const nodes::NodeRegistry& registry);
bool loadSolarisCloudShowcase(PatchDocument& doc, const std::string& presetId, const nodes::NodeRegistry& registry);
bool loadAetheriaDreamSynthShowcase(PatchDocument& doc, const std::string& presetId, const nodes::NodeRegistry& registry);
bool loadSceneAndGameShowcasePreset(PatchDocument& doc, const std::string& presetId, const nodes::NodeRegistry& registry);
void appendPhase6BShowcasePresets(std::vector<FactoryPresetEntry>& out);
bool loadPhase6BShowcasePreset(PatchDocument& doc, const std::string& presetId, const nodes::NodeRegistry& registry);
}

namespace {

SceneWidgetModel makeKnob(uint64_t wid, std::string label, float x, float y, uint32_t accent,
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

void addDefaultSceneChrome(PatchDocument& doc, uint64_t scopeId, std::string title, uint32_t accent)
{
    if (doc.meta().patchId != "factory_poly_sub") {
        ShowcasePanelBuilder::polishLegacyChrome(doc, scopeId, title, accent, true, false);
        return;
    }
    doc.scene().panelTitle = std::move(title);
    doc.scene().accentColor = accent;

    if (scopeId != 0) {
        SceneWidgetModel scope;
        scope.id = doc.allocateId();
        scope.kind = SceneWidgetKind::ScopeDisplay;
        scope.label = "Oscilloscope";
        scope.x = 580.0f; scope.y = 64.0f; scope.w = 290.0f; scope.h = 136.0f;
        scope.accentColor = accent;
        scope.scopeNodeId = scopeId;
        doc.addSceneWidget(std::move(scope), false);
    }

    SceneWidgetModel meter;
    meter.id = doc.allocateId();
    meter.kind = SceneWidgetKind::LevelMeter;
    meter.label = "Output";
    meter.x = 884.0f; meter.y = 64.0f; meter.w = 24.0f; meter.h = 310.0f;
    meter.accentColor = accent;
    doc.addSceneWidget(std::move(meter), false);

    SceneWidgetModel kb;
    kb.id = doc.allocateId();
    kb.kind = SceneWidgetKind::Keyboard;
    kb.label = "Keys";
    kb.x = 32.0f; kb.y = 408.0f; kb.w = 876.0f; kb.h = 84.0f;
    kb.accentColor = accent;
    doc.addSceneWidget(std::move(kb), false);
}

} // namespace

std::vector<FactoryPresetEntry> PatchDocument::factoryPresets()
{
    std::vector<FactoryPresetEntry> presets = {
        {"ara2_vocal_studio", "MELODYA — ARA2 Vocal & Warp Studio", "Vocal / ARA2", "Flagship ARA2 pitch-blob, formant & transient time-warp vocal studio with timeline editor"},
        {"solaris_bioluminescent_cloud", "SOLARIS — Bioluminescent Cloud", "Synth", "Pure C++/GLSL raymarched bioluminescent choir & granular cloud synth (no WebView2)"},
        {"aetheria_dream_synth", "AETHERIA — Dream Synth", "Synth", "Flagship Lunacy/FabFilter-style dreamy prism synth with 3D orbit stage, live spectral filter & preset browser"},
        {"init_poly_sub", "Init Poly Subtractive", "Synth", "16-voice polyphonic saw/sub synth with ZDF SVF, ADSR, Chorus & Reverb"},
        {"glass_fm_pluck", "Glass FM Pluck", "Pluck", "16-voice 2-Op FM bell pluck with Ping-Pong Delay & Reverb"},
        {"supersaw_pad", "Supersaw Stadium Pad", "Pad", "16-voice 7-osc detuned supersaw pad with Ladder filter & Ensemble Chorus"},
        {"euclidean_acid", "Euclidean Acid Seq", "Sequence", "Auto-clocked Euclidean rhythm & 8-step quantized acid bassline"},
        {"chaos_drone", "Chaos Formant Drone", "Ambient", "Lorenz chaotic attractor modulating Wavetable & Vowel Formant filter"},
        {"stereo_shaper_fx", "Stereo Shaper Rack", "Effect", "Audio-In Tilt EQ, VCA Compressor, Bitcrusher, Delay & Limiter rack"},
        {"orbits_3d_physics", "Orbits 3D Physics", "3D Physics", "3-body Jolt orbital spheres with Spring joints, Gold/Silver/Copper PBR & Spatial Audio"},
        {"pendulum_wave_3d", "Pendulum Wave 3D", "3D Physics", "Tempo-synced 3-hinge Jolt pendulum harmonic FM bell array in 3D space"},
        {"pluja_3d_rain", "Pluja 3D Rain", "3D Ambient", "32k rain particles, mirror water, sky/fog, Script HUD & Spatial Reverb Zone"},
        {"pixel_platformer_2d", "Pixel Platformer 2D", "2D Game", "Playable 6-layer parallax 2D platformer with Pixel Sprite & chiptune synth"},
        {"voxel_maze_3d", "Voxel Maze 3D", "3D Game", "Playable 15-glyph 3D block world maze with coins, enemy AI & ambient pad"},
    };
    detail::appendPhase6BShowcasePresets(presets);
    detail::appendPhase6EShowcasePresets(presets);
    return presets;
}

void PatchDocument::loadDefaultSubtractiveSynth(const nodes::NodeRegistry& registry)
{
    loadFactoryPreset("init_poly_sub", registry);
}

bool PatchDocument::loadFactoryPreset(const std::string& presetId, const nodes::NodeRegistry& registry)
{
    clear(false);
    clearHistory();
    clearAssistHistory();
    struct SavedGuard {
        const PatchDocument& doc;
        ~SavedGuard() noexcept { doc.markSaved(); }
    } savedGuard{*this};

    if (presetId == "glass_fm_pluck") {
        meta_ = {"factory_fm", "Glass FM Pluck", "Plugit Factory", "Pluck", "instrument"};
        exportConfig_.pluginName = "GlassFMPluck";
        exportConfig_.pluginCode = "GlFm";
        exportConfig_.isSynth = true;
        exportConfig_.needsMidiInput = true;

        const uint64_t midiId = addNode(registry, "core.midi_in", 40.0f, 180.0f, false);
        const uint64_t polyId = addNode(registry, "core.poly_container", 290.0f, 160.0f, false);
        const uint64_t ppId   = addNode(registry, "fx.ping_pong_delay", 570.0f, 160.0f, false);
        const uint64_t revId  = addNode(registry, "fx.reverb", 830.0f, 160.0f, false);
        const uint64_t tapId  = addNode(registry, "util.scope_tap", 1080.0f, 160.0f, false);
        const uint64_t outId  = addNode(registry, "core.audio_out", 1310.0f, 160.0f, false);

        auto* polyNode = findNode(polyId);
        polyNode->subgraph->clear(false);
        const uint64_t vInfo = polyNode->subgraph->addNode(registry, "poly.voice_info", 40.0f, 140.0f, false);
        const uint64_t fmId  = polyNode->subgraph->addNode(registry, "osc.fm2", 310.0f, 80.0f, false);
        const uint64_t envId = polyNode->subgraph->addNode(registry, "mod.adsr", 310.0f, 280.0f, false);
        const uint64_t vcaId = polyNode->subgraph->addNode(registry, "util.gain", 570.0f, 140.0f, false);
        const uint64_t pOut  = polyNode->subgraph->addNode(registry, "poly.audio_out", 810.0f, 140.0f, false);

        polyNode->subgraph->setNodeParam(fmId, "ratio", 3.5f, false);
        polyNode->subgraph->setNodeParam(fmId, "index", 2.2f, false);
        polyNode->subgraph->setNodeParam(envId, "attack", 0.002f, false);
        polyNode->subgraph->setNodeParam(envId, "decay", 0.38f, false);
        polyNode->subgraph->setNodeParam(envId, "sustain", 0.08f, false);
        polyNode->subgraph->setNodeParam(envId, "release", 0.45f, false);
        polyNode->subgraph->setNodeParam(vcaId, "gain", 0.0f, false);

        polyNode->subgraph->addCable(core::SignalType::CV, vInfo, 0, fmId, 0, false);
        polyNode->subgraph->addCable(core::SignalType::CV, vInfo, 2, envId, 0, false);
        polyNode->subgraph->addCable(core::SignalType::CV, envId, 0, fmId, 1, false);
        polyNode->subgraph->addCable(core::SignalType::Audio, fmId, 0, vcaId, 0, false);
        polyNode->subgraph->addCable(core::SignalType::CV, envId, 0, vcaId, 1, false);
        polyNode->subgraph->addCable(core::SignalType::Audio, vcaId, 0, pOut, 0, false);
        polyNode->subgraph->addCable(core::SignalType::Audio, vcaId, 0, pOut, 1, false);

        addCable(core::SignalType::Midi, midiId, 0, polyId, 0, false);
        addCable(core::SignalType::Audio, polyId, 0, ppId, 0, false);
        addCable(core::SignalType::Audio, polyId, 1, ppId, 1, false);
        addCable(core::SignalType::Audio, ppId, 0, revId, 0, false);
        addCable(core::SignalType::Audio, ppId, 1, revId, 1, false);
        addCable(core::SignalType::Audio, revId, 0, tapId, 0, false);
        addCable(core::SignalType::Audio, tapId, 0, outId, 0, false);
        addCable(core::SignalType::Audio, revId, 1, outId, 1, false);

        constexpr uint32_t kAccent = 0xffa78bfau;
        addSceneWidget(makeKnob(allocateId(), "FM Ratio", 36, 68, kAccent, fmId, "ratio", "fmRatio", 0, 0.25f, 12.0f, 3.5f, 0.5f, ""), false);
        addSceneWidget(makeKnob(allocateId(), "FM Index", 148, 68, kAccent, fmId, "index", "fmIndex", 1, 0.0f, 8.0f, 2.2f, 0.5f, ""), false);
        addSceneWidget(makeKnob(allocateId(), "Decay", 260, 68, kAccent, envId, "decay", "decay", 2, 0.01f, 3.0f, 0.38f, 0.4f, "s"), false);
        addSceneWidget(makeKnob(allocateId(), "Delay Mix", 372, 68, kAccent, ppId, "mix", "delayMix", 3, 0.0f, 1.0f, 0.35f, 1.0f, ""), false);
        addSceneWidget(makeKnob(allocateId(), "Reverb", 484, 68, kAccent, revId, "mix", "reverbMix", 4, 0.0f, 1.0f, 0.30f, 1.0f, ""), false);
        addSceneWidget(makeKnob(allocateId(), "Master", 36, 200, kAccent, outId, "gain", "master", 5, 0.0f, 2.0f, 0.85f, 1.0f, ""), false);
        addDefaultSceneChrome(*this, tapId, "GLASS FM PLUCK  —  16-Voice Poly Synth", kAccent);
        return true;
    }

    if (presetId == "supersaw_pad") {
        meta_ = {"factory_pad", "Supersaw Stadium Pad", "Plugit Factory", "Pad", "instrument"};
        exportConfig_.pluginName = "SupersawPad";
        exportConfig_.pluginCode = "SsPd";

        const uint64_t midiId = addNode(registry, "core.midi_in", 40.0f, 180.0f, false);
        const uint64_t polyId = addNode(registry, "core.poly_container", 290.0f, 160.0f, false);
        const uint64_t choId  = addNode(registry, "fx.comb_chorus", 560.0f, 160.0f, false);
        const uint64_t revId  = addNode(registry, "fx.reverb", 820.0f, 160.0f, false);
        const uint64_t tapId  = addNode(registry, "util.scope_tap", 1070.0f, 160.0f, false);
        const uint64_t outId  = addNode(registry, "core.audio_out", 1300.0f, 160.0f, false);

        auto* polyNode = findNode(polyId);
        polyNode->subgraph->clear(false);
        const uint64_t vInfo = polyNode->subgraph->addNode(registry, "poly.voice_info", 40.0f, 140.0f, false);
        const uint64_t sawId = polyNode->subgraph->addNode(registry, "osc.supersaw", 300.0f, 80.0f, false);
        const uint64_t envId = polyNode->subgraph->addNode(registry, "mod.dahdsr", 300.0f, 290.0f, false);
        const uint64_t fltId = polyNode->subgraph->addNode(registry, "flt.ladder", 550.0f, 90.0f, false);
        const uint64_t vcaId = polyNode->subgraph->addNode(registry, "util.gain", 780.0f, 140.0f, false);
        const uint64_t pOut  = polyNode->subgraph->addNode(registry, "poly.audio_out", 1010.0f, 140.0f, false);

        polyNode->subgraph->setNodeParam(envId, "attack", 0.35f, false);
        polyNode->subgraph->setNodeParam(envId, "release", 1.1f, false);
        polyNode->subgraph->setNodeParam(fltId, "cutoffHz", 1600.0f, false);
        polyNode->subgraph->setNodeParam(vcaId, "gain", 0.0f, false);

        polyNode->subgraph->addCable(core::SignalType::CV, vInfo, 0, sawId, 0, false);
        polyNode->subgraph->addCable(core::SignalType::CV, vInfo, 2, envId, 0, false);
        polyNode->subgraph->addCable(core::SignalType::Audio, sawId, 0, fltId, 0, false);
        polyNode->subgraph->addCable(core::SignalType::CV, envId, 0, fltId, 1, false);
        polyNode->subgraph->addCable(core::SignalType::Audio, fltId, 0, vcaId, 0, false);
        polyNode->subgraph->addCable(core::SignalType::CV, envId, 0, vcaId, 1, false);
        polyNode->subgraph->addCable(core::SignalType::Audio, vcaId, 0, pOut, 0, false);
        polyNode->subgraph->addCable(core::SignalType::Audio, vcaId, 0, pOut, 1, false);

        addCable(core::SignalType::Midi, midiId, 0, polyId, 0, false);
        addCable(core::SignalType::Audio, polyId, 0, choId, 0, false);
        addCable(core::SignalType::Audio, choId, 0, revId, 0, false);
        addCable(core::SignalType::Audio, choId, 1, revId, 1, false);
        addCable(core::SignalType::Audio, revId, 0, tapId, 0, false);
        addCable(core::SignalType::Audio, tapId, 0, outId, 0, false);
        addCable(core::SignalType::Audio, revId, 1, outId, 1, false);

        constexpr uint32_t kAccent = 0xff34d399u;
        addSceneWidget(makeKnob(allocateId(), "Detune", 36, 68, kAccent, sawId, "detune", "detune", 0, 0.0f, 1.0f, 0.35f, 1.0f, ""), false);
        addSceneWidget(makeKnob(allocateId(), "Cutoff", 148, 68, kAccent, fltId, "cutoffHz", "cutoff", 1, 40.0f, 18000.0f, 1600.0f, 0.35f, "Hz"), false);
        addSceneWidget(makeKnob(allocateId(), "Attack", 260, 68, kAccent, envId, "attack", "attack", 2, 0.01f, 4.0f, 0.35f, 0.4f, "s"), false);
        addSceneWidget(makeKnob(allocateId(), "Release", 372, 68, kAccent, envId, "release", "release", 3, 0.01f, 6.0f, 1.1f, 0.4f, "s"), false);
        addSceneWidget(makeKnob(allocateId(), "Chorus", 484, 68, kAccent, choId, "mix", "chorus", 4, 0.0f, 1.0f, 0.55f, 1.0f, ""), false);
        addSceneWidget(makeKnob(allocateId(), "Reverb", 36, 200, kAccent, revId, "mix", "reverb", 5, 0.0f, 1.0f, 0.45f, 1.0f, ""), false);
        addDefaultSceneChrome(*this, tapId, "SUPERSAW STADIUM PAD  —  16-Voice Ensemble", kAccent);
        return true;
    }

    if (presetId == "euclidean_acid") {
        meta_ = {"factory_acid", "Euclidean Acid Seq", "Plugit Factory", "Sequence", "instrument"};
        exportConfig_.pluginName = "EuclideanAcid";
        exportConfig_.pluginCode = "EuAc";
        exportConfig_.isSynth = true;
        exportConfig_.needsMidiInput = true;

        const uint64_t midiId = addNode(registry, "core.midi_in", 40.0f, 40.0f, false);
        const uint64_t noteCv = addNode(registry, "midi.note_to_cv", 260.0f, 40.0f, false);
        const uint64_t metId = addNode(registry, "seq.transport_sync", 40.0f, 160.0f, false);
        const uint64_t eucId = addNode(registry, "data.euclidean", 260.0f, 160.0f, false);
        const uint64_t seqId = addNode(registry, "mod.step_seq", 480.0f, 100.0f, false);
        const uint64_t qntId = addNode(registry, "math.quantize_pitch", 700.0f, 100.0f, false);
        const uint64_t oscId = addNode(registry, "osc.basic", 920.0f, 100.0f, false);
        const uint64_t impId = addNode(registry, "gen.impulse", 480.0f, 320.0f, false);
        const uint64_t arId  = addNode(registry, "mod.ar", 700.0f, 320.0f, false);
        const uint64_t fltId = addNode(registry, "flt.ladder", 1140.0f, 140.0f, false);
        const uint64_t vcaId = addNode(registry, "util.gain", 1260.0f, 220.0f, false);
        const uint64_t satId = addNode(registry, "fx.saturator", 1360.0f, 140.0f, false);
        const uint64_t tapId = addNode(registry, "util.scope_tap", 1580.0f, 140.0f, false);
        const uint64_t outId = addNode(registry, "core.audio_out", 1800.0f, 140.0f, false);

        setNodeParam(metId, "bpmOrRatio", 105.0f, false);
        setNodeParam(eucId, "steps", 16.0f, false);
        setNodeParam(eucId, "pulses", 7.0f, false);
        setNodeParam(qntId, "scaleMask", 2.0f, false); // Minor Pentatonic
        setNodeParam(oscId, "freqHz", 130.81f, false);
        setNodeParam(fltId, "cutoffHz", 420.0f, false);
        setNodeParam(fltId, "resonance", 0.72f, false);
        setNodeParam(vcaId, "gain", 0.0f, false);
        setNodeParam(outId, "gain", 0.55f, false);

        addCable(core::SignalType::Midi, midiId, 0, noteCv, 0, false);
        addCable(core::SignalType::CV, noteCv, 0, qntId, 0, false);
        addCable(core::SignalType::Data, metId, 2, eucId, 0, false);
        addCable(core::SignalType::Data, eucId, 0, seqId, 0, false);
        addCable(core::SignalType::Data, eucId, 0, impId, 0, false);
        addCable(core::SignalType::CV, seqId, 0, qntId, 0, false);
        addCable(core::SignalType::CV, qntId, 0, oscId, 0, false);
        addCable(core::SignalType::Audio, impId, 0, arId, 0, false);
        addCable(core::SignalType::Audio, oscId, 0, fltId, 0, false);
        addCable(core::SignalType::CV, arId, 0, fltId, 1, false);
        addCable(core::SignalType::Audio, fltId, 0, vcaId, 0, false);
        addCable(core::SignalType::CV, arId, 0, vcaId, 1, false);
        addCable(core::SignalType::Audio, vcaId, 0, satId, 0, false);
        addCable(core::SignalType::Audio, satId, 0, tapId, 0, false);
        addCable(core::SignalType::Audio, tapId, 0, outId, 0, false);
        addCable(core::SignalType::Audio, tapId, 0, outId, 1, false);

        constexpr uint32_t kAccent = 0xfff59e0bu;
        addSceneWidget(makeKnob(allocateId(), "Tempo BPM", 36, 68, kAccent, metId, "bpmOrRatio", "bpm", 0, 40.0f, 220.0f, 105.0f, 1.0f, "BPM"), false);
        addSceneWidget(makeKnob(allocateId(), "Pulses", 148, 68, kAccent, eucId, "pulses", "pulses", 1, 1.0f, 16.0f, 7.0f, 1.0f, ""), false);
        addSceneWidget(makeKnob(allocateId(), "Cutoff", 260, 68, kAccent, fltId, "cutoffHz", "cutoff", 2, 40.0f, 14000.0f, 420.0f, 0.35f, "Hz"), false);
        addSceneWidget(makeKnob(allocateId(), "Resonance", 372, 68, kAccent, fltId, "resonance", "res", 3, 0.0f, 0.96f, 0.72f, 1.0f, ""), false);
        addSceneWidget(makeKnob(allocateId(), "Drive", 484, 68, kAccent, satId, "drive", "drive", 4, 1.0f, 15.0f, 2.0f, 0.5f, ""), false);
        addDefaultSceneChrome(*this, tapId, "EUCLIDEAN ACID SEQ  —  Generative Bass", kAccent);
        return true;
    }

    if (presetId == "chaos_drone") {
        meta_ = {"factory_chaos", "Chaos Formant Drone", "Plugit Factory", "Ambient", "instrument"};
        exportConfig_.pluginName = "ChaosDrone";
        exportConfig_.pluginCode = "ChDr";
        exportConfig_.isSynth = true;
        exportConfig_.needsMidiInput = true;

        const uint64_t midiId = addNode(registry, "core.midi_in", 40.0f, 80.0f, false);
        const uint64_t noteCv = addNode(registry, "midi.note_to_cv", 160.0f, 80.0f, false);
        const uint64_t chId  = addNode(registry, "mod.chaos", 40.0f, 220.0f, false);
        const uint64_t oscId = addNode(registry, "osc.wavetable", 290.0f, 120.0f, false);
        const uint64_t envId = addNode(registry, "mod.adsr", 290.0f, 280.0f, false);
        const uint64_t vowId = addNode(registry, "flt.vowel", 540.0f, 140.0f, false);
        const uint64_t vcaId = addNode(registry, "util.gain", 660.0f, 140.0f, false);
        const uint64_t phId  = addNode(registry, "fx.phaser", 790.0f, 140.0f, false);
        const uint64_t revId = addNode(registry, "fx.reverb", 1040.0f, 140.0f, false);
        const uint64_t tapId = addNode(registry, "util.scope_tap", 1290.0f, 140.0f, false);
        const uint64_t outId = addNode(registry, "core.audio_out", 1520.0f, 140.0f, false);

        setNodeParam(oscId, "freqHz", 110.0f, false);
        setNodeParam(vcaId, "gain", 0.0f, false);
        setNodeParam(revId, "size", 0.88f, false);
        setNodeParam(revId, "mix", 0.55f, false);

        addCable(core::SignalType::Midi, midiId, 0, noteCv, 0, false);
        addCable(core::SignalType::CV, noteCv, 0, oscId, 0, false);
        addCable(core::SignalType::CV, noteCv, 2, envId, 0, false);
        addCable(core::SignalType::CV, chId, 0, oscId, 1, false);
        addCable(core::SignalType::CV, chId, 1, vowId, 1, false);
        addCable(core::SignalType::Audio, oscId, 0, vowId, 0, false);
        addCable(core::SignalType::Audio, vowId, 0, vcaId, 0, false);
        addCable(core::SignalType::CV, envId, 0, vcaId, 1, false);
        addCable(core::SignalType::Audio, vcaId, 0, phId, 0, false);
        addCable(core::SignalType::Audio, phId, 0, revId, 0, false);
        addCable(core::SignalType::Audio, phId, 0, revId, 1, false);
        addCable(core::SignalType::Audio, revId, 0, tapId, 0, false);
        addCable(core::SignalType::Audio, tapId, 0, outId, 0, false);
        addCable(core::SignalType::Audio, revId, 1, outId, 1, false);

        constexpr uint32_t kAccent = 0xfff472b6u;
        addSceneWidget(makeKnob(allocateId(), "Chaos Spd", 36, 68, kAccent, chId, "speed", "speed", 0, 0.1f, 20.0f, 3.0f, 0.5f, ""), false);
        addSceneWidget(makeKnob(allocateId(), "Morph", 148, 68, kAccent, oscId, "morph", "morph", 1, 0.0f, 1.0f, 0.5f, 1.0f, ""), false);
        addSceneWidget(makeKnob(allocateId(), "Vowel", 260, 68, kAccent, vowId, "vowel", "vowel", 2, 0.0f, 1.0f, 0.25f, 1.0f, ""), false);
        addSceneWidget(makeKnob(allocateId(), "Phaser", 372, 68, kAccent, phId, "mix", "phaser", 3, 0.0f, 1.0f, 0.5f, 1.0f, ""), false);
        addSceneWidget(makeKnob(allocateId(), "Reverb", 484, 68, kAccent, revId, "mix", "reverb", 4, 0.0f, 1.0f, 0.55f, 1.0f, ""), false);
        addDefaultSceneChrome(*this, tapId, "CHAOS FORMANT DRONE  —  Lorenz Modulator", kAccent);
        return true;
    }

    if (presetId == "stereo_shaper_fx") {
        meta_ = {"factory_fx", "Stereo Shaper Rack", "Plugit Factory", "Effect", "fx"};
        exportConfig_.pluginName = "StereoShaperRack";
        exportConfig_.pluginCode = "StSh";
        exportConfig_.isSynth = false;
        exportConfig_.needsMidiInput = false;

        const uint64_t inId  = addNode(registry, "core.audio_in", 40.0f, 160.0f, false);
        const uint64_t tltId = addNode(registry, "flt.tilt", 280.0f, 120.0f, false);
        const uint64_t cmpId = addNode(registry, "fx.compressor", 520.0f, 120.0f, false);
        const uint64_t cruId = addNode(registry, "fx.bitcrusher", 760.0f, 120.0f, false);
        const uint64_t dlyId = addNode(registry, "fx.ping_pong_delay", 1000.0f, 140.0f, false);
        const uint64_t limId = addNode(registry, "fx.limiter", 1240.0f, 140.0f, false);
        const uint64_t tapId = addNode(registry, "util.scope_tap", 1480.0f, 140.0f, false);
        const uint64_t outId = addNode(registry, "core.audio_out", 1700.0f, 140.0f, false);

        setNodeParam(cruId, "mix", 0.25f, false);
        setNodeParam(dlyId, "mix", 0.25f, false);

        addCable(core::SignalType::Audio, inId, 0, tltId, 0, false);
        addCable(core::SignalType::Audio, tltId, 0, cmpId, 0, false);
        addCable(core::SignalType::Audio, cmpId, 0, cruId, 0, false);
        addCable(core::SignalType::Audio, cruId, 0, dlyId, 0, false);
        addCable(core::SignalType::Audio, inId, 1, dlyId, 1, false);
        addCable(core::SignalType::Audio, dlyId, 0, limId, 0, false);
        addCable(core::SignalType::Audio, dlyId, 1, limId, 1, false);
        addCable(core::SignalType::Audio, limId, 0, tapId, 0, false);
        addCable(core::SignalType::Audio, tapId, 0, outId, 0, false);
        addCable(core::SignalType::Audio, limId, 1, outId, 1, false);

        constexpr uint32_t kAccent = 0xfffb923cu;
        addSceneWidget(makeKnob(allocateId(), "Tilt EQ", 36, 68, kAccent, tltId, "tiltDb", "tilt", 0, -12.0f, 12.0f, 0.0f, 1.0f, "dB"), false);
        addSceneWidget(makeKnob(allocateId(), "Comp Thr", 148, 68, kAccent, cmpId, "threshDb", "thresh", 1, -48.0f, 0.0f, -18.0f, 1.0f, "dB"), false);
        addSceneWidget(makeKnob(allocateId(), "Crush Mix", 260, 68, kAccent, cruId, "mix", "crushMix", 2, 0.0f, 1.0f, 0.25f, 1.0f, ""), false);
        addSceneWidget(makeKnob(allocateId(), "Delay Mix", 372, 68, kAccent, dlyId, "mix", "delayMix", 3, 0.0f, 1.0f, 0.25f, 1.0f, ""), false);
        addSceneWidget(makeKnob(allocateId(), "Ceiling", 484, 68, kAccent, limId, "ceiling", "ceiling", 4, 0.1f, 1.0f, 0.95f, 1.0f, ""), false);
        addDefaultSceneChrome(*this, tapId, "STEREO SHAPER RACK  —  Multi-FX Chain", kAccent);
        return true;
    }

    if (detail::loadAraVocalStudioShowcase(*this, presetId, registry))
        return true;

    if (detail::loadSolarisCloudShowcase(*this, presetId, registry))
        return true;

    if (detail::loadAetheriaDreamSynthShowcase(*this, presetId, registry))
        return true;

    if (detail::loadSceneAndGameShowcasePreset(*this, presetId, registry))
        return true;

    if (detail::loadPhase6BShowcasePreset(*this, presetId, registry))
        return true;

    if (detail::loadPhase6EShowcasePreset(*this, presetId, registry))
        return true;

    // Default: "init_poly_sub" (16-Voice Polyphonic Subtractive Synthesizer)
    meta_ = {"factory_poly_sub", "Init Poly Subtractive", "Plugit Factory", "Synth", "instrument"};
    exportConfig_.pluginName = "PlugitPolySynth";
    exportConfig_.pluginCode = "PlPS";
    exportConfig_.isSynth = true;
    exportConfig_.needsMidiInput = true;

    const uint64_t midiId = addNode(registry, "core.midi_in", 40.0f, 180.0f, false);
    const uint64_t polyId = addNode(registry, "core.poly_container", 290.0f, 160.0f, false);
    const uint64_t choId  = addNode(registry, "fx.chorus", 560.0f, 160.0f, false);
    const uint64_t revId  = addNode(registry, "fx.reverb", 820.0f, 160.0f, false);
    const uint64_t tapId  = addNode(registry, "util.scope_tap", 1070.0f, 160.0f, false);
    const uint64_t outId  = addNode(registry, "core.audio_out", 1310.0f, 160.0f, false);

    auto* polyNode = findNode(polyId);
    polyNode->subgraph->clear(false);
    const uint64_t vInfo = polyNode->subgraph->addNode(registry, "poly.voice_info", 40.0f, 140.0f, false);
    const uint64_t oscId = polyNode->subgraph->addNode(registry, "osc.basic", 300.0f, 60.0f, false);
    const uint64_t subId = polyNode->subgraph->addNode(registry, "osc.sub", 300.0f, 250.0f, false);
    const uint64_t envId = polyNode->subgraph->addNode(registry, "mod.adsr", 300.0f, 430.0f, false);
    const uint64_t svfId = polyNode->subgraph->addNode(registry, "flt.svf", 570.0f, 120.0f, false);
    const uint64_t vcaId = polyNode->subgraph->addNode(registry, "util.gain", 800.0f, 160.0f, false);
    const uint64_t pOut  = polyNode->subgraph->addNode(registry, "poly.audio_out", 1030.0f, 160.0f, false);

    polyNode->subgraph->setNodeParam(oscId, "waveform", 2.0f, false);
    polyNode->subgraph->setNodeParam(subId, "level", 0.35f, false);
    polyNode->subgraph->setNodeParam(svfId, "cutoffHz", 2400.0f, false);
    polyNode->subgraph->setNodeParam(svfId, "resonance", 0.25f, false);
    polyNode->subgraph->setNodeParam(envId, "attack", 0.008f, false);
    polyNode->subgraph->setNodeParam(envId, "decay", 0.25f, false);
    polyNode->subgraph->setNodeParam(envId, "sustain", 0.65f, false);
    polyNode->subgraph->setNodeParam(envId, "release", 0.35f, false);
    polyNode->subgraph->setNodeParam(vcaId, "gain", 0.0f, false);

    polyNode->subgraph->addCable(core::SignalType::CV, vInfo, 0, oscId, 0, false);
    polyNode->subgraph->addCable(core::SignalType::CV, vInfo, 0, subId, 0, false);
    polyNode->subgraph->addCable(core::SignalType::CV, vInfo, 2, envId, 0, false);
    polyNode->subgraph->addCable(core::SignalType::Audio, oscId, 0, svfId, 0, false);
    polyNode->subgraph->addCable(core::SignalType::Audio, subId, 0, svfId, 0, false);
    polyNode->subgraph->addCable(core::SignalType::CV, envId, 0, svfId, 1, false);
    polyNode->subgraph->addCable(core::SignalType::Audio, svfId, 0, vcaId, 0, false);
    polyNode->subgraph->addCable(core::SignalType::CV, envId, 0, vcaId, 1, false);
    polyNode->subgraph->addCable(core::SignalType::Audio, vcaId, 0, pOut, 0, false);
    polyNode->subgraph->addCable(core::SignalType::Audio, vcaId, 0, pOut, 1, false);

    setNodeParam(choId, "mix", 0.22f, false);
    setNodeParam(revId, "mix", 0.20f, false);

    addCable(core::SignalType::Midi, midiId, 0, polyId, 0, false);
    addCable(core::SignalType::Audio, polyId, 0, choId, 0, false);
    addCable(core::SignalType::Audio, polyId, 1, choId, 1, false);
    addCable(core::SignalType::Audio, choId, 0, revId, 0, false);
    addCable(core::SignalType::Audio, choId, 1, revId, 1, false);
    addCable(core::SignalType::Audio, revId, 0, tapId, 0, false);
    addCable(core::SignalType::Audio, tapId, 0, outId, 0, false);
    addCable(core::SignalType::Audio, revId, 1, outId, 1, false);

    constexpr uint32_t kAccent = 0xff38bdf8u;
    addSceneWidget(makeKnob(allocateId(), "Cutoff", 36, 68, kAccent, svfId, "cutoffHz", "cutoff", 0, 20.0f, 20000.0f, 2400.0f, 0.35f, "Hz"), false);
    addSceneWidget(makeKnob(allocateId(), "Resonance", 148, 68, kAccent, svfId, "resonance", "res", 1, 0.0f, 0.98f, 0.25f, 1.0f, ""), false);
    addSceneWidget(makeKnob(allocateId(), "Attack", 260, 68, kAccent, envId, "attack", "attack", 2, 0.001f, 5.0f, 0.008f, 0.4f, "s"), false);
    addSceneWidget(makeKnob(allocateId(), "Release", 372, 68, kAccent, envId, "release", "release", 3, 0.001f, 8.0f, 0.35f, 0.4f, "s"), false);
    addSceneWidget(makeKnob(allocateId(), "Sub Level", 484, 68, kAccent, subId, "level", "subLevel", 4, 0.0f, 1.0f, 0.35f, 1.0f, ""), false);
    addSceneWidget(makeKnob(allocateId(), "Chorus", 36, 200, kAccent, choId, "mix", "chorusMix", 5, 0.0f, 1.0f, 0.22f, 1.0f, ""), false);
    addSceneWidget(makeKnob(allocateId(), "Reverb", 148, 200, kAccent, revId, "mix", "reverbMix", 6, 0.0f, 1.0f, 0.20f, 1.0f, ""), false);
    addSceneWidget(makeKnob(allocateId(), "Master", 260, 200, kAccent, outId, "gain", "masterGain", 7, 0.0f, 2.0f, 0.85f, 1.0f, ""), false);
    addDefaultSceneChrome(*this, tapId, "INIT POLY SUBTRACTIVE  —  16-Voice Synth", kAccent);
    return true;
}

} // namespace plugit::model
