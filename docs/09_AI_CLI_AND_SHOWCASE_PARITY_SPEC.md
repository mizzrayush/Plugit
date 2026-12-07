# 09 — Local AI Assist, `plugit-mcp` Automation & 73 Built-in Datit Library Programs Spec

This document specifies Plugit's **offline-first AI Assist + Local MCP Bridge** (surpassing `Claude + MNodes`), the **`.plugprtz` Portable Collection / Bundler**, and the **complete parameter matrix of all 73 Built-in Datit DSP Library Programs**.

---

## 1. Offline AI Assist & `plugit-mcp` Server (Surpassing `Claude + MNodes`)

| Capability | `Claude + MNodes` (`mnodes-docs.mcpb`) | Plugit **`Assist` + `plugit-mcp`** (Superior Architecture) |
|---|---|---|
| **Offline Execution** | Requires Claude Desktop cloud account | **100% Offline Built-in Rule/Local-SLM Generator** + optional BYOK LLM (Claude/OpenAI/Gemini/Ollama) + local **`plugit-mcp`** stdio/JSON-RPC binary! |
| **Live Studio Sync** | Cannot inspect/modify open app; saves dead files in `Downloads` | Works **both** on saved `.plugit` files **AND** optional safe live Undoable Patch transactions inside running `PlugitStudio`! |
| **Direct Binary Output** | Generates `.mnprt` playable only inside MNodes | Generates `.plugit` **AND** invokes `plugit-cli export` to compile ready-to-share **`.vst3` / `.clap` / `.exe`** directly! |
| **Theme Customization** | `style.md` + `references/` in Studio only | Unified plain header-first `style.md` (no YAML `---`, HTML comments stripped, `<=6,000` chars) + `<=4` sorted reference PNG/JPG palette extraction shared across **Studio Assist (`Style -> New/Choose folder...`), Lab, AND MCP builder**! |

### A. `plugit-mcp` Tool Suite, `plugit-docs.mcpb` & Pre-Write Validator (`tools/plugit_mcp/`)
1. **Packaged `plugit-docs.mcpb` + Docs Lookup Tools:** Ships 1-click **`plugit-docs.mcpb`** Claude Desktop archive (zero external Node.js/API key needed; CI-synced) alongside `plugit-mcp` tools (`560+` nodes, `74` Learn tutorials, `reveal_file` Explorer/Finder opener, `Downloads` default offline dir -> `*_edited.plugit`).
2. **Instrument, Effect, Scene 2D/3D, Script & Game Builder Tools:**
   - Supports **7 Synthesis Topologies** (`FM`, `Subtractive`, `Wavetable`, `Supersaw`, `Additive`, `West Coast`, `Formant`) x **6 Voice Shapes** (`Bell`, `Pluck`, `Keys`, `Pad`, `Bass`, `Lead`, `1–16` voices w/ velocity mod, key tracking, subtle per-note variation, FX rack w/ per-FX Front Panel sections, and `autoPlay` Clock option).
   - Supports **8 FX Archetypes** (`Dub Echo`, `Lo-Fi Tape`, `Dream Wash`, `Wide Chorus`, `Jet Flanger`, `Crunch`, `Glue`, `Tremolo Pan`) + **20 Combinable Stages** (`Filter`, `Drive`, `Bitcrush`, `Fold`, `Transient Shaper`, `Compressor`, `OTT`, `Chorus`, `Unison`, `Flanger`, `Phaser`, `Tremolo`, `Vibrato`, `Wow & Flutter`, `Tape Damage`, `Pitch Shift`, `Echo`, `Two Reverbs`, `Stereo Width`, `Limiter`).
3. **Surgical Project Editor Tool:** Reads existing `.plugit` (or `Readable project files`), generates structural outline (`nodes`, `params`, `cables`, `scene`, `datit`/`script`), applies *only* requested deltas while keeping manual positions/wiring/themes intact, and saves cleanly (`*_edited.plugit` or live Undo step!).
4. **Pre-Write Behavioral Pitfall & Sanity Validator (`PatchValidator`):**
   - Rejects/fixes invalid `typeId`s, mismatched pins, out-of-range params, unclosed envelopes (infinite sustaining notes!), stopped Sequencer/Clocks **plus clock pulses a downstream node would miss**, `Scene` 3D objects orphaned outside `Scene 3D View`, JS `Script` syntax errors, and GLSL shader errors (with copyable line-numbered node errors!) before writing!
   - Executes a headless `256`-sample impulse/note render verifying non-silent, non-NaN audio output before committing!

---

## 2. Complete 73 Built-in `Datit` Library DSP Programs (`src/core/datit/library/` & `assets/datit/`)

Every built-in Datit program runs live per-sample inside Studio **AND transpiles to native `-O2`/`/O2` C++ inside Direct Export**. Wiring contract: Effects (`in1/in2 -> out1/out2`), Generators (`out1/out2`), Instruments (`MIDI Note -> note`, `Gate -> gate`, `Velocity -> velocity`).

### Category 1: Resonators (`3` Programs)
| # | Program Name | Exact Parameters (`name: min..max = default`) | Core Algorithm |
|---:|---|---|---|
| 1 | **Chord Resonators** | `root: 36..72 = 48`, `mode: 0..6 = 0` (`Maj/Dor/Phr/Lyd/Mix/Min/Loc`), `bpm: 40..200 = 100`, `beats: 1..32 = 8`, `decay: 0.1..6 = 1.5`, `wet: 0..1 = 0.6` | 6 tuned waveguide combs cycling `I-vi-IV-V` across 2 octaves |
| 2 | **Resonator Bank** | `note: 24..84 = 48`, `decay: 0.05..10 = 1.5`, `brightness: 0..1 = 0.5`, `odd: 0..1 = 0`, `wet: 0..1 = 0.6` | Harmonic string comb bank + feedback soft limiter |
| 3 | **Scale Resonators** | `root: 36..72 = 48`, `mode: 0..6 = 0`, `chord: 0..1 = 0`, `decay: 0.1..8 = 2`, `brightness: 0..1 = 0.6`, `wet: 0..1 = 0.6` | 8 scale-degree stereo resonant waveguides |

### Category 2: Textures (`3` Programs)
| # | Program Name | Exact Parameters (`min..max = default`) | Core Algorithm |
|---:|---|---|---|
| 4 | **Granular Cloud** | `size: 0.02..0.5 = 0.12`, `spread: 0.05..2.5 = 0.6`, `pitch: 0..1 = 0.4`, `width: 0..1 = 0.8`, `wet: 0..1 = 0.5` | 6 overlapping stereo delay grains (`±oct / +5th`) |
| 5 | **Spectral Blur** | `blur: 0..0.99 = 0.85`, `wet: 0..1 = 0.6` | `spectral` STFT bin-magnitude temporal smearing + latency-matched dry delay |
| 6 | **Superstretch** | `stretch: 1..50 = 8`, `size: 0.05..1 = 0.3`, `smear: 0..1 = 1`, `hold: 0..1 = 0`, `wet: 0..1 = 1` | 4-head overlap PaulStretch + random bin phase scatter |

### Category 3: Reverbs (`6` Programs)
| # | Program Name | Exact Parameters (`min..max = default`) | Core Algorithm |
|---:|---|---|---|
| 7 | **Freeze Reverb** | `hold: 0..1 = 0`, `time: 0.5..20 = 3`, `damping: 0..0.8 = 0.3`, `wet: 0..1 = 0.4` | 8-line Hadamard FDN with infinite hold latch |
| 8 | **Hall Reverb** | `time: 0.3..8 = 2.2`, `size: 0.5..1.5 = 1`, `damping: 0..0.9 = 0.4`, `predelay: 0..0.1 = 0.02`, `wet: 0..1 = 0.25` | 8-line modulated FDN acoustic concert hall |
| 9 | **Plate Reverb** | `predelay: 0..0.2 = 0.01`, `decay: 0..0.95 = 0.6`, `damping: 0..0.95 = 0.4`, `size: 0.5..1 = 1`, `wet: 0..1 = 0.3` | Dattorro figure-8 plate (4 input APFs + 14 stereo tank taps) |
| 10 | **Shimmer Reverb** | `decay: 0.3..0.95 = 0.85`, `shimmer: 0..1 = 0.5`, `damping: 0..0.9 = 0.3`, `size: 0.5..1.5 = 1`, `wet: 0..1 = 0.4` | 4-line tank + `+12st` pitch-shifted `spectral` feedback |
| 11 | **Small Room** | `time: 0.1..2 = 0.5`, `size: 0.5..2 = 1`, `damping: 0..0.9 = 0.4`, `wet: 0..1 = 0.25` | 4-line tight studio ambience tank |
| 12 | **Spring Reverb** | `decay: 0..0.92 = 0.7`, `drip: 0.2..0.85 = 0.6`, `tone: 1500..8000 = 4000`, `wet: 0..1 = 0.35` | Stretched allpass chirp dispersion chain |

### Category 4: Delays (`8` Programs)
| # | Program Name | Exact Parameters (`min..max = default`) | Core Algorithm |
|---:|---|---|---|
| 13 | **Beat Repeat** | `bpm: 40..200 = 120`, `beats: 0.0625..1 = 0.25`, `repeat: 0..1 = 0`, `decay: 0.3..1 = 1` | Clock-locked micro-loop capture + decay |
| 14 | **Ducking Delay** | `time: 0.05..1.5 = 0.38`, `feedback: 0..0.9 = 0.45`, `tone: 500..12000 = 4500`, `duck: 0..1 = 0.7`, `wet: 0..1 = 0.45` | Envelope-follower sidechained wet delay |
| 15 | **Multi-Tap Delay** | `time: 0.1..2 = 0.6`, `feedback: 0..0.9 = 0.3`, `spread: 0..1 = 0.8`, `wet: 0..1 = 0.4` | 4 staggered stereo-panned taps w/ last-tap feedback |
| 16 | **Reverse Delay** | `time: 0.1..1.5 = 0.5`, `feedback: 0..0.8 = 0.3`, `wet: 0..1 = 0.5` | Dual crossfaded reverse-read circular buffers |
| 17 | **Slapback** | `time: 0.04..0.25 = 0.11`, `tone: 800..10000 = 3000`, `level: 0..1 = 0.45` | Single tape-damped rockabilly echo |
| 18 | **Tape Echo** | `time: 0.05..1.5 = 0.35`, `feedback: 0..0.95 = 0.45`, `wow: 0..1 = 0.3`, `tone: 500..12000 = 3500`, `wet: 0..1 = 0.3` | Saturated `tanh` + interpolated `wow` flutter tape delay |
| 19 | **Tape Stop** | `stop: 0..1 = 0`, `time: 0.05..4 = 0.8` | Continuous variable-rate deceleration & motor spin-up |
| 20 | **Tempo Echo** | `bpm: 40..240 = 120`, `beats: 0.125..2 = 0.75`, `feedback: 0..0.9 = 0.4`, `pingpong: 0..1 = 1`, `tone: 500..16000 = 5000`, `wet: 0..1 = 0.35` | Beat-synced ping-pong echo w/ 1-pole loop LPF |

### Category 5: Pitch (`4` Programs)
| # | Program Name | Exact Parameters (`min..max = default`) | Core Algorithm |
|---:|---|---|---|
| 21 | **Harmonizer** | `voice1: -12..12 = 4`, `voice2: -12..12 = 7`, `level1: 0..1 = 0.5`, `level2: 0..1 = 0.5`, `width: 0..1 = 0.6` | 2 stereo phase-vocoder pitch voices (`43ms` latency reported via `latency`) |
| 22 | **Micro Shift** | `detune: 0..30 = 9`, `gap: 0.002..0.03 = 0.012`, `wet: 0..1 = 0.5` | Eventide-style stereo micro-pitch & Haas delay doubler |
| 23 | **Pitch Shifter** | `semitones: -24..24 = 12`, `wet: 0..1 = 0.4` | Phase-locked peak-tracking `spectral` shifter (`43ms` PDC latency) |
| 24 | **Sub Octave** | `sub: 0..1 = 0.7`, `tone: 100..2000 = 400`, `dry: 0..1 = 1` | Flip-flop zero-crossing `-1 oct` square divider + LPF |

### Category 6: Modulation (`10` Programs)
| # | Program Name | Exact Parameters (`min..max = default`) | Core Algorithm |
|---:|---|---|---|
| 25 | **Auto-Pan** | `rate: 0.05..10 = 1`, `depth: 0..1 = 0.8`, `shape: 0..1 = 0` | Equal-power LFO sine-to-square morph panner |
| 26 | **Chorus Ensemble** | `rate: 0.1..3 = 0.6`, `depth: 0..1 = 0.6`, `shimmer: 0..1 = 0.4`, `wet: 0..1 = 0.6` | 3-voice 120° phase-offset dual-LFO analog string chorus |
| 27 | **Flanger** | `rate: 0.02..5 = 0.25`, `depth: 0..1 = 0.8`, `feedback: -0.95..0.95 = 0.6`, `wet: 0..1 = 0.5` | Cubic-interpolated sub-5ms TZ flanger w/ bipolar feedback |
| 28 | **Frequency Shifter** | `shift: -500..500 = 8`, `wet: 0..1 = 0.5` | Allpass Hilbert 90° quadrature SSB frequency shifter |
| 29 | **Harmonic Tremolo** | `rate: 0.5..12 = 4`, `depth: 0..1 = 0.6`, `split: 200..2000 = 700` | Linkwitz-Riley split alternating low/high amplitude modulator |
| 30 | **Phaser** | `rate: 0.02..5 = 0.3`, `depth: 0..1 = 0.8`, `feedback: 0..0.9 = 0.5`, `center: 200..3000 = 900`, `wet: 0..1 = 0.5` | 6-stage cascaded sweeping allpass notch filter |
| 31 | **Ring Modulator** | `freq: 20..5000 = 440`, `drift: 0..1 = 0`, `wet: 0..1 = 0.7` | Sine carrier multiplier w/ analog drift |
| 32 | **Rotary Speaker** | `speed: 0..1 = 0`, `drive: 0..1 = 0.3`, `wet: 0..1 = 1` | Split horn/drum inertia ramp + Doppler + AM swirl |
| 33 | **Vibrato** | `rate: 0.5..12 = 5`, `depth: 0..1 = 0.3` | Pure wet pitch-modulating `cubic` delay |
| 34 | **Wobble Filter** | `bpm: 40..200 = 140`, `beats: 0.0625..4 = 0.5`, `low: 40..2000 = 200`, `high: 500..12000 = 3000`, `res: 0..1 = 0.6`, `shape: 0..1 = 0` | Clock-synced SVF LPF dubstep sweep |

### Category 7: Filters (`7` Programs)
| # | Program Name | Exact Parameters (`min..max = default`) | Core Algorithm |
|---:|---|---|---|
| 35 | **Auto-Wah** | `sensitivity: 0..1 = 0.6`, `low: 80..1000 = 300`, `high: 800..6000 = 2500`, `res: 0..1 = 0.7`, `wet: 0..1 = 1` | Envelope follower -> Bandpass SVF |
| 36 | **Cabinet** | `size: 0..1 = 0.5`, `bright: 0..1 = 0.4` | Biquad speaker cone HPF/LPF/mid-notch body voicing |
| 37 | **Comb Filter** | `pitch: 24..96 = 48`, `feedback: -0.98..0.98 = 0.85`, `damp: 0..1 = 0.3`, `wet: 0..1 = 0.5` | Fractional `mtof`-tuned damped feedback comb |
| 38 | **DJ Filter** | `filter: -1..1 = -0.4`, `res: 0..1 = 0.3` | Zero-center deadband dual LP/HP DJ sweep |
| 39 | **State Variable Filter** | `cutoff: 20..20000 = 1200`, `res: 0..1 = 0.4`, `mode: 0..2 = 0` (`LP/BP/HP`) | Trapezoidal ZDF Cytomic SVF (`ic1`, `ic2`) |
| 40 | **Three-Band EQ** | `low: -15..15 = 0`, `mid: -15..15 = 0`, `high: -15..15 = 0`, `lowSplit: 50..1000 = 250`, `highSplit: 1000..12000 = 3000` | Phase-coherent 24 dB/oct Linkwitz-Riley 3-band mixer |
| 41 | **Tilt EQ** | `tilt: -6..6 = 0`, `pivot: 200..3000 = 800` | Complementary high/low shelf fulcrum |

### Category 8: Distortion (`9` Programs)
| # | Program Name | Exact Parameters (`min..max = default`) | Core Algorithm |
|---:|---|---|---|
| 42 | **Exciter** | `freq: 1000..10000 = 3000`, `drive: 1..20 = 6`, `amount: 0..1 = 0.3` | HPF-isolated asymmetrical saturation mix-back |
| 43 | **Fuzz** | `fuzz: 6..50 = 30`, `tone: 300..12000 = 3000`, `level: 0..1 = 0.5` | Asymmetric Germanium hard clip + LPF |
| 44 | **Harmonic Saturator** | `second: 0..1 = 0.3`, `third: 0..1 = 0.15`, `fourth: 0..1 = 0`, `drive: 0.5..4 = 1` | Orthogonal Chebyshev `T2/T3/T4` polynomial shaper + `dcblock` |
| 45 | **Octave Up** | `octave: 0..1 = 0.6`, `tone: 500..12000 = 4000` | Precision full-wave `abs(x)` + `dcblock` + tone |
| 46 | **Overdrive** | `drive: 0..1 = 0.5`, `tone: 0..1 = 0.5`, `level: 0..1 = 0.6` | TS-style mid-hump asymmetric diode clip + clean low blend |
| 47 | **Sample Rate Reducer** | `rate: 300..24000 = 6000`, `bits: 2..16 = 10`, `wet: 0..1 = 1` | Fractional S&H decimation + stepped bit quantizer |
| 48 | **Tube Saturation** | `drive: 0..36 = 12`, `bias: 0..0.6 = 0.2`, `tone: 500..18000 = 6000`, `level: 0..1 = 0.6` | Biased grid-conduction triode transfer curve + `dcblock` |
| 49 | **Vinyl** | `age: 0..1 = 0.5`, `crackle: 0..1 = 0.4`, `hiss: 0..1 = 0.15`, `wet: 0..1 = 1` | Band-limit EQ + slow wow pitch drift + Poisson crackle + hiss |
| 50 | **Wavefolder** | `drive: 1..10 = 3`, `shape: -1..1 = 0`, `tone: 1000..18000 = 9000`, `wet: 0..1 = 1` | Buchla symmetric/biased `fold()` + `tanh()` + tone LPF |

### Category 9: Dynamics (`8` Programs)
| # | Program Name | Exact Parameters (`min..max = default`) | Core Algorithm |
|---:|---|---|---|
| 51 | **Compressor** | `threshold: -60..0 = -18`, `ratio: 1..20 = 4`, `attack: 0.1..100 = 10`, `release: 10..1000 = 120`, `knee: 0..24 = 6`, `makeup: 0..24 = 3` | Log-domain feedforward soft-knee VCA compressor |
| 52 | **De-esser** | `freq: 3000..12000 = 6000`, `threshold: -50..0 = -24`, `amount: 0..20 = 8` | Sidechain bandpass sibilance detector ducking dynamic bell |
| 53 | **Ducker** | `amount: 0..40 = 12`, `threshold: -60..0 = -30`, `attack: 0.1..50 = 5`, `release: 20..2000 = 250` | External `in3` sidechain envelope attenuator |
| 54 | **Multiband OTT** | `depth: 0..1 = 0.5`, `speed: 0.25..4 = 1`, `output: -12..12 = 0` | 3-band Linkwitz-Riley upward + downward compression |
| 55 | **Noise Gate** | `threshold: -80..0 = -40`, `attack: 0.1..50 = 1`, `hold: 0..500 = 50`, `release: 5..2000 = 150`, `range: -80..0 = -80` | Look-smoothed Attack-Hold-Release expander gate |
| 56 | **Pump** | `bpm: 40..200 = 124`, `beats: 0.25..4 = 1`, `depth: 0..1 = 0.7`, `shape: 0.1..1 = 0.5` | Host-tempo ducking curve volume shaper |
| 57 | **Trance Gate** | `bpm: 40..200 = 128`, `pattern: 0..7 = 0`, `depth: 0..1 = 1`, `smooth: 1..40 = 5` | 8 preset 16-step bitmask patterns + attack/release slew |
| 58 | **Transient Shaper** | `attack: -1..1 = 0.3`, `sustain: -1..1 = 0` | Differential fast/slow envelope follower gain multiplier |

### Category 10–13: Utility (`1`), Oscillators (`3`), Generators (`5`), Instruments (`6`)
| # | Program Name (Cat) | Exact Parameters (`min..max = default`) | Core Algorithm |
|---:|---|---|---|
| 59 | **Stereo Width** *(Util)* | `width: 0..2 = 1.5`, `bass: 20..500 = 150` | M/S width scaler preserving mono bass `< bass Hz` |
| 60 | **Noise Colours** *(Osc)* | `colour: 0..2 = 1`, `level: 0..1 = 0.2`, `stereo: 0..1 = 1` | Morphing White (`0`) / Pink (`1`) / Brown (`2`) stereo generator |
| 61 | **PWM Square** *(Osc)* | `freq: 20..2000 = 110`, `width: 0.05..0.95 = 0.5`, `pwm: 0..1 = 0.6`, `rate: 0.05..8 = 0.4`, `level: 0..1 = 0.3` | Differential anti-aliased PolyBLEP saws w/ LFO width mod |
| 62 | **Supersaw** *(Osc)* | `freq: 20..2000 = 110`, `detune: 0..1 = 0.35`, `sides: 0..1 = 0.7`, `width: 0..1 = 0.8`, `level: 0..1 = 0.25` | 7 stereo detuned PolyBLEP saws + JP-style center blend |
| 63 | **Ambient Drone** *(Gen)* | `root: 33..57 = 45`, `mode: 0..6 = 1`, `change: 2..30 = 8`, `drift: 0..1 = 0`, `brightness: 0..1 = 0.4`, `level: 0..1 = 0.4` | Autonomous 4-note chord pad (`I-vi-IV-V`) w/ circle-of-fourths drift |
| 64 | **Arpeggiator** *(Gen)* | `bpm: 40..180 = 110`, `root: 45..69 = 57`, `mode: 0..6 = 5`, `pattern: 0..2 = 0`, `cutoff: 300..8000 = 2500`, `decay: 0.05..1.5 = 0.3`, `level: 0..1 = 0.4` | 16th-note plucked arpeggio + root sub bass |
| 65 | **Bubbles** *(Gen)* | `rate: 0.5..20 = 4`, `size: 0..1 = 0.5`, `rise: 0..1 = 0.6`, `root: 48..96 = 72`, `mode: 0..6 = 3`, `level: 0..1 = 0.4` | 4 stochastic pitch-chirping sine droplets quantized to scale |
| 66 | **Drum Machine** *(Gen)* | `bpm: 60..180 = 100`, `pattern: 0..3 = 0`, `swing: 0..0.5 = 0.1`, `kick: 0..1 = 0.8`, `snare: 0..1 = 0.6`, `hats: 0..1 = 0.4` | 16-step procedural FM/analog kick, noise snare & metallic hats |
| 67 | **Music Box** *(Gen)* | `bpm: 40..160 = 90`, `root: 48..72 = 60`, `mode: 0..6 = 0`, `density: 0..1 = 0.6`, `decay: 0.2..5 = 1.5`, `level: 0..1 = 0.4` | Procedural chime melody + bass over `I-vi-IV-V` |
| 68 | **Bass Synth** *(Inst)* | `note: 0..127 = 36`, `gate: 0..1 = 0`, `velocity: 0..1 = 0.8`, `cutoff: 50..4000 = 400`, `envelope: 0..1 = 0.6`, `res: 0..1 = 0.3`, `glide: 0..0.5 = 0.05`, `level: 0..1 = 0.6` | Saw + sub square -> 4-pole ladder LPF + punch envelope + glide |
| 69 | **FM Keys** *(Inst)* | `note: 0..127 = 60`, `gate: 0..1 = 0`, `velocity: 0..1 = 0.8`, `brightness: 0..1 = 0.5`, `decay: 0.3..6 = 2`, `level: 0..1 = 0.6` | Rhodes-voiced 2-operator bell tine + warm fundamental |
| 70 | **Marimba** *(Inst)* | `note: 0..127 = 60`, `gate: 0..1 = 0`, `velocity: 0..1 = 0.8`, `decay: 0.2..3 = 1`, `mallet: 0..1 = 0.5`, `level: 0..1 = 0.6` | Struck modal rosewood bar (`1x`, `~4x`, `~10x` partials) |
| 71 | **Organ** *(Inst)* | `note: 0..127 = 60`, `gate: 0..1 = 0`, `sub: 0..1 = 0.6`, `main: 0..1 = 0.8`, `fifth: 0..1 = 0.4`, `octave: 0..1 = 0.5`, `bright: 0..1 = 0.2`, `chorus: 0..1 = 0.4`, `level: 0..1 = 0.5` | 5 harmonic drawbar groups + internal Hammond scanner chorus |
| 72 | **Pluck Synth** *(Inst)* | `note: 0..127 = 60`, `gate: 0..1 = 0`, `velocity: 0..1 = 0.8`, `cutoff: 200..12000 = 3000`, `decay: 0.05..3 = 0.4`, `res: 0..1 = 0.3`, `level: 0..1 = 0.6` | PolyBLEP saw -> exponential decaying ZDF filter |
| 73 | **Soft Pad** *(Inst)* | `note: 0..127 = 60`, `gate: 0..1 = 0`, `velocity: 0..1 = 0.8`, `attack: 0.01..4 = 0.6`, `release: 0.05..6 = 1.5`, `cutoff: 200..8000 = 1800`, `detune: 0..0.5 = 0.15`, `level: 0..1 = 0.5` | 3 detuned saws + sub sine -> warm slow ASR filter |
