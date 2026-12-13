#include "plugit/editor/LearnTutorialsCatalog.h"

namespace plugit::editor {

void appendTrack7To10Lessons(std::vector<LearnLesson>& out)
{
    auto add = [&](int num, const char* id, const char* track, const char* title, const char* summary,
                   const char* focus, const char* comp, bool inst, bool poly, bool par,
                   std::vector<std::string> steps) {
        out.push_back(LearnLesson{num, id, track, title, summary, focus, comp, inst, poly, par, std::move(steps)});
    };

    // Track 7: Convolver, Reverb & Spectral FX (46..53)
    const char* t7 = "7. Convolver, Reverb & Spectral FX";
    add(46, "L46_convolver", t7, "Zero-Latency Uniform Partitioned Convolver",
        "Convolve stereo audio through architectural acoustic spaces and amp cabinets using partitioned IRs.",
        "fx.convolver", "fx.ir_loader", false, false, false,
        {"Cycle IR Preset between Cathedral Hall, Guitar Cabinet, Early Reflections, Spring, and Reverse.",
         "Dial Pre-Delay to 18ms so dry note attacks stay crisp in front of stereo hall blooms.",
         "Verify zero-allocation processing across arbitrary buffer slices and 44.1k..192k sample rates.",
         "Compare fx.cabinet_sim behind distorted oscillators to tame fizzy upper-harmonic harshness."});
    add(47, "L47_fdn_plate", t7, "8-Line Hadamard FDN Concert & Studio Plate",
        "Diffuse dry instruments through orthogonal 8-line FDN halls and rapid-onset EMT figure-8 plates.",
        "fx.fdn_reverb", "fx.plate_reverb", false, false, false,
        {"Compare fx.fdn_reverb long lush concert diffusion vs. dense shiny fx.plate_reverb tails.",
         "Apply subtle Tank Modulation to blur metallic standing-wave resonances in sustain tails.",
         "Tune HF Damping near 0.40 for natural studio air absorption.",
         "Adjust Stereo Width cleanly and confirm smooth positive phase correlation."});
    add(48, "L48_shimmer_gate", t7, "Octave Shimmer & Gated 80s Reverb",
        "Create crystalline +12st octave shimmer clouds and explosive gated 80s drum room snaps.",
        "fx.shimmer_fdn", "fx.gated_reverb", false, false, false,
        {"Feed slow piano chords or plucked harp notes into fx.shimmer_fdn for angelic octave halos.",
         "Keep Decay around 0.84 and HF Damp near 0.35 for rich glowing pads without shrill build-up.",
         "Send punchy analog snare hits into fx.gated_reverb to audition 80s Phil-Collins style gates.",
         "Use Room Size on fx.gated_reverb to control exact gate hold duration before abrupt shutoff."});
    add(49, "L49_spec_freeze", t7, "STFT Phase Vocoder Spectral Freeze & Blur",
        "Capture instantaneous FFT spectral frames into infinite drones or smear transients via spectral blur.",
        "fx.spectral_freeze_pro", "fx.spectral_blur", false, false, false,
        {"Engage Freeze Gate > 0.5 mid-note to suspend harmonic partials indefinitely in time.",
         "Play contrasting chords underneath frozen textures to hear surreal polyharmonic drones.",
         "Dial fx.spectral_blur smoothly to transform percussive attacks into ambient watery washes.",
         "Monitor live 48-band magnitude response on ana.spectrum_fft."});
    add(50, "L50_spec_gate", t7, "FFT Spectral Denoiser & Frequency Bin Shifter",
        "Suppress noise floors bin-by-bin or linearly shift partial frequencies into alien metallic spectra.",
        "fx.spectral_gate", "fx.spectral_shift", false, false, false,
        {"Raise Threshold inside fx.spectral_gate to isolate bright harmonics from noisy ambience.",
         "Insert fx.spectral_shift and apply slight +/- bin shifts for eerie inharmonic sci-fi timbres.",
         "Notice how linear bin shifting breaks octave periodicity into clangorous metallic bells.",
         "Mix 25% shifted wet back against dry audio for thick detuned chorus sheen."});
    add(51, "L51_vocoder16", t7, "16-Band Analog Channel Vocoder",
        "Imprint formant envelopes of speech, beatboxing, or drums dynamically onto lush sawtooth chords.",
        "fx.vocoder_16", "osc.supersaw", true, false, false,
        {"Connect rich polyphonic osc.supersaw chords into carrierIn and rhythm/vocal audio into modulatorIn.",
         "Hold minor seventh chords while percussion modulates band envelopes across 16 log channels.",
         "Adjust Formant/Band Release speed to tune tight robotic staccato vs. smooth vocal choir.",
         "Blend subtle unvoiced high-band hiss for intelligible crisp consonant articulation."});
    add(52, "L52_pitch_gran", t7, "STFT Pitch Shifter & 4-Voice Granular Cloud",
        "Shift polyphonic audio +/- 24 semitones in real time or scatter audio across 4 pitched grains.",
        "fx.pitch_shifter_pro", "fx.granular_delay", false, false, false,
        {"Set fx.pitch_shifter_pro to +7 semitones (fifth) or +12 (octave) at 30% wet mix.",
         "Follow with fx.granular_delay tuned to 1.5x fifths for cascading atmospheric clouds.",
         "Raise Spray/Jitter to randomize grain start times for lush non-repeating shimmer.",
         "Automate Mix cleanly from Scene Studio during dramatic bridge swells."});
    add(53, "L53_phaser_ap", t7, "8-Stage Allpass Phaser & 4-Tap Ping-Pong",
        "Sweep bipolar resonant notches through 8 dispersive allpass stages into stereo multitap echoes.",
        "fx.phaser_allpass", "fx.multitap_delay", false, false, false,
        {"Sweep LFO Rate slowly around 0.25 Hz with Resonance 0.65 on fx.phaser_allpass.",
         "Flip Feedback polarity to compare warm even-harmonic sweep vs. hollow odd-notch phase.",
         "Feed phased electric piano/pad signals into fx.multitap_delay stereo bounce echoes.",
         "Sync tap spacing to dotted-8th rhythms around center mix melodies."});

    // Track 8: Samplers, Clips & Microtonal EDO (54..60)
    const char* t8 = "8. Samplers, Clips & Microtonal EDO";
    add(54, "L54_multi_zone", t8, "4-Zone Velocity-Layered Multi-Sampler",
        "Map acoustic/synthetic harmonic sample zones across MIDI velocity and keyboard pitch registers.",
        "sampler.multi_zone", "fx.plate_reverb", true, false, false,
        {"Trigger soft (vel < 60) vs. hard (vel > 100) notes on the keyboard strip to crossfade zones.",
         "Sweep Brightness and Attack in Inspector to tailor soft felt keys vs. bright bells.",
         "Watch pitch tracking adapt smoothly across multi-octave keyboard spans.",
         "Add subtle Plate Reverb for natural acoustic concert space."});
    add(55, "L55_clip_track", t8, "64-Slot Live Clip Track Launcher (8x8 Grid)",
        "Perform quantized live stems and phrase loops directly from an 8x8 interactive canvas matrix.",
        "sampler.clip_track", "seq.master_clock", true, false, false,
        {"Click any pad inside sampler.clip_track 8x8 grid to launch quantized live clip loops.",
         "Watch the live white dot highlight the active clip slot synced to BPM.",
         "Toggle Record arm to capture incoming synth loops cleanly on bar boundaries.",
         "Pair with route.crossfader_eq for seamless DJ-style stem transitions."});
    add(56, "L56_partials_res", t8, "64-Partial Spectral Resynthesis & Formant Stretch",
        "Stretch harmonic ratios non-linearly across 64 sinusoidal partials for crystalline bell morphs.",
        "sampler.partials", "fx.shimmer_fdn", true, false, false,
        {"Drag across sampler.partials inline harmonic bars to inspect active spectral partials.",
         "Push Stretch above 1.15x to detune upper harmonics upward into metallic glass chimes.",
         "Pull Stretch below 0.85x for compressed woody marimba-like overtones.",
         "Modulate Harmonics cutoff gently with an envelope follower."});
    add(57, "L57_slicer_loop", t8, "16-Slice Beat Slicer & SOS Tape Looper",
        "Chop drum/synth loops cleanly into 16 quantized beat slices and overdub onto continuous tape.",
        "sampler.slicer", "sampler.tape_looper", false, false, false,
        {"Feed step sequencer CV into sampler.slicer Position input to rearrange breakbeats live.",
         "Reverse individual slices or randomize slice playback order algorithmically.",
         "Overdub sliced phrases into sampler.tape_looper for evolving sound-on-sound Frippatronics.",
         "Slowly reduce Tape Looper Feedback below 0.85 to let older layers fade naturally."});
    add(58, "L58_edo_5_72", t8, "Microtonal EDO 5..72 Quantizer & Scala Keys",
        "Break free of 12-TET constraints using 5..72 Equal Divisions of the Octave and interactive Scala keys.",
        "mod.quantizer_edo", "ui.scala_keyboard", true, false, false,
        {"Click across individual microtonal steps inside ui.scala_keyboard inline canvas strip.",
         "Adjust EDO parameter between 12, 19-EDO (meantone fifths), 24-EDO (quarter-tones), and 31-EDO.",
         "Listen to unfamiliar yet beatless harmonic intervals emerging cleanly from pure DSP oscillators.",
         "Pair with midi.micro_tune_mpe to play microtonal polyphony on external VST3 MPE synths."});
    add(59, "L59_just_inton", t8, "5-Limit & 7-Limit Just Intonation Harmonies",
        "Eliminate acoustic beating in sustained chords by snapping pitches to exact pure integer ratios.",
        "mod.just_intonation", "mod.scala_mapper", true, false, false,
        {"Compare standard 12-TET major thirds (+14 cents sharp) against pure 5/4 Just Intonation thirds.",
         "Switch to 7-limit septimal tuning (7/4) for hauntingly pure barbershop/blues seventh chords.",
         "Route mod.scala_mapper before osc.basic inside polyphonic containers.",
         "Listen through headphones to hear phase-locked harmonic overtones lock seamlessly together."});
    add(60, "L60_pitch_expr", t8, "Portamento Pitch Glide & Expressive Vibrato",
        "Craft singing expressive mono/poly leads with legato portamento slew and delayed aftertouch vibrato.",
        "mod.pitch_glide", "mod.vibrato_expr", true, true, false,
        {"Chain midi.note_to_cv -> mod.pitch_glide -> mod.vibrato_expr -> osc.basic pitchMod.",
         "Set Glide Time near 85ms with Legato mode enabled for smooth vocal slides.",
         "Increase Aftertouch Depth on mod.vibrato_expr so held notes swell into warm vibrato.",
         "Combine with flt.formant_vowel for expressive solo synth vocals."});

    // Track 9: Generative MIDI, Clocks & Composition (61..67)
    const char* t9 = "9. Generative MIDI, Clocks & Composition";
    add(61, "L61_euclidean", t9, "Euclidean Polyrhythmic MIDI & Clock Generators",
        "Distribute K pulses maximally evenly across N rotating steps using Bjorklund integer geometry.",
        "midi.euclidean_midi", "seq.polyrhythm_clock", true, false, false,
        {"Set Steps = 16 and Pulses = 5 for classic Cuban Bossa/Son rhythmic asymmetry.",
         "Pair midi.euclidean_midi with seq.polyrhythm_clock running 3-against-4 meters.",
         "Rotate pattern phase incrementally per bar to vary downbeat accents seamlessly.",
         "Feed MIDI output simultaneously into percussive FM bells and sub bass."});
    add(62, "L62_turing_ca", t9, "Turing Machine & 1D Cellular Automata",
        "Generate evolving 8-bit shift-register loops and Rule-30/90/110 cellular automata melodies.",
        "midi.turing_machine", "midi.cellular_1d", true, false, false,
        {"Dial Prob to 0.65 to allow bits inside the 8-bit shift register to mutate gently.",
         "Raise Prob to 1.0 as soon as a hypnotic 8-note phrase emerges to lock it forever.",
         "Compare deterministic chaotic patterns from midi.cellular_1d Rules 30, 90, and 110.",
         "Quantize generated pitches cleanly through comp.harmony_quant into Dorian or Pentatonic."});
    add(63, "L63_step16_32", t9, "16/32-Step Sequencer & 8-Track Drum Grid",
        "Drive basslines and full 8-track GM percussion kits synced tightly to master/DAW clocks.",
        "seq.step_seq16", "seq.drum_grid8", true, false, false,
        {"Observe the live step cursor advance across the 16/32 inline velocity bars.",
         "Adjust Pattern Length (e.g., odd lengths like 13 or 11) against a 16-step seq.drum_grid8.",
         "Watch BD/SD/CH/OH/CP/LT/RM/CY drum triggers illuminate in real time.",
         "Lower Step Probability subtly below 1.0 for human-like spontaneous ghost notes."});
    add(64, "L64_comp_chords", t9, "Compositional Chord Progression & Counterpoint",
        "Auto-generate musical I-V-vi-IV, ii-V-I, and Coltrane changes with species counterpoint.",
        "comp.chord_prog", "comp.counterpoint", true, true, false,
        {"Select Progression Style (I-V-vi-IV, ii-V-I, Andalusian, or Coltrane) and Root Key.",
         "Route comp.chord_prog directly into 16-voice mod.poly_module for lush accompaniment.",
         "Play simple monophonic melodies through comp.counterpoint to hear contrary-motion harmony.",
         "Synchronize bar progressions cleanly to DAW host BPM."});
    add(65, "L65_voice_lead", t9, "Inversion Voicer, Clave & Walking Bassline",
        "Voice smooth minimal-jump inversions paired with Afro-Cuban claves and chromatic walking bass.",
        "comp.bassline_gen", "comp.rhythm_clave", true, false, false,
        {"Pair comp.bassline_gen alongside comp.rhythm_clave locked to the same key and scale.",
         "Hear walking bass target roots, thirds, fifths, and chromatic leading tones on beat 4.",
         "Use comp.voice_leader to automatically choose smooth chord inversions across bar changes.",
         "Explore comp.modal_interchange to borrow dramatic parallel minor/Lydian colors."});
    add(66, "L66_mpe_strum", t9, "MPE Round-Robin Router & Guitar Chord Strum",
        "Spread block chords dynamically across MPE channels 2..15 with realistic guitar strum stagger.",
        "midi.mpe_router", "midi.strum_engine", true, true, false,
        {"Feed block chords from keyboard or comp.chord_prog into midi.strum_engine.",
         "Adjust Strum Timing (15-35ms) and Alternate Up/Down direction for realistic guitar/harp rolls.",
         "Route strummed output into midi.mpe_router to give every string independent bend/timbre channels.",
         "Send into Karplus-Strong waveguide strings for breathtaking acoustic realism."});
    add(67, "L67_logic_gates", t9, "Boolean Gate Logic, Shift Register & Hysteresis",
        "Construct algorithmic clock dividers, XOR syncopations, JK flip-flops, and analog shift registers.",
        "logic.xor_gate", "logic.shift_reg8", false, false, false,
        {"Feed two integer clock dividers (e.g. /3 and /4) into logic.xor_gate.",
         "Patch the XOR output to trigger percussive pings or sample-and-hold latches.",
         "Use logic.shift_reg8 to echo incoming CV voltages across 8 stepped melodic canon taps.",
         "Clean noisy threshold crossings cleanly with data.hysteresis Schmitt trigger."});

    // Track 10: Scene Studio, Rack Canvas & Export (68..74)
    const char* t10 = "10. Scene Studio, Rack Canvas & Export";
    add(68, "L68_rack_19", t10, "19-Parameter Eurorack Canvas & Perform Undo",
        "Build virtual Eurorack panels inside Scene Studio exposing all 19 Rack Canvas parameters & live Perform Undo.",
        "mod.rack_canvas", "osc.basic", true, false, false,
        {"Switch to Scene tab -> select the RackCanvas widget -> inspect all 19 Rack parameters on the right.",
         "Tune Rows, HP per Row, Cable Alpha/Droop/Thickness, Snap-to-HP, and Perform permissions.",
         "Enter Perform Mode -> drag virtual catenary cables between jacks or add modules via + Mod.",
         "Press Ctrl+Z / Ctrl+Y inside Perform Mode to verify non-destructive RackCanvasUndoStack."});
    add(69, "L69_scene_2d", t10, "2D Procedural Scene Shaders & Interactive Zones",
        "Author real-time GLSL/procedural SDF visualizers, custom skins, and clickable hit zones in Scene Studio.",
        "scene.shader_code", "scene.zone", false, false, false,
        {"Open Scene tab -> choose from Obsidian/Brushed Aluminum/Carbon/Tactile Dark skins.",
         "Bind scene.shader_code uniforms to live Audio RMS or LFO modulation telemetry.",
         "Add interactive scene.zone overlays and XY Pads mapped simultaneously to dual DSP targets.",
         "Inspect Tab Groups & Show Toolbar options for polished multi-page commercial layouts."});
    add(70, "L70_scene_3d", t10, "3D PBR Materials, Lights & Composable Surfaces",
        "Build hardware-accelerated OpenGL 3D PBR visualizers reactively modulated by live audio streams.",
        "scene3d.view", "scene3d.material", false, false, false,
        {"Wire scene3d.shape + scene3d.material + scene3d.light into scene3d.view.",
         "Notice live 3D PBR sphere thumbnail rendering inside the canvas node box.",
         "Modulate surface metallic, roughness, or vertex displacement dynamically via audio RMS CV.",
         "Switch to Perform Mode (Ctrl+P) to interact with full smooth 60 FPS GPU rendering."});
    add(71, "L71_jolt_spatial", t10, "Jolt 3D Rigid-Body Physics & Binaural Spatial Audio",
        "Simulate real-time Jolt 3D rigid-body bounces driving spatialized binaural sound & synth triggers.",
        "scene3d.physics", "scene3d.sound", false, false, false,
        {"Inspect scene3d.physics world gravity, restitution, and rigid-body collider settings.",
         "Trigger impacts and watch colliding spheres generate Data bangs + 3D spatial azimuth/distance audio.",
         "Combine with QuickJS / Datit behavioral scripts for full audiovisual mini-instruments or games.",
         "Monitor binaural HRTF panning cleanly over studio headphones."});
    add(72, "L72_vst3_sandbox", t10, "Out-of-Process Sandboxed VST3 Plugin Hosting",
        "Load third-party VST3 instruments and effects inside crash-isolated out-of-process worker sandboxes.",
        "host.vst3", "route.dry_wet_pro", false, false, false,
        {"Open Settings -> VST3 Paths to scan external plugins; browse discovered plugins in Nodes Explorer.",
         "Drop host.vst3 onto the canvas and pick any scanned external VST3 or crash-test dummy.",
         "Toggle between Per-Plugin Isolation vs. SharedWorkerPool multiplexing modes in Settings.",
         "Trigger a simulated plugin crash and verify PlugitHostWorker auto-recovers without freezing Studio."});
    add(73, "L73_daw_128", t10, "Studio 128 DAW Slots vs. Exact Direct Export Params",
        "Understand Plugit's dual-mode ParameterRouter: 128 DAW slots in Studio vs. exact exported parameters.",
        "ui.widget_knob", "mod.module", true, false, false,
        {"Open Scene tab or Node Inspector -> bind Cutoff, Resonance, and Mix to DAW Slots 0, 1, 2.",
         "Notice Studio exposes up to 128 live hot-swappable slots for instant host automation.",
         "Verify how Direct Export compiles ONLY your exact bound parameters cleanly into ExportManifest.h.",
         "Save user presets and confirm DAW state save/restore recall stays deterministic."});
    add(74, "L74_export_l10", t10, "Direct Self-Contained VST3/CLAP Export & Pluginval L10",
        "Compile any modular instrument or effect patch into standalone VST3, CLAP, and Standalone binaries.",
        "mod.poly_module", "fx.convolver", true, true, false,
        {"Verify this complete Poly + Convolver + EQ patch plays smoothly via Audio Out and Front Panel.",
         "Open File -> Export Plugin... (or click Export in top bar) and select VST3 + CLAP + Standalone.",
         "Plugit selectively links ONLY the node types present in your patch for tiny ultra-fast binaries.",
         "Validate the exported .vst3 directly with Pluginval at Strictness Level 10 for commercial sign-off."});
    add(75, "L75_recorder", t10, "Runtime WAV Recorder: Arm, Punch & Take Files",
        "Capture the live graph to a 16/24/32f WAV on a worker thread without blocking the audio path.",
        "util.recorder", "util.gain", false, false, false,
        {"Wire an oscillator or audio source into util.recorder In 1..8 and raise Arm, then Record (or enable Follow Transport).",
         "Watch Recording, Elapsed, Remaining and Dropped pins update while the take writes in the background.",
         "Set Bit Depth and Channels, and use Punch Gate with a CV window for sample-accurate punch in/out.",
         "Press Stop, then Reveal File in the inline strip to open the finished WAV in your player."});
}

} // namespace plugit::editor
