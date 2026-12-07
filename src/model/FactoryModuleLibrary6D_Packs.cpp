#include "plugit/model/FactoryModuleLibrary6B.h"

namespace plugit::model {

void appendFactorySpecsPart3(std::vector<FactoryModuleSpec>& out)
{
    auto add = [&](const char* id, const char* name, const char* cat, const char* desc,
                   const char* pri, const char* sec, std::vector<std::string> tags, bool rack,
                   const char* packId, const char* packName, int hp, uint32_t col, const char* glyph) {
        out.push_back(FactoryModuleSpec{id, name, cat, desc, pri, sec, std::move(tags), rack, packId, packName, hp, col, glyph});
    };

    // Pack 6 (41..48): Dynamics & Mastering Strips
    add("fac_lr4_mastering", "3-Band LR4 Mastering Strip", "Mastering",
        "Phase-coherent 3-band Linkwitz-Riley compressor paired with 4-band parametric EQ.",
        "fx.multiband_comp", "flt.parametric_eq4", {"rack", "mastering", "dynamics"}, true,
        "pack_mastering", "Dynamics & Mastering Strips", 16, 0xff38bdf8u, "LR4");
    add("fac_sidechain_ducker", "Sidechain Pumping Ducker", "Dynamics",
        "External-key rhythmic pump compressor with ITU BS.1770 loudness monitor.",
        "fx.sidechain_ducker", "ana.lufs_meter", {"rack", "sidechain", "dynamics"}, true,
        "pack_mastering", "Dynamics & Mastering Strips", 14, 0xff22d3eeu, "DUK");
    add("fac_ott_glue", "OTT Multiband + Brickwall", "Mastering",
        "Upward/downward multiband glue compression feeding true-peak safety ceiling.",
        "fx.ott_multiband", "sys.safety_limiter", {"rack", "ott", "mastering"}, true,
        "pack_mastering", "Dynamics & Mastering Strips", 14, 0xfff59e0bu, "OTT");
    add("fac_brickwall_limiter", "Brickwall True-Peak Limiter", "Mastering",
        "Zero-overshoot lookahead peak limiter with real-time dBTP output telemetry.",
        "fx.brickwall_limiter", "ana.true_peak", {"rack", "limiter", "mastering"}, true,
        "pack_mastering", "Dynamics & Mastering Strips", 12, 0xfff43f5eu, "LIM");
    add("fac_transient_punch", "Transient Attack & VCA Punch", "Dynamics",
        "Differential attack/sustain transient shaper feeding console VCA compressor.",
        "fx.transient_shaper", "fx.compressor", {"rack", "dynamics", "drums"}, true,
        "pack_mastering", "Dynamics & Mastering Strips", 14, 0xfffb923cu, "TRN");
    add("fac_parallel_crush", "Parallel Upward Crush Strip", "Saturation",
        "Upward NY-style parallel compression blended into gentle analog soft clip.",
        "fx.upward_comp", "fx.clipper_soft", {"rack", "dynamics", "crush"}, true,
        "pack_mastering", "Dynamics & Mastering Strips", 12, 0xffd97706u, "CRS");
    add("fac_deesser_vocal", "Precision De-Esser & 10-Band EQ", "Mastering",
        "Sidechain sibilance reducer coupled with 10-band octave graphic EQ.",
        "fx.deesser", "flt.graphic_eq10", {"rack", "vocal", "eq"}, true,
        "pack_mastering", "Dynamics & Mastering Strips", 14, 0xff10b981u, "ESS");
    add("fac_expander_gate", "Noise Gate & Dynamic Expander", "Dynamics",
        "Clean studio upward expander followed by hysteresis attack/hold/release gate.",
        "fx.expander", "fx.gate", {"rack", "gate", "dynamics"}, true,
        "pack_mastering", "Dynamics & Mastering Strips", 12, 0xff94a3b8u, "GAT");

    // Pack 7 (49..56): Sequencers, Microtonal & Generative MIDI
    add("fac_turing_arp", "Polyrhythm Turing Arp", "Sequencers",
        "Locked/unlocked Turing shift register driving polyrhythmic arpeggio engine.",
        "midi.turing_machine", "midi.arp_pro", {"rack", "generative", "arp", "midi"}, true,
        "pack_sequencers", "Sequencers & Generative MIDI", 16, 0xffa78bfau, "ARP");
    add("fac_turing_quant", "Turing Machine Quantized Loop", "Generative MIDI",
        "8-bit shift-register melodic generator quantized into diatonic harmony.",
        "midi.turing_machine", "comp.harmony_quant", {"rack", "generative", "turing"}, true,
        "pack_sequencers", "Sequencers & Generative MIDI", 14, 0xff818cf8u, "TUR");
    add("fac_19edo_keys", "19-EDO Microtonal Keys", "Microtonal",
        "Interactive 19-EDO meantone keyboard paired with microtonal pitch quantizer.",
        "ui.scala_keyboard", "mod.quantizer_edo", {"rack", "microtonal", "edo"}, true,
        "pack_sequencers", "Sequencers & Generative MIDI", 18, 0xff2dd4bfu, "EDO");
    add("fac_tonnetz_lattice", "Tonnetz Chord Lattice Engine", "Composition",
        "Neo-Riemannian P/L/R triad walker outputting voice-led harmonic changes.",
        "comp.chord_lattice", "comp.voice_leader", {"rack", "chords", "composition"}, true,
        "pack_sequencers", "Sequencers & Generative MIDI", 16, 0xff22d3eeu, "TNZ");
    add("fac_groove_circle", "Polymetric Groove Circle", "Sequencers",
        "Dual-ring Euclidean polymetric clock and rhythmic trigger generator.",
        "comp.groove_circle", "seq.drum_grid8", {"rack", "euclidean", "sequencer"}, true,
        "pack_sequencers", "Sequencers & Generative MIDI", 16, 0xfff59e0bu, "GRV");
    add("fac_adaptive_score", "8-State Adaptive Score Director", "Composition",
        "Bar-quantized adaptive state crossfader with triggerable stinger bursts.",
        "comp.adaptive_music", "comp.chord_prog", {"rack", "adaptive", "game"}, true,
        "pack_sequencers", "Sequencers & Generative MIDI", 16, 0xff10b981u, "SCR");
    add("fac_euclidean_midi", "Euclidean Clock & Poly Trigger", "Sequencers",
        "Master tempo clock generating Euclidean accent & gate pattern streams.",
        "seq.master_clock", "midi.euclidean_midi", {"rack", "euclidean", "clock"}, true,
        "pack_sequencers", "Sequencers & Generative MIDI", 14, 0xfffb7185u, "EUC");
    add("fac_step_seq16_chord", "16-Step Sequencer + Harmonizer", "Sequencers",
        "16-step pitch/gate sequencer feeding intelligent scale chord voicer.",
        "seq.step_seq16", "midi.chord", {"rack", "sequencer", "chords"}, true,
        "pack_sequencers", "Sequencers & Generative MIDI", 16, 0xff38bdf8u, "S16");

    // Pack 8 (57..64): Eurorack CV, Wireless Buses & Utilities
    add("fac_eurorack_lfo_bank", "Eurorack LFO Bank", "Modulation CV",
        "Dual wide-range & quadrature polyphonic LFO modulation hub with phase offset.",
        "mod.lfo_wide", "mod.poly_lfo", {"rack", "cv", "lfo", "eurorack"}, true,
        "pack_modular_cv", "Eurorack CV & Utility Matrix", 14, 0xff82dca0u, "LFO");
    add("fac_vector_mix4", "4-Corner XY Vector Mixer", "Routing & Mixing",
        "Bilinear 4-stem XY morphing mixer driven cleanly by LFO or manual diamond pad.",
        "route.vector_mix4", "mod.lfo_wide", {"rack", "routing", "vector"}, true,
        "pack_modular_cv", "Eurorack CV & Utility Matrix", 16, 0xff22d3eeu, "VEC");
    add("fac_wireless_bus_pair", "Wireless Audio Send/Return Bus", "Wireless Buses",
        "Lock-free FNV-1a global Send/Receive stereo bus pair eliminating long cables.",
        "bus.send_audio", "bus.recv_audio", {"rack", "bus", "wireless"}, true,
        "pack_modular_cv", "Eurorack CV & Utility Matrix", 12, 0xff38bdf8u, "BUS");
    add("fac_parallel_stack32", "32x Parallel Unison Stack", "Containers",
        "Parallel 32-copy container with stereo pan spread and voice stack modulation.",
        "mod.parallel_module", "poly.voice_stack", {"rack", "parallel", "unison"}, true,
        "pack_modular_cv", "Eurorack CV & Utility Matrix", 14, 0xffa78bfau, "X32");
    add("fac_matrix_16x16", "16x16 Crosspoint Matrix", "Routing & Mixing",
        "High-density modular pin routing matrix with channel rotation and balance.",
        "route.matrix_16x16", "route.matrix_8x8", {"rack", "matrix", "routing"}, true,
        "pack_modular_cv", "Eurorack CV & Utility Matrix", 16, 0xfff59e0bu, "MTX");
    add("fac_chaos_mod_bank", "Lorenz Attractor + Dual Slew", "Modulation CV",
        "Organic 3D strange-attractor CV generator tamed through dual slew limiter.",
        "mod.chaos_lorenz", "mod.slew_limiter_pro", {"rack", "chaos", "cv"}, true,
        "pack_modular_cv", "Eurorack CV & Utility Matrix", 12, 0xff34d399u, "CHS");
    add("fac_mseg_env_bank", "MSEG Curve & DAHDSR Bank", "Modulation CV",
        "Drawable multi-stage envelope generator paired with studio DAHDSR shaper.",
        "mod.mseg_env", "mod.dahdsr", {"rack", "envelope", "cv"}, true,
        "pack_modular_cv", "Eurorack CV & Utility Matrix", 14, 0xfff472b6u, "ENV");
    add("fac_datit_custom_dsp", "Datit DSP Script + FFT Scope", "Custom DSP",
        "Programmable real-time Datit VM audio processor paired with FFT spectral analyzer.",
        "datit.vm", "ana.spectrum_fft", {"rack", "datit", "spectral"}, true,
        "pack_modular_cv", "Eurorack CV & Utility Matrix", 16, 0xff06b6d4u, "DAT");
}

const std::vector<FactoryPackSpec>& FactoryModuleLibrary6B::allPacks()
{
    static const std::vector<FactoryPackSpec> kPacks = []() {
        std::vector<FactoryPackSpec> packs = {
            {"pack_synths", "Synths and Vintage Keys", "Instruments",
             "8 polyphonic and vintage synth modules spanning Supersaw, 4-Op FM, Additive, Strings & Organ.",
             "Plugit Factory", "6.4.0", 0xff22d3eeu, {"rack", "synth", "poly"}, {}},
            {"pack_physical_drums", "Physical West-Coast and Drums", "Physical & Drums",
             "8 acoustic waveguide, West-Coast LPG wavefolder & analog 808/909 percussion modules.",
             "Plugit Factory", "6.4.0", 0xff10b981u, {"rack", "drums", "physical"}, {}},
            {"pack_spatial", "Spatial Reverbs and Ambient Clouds", "Spatial FX",
             "8 studio convolution, Hadamard shimmer, EMT plate, spring tank & PaulStretch ambient modules.",
             "Plugit Factory", "6.4.0", 0xff818cf8u, {"rack", "reverb", "spatial"}, {}},
            {"pack_tape_delays", "Tape Echo and Lo-Fi Color", "Tape & Delays",
             "8 magnetic tape echo, dropout, BBD chorus, beat repeat & multi-tap rhythmic delay modules.",
             "Plugit Factory", "6.4.0", 0xfff59e0bu, {"rack", "tape", "delay"}, {}},
            {"pack_spectral_sat", "Spectral Filter and Saturation", "Spectral & Dirt",
             "8 channel vocoders, Hilbert barberpole shifter, 4x tube shaper, 303 diode & ZDF filters.",
             "Plugit Factory", "6.4.0", 0xffa78bfau, {"rack", "spectral", "filter"}, {}},
            {"pack_mastering", "Dynamics and Mastering Strips", "Mastering",
             "8 phase-coherent LR4 multiband, OTT, brickwall limiter, transient shaper & ducking modules.",
             "Plugit Factory", "6.4.0", 0xff38bdf8u, {"rack", "mastering", "dynamics"}, {}},
            {"pack_sequencers", "Sequencers and Generative MIDI", "Sequencers",
             "8 Turing arpeggiators, Euclidean rhythm clocks, 19-EDO keys, Tonnetz lattice & chord voicers.",
             "Plugit Factory", "6.4.0", 0xfff472b6u, {"rack", "sequencer", "generative"}, {}},
            {"pack_modular_cv", "Eurorack CV and Utility Matrix", "Modular CV",
             "8 Eurorack LFO banks, Lorenz chaos, MSEG envelopes, vector mixers, wireless buses & Datit VM.",
             "Plugit Factory", "6.4.0", 0xff82dca0u, {"rack", "cv", "modular"}, {}},
        };
        for (const auto& sp : allSpecs()) {
            for (auto& pk : packs) {
                if (pk.packId == sp.packId) {
                    pk.moduleIds.push_back(sp.id);
                    break;
                }
            }
        }
        return packs;
    }();
    return kPacks;
}

} // namespace plugit::model
