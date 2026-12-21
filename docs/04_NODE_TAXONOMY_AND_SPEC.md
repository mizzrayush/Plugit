# 04 — Node Taxonomy, Port Contracts & Complete `609`-Node Catalog Specification

Plugit has **`609` verified built-in nodes** (see the count note before §4) and targets a **complete commercial workstation catalog** — matching every node across MNodes' documented 503-node ecosystem *plus* Plugit-exclusive Direct Export, Datit VM, Jolt Physics, and hardware UI capabilities.

---

## 1. Unified Signal Types & Graph Port Contracts

| `SignalType` | UI Wire Color | Audio-Thread Buffer (`PortView`) | `1 → N` Fan-Out | `N → 1` Fan-In (`GraphCompiler`) |
|---|---|---|---|---|
| `Audio` | Cyan `#22D3EE` | `std::span<float>` (64 samples, `[-1..1]` nominal) | Zero-copy shared span | Inserts `SumAudioStep` (additive float sum) |
| `CV` | Amber `#F59E0B` | `std::span<float>` (64 samples, audio-rate mod) | Zero-copy shared span | Inserts `SumAudioStep` (additive sum) |
| `Midi` | Violet `#A78BFA` | `std::span<MidiEvent>` + `size_t* midiCount` | Zero-copy shared span | Inserts `MergeMidiStep` (sample-offset sorted merge) |
| `Data` | Emerald `#34D399` | `std::span<DataAtom>` + `size_t* dataCount` (bangs, ints, floats, labels) | Zero-copy shared span | Inserts `MergeDataStep` (timestamp sorted merge) |
| `SceneObject` *(Phase 5D)* | Coral `#FB7185` | Lock-free retained Scene AST handle (`uint64_t`) | Immutable reference fan-out | Merged via `Scene Group` child list |
| `SceneMaterial` *(Phase 5D)* | Rose `#F472B6` | Compiled PBR parameter + Surface instruction slot | Immutable reference fan-out | Blended via `Scene 3D Material Mix` |
| `SceneSurface` *(Phase 5D)* | Gold `#FBBF24` | Compiled GPU Surface op list (`<= 32` ops, `<= 4` textures) | Immutable reference fan-out | Combined via `Surface Math` / `Surface Mix` |

### Strict Routing & Node Implementation Rules (`src/nodes/`)
1. **Typed Connections + Choice Label Support:** Only matching `SignalType` ports connect directly (`Audio <-> Audio`, `CV <-> CV`, `Midi <-> Midi`, `Data <-> Data`), bridged cleanly by explicit converter nodes (`audio.to_cv`, `cv.to_audio`, `midi.note_to_cv`, `data.to_cv`). Choice/ComboBox pins accept normalized CV, integer option index, OR case/space-insensitive option text via `Data` atoms (Phase `5.13`).
2. **Automatic Cycle Breaking:** Inter-node graph loops across Audio/CV/Data are broken deterministically by `GraphCompiler` inserting a `UnitSubBlockDelayNode` (`64` samples; ~1.33 ms @ 48 kHz). Single-sample `z^-1` feedback lives *inside* single `NodeProcessor` units or `datit.vm` programs ([ADR-004](adr/ADR-004-feedback-granularity-and-port-merging.md)).
3. **Real-Time Guarantees:** Zero heap allocations inside `processSubBlock()` (`noexcept`), reusable DSP math in `src/core/dsp/`, smoothed parameter updates (`OnePoleSmoother` / `LinearSmoothedValue`), clean `numSamples < 64` tail slicing, and selective registration (`SelectiveNodes.h`) for tree-shaken Direct Export.

---

## 2. Verified Current Baseline Inventory (`609` Implemented Nodes)

| Layer / Origin | Count | Verified `typeId` Prefixes |
|---|---:|---|
| Core I/O & Transport | `4` | `core.audio_in`, `core.audio_out`, `core.midi_in`, `core.transport` |
| Poly/Subgraph Routing | `7` | `core.poly_container`, `core.macro_group`, `poly.audio_in`, `poly.audio_out`, `poly.cv_in`, `poly.midi_in`, `poly.voice_info` |
| Oscillators & Generators | `15` | `osc.basic`, `osc.chord`, `osc.fm2`, `osc.granular`, `osc.karplus`, `osc.noise`, `osc.phase_dist`, `osc.pwm_dual`, `osc.sub`, `osc.supersaw`, `osc.wavetable`, `osc.wavetable_user`, `gen.impulse`, `gen.sampler`, `gen.multisampler` |
| Filters & EQs | `10` | `flt.biquad`, `flt.comb`, `flt.dc_block`, `flt.ladder`, `flt.notch_bank`, `flt.one_pole`, `flt.stereo_width`, `flt.svf`, `flt.tilt`, `flt.vowel` |
| Effects & Dynamics | `24` | `fx.beat_repeat`, `fx.bitcrusher`, `fx.chorus`, `fx.comb_chorus`, `fx.compressor`, `fx.delay`, `fx.flanger`, `fx.gate`, `fx.granular_clouds`, `fx.limiter`, `fx.ott_multiband`, `fx.phaser`, `fx.ping_pong_delay`, `fx.pitch_shifter`, `fx.reverb`, `fx.ring_mod`, `fx.saturator`, `fx.shimmer_reverb`, `fx.spectral_filter`, `fx.spectral_freeze`, `fx.spectral_morph`, `fx.stereo_enhancer`, `fx.tremolo`, `fx.vocoder` |
| Modulation & Envelopes | `13` | `mod.adsr`, `mod.ar`, `mod.chaos`, `mod.dahdsr`, `mod.env_follower`, `mod.lfo`, `mod.mse`, `mod.poly_lfo`, `mod.random_walk`, `mod.sample_hold`, `mod.slew`, `mod.step_seq`, `mod.velocity_curve` |
| MIDI Processors | `13` | `midi.aftertouch`, `midi.arp`, `midi.cc_to_cv`, `midi.chord`, `midi.mpe_split`, `midi.note_counter`, `midi.note_filter`, `midi.note_to_cv`, `midi.pitch_bend`, `midi.scala_tune`, `midi.scale_filter`, `midi.transpose`, `midi.velocity_scale` |
| Math, Logic, CV & Data Primitives | `64` | `audio.to_cv`, `cv.*` (7), `data.*` (9), `logic.*` (5), `math.*` (22), `util.*` (11), + helper mappings |
| UI Widget & Appearance (`5B`) | `10` | `ui.widget_knob`, `ui.widget_button`, `ui.widget_toggle`, `ui.widget_text`, `ui.widget_slider`, `ui.widget_mse`, `ui.colour`, `ui.appearance_changer`, `ui.shape`, `ui.box_shadow` |
| Built-in Datit Library (`4D`) | `79` | `datit.vm` + `78` curated single-sample/feedback/nonlinear modules (`datit.air_exciter` .. `datit.z1_integrator`) |

---

## 3. Master 604-Node Commercial Node Catalog Specification (Every Category)

Status Legend: `[DONE]` (Verified in `55/55` CTest) | `[DONE / 5B+]` (Inline UI shipped; view collapse/pin-wrap in `5.1–5.18`) | `[PHASE 5.X]` (Parity Backlog) | `[PHASE 5D]` (Scene 2D/3D PBR, Surface, Jolt Physics & Spatial Audio) | `[PHASE 6A]` (Sandboxed VST3 Host) | `[PHASE 6B]` (Catalog Completion).

### Category 1: Analysis & Visualization (`13` Nodes)
| Canonical Name | `typeId` | Status | Signal Flow, Pins & Inline UI |
|---|---|---|---|
| Analyzer | `analysis.analyzer` | `[DONE / 5B+]` | `In L/R (Audio)` -> pass-through + 64..256-band Goertzel/FFT inline spectrum plot (`Slope`, `Peak Hold`, `Freeze`) |
| CV Scope | `analysis.cv_scope` | `[PHASE 6B]` | `In 1..4 (CV)` -> multi-trace scrolling scope card (`Timebase`, `Trigger Edge`, `Hold`, `Bipolar Auto-Scale`) |
| Level Meter / RMS | `util.meter_rms` | `[DONE]` | `In L/R (Audio)` -> `RMS`, `Peak`, `LUFS-S` CV outputs & dBFS bar meter (`Clip Hold`) |
| Mandelbulb | `analysis.mandelbulb` | `[PHASE 6B]` | `In Audio`, `Power`, `Iterations`, `Orbit CV` -> raymarched 3D fractal distance-estimator viewport |
| Mouse Actions | `analysis.mouse_actions` | `[PHASE 6B]` | Captures Front Panel/Canvas cursor (`Mouse X/Y`, `Down`, `DoubleClick`, `Wheel`, `Hover` Data/CV outs) |
| Oscilloscope | `util.scope_tap` | `[DONE / 5B+]` | `In L/R (Audio)` -> zero-crossing pitch-locked waveform trace + Lissajous X/Y toggle |
| Pitch Detector | `analysis.pitch_detect` | `[PHASE 6B]` | `In (Audio)` -> YIN autocorrelation pitch tracker (`Pitch 1V/Oct CV`, `Freq Hz`, `Confidence CV`, `Gate`) |
| Print / Debug Log | `analysis.print` | `[PHASE 6B]` | `In (Data/CV)` -> lock-free ring-buffered timestamped event console inside card + Studio HUD |
| Reactor Core | `analysis.reactor_core` | `[PHASE 6B]` | Audio/CV-driven multi-ring cellular plasma visualizer + chaotic CV field outputs (`Energy`, `Flux`) |
| Shader | `analysis.shader` | `[DONE / 5D]` | `In L/R`, `P1..P8` -> live GLSL fragment pane (`u_rms`, `u_fft`, `u_cv`) embedded on Canvas |
| Shader Code | `analysis.shader_code` | `[PHASE 5D]` | Exposes GLSL source `Text` pin + live compile diagnostics + multipass buffer out |
| Stereo Image | `analysis.stereo_image` | `[PHASE 6B]` | `In L/R (Audio)` -> Goniometer vectorscope + Phase Correlation meter (`-1..+1`) + Mid/Side balance ratio |
| Visual Telemetry Tap *(Exclusive)* | `core.telemetry_tap` | `[DONE]` | Pushes named CV/Audio taps cleanly into `VisualTelemetryBridge` `u_cv[0..15]` shader uniforms |

### Category 2: Core I/O & System (`4` Nodes)
| Canonical Name | `typeId` | Status | Signal Flow, Pins & Parameters |
|---|---|---|---|
| Audio In | `core.audio_in` | `[DONE]` | Hardware/DAW stereo input (`Out L`, `Out R` Audio) |
| Audio Out | `core.audio_out` | `[DONE]` | Master stereo output (`In L`, `In R` Audio, `Gain`, soft safety clamp/NaN guard) |
| MIDI In | `core.midi_in` | `[DONE]` | Host/Hardware MIDI source (`Midi` out, channel filter) |
| Transport / Host Sync | `core.transport` | `[DONE]` | DAW Host Transport (`BPM CV`, `Playing Gate`, `Beat Phase CV`, `Bar Bang Data`, `PPQ`) |

### Category 3: Distortion & Saturation (`17` Nodes)
| Canonical Name | `typeId` | Status | Signal Flow, Pins & Inline UI |
|---|---|---|---|
| Asym Drive | `datit.asym_diode` | `[DONE]` | Asymmetric even-harmonic diode transfer curve + `Bias` + `Drive` |
| Atan | `dist.atan` | `[PHASE 6B]` | Mono/Stereo `2x/4x/8x` oversampled `atan` saturator (`Drive`, `Mix`) |
| Bitcrush | `fx.bitcrusher` | `[DONE]` | Sample-rate downsample + bit depth quantizer (`Bits`, `Rate`, `Dither`) |
| Clip (Hard / Brickwall) | `datit.brickwall_clip` | `[DONE]` | Band-limited ADAA hard clipper (`Drive`, `Ceiling`) |
| Crossover Distortion | `datit.crossover_clip` | `[DONE]` | Class-B zero-crossing deadzone nonlinear distortion |
| Cubic | `datit.chebyshev_3` | `[DONE]` | Pure 3rd-order odd-harmonic soft cubic shaper |
| Chebyshev 5th *(Exclusive)* | `datit.chebyshev_5` | `[DONE]` | 5th-order harmonic polynomial generator |
| Foldback | `datit.west_coast_fold` | `[DONE]` | Multi-stage Buchla wavefolder (`Folds`, `Symmetry`, `Shape`) |
| Fuzz Octave *(Exclusive)* | `datit.fuzz_octave` | `[DONE]` | Vintage Octavia full-wave rectifier + fuzz tone stack |
| Hard Clip AA *(Exclusive)* | `datit.hard_clip_aa` | `[DONE]` | 1st-order antiderivative anti-aliased hard clipper |
| Rectify (Full / Half) | `datit.rectifier_full` / `_half` | `[DONE]` | Full-wave and half-wave octave doubler (`AC Block` toggle) |
| Saturator (Multi-Mode) | `fx.saturator` | `[DONE]` | Soft / Hard / Tanh / Foldback oversampled saturator (`Drive`, `Bias`, `Mix`) |
| Sine Shaper *(Exclusive)* | `datit.sine_shaper` | `[DONE]` | Sinusoidal wavefolding FM shaper |
| Soft Clipper (Mono/Stereo) | `dist.soft_clip` | `[PHASE 6B]` | Polynomial knee soft clipper with selectable `2x/4x/8x OS` |
| Tape Saturation | `datit.tape_saturation` | `[DONE]` | Hysteresis magnetic saturation + HF head bump |
| Tanh (Mono/Stereo) | `dist.tanh` | `[PHASE 6B]` | Fast Padé `tanh` saturator (`Pre-Gain`, `Asymmetry`, `Mix`) |
| Tube Saturation | `datit.tube_triode` | `[DONE]` | Class-A triode grid-conduction asymmetrical saturation + cathode sag |
| Waveshaper (Mono/Stereo) | `dist.waveshaper` | `[PHASE 6B]` | Custom draggable multi-point spline transfer curve (`X: -1..+1 -> Y: -1..+1`, `4x OS`, symmetric link) |

### Category 4: Dynamics & Mastering (`18` Nodes)
| Canonical Name | `typeId` | Status | Signal Flow, Pins & Inline UI |
|---|---|---|---|
| Auto Gain *(Exclusive)* | `datit.auto_gain` | `[DONE]` | Automatic RMS loudness-matching makeup leveler |
| Brickwall Limiter (Mono/Stereo) | `fx.limiter` | `[DONE / 5B+]` | Lookahead limiter (`Ceiling`, `Release`), scrolling real-time GR history plot |
| Compressor (Mono/Stereo) | `fx.compressor` | `[DONE / 5B+]` | Feedforward VCA/Opto/FET compressor (`Sidechain Audio In`, `GR` CV out, interactive transfer curve) |
| De-Esser HP *(Exclusive)* | `datit.de_esser_hp` | `[DONE]` | High-frequency sibilance detector + dynamic notch reduction |
| Dynamic Shaper (Mono/Stereo) | `dyn.shaper` | `[PHASE 6B]` | Draggable piecewise dB-vs-dB transfer spline across envelope (`Upward`/`Downward`) |
| Expander (Mono/Stereo) | `dyn.expander` | `[PHASE 6B]` | Downward/upward ratio expander (`Ratio 1:1..1:8`, `Knee`, `Sidechain`) |
| Level Splitter | `dyn.level_splitter` | `[PHASE 6B]` | Splits audio by instantaneous level into `Low (< Thresh)` + `High (>= Thresh)` parallel stems |
| Maximizer (Mono/Stereo) | `dyn.maximizer` | `[PHASE 6B]` | IRC-style transparent multi-stage transient limiter (`Threshold`, `Character`, `True Peak`, `Dither`) |
| Noise Gate (Mono/Stereo) | `fx.gate` | `[DONE]` | Sidechain gate (`Threshold`, `Range dB`, `Attack`, `Hold`, `Release`, `Hysteresis`) |
| OTT Multiband | `fx.ott_multiband` | `[DONE]` | 3-band crossover upward/downward OTT dynamics (`Depth`, `Time`, per-band Up/Down thresholds) |
| Peak Hold *(Exclusive)* | `datit.peak_hold` | `[DONE]` | Envelope peak-hold detector with programmable decay |
| RMS Detector *(Exclusive)* | `datit.rms_detector` | `[DONE]` | Windowed true-RMS envelope power meter |
| Soft Compressor *(Exclusive)* | `datit.soft_compressor` | `[DONE]` | Smooth optical knee single-knob leveling compressor |
| Spectral Compressor | `dyn.spectral_comp` | `[PHASE 6B]` | Per-FFT-bin (`1024`/`2048` pt) upward/downward threshold smoothing (`Tilt`, `Threshold`, `Ratio`, `Sustain`) |
| Transient Shaper | `dyn.transient_shaper` | `[PHASE 6B]` | Dual differential envelope detector (`Attack -100..+100%`, `Sustain -100..+100%`, `Clip Out`) |
| Transient Splitter | `dyn.transient_split` | `[PHASE 6B]` | Outputs isolated `Transient Audio L/R` AND `Tonal/Sustain Audio L/R` stems simultaneously! |
| Upward Expander *(Exclusive)* | `datit.upward_expander` | `[DONE]` | Parallel upward micro-dynamics booster |

### Category 5: Effects, Delays, Reverbs & Spectral FX (`35` Nodes)
| Canonical Name | `typeId` | Status | Signal Flow, Pins & Inline UI |
|---|---|---|---|
| AM / Ring Mod (Mono/Stereo) | `fx.ring_mod` | `[DONE]` | Balanced bipolar carrier/modulator multiplier + internal sine oscillator |
| Amp Cab Sim *(Exclusive)* | `datit.amp_cab_sim` | `[DONE]` | Guitar/synth cabinet multi-resonance IR approximation filter |
| Beat Repeat (Mono/Stereo) | `fx.beat_repeat` | `[DONE]` | Host-synced micro-loop stutter/pitch-ramp glitch processor (`Interval`, `Gate`, `Grid`, `Variation`) |
| Binaural Haas *(Exclusive)* | `datit.binaural_haas` | `[DONE]` | Micro-delay stereo widening with mono-compatibility phase trim |
| Chorus / Micro Chorus | `fx.chorus` / `datit.micro_chorus` | `[DONE]` | Multi-voice BBD/sine-triangle modulated stereo chorus + width |
| Convolver (Zero-Latency) | `fx.convolver` | `[PHASE 6B]` | Partitioned FFT convolution (`IR File Drop`, `PreDelay`, `Stretch`, `Reverse`, `Tilt EQ`, `True Stereo`) |
| Delay (Mono/Stereo) | `fx.delay` | `[DONE]` | Tempo-sync/ms stereo delay + internal feedback + LP/HP damping + Ping-Pong (`fx.ping_pong_delay`) |
| Diffusion Tank *(Exclusive)* | `datit.diffusion_tank` | `[DONE]` | Cascaded modulated allpass reverb smear stage |
| FM Operator / PM Operator | `fx.fm_op` / `fx.pm_op` | `[PHASE 6B]` | Standalone audio-rate FM/PM synthesis operator (`Ratio`, `Fixed Hz`, `Index`, `Feedback`) |
| Flanger / Barberpole | `fx.flanger` / `datit.barberpole_phaser` | `[DONE]` | Zero-crossing TZ flanger (`Manual`, `Depth`, `Feedback +/-`, `Sync`) |
| Freq Shifter (Mono/Stereo) | `fx.freq_shifter` | `[PHASE 6B]` | Hilbert 90-degree quadrature SSB frequency shifter (`Shift Hz -5000..+5000`, `Mix`, `Feedback`) |
| Live Granular / Clouds | `fx.granular_clouds` | `[DONE]` | Real-time capture grain cloud (`Size`, `Density`, `Spray`, `Pitch`, `Freeze`, `Reverse %`) |
| Lo-Fi Vinyl *(Exclusive)* | `datit.lofi_vinyl` | `[DONE]` | Bandwidth rolloff + wow/flutter + vinyl crackle texture |
| Looper | `fx.looper` | `[PHASE 6B]` | Sample-accurate sync looper (`Record/Play/Overdub/Undo/Clear` Data pins, `Length Bars`, `Feedback`, `Reverse`) |
| Mid-Side Encode / Decode | `datit.mid_side_encode` / `_decode` | `[DONE]` | Lossless L/R <-> Mid/Side matrix pair |
| Phaser (Mono/Stereo) | `fx.phaser` | `[DONE]` | 2..12-stage allpass ladder (`Center Hz`, `Poles`, `Feedback`, `LFO`, `Stereo Spread`) |
| Pitch Shift (Mono/Stereo) | `fx.pitch_shifter` | `[DONE]` | Semitone + Cents dual-grain / phase-vocoder shifter (`Formant Preserve`, `Window ms`) |
| Reverb (Algorithmic) | `fx.reverb` | `[DONE]` | 8-line FDN modulated tank (`Size`, `Decay`, `Damping`, `PreDelay`, `Freeze`) |
| Reverb II (HD Shimmer) | `fx.reverb2` / `fx.shimmer_reverb` | `[PHASE 6B]` / `[DONE]` | High-density Velvet FDN + octave shimmer loop + stereo spin + bloom envelope |
| Spectral Filter / Freeze / Morph | `fx.spectral_filter`, `_freeze`, `_morph` | `[DONE]` | STFT spectral sculpting, infinite spectral hold, and cross-synthesis carrier/modulator morphing |
| Spectral Resonator | `fx.spectral_resonator` | `[PHASE 6B]` | Quantizes/amplifies FFT bins at chord/MIDI pitches with controllable harmonic decay tails |
| Spectral Scale | `fx.spectral_scale` | `[PHASE 6B]` | Pulls/locks every FFT bin toward target musical scale notes (`Scale Mask`, `Gravity`, `Formant Hold`) |
| Stereo Enhancer / Widener | `fx.stereo_enhancer` / `datit.stereo_widener` | `[DONE]` | Phase-safe mid/side width + bass mono crossover (`datit.sub_mono_maker`) |
| Stretch | `fx.stretch` | `[PHASE 6B]` | PaulStretch / Phase-Vocoder ambient time-smear & freeze (`Stretch Factor 1x..64x`, `Blur`) |
| Tape Damage | `fx.tape_damage` | `[PHASE 6B]` | Dropouts, dust crackle, hiss, azimuth drift, splice bumps |
| Tremolo (Mono/Stereo) | `fx.tremolo` / `datit.tremolo_bias` | `[DONE]` | Syncable stereo amplitude modulator (`Phase Offset L/R` auto-pan) |
| Unison | `fx.unison` | `[PHASE 6B]` | Audio-rate micro-detuned voice stacker (`Voices 1..8`, `Detune`, `Spread`) |
| Vibrato (Mono/Stereo) | `datit.vibrato_wow` | `[DONE]` | Zero-feedback delay pitch modulator (`Rate`, `Depth cents`, `Stereo Phase`) |
| Vocoder (Mono/Stereo) | `fx.vocoder` | `[DONE / 6B+]` | `Carrier In`, `Modulator In` -> 16..32-band filterbank + Formant Shift + Unvoiced Hiss + live band display |
| Wow & Flutter | `fx.wow_flutter` | `[PHASE 6B]` | Dual slow capstan `Wow` (0.3 Hz) + fast `Flutter` (6 Hz) tape pitch drift |
| Datit VM / C++ Node | `datit.vm` | `[DONE / 5.41+]` | Programmable per-sample + `spectral` STFT + `feed` + `shared data` + `latency` DSP engine (`16 I/O`, `32 params`) |

### Category 6: Envelopes & Modulators (`17` Nodes)
| Canonical Name | `typeId` | Status | Signal Flow, Pins & Inline UI |
|---|---|---|---|
| AHD / AR | `mod.ar` / `mod.ahd` | `[DONE / 6B]` | Triggered Attack-Hold-Decay percussive envelope (`Retrig`, `Curve`) |
| Chaos (Lorenz / Rössler) | `mod.chaos` | `[DONE]` | Strange attractors outputting correlated 3-axis smooth modulation (`X/Y/Z CV`) |
| CV Inertia / Drift *(Exclusive)* | `datit.cv_inertia` / `datit.lfo_drift` | `[DONE]` | Physical momentum lag & slow organic analog pitch/timbre drift |
| DAHDSR | `mod.dahdsr` | `[DONE / 5B+]` | Interactive 6-stage Delay-Attack-Hold-Decay-Sustain-Release curve + `EOC Bang` |
| Decay Trig Env *(Exclusive)* | `datit.decay_trig_env` | `[DONE]` | Ultra-fast exponential ping envelope |
| Envelope (ADSR) | `mod.adsr` | `[DONE / 5B+]` | Gate-triggered ADSR envelope (`Audio/CV out`, `EOC Bang`, interactive breakpoint curves) |
| Envelope Follower | `mod.env_follower` | `[DONE]` | Peak/RMS rectifier + independent `Attack`/`Release` + threshold gate out |
| LFO / Poly LFO | `mod.lfo` / `mod.poly_lfo` | `[DONE / 5B+]` | Interactive live waveform display (`Sine/Tri/Saw/Pulse/Random/Spline`, Host Sync, `Phase Reset`, `Spread`) |
| Multi Envelope (`MSE`) | `mod.mse` | `[DONE / 5B+]` | Draggable multi-node spline envelope + Loop start/end brackets + grid snap + `ui.widget_mse` linkage |
| Random Walk | `mod.random_walk` | `[DONE]` | Bounded Brownian motion smoother (`Step`, `Slew`, `Seed`) |
| Sample & Hold | `mod.sample_hold` | `[DONE]` | Triggered sample-and-hold (`Track & Hold` toggle + slew) |
| Shape Presets | `mod.shape_presets` | `[PHASE 6B]` | **52 curated curve/LFO/sidechain pump shapes** scanned by `Phase CV` (`0..1`) -> shaped `CV Out` |
| Slew Limiter | `mod.slew` | `[DONE]` | Independent Rise/Fall linear/log/exp portamento & lag processor |
| Trig Envelope | `mod.trig_env` | `[PHASE 6B]` | Single-shot exponential decay/ping generator (`Trig Data`, `Time`, `Shape`) |
| Velocity Curve | `mod.velocity_curve` | `[DONE]` | Editable spline scaling incoming velocity `[0..1]` |

### Category 7: Filters & EQs (`19` Nodes)
| Canonical Name | `typeId` | Status | Signal Flow, Pins & Inline UI |
|---|---|---|---|
| AllPass / Dispersion | `datit.allpass_disp` | `[DONE]` | Phase-dispersing 1st/2nd order allpass network (`Freq`, `Q`, `Order`) |
| Crossover (Mono/Stereo) | `flt.crossover` | `[PHASE 6B]` | Phase-coherent Linkwitz-Riley 24 dB/oct 2/3/4-band audio splitter (`Low`, `LowMid`, `HighMid`, `High`) |
| DC Block | `flt.dc_block` | `[DONE]` | Sub-10 Hz 1-pole DC offset remover |
| Diode Ladder / Korg-35 / Sallen-Key | `datit.diode_ladder`, `_korg35_hpf`, `_sallen_key_lpf` | `[DONE]` | Nonlinear analog hardware filter topologies (`Cutoff`, `Resonance`, `Drive`) |
| Dirty Filter | `flt.dirty` | `[PHASE 6B]` | Asymmetric diode-clipped self-oscillating unstable filter (`Cutoff`, `Peak`, `Grit`, `HP/LP Morph`) |
| Feedback Filter | `flt.feedback` | `[PHASE 6B]` | Tuned filter inside damped 1-sample feedback loop producing metallic/vocal resonances |
| Filter (`SVF ZDF` Mono/Stereo) | `flt.svf` | `[DONE / 5B+]` | `LP/HP/BP/Notch/Peak/Shelf/Allpass` + 12/24 dB/oct + Drive + interactive Bode drag curve UI |
| Formant / Vowel Filter | `flt.vowel` / `datit.vowel_formant` | `[DONE]` | Dual-axis `Vowel A/E/I/O/U` morphing parallel resonant bandpass bank (`Shift`, `Resonance`) |
| Ladder Filter | `flt.ladder` | `[DONE]` | Zero-delay nonlinear 4-pole transistor ladder (`Cutoff`, `Res`, `Drive`, `Bass Comp`, `Poles 1..4`) |
| Low Pass Gate (`LPG`) | `flt.lpg` | `[PHASE 6B]` | Opto-isolated Buchla Vactrol `Strike CV`/`Audio` processor combining organic loudness + HF damping tail |
| Notch Bank / Resonant Notch | `flt.notch_bank` / `datit.resonant_notch` | `[DONE]` | Multi-notch harmonic phaser/comb static bank |
| One-Pole Filter | `flt.one_pole` | `[DONE]` | Lightweight 6 dB/oct LP/HP smoother |
| Parametric EQ (6-Band) | `flt.biquad` | `[DONE / 5B+]` | Interactive 6-band EQ graph + overlaid real-time analyzer FFT (`Peak/LS/HS/LP/HP/Notch/Tilt`) |
| Resonator / Comb | `flt.comb` / `datit.comb_fb` / `_ff` | `[DONE]` | Feedback / feedforward pitched comb filter |
| Spectral Paint | `flt.spectral_paint` | `[PHASE 6B]` | User-drawable 2D frequency vs time mask filter applied live in STFT domain! |
| Stereo Peaks | `flt.stereo_peaks` | `[PHASE 6B]` | Multi-peak stereo harmonic comb (`Spread`, `Motion`, `Shift`, `Mix`) |
| Tilt EQ | `flt.tilt` / `datit.tilt_eq` | `[DONE]` | Bright/dark fulcrum shelf equalizer |
| Tuned Comb | `flt.tuned_comb` | `[PHASE 6B]` | Pitch-tracked modal/comb waveguide bank (`Pitch 1V/Oct`, `Decay`, `Damping`, `Brightness`) |
| Wavetable Filter (Mono/Stereo) | `flt.wavetable` | `[PHASE 6B]` | Dynamic convolution filter driven by morphing single-cycle wavetable impulse shapes |

### Category 8: Instruments & Oscillators (`27` Nodes)
| Canonical Name | `typeId` | Status | Signal Flow, Pins & Inline UI |
|---|---|---|---|
| **Additive Synth** | `inst.additive` | `[PHASE 6B]` | 64-partial harmonic oscillator (`Tilt`, `Odd/Even`, `Inharmonic Stretch`, interactive harmonic bars UI) |
| **Basic Oscillator (PolyBLEP)** | `osc.basic` | `[DONE]` | Sine/Tri/Saw/Pulse (`Freq CV`, `Sync`, `FM CV`, `PW CV`) |
| **Bit Noise (LFSR)** | `osc.bit_noise` | `[PHASE 6B]` | NES/C64 stepped pseudo-random chip noise (`Clock Hz`, `Mode 7/15-bit`) |
| **Chord Oscillator** | `osc.chord` | `[DONE]` | 4-voice polyphonic interval oscillator inside single mono unit |
| **Drum Synth (11-Voice / 808)** | `inst.drum_synth` | `[PHASE 6B]` | Analog + FM Drum bank (`BD/SD/LT/MT/HT/RS/CP/CB/CY/OH/CH`) mapped to GM notes + individual trig pins |
| **Fart Machine** *(Fun Synth)* | `inst.fart_machine` | `[PHASE 6B]` | Chaotic flutter-pulse + sub-octave resonant formant exciter (`Pressure`, `Flutter`, `Squish`, `Room`) |
| **FM2 / FM Voice (6-Op)** | `osc.fm2` / `inst.fm_voice` | `[DONE]` / `[PHASE 6B]` | 2-op phase mod (`[DONE]`) + 6-operator DX matrix (`[6B]`) w/ interactive algorithm diagram |
| **Formant Synthesis** | `inst.formant` | `[PHASE 6B]` | Glottal pulse generator driving 5 tuned formant resonators (`Pitch`, `Vowel X/Y`, `Breath`) |
| **Harmonic Drawbar** | `osc.harmonic_bar` | `[PHASE 6B]` | 8-drawbar organ/harmonic additive core |
| **Hard Sync Lead / Ring Drone** *(Exclusive)* | `datit.hard_sync_lead` / `datit.ring_drone` | `[DONE]` | Dedicated aggressive sync lead & metallic ring-mod drone Datit engines |
| **Impulse Generator** | `gen.impulse` | `[DONE]` | Single-sample triggerable excitation click for waveguides/filters |
| **Karplus-Strong Plucked/Bowed** | `osc.karplus` | `[DONE]` | Noise/impulse exciter -> fractional delay string + dispersion allpass + body filter |
| **Modal Bar** | `osc.modal_bar` | `[PHASE 6B]` | 6-mode damped metallic/marimba resonant strike synthesizer |
| **Noise Generator** | `osc.noise` | `[DONE]` | White / Pink / Brown / Blue / S&H stepped noise (`datit.logistic_noise`) |
| **Phase Distortion** | `osc.phase_dist` | `[DONE]` | Casio CZ-style resonant phase-distortion waveshaped oscillator |
| **PWM Dual** | `osc.pwm_dual` | `[DONE]` | Detuned dual pulse-width oscillator pair |
| **Shepard Tone** | `osc.shepard` | `[PHASE 6B]` | 10-octave Gaussian-windowed endlessly rising/falling pitch illusion |
| **Sub Oscillator** | `osc.sub` | `[DONE]` | Phase-locked octave/two-octave square/sine sub harmonic |
| **Subtractive Synth** | `inst.subtractive` | `[PHASE 6B]` | Complete ready-to-play dual-osc + sub + noise + ladder/SVF + 2x ADSR macro instrument |
| **Supersaw / Unison** | `osc.supersaw` / `inst.supersaw` | `[DONE]` / `[PHASE 6B]` | 7..9-detuned saw core (`Detune`, `Blend`, `Stereo Spread`, `Drift`) |
| **Wavefolding / West Coast** | `inst.west_coast` | `[PHASE 6B]` | Triangle core + Complex FM mod + 5-stage Wavefolder + built-in `LPG` |
| **Wavetable Synth (Built-in & User `.wav`)** | `osc.wavetable` / `osc.wavetable_user` | `[DONE / 5B+]` | Mip-mapped 256-frame morphing `.wav` wavetable (`Position CV`, `FM`, waveform/3D preview UI) |

### Category 9: MIDI, Sequencers & Generative Composition (`57` Nodes)
| Canonical Name | `typeId` | Status | Signal Flow, Pins & Inline UI |
|---|---|---|---|
| **Adaptive Music** | `midi.adaptive_music` | `[PHASE 6B]` | Intensity/tension state machine orchestrating dynamic pattern density & stem gates |
| **Aftertouch / Pitch Bend / CC-to-CV / MPE** | `midi.aftertouch`, `_pitch_bend`, `_cc_to_cv`, `_mpe_split` | `[DONE]` | Converts MIDI channel/poly AT, pitch wheel, CC# `0..127`, and MPE slide/pressure/bend to CV |
| **Arpeggiator** | `midi.arp` | `[DONE / 5B+]` | Clock-synced arpeggiator (`Up/Down/UpDown/Random/Order`) + live step gate monitor |
| **Chord / Chord Palette** | `midi.chord` / `midi.chord_palette` | `[DONE]` / `[PHASE 6B]` | Triad/7th/9th harmonizer (`[DONE]`) + clickable harmonic voicing pad grid (`[6B]`) |
| **Chord Lattice / Lattice Walk** | `midi.chord_lattice` / `midi.lattice_walk` | `[PHASE 6B]` | Interactive 2D Tonnetz neo-Riemannian chord map + Markov/walker composer |
| **Clock / Clock Bank** | `seq.clock` / `seq.clock_bank` | `[PHASE 6B]` | Host/Free sample-accurate clock + 8 multiplied/divided sync outputs (`/8..x16`) + `Swing` |
| **Envelope / Slider / Toggle Pattern** | `seq.env_pat`, `seq.slider_pat`, `seq.toggle_pat` | `[PHASE 6B]` | Host-synced 1..64 step continuous curve, fader bar, and gate pattern lanes |
| **Euclidean Trigger** | `data.euclidean` | `[DONE]` | Bjorklund radial/step Euclidean pulse generator (`Steps`, `Pulses`, `Rotation`) |
| **Groove (8-Lane Polymetric)** | `seq.groove` | `[PHASE 6B]` | 8 independent lane lengths, swing, probability, ratchet & accent drum/synth station |
| **Metronome (`Data` Clock)** | `data.metro` | `[DONE]` | Sample-accurate Hz/BPM Data Bang clock |
| **MIDI Channel Filter / Gate / Set / Program Change** | `midi.ch_filter`, `_ch_gate`, `_set_ch`, `_pgm_chg` | `[PHASE 6B]` | Per-channel routing, gating, channel forcing, and Program/Bank Change emitter |
| **MIDI Chance / Density / Humanize / Stutter / Random Vel** | `midi.chance`, `_density`, `_humanize`, `_stutter`, `_rand_vel` | `[PHASE 6B]` | Probability gate, note thinning/multiplying, Gaussian timing/vel jitter, ratchet stutter |
| **MIDI Chord Detector** | `midi.chord_detector` | `[PHASE 6B]` | Real-time triad/extended chord classifier outputting root/quality `Data` text |
| **MIDI Convert / CC Extract / Inject / Transform** | `midi.convert`, `_cc_extract`, `_cc_inject`, `_cc_xform` | `[PHASE 6B]` | Cross-type event converter (Note<->CC<->AT<->PB) + CC curve scaler |
| **MIDI Delay / Echo** | `midi.delay` | `[PHASE 6B]` | Tempo-synced MIDI echo with per-repeat velocity decay & semitone transpose |
| **MIDI File Player** | `midi.file_player` | `[PHASE 6B]` | Drag `.mid` multi-track file player synced to host transport (`Loop`, `Tempo Scale`) |
| **MIDI Filter / Note Filter / Remap / Single Remap / Splitter / Trigger** | `midi.note_filter` (`[DONE]`), `_filter`, `_remap`, `_single_remap`, `_split`, `_trig` | `[DONE / 6B]` | Key/velocity windows, custom lookup remaps, key-split 2-way outputs, Data->MIDI note trigger |
| **MIDI In / Out / Keyboard / Learn / Monitor / Merge / Matrix / Pass / Panic** | `midi.in`, `_out`, `_keyboard`, `_learn`, `_monitor`, `_merge`, `_matrix`, `_pass`, `_panic` | `[PHASE 6B]` | `16x16` matrix, scrolling hex note log monitor, one-click MIDI CC learn, All-Notes-Off panic |
| **MIDI Looper / Voice Allocator** | `midi.looper`, `midi.voice_alloc` | `[PHASE 6B]` | Live quantized MIDI phrase overdub looper + explicit N-channel poly-to-MPE allocator |
| **MIDI Note Counter / Note->CV / Octave / Transpose / Scale / Velocity Scale** | `midi.note_counter`, `_note_to_cv`, `_scale_filter`, `_transpose`, `_velocity_scale` | `[DONE]` | Complete monophonic/polyphonic CV conversion + scale lock + octave/transpose |
| **MIDI Riff Generator / Motif** | `midi.riff_gen` / `midi.motif` | `[PHASE 6B]` | Seeded melodic riff maker + inversion/retrograde/augmentation motif processor |
| **Pattern Step Accumulator / To MIDI File** | `seq.pat_accum` / `seq.pat_to_midi` | `[PHASE 6B]` | Additive step pitch transposition + serializes generated note lane cleanly for `MIDI Drag Exporter` |
| **Pendulum / Phase To Step / Position Cycle / Musical / to Time** | `seq.pendulum`, `seq.phase_to_step`, `seq.pos_cycle`, `_musical`, `_to_time` | `[PHASE 6B]` | Ping-pong bouncing sequencer, phase scanner, and DAW position converters |
| **Piano Roll (8 Pattern Slots)** | `seq.piano_roll` | `[PHASE 6B]` | Full zoomable piano-roll editor inside node card (`8` switchable pattern slots, velocity/prob lanes) |
| **Random Loop (Turing Machine)** | `seq.random_loop` | `[PHASE 6B]` | Shift-register lockable random CV/Data melody loop (`Probability` bit-flip, `Length 2..32`) |
| **Step Sequencer (`16`-Step 808/CV)** | `mod.step_seq` | `[DONE / 5B+]` | Interactive 16-step TR/CV sequencer strip with ties, accents & slide |

### Category 10: Pitch & Microtuning (`9` Nodes)
| Canonical Name | `typeId` | Status | Signal Flow & Parameters |
|---|---|---|---|
| **CV Detune / Octave / Pitch Bend / Transpose** | `pitch.cv_detune`, `_octave`, `_bend`, `_transpose` | `[PHASE 6B]` | Cents/octave/semitone calibrated 1V/Oct CV processors |
| **CV Scale / CV To Freq** | `pitch.cv_scale` / `_to_freq` | `[PHASE 6B]` | Quantized scale mask in 1V/Oct + 1V/Oct <-> Hz converter (`math.mtof`/`ftom` `[DONE]`) |
| **Micro Quantize (`EDO / JI / Scala`)** | `math.scala_quantize` / `pitch.micro_quantize` | `[DONE / 6B+]` | Quantizes pitch CV against Equal Divisions of the Octave (`5..72`), Just Intonation, or dropped `.scl`/`.kbm` |
| **Pitch Quantizer (12-TET)** | `math.quantize_pitch` | `[DONE]` | Root + Scale mask quantizer (`Chromatic/Major/Minor/Dorian/Penta...`) |
| **Scala Keyboard** | `pitch.scala_keyboard` | `[PHASE 6B]` | Interactive microtonal keyboard mapping Scala degrees cleanly onto clickable keys |
| **MIDI Scala Tune** | `midi.scala_tune` | `[DONE]` | Retunes incoming MIDI events into MPE/pitch-bend microtonal steps from dropped `.scl`/`.kbm` |

### Category 11: Routing, Math, Logic, Signal Converters & Values (`90` Nodes)
- **Implemented Signal Converters, Math, Logic, CV & Data (`58` `[DONE]`):**
  - Converters: `audio.to_cv`, `cv.to_audio`, `cv.bipolar_to_unipolar`, `cv.unipolar_to_bipolar`, `math.dbtoa`, `math.ftom`, `math.mtof`, `util.unit_delay`.
  - Math/CV/Trig: `cv.clamp`, `cv.deadzone`, `cv.fold`, `cv.smooth`, `cv.wrap`, `math.abs`, `math.add`, `math.arith`, `math.attenuverter`, `math.clamp_wrap`, `math.compare`, `math.cos`, `math.div`, `math.log2`, `math.max`, `math.min`, `math.mul`, `math.neg`, `math.pow`, `math.rectify`, `math.scale_offset`, `math.sin`, `math.sqrt`, `math.sub`, `math.tanh`, `math.trig`.
  - Logic: `logic.and`, `logic.nand`, `logic.not`, `logic.or`, `logic.xor`.
  - Data & Routing: `data.bang_delay`, `data.counter`, `data.divider`, `data.gate`, `data.latch`, `data.random_range`, `data.select4`, `data.smooth`, `data.trigger_on_change`, `util.gain`, `util.mixer4`, `util.mute_solo`, `util.pan`, `util.stereo_balance`, `util.stereo_split_merge`, `util.switch2`, `util.xfade`.
- **Planned Phase 6B Routing, Matrices, Values, Text & Scripting (`32` `[PHASE 6B]`):**
  - Routing Matrices & Mux (`16`): `route.audio_matrix` (`16x16`), `route.cv_matrix` (`16x16`), `route.input_select` (`128`-way mux!), `route.output_select` (`16`-way demux), `route.cv_switch`, `route.cv_order`, `route.output_order`, `route.cv_last_changed`, `route.cv_sh`, `route.event_value`, `route.type_split`, plus Global/Local **`Send` & `Receive` (`Audio`, `CV`, `Data`, `MIDI`)** + **`Sub Send` / `Sub Receive`**.
  - Values, Text & Automation (`16`): `val.curve`, `val.curve_morph`, `val.format_number`, `val.number_base`, `val.text_ops` (`Split | Case | Contains | Equal | Length | Prepend | Append`), `val.text_checks` (`Is Extension | Hex | Note | Number`), `val.to_bool`, `val.to_number`, `val.bits_int_conv` (`Bits <-> Integer`), `logic.for_range`, `logic.once`, `logic.on_load`, `val.physics_1d`, `val.pattern_file`, `script.canvas_js` (`Script` node).

### Category 12: Samplers & Audio Players (`5` Nodes)
| Canonical Name | `typeId` | Status | Signal Flow, Pins & Inline UI |
|---|---|---|---|
| **Audio Player** | `sampler.player` | `[PHASE 6B]` | `.wav/.aiff/.flac` drag-drop, inline waveform, cues, varispeed, host sync, loop crossfade |
| **Clip Track (`8..32` Slots)** | `sampler.clip_track` | `[PHASE 6B]` | Quantize-launched loop launcher with beat warp & follow actions |
| **Granular (Osc / File Grain)** | `osc.granular` | `[DONE / 6B+]` | Scrubbable position + grain length/pitch/spray/pan spread on dropped audio file |
| **Partials (Additive Resynth)** | `sampler.partials` | `[PHASE 6B]` | Offline 64-partial sinusoidal analyzer + real-time harmonic time/pitch/stretch resynthesizer |
| **Sampler (Single / Multi-Zone)** | `gen.sampler` -> `sampler.multi` | `[DONE / 6B+]` | Multi-zone key/velocity layer grid, round-robin groups, SFZ import, ADSR, filter, sample-view drag markers |
| **Multisampler (SFZ + DFD Streaming)** | `gen.multisampler` | `[DONE / 7N]` | 64-voice SFZ parser (`#include`, `<master>`, RR, choke groups, CC64), RAM preload + lock-free DFD disk streaming, cubic Hermite resample, `.plugsamplepack` & zone editor |

### Category 13: Subgraphs, Poly/Parallel Modules & Sandboxed Host (`17` Nodes)
| Canonical Name | `typeId` | Status | Role |
|---|---|---|---|
| `core.poly_container` -> `mod.poly_module` | `core.poly_container` / `mod.poly_module` | `[DONE / 6B+]` | `1..32` voices, auto silent sleep, live `Voices` inspector grid, `Note Priority`, `MIDI Panic`, `Show Panel` |
| `mod.parallel_module` | `mod.parallel_module` | `[PHASE 6B]` | `N` parallel instances inside voice/FX driven by `Voice Stack (Index, Size, Spread)` |
| `core.macro_group` / `mod.module` | `core.macro_group` / `mod.module` | `[DONE / 6B+]` | Encapsulated `.plugmod` library unit w/ embedded Front Panel + `.plugmprst` presets |
| `mod.module_bypass` | `mod.module_bypass` | `[PHASE 6B]` | Clean `10 ms` equal-power bypass switch inside Modules |
| `mod.rack_canvas` | `mod.rack_canvas` | `[PHASE 6B]` | Front-panel rack container hosting nested Module panels with live Jack patching |
| `sub.in_*` / `sub.out_*` (`Audio`, `CV`, `DataCV`, `MIDI`) | `poly.*` (`[DONE]`), `sub.*` (`[6B]`) | `[DONE / 6B]` | Typed Subgraph portal inputs/outputs |
| `poly.voice_pitch`, `_gate`, `_velocity`, `_index`, `_stack` | `poly.voice_*` | `[DONE / 6B]` | All 6 `PolyVoice` pseudo-nodes (`poly.voice_info` `[DONE]` extended cleanly!) |
| **`host.vst3`** | `host.vst3` | `[PHASE 6A]` | **Out-of-process sandboxed VST3 plugin** inside `PlugitHostWorker.exe` w/ dynamic param modulation pins & embedded GUI |

### Category 14: Node-Based Scene 2D, 3D PBR, Composable Surface, Jolt Physics, Spatial 3D Audio & Game Worlds (`54` Nodes — Phase `5D`)
All `[PHASE 5D]` executing natively inside `plugit_runtime` (preserved identically in Direct Export!):

| Group | Nodes (`typeId`) | Key Capabilities & Contracts |
|---|---|---|
| **Scene Root & 2D (`13`)** | `scene.root`, `scene.group`, `scene.rect`, `scene.circle`, `scene.line`, `scene.arc`, `scene.polygon`, `scene.path`, `scene.text`, `scene.image`, `scene.wave`, `scene.object`, `scene.zone` | `Zones[0..31]`, `Buffer A/B` `#pass`, `P1..P60`, `Trail 0..10s`, SVG `d` paths, RTL+Latin+custom `.ttf`, `256`-band `Wave`, `A..D` CV drivers, `Edit Zones`/`Edit Objects` viewport gizmos |
| **Scene Interactive Controls (`7`)** | `scene.knob`, `scene.slider`, `scene.button`, `scene.toggle`, `scene.menu`, `scene.game_menu`, `scene.xy_pad` | Accept custom `SceneObject` sub-trees into `Body`/`Pointer`/`Track`/`Fill`/`Thumb`; `Button` supports **`Glissando Group`** swipe-triggering |
| **Scene 3D PBR World (`19`)** | `scene3d.view`, `scene3d.camera`, `scene3d.shape`, `scene3d.model`, `scene3d.material`, `scene3d.material_mix`, `scene3d.light`, `scene3d.sky`, `scene3d.fog`, `scene3d.env_map`, `scene3d.group`, `scene3d.clones`, `scene3d.join`, `scene3d.subdivide`, `scene3d.displace`, `scene3d.particles`, `scene3d.control`, `scene3d.jack`, `scene3d.cable` | `4096px` PBR + Bloom/DoF/AO/TAA/Outline + 4 `Mirror` planes, `.obj` + `.gltf`/`.glb` skeletal anim, **17 Material Presets** + Browser, 5 light types (32 lights / 16 shadows), `4096` Clones w/ **Spectrum heights**, SDF `Join`, Catmull-Clark `0..5`, **`131k` Particles**, **interactive 3D modular controls** (`Knob`/`Slider`/`Button`/`Toggle`), **3D Eurorack jacks & draggable sagging catenary cables** |
| **Composable GPU `Surface` (`8`)** | `surface.value`, `surface.coords`, `surface.mapping`, `surface.texture`, `surface.noise`, `surface.fresnel`, `surface.math`, `surface.mix` | `Planar/UV/Triplanar` projection + 6 noise modes (Value/Fractal/Ridged/3x Voronoi) compiled into cached GPU instruction array (`<= 32` ops, `<= 4` textures) |
| **Jolt Physics & Spatial 3D Audio (`6`)** | `scene3d.physics`, `scene3d.body`, `scene3d.joint`, `scene3d.sound`, `scene3d.listener`, `scene3d.reverb_zone` | `60 Hz` fixed-timestep + **`Tempo` BPM sync**, `65k` bodies (`Sensor`/`CCD`), **6 Joints (`Hinge/Spring/Rope/Ball/Fixed/Slider` + Motor)**, **Doppler `343`**, raycast **Occlusion**, **`Headphones` ITD<=0.66ms + ILD**, `30 Hz` headless update |
| **Scene Send/Receive (`6`)** | `scene.send_obj/mat/surf`, `scene.recv_obj/mat/surf`, `scene.sub_send_*`, `scene.sub_recv_*` | Wireless Scene graph routing without clutter |
| **2D/3D Game World Builders (`8`)** | `scene2d.world`, `scene2d.sprite`, `scene2d.character`, `scene2d.enemy`, `scene2d.item`, `scene3d.world`, `scene3d.character`, `scene3d.enemy`, `scene3d.item` | `1..8` 2D levels + **`16x16/32x32` Pixel Sprite Editor** + `Save 1..99`; `256x256` 3D ASCII `Map`/`Heights` + 11 tactile block types |

### Category 15: Utilities, System & Front Panel Widgets (`41` Nodes)
- **Utilities & System (documented list corrected `2026-12-13`):** **Implemented** — `util.audio_player` (`7.87`–`7.102`, `[DONE]`), `util.folder_list` (`7.103`–`7.118`, `[DONE]`), `util.file_info` (`7.107`, `[DONE]`), `util.recorder` (`7.49`–`7.78`, `[DONE]`), `midi.mpe_out` (`7.120`–`7.132`, `[DONE]`), `util.gamepad` (`1..4` controllers, `[5D]`), `util.keyboard` & `util.keyboard_key` (`[5D]`), `util.gain`, `util.meter_rms`, `util.mixer4`, `util.mute_solo`, `util.pan`, `util.scope_tap`, `util.stereo_balance`, `util.stereo_split_merge`, `util.switch2`, `util.unit_delay`, `util.xfade`, `datit.slapback_dly`, `datit.polar_invert`, `datit.sr_divider` (`[DONE]`).
  **Not in `src/nodes` today — `[PHASE 7]`, see [`05_MASTER_ROADMAP.md`](05_MASTER_ROADMAP.md):** `gen.multisampler` (`7.191`), `util.host_info`, `util.app`, `util.open_url`, `util.frame` (the frame drawing lives in `ui.*`). Do not mark these `[DONE]` until their `register_*` function exists and their `[phase7]` test passes.
  **MPE Input vs Output Audit (`7.119`, verified `2026-12-13`):** Prior MPE coverage handled *input* parsing and channel rotation only — `midi.mpe_split` (`midiIn` -> `slideCv`, `pressCv`, `bendCv`), `midi.mpe_router` (`midiIn` -> `midiOut`, `auxOut`, `cvOut`), and `midi.micro_tune_mpe` (`midiIn` -> `midiOut`) — with no zone-configurable CV-to-MPE allocator or UMP encoder until `midi.mpe_out` (`7.120`–`7.132`, `[DONE]`).
- **Front Panel Widgets & Styling (`28`):**
  - Implemented `[DONE]` (`10`): `ui.widget_knob`, `ui.widget_button`, `ui.widget_toggle`, `ui.widget_text`, `ui.widget_slider`, `ui.widget_mse`, `ui.colour`, `ui.appearance_changer`, `ui.shape`, `ui.box_shadow`.
  - Phase `5.26–5.31` & `6B` (`18`): `ui.jack_in`, `ui.jack_out`, `ui.widget_slider_thumb`, `ui.widget_range_slider`, `ui.widget_xy_pad`, `ui.widget_combobox`, `ui.widget_radio_group`, `ui.widget_midi_keyboard`, `ui.widget_text_input`, `ui.widget_image`, `ui.widget_film_strip`, `ui.widget_file_drop`, `ui.widget_sample_view`, `ui.widget_sampler`, `ui.widget_midi_drag_export`, `ui.widget_states`, `ui.widget_state_morpher`, `ui.widget_preset_manager`, `ui.widget_loop_ring`, `ui.widget_envelope_view`, `ui.widget_polygon_shadow`, `ui.widget_shader_orb`, `ui.widget_spectrum`, `ui.widget_tab_rack`.

### Category 16: Phase 7 Runtime, Output & Commercial Expansion Nodes (`10` planned — `9 [DONE]`, `1 [PHASE 7]`)

`util.recorder`, `util.audio_player`, `util.folder_list`, `util.file_info`, `midi.mpe_out`, `core.audio_out_bus`, `flt.linear_phase_eq`, `fx.stretch_pitch`, and `fx.neural_amp` are `[DONE]`; `gen.multisampler` lands in Wave 4 (`Section N`). Product scope for this category is fixed in [`ADR-013`](adr/ADR-013-phase7-windows-only-product-scope.md) and [`ADR-015`](adr/ADR-015-phase7-option-b-commercial-vst-expansion.md).

| Node (`typeId`) | Task | Pin & Functional Contract |
|---|---|---|
| `util.recorder` `[DONE]` | `7.49`–`7.78` (`7.82`–`7.84` hardening) | In `In 1..8`, `Arm`, `Record`, `Stop`, `Punch`; params `Bit Depth` (`16|24|32f`), `Channels` (`1..8`), `Punch Gate`, `Follow Transport`, `Loop Mode` (`Append|Overwrite`), `Max Minutes`; destination through the program-source slot; out `Recording`, `Elapsed`, `Remaining`, `Dropped`, `File`. Worker-thread `WavStreamWriter` (RIFF PCM16/24/float32, `RF64` above `4 GB`) behind a lock-free ring, sample-accurate punch, path fallback, disk-error finalize |
| `util.audio_player` `[DONE]` | `7.87`–`7.102` | In `Play`, `Stop`, `Seek`, `Speed`, `Gain`; params `Start`, `Loop Start`, `Loop End`, `Loop`, `Sync to Transport`, `Quality`, `Speed`, `Gain`, `Seek`, `Play` + `File` via program-source slot; out `L`, `R`, `Position`, `Playing`, `Done`. Preloaded immutable shared `AudioClipCache` buffer, Linear/Cubic interpolation, click-free seek crossfade, PPQ transport sync, embedded binary asset on export |
| `util.folder_list` `[DONE]` | `7.103`–`7.118` | Params `Sort` (`Name|Date|Size`), `Recursive`, `Max Items` (`1..1024`), `Index`, `Watch Dir` + `Folder` & `Filter` via state/program source; in `Rescan`, `Index`; out `Items`, `Count`, `Selected Name`, `Selected Path`. Worker-thread sandboxed scan behind an atomic snapshot, feeds `ui.widget_combobox` |
| `util.file_info` `[DONE]` | `7.107`–`7.118` | In `Path`; out `Name`, `Path Out`, `Size MB`, `Modified`, `Length`, `Channels`, `Sample Rate`. Read-only metadata probe via `AudioFileMetaProbe` on a worker thread, zero audio-thread I/O or mutation |
| `midi.mpe_out` `[DONE]` | `7.119`–`7.132` | In `MIDI In`, `Note`, `Gate`, `Velocity`, `Pitch Bend`, `Pressure`, `Timbre`; out `MIDI Out`; params `Zone` (`Lower|Upper`), `Member Ch` (`1..15`), `Bend Range` (`1..96`), `Steal Policy`, `Retrigger Ch`. Per-note channel allocator, MIDI 2.0 UMP when negotiated, MIDI 1.0 fallback |
| `core.audio_out_bus` `[DONE]` | `7.158`–`7.163` | In `In L`, `In R`; params `Bus Index` (`1..16`), `Gain`, `Mute`. Routes audio zero-alloc to `ExportConfig::auxOutputBusCount` stereo DAW buses with optional fallback sum to Main Out `1–2` |
| `flt.linear_phase_eq` `[DONE]` | `7.168`–`7.171` | In `In L`, `In R`; out `Out L`, `Out R`; params 8 EQ bands (`Freq`, `Gain`, `Q`, `Type`), `Mode` (`Zero-Latency\|Natural\|Linear-Phase`). Zero-ringing 513-tap partitioned FFT FIR linear-phase EQ with automatic `256`-sample PDC |
| `fx.stretch_pitch` `[DONE]` | `7.173`–`7.178` | In `In L`, `In R`, `Pitch CV`, `Formant CV`; out `Out L`, `Out R`, `Detected Pitch CV`, `Correction Cents`; params `Semitones` (`-24..+24`), `Cents`, `Formant Shift`, `Formant Lock`, `Scale`, `Root`, `Retune Speed`, `Mix`. Pre-allocated MIT Signalsmith Stretch engine + `YinPitchTracker` auto-tune mode with PDC |
| `fx.neural_amp` `[DONE]` | `7.181`–`7.187` | In `In L`, `In R`, `pathData`; out `Out L`, `Out R`; params `Input Gain`, `Output Level`, `Tone`, `Mix`, `Auto-Resample`, `Model Path`. BSD RTNeural inference for `.nam` (WaveNet/LSTM/Conv1D), AIDA-X, and Keras JSON models with worker-thread compile and lock-free epoch swap |
| `ml.onnx_runtime` `[DONE]` | `ADR-018` | In `In L`, `In R`, `pathData`; out `Out L`, `Out R`, `CV 1`–`CV 4`, `Ready`; params `frameSize` (`256\|512\|1024\|2048\|4096`), `channels` (`Mono\|Stereo`), `inputGainDb`, `outputGainDb`, `mix`, `threads` (`1..4`). Generic off-audio-thread ONNX Runtime v1.20.1 CPU inference node (fixed `frameSize` sample latency, lock-free SPSC rings, Windows-only delay-loaded `onnxruntime.dll`) |
| `gen.multisampler` | `7.191`–`7.200` | In `Midi`, `Pitch Bend`, `Velocity CV`, `Kit Folder`; out `Out L`, `Out R` (+ optional per-group aux bus); params `SFZ/Kit`, `Voices` (`1..64`), `Velocity XF`, `Preload KB`, `Amp AHDSR`. Pure C++20 SFZ parser + RAM attack-head preload + DFD lock-free SPSC disk streaming |

---

> **Verified count (`2026-12-14`):** `src/nodes/include/plugit/nodes/SelectiveNodes.h` declares **`609`** `register_*` functions (`util.recorder` in `7.49`, `util.audio_player` in `7.87`, `util.folder_list` in `7.103`, `util.file_info` in `7.107`, `midi.mpe_out` in `7.120`, `core.audio_out_bus` in `7.158`, `flt.linear_phase_eq` in `7.168`, `fx.stretch_pitch` in `7.173`, `fx.neural_amp` in `7.181`, `gen.multisampler` in `7.191`), and that is the current catalog size. The `238` / `~265` / `~325` rows below are historical stage snapshots, not the present number. `7.7` adds a test that fails when the declared count and the documented count differ.

## 4. Node Count Summary Toward Commercial Parity (`609` Verified Catalog)

| Milestone Stage | Verified Node Count | Key Addition |
|---|---:|---|
| Phase 0–2 | `95` | Modular Synth + FX + Poly + Scene 2D Foundation (`[DONE]`) |
| Phase 4D | `228` | Granular, Spectral, OTT, Wavetable, Scala, 38 Primitive Ops + 79 Datit Lib (`[DONE]`) |
| Phase 5B–5C | `238` | `ui.*` Widget/Appearance nodes + GPU Shader/Hardware widget integration (`[DONE]`) |
| Phase 5.1–5.75 (Parity + Datit v2) | `~265` | `Jack In/Out`, complete 28-widget node set, Dual Mono/Stereo nodes |
| Phase 5D (`5.76–5.125`) | `~325` | 54+ Node-Based Scene 2D/3D PBR, Surface, Jolt Physics, Spatial Audio & Game World nodes |
| Phase 6A–6B (`6.1–6.65`) | **`525+`** | `host.vst3`, `Poly/Parallel Module` suite, Send/Receive network, Convolution/Multi-Sampler/Partials/Generative MIDI/Seq/Utilities |

---

## 5. Priority 1 & 2 Catalog Additions & 73 Datit Library Cross-Reference (`545+` Total Catalog)

In addition to Categories 1–15 above, the following explicit nodes from `Priority 1 Docs` & `Priority 2 Docs` expand Plugit's target catalog to **`545+` nodes**:

| Category | Added Nodes (`typeId`) | Status | Exact Pin & Functional Contract |
|---|---|---|---|
| **Core I/O** | `core.sidechain_in` | `[PHASE 5.7]` | Exposes `1..4` stereo Sidechain buses (`8` channels) + **`Device Input`** toggle (`core.audio_in` too) for nested Module hardware access |
| **Audio Routing** | `route.audio_route`, `_stereo`, `route.audio_select`, `_stereo` | `[PHASE 6B]` | 1-to-N clickless distribution & 16-input mux selector (`Mono`/`Stereo` badges in Explorer) |
| **MIDI Learn** | `midi.learn` | `[PHASE 5.18]` | Instant 1-click controller CC/Note binding (`Value`, `Gate`, `Data Out`); saves mapping cleanly while never persisting armed `Learn` toggle! |
| **Logic & Flow** | `util.output_order` | `[PHASE 6B]` | Max/Pd `trigger` equivalent: single input -> drag-reorderable sequential outputs typed per row (`Any`, `Event`, `Float`, `Int`, `Bool`, `Text`) |
| **Text & Curve** | `val.lookup`, `val.sub_text`, `val.curve_morph` | `[PHASE 6B]` | Bidirectional index<->label map, substring slice, and 2–8 curve morpher |
| **Scene Helpers** | `scene.labels`, `scene.keyboard`, `scene2d.bg`, `scene2d.tileset`, `scene2d.body` | `[PHASE 5D]` | 16-line `labelText` driver, Scene raw key capture, multi-layer `Parallax` backdrops, custom tilemaps, pushable/moving 2D crates/elevators |
| **Game Input** | `util.gamepad` (`1..4`, XInput + native Windows DS4/DualSense) | `[PHASE 5D]` | Cross-platform controller (`A/B/X/Y/LB/RB/Back/Start/LS/RS/DPad` bools + `lx/ly/rx/ry` CV `-1..1` + `lt/rt` `0..1`) |
| **Rack & Datit Lib** | `mod.rack_canvas` + **All `73` Built-in Datit Library Programs** | `[PHASE 4D / 6B]` | Full parameter matrix (`Chord Resonators` -> `Soft Pad`) documented in [`docs/09_AI_CLI_AND_SHOWCASE_PARITY_SPEC.md`](09_AI_CLI_AND_SHOWCASE_PARITY_SPEC.md) |
