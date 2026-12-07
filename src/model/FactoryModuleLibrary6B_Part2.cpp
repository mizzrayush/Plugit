#include "plugit/model/FactoryModuleLibrary6B.h"

namespace plugit::model {

void appendFactorySpecsPart2(std::vector<FactoryModuleSpec>& out)
{
    auto add = [&](const char* id, const char* name, const char* cat, const char* desc,
                   const char* pri, const char* sec, std::vector<std::string> tags, bool rack,
                   const char* packId, const char* packName, int hp, uint32_t col, const char* glyph) {
        out.push_back(FactoryModuleSpec{id, name, cat, desc, pri, sec, std::move(tags), rack, packId, packName, hp, col, glyph});
    };

    // Pack 3 (17..24): Spatial Reverbs & Clouds
    add("fac_cathedral_ir", "Partitioned Cathedral Hall", "Spatial FX",
        "Uniform partitioned stereo convolution engine preloaded with hall IR.",
        "fx.convolver", "fx.early_reflections", {"rack", "reverb", "convolver"}, true,
        "pack_spatial", "Spatial Reverbs & Ambient Clouds", 16, 0xff22d3eeu, "IR8");
    add("fac_shimmer_space_tank", "Shimmer Space Tank", "Spatial FX",
        "8-line Hadamard shimmer feedback network cascaded into lush concert tank.",
        "fx.shimmer_fdn", "fx.fdn_reverb", {"rack", "reverb", "shimmer"}, true,
        "pack_spatial", "Spatial Reverbs & Ambient Clouds", 16, 0xff818cf8u, "SHM");
    add("fac_shimmer_fdn8", "Octave FDN + Studio Plate", "Spatial FX",
        "Spectral pitch-shimmer tank layered with silky figure-8 plate reflections.",
        "fx.shimmer_reverb", "fx.plate_reverb", {"rack", "reverb", "shimmer"}, true,
        "pack_spatial", "Spatial Reverbs & Ambient Clouds", 16, 0xffa78bfau, "FDN");
    add("fac_emt_plate", "EMT Studio Plate", "Spatial FX",
        "Dense figure-8 diffused EMT plate tank for lush vocal and snare tails.",
        "fx.plate_reverb", "flt.tilt_eq", {"rack", "plate", "reverb"}, true,
        "pack_spatial", "Spatial Reverbs & Ambient Clouds", 14, 0xff38bdf8u, "PLT");
    add("fac_spring_tank", "12-Stage Spring Tank", "Spatial FX",
        "Cascaded Schroeder allpass chirp dispersion recreating dub spring tanks.",
        "fx.spring_reverb", "fx.tape_echo", {"rack", "spring", "dub"}, true,
        "pack_spatial", "Spatial Reverbs & Ambient Clouds", 14, 0xfff59e0bu, "SPG");
    add("fac_paul_stretch", "PaulStretch Ambient Cloud", "Spectral FX",
        "Overlap-add phase-randomized extreme spectral time-stretch drone module.",
        "fx.paul_stretch", "fx.spectral_freeze_pro", {"rack", "spectral", "ambient"}, true,
        "pack_spatial", "Spatial Reverbs & Ambient Clouds", 16, 0xff06b6d4u, "PLS");
    add("fac_granular_halo", "Frozen Granular Halo", "Spatial FX",
        "Micro-grain stereo dispersion feeding classic hall reverb bloom.",
        "fx.granular_clouds", "fx.reverb", {"rack", "granular", "cloud"}, true,
        "pack_spatial", "Spatial Reverbs & Ambient Clouds", 14, 0xff67e8f9u, "CLD");
    add("fac_reverse_swell", "Reverse Bloom & Gate Tank", "Spatial FX",
        "Pre-riser reverse reverb envelope feeding punchy 80s gated stereo room.",
        "fx.reverse_reverb", "fx.gated_reverb", {"rack", "reverse", "gated"}, true,
        "pack_spatial", "Spatial Reverbs & Ambient Clouds", 14, 0xfff472b6u, "REV");

    // Pack 4 (25..32): Tape Echo & Lo-Fi Color
    add("fac_tape_echo_rack", "Tape Echo Rack", "Lo-Fi & Tape",
        "Warm multi-head saturated tape delay feeding analog spring dispersion tank.",
        "fx.tape_echo", "fx.spring_reverb", {"rack", "tape", "echo", "delay"}, true,
        "pack_tape_delays", "Tape Echo & Lo-Fi Color", 16, 0xfff59e0bu, "TPE");
    add("fac_tape_damage_echo", "Tape Damage & Space Echo", "Lo-Fi & Tape",
        "Magnetic splice dropouts, hysteresis saturation, and multi-head tape echo.",
        "fx.tape_damage", "fx.tape_echo", {"rack", "tape", "lofi"}, true,
        "pack_tape_delays", "Tape Echo & Lo-Fi Color", 16, 0xffd97706u, "LOF");
    add("fac_ping_pong_tempo", "Tempo Ping-Pong + Chorus", "Delays",
        "Host-locked stereo ping-pong delay widened through lush BBD chorus.",
        "fx.ping_pong_delay", "fx.chorus", {"rack", "delay", "stereo"}, true,
        "pack_tape_delays", "Tape Echo & Lo-Fi Color", 14, 0xff22d3eeu, "PPG");
    add("fac_multitap_delay", "4-Head Multi-Tap Matrix", "Delays",
        "Staggered stereo rhythmic tap delay damped by smooth analog lowpass.",
        "fx.multitap_delay", "flt.one_pole", {"rack", "delay", "rhythmic"}, true,
        "pack_tape_delays", "Tape Echo & Lo-Fi Color", 14, 0xff38bdf8u, "TAP");
    add("fac_bbd_ensemble", "BBD Analog Stereo Ensemble", "Modulation FX",
        "Creamy bucket-brigade modulated delay blended with 3-phase comb chorus.",
        "fx.bbd_delay", "fx.comb_chorus", {"rack", "chorus", "bbd"}, true,
        "pack_tape_delays", "Tape Echo & Lo-Fi Color", 14, 0xff818cf8u, "BBD");
    add("fac_beat_repeat_dub", "Beat Repeat Performance Looper", "Delays",
        "Synchronized stutter beat repeater backed by long 60-second stereo buffer.",
        "fx.beat_repeat", "fx.delay_line_stereo60", {"rack", "glitch", "delay"}, true,
        "pack_tape_delays", "Tape Echo & Lo-Fi Color", 14, 0xfff43f5eu, "RPT");
    add("fac_spectral_blur_cloud", "Spectral Blur Delay Wash", "Spectral FX",
        "STFT magnitude smear feeding stereo granular micro-delay clouds.",
        "fx.spectral_blur", "fx.granular_delay", {"rack", "spectral", "delay"}, true,
        "pack_tape_delays", "Tape Echo & Lo-Fi Color", 16, 0xffa78bfau, "BLR");
    add("fac_tremolo_rotary", "Dual Optical Tremolo & Horn", "Modulation FX",
        "Variable-shape optical stereo tremolo swirling into classic rotary speaker.",
        "fx.tremolo", "fx.rotary_speaker", {"rack", "tremolo", "rotary"}, true,
        "pack_tape_delays", "Tape Echo & Lo-Fi Color", 12, 0xff34d399u, "TRM");

    // Pack 5 (33..40): Spectral, Filter & Saturation
    add("fac_hilbert_shift", "Hilbert Barberpole Shifter", "Spectral FX",
        "12th-order matched quadrature SSB linear frequency shifter w/ barberpole FB.",
        "fx.freq_shifter", "fx.phaser_allpass", {"rack", "spectral", "shifter"}, true,
        "pack_spectral_sat", "Spectral, Filter & Saturation", 14, 0xffa78bfau, "SSB");
    add("fac_tube_waveshaper", "4x Waveshaper + Tube Sag", "Saturation",
        "4x oversampled nonlinear transfer shaper cascaded into triode tube sag.",
        "fx.waveshaper_curve", "fx.tube_amp", {"rack", "distortion", "tube"}, true,
        "pack_spectral_sat", "Spectral, Filter & Saturation", 14, 0xfffb923cu, "TUB");
    add("fac_vocoder_8", "8-Band Vocoder", "Spectral FX",
        "Classic analog-voiced 8-band spectral formant vocoder with resonant filter.",
        "fx.vocoder", "fx.spectral_filter", {"rack", "vocoder", "spectral"}, true,
        "pack_spectral_sat", "Spectral, Filter & Saturation", 16, 0xff22d3eeu, "VC8");
    add("fac_vocoder_16", "16-Band Channel Vocoder", "Spectral FX",
        "Log-spaced 16-band channel vocoder with spectral gate clarity enhancement.",
        "fx.vocoder_16", "fx.spectral_gate", {"rack", "vocoder", "spectral"}, true,
        "pack_spectral_sat", "Spectral, Filter & Saturation", 16, 0xff06b6d4u, "V16");
    add("fac_acid_303_drive", "Diode 303 Acid Resonator", "Filters",
        "Screaming TB-303 diode ladder squelch driven into asymmetric grit.",
        "flt.diode_ladder", "flt.dirty_drive", {"rack", "filter", "acid"}, true,
        "pack_spectral_sat", "Spectral, Filter & Saturation", 12, 0xff10b981u, "303");
    add("fac_cytomic_multimode", "Cytomic SVF + 4-Band EQ", "Filters",
        "Zero-delay feedback state-variable filter plus precision 4-band surgical EQ.",
        "flt.svf", "flt.parametric_eq4", {"rack", "filter", "eq"}, true,
        "pack_spectral_sat", "Spectral, Filter & Saturation", 14, 0xff38bdf8u, "SVF");
    add("fac_comb_resonator", "Tuned Comb + Thru-Zero Flanger", "Filters",
        "Pitch-trackable feedback comb resonator layered with stereo flanger.",
        "flt.tuned_comb_res", "fx.flanger", {"rack", "comb", "flanger"}, true,
        "pack_spectral_sat", "Spectral, Filter & Saturation", 14, 0xffc084fcu, "CMB");
    add("fac_bitcrush_cabinet", "Sample Reducer + Amp Cabinet", "Lo-Fi & Tape",
        "Zero-order sample-rate/bit decimation warmed through speaker cone IR.",
        "fx.bitcrusher_pro", "fx.cabinet_sim", {"rack", "lofi", "distortion"}, true,
        "pack_spectral_sat", "Spectral, Filter & Saturation", 12, 0xfff43f5eu, "BIT");
}

} // namespace plugit::model
