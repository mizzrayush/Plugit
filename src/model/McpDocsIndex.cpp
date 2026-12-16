#include "plugit/model/McpDocsIndex.h"
#include "plugit/model/FactoryModuleLibrary6B.h"
#include <algorithm>
#include <array>
#include <cctype>
#include <vector>

namespace plugit::model {

namespace {

std::string toLowerDocs(std::string_view s)
{
    std::string out;
    out.reserve(s.size());
    for (char c : s)
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    return out;
}

constexpr const char* sigTypeName(core::SignalType t) noexcept
{
    switch (t) {
        case core::SignalType::Audio:         return "Audio";
        case core::SignalType::CV:            return "CV";
        case core::SignalType::Midi:          return "Midi";
        case core::SignalType::Data:          return "Data";
        case core::SignalType::SceneObject:   return "SceneObject";
        case core::SignalType::SceneMaterial: return "SceneMaterial";
        case core::SignalType::SceneSurface:  return "SceneSurface";
    }
    return "Unknown";
}

int scoreQueryMatch(const std::string& qLower, std::string_view id, std::string_view title, std::string_view summary)
{
    if (qLower.empty())
        return 10;
    const std::string idL = toLowerDocs(id);
    const std::string tL = toLowerDocs(title);
    const std::string sL = toLowerDocs(summary);
    if (idL == qLower || tL == qLower) return 1000;
    if (idL.rfind(qLower, 0) == 0 || tL.rfind(qLower, 0) == 0) return 700;
    if (idL.find(qLower) != std::string::npos) return 500;
    if (tL.find(qLower) != std::string::npos) return 400;
    if (sL.find(qLower) != std::string::npos) return 200;

    // Multi-word natural-language query fallback: score distinct >= 3-char keywords
    int tokenScore = 0;
    size_t i = 0;
    while (i < qLower.size()) {
        while (i < qLower.size() && !std::isalnum(static_cast<unsigned char>(qLower[i])))
            ++i;
        const size_t start = i;
        while (i < qLower.size() && std::isalnum(static_cast<unsigned char>(qLower[i])))
            ++i;
        if (i - start >= 3) {
            const std::string_view tok(qLower.data() + start, i - start);
            if (idL.find(tok) != std::string::npos) tokenScore += 90;
            else if (tL.find(tok) != std::string::npos) tokenScore += 60;
            else if (sL.find(tok) != std::string::npos) tokenScore += 25;
        }
    }
    return tokenScore;
}

} // namespace

const std::vector<McpTutorialEntry>& McpDocsIndex::tutorialCatalog()
{
    static const std::vector<McpTutorialEntry> kLessons = []() {
        struct RawTut { const char* id; const char* track; const char* title; const char* sum; };
        static constexpr RawTut kRaw[75] = {
            {"L01_sine_out", "1. Foundations & Core Graph", "Hello Audio: Sine to Stereo Out", "Sine oscillator routed directly to Master core.audio_out with safe headroom."},
            {"L02_midi_pitch", "1. Foundations & Core Graph", "MIDI Note-to-CV Pitch & Gate", "Convert incoming MIDI notes into 1V/Oct pitchCv and velocity-scaled gateCv."},
            {"L03_adsr_vca", "1. Foundations & Core Graph", "Sculpting Envelopes with ADSR & VCA", "Zero-bleed VCA modulation using mod.adsr and util.gain."},
            {"L04_audio_in_fx", "1. Foundations & Core Graph", "Live Audio Input & Wet/Dry Mix", "Process stereo host input through stereo FX with equal-power Dry/Wet mix."},
            {"L05_scope_probe", "1. Foundations & Core Graph", "Oscilloscope & Signal Probe", "Tap audio/CV signals at zero CPU overhead using util.scope_tap and ana.scope."},
            {"L06_dc_safety", "1. Foundations & Core Graph", "DC Blocking & Peak Safety Limiter", "Eliminate asymmetric DC offsets and clamp output peaks safely at master out."},
            {"L07_bypass_pdc", "1. Foundations & Core Graph", "Smart Bypass & Latency Compensation", "Preserve phase alignment across dry/wet paths with GraphCompiler PDC."},
            {"L08_macro_frames", "1. Foundations & Core Graph", "Section Frames & Cable Joint Ties", "Organize complex modular racks with colored section frames and vertical/horizontal ties."},
            {"L09_svf_bode", "2. Filters, Envelopes & Modulation", "Zero-Delay SVF Interactive Bode Plot", "Resonant trapezoidal Cytomic SVF with LP/BP/HP/Notch frequency response."},
            {"L10_moog_ladder", "2. Filters, Envelopes & Modulation", "Nonlinear 4-Pole Moog Ladder", "Saturating transistor ladder stages with self-oscillating feedback resonance."},
            {"L11_oberheim_sem", "2. Filters, Envelopes & Modulation", "Oberheim SEM Continuous Morph", "Continuously morph state-variable filter response from LP through Notch to HP."},
            {"L12_korg35_acid", "2. Filters, Envelopes & Modulation", "MS-20 Korg-35 & Diode Acid Filter", "Aggressive dual-cutoff screaming resonance and 303 diode clipping."},
            {"L13_formant_choir", "2. Filters, Envelopes & Modulation", "Vocal Formant A-E-I-O-U Morph", "Triple parallel formant bandpass bank interpolating vowel resonances."},
            {"L14_lfo_wide52", "2. Filters, Envelopes & Modulation", "Wide-Range Audio-Rate LFO (52 Curves)", "Sub-Hz to audio-rate LFO offering 52 selectable waveshapes and sync ratios."},
            {"L15_mseg_loop", "2. Filters, Envelopes & Modulation", "16-Point Looping MSEG Modulation", "Drawable multi-segment looping envelope with beat sync and tension curves."},
            {"L16_chaos_lorenz", "2. Filters, Envelopes & Modulation", "Organic Analog Drift with Lorenz Chaos", "Deterministic strange-attractor CV for living pitch/filter drift."},
            {"L17_fm4_dx", "3. Synthesis Engines", "4-Operator DX FM Bell & Electric Piano", "Feedback FM ratios producing glassy bells, tines, and metallic percussion."},
            {"L18_additive_100", "3. Synthesis Engines", "100-Partial Additive Harmonic Synth", "Spectral harmonic bank with odd/even tilt, stretch, and formant damping."},
            {"L19_karplus_pluck", "3. Synthesis Engines", "Karplus-Strong Plucked Acoustic String", "Noise-excited fractional waveguide comb damped by loop lowpass filtering."},
            {"L20_modal_perc", "3. Synthesis Engines", "12-Mode Resonant Marimba & Tubular Bell", "Inharmonic damped modal resonator bank modeling bars, plates, and bells."},
            {"L21_drawbar_organ", "3. Synthesis Engines", "9-Drawbar Tonewheel Organ & Rotary", "9 harmonic footage drawbars fed through Leslie rotary horn/drum doppler."},
            {"L22_string_ens", "3. Synthesis Engines", "Ensemble Strings + BBD Triple Chorus", "Lush string synthesizer thickened by 3-phase analog BBD delay chorus."},
            {"L23_analog_drums", "3. Synthesis Engines", "Synthesized 909/808 Kick, Snare & Hat", "Zero-sample procedural analog drum voices with pitch sweep and snappy noise."},
            {"L24_poly_32v", "4. Polyphony & Voice Architecture", "32-Voice Polyphonic Module Architecture", "Build polyphonic instruments using mod.poly_module, poly.voice_info, and poly.audio_out."},
            {"L25_steal_mono", "4. Polyphony & Voice Architecture", "Mono Note Priority & Steal Modes", "Compare Lowest/Highest/Last priority with StealOldest/Quietest voice management."},
            {"L26_parallel_32x", "4. Polyphony & Voice Architecture", "32x Parallel Unison Stack Container", "Multiply chains up to 32 parallel copies with bipolar stack spread vectors."},
            {"L27_voice_stack", "4. Polyphony & Voice Architecture", "Harmonic Spread via poly.voice_stack", "Distribute detune, pan, and cutoff offsets symmetrically across unison copies."},
            {"L28_oversample", "4. Polyphony & Voice Architecture", "Polyphase 2x / 4x Nonlinear Oversampling", "Suppress aliasing on wavefolders, saturators, and audio-rate FM."},
            {"L29_panic_safety", "4. Polyphony & Voice Architecture", "MIDI Panic & Stuck-Note Protection", "Graceful All-Notes-Off recovery and runaway oscillation clamping."},
            {"L30_clickless_en", "4. Polyphony & Voice Architecture", "Clickless 5ms Module Enable Automation", "Slew-smoothed 5ms enable/bypass transitions for crackle-free Rack automation."},
            {"L31_global_audio", "5. Wireless Buses & Modularity", "Global Audio Send & Return Aux Buses", "Clean wireless stereo aux sends across modular rack sections via bus.send/recv_audio."},
            {"L32_global_cv", "5. Wireless Buses & Modularity", "Global Modulation Bus Matrix (Cross-Patch)", "Broadcast shared macro LFO/envelope buses globally across containers."},
            {"L33_local_sub", "5. Wireless Buses & Modularity", "Container-Local Sub-Buses (sub.send/recv)", "Isolate per-voice feedback/modulation strictly inside poly containers."},
            {"L34_bus_midi", "5. Wireless Buses & Modularity", "Wireless MIDI & Data Trigger Routing", "Decouple sequencers and clock bangs cleanly using wireless Data/MIDI buses."},
            {"L35_bus_scene", "5. Wireless Buses & Modularity", "Typed SceneObject / Material / Surface Buses", "Pass typed GPU materials, procedural surfaces, and 3D meshes wirelessly."},
            {"L36_encapsulate", "5. Wireless Buses & Modularity", "Encapsulate Selection & Dynamic Subgraph Ports", "Collapse selected nodes into clean reusable mod.subgraph modules."},
            {"L37_plugmod_pack", "5. Wireless Buses & Modularity", "Packaging Reusable .plugmod & .plugmodpack", "Bundle custom DSP racks into shareable verified module packs."},
            {"L38_waveshaper", "6. Nonlinear Saturation & Dynamics", "4x Oversampled Waveshaper Transfer Curve", "Interactive spline transfer shaping and asymmetric even/odd saturation."},
            {"L39_tube_sag", "6. Nonlinear Saturation & Dynamics", "Vacuum Tube Triode Stage & PSU Sag", "Asymmetric grid conduction curve coupled to power-supply sag compression."},
            {"L40_tape_hyst", "6. Nonlinear Saturation & Dynamics", "Magnetic Tape Hysteresis & Flutter", "High-frequency bias hysteresis, tape hiss floor, and slow flutter drift."},
            {"L41_multiband_3", "6. Nonlinear Saturation & Dynamics", "3-Band Linkwitz-Riley Multiband Compressor", "Phase-aligned low/mid/high crossover compression and upward OTT punch."},
            {"L42_transient", "6. Nonlinear Saturation & Dynamics", "Differential Attack/Sustain Transient Shaper", "Split fast vs slow RMS envelopes to boost punch or tame room tail."},
            {"L43_sidechain", "6. Nonlinear Saturation & Dynamics", "4-Bus Sidechain Ducker & De-Esser", "Feed external audio/kick key bus into stereo sidechain ducker."},
            {"L44_lufs_tp", "6. Nonlinear Saturation & Dynamics", "ITU BS.1770 LUFS & 4x True-Peak Metering", "Loudness metering and 4x oversampled inter-sample true-peak measurement."},
            {"L45_limiter_eq", "6. Nonlinear Saturation & Dynamics", "Mastering Chain: 10-Band EQ + Brickwall Limiter", "Lookahead brickwall peak limiter preceded by surgical mastering EQ."},
            {"L46_convolver", "7. Time, Space & Spectral FX", "Zero-Latency Uniform Partitioned Convolver", "FFT partitioned cabinet and acoustic hall impulse convolution."},
            {"L47_fdn_plate", "7. Time, Space & Spectral FX", "8-Line Hadamard FDN Concert & Studio Plate", "Lush modulated Hadamard FDN reverberation with damping and predelay."},
            {"L48_shimmer_gate", "7. Time, Space & Spectral FX", "Octave Shimmer & Gated 80s Reverb", "Up-pitched crystalline feedback tanks and classic gated snare ambience."},
            {"L49_spec_freeze", "7. Time, Space & Spectral FX", "STFT Phase Vocoder Spectral Freeze & Blur", "Capture and smear live magnitude spectra via windowed STFT bins."},
            {"L50_spec_gate", "7. Time, Space & Spectral FX", "FFT Spectral Denoiser & Frequency Bin Shifter", "Bin-wise spectral attenuation and linear frequency shifting."},
            {"L51_vocoder16", "7. Time, Space & Spectral FX", "16-Band Analog Channel Vocoder", "Couple vocal modulator filterbank envelopes onto rich synth carrier chords."},
            {"L52_pitch_gran", "7. Time, Space & Spectral FX", "STFT Pitch Shifter & 4-Voice Granular Cloud", "Phase-locked spectral transposition and stereo cloud grain scattering."},
            {"L53_phaser_ap", "7. Time, Space & Spectral FX", "8-Stage Allpass Phaser & 4-Tap Ping-Pong", "Multi-notch sweeping allpass stages paired with tempo-locked echo taps."},
            {"L54_multi_zone", "8. Samplers, Live Looper & Microtonal", "4-Zone Velocity-Layered Multi-Sampler", "Key-zone and velocity crossfaded multi-sample instrument playback."},
            {"L55_clip_track", "8. Samplers, Live Looper & Microtonal", "64-Slot Live Clip Track Launcher (8x8 Grid)", "Tempo-quantized clip triggering and scene launch matrix."},
            {"L56_partials_res", "8. Samplers, Live Looper & Microtonal", "64-Partial Spectral Resynthesis & Formant Stretch", "Independent pitch and time resynthesis preserving vocal formants."},
            {"L57_slicer_loop", "8. Samplers, Live Looper & Microtonal", "16-Slice Beat Slicer & SOS Tape Looper", "Transient loop slicing and sound-on-sound infinite overdubbing."},
            {"L58_edo_5_72", "8. Samplers, Live Looper & Microtonal", "Microtonal EDO 5..72 Quantizer & Scala Keys", "Tune arbitrary equal divisions of the octave and custom .scl mappings."},
            {"L59_just_inton", "8. Samplers, Live Looper & Microtonal", "5-Limit & 7-Limit Just Intonation Harmonies", "Pure integer-ratio intervals eliminating beat frequencies on sustained chords."},
            {"L60_pitch_expr", "8. Samplers, Live Looper & Microtonal", "Portamento Pitch Glide & Expressive Vibrato", "Legato constant-time/rate glide coupled with mod-wheel vibrato."},
            {"L61_euclidean", "9. Sequencing, Composition & Logic", "Euclidean Polyrhythmic MIDI & Clock Generators", "Bjorklund step spacing across polymetric beat divisions."},
            {"L62_turing_ca", "9. Sequencing, Composition & Logic", "Turing Machine & 1D Cellular Automata", "Locked/evolving probabilistic shift registers and rule-based pitch patterns."},
            {"L63_step16_32", "9. Sequencing, Composition & Logic", "16/32-Step Sequencer & 8-Track Drum Grid", "Multi-lane melodic/gate/drum sequencing synchronized to seq.master_clock."},
            {"L64_comp_chords", "9. Sequencing, Composition & Logic", "Compositional Chord Progression & Counterpoint", "Algorithmic functional harmony generator feeding polyphonic synths."},
            {"L65_voice_lead", "9. Sequencing, Composition & Logic", "Inversion Voicer, Clave & Walking Bassline", "Smooth minimal voice-leading chords paired with Latin clave and walking bass."},
            {"L66_mpe_strum", "9. Sequencing, Composition & Logic", "MPE Round-Robin Router & Guitar Chord Strum", "Spread chords sequentially and route per-note MPE expression curves."},
            {"L67_logic_gates", "9. Sequencing, Composition & Logic", "Boolean Gate Logic, Shift Register & Hysteresis", "AND/XOR rhythmic dividers, sample-and-hold, and Schmitt triggers."},
            {"L68_rack_19", "10. Scene Studio, 3D Physics & Direct Export", "19-Parameter Eurorack Canvas & Perform Undo", "Hardware Eurorack front panels with skeuomorphic Perform mode & Undo."},
            {"L69_scene_2d", "10. Scene Studio, 3D Physics & Direct Export", "2D Procedural Scene Shaders & Interactive Zones", "Audio-reactive GLSL multipass shaders driven by iWave & iParam uniforms."},
            {"L70_scene_3d", "10. Scene Studio, 3D Physics & Direct Export", "3D PBR Materials, Lights & Composable Surfaces", "Real-time PBR metallic/roughness materials, shadows, and surface graphs."},
            {"L71_jolt_spatial", "10. Scene Studio, 3D Physics & Direct Export", "Jolt 3D Rigid-Body Physics & Binaural Spatial Audio", "Couple 3D orbital physics collisions directly into spatialized synthesis."},
            {"L72_vst3_sandbox", "10. Scene Studio, 3D Physics & Direct Export", "Out-of-Process Sandboxed VST3 Plugin Hosting", "Crash-isolated VST3 plugin worker hosting with shared-memory ring buffers."},
            {"L73_daw_128", "10. Scene Studio, 3D Physics & Direct Export", "Studio 128 DAW Slots vs. Exact Direct Export Params", "Manage 128 fixed DAW automation slots in Studio and exact counts on Export."},
            {"L74_export_l10", "10. Scene Studio, 3D Physics & Direct Export", "Direct Self-Contained VST3/CLAP Export & Pluginval L10", "Compile selective zero-bloat VST3/CLAP/Standalone binaries validated at Level 10."},
            {"L75_recorder", "10. Scene Studio, 3D Physics & Direct Export", "Runtime WAV Recorder: Arm, Punch & Take Files", "Capture the live graph to a 16/24/32f WAV on a worker thread without blocking audio."}
        };
        std::vector<McpTutorialEntry> v;
        v.reserve(75);
        for (int i = 0; i < 75; ++i) {
            v.push_back({i + 1, kRaw[i].id, kRaw[i].track, kRaw[i].title, kRaw[i].sum});
        }
        return v;
    }();
    return kLessons;
}

const std::vector<std::pair<std::string, std::string>>& McpDocsIndex::signalTypeDocs()
{
    static const std::vector<std::pair<std::string, std::string>> kSigs = {
        {"Audio (#D8B65A Gold)", "64-sample 32-bit float block; unclipped internal headroom, sanitized at core.audio_out."},
        {"CV (#82DCA0 Mint)", "64-sample control-rate float; exact integer representation up to 2^24 (16,777,216)."},
        {"Data (#5CB8FF Blue)", "Sample-accurate event stream (float, int32, bool, event/bang, Colour, List)."},
        {"MIDI (#FF4D6D Rose)", "Standard MIDI 1.0 events (16 ch, NoteOn/Off, CC, 14-bit PB) w/ sub-block sample offsets."},
        {"Object (#A47BFF Violet)", "Typed 2D/3D Scene drawable handle (Shapes, Controls, 3D Bodies/Worlds)."},
        {"Material (#FF9147 Orange)", "Compiled PBR Material descriptor (Albedo, Roughness, Metalness, Emission)."},
        {"Surface (#ED78BF Pink)", "Composable GPU shader graph (<= 32 ops) for Material maps."}
    };
    return kSigs;
}

const std::vector<std::pair<std::string, std::string>>& McpDocsIndex::pitfallCatalog()
{
    static const std::vector<std::pair<std::string, std::string>> kPitfalls = {
        {"MISSED_CLOCK_PULSE", "Routing a narrow trigger pulse (< 0.02) or Data Bang straight into CV envelope/VCA/target causes skipped triggers on 64-sample sub-block boundaries. Fix: insert conv.data_to_cv or widen pulseWidth >= 0.05."},
        {"UNCLOSED_ENV", "Leaving util.gain static gain >= 0.25 with an upstream envelope (even if modCv is connected) causes endless sustained note bleed. Fix: set util.gain gain=0.0 and drive modCv exclusively from the envelope."},
        {"STOPPED_CLOCK", "Sequencer/Metro with run=0, enabled=0, rateHz/bpmOrRatio <= 0.01, or seq.step_seq* with unwired clockIn will never emit triggers. Fix: enable clock and wire seq.master_clock -> clockIn."},
        {"ORPHAN_3D_OBJECT", "Scene3D bodies/shapes present without a scene3d.view/world or unreachable from it will not render. Fix: route every scene3d.* mesh/light/physics node into scene3d.view or scene3d.world."},
        {"SCENE3D_UNLIT_DARKNESS", "Rendering a 3D scene with geometry but zero scene3d.light leaves dark/black PBR surfaces. Fix: add a key scene3d.light connected to scene3d.view."},
        {"POLY_MISSING_AUDIO_OUT", "Putting oscillators inside mod.poly_module without poly.audio_out produces total silence outside the container. Fix: terminate every poly/parallel subgraph with poly.audio_out."},
        {"DUPLICATE_DAW_SLOT", "Binding multiple Scene Panel widgets to the same dawSlotIndex causes DAW automation overwrites. Fix: assign unique dawSlotIndex values or -1 for visual-only widgets."},
        {"DAC_SATURATION_GAIN", "Setting core.audio_out gain > 1.65 causes hard clipping at the master DAC stage. Fix: trim master gain <= 1.0 and keep gain staging upstream."},
        {"RUNAWAY_FEEDBACK", "Feedback parameters >= 0.995 on delays/FDNs risk infinite runaway blowup. Fix: clamp feedback <= 0.95 or insert tanh/soft clipping inside loop."},
        {"HOT_OUTPUT_TRIM", "Audio sanity rendering peaking above 4.0 triggers automatic master gain attenuation to prevent ear/DAC hazards."},
        {"JS_SYNTAX", "Invalid ES2023 syntax in scene.script, logic.script, or sys.script prevents simulation startup. Fix: validate via QuickJS compiler diagnostics."},
        {"GLSL_SYNTAX", "Unbalanced braces/parens or missing main/mainImage in scene.shader_code or scene.customFragmentShader fails OpenGL pass compilation."},
        {"DATIT_SYNTAX", "Syntax/type or buffer-capacity errors in datit.vm source block compilation; verify via DatitCompilerFrontend before hot-swap."}
    };
    return kPitfalls;
}

McpNodeDocEntry McpDocsIndex::describeNode(const nodes::NodeRegistry& registry, std::string_view typeId)
{
    McpNodeDocEntry doc;
    const auto* meta = registry.find(typeId);
    if (!meta)
        return doc;
    doc.typeId = meta->typeId;
    doc.displayName = meta->displayName;
    doc.category = meta->category;
    doc.summary = meta->displayName + " (" + meta->category + ")";
    for (const auto& p : meta->ports) {
        doc.ports.push_back(std::string(p.isOutput ? "OUT " : "IN ") + p.name
            + " [" + std::string(sigTypeName(p.type)) + "]");
    }
    for (const auto& pd : meta->parameters) {
        doc.parameters.push_back(std::string(pd.id) + " (" + pd.displayName + "): "
            + std::to_string(pd.minValue) + ".." + std::to_string(pd.maxValue)
            + " = " + std::to_string(pd.defaultValue));
    }
    return doc;
}

std::vector<McpDocSearchHit> McpDocsIndex::searchAll(
    const nodes::NodeRegistry& registry,
    std::string_view query,
    std::string_view kindFilter,
    size_t maxResults)
{
    const std::string qL = toLowerDocs(query);
    const std::string kf = toLowerDocs(kindFilter);
    std::vector<McpDocSearchHit> hits;

    if (kf == "all" || kf == "node" || kf == "nodes") {
        for (const auto* meta : registry.allMetadata()) {
            const int sc = scoreQueryMatch(qL, meta->typeId, meta->displayName, meta->category);
            if (sc > 0) {
                hits.push_back({"node", meta->typeId, meta->displayName, meta->category,
                                meta->typeId + " [" + meta->category + "], ports=" + std::to_string(meta->ports.size())
                                    + ", params=" + std::to_string(meta->parameters.size()), sc});
            }
        }
    }
    if (kf == "all" || kf == "datit") {
        const auto& cat = datitCatalog();
        const auto& run73 = datit73Programs();
        for (size_t i = 0; i < cat.size(); ++i) {
            const auto& d = cat[i];
            const std::string progId = (i < run73.size()) ? run73[i].id : ("datit_" + std::to_string(d.number));
            const int sc = scoreQueryMatch(qL, progId + " " + d.name, d.name, d.paramsSpec + " " + d.algorithm);
            if (sc > 0) {
                hits.push_back({"datit", progId, d.name,
                                "Datit " + d.category, d.algorithm + " [" + d.paramsSpec + "]", sc});
            }
        }
    }
    if (kf == "all" || kf == "cookbook" || kf == "cookbooks" || kf == "recipe") {
        for (const auto& cb : cookbookCatalog()) {
            const int sc = scoreQueryMatch(qL, cb.id, cb.title, cb.summary + " " + cb.nodeChain);
            if (sc > 0) {
                hits.push_back({"cookbook", cb.id, cb.title, cb.category,
                                cb.summary + " | Flow: " + cb.nodeChain, sc});
            }
        }
    }
    if (kf == "all" || kf == "tutorial" || kf == "tutorials") {
        for (const auto& t : tutorialCatalog()) {
            const int sc = scoreQueryMatch(qL, t.id, t.title, t.summary);
            if (sc > 0) hits.push_back({"tutorial", t.id, t.title, t.track, t.summary, sc});
        }
    }
    if (kf == "all" || kf == "module" || kf == "modules") {
        for (const auto& m : FactoryModuleLibrary6B::allSpecs()) {
            std::string hay = m.category + " " + m.packName + " " + m.description;
            for (const auto& t : m.tags) hay += " " + t;
            const int sc = scoreQueryMatch(qL, m.id, m.name, hay);
            if (sc > 0) hits.push_back({"module", m.id, m.name, m.category, m.description, sc});
        }
    }
    if (kf == "all" || kf == "signal" || kf == "pitfall") {
        for (const auto& [k, v] : signalTypeDocs()) {
            const int sc = scoreQueryMatch(qL, k, k, v);
            if (sc > 0) hits.push_back({"signal", k, k, "Wire & Signals", v, sc});
        }
        for (const auto& [k, v] : pitfallCatalog()) {
            const int sc = scoreQueryMatch(qL, k, k, v);
            if (sc > 0) hits.push_back({"pitfall", k, k, "Validator Pitfalls", v, sc});
        }
    }

    std::stable_sort(hits.begin(), hits.end(), [](const McpDocSearchHit& a, const McpDocSearchHit& b) {
        return a.score > b.score;
    });
    if (hits.size() > maxResults)
        hits.resize(maxResults);
    return hits;
}

} // namespace plugit::model
