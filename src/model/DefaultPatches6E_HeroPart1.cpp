#include "plugit/model/ShowcasePanelBuilder.h"
#include "plugit/model/LookLibraryStore.h"

namespace plugit::model::detail {

namespace {

void wireSimplePolySub(
    PatchDocument& doc,
    const nodes::NodeRegistry& reg,
    uint64_t polyId,
    std::string_view oscType,
    std::string_view fltType,
    float cutoffHz,
    float res,
    float attack,
    float decay,
    float sustain,
    float release,
    uint64_t& outOsc,
    uint64_t& outFlt,
    uint64_t& outEnv)
{
    auto* polyNode = doc.findNode(polyId);
    if (!polyNode || !polyNode->subgraph)
        return;
    auto& sg = *polyNode->subgraph;
    sg.clear(false);
    const uint64_t vInfo = sg.addNode(reg, "poly.voice_info", 40.0f, 150.0f, false);
    const uint64_t osc = sg.addNode(reg, std::string(oscType), 250.0f, 90.0f, false);
    const uint64_t env = sg.addNode(reg, "mod.adsr", 250.0f, 320.0f, false);
    const uint64_t flt = sg.addNode(reg, std::string(fltType), 480.0f, 120.0f, false);
    const uint64_t vca = sg.addNode(reg, "util.gain", 690.0f, 150.0f, false);
    const uint64_t pOut = sg.addNode(reg, "poly.audio_out", 900.0f, 150.0f, false);

    sg.setNodeParam(env, "attack", attack, false);
    sg.setNodeParam(env, "decay", decay, false);
    sg.setNodeParam(env, "sustain", sustain, false);
    sg.setNodeParam(env, "release", release, false);
    sg.setNodeParam(flt, "cutoffHz", cutoffHz, false);
    sg.setNodeParam(flt, "resonance", res, false);
    sg.setNodeParam(vca, "gain", 0.0f, false);

    sg.addCable(core::SignalType::CV, vInfo, 0, osc, 0, false);
    sg.addCable(core::SignalType::CV, vInfo, 2, env, 0, false);
    sg.addCable(core::SignalType::Audio, osc, 0, flt, 0, false);
    sg.addCable(core::SignalType::CV, env, 0, flt, 1, false);
    sg.addCable(core::SignalType::Audio, flt, 0, vca, 0, false);
    sg.addCable(core::SignalType::CV, env, 0, vca, 1, false);
    sg.addCable(core::SignalType::Audio, vca, 0, pOut, 0, false);
    sg.addCable(core::SignalType::Audio, vca, 0, pOut, 1, false);

    outOsc = osc;
    outFlt = flt;
    outEnv = env;
}

} // namespace

bool loadHeroShowcasePart1(PatchDocument& doc, const std::string& id, const nodes::NodeRegistry& reg)
{
    if (id == "rhythm_808") {
        ShowcasePanelBuilder b(doc, reg);
        b.configureDocument(
            "plugit_6e_rhythm_808", "Rhythm 808", "Drum Machines", "Analog Percussion Workstation",
            "Rhythm808", "R808", true, true, false, false,
            SceneSkinPreset::Rhythm808Analog, "analog_grid_pulse", 0xff191614u, 0xfff97316u, 980.0f, 560.0f);
        doc.scene().hasWoodCheeks = true;
        doc.scene().uppercaseLabels = true;
        doc.scene().meterStyle = "needle_vu";

        const uint64_t midiIn = b.addNode("core.midi_in", 40.0f, 120.0f);
        const uint64_t noteCv = b.addNode("midi.note_to_cv", 160.0f, 220.0f);
        const uint64_t clk = b.addNode("seq.master_clock", 40.0f, 30.0f);
        const uint64_t seq = b.addNode("seq.drum_grid8", 220.0f, 60.0f);
        const uint64_t kickDiv = b.addNode("seq.clock_divider_pro", 220.0f, 160.0f);
        const uint64_t snareDiv = b.addNode("seq.clock_divider_pro", 220.0f, 250.0f);
        const uint64_t hatDiv = b.addNode("seq.clock_divider_pro", 220.0f, 340.0f);
        const uint64_t kick = b.addNode("inst.drum_kick", 450.0f, 40.0f);
        const uint64_t snare = b.addNode("inst.drum_snare", 450.0f, 170.0f);
        const uint64_t hat = b.addNode("inst.drum_hihat", 450.0f, 300.0f);
        const uint64_t mix = b.addNode("util.mixer4", 680.0f, 140.0f);
        const uint64_t sat = b.addNode("fx.tape_sat", 860.0f, 140.0f);
        const uint64_t comp = b.addNode("fx.compressor", 1040.0f, 140.0f);
        const uint64_t tap = b.addNode("util.scope_tap", 1220.0f, 140.0f);
        const uint64_t out = b.addNode("core.audio_out", 1400.0f, 140.0f);

        b.setParam(clk, "bpmOrRatio", 122.0f);
        b.setParam(seq, "rateDiv", 4.0f);
        b.setParam(seq, "steps", 16.0f);
        b.setParam(kickDiv, "multOrSwing", 4.0f);
        b.setParam(snareDiv, "multOrSwing", 8.0f);
        b.setParam(hatDiv, "multOrSwing", 2.0f);
        b.setParam(kick, "tuneHz", 48.0f);
        b.setParam(kick, "decayMs", 420.0f);
        b.setParam(kick, "tone", 0.52f);
        b.setParam(snare, "tuneHz", 190.0f);
        b.setParam(snare, "decayMs", 240.0f);
        b.setParam(snare, "tone", 0.68f);
        b.setParam(hat, "tuneHz", 6800.0f);
        b.setParam(hat, "decayMs", 95.0f);
        b.setParam(hat, "tone", 0.72f);
        b.setParam(sat, "drive", 2.4f);
        b.setParam(sat, "mix", 0.45f);
        b.setParam(comp, "threshDb", -14.0f);
        b.setParam(comp, "ratio", 4.0f);
        b.setParam(out, "gain", 0.90f);

        b.wireSignal(core::SignalType::Midi, midiIn, noteCv, false);
        b.wirePort(core::SignalType::CV, clk, 0, seq, 0);
        b.wirePort(core::SignalType::CV, clk, 0, kickDiv, 0);
        b.wirePort(core::SignalType::CV, clk, 0, snareDiv, 0);
        b.wirePort(core::SignalType::CV, clk, 0, hatDiv, 0);
        b.wirePort(core::SignalType::CV, kickDiv, 0, kick, 0);
        b.wirePort(core::SignalType::CV, snareDiv, 0, snare, 0);
        b.wirePort(core::SignalType::CV, hatDiv, 0, hat, 0);
        b.wirePort(core::SignalType::CV, seq, 1, hat, 0);
        b.wirePort(core::SignalType::CV, noteCv, 2, kick, 0);
        b.wirePort(core::SignalType::Audio, kick, 0, mix, 0);
        b.wirePort(core::SignalType::Audio, snare, 0, mix, 1);
        b.wirePort(core::SignalType::Audio, hat, 0, mix, 2);
        b.wireSignal(core::SignalType::Audio, mix, sat, true);
        b.wireSignal(core::SignalType::Audio, sat, comp, true);
        b.wireSignal(core::SignalType::Audio, comp, tap, true);
        b.wireSignal(core::SignalType::Audio, tap, out, true);

        b.addPresetManager(18.0f, 10.0f, 250.0f, 32.0f);
        b.addDiceButton(276.0f, 10.0f, 76.0f, 32.0f, "Randomize 808 Kit");
        b.addStatesAndMorpher(360.0f, 10.0f, 340.0f, 32.0f, true);
        b.addLabel(712.0f, 12.0f, 248.0f, 28.0f, "RHYTHM 808  //  ANALOG PERC", 13.0f);

        b.addSectionPlate(18.0f, 52.0f, 304.0f, 232.0f, "BASS DRUM");
        const uint64_t k1 = b.addKnob(30.0f, 84.0f, 84.0f, 90.0f, "TUNE", kick, "tuneHz", 30.0f, 120.0f, 48.0f, 1.0f, "Hz");
        const uint64_t k2 = b.addKnob(126.0f, 84.0f, 84.0f, 90.0f, "DECAY", kick, "decayMs", 40.0f, 1200.0f, 420.0f, 0.7f, "ms");
        const uint64_t k3 = b.addKnob(222.0f, 84.0f, 84.0f, 90.0f, "SNAP", kick, "tone", 0.0f, 1.0f, 0.52f);
        const uint64_t k4 = b.addSlider(30.0f, 186.0f, 276.0f, 84.0f, false, "KICK LEVEL", mix, "ch1", 0.0f, 1.5f, 1.0f);

        b.addSectionPlate(336.0f, 52.0f, 304.0f, 232.0f, "SNARE & HATS");
        const uint64_t k5 = b.addKnob(348.0f, 84.0f, 84.0f, 90.0f, "SN TONE", snare, "tone", 0.0f, 1.0f, 0.68f);
        const uint64_t k6 = b.addKnob(444.0f, 84.0f, 84.0f, 90.0f, "SN DECAY", snare, "decayMs", 30.0f, 800.0f, 240.0f, 0.7f, "ms");
        const uint64_t k7 = b.addKnob(540.0f, 84.0f, 84.0f, 90.0f, "HH DECAY", hat, "decayMs", 15.0f, 600.0f, 95.0f, 0.7f, "ms");
        b.addKnob(348.0f, 184.0f, 84.0f, 90.0f, "HH TONE", hat, "tone", 0.0f, 1.0f, 0.72f);
        b.addKnob(444.0f, 184.0f, 84.0f, 90.0f, "SN LVL", mix, "ch2", 0.0f, 1.5f, 0.85f);
        b.addKnob(540.0f, 184.0f, 84.0f, 90.0f, "HH LVL", mix, "ch3", 0.0f, 1.5f, 0.78f);

        b.addSectionPlate(654.0f, 52.0f, 308.0f, 232.0f, "ANALOG BUS & DRIVE");
        const uint64_t k8 = b.addKnob(668.0f, 84.0f, 84.0f, 90.0f, "TAPE DRV", sat, "drive", 1.0f, 8.0f, 2.4f);
        b.addKnob(764.0f, 84.0f, 84.0f, 90.0f, "THRESH", comp, "threshDb", -36.0f, 0.0f, -14.0f, 1.0f, "dB");
        b.addKnob(860.0f, 84.0f, 84.0f, 90.0f, "MASTER", out, "gain", 0.0f, 1.5f, 0.90f);
        b.addLevelMeter(668.0f, 184.0f, 276.0f, 88.0f, "808 MASTER VU");

        b.addSectionPlate(18.0f, 296.0f, 944.0f, 250.0f, "GROOVE CLOCK, SPECTRUM & PADS");
        b.addKnob(32.0f, 326.0f, 84.0f, 90.0f, "STEPS", seq, "steps", 4.0f, 16.0f, 16.0f);
        b.addKnob(128.0f, 326.0f, 84.0f, 90.0f, "SWING", seq, "probOrSwing", 0.0f, 1.0f, 0.25f);
        b.addScope(226.0f, 324.0f, 340.0f, 96.0f, tap, "808 TRANSIENT SCOPE");
        b.addSpectrum(578.0f, 324.0f, 370.0f, 96.0f, "SUB & HARMONIC SPECTRUM");
        b.addKeyboard(32.0f, 430.0f, 916.0f, 104.0f);

        b.generateFourBalancedStates({k1, k2, k3, k4, k5, k6, k7, k8});
        return true;
    }

    if (id == "nacre_reverb") {
        ShowcasePanelBuilder b(doc, reg);
        b.configureDocument(
            "plugit_6e_nacre_reverb", "Nacre Reverb", "Reverb & Space", "Pearlescent Shimmer Space",
            "NacreReverb", "NACR", false, false, false, false,
            SceneSkinPreset::NacrePearl, "nacre_pearl_waves", 0xffd5e0ebu, 0xff0284c7u, 980.0f, 560.0f);

        const uint64_t in = b.addNode("core.audio_in", 40.0f, 140.0f);
        const uint64_t eq = b.addNode("flt.tilt_eq", 220.0f, 140.0f);
        const uint64_t shim = b.addNode("fx.shimmer_fdn", 420.0f, 140.0f);
        const uint64_t plate = b.addNode("fx.plate_reverb", 620.0f, 140.0f);
        const uint64_t wid = b.addNode("flt.stereo_width", 820.0f, 140.0f);
        const uint64_t ana = b.addNode("ana.spectrum_fft", 1010.0f, 140.0f);
        const uint64_t tap = b.addNode("util.scope_tap", 1200.0f, 140.0f);
        const uint64_t out = b.addNode("core.audio_out", 1390.0f, 140.0f);

        b.setParam(shim, "size", 0.84f);
        b.setParam(shim, "decay", 0.78f);
        b.setParam(shim, "damp", 0.35f);
        b.setParam(shim, "modDepth", 0.48f);
        b.setParam(shim, "mix", 0.56f);
        b.setParam(plate, "size", 0.65f);
        b.setParam(plate, "decay", 0.62f);
        b.setParam(plate, "mix", 0.38f);
        b.setParam(wid, "width", 1.35f);

        b.wireSignal(core::SignalType::Audio, in, eq, true);
        b.wireSignal(core::SignalType::Audio, eq, shim, true);
        b.wireSignal(core::SignalType::Audio, shim, plate, true);
        b.wireSignal(core::SignalType::Audio, plate, wid, true);
        b.wireSignal(core::SignalType::Audio, wid, ana, true);
        b.wireSignal(core::SignalType::Audio, ana, tap, true);
        b.wireSignal(core::SignalType::Audio, tap, out, true);

        b.addPresetManager(18.0f, 10.0f, 250.0f, 32.0f);
        b.addDiceButton(276.0f, 10.0f, 76.0f, 32.0f);
        b.addStatesAndMorpher(360.0f, 10.0f, 340.0f, 32.0f, true);
        b.addLabel(712.0f, 12.0f, 248.0f, 28.0f, "NACRE  //  PEARL SHIMMER SPACE", 13.0f);

        b.addSectionPlate(18.0f, 52.0f, 380.0f, 260.0f, "PEARL TANK MACRO ORB");
        b.addShaderOrb(36.0f, 84.0f, 344.0f, 214.0f, "SPACE x BLOOM", shim, "size", shim, "decay");

        b.addSectionPlate(412.0f, 52.0f, 550.0f, 260.0f, "DIFFUSION, SHIMMER & COLOR");
        const uint64_t k1 = b.addKnob(428.0f, 86.0f, 88.0f, 96.0f, "SHIM MIX", shim, "mix", 0.0f, 1.0f, 0.56f);
        const uint64_t k2 = b.addKnob(532.0f, 86.0f, 88.0f, 96.0f, "MODULATION", shim, "modDepth", 0.0f, 1.0f, 0.48f);
        const uint64_t k3 = b.addKnob(636.0f, 86.0f, 88.0f, 96.0f, "DAMPING", shim, "damp", 0.0f, 1.0f, 0.35f);
        const uint64_t k4 = b.addKnob(740.0f, 86.0f, 88.0f, 96.0f, "PLATE SIZE", plate, "size", 0.1f, 1.0f, 0.65f);
        const uint64_t k5 = b.addKnob(844.0f, 86.0f, 88.0f, 96.0f, "PLATE MIX", plate, "mix", 0.0f, 1.0f, 0.38f);
        const uint64_t k6 = b.addKnob(428.0f, 198.0f, 88.0f, 96.0f, "TILT TONE", eq, "tiltDb", -12.0f, 12.0f, 1.2f, 1.0f, "dB");
        const uint64_t k7 = b.addKnob(532.0f, 198.0f, 88.0f, 96.0f, "WIDTH", wid, "width", 0.0f, 2.0f, 1.35f);
        const uint64_t k8 = b.addKnob(636.0f, 198.0f, 88.0f, 96.0f, "OUTPUT", out, "gain", 0.0f, 1.5f, 0.92f);
        b.addLevelMeter(740.0f, 198.0f, 206.0f, 96.0f, "PEARL OUTPUT");

        b.addSectionPlate(18.0f, 326.0f, 944.0f, 220.0f, "REVERB TAIL ANALYZER");
        b.addSpectrum(34.0f, 356.0f, 540.0f, 176.0f, "IR & SHIMMER SPECTRUM");
        b.addScope(588.0f, 356.0f, 358.0f, 176.0f, tap, "TAIL ENVELOPE SCOPE");

        b.generateFourBalancedStates({k1, k2, k3, k4, k5, k6, k7, k8});
        return true;
    }

    if (id == "radio_ambient") {
        ShowcasePanelBuilder b(doc, reg);
        b.configureDocument(
            "plugit_6e_radio_ambient", "Radio Ambient", "Ambient Instruments", "Shortwave Drift & Lo-Fi Engine",
            "RadioAmbient", "RDIO", true, true, false, false,
            SceneSkinPreset::RadioDeepNavy, "radio_cosmos", 0xff0a1220u, 0xff38bdf8u, 980.0f, 560.0f);
        {
            LookPackEntry e;
            e.id = "radio_cockpit";
            e.lookJson = LookLibraryStore::makeFactoryLookJson("radio_cockpit");
            LookLibraryStore::applyLookEntryToDocument(doc, e, false);
            doc.scene().dockColor = 0xffe2ebf3u;
        }

        const uint64_t midiIn = b.addNode("core.midi_in", 40.0f, 140.0f);
        const uint64_t noteCv = b.addNode("midi.note_to_cv", 130.0f, 240.0f);
        const uint64_t polyId = b.addNode("core.poly_container", 220.0f, 140.0f);
        const uint64_t noise = b.addNode("osc.noise", 220.0f, 310.0f);
        const uint64_t noiseEnv = b.addNode("mod.adsr", 220.0f, 390.0f);
        const uint64_t noiseVca = b.addNode("util.gain", 330.0f, 310.0f);
        const uint64_t mix = b.addNode("util.mixer4", 440.0f, 160.0f);
        const uint64_t dmg = b.addNode("fx.tape_damage", 630.0f, 160.0f);
        const uint64_t echo = b.addNode("fx.tape_echo", 820.0f, 160.0f);
        const uint64_t fdn = b.addNode("fx.fdn_reverb", 1010.0f, 160.0f);
        const uint64_t tap = b.addNode("util.scope_tap", 1200.0f, 160.0f);
        const uint64_t out = b.addNode("core.audio_out", 1390.0f, 160.0f);

        uint64_t pOsc = 0, pFlt = 0, pEnv = 0;
        wireSimplePolySub(doc, reg, polyId, "osc.wavetable", "flt.sallen_key", 1600.0f, 0.25f, 0.45f, 0.8f, 0.72f, 1.4f, pOsc, pFlt, pEnv);
        b.setParam(noise, "color", 1.0f);
        b.setParam(noise, "level", 0.08f);
        b.setParam(noiseVca, "gain", 0.0f);
        b.setParam(mix, "ch1", 1.0f);
        b.setParam(mix, "ch2", 0.22f);
        b.setParam(dmg, "wow", 0.36f);
        b.setParam(dmg, "hiss", 0.22f);
        b.setParam(dmg, "damage", 0.28f);
        b.setParam(echo, "timeMs", 380.0f);
        b.setParam(echo, "feedback", 0.46f);
        b.setParam(echo, "mix", 0.35f);
        b.setParam(fdn, "size", 0.86f);
        b.setParam(fdn, "mix", 0.44f);

        b.wireSignal(core::SignalType::Midi, midiIn, polyId, false);
        b.wireSignal(core::SignalType::Midi, midiIn, noteCv, false);
        b.wirePort(core::SignalType::CV, noteCv, 2, noiseEnv, 0);
        b.wirePort(core::SignalType::Audio, noise, 0, noiseVca, 0);
        b.wirePort(core::SignalType::CV, noiseEnv, 0, noiseVca, 1);
        b.wirePort(core::SignalType::Audio, polyId, 0, mix, 0);
        b.wirePort(core::SignalType::Audio, noiseVca, 0, mix, 1);
        b.wireSignal(core::SignalType::Audio, mix, dmg, true);
        b.wireSignal(core::SignalType::Audio, dmg, echo, true);
        b.wireSignal(core::SignalType::Audio, echo, fdn, true);
        b.wireSignal(core::SignalType::Audio, fdn, tap, true);
        b.wireSignal(core::SignalType::Audio, tap, out, true);

        // Left Cockpit Dock Controls (contrasting light console sidebar)
        const uint64_t lblDock = b.addLabel(16.0f, 12.0f, 182.0f, 26.0f, "RADIO // 104.7 MHz", 12.5f);
        if (auto* w = doc.scene().findWidget(lblDock)) w->textColor = 0xff0f172au;
        const uint64_t t1 = b.addToggle(16.0f, 48.0f, 182.0f, 34.0f, "CARRIER HOLD", noise, "color");
        const uint64_t k3 = b.addKnob(16.0f, 94.0f, 86.0f, 94.0f, "STATIC", noise, "level", 0.0f, 0.4f, 0.08f);
        const uint64_t k4 = b.addKnob(110.0f, 94.0f, 86.0f, 94.0f, "WOW DRIFT", dmg, "wow", 0.0f, 1.0f, 0.36f);
        const uint64_t sl1 = b.addSlider(16.0f, 200.0f, 180.0f, 62.0f, false, "NOISE FLOOR", dmg, "hiss", 0.0f, 1.0f, 0.22f);
        const uint64_t sl2 = b.addSlider(16.0f, 272.0f, 180.0f, 62.0f, false, "RECEPTION", dmg, "damage", 0.0f, 1.0f, 0.28f);
        const uint64_t mse = b.addMseEditor(16.0f, 346.0f, 180.0f, 102.0f, pEnv, "AMP ENVELOPE");
        const uint64_t mtr = b.addLevelMeter(16.0f, 458.0f, 180.0f, 88.0f, "OUT");
        for (uint64_t dwId : {t1, k3, k4, sl1, sl2, mse, mtr}) {
            if (auto* dw = doc.scene().findWidget(dwId)) {
                dw->textColor = 0xff0f172au;
                dw->bgColor = 0xffcbd8e6u;
            }
        }

        // Right Main Broadcast Deck
        b.addPresetManager(228.0f, 10.0f, 240.0f, 30.0f);
        b.addDiceButton(476.0f, 10.0f, 68.0f, 30.0f);
        b.addStatesAndMorpher(552.0f, 10.0f, 310.0f, 30.0f, true);
        b.addLabel(870.0f, 10.0f, 94.0f, 30.0f, "ON AIR", 12.0f);

        {
            SceneWidgetModel cs;
            cs.id = doc.allocateId();
            cs.kind = SceneWidgetKind::ChordStrip;
            cs.label = "HARMONY";
            cs.itemsList = "Cmaj9|Am9|Fmaj9|Dm7|G6/9|Em7|C6|Fmaj9";
            cs.x = 228.0f; cs.y = 50.0f; cs.w = 736.0f; cs.h = 52.0f;
            cs.accentColor = 0xff38bdf8u;
            cs.bgColor = 0xff0d1828u;
            doc.addSceneWidget(std::move(cs), false);
        }
        {
            SceneWidgetModel sg1;
            sg1.id = doc.allocateId();
            sg1.kind = SceneWidgetKind::StepLaneGrid;
            sg1.label = "SOFT KEYS LANE";
            sg1.itemsList = "10110101101011011100101010110100";
            sg1.x = 228.0f; sg1.y = 110.0f; sg1.w = 736.0f; sg1.h = 36.0f;
            sg1.accentColor = 0xff38bdf8u;
            sg1.bgColor = 0xff0d1828u;
            doc.addSceneWidget(std::move(sg1), false);
        }
        {
            SceneWidgetModel sg2;
            sg2.id = doc.allocateId();
            sg2.kind = SceneWidgetKind::StepLaneGrid;
            sg2.label = "BELLS LANE";
            sg2.itemsList = "01001010010100101010010101001011";
            sg2.x = 228.0f; sg2.y = 152.0f; sg2.w = 736.0f; sg2.h = 36.0f;
            sg2.accentColor = 0xff38bdf8u;
            sg2.bgColor = 0xff0d1828u;
            doc.addSceneWidget(std::move(sg2), false);
        }

        const uint64_t k1 = b.addKnob(228.0f, 198.0f, 112.0f, 94.0f, "WAVE MORPH", pOsc, "morph", 0.0f, 1.0f, 0.35f);
        const uint64_t k2 = b.addKnob(352.0f, 198.0f, 112.0f, 94.0f, "IF CUTOFF", pFlt, "cutoffHz", 120.0f, 12000.0f, 1600.0f, 0.4f, "Hz");
        const uint64_t k5 = b.addKnob(476.0f, 198.0f, 112.0f, 94.0f, "ECHO TIME", echo, "timeMs", 40.0f, 1000.0f, 380.0f, 0.7f, "ms");
        const uint64_t k6 = b.addKnob(600.0f, 198.0f, 112.0f, 94.0f, "FEEDBACK", echo, "feedback", 0.0f, 0.95f, 0.46f);
        const uint64_t k7 = b.addKnob(724.0f, 198.0f, 112.0f, 94.0f, "SPACE MIX", fdn, "mix", 0.0f, 1.0f, 0.44f);
        const uint64_t k8 = b.addKnob(848.0f, 198.0f, 116.0f, 94.0f, "MASTER", out, "gain", 0.0f, 1.5f, 0.90f);

        b.addSpectrum(228.0f, 304.0f, 360.0f, 140.0f, "SHORTWAVE SPECTRUM");
        b.addScope(600.0f, 304.0f, 364.0f, 140.0f, tap, "MODULATED CARRIER WAVEFORM");
        b.addKeyboard(228.0f, 454.0f, 736.0f, 92.0f);

        b.generateFourBalancedStates({k1, k2, k3, k4, k5, k6, k7, k8});
        return true;
    }

    if (id == "orbits_planetary") {
        ShowcasePanelBuilder b(doc, reg);
        b.configureDocument(
            "plugit_6e_orbits", "Orbits Planetary", "Kinetic Synths", "Gravitational Poly Harmonic Morph",
            "OrbitsSynth", "ORBT", true, true, false, false,
            SceneSkinPreset::ObsidianCyan, "orbits_gravity_rings", 0xff0b101cu, 0xff22d3eeu, 980.0f, 560.0f);

        const uint64_t midiIn = b.addNode("core.midi_in", 40.0f, 140.0f);
        const uint64_t polyId = b.addNode("core.poly_container", 220.0f, 140.0f);
        const uint64_t chaos = b.addNode("mod.chaos_lorenz", 220.0f, 320.0f);
        const uint64_t orbitSem = b.addNode("flt.oberheim_sem", 410.0f, 220.0f);
        const uint64_t phaser = b.addNode("fx.phaser_allpass", 600.0f, 140.0f);
        const uint64_t shimmer = b.addNode("fx.shimmer_reverb", 800.0f, 140.0f);
        const uint64_t tap = b.addNode("util.scope_tap", 1000.0f, 140.0f);
        const uint64_t out = b.addNode("core.audio_out", 1200.0f, 140.0f);

        uint64_t pOsc = 0, pFlt = 0, pEnv = 0;
        wireSimplePolySub(doc, reg, polyId, "osc.fm2", "flt.oberheim_sem", 2800.0f, 0.38f, 0.08f, 0.6f, 0.68f, 0.9f, pOsc, pFlt, pEnv);
        b.setParam(pOsc, "index", 2.2f);
        b.setParam(pOsc, "ratio", 2.0f);
        b.setParam(chaos, "speed", 0.38f);
        b.setParam(orbitSem, "cutoffHz", 4400.0f);
        b.setParam(orbitSem, "resonance", 0.24f);
        b.setParam(phaser, "rateHz", 0.45f);
        b.setParam(phaser, "mix", 0.42f);
        b.setParam(shimmer, "shimmer", 0.48f);
        b.setParam(shimmer, "mix", 0.45f);

        b.wireSignal(core::SignalType::Midi, midiIn, polyId, false);
        b.wirePort(core::SignalType::Audio, polyId, 0, orbitSem, 0);
        b.wirePort(core::SignalType::CV, chaos, 0, orbitSem, 1);
        b.wirePort(core::SignalType::Audio, orbitSem, 0, phaser, 0);
        b.wirePort(core::SignalType::Audio, orbitSem, 0, phaser, 1);
        b.wireSignal(core::SignalType::Audio, phaser, shimmer, true);
        b.wireSignal(core::SignalType::Audio, shimmer, tap, true);
        b.wireSignal(core::SignalType::Audio, tap, out, true);

        b.addPresetManager(18.0f, 10.0f, 250.0f, 32.0f);
        b.addDiceButton(276.0f, 10.0f, 76.0f, 32.0f);
        b.addStatesAndMorpher(360.0f, 10.0f, 340.0f, 32.0f, true);
        b.addLabel(712.0f, 12.0f, 248.0f, 28.0f, "ORBITS  //  PLANETARY GRAVITY", 13.0f);

        b.addSectionPlate(18.0f, 52.0f, 350.0f, 276.0f, "PLANETARY ORBIT VECTOR");
        b.addShaderOrb(34.0f, 84.0f, 318.0f, 228.0f, "FM INDEX x FILTER ORBIT", pOsc, "index", pFlt, "cutoffHz");

        b.addSectionPlate(382.0f, 52.0f, 580.0f, 276.0f, "GRAVITY HARMONICS & PHASER");
        const uint64_t k1 = b.addKnob(398.0f, 86.0f, 86.0f, 94.0f, "FM RATIO", pOsc, "ratio", 0.5f, 8.0f, 2.0f);
        const uint64_t k2 = b.addKnob(498.0f, 86.0f, 86.0f, 94.0f, "FEEDBACK", pOsc, "feedback", 0.0f, 1.0f, 0.25f);
        const uint64_t k3 = b.addKnob(598.0f, 86.0f, 86.0f, 94.0f, "SEM MORPH", pFlt, "morph", 0.0f, 1.0f, 0.35f);
        const uint64_t k4 = b.addKnob(698.0f, 86.0f, 86.0f, 94.0f, "RESONANCE", pFlt, "resonance", 0.0f, 0.95f, 0.38f);
        const uint64_t k5 = b.addKnob(798.0f, 86.0f, 86.0f, 94.0f, "CHAOS SPD", chaos, "speed", 0.05f, 4.0f, 0.38f);
        const uint64_t k6 = b.addKnob(398.0f, 198.0f, 86.0f, 94.0f, "PHASER", phaser, "mix", 0.0f, 1.0f, 0.42f);
        const uint64_t k7 = b.addKnob(498.0f, 198.0f, 86.0f, 94.0f, "SHIMMER", shimmer, "shimmer", 0.0f, 1.0f, 0.48f);
        const uint64_t k8 = b.addKnob(598.0f, 198.0f, 86.0f, 94.0f, "SPACE MIX", shimmer, "mix", 0.0f, 1.0f, 0.45f);
        b.addSpectrum(700.0f, 198.0f, 246.0f, 94.0f, "ORBIT SPECTRUM");

        b.addSectionPlate(18.0f, 340.0f, 944.0f, 206.0f, "ORBIT SCOPE & KEYBOARD");
        b.addScope(34.0f, 370.0f, 440.0f, 80.0f, tap, "ORBIT WAVEFORM");
        b.addMseEditor(486.0f, 370.0f, 340.0f, 80.0f, pEnv, "AMP CONTOUR");
        b.addLevelMeter(838.0f, 370.0f, 108.0f, 80.0f, "OUT");
        b.addKeyboard(34.0f, 456.0f, 912.0f, 78.0f);

        b.generateFourBalancedStates({k1, k2, k3, k4, k5, k6, k7, k8});
        return true;
    }

    return false;
}

} // namespace plugit::model::detail
