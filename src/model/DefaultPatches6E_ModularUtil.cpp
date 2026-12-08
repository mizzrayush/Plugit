#include "plugit/model/ShowcasePanelBuilder.h"

namespace plugit::model::detail {

void appendModularUtilEntries(std::vector<FactoryPresetEntry>& out)
{
    auto add = [&](const char* id, const char* name, const char* desc) {
        out.push_back(FactoryPresetEntry{id, name, "Modular, Datit & Utilities (6E)", desc});
    };
    add("modular_rack_west", "Modular West-Coast Rack", "Interactive 64-HP Eurorack skiff driving complex folder & LPG");
    add("modular_rack_east", "Modular East-Coast Rack", "Interactive 64-HP poly Eurorack skiff driving dual ladder & shimmer");
    add("datit_supersaw_vm", "Datit Supersaw Core Studio", "Live Datit DSP kernel: supersaw detune core + tape sat + chorus");
    add("datit_pm_bell_lab", "Datit PM Bell & FDN Tank", "Live Datit phase-modulated bell core + FDN hall reverb");
    add("spectral_blur_shifter", "Spectral Blur & Freq Shifter", "FFT spectral blur paired with Barberpole frequency shifter");
    add("broadcast_loudness_suite", "ITU-R BS.1770 Loudness Suite", "LUFS, True Peak, Phase Correlation & Brickwall Limiter rig");
}

bool loadModularUtilShowcasePreset(PatchDocument& doc, const std::string& id, const nodes::NodeRegistry& reg)
{
    if (id == "modular_rack_west" || id == "modular_rack_east") {
        const bool west = (id == "modular_rack_west");
        ShowcasePanelBuilder b(doc, reg);
        b.configureDocument(
            id,
            west ? "Modular West-Coast Rack" : "Modular East-Coast Rack",
            "Modular, Datit & Utilities (6E)",
            west ? "Eurorack West-Coast Skiff" : "Eurorack East-Coast Skiff",
            west ? "ModRackWest" : "ModRackEast",
            west ? "MRKW" : "MRKE",
            true, true, false, false,
            SceneSkinPreset::Rhythm808Analog,
            west ? "magnetic_flux_field" : "cyber_hex_mesh",
            0xff181512u,
            west ? 0xfff59e0bu : 0xff22d3eeu,
            980.0f, 580.0f);
        doc.scene().hasWoodCheeks = true;

        const uint64_t midiIn = b.addNode("core.midi_in", 40.0f, 140.0f);
        const uint64_t noteCv = b.addNode("midi.note_to_cv", 130.0f, 140.0f);
        const uint64_t osc = b.addNode(west ? "osc.basic" : "osc.supersaw", 250.0f, 140.0f);
        const uint64_t env = b.addNode("mod.adsr", 250.0f, 240.0f);
        const uint64_t mid = b.addNode(west ? "fx.wavefolder_pro" : "flt.moog_ladder_nl", 450.0f, 140.0f);
        const uint64_t vca = b.addNode("util.gain", 570.0f, 140.0f);
        const uint64_t post = b.addNode(west ? "flt.lpg_vactrol" : "fx.shimmer_fdn", 710.0f, 140.0f);
        const uint64_t tap = b.addNode("util.scope_tap", 890.0f, 140.0f);
        const uint64_t out = b.addNode("core.audio_out", 1090.0f, 140.0f);

        b.setParam(vca, "gain", 0.0f);
        b.wireSignal(core::SignalType::Midi, midiIn, noteCv, false);
        b.wirePort(core::SignalType::CV, noteCv, 0, osc, 0);
        b.wirePort(core::SignalType::CV, noteCv, 2, env, 0);
        b.wireSignal(core::SignalType::Audio, osc, mid, true);
        b.wirePort(core::SignalType::Audio, mid, 0, vca, 0);
        b.wirePort(core::SignalType::CV, env, 0, vca, 1);
        b.wireSignal(core::SignalType::Audio, vca, post, true);
        if (west) b.wirePort(core::SignalType::CV, env, 0, post, 1);
        b.wireSignal(core::SignalType::Audio, post, tap, true);
        b.wireSignal(core::SignalType::Audio, tap, out, true);

        b.addPresetManager(18.0f, 10.0f, 250.0f, 32.0f);
        b.addDiceButton(276.0f, 10.0f, 76.0f, 32.0f);
        b.addStatesAndMorpher(360.0f, 10.0f, 340.0f, 32.0f, true);
        b.addLabel(712.0f, 12.0f, 248.0f, 28.0f, west ? "WEST-COAST SKIFF" : "EAST-COAST SKIFF", 13.0f);

        b.addSectionPlate(18.0f, 52.0f, 944.0f, 200.0f, "INTERACTIVE 64-HP EURORACK");
        if (west)
            b.addRackWidget(34.0f, 82.0f, 912.0f, 158.0f, {"fac_buchla_lpg", "fac_fm2_plucker", "fac_spring_tank", "fac_tube_waveshaper"});
        else
            b.addRackWidget(34.0f, 82.0f, 912.0f, 158.0f, {"fac_poly_sub", "fac_dual_supersaw", "fac_cytomic_multimode", "fac_shimmer_fdn8"});

        b.addSectionPlate(18.0f, 266.0f, 944.0f, 298.0f, "MACRO PATCH CONTROLS & KEYBOARD");
        uint64_t k1 = 0, k2 = 0, k3 = 0, k4 = 0;
        if (west) {
            k1 = b.addKnob(34.0f, 298.0f, 88.0f, 96.0f, "FM AMT", osc, "fmAmount", 0.0f, 4.0f, 0.4f);
            k2 = b.addKnob(138.0f, 298.0f, 88.0f, 96.0f, "FOLDS", mid, "folds", 1.0f, 8.0f, 3.0f);
            k3 = b.addKnob(242.0f, 298.0f, 88.0f, 96.0f, "LPG CUT", post, "cutoffOrPitch", 60.0f, 12000.0f, 2200.0f, 0.4f, "Hz");
            k4 = b.addKnob(346.0f, 298.0f, 88.0f, 96.0f, "RING", post, "resOrRing", 0.0f, 1.0f, 0.45f);
        } else {
            k1 = b.addKnob(34.0f, 298.0f, 88.0f, 96.0f, "DETUNE", osc, "detune", 0.0f, 1.0f, 0.35f);
            k2 = b.addKnob(138.0f, 298.0f, 88.0f, 96.0f, "CUTOFF", mid, "cutoffHz", 80.0f, 16000.0f, 2800.0f, 0.4f, "Hz");
            k3 = b.addKnob(242.0f, 298.0f, 88.0f, 96.0f, "RESO", mid, "resonance", 0.0f, 0.95f, 0.38f);
            k4 = b.addKnob(346.0f, 298.0f, 88.0f, 96.0f, "SHIMMER", post, "mix", 0.0f, 1.0f, 0.36f);
        }
        b.addScope(450.0f, 298.0f, 360.0f, 96.0f, tap, "RACK OUTPUT SCOPE");
        b.addLevelMeter(824.0f, 298.0f, 122.0f, 96.0f, "OUT");
        b.addKeyboard(34.0f, 460.0f, 912.0f, 88.0f);

        b.generateFourBalancedStates({k1, k2, k3, k4});
        return true;
    }

    if (id == "datit_supersaw_vm" || id == "datit_pm_bell_lab") {
        const bool isSaw = (id == "datit_supersaw_vm");
        ShowcasePanelBuilder b(doc, reg);
        b.configureDocument(
            id,
            isSaw ? "Datit Supersaw Core Studio" : "Datit PM Bell & Tank",
            "Modular, Datit & Utilities (6E)",
            isSaw ? "Compiled Datit DSP Kernel" : "Datit Phase-Modulated Bell",
            isSaw ? "DatitSupersaw" : "DatitPmBell",
            isSaw ? "DTSW" : "DTPB",
            true, true, false, false,
            SceneSkinPreset::ObsidianCyan,
            "digital_rain_matrix",
            0xff0c111au,
            isSaw ? 0xff22d3eeu : 0xffa78bfau,
            980.0f, 560.0f);

        const uint64_t midiIn = b.addNode("core.midi_in", 40.0f, 140.0f);
        const uint64_t noteCv = b.addNode("midi.note_to_cv", 130.0f, 140.0f);
        const uint64_t core = b.addNode(isSaw ? "datit.supersaw_core" : "datit.pm_bell", 250.0f, 140.0f);
        const uint64_t env = b.addNode("mod.adsr", 250.0f, 260.0f);
        const uint64_t vca = b.addNode("util.gain", 380.0f, 140.0f);
        const uint64_t sat = b.addNode("datit.tape_saturation", 500.0f, 140.0f);
        const uint64_t fdn = b.addNode("fx.fdn_reverb", 700.0f, 140.0f);
        const uint64_t tap = b.addNode("util.scope_tap", 900.0f, 140.0f);
        const uint64_t out = b.addNode("core.audio_out", 1100.0f, 140.0f);

        b.setParam(core, "mix", 0.85f);
        b.setParam(vca, "gain", 0.0f);
        b.setParam(sat, "mix", 0.45f);
        b.setParam(fdn, "mix", 0.34f);

        b.wireSignal(core::SignalType::Midi, midiIn, noteCv, false);
        b.wirePort(core::SignalType::CV, noteCv, 0, core, 2);
        b.wirePort(core::SignalType::CV, noteCv, 2, env, 0);
        b.wirePort(core::SignalType::Audio, core, 0, vca, 0);
        b.wirePort(core::SignalType::CV, env, 0, vca, 1);
        b.wireSignal(core::SignalType::Audio, vca, sat, true);
        b.wireSignal(core::SignalType::Audio, sat, fdn, true);
        b.wireSignal(core::SignalType::Audio, fdn, tap, true);
        b.wireSignal(core::SignalType::Audio, tap, out, true);

        b.addPresetManager(18.0f, 10.0f, 250.0f, 32.0f);
        b.addDiceButton(276.0f, 10.0f, 76.0f, 32.0f);
        b.addStatesAndMorpher(360.0f, 10.0f, 340.0f, 32.0f, true);
        b.addLabel(712.0f, 12.0f, 248.0f, 28.0f, isSaw ? "DATIT VM  //  SUPERSAW" : "DATIT VM  //  PM BELL", 13.0f);

        b.addSectionPlate(18.0f, 52.0f, 376.0f, 248.0f, "DATIT BYTECODE KERNEL PARAMETERS");
        const uint64_t k1 = b.addKnob(34.0f, 84.0f, 96.0f, 98.0f, "PARAM 0", core, "p0", 0.0f, 1.0f, 0.5f);
        const uint64_t k2 = b.addKnob(152.0f, 84.0f, 96.0f, 98.0f, "PARAM 1", core, "p1", 0.0f, 1.0f, 0.5f);
        const uint64_t k3 = b.addKnob(270.0f, 84.0f, 96.0f, 98.0f, "CORE MIX", core, "mix", 0.0f, 1.0f, 0.85f);
        const uint64_t k4 = b.addKnob(34.0f, 194.0f, 96.0f, 98.0f, "TAPE SAT", sat, "p0", 0.0f, 1.0f, 0.5f);
        const uint64_t k5 = b.addKnob(152.0f, 194.0f, 96.0f, 98.0f, "FDN MIX", fdn, "mix", 0.0f, 1.0f, 0.34f);
        const uint64_t k6 = b.addKnob(270.0f, 194.0f, 96.0f, 98.0f, "OUTPUT", out, "gain", 0.0f, 1.5f, 0.92f);

        b.addSectionPlate(408.0f, 52.0f, 206.0f, 248.0f, "DATIT MACRO XY");
        b.addXyPad(420.0f, 86.0f, 182.0f, 198.0f, "DATIT P0 x P1", core, "p0", core, "p1");

        b.addSectionPlate(628.0f, 52.0f, 334.0f, 248.0f, "DATIT SPECTRUM & OUT");
        b.addSpectrum(644.0f, 84.0f, 244.0f, 200.0f, "KERNEL SPECTRUM");
        b.addLevelMeter(898.0f, 84.0f, 48.0f, 200.0f, "OUT");

        b.addSectionPlate(18.0f, 314.0f, 944.0f, 232.0f, "DATIT TIME-DOMAIN SCOPE & KEYBOARD");
        b.addScope(34.0f, 344.0f, 912.0f, 92.0f, tap, "SIMD / VM WAVEFORM");
        b.addKeyboard(34.0f, 446.0f, 912.0f, 88.0f);

        b.generateFourBalancedStates({k1, k2, k3, k4, k5, k6});
        return true;
    }

    if (id == "spectral_blur_shifter" || id == "broadcast_loudness_suite") {
        const bool isSpec = (id == "spectral_blur_shifter");
        ShowcasePanelBuilder b(doc, reg);
        b.configureDocument(
            id,
            isSpec ? "Spectral Blur & Freq Shifter" : "ITU-R BS.1770 Loudness Suite",
            "Modular, Datit & Utilities (6E)",
            isSpec ? "Spectral Smear + Hilbert Shifter" : "Broadcast LUFS & True Peak Suite",
            isSpec ? "SpecBlurShift" : "LufsSuite",
            isSpec ? "SPBS" : "LUFS",
            false, false, false, false,
            SceneSkinPreset::ObsidianCyan,
            isSpec ? "prism_dispersion" : "magnetic_flux_field",
            0xff0c121eu,
            isSpec ? 0xff22d3eeu : 0xff10b981u,
            980.0f, 540.0f);

        const uint64_t in = b.addNode("core.audio_in", 40.0f, 140.0f);
        const uint64_t st1 = b.addNode(isSpec ? "fx.spectral_blur" : "ana.lufs_meter", 240.0f, 140.0f);
        const uint64_t st2 = b.addNode(isSpec ? "fx.freq_shifter" : "ana.true_peak", 460.0f, 140.0f);
        const uint64_t st3 = b.addNode(isSpec ? "flt.stereo_width" : "fx.brickwall_limiter", 680.0f, 140.0f);
        const uint64_t tap = b.addNode("util.scope_tap", 900.0f, 140.0f);
        const uint64_t out = b.addNode("core.audio_out", 1100.0f, 140.0f);

        b.wireSignal(core::SignalType::Audio, in, st1, true);
        b.wireSignal(core::SignalType::Audio, st1, st2, true);
        b.wireSignal(core::SignalType::Audio, st2, st3, true);
        b.wireSignal(core::SignalType::Audio, st3, tap, true);
        b.wireSignal(core::SignalType::Audio, tap, out, true);

        b.addPresetManager(18.0f, 10.0f, 250.0f, 32.0f);
        b.addDiceButton(276.0f, 10.0f, 76.0f, 32.0f);
        b.addStatesAndMorpher(360.0f, 10.0f, 340.0f, 32.0f, true);
        b.addLabel(712.0f, 12.0f, 248.0f, 28.0f, isSpec ? "SPECTRAL SHIFT" : "BS.1770 LUFS METER", 13.0f);

        b.addSectionPlate(18.0f, 52.0f, 596.0f, 248.0f, isSpec ? "SPECTRAL BLUR & HILBERT SHIFT" : "LOUDNESS TARGET & CEILING");
        uint64_t k1 = 0, k2 = 0, k3 = 0, k4 = 0;
        if (isSpec) {
            k1 = b.addKnob(34.0f, 84.0f, 94.0f, 98.0f, "BLUR MIX", st1, "mix", 0.0f, 1.0f, 0.45f);
            k2 = b.addKnob(152.0f, 84.0f, 94.0f, 98.0f, "SHIFT HZ", st2, "shiftHz", -500.0f, 500.0f, 35.0f, 1.0f, "Hz");
            k3 = b.addKnob(34.0f, 194.0f, 94.0f, 98.0f, "SHIFT MIX", st2, "mix", 0.0f, 1.0f, 0.55f);
            k4 = b.addKnob(152.0f, 194.0f, 94.0f, 98.0f, "WIDTH", st3, "width", 0.0f, 2.0f, 1.3f);
            b.addXyPad(276.0f, 86.0f, 318.0f, 198.0f, "SHIFT HZ x BLUR MIX", st2, "shiftHz", st1, "mix");
        } else {
            k1 = b.addKnob(34.0f, 84.0f, 118.0f, 98.0f, "TARGET LUFS", st1, "targetLufs", -24.0f, -6.0f, -14.0f, 1.0f, "LUFS");
            k2 = b.addKnob(174.0f, 84.0f, 118.0f, 98.0f, "PEAK HOLD", st2, "holdSec", 0.2f, 5.0f, 2.0f, 1.0f, "s");
            k3 = b.addKnob(314.0f, 84.0f, 118.0f, 98.0f, "GAIN dB", st3, "gainDb", -12.0f, 18.0f, 0.0f, 1.0f, "dB");
            k4 = b.addKnob(454.0f, 84.0f, 118.0f, 98.0f, "CEILING", st3, "ceilingDb", -6.0f, -0.1f, -1.0f, 1.0f, "dB");
            b.addSlider(34.0f, 198.0f, 560.0f, 86.0f, false, "LIMITER RELEASE", st3, "releaseMs", 10.0f, 500.0f, 65.0f);
        }

        b.addSectionPlate(628.0f, 52.0f, 334.0f, 248.0f, "SPECTRUM & METERING");
        b.addSpectrum(644.0f, 84.0f, 244.0f, 200.0f, "SIGNAL SPECTRUM");
        b.addLevelMeter(898.0f, 84.0f, 48.0f, 200.0f, "OUT");

        b.addSectionPlate(18.0f, 314.0f, 944.0f, 212.0f, "WAVEFORM ANALYZER");
        b.addScope(34.0f, 344.0f, 912.0f, 166.0f, tap, "PHASE & AMPLITUDE TRACE");

        b.generateFourBalancedStates({k1, k2, k3, k4});
        return true;
    }

    return false;
}

} // namespace plugit::model::detail
