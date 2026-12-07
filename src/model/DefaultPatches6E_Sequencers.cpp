#include "plugit/model/ShowcasePanelBuilder.h"

namespace plugit::model::detail {

void appendSequencerEntries(std::vector<FactoryPresetEntry>& out)
{
    auto add = [&](const char* id, const char* name, const char* desc) {
        out.push_back(FactoryPresetEntry{id, name, "Sequencers & MIDI FX (6E)", desc});
    };
    add("midi_humanize_chord_fx", "Humanize & Chord MIDI FX", "Pure MIDI FX plugin (AU aumi / MIDI Out): chord voicings, scale snap & swing");
    add("euclidean_polyrhythm", "Euclidean Polyrhythm Perc", "Polyrhythm clock + Euclidean trigger generator driving modal & 808 percussion");
    add("markov_melody_arp", "Markov Arp Generative", "Markov melody chain + pro arpeggiator driving FM poly & tape echo");
    add("turing_machine_acid", "Turing Shift Register Synth", "Turing bit-register sequencer into 303 diode ladder & overdrive");
    add("chord_lattice_composer", "Chord Lattice Harmonic Engine", "4D Tonnetz chord lattice + bassline generator driving analog poly synth");
    add("groove_circle_seq", "Groove Circle Poly Seq", "Circular rhythm generator + swing clock driving resonant percussive synth");
}

bool loadSequencerShowcasePreset(PatchDocument& doc, const std::string& id, const nodes::NodeRegistry& reg)
{
    if (id == "midi_humanize_chord_fx") {
        ShowcasePanelBuilder b(doc, reg);
        b.configureDocument(
            "plugit_6e_midi_humanize", "Humanize & Chord MIDI FX", "Sequencers & MIDI FX (6E)", "Pure MIDI FX Generator",
            "HumanizeChordFX", "HMCF", false, true, true, true,
            SceneSkinPreset::ObsidianCyan, "digital_rain_matrix", 0xff0c111eu, 0xff22d3eeu, 980.0f, 520.0f);

        const uint64_t midiIn = b.addNode("core.midi_in", 40.0f, 150.0f);
        const uint64_t chord = b.addNode("midi.chord", 230.0f, 150.0f);
        const uint64_t scale = b.addNode("midi.scale_filter", 430.0f, 150.0f);
        const uint64_t vel = b.addNode("midi.velocity_curve", 630.0f, 150.0f);
        const uint64_t swing = b.addNode("midi.swing_humanize", 830.0f, 150.0f);
        const uint64_t midiOut = b.addNode("core.midi_out", 1040.0f, 150.0f);

        b.setParam(chord, "shape", 2.0f);
        b.setParam(scale, "scale", 1.0f);
        b.setParam(vel, "paramA", 0.55f);
        b.setParam(swing, "amount", 0.34f);
        b.setParam(swing, "timeMs", 14.0f);

        b.wireSignal(core::SignalType::Midi, midiIn, chord, false);
        b.wireSignal(core::SignalType::Midi, chord, scale, false);
        b.wireSignal(core::SignalType::Midi, scale, vel, false);
        b.wireSignal(core::SignalType::Midi, vel, swing, false);
        b.wireSignal(core::SignalType::Midi, swing, midiOut, false);

        b.addPresetManager(18.0f, 10.0f, 250.0f, 32.0f);
        b.addDiceButton(276.0f, 10.0f, 76.0f, 32.0f);
        b.addStatesAndMorpher(360.0f, 10.0f, 340.0f, 32.0f, true);
        b.addLabel(712.0f, 12.0f, 248.0f, 28.0f, "MIDI FX  //  AU AUMI READY", 13.0f);

        b.addSectionPlate(18.0f, 52.0f, 580.0f, 254.0f, "CHORD GENERATOR, SCALE QUANTIZER & HUMANIZER");
        const uint64_t k1 = b.addKnob(36.0f, 84.0f, 118.0f, 98.0f, "CHORD TYPE", chord, "shape", 0.0f, 7.0f, 2.0f);
        const uint64_t k2 = b.addKnob(174.0f, 84.0f, 118.0f, 98.0f, "ROOT NOTE", scale, "root", 0.0f, 11.0f, 0.0f);
        const uint64_t k3 = b.addKnob(312.0f, 84.0f, 118.0f, 98.0f, "SCALE", scale, "scale", 0.0f, 10.0f, 1.0f);
        const uint64_t k4 = b.addKnob(450.0f, 84.0f, 118.0f, 98.0f, "VEL CURVE", vel, "paramA", 0.0f, 1.0f, 0.55f);
        const uint64_t k5 = b.addKnob(102.0f, 194.0f, 118.0f, 98.0f, "VEL RANGE", vel, "paramB", 0.0f, 1.0f, 0.72f);
        const uint64_t k6 = b.addKnob(248.0f, 194.0f, 118.0f, 98.0f, "SWING AMT", swing, "amount", 0.0f, 1.0f, 0.34f);
        const uint64_t k7 = b.addKnob(394.0f, 194.0f, 118.0f, 98.0f, "MICRO MS", swing, "timeMs", 0.0f, 60.0f, 14.0f, 1.0f, "ms");

        b.addSectionPlate(612.0f, 52.0f, 350.0f, 254.0f, "PERFORMANCE MACRO XY");
        b.addXyPad(628.0f, 86.0f, 318.0f, 206.0f, "CHORD SHAPE x SWING HUMANIZE", chord, "shape", swing, "amount");

        b.addSectionPlate(18.0f, 320.0f, 944.0f, 186.0f, "MIDI TRIGGER KEYBOARD");
        b.addKeyboard(34.0f, 350.0f, 912.0f, 142.0f);

        b.generateFourBalancedStates({k1, k2, k3, k4, k5, k6, k7});
        return true;
    }

    struct SeqRecipe {
        const char* id;
        const char* name;
        const char* desc;
        const char* code;
        uint32_t accent;
        const char* genNode;
        const char* voiceNode;
        const char* fxNode;
        const char* p1; float p1v; const char* l1;
        const char* p2; float p2v; const char* l2;
        const char* p3; float p3v; const char* l3;
        const char* p4; float p4v; const char* l4;
    };

    static constexpr SeqRecipe kSeqs[] = {
        {"euclidean_polyrhythm", "Euclidean Polyrhythm Perc", "Polyrhythm clock + Euclidean triggers into modal bars & FDN", "EUCP", 0xfff59e0bu,
         "midi.euclidean_midi", "inst.modal_perc", "fx.fdn_reverb",
         "rateOrSteps", 16.0f, "STEPS", "pulsesOrOct", 5.0f, "PULSES", "hardness", 0.65f, "MALLET", "mix", 0.36f, "REVERB"},
        {"markov_melody_arp", "Markov Arp Generative", "Probabilistic Markov melody engine driving DX FM synth & tape echo", "MRKA", 0xff22d3eeu,
         "midi.markov_melody", "inst.fm4_dx", "fx.tape_echo",
         "rateOrSteps", 8.0f, "RATE", "probOrRule", 0.55f, "RANDOM", "index", 2.4f, "FM INDEX", "mix", 0.38f, "TAPE ECHO"},
        {"turing_machine_acid", "Turing Shift Register Synth", "Turing shift register loop driving diode ladder & tape saturation", "TRGA", 0xff34d399u,
         "midi.turing_machine", "osc.basic", "fx.tape_sat",
         "rateOrSteps", 16.0f, "STEPS", "probOrRule", 0.25f, "SLIP PROB", "waveform", 2.0f, "WAVE", "drive", 2.6f, "TAPE DRV"},
        {"chord_lattice_composer", "Chord Lattice Engine", "4D chord lattice progression driving string choir & shimmer hall", "CHLT", 0xffa78bfau,
         "comp.chord_lattice", "inst.string_ensemble", "fx.shimmer_fdn",
         "stepsOrOct", 4.0f, "STEPS", "pulses", 3.0f, "PULSES", "chorusDepth", 0.62f, "ENSEMBLE", "mix", 0.44f, "SHIMMER"},
        {"groove_circle_seq", "Groove Circle Poly Seq", "Circular polyrhythm groove generator into Karplus harp & ping-pong", "GRVC", 0xfff472b6u,
         "comp.groove_circle", "inst.karplus_pro", "fx.ping_pong_delay",
         "stepsOrOct", 12.0f, "RING STEPS", "pulses", 5.0f, "BEATS", "decay", 0.84f, "DECAY", "mix", 0.35f, "ECHO"},
    };

    for (const auto& s : kSeqs) {
        if (id != s.id) continue;

        ShowcasePanelBuilder b(doc, reg);
        b.configureDocument(
            s.id, s.name, "Sequencers & MIDI FX (6E)", s.desc, s.name, s.code,
            true, true, true, false,
            SceneSkinPreset::ObsidianCyan, "orbits_gravity_rings", 0xff0c101cu, s.accent, 980.0f, 560.0f);

        const uint64_t midiIn = b.addNode("core.midi_in", 40.0f, 140.0f);
        const uint64_t clk = b.addNode("seq.master_clock", 40.0f, 280.0f);
        const uint64_t gen = b.addNode(s.genNode, 220.0f, 140.0f);
        const uint64_t noteCv = b.addNode("midi.note_to_cv", 360.0f, 140.0f);
        const uint64_t voice = b.addNode(s.voiceNode, 520.0f, 140.0f);
        const uint64_t fx = b.addNode(s.fxNode, 780.0f, 140.0f);
        const uint64_t tap = b.addNode("util.scope_tap", 980.0f, 140.0f);
        const uint64_t out = b.addNode("core.audio_out", 1180.0f, 140.0f);
        const uint64_t midiOut = b.addNode("core.midi_out", 520.0f, 320.0f);

        b.setParam(gen, s.p1, s.p1v);
        b.setParam(gen, s.p2, s.p2v);
        b.setParam(voice, s.p3, s.p3v);
        b.setParam(fx, s.p4, s.p4v);

        b.wirePort(core::SignalType::CV, clk, 0, gen, 0);
        if (std::string_view(s.genNode).starts_with("midi."))
            b.wireSignal(core::SignalType::Midi, midiIn, gen, false);
        b.wireSignal(core::SignalType::Midi, gen, noteCv, false);
        b.wireSignal(core::SignalType::Midi, midiIn, noteCv, false);
        b.wireSignal(core::SignalType::Midi, gen, midiOut, false);
        b.wirePort(core::SignalType::CV, noteCv, 0, voice, 0);
        if (std::string_view(s.voiceNode).starts_with("inst.")) {
            b.wirePort(core::SignalType::CV, noteCv, 2, voice, 1);
            b.wireSignal(core::SignalType::Audio, voice, fx, true);
        } else {
            const uint64_t env = b.addNode("mod.adsr", 520.0f, 240.0f);
            const uint64_t vca = b.addNode("util.gain", 650.0f, 140.0f);
            b.setParam(vca, "gain", 0.0f);
            b.wirePort(core::SignalType::CV, noteCv, 2, env, 0);
            b.wirePort(core::SignalType::Audio, voice, 0, vca, 0);
            b.wirePort(core::SignalType::CV, env, 0, vca, 1);
            b.wireSignal(core::SignalType::Audio, vca, fx, true);
        }
        b.wireSignal(core::SignalType::Audio, fx, tap, true);
        b.wireSignal(core::SignalType::Audio, tap, out, true);

        b.addPresetManager(18.0f, 10.0f, 250.0f, 32.0f);
        b.addDiceButton(276.0f, 10.0f, 76.0f, 32.0f);
        b.addStatesAndMorpher(360.0f, 10.0f, 340.0f, 32.0f, true);
        b.addLabel(712.0f, 12.0f, 248.0f, 28.0f, s.name, 13.0f);

        b.addSectionPlate(18.0f, 52.0f, 580.0f, 260.0f, "CLOCK, PATTERN & SYNTHESIS");
        const uint64_t k1 = b.addKnob(34.0f, 84.0f, 88.0f, 96.0f, s.l1, gen, s.p1, 1.0f, 32.0f, s.p1v);
        const uint64_t k2 = b.addKnob(138.0f, 84.0f, 88.0f, 96.0f, s.l2, gen, s.p2, 0.0f, 16.0f, s.p2v);
        const uint64_t k3 = b.addKnob(242.0f, 84.0f, 88.0f, 96.0f, s.l3, voice, s.p3, 0.0f, 8.0f, s.p3v);
        const uint64_t k4 = b.addKnob(346.0f, 84.0f, 88.0f, 96.0f, s.l4, fx, s.p4, 0.0f, 4.0f, s.p4v);
        const uint64_t k5 = b.addKnob(450.0f, 84.0f, 88.0f, 96.0f, "BPM", clk, "bpmOrRatio", 40.0f, 240.0f, 122.0f, 1.0f, "BPM");
        b.addXyPad(34.0f, 196.0f, 340.0f, 100.0f, "PATTERN x FX", gen, s.p2, fx, s.p4);
        b.addLevelMeter(390.0f, 196.0f, 188.0f, 100.0f, "SEQ OUT");

        b.addSectionPlate(612.0f, 52.0f, 350.0f, 260.0f, "SPECTRUM ANALYZER");
        b.addSpectrum(628.0f, 84.0f, 318.0f, 212.0f, "GENERATIVE SPECTRUM");

        b.addSectionPlate(18.0f, 326.0f, 944.0f, 222.0f, "SCOPE & KEYBOARD");
        b.addScope(34.0f, 356.0f, 912.0f, 84.0f, tap, "SEQUENCED WAVEFORM");
        b.addKeyboard(34.0f, 448.0f, 912.0f, 86.0f);

        b.generateFourBalancedStates({k1, k2, k3, k4, k5});
        return true;
    }

    return false;
}

} // namespace plugit::model::detail
