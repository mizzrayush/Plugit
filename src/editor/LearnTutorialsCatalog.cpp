#include "plugit/editor/LearnTutorialsCatalog.h"
#include <algorithm>

namespace plugit::editor {

void appendTrack4To6Lessons(std::vector<LearnLesson>& out);
void appendTrack7To10Lessons(std::vector<LearnLesson>& out);
bool buildRichTrackLessonPatch(const LearnLesson& lesson,
                               model::PatchDocument& outDoc,
                               const nodes::NodeRegistry& registry);

namespace {

void appendTrack1To3Lessons(std::vector<LearnLesson>& out)
{
    auto add = [&](int num, const char* id, const char* track, const char* title, const char* summary,
                   const char* focus, const char* comp, bool inst, bool poly, bool par,
                   std::vector<std::string> steps) {
        out.push_back(LearnLesson{num, id, track, title, summary, focus, comp, inst, poly, par, std::move(steps)});
    };

    // Track 1: Foundations & Core Graph (1..8)
    const char* t1 = "1. Foundations & Core Graph";
    add(1, "L01_sine_out", t1, "Hello Audio: Sine to Stereo Out",
        "Route a fundamental oscillator through trim gain into Master Audio Out with zero-latency real-time metering.",
        "osc.basic", "util.gain", true, false, false,
        {"Inspect osc.basic frequency, waveform selector, and detune controls on the canvas.",
         "Follow the yellow stereo Audio cables into util.gain and core.audio_out.",
         "Adjust output Gain in the Inspector and verify the Scene Studio front-panel knob stays synced.",
         "Press C3 on the bottom keyboard strip or click Audition C3 to monitor real-time output."});
    add(2, "L02_midi_pitch", t1, "MIDI Note-to-CV Pitch & Gate",
        "Convert incoming polyphonic/monophonic keyboard MIDI events into 1V/oct Pitch CV, Velocity, and Gate pulses.",
        "midi.note_to_cv", "osc.basic", true, false, false,
        {"Play notes on the bottom keyboard strip and watch midi.note_to_cv pin LEDs illuminate.",
         "Trace Pitch CV (blue line) from midi.note_to_cv into osc.basic 1V/oct pitch modulation.",
         "Observe how Gate CV opens downstream VCA/ADSR envelopes instantaneously per sub-block.",
         "Test Pitch Bend range and confirm smooth glide tracking across octaves."});
    add(3, "L03_adsr_vca", t1, "Sculpting Envelopes with ADSR & VCA",
        "Shape transient percussive plucks vs. slow bowed swells using an exponential ADSR amplitude envelope.",
        "mod.adsr", "util.gain", true, false, false,
        {"Drag Attack, Decay, Sustain, and Release handles directly inside mod.adsr inline graph.",
         "Watch the animated amber envelope cursor track Note-On and Note-Off release phases.",
         "Tighten Decay to 140ms and Sustain to 0.0 for snappy pluck articulation.",
         "Automate Attack from Scene Studio to morph seamlessly between staccato and pad textures."});
    add(4, "L04_audio_in_fx", t1, "Live Audio Input & Wet/Dry Mix",
        "Process live host/bus stereo audio streams through phase-aligned equal-power wet/dry mixing.",
        "core.audio_in", "route.dry_wet_pro", false, false, false,
        {"Switch Plugit into Effect Rack mode or route a DAW audio track into core.audio_in.",
         "Split incoming signal between dry pass-through and processed effect branch.",
         "Sweep route.dry_wet_pro Mix parameter smoothly from 0% dry to 100% wet.",
         "Check mono compatibility on downstream phase meters to ensure zero comb cancellation."});
    add(5, "L05_scope_probe", t1, "Oscilloscope & Signal Probe",
        "Inspect live waveforms, CV trajectories, RMS levels, and sub-block timing directly on the node canvas.",
        "util.scope_tap", "osc.supersaw", true, false, false,
        {"Hover over any active cable in Graph View to read live RMS, Peak, and Signal Type tooltips.",
         "Inspect util.scope_tap animated waveform trace driven by osc.supersaw stereo detune.",
         "Adjust osc.supersaw Detune and note harmonic phase beating on the scope.",
         "Toggle Graph Stats HUD to check sub-block (64-sample) latency and DSP budget."});
    add(6, "L06_dc_safety", t1, "DC Blocking & Peak Safety Limiter",
        "Protect ears, studio monitors, and downstream compressors from subsonic DC bias and overshoots.",
        "sys.dc_blocker_pro", "sys.safety_limiter", false, false, false,
        {"Insert sys.dc_blocker_pro immediately after asymmetric diode/tube waveshapers.",
         "Verify the 10 Hz Butterworth filter strips DC without attenuating 30 Hz sub-bass energy.",
         "Terminate wild feedback experiments with sys.safety_limiter calibrated at -0.3 dBFS.",
         "Feed a deliberate step impulse and observe Gain Reduction telemetry on sys.safety_limiter."});
    add(7, "L07_bypass_pdc", t1, "Smart Bypass & Latency Compensation",
        "Compare dry vs. wet tonal impact cleanly with smart bypass and Plugin Delay Compensation telemetry.",
        "sys.latency_report", "fx.convolver", false, false, false,
        {"Select fx.convolver or any lookahead processor and press B to toggle clickless Bypass.",
         "Inspect sys.latency_report output telemetry showing active sample latency and PDC offsets.",
         "Compare A/B loudness using fx.auto_gain so louder processed signals never bias your ears.",
         "Save A/B snapshots using States inside Scene Studio for rapid mix comparisons."});
    add(8, "L08_macro_frames", t1, "Section Frames & Cable Joint Ties",
        "Architect complex multi-hundred-node studio graphs using Group Frames and orthogonal cable ties.",
        "core.macro_group", "util.mixer4", true, false, false,
        {"Box-select related oscillator/filter nodes and press Wrap in Group Frame.",
         "Color-code frames by signal role (Cyan = Voice, Amber = FX, Emerald = Modulation).",
         "Double-click long cables to insert neat orthogonal routing ties around containers.",
         "Collapse finished DSP blocks into core.macro_group or mod.subgraph for modular clarity."});

    // Track 2: Subtractive & Analog Synthesis (9..16)
    const char* t2 = "2. Subtractive & Analog Synthesis";
    add(9, "L09_svf_bode", t2, "Zero-Delay SVF Interactive Bode Plot",
        "Sculpt resonant Lowpass, Bandpass, Highpass, and Notch responses directly inside the filter node UI.",
        "flt.svf", "osc.basic", true, true, false,
        {"Drag horizontally and vertically across flt.svf inline Bode curve to sweep Cutoff & Q.",
         "Click the inline mode pill to cycle smoothly between LP12, BP12, HP12, and Notch.",
         "Patch a fast ADSR envelope into cutoffCv inside this 16-voice Poly Module.",
         "Listen to key-tracked filter opening smoothly as you play higher piano octaves."});
    add(10, "L10_moog_ladder", t2, "Nonlinear 4-Pole Moog Ladder",
        "Drive a saturated 4-stage tanh transistor ladder into creamy bass weight and self-oscillating whistle.",
        "flt.moog_ladder_nl", "osc.supersaw", true, true, false,
        {"Raise Drive toward 4.0x to saturate the lower ladder stage softly like vintage discrete transistors.",
         "Increase Resonance toward 0.78 and hear classic bass-attenuation turn into singing sine whistle.",
         "Patch a punchy 220ms exponential envelope into cutoffCv for classic analog synth brass/bass.",
         "Layer a clean sub sine wave underneath if extreme resonance thins fundamental bass."});
    add(11, "L11_oberheim_sem", t2, "Oberheim SEM Continuous Morph",
        "Continuously sweep state-variable responses seamlessly across Lowpass -> Notch -> Highpass poles.",
        "flt.oberheim_sem", "osc.pwm_dual", true, true, false,
        {"Set Morph to 0.0 for smooth 12dB/oct Lowpass, 0.5 for vocal Notch, and 1.0 for airy Highpass.",
         "Modulate Morph with a slow 0.35 Hz LFO to create phaser-like vocal sweeps across dual PWM waves.",
         "Notice how 12dB slope retains airy upper harmonics compared to steep 24dB ladders.",
         "Pan dual SEM filters slightly L/R inside a Parallel container for wide analog movement."});
    add(12, "L12_korg35_acid", t2, "MS-20 Korg-35 & Diode Acid Filter",
        "Construct aggressive screaming 303/MS-20 resonant squelch lines with asymmetric diode clipping.",
        "flt.korg35_ms20", "flt.diode_ladder", true, true, false,
        {"Switch flt.korg35_ms20 Morph >= 0.5 for iconic biting Sallen-Key Highpass scream.",
         "Push Resonance past 0.70 while driving sawtooth bass notes at high input levels.",
         "Swap in flt.diode_ladder for coupled 303 acid resonant glide character.",
         "Follow with subtle tape saturation and 16th-note accented step sequences."});
    add(13, "L13_formant_choir", t2, "Vocal Formant A-E-I-O-U Morph",
        "Articulate singing choir resonances using 5 parallel formant filters morphing across vowel cavities.",
        "flt.formant_vowel", "osc.supersaw", true, true, false,
        {"Sweep the Vowel parameter manually from 0.0 (Ah) through E, I, O, to 4.0 (Oo).",
         "Patch a triangle LFO or ModWheel CV into vowelCv to make saw chords talk rhythmically.",
         "Adjust Timbre Shift slightly upward (1.15x) for bright soprano choir vs. 0.80x for bass.",
         "Blend Dry/Wet around 85% and feed into Plate Reverb for lush cinematic vocal pads."});
    add(14, "L14_lfo_wide52", t2, "Wide-Range Audio-Rate LFO (52 Curves)",
        "Span sub-minute ambient drift up to 20 kHz audio-rate FM synthesis with 52 selectable LFO shapes.",
        "mod.lfo_wide", "flt.svf", true, true, false,
        {"Click/drag horizontally across mod.lfo_wide inline canvas to step through 52 algorithmic shapes.",
         "Drag vertically to calibrate modulation Depth without leaving the graph canvas.",
         "Push Rate past 80 Hz while wired to filter cutoff for growling FM sideband textures.",
         "Enable key-sync on Note-On to lock rhythmic trance pump shapes identically per chord."});
    add(15, "L15_mseg_loop", t2, "16-Point Looping MSEG Modulation",
        "Design custom multi-stage rhythmic filter envelopes with 16 breakpoints, tension curves, and loops.",
        "mod.mseg_env", "flt.sallen_key", true, true, false,
        {"Drag vertically inside mod.mseg_env to bend segment tension curves convex or concave.",
         "Watch the live amber phase line traverse breakpoints in real time.",
         "Toggle Looping mode on while holding sustained minor ninth chords.",
         "Route MSEG output simultaneously to filter cutoff and stereo pan for animated pulses."});
    add(16, "L16_chaos_lorenz", t2, "Organic Analog Drift with Lorenz Chaos",
        "Infuse living non-repeating butterfly strange-attractor modulation into pitch, PWM, and cutoff.",
        "mod.chaos_lorenz", "inst.analog_brass", true, true, false,
        {"Connect mod.chaos_lorenz X and Y outputs at subtle depths (0.04..0.12) to filter & pitch.",
         "Adjust Rho near 28.0 for classic Lorenz two-lobe chaotic attractor switching.",
         "Notice how unlike LFOs, the timbre evolves endlessly over long performances without loops.",
         "Feed Z output into reverb shimmer send to swell atmospheres organically during peaks."});

    // Track 3: FM, Additive & Physical Modeling (17..23)
    const char* t3 = "3. FM, Additive & Physical Modeling";
    add(17, "L17_fm4_dx", t3, "4-Operator DX FM Bell & Electric Piano",
        "Master 4-operator phase modulation algorithms, non-integer carrier/modulator ratios, and index envelopes.",
        "inst.fm4_dx", "fx.chorus", true, true, false,
        {"Switch Algorithm between Stack-4 (rich brass/lead) and 2+2 Parallel (chime EP tones).",
         "Set Op2 ratio to 3.5 or 7.0 with modest Index for glassy metallic tubular bell overtones.",
         "Dial velocity-sensitive Index decay so soft notes sound mellow while hard strikes sparkle.",
         "Route output through stereo fx.chorus and Plate Reverb for iconic 80s DX ballads."});
    add(18, "L18_additive_100", t3, "100-Partial Additive Harmonic Synth",
        "Sculpt 100 individual sinusoidal harmonics with real-time spectral rolloff and odd/even tilt.",
        "inst.additive", "flt.tilt_eq", true, true, false,
        {"Drag across inst.additive inline harmonic bar chart to adjust Partial Count and Spectral Rolloff.",
         "Increase Odd/Even balance to shift seamlessly from bright saw spectrum to hollow square/clarinet.",
         "Modulate harmonic Tilt dynamically with an ADSR envelope instead of an external lowpass filter.",
         "Finish with flt.tilt_eq to tailor overall dark/bright mix placement effortlessly."});
    add(19, "L19_karplus_pluck", t3, "Karplus-Strong Plucked Acoustic String",
        "Synthesize expressive acoustic guitars, harps, and sitars using Thiran-tuned waveguide strings.",
        "inst.karplus_pro", "fx.plate_reverb", true, true, false,
        {"Sweep Pick Position from 0.15 (twangy bridge) to 0.45 (warm round neck pluck).",
         "Raise Sympathetic Mix to excite resonant octave overtones inside the body waveguide.",
         "Play rapid MIDI arpeggios and listen to Thiran fractional allpass keep upper frets dead-in-tune.",
         "Adjust Bridge Damping to morph from nylon classical guitar to bright steel harpsichord."});
    add(20, "L20_modal_perc", t3, "12-Mode Resonant Marimba & Tubular Bell",
        "Model physical wooden bars, vibraphones, bronze bells, and drumheads via 12 coupled modes.",
        "inst.modal_perc", "fx.fdn_reverb", true, true, false,
        {"Select Geometry preset: 0=Marimba, 1=Vibraphone, 2=Tubular Bell, 3=Membrane.",
         "Adjust Strike Hardness to shape felt-mallet warmth vs. crisp metallic hammer transients.",
         "Sweep Inharmonicity gently to stretch upper partials beyond natural harmonic series.",
         "Feed into fx.fdn_reverb concert hall for lifelike mallet percussion ambience."});
    add(21, "L21_drawbar_organ", t3, "9-Drawbar Tonewheel Organ & Rotary",
        "Combine classic 9-drawbar B3 tonewheel harmonics, key-click, and Doppler Leslie rotary speakers.",
        "inst.organ_drawbar", "fx.rotary_speaker", true, true, false,
        {"Dial 888000000 drawbars for warm jazz organ or full 888888888 for rock gospel swell.",
         "Toggle 2nd/3rd Harmonic Percussion for percussive Hammond attack on detached stabs.",
         "Automate fx.rotary_speaker Speed between Slow Chorale and Fast Tremolo via ModWheel.",
         "Add subtle fx.tube_amp drive before the rotary horn for classic blues crunch."});
    add(22, "L22_string_ens", t3, "Ensemble Strings + BBD Triple Chorus",
        "Layer 6-oscillator Solina string machines through triple bucket-brigade phase-shifted stereo chorus.",
        "inst.string_ensemble", "fx.bbd_delay", true, true, false,
        {"Increase Detune Spread around 0.55 and Bow Attack near 200ms for classic 70s lush strings.",
         "Push BBD Chorus Depth high to hear thick triple-LFO ensemble shimmer.",
         "Feed into fx.bbd_delay and fx.plate_reverb for wide retro-synthwave soundscapes.",
         "Play open fifths and suspended fourth chords in 16-voice polyphony."});
    add(23, "L23_analog_drums", t3, "Synthesized 909/808 Kick, Snare & Hat",
        "Trigger self-contained analog drum voices directly from Euclidean or 8-track drum sequencers.",
        "inst.drum_kick", "inst.drum_snare", true, false, false,
        {"Trigger inst.drum_kick from a Euclidean pulse train and adjust Pitch Sweep click.",
         "Blend inst.drum_snare shell tone vs. snappy noise tail and trigger on beats 2 & 4.",
         "Add inst.drum_hihat on 16th offbeats with velocity-modulated Decay for open/closed dynamics.",
         "Bus all three drums through fx.tape_sat and fx.transient_shaper for cohesive punch."});
}

} // namespace

const std::vector<LearnLesson>& LearnTutorialsCatalog::allLessons()
{
    static const std::vector<LearnLesson> kLessons = []() {
        std::vector<LearnLesson> v;
        v.reserve(74);
        appendTrack1To3Lessons(v);
        appendTrack4To6Lessons(v);
        appendTrack7To10Lessons(v);
        return v;
    }();
    return kLessons;
}

std::vector<std::string> LearnTutorialsCatalog::trackNames()
{
    std::vector<std::string> names;
    for (const auto& l : allLessons()) {
        if (std::find(names.begin(), names.end(), l.track) == names.end())
            names.push_back(l.track);
    }
    return names;
}

const LearnLesson* LearnTutorialsCatalog::findById(const std::string& id)
{
    for (const auto& l : allLessons()) {
        if (l.id == id) return &l;
    }
    return nullptr;
}

bool LearnTutorialsCatalog::buildLessonPatch(
    const LearnLesson& lesson,
    model::PatchDocument& outDoc,
    const nodes::NodeRegistry& registry)
{
    return buildRichTrackLessonPatch(lesson, outDoc, registry);
}

} // namespace plugit::editor
