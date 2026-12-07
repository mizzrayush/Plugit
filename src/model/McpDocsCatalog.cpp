#include "plugit/model/McpDocsIndex.h"

namespace plugit::model {

const std::vector<McpDatitProgramEntry>& McpDocsIndex::datitCatalog()
{
    static const std::vector<McpDatitProgramEntry> kPrograms = {
        {1,  "Chord Resonators",     "Resonators",  "root, mode, bpm, beats, decay, wet",               "6 tuned waveguide combs cycling I-vi-IV-V across 2 octaves"},
        {2,  "Resonator Bank",       "Resonators",  "note, decay, brightness, odd, wet",                "Harmonic string comb bank + feedback soft limiter"},
        {3,  "Scale Resonators",     "Resonators",  "root, mode, chord, decay, brightness, wet",        "8 scale-degree stereo resonant waveguides"},
        {4,  "Granular Cloud",       "Textures",    "size, spread, pitch, width, wet",                  "6 overlapping stereo delay grains (+/-oct / +5th)"},
        {5,  "Spectral Blur",        "Textures",    "blur, wet",                                        "spectral STFT bin-magnitude smear + PDC dry match"},
        {6,  "Superstretch",         "Textures",    "stretch, size, smear, hold, wet",                  "4-head overlap PaulStretch + random bin phase scatter"},
        {7,  "Freeze Reverb",        "Reverbs",     "hold, time, damping, wet",                         "8-line Hadamard FDN with infinite hold latch"},
        {8,  "Hall Reverb",          "Reverbs",     "time, size, damping, predelay, wet",               "8-line modulated FDN acoustic concert hall"},
        {9,  "Plate Reverb",         "Reverbs",     "predelay, decay, damping, size, wet",              "Dattorro figure-8 plate (4 APFs + 14 tank taps)"},
        {10, "Shimmer Reverb",       "Reverbs",     "decay, shimmer, damping, size, wet",               "4-line tank + +12st spectral feedback pitch shift"},
        {11, "Small Room",           "Reverbs",     "time, size, damping, wet",                         "4-line tight studio ambience tank"},
        {12, "Spring Reverb",        "Reverbs",     "decay, drip, tone, wet",                           "Stretched allpass chirp dispersion chain"},
        {13, "Beat Repeat",          "Delays",      "bpm, beats, repeat, decay",                        "Clock-locked micro-loop capture + decay"},
        {14, "Ducking Delay",        "Delays",      "time, feedback, tone, duck, wet",                  "Envelope-follower sidechained wet delay"},
        {15, "Multi-Tap Delay",      "Delays",      "time, feedback, spread, wet",                      "4 staggered stereo-panned taps w/ feedback"},
        {16, "Reverse Delay",        "Delays",      "time, feedback, wet",                              "Dual crossfaded reverse-read circular buffers"},
        {17, "Slapback",             "Delays",      "time, tone, level",                                "Single tape-damped rockabilly echo"},
        {18, "Tape Echo",            "Delays",      "time, feedback, wow, tone, wet",                   "Saturated tanh + interpolated wow flutter tape delay"},
        {19, "Tape Stop",            "Delays",      "stop, time",                                       "Continuous deceleration & motor spin-up"},
        {20, "Tempo Echo",           "Delays",      "bpm, beats, feedback, pingpong, tone, wet",        "Beat-synced ping-pong echo w/ 1-pole loop LPF"},
        {21, "Harmonizer",           "Pitch",       "voice1, voice2, level1, level2, width",            "2 stereo phase-vocoder pitch voices (43ms PDC)"},
        {22, "Micro Shift",          "Pitch",       "detune, gap, wet",                                 "Eventide-style stereo micro-pitch & Haas doubler"},
        {23, "Pitch Shifter",        "Pitch",       "semitones, wet",                                   "Phase-locked peak-tracking spectral shifter"},
        {24, "Sub Octave",           "Pitch",       "sub, tone, dry",                                   "Flip-flop zero-crossing -1 oct square divider + LPF"},
        {25, "Auto-Pan",             "Modulation",  "rate, depth, shape",                               "Equal-power LFO sine-to-square morph panner"},
        {26, "Chorus Ensemble",      "Modulation",  "rate, depth, shimmer, wet",                        "3-voice 120-deg dual-LFO analog string chorus"},
        {27, "Flanger",              "Modulation",  "rate, depth, feedback, wet",                       "Cubic-interpolated sub-5ms TZ flanger w/ bipolar FB"},
        {28, "Frequency Shifter",    "Modulation",  "shift, wet",                                       "Allpass Hilbert 90-deg quadrature SSB shifter"},
        {29, "Harmonic Tremolo",     "Modulation",  "rate, depth, split",                               "Linkwitz-Riley split alternating low/high tremolo"},
        {30, "Phaser",               "Modulation",  "rate, depth, feedback, center, wet",               "6-stage cascaded sweeping allpass notch filter"},
        {31, "Ring Modulator",       "Modulation",  "freq, drift, wet",                                 "Sine carrier multiplier w/ analog drift"},
        {32, "Rotary Speaker",       "Modulation",  "speed, drive, wet",                                "Split horn/drum inertia ramp + Doppler + AM swirl"},
        {33, "Vibrato",              "Modulation",  "rate, depth",                                      "Pure wet pitch-modulating cubic delay"},
        {34, "Wobble Filter",        "Modulation",  "bpm, beats, low, high, res, shape",                "Clock-synced SVF LPF dubstep sweep"},
        {35, "Auto-Wah",             "Filters",     "sensitivity, low, high, res, wet",                 "Envelope follower -> Bandpass SVF"},
        {36, "Cabinet",              "Filters",     "size, bright",                                     "Biquad speaker cone HPF/LPF/mid-notch body"},
        {37, "Comb Filter",          "Filters",     "pitch, feedback, damp, wet",                       "Fractional mtof-tuned damped feedback comb"},
        {38, "DJ Filter",            "Filters",     "filter, res",                                      "Zero-center deadband dual LP/HP DJ sweep"},
        {39, "State Variable Filter","Filters",     "cutoff, res, mode",                                "Trapezoidal ZDF Cytomic SVF (ic1, ic2)"},
        {40, "Three-Band EQ",        "Filters",     "low, mid, high, lowSplit, highSplit",              "Phase-coherent 24 dB/oct Linkwitz-Riley 3-band"},
        {41, "Tilt EQ",              "Filters",     "tilt, pivot",                                      "Complementary high/low shelf fulcrum"},
        {42, "Exciter",              "Distortion",  "freq, drive, amount",                              "HPF-isolated asymmetrical saturation mix-back"},
        {43, "Fuzz",                 "Distortion",  "fuzz, tone, level",                                "Asymmetric Germanium hard clip + LPF"},
        {44, "Harmonic Saturator",   "Distortion",  "second, third, fourth, drive",                     "Orthogonal Chebyshev T2/T3/T4 shaper + dcblock"},
        {45, "Octave Up",            "Distortion",  "octave, tone",                                     "Precision full-wave abs(x) + dcblock + tone"},
        {46, "Overdrive",            "Distortion",  "drive, tone, level",                               "TS-style mid-hump asymmetric diode clip + dry blend"},
        {47, "Sample Rate Reducer",  "Distortion",  "rate, bits, wet",                                  "Fractional S&H decimation + stepped bit quantizer"},
        {48, "Tube Saturation",      "Distortion",  "drive, bias, tone, level",                         "Biased grid-conduction triode transfer + dcblock"},
        {49, "Vinyl",                "Distortion",  "age, crackle, hiss, wet",                          "Band-limit EQ + wow drift + Poisson crackle + hiss"},
        {50, "Wavefolder",           "Distortion",  "drive, shape, tone, wet",                          "Buchla symmetric/biased fold() + tanh() + LPF"},
        {51, "Compressor",           "Dynamics",    "threshold, ratio, attack, release, knee, makeup",  "Log-domain feedforward soft-knee VCA compressor"},
        {52, "De-esser",             "Dynamics",    "freq, threshold, amount",                          "Sidechain bandpass sibilance dynamic bell ducking"},
        {53, "Ducker",               "Dynamics",    "amount, threshold, attack, release",               "External in3 sidechain envelope attenuator"},
        {54, "Multiband OTT",        "Dynamics",    "depth, speed, output",                             "3-band Linkwitz-Riley upward + downward comp"},
        {55, "Noise Gate",           "Dynamics",    "threshold, attack, hold, release, range",          "Look-smoothed Attack-Hold-Release expander gate"},
        {56, "Pump",                 "Dynamics",    "bpm, beats, depth, shape",                         "Host-tempo ducking curve volume shaper"},
        {57, "Trance Gate",          "Dynamics",    "bpm, pattern, depth, smooth",                      "8 preset 16-step bitmask patterns + slew"},
        {58, "Transient Shaper",     "Dynamics",    "attack, sustain",                                  "Differential fast/slow envelope follower multiplier"},
        {59, "Stereo Width",         "Utility",     "width, bass",                                      "M/S width scaler preserving mono bass < bass Hz"},
        {60, "Noise Colours",        "Oscillators", "colour, level, stereo",                            "Morphing White / Pink / Brown stereo noise"},
        {61, "PWM Square",           "Oscillators", "freq, width, pwm, rate, level",                    "Differential anti-aliased PolyBLEP saws w/ LFO"},
        {62, "Supersaw",             "Oscillators", "freq, detune, sides, width, level",                "7 stereo detuned PolyBLEP saws + JP center blend"},
        {63, "Ambient Drone",        "Generators",  "root, mode, change, drift, brightness, level",     "Autonomous 4-note chord pad (I-vi-IV-V) w/ drift"},
        {64, "Arpeggiator",          "Generators",  "bpm, root, mode, pattern, cutoff, decay, level",   "16th-note plucked arpeggio + root sub bass"},
        {65, "Bubbles",              "Generators",  "rate, size, rise, root, mode, level",              "4 stochastic pitch-chirping droplets in scale"},
        {66, "Drum Machine",         "Generators",  "bpm, pattern, swing, kick, snare, hats",           "16-step procedural FM/analog kick, snare & hats"},
        {67, "Music Box",            "Generators",  "bpm, root, mode, density, decay, level",           "Procedural chime melody + bass over I-vi-IV-V"},
        {68, "Bass Synth",           "Instruments", "note, gate, velocity, cutoff, envelope, res, glide","Saw + sub square -> 4-pole ladder LPF + punch"},
        {69, "FM Keys",              "Instruments", "note, gate, velocity, brightness, decay, level",   "Rhodes-voiced 2-operator bell tine + warm body"},
        {70, "Marimba",              "Instruments", "note, gate, velocity, decay, mallet, level",       "Struck modal rosewood bar (1x, ~4x, ~10x)"},
        {71, "Organ",                "Instruments", "note, gate, sub, main, fifth, octave, bright, chorus","5 harmonic drawbar groups + scanner chorus"},
        {72, "Pluck Synth",          "Instruments", "note, gate, velocity, cutoff, decay, res, level",  "PolyBLEP saw -> exponential decaying ZDF filter"},
        {73, "Soft Pad",             "Instruments", "note, gate, velocity, attack, release, cutoff, detune","3 detuned saws + sub sine -> warm slow ASR filter"}
    };
    return kPrograms;
}

const std::vector<McpCookbookEntry>& McpDocsIndex::cookbookCatalog()
{
    static const std::vector<McpCookbookEntry> kBooks = {
        {"poly_subtractive", "Polyphonic Subtractive Synth Architecture", "Instruments",
         "Canonical 8-voice subtractive signal chain with clickless VCA & dual-mode DAW exposure.",
         "core.midi_in -> mod.poly_module [poly.voice_info -> osc.basic + osc.sub -> flt.moog_ladder_nl -> util.gain (gain=0, mod.adsr->modCv) -> poly.audio_out] -> util.scope_tap -> core.audio_out",
         "Never leave VCA static gain >= 0.35 when driven by ADSR (causes constant bleed)."},

        {"sub_block_clock_safe", "Sub-Block Zero-Loss Clock & Trigger Gating", "Sequencing",
         "Bridge event-domain clock bangs safely across 64-sample sub-blocks into CV envelopes.",
         "data.metro -> conv.data_to_cv (smoothMs=0..2ms) -> mod.adsr (gateCv) OR use seq.step_seq16 gateCv/midiOut directly",
         "Avoid wiring Data bangs or ultra-narrow pulseWidth (< 0.02) directly into slow CV gates."},

        {"poly_sub_bus_isolation", "Per-Voice Wireless Bus Isolation inside Poly Module", "Polyphony",
         "Route feedback/modulation wirelessly inside each cloned poly voice without voice bleed.",
         "Inside mod.poly_module: sub.send_cv ('filtEnv') -> sub.recv_cv ('filtEnv') stays strictly per-voice!",
         "Do NOT use global bus.send_cv inside poly_module if each voice needs independent envelope values."},

        {"parallel_unison_spread", "Phase-Coherent Unison Layering with Parallel Module", "Polyphony",
         "Use mod.parallel_module Voice Stack + Spread (-1..+1) for lush supersaw/chorus detuning.",
         "mod.parallel_module (copies=5) -> inside: poly.voice_info (stackCv -> spread detune) -> poly.audio_out -> core.audio_out",
         "Clamp spread offset within reasonable pitch/pan bounds so L/R sum remains mono-compatible."},

        {"sidechain_pump_ducking", "4-Channel Sidechain Pump & Ducking FX", "Mixing & FX",
         "Route kick/trigger key to Aux Sidechain input of fx.sidechain_ducker.",
         "core.audio_in (1/2) -> fx.sidechain_ducker (inL/inR); core.audio_in (3/4) -> keyIn; -> core.audio_out",
         "Verify core.audio_in exposes 4 channels when sidechaining inside exported VST3."},

        {"convolver_pdc_parallel", "Latency-Aligned Parallel Reverb / Convolution Blend", "FX",
         "Always check GraphCompiler PDC compensation when blending zero-latency dry vs FFT FX.",
         "core.audio_in -> fx.convolver (or use util.xfade with matched latency path) -> core.audio_out",
         "Partitioned Convolver is 0-latency; Spectral FFT nodes add 1024-sample PDC latency automatically."},

        {"west_coast_lpg", "West Coast Complex Osc + Wavefolder + Vactrol LPG", "Instruments",
         "Buchla-inspired organic pluck/percussion via 4x OS wavefolder & natural vactrol ring.",
         "osc.fm2 -> fx.wavefolder_pro -> flt.lpg_vactrol (excited by mod.trig_env) -> core.audio_out",
         "Keep wavefolder drive <= 6.0 before LPG to avoid excessive aliasing on extreme high notes."},

        {"jolt_3d_orbits_synth", "Audio-Reactive 3D Physics Collision Synthesizer", "Scene 3D",
         "Convert Jolt rigid-body collisions into polyphonic pitched chimes & bloom lighting.",
         "scene3d.physics + scene3d.shape -> scene3d.body (hitGate/impact->inst.modal_perc, bodyOut->scene3d.view); ana.lufs_meter->scene3d.light",
         "Every scene3d.* node must route into scene3d.view (no orphaned 3D objects)."},

        {"quickjs_arcade_audio", "QuickJS 2D Sprite Arcade Audio Station", "Scene 2D & Script",
         "Run sandboxed ES2023 onTick() simulation driving audio oscillators & 2D tilemaps.",
         "ana.lufs_meter -> scene.script (inCv, out1->osc.fm2 pitchCv, objects->scene2d.world) -> core.audio_out",
         "Always validate JS syntax cleanly before saving and never perform blocking loops in onTick."},

        {"daw_expose_export_hygiene", "Clean DAW Exposure & Direct VST3/CLAP Export Contract", "Direct Export",
         "Bind Front Panel rotary knobs to Expose to DAW slots while leaving Scope/Meters/Keyboard unexposed.",
         "Front Panel Knobs (dawSlotIndex >= 0, unique slot IDs) + Zero host.vst3 nodes -> plugit-cli export --formats VST3,CLAP",
         "Remove any host.vst3 nodes before invoking monolithic Direct Export (ExportValidator blocks them)."}
    };
    return kBooks;
}

} // namespace plugit::model
