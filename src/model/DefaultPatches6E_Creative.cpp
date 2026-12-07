#include "plugit/model/ShowcasePanelBuilder.h"

namespace plugit::model::detail {

void appendCreativeEntries(std::vector<FactoryPresetEntry>& out)
{
    auto add = [&](const char* id, const char* name, const char* desc) {
        out.push_back(FactoryPresetEntry{id, name, "Creative & Worlds", desc});
    };
    add("pong_synth", "Pong Synth Arcade", "Interactive SceneScript pong synthesizer with dual oscillators & spring reverb");
    add("paint_synth", "Paint Synth Canvas", "XY-painted gesture canvas modulating granular clouds & resonant SVF");
    add("world_runner_3d", "World Runner 3D", "Playable 3D spatial audio runner with binaural listener, physics & sky");
    add("pixel_quest_2d", "Pixel Quest 2D", "2D chiptune platformer world with PWM arcade engine & bitcrusher");
}

bool loadCreativeShowcasePreset(PatchDocument& doc, const std::string& id, const nodes::NodeRegistry& reg)
{
    if (id == "pong_synth") {
        ShowcasePanelBuilder b(doc, reg);
        b.configureDocument(
            "plugit_6e_pong_synth", "Pong Synth Arcade", "Creative & Worlds", "Interactive Scripted Arcade Synth",
            "PongSynth", "PONG", true, true, false, false,
            SceneSkinPreset::ObsidianCyan, "cyber_hex_mesh", 0xff090e18u, 0xff22d3eeu, 980.0f, 560.0f);

        const uint64_t midiIn = b.addNode("core.midi_in", 40.0f, 120.0f);
        const uint64_t noteCv = b.addNode("midi.note_to_cv", 130.0f, 120.0f);
        const uint64_t root = b.addNode("scene.root", 40.0f, 280.0f);
        const uint64_t script = b.addNode("scene.script", 240.0f, 280.0f);
        const uint64_t osc = b.addNode("osc.pwm_dual", 260.0f, 110.0f);
        const uint64_t env = b.addNode("mod.adsr", 260.0f, 200.0f);
        const uint64_t flt = b.addNode("flt.svf", 450.0f, 110.0f);
        const uint64_t vca = b.addNode("util.gain", 560.0f, 110.0f);
        const uint64_t crush = b.addNode("fx.bitcrusher_pro", 690.0f, 110.0f);
        const uint64_t spring = b.addNode("fx.spring_reverb", 880.0f, 110.0f);
        const uint64_t tap = b.addNode("util.scope_tap", 1070.0f, 110.0f);
        const uint64_t out = b.addNode("core.audio_out", 1260.0f, 110.0f);

        b.setSource(script,
            "let bx = 0.5; let by = 0.5; let vx = 0.34; let vy = 0.27;\n"
            "function update(dt) {\n"
            "  bx += vx * dt; by += vy * dt;\n"
            "  if (bx < 0.05 || bx > 0.95) { vx = -vx; sendNote(60 + floor(by * 12), 96); }\n"
            "  if (by < 0.08 || by > 0.92) { vy = -vy; }\n"
            "  circle(bx * width, by * height, 10, '#22d3ee');\n"
            "}\n");

        b.setParam(osc, "pw", 0.35f);
        b.setParam(flt, "cutoffHz", 3200.0f);
        b.setParam(vca, "gain", 0.0f);
        b.setParam(crush, "bits", 10.0f);
        b.setParam(crush, "mix", 0.28f);
        b.setParam(spring, "mix", 0.32f);

        b.wireSignal(core::SignalType::Midi, midiIn, noteCv, false);
        b.wirePort(core::SignalType::CV, noteCv, 0, osc, 0);
        b.wirePort(core::SignalType::CV, noteCv, 2, env, 0);
        b.wireSignal(core::SignalType::Audio, osc, flt, true);
        b.wirePort(core::SignalType::Audio, flt, 0, vca, 0);
        b.wirePort(core::SignalType::CV, env, 0, vca, 1);
        b.wireSignal(core::SignalType::Audio, vca, crush, true);
        b.wireSignal(core::SignalType::Audio, crush, spring, true);
        b.wireSignal(core::SignalType::Audio, spring, tap, true);
        b.wireSignal(core::SignalType::Audio, tap, out, true);
        b.wireSignal(core::SignalType::SceneObject, script, root, false);
        b.wirePort(core::SignalType::CV, script, 1, osc, 1);
        b.wirePort(core::SignalType::CV, script, 2, flt, 1);

        b.addPresetManager(18.0f, 10.0f, 250.0f, 32.0f);
        b.addDiceButton(276.0f, 10.0f, 76.0f, 32.0f);
        b.addStatesAndMorpher(360.0f, 10.0f, 340.0f, 32.0f, true);
        b.addLabel(712.0f, 12.0f, 248.0f, 28.0f, "PONG SYNTH  //  ARCADE DSP", 13.0f);

        b.addSectionPlate(18.0f, 52.0f, 360.0f, 270.0f, "ARCADE PADDLE VECTOR");
        b.addXyPad(34.0f, 84.0f, 328.0f, 224.0f, "PADDLE x CUTOFF", osc, "pw", flt, "cutoffHz");

        b.addSectionPlate(392.0f, 52.0f, 570.0f, 270.0f, "CHIP ENGINE & CRUSHER");
        const uint64_t k1 = b.addKnob(408.0f, 86.0f, 86.0f, 94.0f, "PWM DETUNE", osc, "detuneCents", 0.0f, 50.0f, 12.0f);
        const uint64_t k2 = b.addKnob(508.0f, 86.0f, 86.0f, 94.0f, "SVF CUTOFF", flt, "cutoffHz", 120.0f, 16000.0f, 3200.0f, 0.4f, "Hz");
        const uint64_t k3 = b.addKnob(608.0f, 86.0f, 86.0f, 94.0f, "SVF RES", flt, "resonance", 0.0f, 0.95f, 0.35f);
        const uint64_t k4 = b.addKnob(708.0f, 86.0f, 86.0f, 94.0f, "BITS", crush, "bits", 2.0f, 16.0f, 10.0f);
        const uint64_t k5 = b.addKnob(808.0f, 86.0f, 86.0f, 94.0f, "CRUSH MIX", crush, "mix", 0.0f, 1.0f, 0.28f);
        const uint64_t k6 = b.addKnob(408.0f, 198.0f, 86.0f, 94.0f, "SPRING MIX", spring, "mix", 0.0f, 1.0f, 0.32f);
        const uint64_t k7 = b.addKnob(508.0f, 198.0f, 86.0f, 94.0f, "SPRING DEC", spring, "decay", 0.1f, 1.0f, 0.55f);
        const uint64_t k8 = b.addKnob(608.0f, 198.0f, 86.0f, 94.0f, "OUTPUT", out, "gain", 0.0f, 1.5f, 0.90f);
        b.addSpectrum(710.0f, 198.0f, 236.0f, 94.0f, "ARCADE SPECTRUM");

        b.addSectionPlate(18.0f, 336.0f, 944.0f, 212.0f, "SCOPE & KEYBOARD");
        b.addScope(34.0f, 366.0f, 780.0f, 80.0f, tap, "PONG WAVEFORM");
        b.addLevelMeter(826.0f, 366.0f, 120.0f, 80.0f, "OUT");
        b.addKeyboard(34.0f, 454.0f, 912.0f, 82.0f);

        b.generateFourBalancedStates({k1, k2, k3, k4, k5, k6, k7, k8});
        return true;
    }

    if (id == "paint_synth") {
        ShowcasePanelBuilder b(doc, reg);
        b.configureDocument(
            "plugit_6e_paint_synth", "Paint Synth Canvas", "Creative & Worlds", "Spectral Brush Synthesizer",
            "PaintSynth", "PNTS", true, true, false, false,
            SceneSkinPreset::ObsidianCyan, "prism_dispersion", 0xff101222u, 0xfff472b6u, 980.0f, 560.0f);

        const uint64_t midiIn = b.addNode("core.midi_in", 40.0f, 120.0f);
        const uint64_t noteCv = b.addNode("midi.note_to_cv", 130.0f, 120.0f);
        const uint64_t root = b.addNode("scene.root", 40.0f, 280.0f);
        const uint64_t script = b.addNode("scene.script", 240.0f, 280.0f);
        const uint64_t gran = b.addNode("osc.granular", 260.0f, 110.0f);
        const uint64_t env = b.addNode("mod.adsr", 260.0f, 200.0f);
        const uint64_t vca = b.addNode("util.gain", 390.0f, 110.0f);
        const uint64_t clouds = b.addNode("fx.granular_clouds", 520.0f, 110.0f);
        const uint64_t flt = b.addNode("flt.oberheim_sem", 700.0f, 110.0f);
        const uint64_t shim = b.addNode("fx.shimmer_fdn", 880.0f, 110.0f);
        const uint64_t tap = b.addNode("util.scope_tap", 1070.0f, 110.0f);
        const uint64_t out = b.addNode("core.audio_out", 1270.0f, 110.0f);

        b.setSource(script,
            "canvas(1); c.size(360, 224); c.bg('#101222');\n"
            "onTick(function(dt) {\n"
            "  c.clear();\n"
            "  c.circle(mouse.x * 360, mouse.y * 224, 14, 'brush').fill('#f472b6');\n"
            "  out(1, mouse.x);\n"
            "  out(2, mouse.y);\n"
            "});\n");

        b.setParam(gran, "density", 0.62f);
        b.setParam(vca, "gain", 0.0f);
        b.setParam(clouds, "mix", 0.52f);
        b.setParam(flt, "cutoffHz", 4200.0f);
        b.setParam(shim, "mix", 0.42f);

        b.wireSignal(core::SignalType::Midi, midiIn, noteCv, false);
        b.wirePort(core::SignalType::CV, noteCv, 0, gran, 0);
        b.wirePort(core::SignalType::CV, noteCv, 2, env, 0);
        b.wirePort(core::SignalType::Audio, gran, 0, vca, 0);
        b.wirePort(core::SignalType::CV, env, 0, vca, 1);
        b.wireSignal(core::SignalType::Audio, vca, clouds, true);
        b.wireSignal(core::SignalType::Audio, clouds, flt, true);
        b.wireSignal(core::SignalType::Audio, flt, shim, true);
        b.wireSignal(core::SignalType::Audio, shim, tap, true);
        b.wireSignal(core::SignalType::Audio, tap, out, true);
        b.wireSignal(core::SignalType::SceneObject, script, root, false);
        b.wirePort(core::SignalType::CV, script, 1, gran, 1);
        b.wirePort(core::SignalType::CV, script, 2, flt, 1);

        b.addPresetManager(18.0f, 10.0f, 250.0f, 32.0f);
        b.addDiceButton(276.0f, 10.0f, 76.0f, 32.0f);
        b.addStatesAndMorpher(360.0f, 10.0f, 340.0f, 32.0f, true);
        b.addLabel(712.0f, 12.0f, 248.0f, 28.0f, "PAINT SYNTH  //  BRUSH CANVAS", 13.0f);

        b.addSectionPlate(18.0f, 52.0f, 360.0f, 270.0f, "BRUSH CANVAS XY");
        b.addXyPad(34.0f, 84.0f, 328.0f, 224.0f, "POSITION x DENSITY", gran, "position", gran, "density");

        b.addSectionPlate(392.0f, 52.0f, 570.0f, 270.0f, "GRAIN BRUSH & SHIMMER");
        const uint64_t k1 = b.addKnob(408.0f, 86.0f, 86.0f, 94.0f, "SIZE", gran, "sizeSec", 0.02f, 0.8f, 0.15f, 1.0f, "s");
        const uint64_t k2 = b.addKnob(508.0f, 86.0f, 86.0f, 94.0f, "SPREAD", gran, "spread", 0.0f, 1.0f, 0.65f);
        const uint64_t k3 = b.addKnob(608.0f, 86.0f, 86.0f, 94.0f, "CLOUD MIX", clouds, "mix", 0.0f, 1.0f, 0.52f);
        const uint64_t k4 = b.addKnob(708.0f, 86.0f, 86.0f, 94.0f, "SEM CUT", flt, "cutoffHz", 120.0f, 16000.0f, 4200.0f, 0.4f, "Hz");
        const uint64_t k5 = b.addKnob(808.0f, 86.0f, 86.0f, 94.0f, "SEM MORPH", flt, "morph", 0.0f, 1.0f, 0.25f);
        const uint64_t k6 = b.addKnob(408.0f, 198.0f, 86.0f, 94.0f, "SHIM MIX", shim, "mix", 0.0f, 1.0f, 0.42f);
        const uint64_t k7 = b.addKnob(508.0f, 198.0f, 86.0f, 94.0f, "SHIM SIZE", shim, "size", 0.1f, 1.0f, 0.78f);
        const uint64_t k8 = b.addKnob(608.0f, 198.0f, 86.0f, 94.0f, "OUTPUT", out, "gain", 0.0f, 1.5f, 0.90f);
        b.addSpectrum(710.0f, 198.0f, 236.0f, 94.0f, "BRUSH SPECTRUM");

        b.addSectionPlate(18.0f, 336.0f, 944.0f, 212.0f, "SCOPE & KEYBOARD");
        b.addScope(34.0f, 366.0f, 780.0f, 80.0f, tap, "CANVAS WAVEFORM");
        b.addLevelMeter(826.0f, 366.0f, 120.0f, 80.0f, "OUT");
        b.addKeyboard(34.0f, 454.0f, 912.0f, 82.0f);

        b.generateFourBalancedStates({k1, k2, k3, k4, k5, k6, k7, k8});
        return true;
    }

    if (id == "world_runner_3d") {
        ShowcasePanelBuilder b(doc, reg);
        b.configureDocument(
            "plugit_6e_world_3d", "World Runner 3D", "Creative & Worlds", "Spatial 3D Game Audio World",
            "WorldRunner3D", "WR3D", true, true, false, false,
            SceneSkinPreset::ObsidianCyan, "cyber_hex_mesh", 0xff09111au, 0xff34d399u, 980.0f, 560.0f);

        const uint64_t view = b.addNode("scene3d.view", 40.0f, 80.0f);
        const uint64_t root = b.addNode("scene.root", 40.0f, 150.0f);
        const uint64_t sky = b.addNode("scene3d.sky", 40.0f, 220.0f);
        const uint64_t phys = b.addNode("scene3d.physics", 40.0f, 360.0f);
        const uint64_t world = b.addNode("scene3d.world", 260.0f, 160.0f);
        const uint64_t player = b.addNode("scene3d.character", 480.0f, 160.0f);
        const uint64_t snd = b.addNode("scene3d.sound", 480.0f, 320.0f);
        const uint64_t listener = b.addNode("scene3d.listener", 700.0f, 160.0f);
        const uint64_t midiIn = b.addNode("core.midi_in", 40.0f, 340.0f);
        const uint64_t noteCv = b.addNode("midi.note_to_cv", 150.0f, 340.0f);
        const uint64_t pad = b.addNode("osc.supersaw", 260.0f, 340.0f);
        const uint64_t ambMix = b.addNode("util.mixer4", 600.0f, 340.0f);
        const uint64_t fdn = b.addNode("fx.fdn_reverb", 740.0f, 340.0f);
        const uint64_t tap = b.addNode("util.scope_tap", 920.0f, 240.0f);
        const uint64_t out = b.addNode("core.audio_out", 1120.0f, 240.0f);

        b.setParam(sky, "sunHeight", 0.35f);
        b.setParam(phys, "gravity", -9.8f);
        b.setParam(snd, "binaural", 1.0f);
        b.setParam(ambMix, "ch1", 0.7f);
        b.setParam(ambMix, "ch2", 0.35f);
        b.setParam(fdn, "mix", 0.38f);

        b.wireSignal(core::SignalType::Midi, midiIn, noteCv, false);
        b.wirePort(core::SignalType::CV, noteCv, 0, pad, 0);

        b.wireSignal(core::SignalType::SceneObject, sky, view, false);
        b.wireSignal(core::SignalType::SceneObject, phys, view, false);
        b.wireSignal(core::SignalType::SceneObject, world, view, false);
        b.wireSignal(core::SignalType::SceneObject, player, view, false);
        b.wireSignal(core::SignalType::SceneObject, listener, view, false);
        b.wirePort(core::SignalType::SceneObject, snd, 2, view, 0);
        b.wirePort(core::SignalType::SceneObject, view, 0, root, 4);
        b.wireSignal(core::SignalType::Audio, pad, snd, true);
        b.wirePort(core::SignalType::Audio, snd, 0, ambMix, 0);
        b.wirePort(core::SignalType::Audio, pad, 0, ambMix, 1);
        b.wireSignal(core::SignalType::Audio, ambMix, fdn, true);
        b.wireSignal(core::SignalType::Audio, fdn, tap, true);
        b.wireSignal(core::SignalType::Audio, tap, out, true);

        b.addPresetManager(18.0f, 10.0f, 250.0f, 32.0f);
        b.addDiceButton(276.0f, 10.0f, 76.0f, 32.0f);
        b.addStatesAndMorpher(360.0f, 10.0f, 340.0f, 32.0f, true);
        b.addLabel(712.0f, 12.0f, 248.0f, 28.0f, "WORLD RUNNER  //  3D BINAURAL", 13.0f);

        b.addSectionPlate(18.0f, 52.0f, 464.0f, 260.0f, "WORLD PHYSICS & SKY");
        const uint64_t k1 = b.addKnob(34.0f, 84.0f, 88.0f, 96.0f, "SUN HEIGHT", sky, "sunHeight", -1.0f, 1.0f, 0.35f);
        const uint64_t k2 = b.addKnob(138.0f, 84.0f, 88.0f, 96.0f, "SUN TURN", sky, "sunTurn", 0.0f, 1.0f, 0.25f);
        const uint64_t k3 = b.addKnob(242.0f, 84.0f, 88.0f, 96.0f, "GRAVITY", phys, "gravity", -20.0f, -1.0f, -9.8f);
        const uint64_t k4 = b.addKnob(346.0f, 84.0f, 88.0f, 96.0f, "SPEED", player, "speed", 1.0f, 20.0f, 7.5f);
        b.addKnob(34.0f, 198.0f, 88.0f, 96.0f, "BLOOM", view, "bloom", 0.0f, 2.0f, 0.65f);
        b.addKnob(138.0f, 198.0f, 88.0f, 96.0f, "GTAO", view, "gtao", 0.0f, 1.0f, 0.55f);
        b.addKnob(242.0f, 198.0f, 88.0f, 96.0f, "DOPPLER", snd, "doppler", 0.0f, 1.0f, 0.6f);
        b.addKnob(346.0f, 198.0f, 88.0f, 96.0f, "REVERB", fdn, "mix", 0.0f, 1.0f, 0.38f);

        b.addSectionPlate(496.0f, 52.0f, 466.0f, 260.0f, "3D SOUND STAGE & AMBIENT SYNTH");
        const uint64_t k5 = b.addKnob(512.0f, 84.0f, 88.0f, 96.0f, "DETUNE", pad, "detune", 0.0f, 1.0f, 0.3f);
        const uint64_t k6 = b.addKnob(616.0f, 84.0f, 88.0f, 96.0f, "SPREAD", pad, "spread", 0.0f, 1.0f, 0.8f);
        const uint64_t k7 = b.addKnob(720.0f, 84.0f, 88.0f, 96.0f, "SPACE", fdn, "size", 0.1f, 1.0f, 0.82f);
        const uint64_t k8 = b.addKnob(824.0f, 84.0f, 88.0f, 96.0f, "MASTER", out, "gain", 0.0f, 1.5f, 0.90f);
        b.addXyPad(512.0f, 198.0f, 300.0f, 96.0f, "3D SOURCE X/Z", snd, "posX", snd, "posZ");
        b.addLevelMeter(824.0f, 198.0f, 122.0f, 96.0f, "3D OUT");

        b.addSectionPlate(18.0f, 326.0f, 944.0f, 222.0f, "SPATIAL SPECTRUM & KEYBOARD");
        b.addSpectrum(34.0f, 356.0f, 460.0f, 84.0f, "BINAURAL SPECTRUM");
        b.addScope(506.0f, 356.0f, 440.0f, 84.0f, tap, "WORLD SOUNDFIELD");
        b.addKeyboard(34.0f, 448.0f, 912.0f, 86.0f);

        b.generateFourBalancedStates({k1, k2, k3, k4, k5, k6, k7, k8});
        return true;
    }

    if (id == "pixel_quest_2d") {
        ShowcasePanelBuilder b(doc, reg);
        b.configureDocument(
            "plugit_6e_pixel_quest", "Pixel Quest 2D", "Creative & Worlds", "2D Chiptune Platformer World",
            "PixelQuest2D", "PXQ2", true, true, false, false,
            SceneSkinPreset::ObsidianCyan, "analog_grid_pulse", 0xff101426u, 0xfffbbf24u, 980.0f, 560.0f);

        const uint64_t midiIn = b.addNode("core.midi_in", 40.0f, 120.0f);
        const uint64_t noteCv = b.addNode("midi.note_to_cv", 130.0f, 120.0f);
        const uint64_t w2d = b.addNode("scene2d.world", 40.0f, 280.0f);
        const uint64_t bg = b.addNode("scene2d.background", 40.0f, 420.0f);
        const uint64_t hero = b.addNode("scene2d.character", 240.0f, 280.0f);
        const uint64_t osc = b.addNode("osc.pwm_dual", 260.0f, 120.0f);
        const uint64_t env = b.addNode("mod.adsr", 260.0f, 200.0f);
        const uint64_t vca = b.addNode("util.gain", 390.0f, 120.0f);
        const uint64_t crush = b.addNode("fx.bitcrusher_pro", 520.0f, 120.0f);
        const uint64_t delay = b.addNode("fx.ping_pong_delay", 690.0f, 120.0f);
        const uint64_t tap = b.addNode("util.scope_tap", 870.0f, 120.0f);
        const uint64_t out = b.addNode("core.audio_out", 1060.0f, 120.0f);

        b.setParam(osc, "pw", 0.25f);
        b.setParam(vca, "gain", 0.0f);
        b.setParam(crush, "bits", 8.0f);
        b.setParam(crush, "mix", 0.35f);
        b.setParam(delay, "timeMs", 160.0f);
        b.setParam(delay, "mix", 0.25f);

        b.wireSignal(core::SignalType::SceneObject, bg, w2d, false);
        b.wireSignal(core::SignalType::SceneObject, hero, w2d, false);
        b.wireSignal(core::SignalType::Midi, midiIn, noteCv, false);
        b.wirePort(core::SignalType::CV, noteCv, 0, osc, 0);
        b.wirePort(core::SignalType::CV, noteCv, 2, env, 0);
        b.wirePort(core::SignalType::Audio, osc, 0, vca, 0);
        b.wirePort(core::SignalType::CV, env, 0, vca, 1);
        b.wireSignal(core::SignalType::Audio, vca, crush, true);
        b.wireSignal(core::SignalType::Audio, crush, delay, true);
        b.wireSignal(core::SignalType::Audio, delay, tap, true);
        b.wireSignal(core::SignalType::Audio, tap, out, true);

        b.addPresetManager(18.0f, 10.0f, 250.0f, 32.0f);
        b.addDiceButton(276.0f, 10.0f, 76.0f, 32.0f);
        b.addStatesAndMorpher(360.0f, 10.0f, 340.0f, 32.0f, true);
        b.addLabel(712.0f, 12.0f, 248.0f, 28.0f, "PIXEL QUEST  //  2D CHIPTUNE", 13.0f);

        b.addSectionPlate(18.0f, 52.0f, 464.0f, 260.0f, "2D WORLD & HERO ENGINE");
        const uint64_t k1 = b.addKnob(34.0f, 84.0f, 88.0f, 96.0f, "GRAVITY", w2d, "gravity", 1.0f, 30.0f, 9.8f);
        const uint64_t k2 = b.addKnob(138.0f, 84.0f, 88.0f, 96.0f, "HERO SPD", hero, "speed", 1.0f, 20.0f, 6.0f);
        const uint64_t k3 = b.addKnob(242.0f, 84.0f, 88.0f, 96.0f, "JUMP", hero, "jump", 1.0f, 20.0f, 8.0f);
        const uint64_t k4 = b.addKnob(346.0f, 84.0f, 88.0f, 96.0f, "SCROLL", bg, "scroll", 0.0f, 5.0f, 1.0f);
        const uint64_t k5 = b.addKnob(34.0f, 198.0f, 88.0f, 96.0f, "PULSE W", osc, "pw", 0.05f, 0.95f, 0.25f);
        const uint64_t k6 = b.addKnob(138.0f, 198.0f, 88.0f, 96.0f, "DETUNE", osc, "detuneCents", 0.0f, 50.0f, 10.0f);
        const uint64_t k7 = b.addKnob(242.0f, 198.0f, 88.0f, 96.0f, "BIT DEPTH", crush, "bits", 2.0f, 16.0f, 8.0f);
        const uint64_t k8 = b.addKnob(346.0f, 198.0f, 88.0f, 96.0f, "CHIP ECHO", delay, "mix", 0.0f, 1.0f, 0.25f);

        b.addSectionPlate(496.0f, 52.0f, 466.0f, 260.0f, "8-BIT WAVEFORM & OUTPUT");
        b.addSpectrum(512.0f, 84.0f, 300.0f, 110.0f, "PULSE HARMONICS");
        b.addLevelMeter(824.0f, 84.0f, 122.0f, 110.0f, "CHIP OUT");
        b.addScope(512.0f, 204.0f, 434.0f, 94.0f, tap, "8-BIT SQUARE WAVE");

        b.addSectionPlate(18.0f, 326.0f, 944.0f, 222.0f, "ARCADE PERFORMANCE KEYBOARD");
        b.addKeyboard(34.0f, 356.0f, 912.0f, 178.0f);

        b.generateFourBalancedStates({k1, k2, k3, k4, k5, k6, k7, k8});
        return true;
    }

    return false;
}

} // namespace plugit::model::detail
