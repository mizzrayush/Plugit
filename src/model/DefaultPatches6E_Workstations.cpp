#include "plugit/model/ShowcasePanelBuilder.h"

namespace plugit::model::detail {

void appendWorkstationEntries(std::vector<FactoryPresetEntry>& out)
{
    auto add = [&](const char* id, const char* name, const char* desc) {
        out.push_back(FactoryPresetEntry{id, name, "Flagship Workstations", desc});
    };
    add("matrix_dx_8op", "Matrix DX Workstation", "4-op DX FM poly engine with LFO morph, chorus & stereo FDN");
    add("westfold_buchla", "Westfold Buchla Synth", "Dual-osc wavefolder + vactrol low-pass gate + spring tank");
    add("spectral_glass", "Spectral Glass Studio", "XY spectral morph, harmonic resonator & cloud freeze processor");
    add("tape_lab_stereo", "Tape Lab Mastering", "Reel saturation, 4-band parametric EQ, tape echo & brickwall limiter");
    add("harmonic_partialslab", "Harmonic Partials Lab", "100-partial additive engine with formant vowel & MSE modulation");
}

bool loadWorkstationShowcasePreset(PatchDocument& doc, const std::string& id, const nodes::NodeRegistry& reg)
{
    if (id == "matrix_dx_8op") {
        ShowcasePanelBuilder b(doc, reg);
        b.configureDocument(
            "plugit_6e_matrix_dx", "Matrix DX Workstation", "Flagship Workstations", "DX FM Synthesizer",
            "MatrixDX", "MTDX", true, true, false, false,
            SceneSkinPreset::ObsidianCyan, "cyber_hex_mesh", 0xff0d111au, 0xff10b981u, 980.0f, 580.0f);

        const uint64_t midiIn = b.addNode("core.midi_in", 40.0f, 140.0f);
        const uint64_t noteCv = b.addNode("midi.note_to_cv", 140.0f, 140.0f);
        const uint64_t fm = b.addNode("inst.fm4_dx", 280.0f, 100.0f);
        const uint64_t lfo = b.addNode("mod.lfo_wide", 280.0f, 290.0f);
        const uint64_t eq = b.addNode("flt.parametric_eq4", 460.0f, 120.0f);
        const uint64_t chorus = b.addNode("fx.chorus", 670.0f, 120.0f);
        const uint64_t fdn = b.addNode("fx.fdn_reverb", 880.0f, 120.0f);
        const uint64_t tap = b.addNode("util.scope_tap", 1080.0f, 120.0f);
        const uint64_t out = b.addNode("core.audio_out", 1280.0f, 120.0f);

        b.setParam(lfo, "depth", 0.03f);
        b.setParam(fm, "algo", 2.0f);
        b.setParam(fm, "index", 2.6f);
        b.setParam(fm, "ratio2", 2.0f);
        b.setParam(fm, "ratio3", 3.0f);
        b.setParam(fm, "ratio4", 0.5f);
        b.setParam(fm, "decayMs", 950.0f);
        b.setParam(chorus, "mix", 0.34f);
        b.setParam(fdn, "mix", 0.28f);

        b.wireSignal(core::SignalType::Midi, midiIn, noteCv, false);
        b.wirePort(core::SignalType::CV, noteCv, 0, fm, 0);
        b.wirePort(core::SignalType::CV, lfo, 0, fm, 0);
        b.wirePort(core::SignalType::CV, noteCv, 2, fm, 1);
        b.wireSignal(core::SignalType::Audio, fm, eq, true);
        b.wireSignal(core::SignalType::Audio, eq, chorus, true);
        b.wireSignal(core::SignalType::Audio, chorus, fdn, true);
        b.wireSignal(core::SignalType::Audio, fdn, tap, true);
        b.wireSignal(core::SignalType::Audio, tap, out, true);

        b.addPresetManager(18.0f, 10.0f, 250.0f, 32.0f);
        b.addDiceButton(276.0f, 10.0f, 76.0f, 32.0f);
        b.addStatesAndMorpher(360.0f, 10.0f, 340.0f, 32.0f, true);
        b.addLabel(712.0f, 12.0f, 248.0f, 28.0f, "MATRIX DX  //  FM WORKSTATION", 13.0f);

        b.addTabRack(18.0f, 52.0f, 944.0f, 28.0f, "FM OPERATORS|EQ & CHORUS/FDN", 0);

        // Page 0: FM Operators
        b.addSectionPlate(18.0f, 88.0f, 580.0f, 246.0f, "FM OPERATOR MATRIX", 0xa8121926u, 0, 0);
        const uint64_t k1 = b.addKnob(34.0f, 118.0f, 84.0f, 92.0f, "ALGO", fm, "algo", 0.0f, 7.0f, 2.0f, 1.0f, "", "", 0, 0);
        const uint64_t k2 = b.addKnob(130.0f, 118.0f, 84.0f, 92.0f, "FM INDEX", fm, "index", 0.0f, 8.0f, 2.6f, 1.0f, "", "", 0, 0);
        const uint64_t k3 = b.addKnob(226.0f, 118.0f, 84.0f, 92.0f, "FEEDBACK", fm, "feedback", 0.0f, 1.0f, 0.25f, 1.0f, "", "", 0, 0);
        const uint64_t k4 = b.addKnob(322.0f, 118.0f, 84.0f, 92.0f, "DECAY MS", fm, "decayMs", 40.0f, 4000.0f, 950.0f, 0.6f, "ms", "", 0, 0);
        const uint64_t k5 = b.addKnob(418.0f, 118.0f, 84.0f, 92.0f, "RATIO 2", fm, "ratio2", 0.25f, 12.0f, 2.0f, 1.0f, "", "", 0, 0);
        const uint64_t k6 = b.addKnob(34.0f, 224.0f, 84.0f, 92.0f, "RATIO 3", fm, "ratio3", 0.25f, 12.0f, 3.0f, 1.0f, "", "", 0, 0);
        b.addKnob(130.0f, 224.0f, 84.0f, 92.0f, "RATIO 4", fm, "ratio4", 0.25f, 12.0f, 0.5f, 1.0f, "", "", 0, 0);
        b.addKnob(226.0f, 224.0f, 84.0f, 92.0f, "LFO RATE", lfo, "rateHz", 0.05f, 12.0f, 1.2f, 1.0f, "Hz", "", 0, 0);
        b.addKnob(322.0f, 224.0f, 84.0f, 92.0f, "LFO DPTH", lfo, "depth", 0.0f, 1.0f, 0.35f, 1.0f, "", "", 0, 0);
        b.addKnob(418.0f, 224.0f, 84.0f, 92.0f, "OUTPUT", out, "gain", 0.0f, 1.5f, 0.90f, 1.0f, "", "", 0, 0);

        b.addSectionPlate(612.0f, 88.0f, 350.0f, 246.0f, "FM CARRIER MATRIX", 0xa8121926u, 0, 0);
        b.addXyPad(628.0f, 120.0f, 318.0f, 198.0f, "INDEX x DECAY", fm, "index", fm, "decayMs", 0, 0);

        // Page 1: EQ & Spatial
        b.addSectionPlate(18.0f, 88.0f, 944.0f, 246.0f, "4-BAND PARAMETRIC EQ, CHORUS & FDN HALL", 0xa8121926u, 0, 1);
        b.addKnob(34.0f, 122.0f, 84.0f, 92.0f, "LOW GAIN", eq, "g1", -12.0f, 12.0f, 1.5f, 1.0f, "dB", "", 0, 1);
        b.addKnob(130.0f, 122.0f, 84.0f, 92.0f, "LM GAIN", eq, "g2", -12.0f, 12.0f, 0.0f, 1.0f, "dB", "", 0, 1);
        b.addKnob(226.0f, 122.0f, 84.0f, 92.0f, "HM GAIN", eq, "g3", -12.0f, 12.0f, 1.8f, 1.0f, "dB", "", 0, 1);
        b.addKnob(322.0f, 122.0f, 84.0f, 92.0f, "HI GAIN", eq, "g4", -12.0f, 12.0f, 2.2f, 1.0f, "dB", "", 0, 1);
        const uint64_t k7 = b.addKnob(430.0f, 122.0f, 84.0f, 92.0f, "CHORUS", chorus, "mix", 0.0f, 1.0f, 0.34f, 1.0f, "", "", 0, 1);
        b.addKnob(526.0f, 122.0f, 84.0f, 92.0f, "CHO DEPTH", chorus, "depthMs", 1.0f, 20.0f, 8.0f, 1.0f, "ms", "", 0, 1);
        const uint64_t k8 = b.addKnob(634.0f, 122.0f, 84.0f, 92.0f, "FDN MIX", fdn, "mix", 0.0f, 1.0f, 0.28f, 1.0f, "", "", 0, 1);
        b.addKnob(730.0f, 122.0f, 84.0f, 92.0f, "FDN SIZE", fdn, "size", 0.1f, 1.0f, 0.72f, 1.0f, "", "", 0, 1);
        b.addKnob(826.0f, 122.0f, 84.0f, 92.0f, "FDN DECAY", fdn, "decay", 0.1f, 0.98f, 0.7f, 1.0f, "", "", 0, 1);

        b.addSectionPlate(18.0f, 346.0f, 944.0f, 220.0f, "SPECTRUM, SCOPE & PERFORMANCE KEYBOARD");
        b.addSpectrum(34.0f, 376.0f, 410.0f, 82.0f, "FM PARTIAL SPECTRUM");
        b.addScope(456.0f, 376.0f, 360.0f, 82.0f, tap, "FM CARRIER WAVE");
        b.addLevelMeter(828.0f, 376.0f, 118.0f, 82.0f, "OUT");
        b.addKeyboard(34.0f, 466.0f, 912.0f, 86.0f);

        b.generateFourBalancedStates({k1, k2, k3, k4, k5, k6, k7, k8});
        return true;
    }

    if (id == "westfold_buchla") {
        ShowcasePanelBuilder b(doc, reg);
        b.configureDocument(
            "plugit_6e_westfold", "Westfold Buchla Synth", "Flagship Workstations", "West-Coast Wavefolder Workstation",
            "Westfold", "WFLD", true, true, false, false,
            SceneSkinPreset::Rhythm808Analog, "velvet_waveform", 0xff1b1512u, 0xfff59e0bu, 980.0f, 560.0f);
        doc.scene().hasWoodCheeks = true;

        const uint64_t midiIn = b.addNode("core.midi_in", 40.0f, 140.0f);
        const uint64_t noteCv = b.addNode("midi.note_to_cv", 190.0f, 140.0f);
        const uint64_t osc = b.addNode("osc.basic", 360.0f, 90.0f);
        const uint64_t modOsc = b.addNode("osc.fm2", 240.0f, 260.0f);
        const uint64_t modA2c = b.addNode("audio.to_cv", 410.0f, 260.0f);
        const uint64_t wf = b.addNode("fx.wavefolder_pro", 570.0f, 120.0f);
        const uint64_t lpg = b.addNode("flt.lpg_vactrol", 770.0f, 120.0f);
        const uint64_t env = b.addNode("mod.dahdsr", 570.0f, 290.0f);
        const uint64_t spring = b.addNode("fx.spring_reverb", 970.0f, 120.0f);
        const uint64_t tap = b.addNode("util.scope_tap", 1160.0f, 120.0f);
        const uint64_t out = b.addNode("core.audio_out", 1350.0f, 120.0f);

        b.setParam(wf, "folds", 3.2f);
        b.setParam(wf, "stages", 4.0f);
        b.setParam(lpg, "cutoffOrPitch", 2200.0f);
        b.setParam(lpg, "resOrRing", 0.42f);
        b.setParam(spring, "mix", 0.34f);

        b.wireSignal(core::SignalType::Midi, midiIn, noteCv, false);
        b.wirePort(core::SignalType::CV, noteCv, 0, osc, 0);
        b.wirePort(core::SignalType::CV, noteCv, 0, modOsc, 0);
        b.wirePort(core::SignalType::Audio, modOsc, 0, modA2c, 0);
        b.wirePort(core::SignalType::CV, modA2c, 0, osc, 1);
        b.wirePort(core::SignalType::CV, noteCv, 2, env, 0);
        b.wireSignal(core::SignalType::Audio, osc, wf, true);
        b.wireSignal(core::SignalType::Audio, wf, lpg, true);
        b.wirePort(core::SignalType::CV, env, 0, lpg, 1);
        b.wireSignal(core::SignalType::Audio, lpg, spring, true);
        b.wireSignal(core::SignalType::Audio, spring, tap, true);
        b.wireSignal(core::SignalType::Audio, tap, out, true);

        b.addPresetManager(18.0f, 10.0f, 250.0f, 32.0f);
        b.addDiceButton(276.0f, 10.0f, 76.0f, 32.0f);
        b.addStatesAndMorpher(360.0f, 10.0f, 340.0f, 32.0f, true);
        b.addLabel(712.0f, 12.0f, 248.0f, 28.0f, "WESTFOLD  //  VACTROL SYNTH", 13.0f);

        b.addSectionPlate(18.0f, 52.0f, 464.0f, 260.0f, "COMPLEX OSC & WAVEFOLDER");
        const uint64_t k1 = b.addKnob(34.0f, 84.0f, 88.0f, 96.0f, "WAVEFORM", osc, "waveform", 0.0f, 3.0f, 0.0f);
        const uint64_t k2 = b.addKnob(138.0f, 84.0f, 88.0f, 96.0f, "FM AMT", osc, "fmAmount", 0.0f, 4.0f, 0.2f);
        const uint64_t k3 = b.addKnob(242.0f, 84.0f, 88.0f, 96.0f, "FOLDS", wf, "folds", 1.0f, 8.0f, 3.2f);
        const uint64_t k4 = b.addKnob(346.0f, 84.0f, 88.0f, 96.0f, "SYMMETRY", wf, "symmetry", -1.0f, 1.0f, 0.0f);
        b.addSlider(34.0f, 198.0f, 200.0f, 90.0f, false, "FOLDER MIX", wf, "mix", 0.0f, 1.0f, 0.85f);
        b.addSlider(252.0f, 198.0f, 200.0f, 90.0f, false, "STAGES", wf, "stages", 1.0f, 8.0f, 4.0f);

        b.addSectionPlate(496.0f, 52.0f, 466.0f, 260.0f, "LOW PASS GATE & SPRING TANK");
        const uint64_t k5 = b.addKnob(512.0f, 84.0f, 88.0f, 96.0f, "LPG CUTOFF", lpg, "cutoffOrPitch", 60.0f, 14000.0f, 2200.0f, 0.4f, "Hz");
        const uint64_t k6 = b.addKnob(616.0f, 84.0f, 88.0f, 96.0f, "VACTROL RING", lpg, "resOrRing", 0.0f, 1.0f, 0.42f);
        const uint64_t k7 = b.addKnob(720.0f, 84.0f, 88.0f, 96.0f, "SPRING MIX", spring, "mix", 0.0f, 1.0f, 0.34f);
        const uint64_t k8 = b.addKnob(824.0f, 84.0f, 88.0f, 96.0f, "TENSION", spring, "tension", 0.0f, 1.0f, 0.52f);
        b.addMseEditor(512.0f, 198.0f, 300.0f, 96.0f, env, "VACTROL DAHDSR");
        b.addLevelMeter(824.0f, 198.0f, 122.0f, 96.0f, "OUT");

        b.addSectionPlate(18.0f, 326.0f, 944.0f, 222.0f, "WAVEFOLDER SCOPE & KEYBOARD");
        b.addScope(34.0f, 356.0f, 460.0f, 84.0f, tap, "FOLDED HARMONIC WAVEFORM");
        b.addSpectrum(506.0f, 356.0f, 440.0f, 84.0f, "CHEBYSHEV FOLDS");
        b.addKeyboard(34.0f, 448.0f, 912.0f, 86.0f);

        b.generateFourBalancedStates({k1, k2, k3, k4, k5, k6, k7, k8});
        return true;
    }

    if (id == "spectral_glass") {
        ShowcasePanelBuilder b(doc, reg);
        b.configureDocument(
            "plugit_6e_spectral_glass", "Spectral Glass Studio", "Flagship Workstations", "Spectral Morph & Freeze Processor",
            "SpectralGlass", "SPGL", false, false, false, false,
            SceneSkinPreset::ObsidianCyan, "prism_dispersion", 0xff0b1220u, 0xff22d3eeu, 980.0f, 560.0f);

        const uint64_t in = b.addNode("core.audio_in", 40.0f, 140.0f);
        const uint64_t morph = b.addNode("fx.spectral_morph_xy", 240.0f, 140.0f);
        const uint64_t freeze = b.addNode("fx.spectral_freeze_pro", 460.0f, 140.0f);
        const uint64_t blur = b.addNode("fx.spectral_blur", 680.0f, 140.0f);
        const uint64_t wid = b.addNode("flt.stereo_width", 900.0f, 140.0f);
        const uint64_t tap = b.addNode("util.scope_tap", 1100.0f, 140.0f);
        const uint64_t out = b.addNode("core.audio_out", 1300.0f, 140.0f);

        b.setParam(morph, "mix", 0.65f);
        b.setParam(freeze, "mix", 0.42f);
        b.setParam(blur, "mix", 0.36f);
        b.setParam(wid, "width", 1.3f);

        b.wireSignal(core::SignalType::Audio, in, morph, true);
        b.wireSignal(core::SignalType::Audio, morph, freeze, true);
        b.wireSignal(core::SignalType::Audio, freeze, blur, true);
        b.wireSignal(core::SignalType::Audio, blur, wid, true);
        b.wireSignal(core::SignalType::Audio, wid, tap, true);
        b.wireSignal(core::SignalType::Audio, tap, out, true);

        b.addPresetManager(18.0f, 10.0f, 250.0f, 32.0f);
        b.addDiceButton(276.0f, 10.0f, 76.0f, 32.0f);
        b.addStatesAndMorpher(360.0f, 10.0f, 340.0f, 32.0f, true);
        b.addLabel(712.0f, 12.0f, 248.0f, 28.0f, "SPECTRAL GLASS  //  FFT LAB", 13.0f);

        b.addSectionPlate(18.0f, 52.0f, 350.0f, 268.0f, "SPECTRAL XY ORB");
        b.addShaderOrb(34.0f, 84.0f, 318.0f, 222.0f, "SHAPE x DETAIL", morph, "shapeOrRoot", morph, "detailOrDecay");

        b.addSectionPlate(382.0f, 52.0f, 580.0f, 268.0f, "FFT MORPH, FREEZE & BLUR");
        const uint64_t k1 = b.addKnob(398.0f, 86.0f, 86.0f, 94.0f, "MORPH MIX", morph, "mix", 0.0f, 1.0f, 0.65f);
        const uint64_t k2 = b.addKnob(498.0f, 86.0f, 86.0f, 94.0f, "FREEZE MIX", freeze, "mix", 0.0f, 1.0f, 0.42f);
        const uint64_t k3 = b.addKnob(598.0f, 86.0f, 86.0f, 94.0f, "TILT A", freeze, "paramA", 0.0f, 1.0f, 0.5f);
        const uint64_t k4 = b.addKnob(698.0f, 86.0f, 86.0f, 94.0f, "SMEAR B", freeze, "paramB", 0.0f, 1.0f, 0.45f);
        const uint64_t k5 = b.addKnob(798.0f, 86.0f, 86.0f, 94.0f, "BLUR MIX", blur, "mix", 0.0f, 1.0f, 0.36f);
        const uint64_t k6 = b.addKnob(398.0f, 198.0f, 86.0f, 94.0f, "BLUR A", blur, "paramA", 0.0f, 1.0f, 0.45f);
        const uint64_t k7 = b.addKnob(498.0f, 198.0f, 86.0f, 94.0f, "WIDTH", wid, "width", 0.0f, 2.0f, 1.3f);
        const uint64_t k8 = b.addKnob(598.0f, 198.0f, 86.0f, 94.0f, "OUTPUT", out, "gain", 0.0f, 1.5f, 0.92f);
        b.addToggle(700.0f, 206.0f, 120.0f, 34.0f, "HOLD FREEZE", freeze, "freeze");
        b.addToggle(700.0f, 250.0f, 120.0f, 34.0f, "HOLD BLUR", blur, "freeze");
        b.addLevelMeter(832.0f, 198.0f, 114.0f, 94.0f, "OUT");

        b.addSectionPlate(18.0f, 334.0f, 944.0f, 214.0f, "64-BIN FFT SPECTRUM & SCOPE");
        b.addSpectrum(34.0f, 364.0f, 540.0f, 168.0f, "GLASS RESONANCE FFT");
        b.addScope(588.0f, 364.0f, 358.0f, 168.0f, tap, "SPECTRAL ENVELOPE");

        b.generateFourBalancedStates({k1, k2, k3, k4, k5, k6, k7, k8});
        return true;
    }

    if (id == "tape_lab_stereo") {
        ShowcasePanelBuilder b(doc, reg);
        b.configureDocument(
            "plugit_6e_tape_lab", "Tape Lab Mastering", "Flagship Workstations", "Reel Mastering & Echo Suite",
            "TapeLab", "TPLB", false, false, false, false,
            SceneSkinPreset::Rhythm808Analog, "analog_meter_bloom", 0xff1c1714u, 0xffeab308u, 980.0f, 560.0f);
        doc.scene().hasWoodCheeks = true;
        doc.scene().meterStyle = "needle_vu";

        const uint64_t in = b.addNode("core.audio_in", 40.0f, 140.0f);
        const uint64_t tape = b.addNode("fx.tape_sat", 220.0f, 140.0f);
        const uint64_t eq = b.addNode("flt.parametric_eq4", 400.0f, 140.0f);
        const uint64_t conv = b.addNode("fx.convolver", 580.0f, 140.0f);
        const uint64_t echo = b.addNode("fx.tape_echo", 760.0f, 140.0f);
        const uint64_t lim = b.addNode("fx.brickwall_limiter", 940.0f, 140.0f);
        const uint64_t lufs = b.addNode("ana.lufs_meter", 1120.0f, 140.0f);
        const uint64_t tap = b.addNode("util.scope_tap", 1300.0f, 140.0f);
        const uint64_t out = b.addNode("core.audio_out", 1480.0f, 140.0f);

        b.setParam(tape, "drive", 2.2f);
        b.setParam(tape, "bias", 0.35f);
        b.setParam(tape, "mix", 0.72f);
        b.setParam(conv, "irPreset", 0.0f);
        b.setParam(conv, "mix", 0.24f);
        b.setParam(echo, "timeMs", 280.0f);
        b.setParam(echo, "mix", 0.16f);
        b.setParam(lim, "ceilingDb", -0.3f);

        b.wireSignal(core::SignalType::Audio, in, tape, true);
        b.wireSignal(core::SignalType::Audio, tape, eq, true);
        b.wireSignal(core::SignalType::Audio, eq, conv, true);
        b.wireSignal(core::SignalType::Audio, conv, echo, true);
        b.wireSignal(core::SignalType::Audio, echo, lim, true);
        b.wireSignal(core::SignalType::Audio, lim, lufs, true);
        b.wireSignal(core::SignalType::Audio, lufs, tap, true);
        b.wireSignal(core::SignalType::Audio, tap, out, true);

        b.addPresetManager(18.0f, 10.0f, 250.0f, 32.0f);
        b.addDiceButton(276.0f, 10.0f, 76.0f, 32.0f);
        b.addStatesAndMorpher(360.0f, 10.0f, 340.0f, 32.0f, true);
        b.addLabel(712.0f, 12.0f, 248.0f, 28.0f, "TAPE LAB  //  REEL MASTER", 13.0f);

        b.addSectionPlate(18.0f, 52.0f, 464.0f, 260.0f, "REEL CALIBRATION & BIAS");
        const uint64_t k1 = b.addKnob(34.0f, 84.0f, 88.0f, 96.0f, "REEL DRIVE", tape, "drive", 1.0f, 8.0f, 2.2f);
        const uint64_t k2 = b.addKnob(138.0f, 84.0f, 88.0f, 96.0f, "BIAS", tape, "bias", 0.0f, 1.0f, 0.35f);
        const uint64_t k3 = b.addKnob(242.0f, 84.0f, 88.0f, 96.0f, "HF ROLLOFF", tape, "hfRolloff", 3000.0f, 20000.0f, 14000.0f, 0.5f, "Hz");
        const uint64_t k4 = b.addKnob(346.0f, 84.0f, 88.0f, 96.0f, "TAPE MIX", tape, "mix", 0.0f, 1.0f, 0.72f);
        const uint64_t k5 = b.addKnob(34.0f, 198.0f, 88.0f, 96.0f, "ECHO MIX", echo, "mix", 0.0f, 1.0f, 0.16f);
        b.addKnob(138.0f, 198.0f, 88.0f, 96.0f, "CEILING", lim, "ceilingDb", -6.0f, -0.1f, -0.3f, 1.0f, "dB");
        b.addLevelMeter(242.0f, 198.0f, 210.0f, 96.0f, "MASTERING VU");

        b.addSectionPlate(496.0f, 52.0f, 466.0f, 260.0f, "4-BAND MASTER EQ & IR SLOT");
        const uint64_t k6 = b.addKnob(512.0f, 84.0f, 88.0f, 96.0f, "LOW", eq, "g1", -12.0f, 12.0f, 0.8f, 1.0f, "dB");
        const uint64_t k7 = b.addKnob(616.0f, 84.0f, 88.0f, 96.0f, "LOW MID", eq, "g2", -12.0f, 12.0f, -0.5f, 1.0f, "dB");
        const uint64_t k8 = b.addKnob(720.0f, 84.0f, 88.0f, 96.0f, "HIGH MID", eq, "g3", -12.0f, 12.0f, 0.8f, 1.0f, "dB");
        b.addKnob(824.0f, 84.0f, 88.0f, 96.0f, "AIR", eq, "g4", -12.0f, 12.0f, 1.4f, 1.0f, "dB");
        b.addFileDrop(512.0f, 200.0f, 434.0f, 92.0f, conv, "DROP CONSOLE / REEL IR (.WAV)");

        b.addSectionPlate(18.0f, 326.0f, 944.0f, 222.0f, "MASTERING ANALYZER");
        b.addSpectrum(34.0f, 356.0f, 540.0f, 176.0f, "TAPE HARMONIC SPECTRUM");
        b.addScope(588.0f, 356.0f, 358.0f, 176.0f, tap, "TRUE PEAK ENVELOPE");

        b.generateFourBalancedStates({k1, k2, k3, k4, k5, k6, k7, k8});
        return true;
    }

    if (id == "harmonic_partialslab") {
        ShowcasePanelBuilder b(doc, reg);
        b.configureDocument(
            "plugit_6e_harmonic_partials", "Harmonic Partials Lab", "Flagship Workstations", "Additive Choir & Formant Synth",
            "PartialsLab", "HRML", true, true, false, false,
            SceneSkinPreset::ObsidianCyan, "harmonic_prism_bars", 0xff0d111cu, 0xffc084fcu, 980.0f, 560.0f);

        const uint64_t midiIn = b.addNode("core.midi_in", 40.0f, 140.0f);
        const uint64_t noteCv = b.addNode("midi.note_to_cv", 140.0f, 140.0f);
        const uint64_t addSynth = b.addNode("inst.additive", 280.0f, 140.0f);
        const uint64_t formant = b.addNode("flt.formant_vowel", 460.0f, 140.0f);
        const uint64_t env = b.addNode("mod.mse", 240.0f, 320.0f);
        const uint64_t chorus = b.addNode("fx.chorus", 680.0f, 140.0f);
        const uint64_t fdn = b.addNode("fx.fdn_reverb", 880.0f, 140.0f);
        const uint64_t tap = b.addNode("util.scope_tap", 1080.0f, 140.0f);
        const uint64_t out = b.addNode("core.audio_out", 1280.0f, 140.0f);

        b.setParam(addSynth, "partials", 32.0f);
        b.setParam(addSynth, "rolloff", 0.65f);
        b.setParam(addSynth, "inharmonic", 0.08f);
        b.setParam(formant, "vowel", 0.45f);
        b.setParam(formant, "mix", 0.55f);
        b.setParam(chorus, "mix", 0.34f);
        b.setParam(fdn, "mix", 0.36f);

        b.wireSignal(core::SignalType::Midi, midiIn, noteCv, false);
        b.wirePort(core::SignalType::CV, noteCv, 0, addSynth, 0);
        b.wirePort(core::SignalType::CV, noteCv, 2, addSynth, 1);
        b.wirePort(core::SignalType::CV, noteCv, 2, env, 0);
        b.wirePort(core::SignalType::CV, env, 0, formant, 1);
        b.wireSignal(core::SignalType::Audio, addSynth, formant, true);
        b.wireSignal(core::SignalType::Audio, formant, chorus, true);
        b.wireSignal(core::SignalType::Audio, chorus, fdn, true);
        b.wireSignal(core::SignalType::Audio, fdn, tap, true);
        b.wireSignal(core::SignalType::Audio, tap, out, true);

        b.addPresetManager(18.0f, 10.0f, 250.0f, 32.0f);
        b.addDiceButton(276.0f, 10.0f, 76.0f, 32.0f);
        b.addStatesAndMorpher(360.0f, 10.0f, 340.0f, 32.0f, true);
        b.addLabel(712.0f, 12.0f, 248.0f, 28.0f, "PARTIALS LAB  //  ADDITIVE", 13.0f);

        b.addSectionPlate(18.0f, 52.0f, 580.0f, 260.0f, "ADDITIVE PARTIALS & VOWEL FORMANT");
        const uint64_t k1 = b.addKnob(34.0f, 84.0f, 84.0f, 92.0f, "PARTIALS", addSynth, "partials", 1.0f, 64.0f, 32.0f);
        const uint64_t k2 = b.addKnob(130.0f, 84.0f, 84.0f, 92.0f, "ROLLOFF", addSynth, "rolloff", 0.1f, 2.0f, 0.65f);
        const uint64_t k3 = b.addKnob(226.0f, 84.0f, 84.0f, 92.0f, "INHARM", addSynth, "inharmonic", 0.0f, 0.5f, 0.08f);
        const uint64_t k4 = b.addKnob(322.0f, 84.0f, 84.0f, 92.0f, "ODD/EVEN", addSynth, "oddEven", -1.0f, 1.0f, 0.0f);
        const uint64_t k5 = b.addKnob(418.0f, 84.0f, 84.0f, 92.0f, "VOWEL", formant, "vowel", 0.0f, 1.0f, 0.45f);
        const uint64_t k6 = b.addKnob(34.0f, 198.0f, 84.0f, 92.0f, "FORMANT Q", formant, "q", 0.5f, 12.0f, 4.0f);
        const uint64_t k7 = b.addKnob(130.0f, 198.0f, 84.0f, 92.0f, "CHORUS", chorus, "mix", 0.0f, 1.0f, 0.34f);
        const uint64_t k8 = b.addKnob(226.0f, 198.0f, 84.0f, 92.0f, "SPACE", fdn, "mix", 0.0f, 1.0f, 0.36f);
        b.addMseEditor(326.0f, 198.0f, 256.0f, 98.0f, env, "TIMBRE MSE");

        b.addSectionPlate(612.0f, 52.0f, 350.0f, 260.0f, "HARMONIC SPECTRUM & OUT");
        b.addSpectrum(628.0f, 84.0f, 318.0f, 128.0f, "64-PARTIAL SPECTRUM");
        b.addLevelMeter(628.0f, 222.0f, 318.0f, 76.0f, "ADDITIVE OUT");

        b.addSectionPlate(18.0f, 326.0f, 944.0f, 222.0f, "WAVEFORM & KEYBOARD");
        b.addScope(34.0f, 356.0f, 912.0f, 84.0f, tap, "ADDITIVE SUM WAVEFORM");
        b.addKeyboard(34.0f, 448.0f, 912.0f, 86.0f);

        b.generateFourBalancedStates({k1, k2, k3, k4, k5, k6, k7, k8});
        return true;
    }

    return false;
}

} // namespace plugit::model::detail
