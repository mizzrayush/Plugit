#include "plugit/editor/LearnTutorialsCatalog.h"

namespace plugit::editor {

void appendTrack4To6Lessons(std::vector<LearnLesson>& out)
{
    auto add = [&](int num, const char* id, const char* track, const char* title, const char* summary,
                   const char* focus, const char* comp, bool inst, bool poly, bool par,
                   std::vector<std::string> steps) {
        out.push_back(LearnLesson{num, id, track, title, summary, focus, comp, inst, poly, par, std::move(steps)});
    };

    // Track 4: Polyphony & Parallel Copies (24..30)
    const char* t4 = "4. Polyphony & Parallel Copies";
    add(24, "L24_poly_32v", t4, "32-Voice Polyphonic Module Architecture",
        "Run full modular subgraphs up to 32 simultaneous zero-alloc voices with automatic idle sleep culling.",
        "mod.poly_module", "osc.supersaw", true, true, false,
        {"Open Node Inspector on mod.poly_module to reveal the 32-cell live Polyphony Telemetry Matrix.",
         "Play dense 10-finger piano chords with sustain pedal and watch voice LEDs turn Cyan (Active) -> Amber (Release).",
         "Notice how silent voices auto-sleep below -96 dBFS so CPU scales strictly with audible voices.",
         "Double-click mod.poly_module to inspect or customize its internal per-voice synth subgraph."});
    add(25, "L25_steal_mono", t4, "Mono Note Priority & Steal Modes",
        "Configure Last/Lowest/Highest legato priorities vs. Oldest/Quietest release-aware voice stealing.",
        "mod.poly_module", "poly.voices", true, true, false,
        {"Set Voices to 1 inside mod.poly_module and play overlapping trills to compare Last vs. Lowest priority.",
         "Set Voices to 4 and hold a chord while triggering fifth/sixth notes to test Release-First stealing.",
         "Connect poly.voices inside the subgraph to scale voice gain smoothly with active voice count.",
         "Observe zero audio clicks or stuck tails when voices cycle cleanly."});
    add(26, "L26_parallel_32x", t4, "32x Parallel Unison Stack Container",
        "Instantiate 1..32 parallel copies of any effect or oscillator chain for massive unison width.",
        "mod.parallel_module", "poly.voice_stack", false, false, true,
        {"Raise Copies from 4 -> 12 on mod.parallel_module and dial Spread to 0.45.",
         "Inspect the Inspector Telemetry Matrix to verify individual parallel copy peak bars light up.",
         "Insert poly.voice_stack inside the parallel subgraph to drive distinct per-copy detune and pan.",
         "Adjust Gain compensation automatically to keep stacked output headroom cleanly balanced."});
    add(27, "L27_voice_stack", t4, "Harmonic Spread via poly.voice_stack",
        "Emit deterministic normalized copy index, bipolar spread, stereo pan, and harmonic pitch offsets.",
        "poly.voice_stack", "osc.basic", true, false, true,
        {"Dive inside a Parallel or Poly container hosting poly.voice_stack and osc.basic.",
         "Wire detuneCv -> oscillator pitch modulation for instant super-saw harmonic thickening.",
         "Wire panCv -> stereo balancer so odd/even copies fan symmetrically across L/R field.",
         "Automate parent Spread knob live in Scene Studio to morph mono leads into wall-of-sound pads."});
    add(28, "L28_oversample", t4, "Polyphase 2x / 4x Nonlinear Oversampling",
        "Apply zero-alloc HIIR half-band polyphase upsampling/downsampling around heavy nonlinear modules.",
        "mod.module", "fx.wavefolder_pro", false, false, false,
        {"Hold a high C5 note through fx.wavefolder_pro at 1x rate and listen closely for harsh foldback aliasing.",
         "Switch parent mod.module Oversampling from 1x -> 4x in the Node Inspector.",
         "Notice how Nyquist foldback artifacts vanish cleanly while preserving bright analog bite.",
         "Confirm zero extra heap allocations happen when toggling oversampling multipliers cleanly."});
    add(29, "L29_panic_safety", t4, "MIDI Panic & Stuck-Note Protection",
        "Recover instantaneously from hung notes or infinite sustains across all 32 pre-allocated polyphonic voices.",
        "poly.voices", "mod.poly_module", true, true, false,
        {"Hold notes with sustain latch or long 8-second release tails.",
         "Click the MIDI Panic button in mod.poly_module's Inspector panel.",
         "Watch all 32 voice LEDs return immediately to dark idle state with clean tail fade.",
         "Verify subsequent notes retrigger normally from clean voice pool slots."});
    add(30, "L30_clickless_en", t4, "Clickless 5ms Module Enable Automation",
        "Bypass/Enable complex FX containers on-the-fly in DAW automation lanes with zero zipper pops.",
        "mod.module", "fx.shimmer_fdn", false, false, false,
        {"Feed continuous harmonic pads into mod.module hosting long fx.shimmer_fdn tails.",
         "Toggle the module Enable parameter rapidly in Inspector or Scene Studio toggle button.",
         "Observe smooth 5ms linear crossfade envelope ramping wet paths without audible clicks.",
         "Bind Enable to a Perform Mode toggle button mapped to DAW slot 1."});

    // Track 5: Wireless Buses & Subgraphs (31..37)
    const char* t5 = "5. Wireless Buses & Subgraphs";
    add(31, "L31_global_audio", t5, "Global Audio Send & Return Aux Buses",
        "Route master reverb/delay aux sends globally across graph hierarchy using lock-free typed BusBank slots.",
        "bus.send_audio", "bus.recv_audio", false, false, false,
        {"Set bus.send_audio and bus.recv_audio both to Slot Index 0.",
         "Verify zero cables connect sender to receiver yet wet reverb blooms cleanly into Master Out.",
         "Add a second bus.send_audio onto Slot 0 from another synth voice to verify N-to-1 wireless summing.",
         "Experiment with controlled feedback: notice deterministic 64-sample sub-block delay stability."});
    add(32, "L32_global_cv", t5, "Global Modulation Bus Matrix (Cross-Patch)",
        "Distribute master LFOs, MSEGs, or sidechain envelopes across every container without cable spaghetti.",
        "bus.send_cv", "bus.recv_cv", false, false, false,
        {"Transmit mod.lfo_wide onto Global CV Bus Slot 2.",
         "Pick up Slot 2 inside separate filter, wavetable, and Scene shader containers via bus.recv_cv.",
         "Adjust Gain trim locally on each receiver to invert or scale modulation depth.",
         "Save graph clarity on macro presets by replacing long cross-canvas CV lines with labeled buses."});
    add(33, "L33_local_sub", t5, "Container-Local Sub-Buses (sub.send/recv)",
        "Keep per-voice and per-module internal wireless modulation strictly isolated inside container scope.",
        "sub.send_cv", "sub.recv_cv", true, true, false,
        {"Place sub.send_cv and sub.recv_cv inside a 16-voice mod.poly_module subgraph.",
         "Route velocity/aftertouch onto local sub-bus Slot 1 to modulate internal waveshapers.",
         "Play overlapping notes at different velocities and confirm zero cross-voice CV bleed.",
         "Contrast local BusBank isolation against global bus.send_cv cross-patch sharing."});
    add(34, "L34_bus_midi", t5, "Wireless MIDI & Data Trigger Routing",
        "Broadcast MIDI note streams and Data clock Bangs wirelessly to multiple layered synth destinations.",
        "bus.send_midi", "bus.recv_midi", true, false, false,
        {"Send Euclidean/Arp MIDI notes into bus.send_midi Channel 3.",
         "Split Channel 3 into Bass and Bell synths on separate parts of the canvas using bus.recv_midi.",
         "Repeat pattern with bus.send_data / bus.recv_data to sync pattern resets globally.",
         "Confirm sample-accurate MIDI timestamps are preserved across lock-free BusBank transfers."});
    add(35, "L35_bus_scene", t5, "Typed SceneObject / Material / Surface Buses",
        "Stream live procedural 3D meshes, PBR materials, and surface shader fields wirelessly between Scene nodes.",
        "bus.send_scene_object", "bus.recv_scene_object", false, false, false,
        {"Wire procedural scene3d.shape geometry into bus.send_scene_object.",
         "Receive on bus.recv_scene_object feeding a scene3d.view camera renderer.",
         "Transmit audio-reactive PBR roughness/metallic maps via bus.send_scene_material.",
         "Preview live 3D visual changes smoothly inside Scene Studio Perform Mode."});
    add(36, "L36_encapsulate", t5, "Encapsulate Selection & Dynamic Subgraph Ports",
        "Bundle complex patch islands into reusable mod.subgraph blocks with custom ordered I/O pins.",
        "mod.subgraph", "sub.send_audio", false, false, false,
        {"Select a filter + saturator chain -> right-click -> Group into Subgraph.",
         "Open Node Inspector -> Subgraph Ports to rename or reorder audio/CV pins.",
         "Connect sub.send_audio internally to route dry/wet monitor taps cleanly.",
         "Duplicate the encapsulated subgraph rapidly to build symmetric dual-mono or mid/side chains."});
    add(37, "L37_plugmod_pack", t5, "Packaging Reusable .plugmod & .plugmodpack",
        "Bundle custom modules, subgraphs, and curated preset banks into checksummed distributable archives.",
        "mod.module", "fx.tape_echo", false, false, false,
        {"Select or build any custom mod.module / mod.subgraph container.",
         "Open File -> Module Packager (or click Pack Module) to author metadata, version, and author info.",
         "Export as .plugmod (single archive), .plugmodpack (team pack), or .plugmprst preset bank.",
         "Verify FNV-1a checksum integrity protection safely validates imported archives on reload."});

    // Track 6: Distortion, Dynamics & Mastering (38..45)
    const char* t6 = "6. Distortion, Dynamics & Mastering";
    add(38, "L38_waveshaper", t6, "4x Oversampled Waveshaper Transfer Curve",
        "Compare symmetrical Tanh, asymmetric tube, Chebyshev harmonic, and rectifier waveshaping interactively.",
        "fx.waveshaper_curve", "fx.clipper_soft", false, false, false,
        {"Drag across fx.waveshaper_curve inline transfer curve display to set Drive cleanly.",
         "Observe zero-crossing quadrants show exact input->output saturation mapping.",
         "Place sys.dc_blocker_pro afterward whenever biasing even-harmonic asymmetric curves.",
         "Compare raw waveshaper bite vs. gentle master polish into fx.clipper_soft."});
    add(39, "L39_tube_sag", t6, "Vacuum Tube Triode Stage & PSU Sag",
        "Emulate triode grid-conduction warmth and power-supply voltage sag compression on hot transients.",
        "fx.tube_amp", "fx.tape_sat", false, false, false,
        {"Push Pre Gain while listening to electric pianos or bass plucks thicken with 2nd harmonics.",
         "Raise PSU Sag to compress sharp initial transients smoothly into glowing tube sustain.",
         "Cascade into fx.cabinet_sim or fx.tape_sat for authentic analog console coloration.",
         "Verify level-matched tone using fx.auto_gain so distortion doesn't fool loudness perception."});
    add(40, "L40_tape_hyst", t6, "Magnetic Tape Hysteresis & Flutter",
        "Model iron-oxide coercivity saturation, subtle high-frequency compression, and capstan wow/flutter.",
        "fx.tape_sat", "fx.tape_echo", false, false, false,
        {"Dial Bias and Saturation to round off brittle digital synth transients pleasantly.",
         "Add subtle Wow/Flutter (0.15) to impart organic vintage pitch instability on sustained keys.",
         "Pair fx.tape_sat with fx.tape_echo for a cohesive analog studio reel-to-reel vibe.",
         "Compare dry digital saw vs. tape-saturated warmth on ana.spectrum_fft."});
    add(41, "L41_multiband_3", t6, "3-Band Linkwitz-Riley Multiband Compressor",
        "Split mastering buses with phase-coherent LR4 crossovers for independent Low/Mid/High dynamics.",
        "fx.multiband_comp", "fx.upward_comp", false, false, false,
        {"Set Low Split near 180 Hz and High Split near 3.2 kHz for rock-solid mix control.",
         "Clamp loose sub-bass peaks independently while keeping midrange vocals punchy.",
         "Apply gentle parallel upward compression via fx.upward_comp to highlight quiet room sparkle.",
         "Verify flat crossover summation when all three band gains sit at unity."});
    add(42, "L42_transient", t6, "Differential Attack/Sustain Transient Shaper",
        "Enhance drum crack or tighten muddy room sustains independently of absolute threshold level.",
        "fx.transient_shaper", "ana.transient_track", false, false, false,
        {"Feed live drum loops into fx.transient_shaper and boost Attack to +0.55.",
         "Pull Sustain slightly negative (-0.30) to gate ringing tom/room clutter cleanly.",
         "Monitor ana.transient_track CV outputs to drive dynamic filter brightness on snare hits.",
         "Bypass briefly to appreciate snap restoration without raising overall peak ceiling."});
    add(43, "L43_sidechain", t6, "4-Bus Sidechain Ducker & De-Esser",
        "Key tight EDM pumping duckers or clean vocal de-essing from any DAW Sidechain bus (1..4).",
        "fx.sidechain_ducker", "fx.deesser", false, false, false,
        {"Route a rhythmic kick drum or DAW Sidechain Bus into fx.sidechain_ducker keyIn.",
         "Dial Threshold and fast Attack with BPM-timed Release so pads breathe musically around kicks.",
         "Use fx.deesser tuned near 6.8 kHz on bright lead synths or vocal tracks to tame harsh 'S' spikes.",
         "Export as VST3 with 4 Sidechain buses cleanly recognized by DAWs and Pluginval L10."});
    add(44, "L44_lufs_tp", t6, "ITU BS.1770 LUFS & 4x True-Peak Metering",
        "Measure K-weighted integrated/momentary loudness and 4x oversampled inter-sample true peaks (dBTP).",
        "ana.lufs_meter", "ana.true_peak", false, false, false,
        {"Insert ana.lufs_meter + ana.true_peak on the final output chain before Core Audio Out.",
         "Drive hot limiting and watch ana.true_peak catch inter-sample overshoots missed by sample meters.",
         "Check streaming target compliance around -14 LUFS Momentary and <= -1.0 dBTP.",
         "Also check ana.correlation to verify mono fold-down stays solidly positive."});
    add(45, "L45_limiter_eq", t6, "Mastering Chain: 10-Band EQ + Brickwall Limiter",
        "Sculpt final mix balance across 10 ISO octaves and finish with transparent lookahead peak limiting.",
        "fx.brickwall_limiter", "flt.graphic_eq10", false, false, false,
        {"Inspect flt.graphic_eq10 live biquad |H(w)| Bode plot directly inside its node box.",
         "Make subtle +/- 1.5 dB tonal trims at 62 Hz, 500 Hz, and 8 kHz.",
         "Set fx.brickwall_limiter Ceiling to -0.3 dB and raise Input Drive smoothly.",
         "Finish with sys.dither_tpdf if targeting 16-bit PCM bounce fidelity."});
}

} // namespace plugit::editor
