# 07 — Datit v2 Language Spec & Commercial Studio UX / Lab / Assist Contracts

This specification defines exact syntax, runtime limits, transpiler rules, Front Panel interactions, `The Lab` heuristics, and offline `style.md` AI Assist workflows governing Phase `5.1–5.75` and `6.66–6.105`.

---

## 1. Datit v2 Language Specification (`src/core/datit/`)

### A. Language Limits & Real-Time Safety Bounds
| Resource / Limit | Verified Specification | Enforcement Layer |
|---|---|---|
| Audio Inputs / Outputs | Up to `16` ins (`in1..in16`), `16` outs (`out1..out16`) | `DatitNode` port descriptor + `Analyzer` |
| Declared Parameters | Up to `32` `param` declarations per node | `DatitAnalyzer` + `DatitHostParams` |
| Buffer / Delay RAM Ceiling | `16,777,216` total samples (`~64 MB` float32) across node `delay`/`data` | Checked statically/at `prepare()` before audio |
| Audio-Thread Loop Cap | Average **`2,048` iterations per sample** (`~131,072` per 64-spl sub-block) | Bytecode VM step counter trap (mutes & flags UI error) |
| Init / `feed` Worker Cap | **`4,000,000` iterations** per background run | `DatitFeedWorker` timeout + diagnostic |
| Audio Thread Heap Allocations | **`0` bytes** across VM & `spectral` STFT | Verified by Catch2 `ScopedNoAllocs` |

### B. Full Syntax Additions (`Datit v2` vs `v1`)
```datit
// 1. Parameters with quantization step & range:
param bits   = 8   (1 .. 16 step 1);
param cutoff = 1200 (20 .. 20000);

// 2. Compile-time Host PDC (constants & samplerate only, fixed before audio):
latency 0.005 * samplerate;

// 3. Polyphony-shared table (1 copy shared across voices) + procedural init{} + audio-file feed{}:
shared data wavetable(2048);

init {
    for (let i = 0; i < 2048; i++) {
        let ph = i / 2048.0;
        wavetable.write(i, sin(ph * twopi) + 0.5 * sin(ph * 2.0 * twopi));
    }
}

feed sourceStream {
    // Streams dropped audio file on DatitFeedWorker (in1/in2 -> shared data)
    for (let i = 0; i < 2048; i++) {
        wavetable.write(i, in1);
    }
}

// 4. Multi-declarations & interpolated multi-tap delays:
history z1 = 0, z2 = 0;
delay echoL(96000), echoR(96000);

// 5. Tuple multi-return helper functions (`function` keyword + `fn` alias):
function svfSplit(x, fc, q) {
    history ic1 = 0, ic2 = 0;
    return ic1, ic2;
}

// 6. Native Frequency-Domain STFT callback (`frame in 64..16384, overlap in {4, 8}`):
spectral robotize(1024, 4) {
    // Built-in context: bin, bins, freq, samplerate, mag (rw), phase (rw)
    if (freq > cutoff) {
        mag = mag * 0.2;
    }
    phase = 0.0;
}

// 7. Audio sample block entry (dynamic 1..16 I/O, wave.lookup, delay.cubic):
let lo, hi = svfSplit(in1, cutoff, 0.707);
let s = sah(lo, in2);
out1 = dcblock(fold(lo, -0.8, 0.8)) * dbtoa(-3.0);
out2 = echoR.cubic(512.4);
echoR.write(hi);
```

### C. Required Intrinsic Math & Stateful Primitives
| Function | Behavior & State Allocation | Direct Export C++ Emission |
|---|---|---|
| `wrap(x, lo, hi)` | Periodic modulo wrapping cleanly into `[lo, hi)` | Branchless `plugit::dsp::wrapRange(x, lo, hi)` |
| `fold(x, lo, hi)` | Symmetric triangle wavefolding inside `[lo, hi]` | Branchless `plugit::dsp::foldRange(x, lo, hi)` |
| `mix(a, b, t)` | Linear crossfade `a + (b - a) * t` | Inline `std::lerp(a, b, t)` |
| `dcblock(x)` / `cycle(f)` / `lowpass` / `highpass` | Stateful DC blocker, sine osc (`cycle`), 1-pole filters (`lowpass`/`highpass`), auto per-callsite `history` | Struct state members (`DcBlocker`, `float _phase`) |
| `delta(x)` | Single-sample derivative `x - x_prev`, auto per-callsite `history` | Struct member `float _delta_<id> = 0.f;` |
| `sah(x, trig)` | Sample & Hold latched on rising edge (`trig > 0 && prev_trig <= 0`) | Struct member `SahState _sah_<id>;` |
| `mtof(n)` / `ftom(f)` | MIDI note `[0..127]` <-> Hz (`A4 = 440.0`) | Inline `440.f * exp2f((n - 69.f) / 12.f)` |
| `dbtoa(db)` / `atodb(gain)` | Decibel <-> Linear amplitude gain (+ `halfpi`, `Math.*`, `sinh/cosh/exp2/log2/log10/hypot/sign/trunc/fract/atan2`, variadic `min`/`max`) | Inline `powf` / `log10f` |
| `d.cubic(t)` / `d.read(t)` / `wave.lookup(ph)` | 4-pt cubic & linear delay tap + `wave.write/read/lookup/size` | Header-only circular buffer & table lookup |
| `spectral name(N, ov)` | Overlap-add Hann STFT processor (`N` in `{64..16384}`, `ov` in **`{4, 8}`**; invoked `name(in1)`) | `SpectralStftRunner<N, ov>` template in `ExportManifest` |

---

## 2. Studio Canvas, Inspector & Front Panel Commercial Ergonomics

### A. Complete Keyboard Shortcut Matrix (`PlugitStudio`)
| Shortcut | Scope | Exact Action |
|---|---|---|
| `Ctrl/Cmd + P` | Global | Toggle **`Edit Mode`** <-> **`Perform Mode`** (hover-reveal header) |
| `Ctrl/Cmd + Alt + E` | Global | Toggle Left **Explorer Drawer** (`Files | Nodes | Modules | Lab | Assist`) |
| `Ctrl/Cmd + I` | Global | Toggle Right **Inspector Drawer** |
| `Ctrl/Cmd + Alt + P` | Global | Toggle Split-Docked **Front Panel Editor** |
| `Ctrl/Cmd + U` | Selected Node(s) | Cycle / Toggle **`Show UI Only`** (`Show Params` <-> `Show UI Only`) |
| `H` | Selected Node(s) | Toggle **`Hide Unconnected`** pins/rows & illuminate header `...` badge |
| `B` | Selected Node(s) | Toggle click-free **`Bypass`** |
| `F1` | Selected Node | Open Interactive Playable **`Help...`** Popout Window |
| `Ctrl/Cmd + G` | Canvas / Layers | Wrap selected nodes in `GraphGroupFrame` / Group selected Front Panel layers |
| `Ctrl/Cmd + L` | Layers Palette | Lock / Unlock selected widget or Layer Group (cascades to children) |
| `F2` | Selected Node / Layer | Inline rename label |
| `Ctrl/Cmd + C/V/X/D` | Canvas | Copy/Paste/Cut/Duplicate nodes + internal wires **+ bound Front Panel widgets & Layers (`+24px`)** |
| `Ctrl + Shift + Drag` | Canvas Node | Move freely ignoring both grid snap and straight-cable auto-align |
| `Ctrl/Cmd + Click` | Empty Front Panel | Toggle **Panel Layout Lock** (`Edit Layout` <-> `Live Interactive Preview`) |
| `Arrow` / `Shift+Arrow` | Front Panel Widgets | Nudge selected widgets `1 px` (`Shift` = `10 px` / 1 grid step) |
| `Ctrl + Shift + H / V` | Front Panel Widgets | Distribute selected widgets Horizontally / Vertically |

### B. Note-Name-to-Hz Conversion Reference (`A4 = 440.0 Hz`, Scientific C3/C4 Toggle)
- Regex grammar on double-click of frequency parameter fields: `^([A-Ga-g])([#b]?)(-?\d)(?:\s*([+-]\d+(?:\.\d+)?)\s*c)?$`
- Supports standard Hz (`"440"`, `"1.2k"` -> `1200.0`) AND musical pitches (`"C3"` -> `261.6256 Hz` under MIDI-60=C3 standard OR `130.8128 Hz` if user selects C4=MIDI-60 in `Settings`), `"A4"` -> `440.00 Hz`, `"Eb2 +15c"`.

### C. Front Panel Floating Toolbar & Canvas Resolution Matrix
- Toolbar items (left-to-right): `[::] Drag Grip`, `[◧] Expand/Collapse`, `[☰] Layers Palette`, `[🔒] Panel Lock`, `[#] Grid Show`, `[🧲] Snap + Size (1..80px)`, `[⊞] Align/Distribute Popover`, `[🔍 Fit | 100% | Zoom 15..500%]`, `[480x300 ▾] Dimension Presets (480x300, 640x400, 900x360, 900x540, 1280x720, Custom...)`, `[🎨 BG Swatch / Image Fit: Fill|Fit|Stretch|Tile]`, `[❐] Detach Window`, `[📌] Pin Stay-on-Top`.
- Context-Menu extras: `Grid In Front`, `Cable Alpha (0..100%)`, `Copy/Paste Size`, `Copy/Paste Appearance (With Text | Without Text)`, `Use for All Widgets`, `Original Size` (for Modules), `Show in Front Panel` (flashes widget + reveals in Layers tree), `Show in Graph`.

---

## 3. `The Lab` Procedural Engine & Offline `style.md` AI Assist (`Phase 6C–6D`)

### A. `The Lab` Synthesis Topologies (`LabGenerator`)
| Flavour Tag | Voice Architecture Generated | Modulation & Front Panel Controls |
|---|---|---|
| `Keys` | Poly 8–16v (`Basic/Wavetable/FM` + warm `SVF/Ladder` + velocity->cutoff + Stereo Chorus + Plate Reverb) | Brightness, Velocity Sense, Key Follow, Chorus, Space |
| `Pad` | Poly 8–16v (`Supersaw/Wavetable` + slow attack `MSE/ADSR` + dual `LFO` morph + `Shimmer Reverb`) | Drift, Shimmer, Swell, Filter Sweep, Width |
| `Lead` | Mono/Legato (`Note Priority: Stack` + `Glide` + Dual Detuned Osc / `Hard Sync` + `Ladder` + `Delay`) | Glide, Sync/Fold, Drive, Bite, Delay Mix |
| `Bass` | Mono (`Sub Osc` + `Saw/FM2` + `Diode Ladder` + `Asym Drive` + Tight `AR` Punch Envelope) | Sub Level, Growl, Filter Punch, Drive, Mono Width |
| `Pluck` | Poly (`Karplus-Strong` or short percussive FM + fast exponential `Trig Env` + `Ping-Pong Delay`) | Damp, Timbre, Pluck Decay, Echo, Bloom |
| `Weird` | Poly/Parallel (`Chaos`/Lorenz -> `Phase Dist`/Spectral Morph + `Freq Shifter` + `Random Loop`) | Chaos Rate, Warp, Alien Shift, Entropy, Mix |

### B. Offline `Assist` `style.md` Theme Parsing Rules
- Active style folders selectable via **`Style -> New style folder...`** or **`Style -> Choose a folder...`** (scaffolds `style.md`, `references/`, `examples/` and re-reads live on every prompt without restart).
- **Exact Format (Plain Header-First `key: value`, NO YAML `---` Fences):** Reads header keys until first non-key line, **strips HTML `<!-- ... -->` comments**, and treats remaining text (`<= 6,000` chars) as plain prose rules; partial `#RRGGBB` palettes auto-derive harmonious missing colors:
  ```text
  look: hardware        # software | vector | hardware
  background: #12151C
  plates: #1B202B
  text: #E5EAF2
  light: #38BDF8
  knobs: brushed_cap
  font: Inter
  Always group oscillators in a dark beveled metal plate on the left and reverb/delay tabs on the right.
  ```
- **Visual Hints (`references/`):** Reads the **first `4` `.png`/`.jpg` files sorted alphabetically**, downscaled prior to k-means / BYOK extraction `(bgColor, surfaceColor, accentColor, textColor, widgetDensityScore)`; strictly ignores `examples/`. **`Effort` Scope:** `Quick`/`Standard` apply style to colours/font/controls/audio rules; `Crafted` applies style to everything including custom panels & `references/`.

---

## 4. Complete 28-Widget Front Panel Specification (`src/nodes/ui/` & `src/runtime/WidgetRenderer`)

| Widget (`typeId`) | Patch Graph Pins (`In` -> `Out`) | Front Panel Rendering & Interactive Contract |
|---|---|---|
| `ui.widget_knob` | `Mod In`, `Appearance` -> `Value CV`, `Changed` | Vector rotary dial / Hardware 3D cap / Value readout / Double-click exact & Note-Name entry / `Shift` fine drag |
| `ui.widget_slider` / `_thumb` | `Mod In`, `Appearance` -> `Value CV` | Vertical or Horizontal track; `_thumb` variant exposes custom handle icon & corner radius |
| `ui.widget_range_slider` | `Appearance` -> `Min CV`, `Max CV` | Dual-thumb interactive range bar (`Low..High`) clamped cleanly (`min <= max`) |
| `ui.widget_xy_pad` | `Appearance` -> `X CV`, `Y CV`, `Down Gate` | Vector crosshair pad with optional decay trail, snap grid & corner labels |
| `ui.widget_button` | `Appearance` -> `Trig Data`, `Down`, `Hover`, `Up` | Momentary pushbutton emitting clean sample-accurate `Data` triggers |
| `ui.widget_toggle` | `Set`, `Appearance` -> `State Bool`, `Changed` | Latched hardware LED switch with custom On/Off text & color swap |
| `ui.widget_combobox` | `Index/Label`, `Appearance` -> `Index`, `Label` | Styled dropdown menu driven or read via both integer index and label text |
| `ui.widget_radio_group` | `Appearance` -> `Index`, `Mask Data` | Segmented switch strip supporting `Single` (radio) or `Multi` (bitmask toggles) |
| `ui.widget_midi_keyboard` | `MIDI In (HL)`, `Appearance` -> `MIDI Out` | Scrollable playable piano (`C-1..G9`), Y-position velocity, glissando swipe, held-key glow |
| `ui.widget_text` / `_input` | `Text Data`, `Appearance` -> `Edited Text` | Static label/readout (`text`) OR live editable box (`text_input`) emitting strings |
| `ui.widget_image` | `Appearance` -> (visual) | Embedded PNG/JPG/SVG texture (`Fill | Fit | Stretch | Tile`, alpha tint) |
| `ui.widget_film_strip` | `Value CV`, `Appearance` -> `Value CV` | Hardware sprite-sheet scrub (`frameCount`, vertical/horizontal slice orientation) |
| `ui.widget_file_drop` | `Appearance` -> `Path Data`, `Loaded Bang` | Drag-drop target box for `.wav`/`.mid`/`.scl`/`.pluglook` feeding downstream loaders |
| `ui.widget_sample_view` | `Buffer Ref`, `Playhead CV` -> `Start`, `End` | Interactive zoomed audio waveform with draggable loop/start/end crop handles |
| `ui.widget_sampler` | `Sample Ref`, `Appearance` -> `Trigger` | Multi-zone sampler pad & mini waveform summary widget |
| `ui.widget_midi_drag_export` | `MIDI Pattern`, `Appearance` -> (drag out) | Native OS file drag source creating temp `.mid` on drag-start into DAW timeline! |
| `ui.widget_states` | `Recall Index`, `Save Trig` -> `Active State` | Snapshots up to `32` presets across bound widget values **AND Layers Eye Visibility**! |
| `ui.widget_state_morpher` | `Morph Pos`, `State A`, `State B` -> (drives widgets) | Continuous cross-interpolation across saved `States` snapshots at `60 Hz` |
| `ui.widget_preset_manager` | `Next`, `Prev` -> `Preset Name` | Embeddable hardware-styled preset switcher (`<`, `>`, dropdown, Save) inside exported plugins! |
| `ui.widget_loop_ring` | `Phase CV`, `Color` -> (visual) | Circular progress/clock phase indicator ring (`Thickness`, `StartAngle`, `Sweep`) |
| `ui.widget_envelope_view` | `Env Node Ref`, `Appearance` -> (edits node) | Interactive Perform-mode draggable ADSR/MSE curve directly linked to source envelope |
| `ui.shape` / `ui.box_shadow` / `ui.widget_polygon_shadow` | `Appearance` -> `Style Out` | Vector primitives (`Square`, `Rect`, `Circle`, `Tri`, `Arc`, `Line`, `Polygon`) + glow/elevation shadows |
| `ui.colour` / `ui.appearance_changer` | `JSON Text / R,G,B,A` -> `Appearance` | Real-time programmatic styling (`{"panelX": 120, "panelY": 40, "panelW": 90, "panelH": 90}`) |
| `ui.jack_in` / `ui.jack_out` | `Audio/CV/Midi/Data` -> `Audio/CV/Midi/Data` | Live Perform-mode Eurorack socket permitting click-drag cable patching directly on Front Panel! |

---

## 5. Mandatory Verification Matrix for Phase 5 & Phase 6 Gates

| Gate Target | Test Suite File (`tests/`) | Mandatory Assertions |
|---|---|---|
| **Parity UX (`5.1–5.40`)** | `test_phase5_parity_ux.cpp` | 3 Node view modes roundtrip, `H` hide/auto-reveal, `+24px` Copy-Paste preserves Front Panel widgets & Layers, `"C3"`->`261.63Hz` parser, Choice option-label routing, Group proportional scaling, `States` visibility snapshots, `.pluglook` 1-Undo |
| **Datit v2 (`5.41–5.75`)** | `test_datit_v2.cpp` | `step` quantization, `shared data` single allocation across 16 poly voices, `feed` worker thread `0` audio allocs, `latency` PDC host alignment, `spectral` STFT reconstruction `>110 dB SNR`, `switch`/tuple bytecode == C++ transpiler output (`<1e-6`), `pluginval` L10 on exported `spectral` VST3 |
| **Scene 3D & Jolt (`5.76–5.125`)** | `test_phase5d_scene3d_jolt.cpp` | 60Hz Jolt + `Tempo` sync determinism, `Hinge`/`Spring` Joint `Value`/`Speed` emissions, `PhysicsToAudioRing` `0` allocs, Surface `<=32` op compiler, `343 u/s` Doppler/Occlusion/HRTF ITD math, `30Hz` headless spatial update, exported 3D `.vst3` `pluginval` L10 |
| **VST3 Sandbox (`6.1–6.28`)** | `test_phase6a_vst3_sandbox.cpp` | Intentional crash in `PlugitCrashDummy.vst3` leaves `PlugitStudio` alive, watchdog timeout zero-fills audio (`0` allocs), base64 chunk lossless reload, `ExportValidator` blocks un-bounced external VST3 |
| **Catalog & Lab/Assist (`6.29–6.140`)** | `test_phase6_catalog_and_lab.cpp` | All `525+` nodes pass `44.1k`–`192k` Hz (`ScopedNoAllocs`, `0` NaN), 16v `Poly Module` auto-sleep, `The Lab` 100-seed sweep, `style.md` + `references/` parser, 525+ `Help...` patch smoke suite, exported Showcase `VST3`/`CLAP` `pluginval` L10 `SUCCESS` |

---

## 6. Datit v2 Rate-Hoisting Optimizer, Hot-Reload & Visual Patch View (`Nucli` Parity+)

1. **Three-Tier Rate-Hoisting Compiler (`DatitAnalyzer`):**
   - **Compile-Time Folding:** Pure constant math (`let g = dbtoa(-6)`) evaluates once during bytecode emission.
   - **Block-Rate Hoisting:** Expressions depending solely on `param` + constants (`let c = tan(pi * cutoff / samplerate)`) compute cleanly **once per `64`-sample sub-block** instead of repeating 64x per sample!
   - **Per-Sample Inner Loop:** Only sample-dependent audio (`in1..in16`), `history`, `delay`, and stateful built-ins execute sample-by-sample inside `executeSubBlock()`.
2. **Error-Resilient Clickless Hot-Reload:**
   - Syntax/type errors show highlighted status-line click links without interrupting the previously active valid audio program (`Run` `Ctrl/Cmd+Enter` forces state clear: resets `history`, zeroes `delay`, empties `shared data`, re-runs `init` & `feed`).
   - State (`history`, `delay`, `data`) persists seamlessly across live code edits whenever `in*/out*/param` signatures remain stable.
   - Runaway `NaN`/`Inf` blowups trigger non-crashing brief auto-mute + state reset + clear warning banner.
3. **Exact Constraints & Advanced Features:**
   - **`spectral name(frameSize, overlap)`:** Exact valid `frameSize` ∈ `{64, 128, 256, 512, 1024, 2048, 4096, 8192, 16384}`, `overlap` ∈ `{4, 8}`. Inside `spectral`: read `bin` (`0..bins-1`), `freq`, `param`, `data`/`shared data`, write `mag`, `phase` (`-π..π`). Separate state per call site; dry audio in the same script uses explicit `delay dry(frameSize)` to phase-align!
   - **`feed name { ... }`:** Up to **`8` feeds per node** adding file-drop row + trigger pin accepting `.wav`/`.aiff`/`.flac`/`.ogg`/`.mp3` (up to `~6 min @ 48kHz`). Executes offline on `DatitFeedWorker` (`in1/in2` = resampled file audio, isolated `history`/`delay`, writes `shared data`, adds `0` latency when `spectral` stays inside `feed`).
   - **`init { ... }` & `shared data`:** `init` executes once on load/`Run` to precompute wavetables; `shared data` survives voice stop, code edit, and MIDI panic across poly voices (`1` copy RAM).
   - **Bidirectional `Patch` View Extensions:** Features **`Code` Box** (wraps `if`/loops into collapsible resize-to-code box convertible `Turn into Boxes` <-> `Turn into Code Box`), **`At the Top`** header box (stores `data`, `init`, `latency`, `feed`), dashed cycle lines for `History`/`Delay`, and step-to-wave **Data->Audio Auto-Smoothing Badges** on Gold wires!
   - **External Editor Launcher (`Settings -> General -> Code editor`):** Direct launch presets for `VS Code`, `Cursor`, `VSCodium`, `Sublime Text`, `Notepad++`, `BBEdit`, `Nova`, `Zed`, or custom CLI executable + live `File` pin hot-reload!

---

## 7. Complete Default Skin Hex Palette (`Settings -> Appearance` 22 Tokens) & Startup Rules

| Group | Exact Token Name & Default Hex (`Default` Skin) | Scope |
|---|---|---|
| **Interface (9)** | `Background` `#060909`, `Main/Accent` `#00F0FF`, `Chrome` `#0E1111`, `Surfaces` `#151818`, `Hover` `#1F2222`, `Borders` `#2F3232`, `Interface Text` `#EDF1F2`, `Secondary Text` `#A2A5A6`, `Text on Accent` `#182226` | Local Start Screen, Library, Header, Inspector, Settings |
| **Signals (7)** | `Audio` `#D8B65A`, `MIDI` `#FF4D6D`, `Data` `#5CB8FF`, `CV` `#82DCA0`, `Objects` `#A47BFF`, `Material` `#FF9147`, `Surface` `#ED78BF` | Graph pins/wires & Front Panel Jacks |
| **Canvas (6)** | `Graph BG` `#0C1011`, `Grid` `#00F0FF`, `Node Body` `#060909`, `Scene Nodes` `#A47BFF`, `Front Panel` `#101516`, `Panel Grid` `#00F0FF` | Graph editor & Front Panel surround (`Text Contrast 0..100%`) |

- **Startup & Template Semantics:** `Settings -> General` configures `Show Start Screen on Start`, `Open in` (`Perform | Create`), and `Start with` (`Poly Synth`, `Sequenced Synth`, `Stereo Effect`, `Tremolo FX`, `MIDI Effect`, `Empty Project` — `Empty Project` always boots in `Create`).
- **Zero-Allocation Runtime Guard on All New Controls (`Phase 5.1–5.75`):** Verified via Catch2 `ScopedNoAllocs` and zero UI-thread locks during ASIO/WASAPI standalone processing.
