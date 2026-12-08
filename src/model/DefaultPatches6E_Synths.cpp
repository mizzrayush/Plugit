#include "plugit/model/ShowcasePanelBuilder.h"
#include <array>

namespace plugit::model::detail {

namespace {

struct SynthRecipe {
    const char* id;
    const char* name;
    const char* desc;
    const char* pluginName;
    const char* code;
    SceneSkinPreset skin;
    const char* shader;
    uint32_t bg;
    uint32_t accent;
    const char* engineType; // poly_sub | direct
    const char* oscOrInst;
    const char* filterOrMod;
    const char* fx1;
    const char* fx2;
    const char* p1; float p1v; const char* l1;
    const char* p2; float p2v; const char* l2;
    const char* p3; float p3v; const char* l3;
    const char* p4; float p4v; const char* l4;
};

constexpr SynthRecipe kSynths[] = {
    {"sub_acid_303", "Acid 303 Diode Bass", "Acid monosynth with diode ladder filter, overdrive & delay", "Acid303", "AC30",
     SceneSkinPreset::Rhythm808Analog, "analog_grid_pulse", 0xff161412u, 0xfff59e0bu,
     "poly_sub", "osc.basic", "flt.diode_ladder", "fx.saturator", "fx.delay",
     "waveform", 2.0f, "WAVE", "cutoffHz", 950.0f, "CUTOFF", "resonance", 0.78f, "ACID RES", "drive", 3.2f, "DRIVE"},
    {"supersaw_trance_lead", "Hyperion Supersaw Stack", "7-voice detuned supersaw through nonlinear ladder, OTT & shimmer", "HyperionSaw", "HYPR",
     SceneSkinPreset::ObsidianCyan, "aurora_nebula", 0xff0b101eu, 0xff22d3eeu,
     "poly_sub", "osc.supersaw", "flt.moog_ladder_nl", "fx.ott_multiband", "fx.shimmer_reverb",
     "detune", 0.42f, "DETUNE", "spread", 0.82f, "SPREAD", "cutoffHz", 3800.0f, "CUTOFF", "mix", 0.36f, "SHIMMER"},
    {"wavetable_prisma", "Prisma Wavetable Morph", "Bandlimited spectral wavetable with Sallen-Key LPF & stereo plate", "PrismaWT", "PRSM",
     SceneSkinPreset::ObsidianCyan, "prism_dispersion", 0xff0d1222u, 0xff818cf8u,
     "poly_sub", "osc.wavetable", "flt.sallen_key", "fx.chorus", "fx.plate_reverb",
     "morph", 0.48f, "WT MORPH", "cutoffHz", 2600.0f, "SK CUTOFF", "resonance", 0.42f, "RES", "mix", 0.34f, "PLATE"},
    {"granular_horizon", "Horizon Granular Keys", "Live granular synth feeding Clouds texture generator & FDN hall", "GranHorizon", "GRHR",
     SceneSkinPreset::RadioDeepNavy, "pluja_rain_streaks", 0xff0c1626u, 0xff38bdf8u,
     "direct", "osc.granular", "flt.svf", "fx.granular_clouds", "fx.fdn_reverb",
     "density", 0.68f, "DENSITY", "position", 0.45f, "POSITION", "sizeSec", 0.16f, "GRAIN", "mix", 0.48f, "CLOUDS"},
    {"sympathetic_karplus_harp", "Sympathetic Karplus Harp", "Thiran-tuned waveguide string with tilt EQ & EMT plate reverb", "KarplusHarp", "KHRP",
     SceneSkinPreset::GlassLight, "nacre_pearl_waves", 0xffe4ecf2u, 0xff0284c7u,
     "direct", "inst.karplus_pro", "flt.tilt_eq", "fx.chorus", "fx.plate_reverb",
     "decay", 0.86f, "DECAY", "damp", 0.32f, "DAMPING", "pickPos", 0.28f, "PLUCK POS", "mix", 0.38f, "PLATE"},
    {"modal_marimba_mallet", "Marimba Modal Mallet", "Resonant bar/plate modal synth with ping-pong delay & hall", "ModalMarimba", "MMRB",
     SceneSkinPreset::Rhythm808Analog, "solstice_warm_brass", 0xff1b1714u, 0xfffbbf24u,
     "direct", "inst.modal_perc", "flt.tilt_eq", "fx.ping_pong_delay", "fx.reverb",
     "hardness", 0.62f, "MALLET", "geometry", 0.38f, "GEOMETRY", "decay", 1.8f, "DECAY", "mix", 0.32f, "DELAY"},
    {"b3_rotary_organ", "B3 Drawbar & Rotary", "Hammond drawbar tonewheel organ with Doppler horn & spring tank", "B3Rotary", "B3RT",
     SceneSkinPreset::Rhythm808Analog, "analog_meter_bloom", 0xff1c1512u, 0xffea580cu,
     "direct", "inst.organ_drawbar", "flt.tilt_eq", "fx.rotary_speaker", "fx.spring_reverb",
     "draw16", 0.85f, "16 FT", "draw8", 0.90f, "8 FT", "speed", 0.62f, "ROTOR SPD", "mix", 0.28f, "SPRING"},
    {"solina_string_choir", "Solina Ensemble Strings", "Vintage ensemble strings swirled through BBD delay & plate space", "SolinaStr", "SLNA",
     SceneSkinPreset::RadioDeepNavy, "radio_horizon_scan", 0xff0e1726u, 0xffa78bfau,
     "direct", "inst.string_ensemble", "flt.tilt_eq", "fx.bbd_delay", "fx.plate_reverb",
     "attackMs", 280.0f, "ATTACK", "detune", 0.45f, "ENSEMBLE", "chorusDepth", 0.65f, "CHO DPTH", "mix", 0.42f, "PLATE"},
    {"analog_brass_poly", "SEM Poly Brass Section", "Analog poly brass paired with Oberheim SEM sweep & tape glue", "AnalogBrass", "ABRS",
     SceneSkinPreset::Rhythm808Analog, "velvet_waveform", 0xff181412u, 0xfff59e0bu,
     "direct", "inst.analog_brass", "flt.oberheim_sem", "fx.tape_sat", "fx.fdn_reverb",
     "brightness", 0.68f, "BRIGHT", "swellMs", 140.0f, "SWELL", "cutoffHz", 3200.0f, "SEM CUT", "mix", 0.30f, "REVERB"},
    {"lorenz_chaos_drone", "Lorenz Chaos Sub Drone", "Phase-distorted drone modulated by Lorenz chaos & Korg35 MS-20", "LorenzDrone", "LRNZ",
     SceneSkinPreset::ObsidianCyan, "quantum_interference", 0xff0a0d18u, 0xffec4899u,
     "poly_sub", "osc.phase_dist", "flt.korg35_ms20", "fx.phaser_allpass", "fx.spectral_blur",
     "distortion", 0.58f, "PD DIST", "cutoffHz", 1400.0f, "MS20 CUT", "resonance", 0.62f, "PEAK", "mix", 0.44f, "BLUR"},
    {"phase_dist_cz_lead", "CZ Phase Distortion Lead", "Crisp phase-distortion lead through 4-pole ladder, chorus & delay", "CzPhaseLead", "CZLD",
     SceneSkinPreset::ObsidianCyan, "cyber_hex_mesh", 0xff0b1220u, 0xff06b6d4u,
     "poly_sub", "osc.phase_dist", "flt.ladder", "fx.chorus", "fx.ping_pong_delay",
     "distortion", 0.72f, "PHASE DIST", "cutoffHz", 4200.0f, "LADDER CUT", "resonance", 0.38f, "RES", "mix", 0.30f, "ECHO"},
    {"chord_memory_poly", "Polychord Pad Machine", "Instant polychord harmonic generator with SVF sweep & shimmer tank", "ChordMemPoly", "CHMP",
     SceneSkinPreset::ObsidianCyan, "voronoi_caustics", 0xff0c1222u, 0xff38bdf8u,
     "direct", "osc.chord", "flt.svf", "fx.chorus", "fx.shimmer_fdn",
     "chordType", 2.0f, "CHORD", "cutoffHz", 2400.0f, "SVF CUT", "resonance", 0.32f, "RES", "mix", 0.46f, "SHIMMER"},
};

} // namespace

void appendSynthEntries(std::vector<FactoryPresetEntry>& out)
{
    for (const auto& s : kSynths)
        out.push_back(FactoryPresetEntry{s.id, s.name, "Synthesizers (6E)", s.desc});
}

bool loadSynthShowcasePreset(PatchDocument& doc, const std::string& id, const nodes::NodeRegistry& reg)
{
    for (const auto& s : kSynths) {
        if (id != s.id) continue;

        ShowcasePanelBuilder b(doc, reg);
        b.configureDocument(
            s.id, s.name, "Synthesizers (6E)", s.desc, s.pluginName, s.code,
            true, true, false, false, s.skin, s.shader, s.bg, s.accent, 980.0f, 560.0f);

        const uint64_t midiIn = b.addNode("core.midi_in", 40.0f, 140.0f);
        uint64_t coreNode = 0;
        uint64_t oscRef = 0;
        uint64_t fltRef = 0;
        uint64_t envRef = 0;
        uint64_t fltOut = 0;

        if (std::string_view(s.engineType) == "poly_sub") {
            coreNode = b.addNode("core.poly_container", 220.0f, 140.0f);
            if (auto* pn = doc.findNode(coreNode); pn && pn->subgraph) {
                auto& sg = *pn->subgraph;
                sg.clear(false);
                const uint64_t v = sg.addNode(reg, "poly.voice_info", 40.0f, 140.0f, false);
                oscRef = sg.addNode(reg, s.oscOrInst, 240.0f, 80.0f, false);
                envRef = sg.addNode(reg, "mod.adsr", 240.0f, 290.0f, false);
                fltRef = sg.addNode(reg, s.filterOrMod, 460.0f, 110.0f, false);
                const uint64_t vca = sg.addNode(reg, "util.gain", 660.0f, 140.0f, false);
                const uint64_t po = sg.addNode(reg, "poly.audio_out", 860.0f, 140.0f, false);
                sg.setNodeParam(vca, "gain", 0.0f, false);
                sg.addCable(core::SignalType::CV, v, 0, oscRef, 0, false);
                sg.addCable(core::SignalType::CV, v, 2, envRef, 0, false);
                sg.addCable(core::SignalType::Audio, oscRef, 0, fltRef, 0, false);
                sg.addCable(core::SignalType::CV, envRef, 0, fltRef, 1, false);
                sg.addCable(core::SignalType::Audio, fltRef, 0, vca, 0, false);
                sg.addCable(core::SignalType::CV, envRef, 0, vca, 1, false);
                sg.addCable(core::SignalType::Audio, vca, 0, po, 0, false);
                sg.addCable(core::SignalType::Audio, vca, 0, po, 1, false);
            }
            b.wireSignal(core::SignalType::Midi, midiIn, coreNode, false);
            fltOut = coreNode;
        } else {
            const uint64_t noteCv = b.addNode("midi.note_to_cv", 130.0f, 140.0f);
            oscRef = b.addNode(s.oscOrInst, 260.0f, 140.0f);
            fltRef = b.addNode(s.filterOrMod, 460.0f, 140.0f);
            b.wireSignal(core::SignalType::Midi, midiIn, noteCv, false);
            b.wirePort(core::SignalType::CV, noteCv, 0, oscRef, 0);
            b.wireSignal(core::SignalType::Audio, oscRef, fltRef, true);
            if (std::string_view(s.oscOrInst).starts_with("inst.")) {
                b.wirePort(core::SignalType::CV, noteCv, 2, oscRef, 1);
                fltOut = fltRef;
            } else {
                envRef = b.addNode("mod.adsr", 260.0f, 260.0f);
                const uint64_t vca = b.addNode("util.gain", 560.0f, 140.0f);
                b.setParam(vca, "gain", 0.0f);
                b.wirePort(core::SignalType::CV, noteCv, 2, envRef, 0);
                b.wirePort(core::SignalType::Audio, fltRef, 0, vca, 0);
                b.wirePort(core::SignalType::CV, envRef, 0, vca, 1);
                fltOut = vca;
            }
            coreNode = oscRef;
        }

        const uint64_t fxA = b.addNode(s.fx1, 680.0f, 140.0f);
        const uint64_t fxB = b.addNode(s.fx2, 880.0f, 140.0f);
        const uint64_t tap = b.addNode("util.scope_tap", 1070.0f, 140.0f);
        const uint64_t out = b.addNode("core.audio_out", 1270.0f, 140.0f);

        b.wireSignal(core::SignalType::Audio, fltOut, fxA, true);
        b.wireSignal(core::SignalType::Audio, fxA, fxB, true);
        b.wireSignal(core::SignalType::Audio, fxB, tap, true);
        b.wireSignal(core::SignalType::Audio, tap, out, true);

        b.setParam(oscRef, s.p1, s.p1v);
        if (!b.setParam(fltRef, s.p2, s.p2v)) b.setParam(oscRef, s.p2, s.p2v);
        if (!b.setParam(fltRef, s.p3, s.p3v))
            if (!b.setParam(oscRef, s.p3, s.p3v)) b.setParam(fxA, s.p3, s.p3v);
        if (!b.setParam(fxB, s.p4, s.p4v)) b.setParam(fxA, s.p4, s.p4v);

        b.addPresetManager(18.0f, 10.0f, 250.0f, 32.0f);
        b.addDiceButton(276.0f, 10.0f, 76.0f, 32.0f);
        b.addStatesAndMorpher(360.0f, 10.0f, 340.0f, 32.0f, true);
        b.addLabel(712.0f, 12.0f, 248.0f, 28.0f, s.name, 13.0f);

        b.addSectionPlate(18.0f, 52.0f, 580.0f, 260.0f, "SYNTH ENGINE & CHARACTER");
        const uint64_t tgt2 = doc.findNodeRecursive(fltRef) && doc.findNodeRecursive(fltRef)->params.count(s.p2) ? fltRef : oscRef;
        const uint64_t tgt3 = doc.findNodeRecursive(fltRef) && doc.findNodeRecursive(fltRef)->params.count(s.p3) ? fltRef
                            : (doc.findNodeRecursive(oscRef) && doc.findNodeRecursive(oscRef)->params.count(s.p3) ? oscRef : fxA);
        const uint64_t tgt4 = doc.findNodeRecursive(fxB) && doc.findNodeRecursive(fxB)->params.count(s.p4) ? fxB : fxA;

        if (id == "b3_rotary_organ") {
            const uint64_t d1 = b.addSlider(34.0f, 84.0f, 54.0f, 130.0f, true, "16'", oscRef, "draw16", 0.0f, 1.0f, 0.85f);
            const uint64_t d2 = b.addSlider(96.0f, 84.0f, 54.0f, 130.0f, true, "8'", oscRef, "draw8", 0.0f, 1.0f, 0.90f);
            const uint64_t d3 = b.addSlider(158.0f, 84.0f, 54.0f, 130.0f, true, "4'", oscRef, "draw4", 0.0f, 1.0f, 0.65f);
            const uint64_t k3 = b.addKnob(226.0f, 84.0f, 86.0f, 94.0f, "PERC", oscRef, "percussion", 0.0f, 1.0f, 0.45f);
            const uint64_t k4 = b.addKnob(322.0f, 84.0f, 86.0f, 94.0f, "ROTOR SPD", fxA, "speed", 0.0f, 1.0f, 0.62f);
            const uint64_t k5 = b.addKnob(418.0f, 84.0f, 86.0f, 94.0f, "SPRING", fxB, "mix", 0.0f, 1.0f, 0.28f);
            b.addKnob(226.0f, 198.0f, 86.0f, 94.0f, "VIBRATO", oscRef, "vibrato", 0.0f, 1.0f, 0.25f);
            b.addKnob(322.0f, 198.0f, 86.0f, 94.0f, "DOPPLER", fxA, "doppler", 0.0f, 1.0f, 0.55f);
            b.addLevelMeter(420.0f, 198.0f, 160.0f, 94.0f, "B3 OUT");
            b.addSectionPlate(612.0f, 52.0f, 350.0f, 260.0f, "SPECTRUM ANALYZER");
            b.addSpectrum(628.0f, 84.0f, 318.0f, 212.0f, "HARMONIC SPECTRUM");
            b.addSectionPlate(18.0f, 326.0f, 944.0f, 222.0f, "SCOPE & KEYBOARD");
            b.addScope(34.0f, 356.0f, 912.0f, 84.0f, tap, "OUTPUT OSCILLOSCOPE");
            b.addKeyboard(34.0f, 448.0f, 912.0f, 86.0f);
            b.generateFourBalancedStates({d1, d2, d3, k3, k4, k5});
            return true;
        }

        const uint64_t k1 = b.addKnob(34.0f, 84.0f, 92.0f, 98.0f, s.l1, oscRef, s.p1, 0.0f, 10.0f, s.p1v);
        const uint64_t k2 = b.addKnob(142.0f, 84.0f, 92.0f, 98.0f, s.l2, tgt2, s.p2, 20.0f, 16000.0f, s.p2v, 0.5f);
        const uint64_t k3 = b.addKnob(250.0f, 84.0f, 92.0f, 98.0f, s.l3, tgt3, s.p3, 0.0f, 2.0f, s.p3v);
        const uint64_t k4 = b.addKnob(358.0f, 84.0f, 92.0f, 98.0f, s.l4, tgt4, s.p4, 0.0f, 1.0f, s.p4v);
        const uint64_t k5 = b.addKnob(466.0f, 84.0f, 92.0f, 98.0f, "MASTER", out, "gain", 0.0f, 1.5f, 0.90f);
        if (envRef != 0)
            b.addMseEditor(34.0f, 198.0f, 320.0f, 96.0f, envRef, "VOICE ADSR");
        else
            b.addXyPad(34.0f, 198.0f, 320.0f, 96.0f, "TIMBRE x SPACE", oscRef, s.p1, tgt4, s.p4);
        b.addLevelMeter(368.0f, 198.0f, 212.0f, 96.0f, "SYNTH OUT");

        b.addSectionPlate(612.0f, 52.0f, 350.0f, 260.0f, "SPECTRUM ANALYZER");
        b.addSpectrum(628.0f, 84.0f, 318.0f, 212.0f, "HARMONIC SPECTRUM");

        b.addSectionPlate(18.0f, 326.0f, 944.0f, 222.0f, "SCOPE & KEYBOARD");
        b.addScope(34.0f, 356.0f, 912.0f, 84.0f, tap, "OUTPUT OSCILLOSCOPE");
        b.addKeyboard(34.0f, 448.0f, 912.0f, 86.0f);

        b.generateFourBalancedStates({k1, k2, k3, k4, k5});
        return true;
    }
    return false;
}

} // namespace plugit::model::detail
