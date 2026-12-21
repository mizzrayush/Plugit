# Plugit Studio — Complete Feature & Architecture Guide

**Version:** `1.0.0` · **Namespace:** `plugit::` · **Patch Format:** `.plugit` · **Bundle ID:** `com.plugit.studio`  
**Stack:** C++20 · JUCE 8+ · `clap-juce-extensions` · OpenGL 3.3 Core · QuickJS · Jolt Physics · ARA SDK 2.3.0 · ONNX Runtime · `llama.cpp` v1.1.1

> **Plugit Studio** is a real-time modular synthesizer, audio FX rack, visual patching environment, live DSP coding IDE, ARA2 vocal studio, 2D/3D GPU interface and game engine, offline multi-LoRA AI co-designer, and **direct native plugin exporter**—capable of compiling patches into self-contained Standalone executables, VST3, and CLAP plugins (plus Linux/WSL2 and portable macOS source bundles).

---

## At-a-Glance Metrics

| Metric | Verified Value | Details |
| :--- | :--- | :--- |
| **Built-in Nodes** | `617` | Across `67` categories & `33` namespaces, `7` typed signal streams |
| **Scene Studio UI Widgets** | `48` | `SceneWidgetKind` (`0..47`) + OpenGL 3.3 shaders, 3D PBR, QuickJS & WebView2 |
| **Showcase Patches** | `56` | Hand-crafted playable instruments, FX racks, shaders, and demos |
| **Datit v2 DSP Scripts** | `73` | Live-coded sample-accurate examples & building blocks |
| **GLSL Shader Presets** | `35` | `#version 330 core` audio- and parameter-reactive fragment shaders |
| **Interactive Help Patches** | `613` | Per-node `.plugit` documentation patches |
| **Learn Tutorials** | `75` | Structured interactive lessons in the built-in Learn catalog |
| **Architecture Decisions** | `18` | `ADR-001` through `ADR-018` |
| **Codebase Scale** | `782` files / `245,127` LOC | `src/` + `sdk/` + `tests/` (`811` files / `252,291` LOC incl. tools & ML pipeline) |
| **Windows Installer** | `1,352.9 MB` | `PlugitStudio-1.0.0-x64-Setup.exe` (includes offline multi-LoRA AI stack) |

*Metrics verified against repository state on `2026-12-21`.*

---

## Table of Contents

1. [Real-Time Audio Engine & 6-Layer Architecture](#1-real-time-audio-engine--6-layer-architecture)
2. [Complete 614-Node Modular Catalog](#2-complete-614-node-modular-catalog)
3. [Patch Canvas, Polyphony, MPE, MIDI 2.0 & Multi-Out Routing](#3-patch-canvas-polyphony-mpe-midi-20--multi-out-routing)
4. [Scene Studio & Commercial UI Engine](#4-scene-studio--commercial-ui-engine)
5. [Datit v2 Live DSP Language, Bytecode VM & C++ Transpiler](#5-datit-v2-live-dsp-language-bytecode-vm--c-transpiler)
6. [Machine Learning & Neural Audio](#6-machine-learning--neural-audio)
7. [ARA2 Vocal & Time/Pitch Studio](#7-ara2-vocal--timepitch-studio)
8. [Sampling, Multisampling & Audio Recording](#8-sampling-multisampling--audio-recording)
9. [3D Jolt Physics, Spatial Audio & 2D Standalone Game Engine](#9-3d-jolt-physics-spatial-audio--2d-standalone-game-engine)
10. [Offline Multi-LoRA AI Assist, The LAB & Style Engine](#10-offline-multi-lora-ai-assist-the-lab--style-engine)
11. [Direct Export, Cross-Platform Pipelines, Custom C++ SDK & Packaging](#11-direct-export-cross-platform-pipelines-custom-c-sdk--packaging)
12. [Studio Productivity, Plugin Hosting, Modules, Learn, CLI & MCP](#12-studio-productivity-plugin-hosting-modules-learn-cli--mcp)
13. [Quality Engineering, Real-Time Verification & Architecture Records](#13-quality-engineering-real-time-verification--architecture-records)

---

## 1. Real-Time Audio Engine & 6-Layer Architecture

Plugit is engineered as a **strict 6-layer downward-only Directed Acyclic Graph (DAG)**. Lower layers never include or depend on higher layers, enabling headless Catch2 testing, zero-UI exported plugins, and deterministic real-time audio execution.

```mermaid
flowchart TD
    CORE["src/core (plugit_core) - Pure C++20, Zero JUCE: GraphCompiler, Tape, EpochReclaimer, Datit VM, DSP math"]
    NODES["src/nodes (plugit_nodes) - Pure C++20 + core: 614 NodeProcessors & selective NodeRegistry"]
    MODEL["src/model (plugit_model) - Message Thread: PatchDocument, SceneModel, JSON schema, Undo/Redo"]
    RUNTIME["src/runtime (plugit_runtime) - JUCE Audio + Perform UI: PlugitAudioProcessor, ParameterRouter, GPU Perform Renderer"]
    EDITOR["src/editor (plugit_editor) - Studio App Only: Patch Canvas, Scene Edit Mode, Datit IDE, LAB, AI Assist, VST3 Host"]
    EXPORT["src/export (plugit_export) - Direct Export: ExportManifest.h, SelectiveNodes.h, Asset Embedding, CMake/Ninja"]

    NODES --> CORE
    MODEL --> NODES
    RUNTIME --> MODEL
    RUNTIME --> NODES
    RUNTIME --> CORE
    EDITOR --> RUNTIME
    EXPORT --> MODEL
    EXPORT --> NODES
    EXPORT --> CORE
```

> **Runtime Isolation:** `plugit_runtime` **never** depends on `src/editor/` or `src/export/`. Exported VST3, CLAP, and Standalone binaries ship with only the runtime, the compiled patch payload, and the selectively linked DSP nodes the patch actually uses.

### Non-Negotiable Audio-Thread Guarantees

- **Zero Heap Allocations:** No `new`, `delete`, `malloc`, `free`, `std::vector::push_back`, `std::string`, or `juce::Array::add` anywhere reachable from `processBlock()`. All buffers, arenas, and voice pools are pre-allocated during `prepareToPlay()` or tape compilation on the Message Thread.
- **Zero Locks:** No `std::mutex`, `juce::CriticalSection`, `std::condition_variable`, `std::atomic<std::shared_ptr<T>>`, or blocking syscalls. Communication uses lock-free `std::atomic` scalars/raw pointers, `juce::AbstractFifo`, and SPSC ring buffers.
- **Zero UI or Graph Traversal:** The audio thread never touches `juce::Component`, `PatchDocument`, or maps. It executes only a flat, cache-friendly contiguous `CompiledExecutionTape`.
- **Fixed Sub-Block Processing:** Audio and CV run in fixed `kSubBlockSize = 64` sample chunks (slicing arbitrary host block sizes seamlessly) for predictable cache locality and uniform inter-node feedback latency.
- **Denormal & NaN Safety:** `juce::ScopedNoDenormals` guards `processBlock()` entry, and master outputs are sanitized against NaN and Inf values.

### Graph Compilation & Lock-Free Hot-Swapping (`ADR-001`, `ADR-004`)

1. Any graph mutation on the Message Thread invokes `GraphCompiler::compile()`.
2. **Topological Sort & Fan-In Resolution:** Kahn's algorithm orders nodes deterministically; N-to-1 cable merges automatically insert scratch `SumAudioStep`, `MergeMidiStep`, or `MergeDataStep` instructions.
3. **Cycle Breaking:** Feedback loops across nodes are broken automatically with `UnitSubBlockDelayNode` (64-sample delay). True single-sample `z^-1` feedback runs inside per-sample nodes and `datit.vm`.
4. **Epoch-Reclaimed Atomic Publish:** The active tape is swapped via `std::atomic<CompiledExecutionTape*>` (`memory_order_release`). The audio thread loads it with `memory_order_acquire` and increments an active-reader epoch counter around `executeSubBlock()`. A Message Thread `juce::Timer` reclaims retired tapes only after the audio thread epoch advances past retirement.

### Dual-Mode `ParameterRouter`

- **Studio Mode:** Dynamic 128-slot automation parameter bus so patching and rewiring stay instant inside Plugit Studio.
- **Exported Mode:** Exact baked parameter manifest generated per plugin via `ExportManifest.h` with native DAW parameter names, ranges, units, and host automation support.

---

## 2. Complete 614-Node Modular Catalog

Plugit provides **`614` built-in nodes** across **`67` categories** and **`33` namespaces**, connected via **`7` strictly typed signal streams**:

| Signal Stream | Purpose |
| :--- | :--- |
| **`Audio`** | Floating-point audio buffers processed in 64-sample sub-blocks |
| **`CV`** | Sample-accurate control voltages (envelopes, LFOs, pitch, modulation) |
| **`Midi`** | Timestamped MIDI 1.0, MPE, and MIDI 2.0 UMP event streams |
| **`Data`** | Discrete messages, triggers, numeric/event values, strings, and lists |
| **`SceneObject`** | 2D/3D scene graph nodes, transforms, physics bodies, and cameras |
| **`SceneMaterial`** | PBR materials, shaders, lighting properties, and textures |
| **`SceneSurface`** | Surface definitions, procedural mappings, coordinates, and noise fields |

### Catalog Breakdown by Functional Domain

| Domain | Count | Namespaces / Categories & Highlights |
| :--- | :---: | :--- |
| **Datit Curated DSP Library** | `81` | `datit.*` — `datit.vm` plus Synth (`14`), FX (`16`), Distortion (`14`), Filters (`12`), Dynamics (`6`), Modulation (`5`), Math (`5`), Utility (`4`), Analysis (`3`), Mastering (`1`) |
| **Effects, Dynamics, Reverb & Spectral** | `68` | `fx.*` — Effects (`21`), Reverb & Convolver (`10`), Dynamics (`9`), Distortion (`6`), Spectral FX (`6`), Spectral & Time FX (`6`), Delay & Mod (`6`), Spectral (`4`), Granular (`1`). Includes `fx.neural_amp`, `fx.ott_multiband`, `fx.convolver`, `fx.paul_stretch`, `fx.vocoder_16`, `fx.spectral_morph_xy`, `fx.tape_echo`, `fx.bbd_delay` |
| **MIDI, Composition & Sequencers** | `79` | `midi.*` (`51`), `comp.*` (`14`), `seq.*` (`14`) — `midi.mpe_out` (MIDI 2.0 UMP/MPE), `midi.arp_pro`, `midi.euclidean_midi`, `midi.markov_melody`, `midi.turing_machine`, `comp.chord_prog`, `comp.voice_leader`, `seq.step_seq32`, `seq.piano_roll_mini`, `seq.drum_grid8` |
| **Oscillators, Instruments & Generators** | `25` | `osc.*` (`12`), `inst.*` (`10`), `gen.*` (`3`) — Wavetable, FM2/FM4 DX, additive, Karplus-Strong, modal percussion, drawbar organ, analog brass, `gen.sampler`, `gen.multisampler`, `gen.impulse` |
| **Filters & EQ** | `25` | `flt.*` — SVF, Moog Ladder, Oberheim SEM, Diode Ladder, Korg-35 MS-20, Sallen-Key, Vactrol LPG, Formant, Biquad, Comb, Tilt, `flt.linear_phase_eq` |
| **Modulation, Containers, Poly & Microtonal** | `73` | `mod.*` (`36`), `sub.*` (`22`), `cv.*` (`8`), `poly.*` (`7`) — ADSR, DAHDSR, AHD, LFO, slew, env follower, `mod.poly_module`, `mod.parallel_module`, `mod.rack_canvas`, `mod.quantizer_edo`, `mod.scala_mapper`, `mod.just_intonation` |
| **Samplers & Clips** | `10` | `sampler.*` (`10`) — `sampler.multi_zone`, `sampler.clip_track`, `sampler.slicer`, `sampler.drum_pad16`, `sampler.granular_cloud`, `sampler.partials` (plus `gen.sampler` & `gen.multisampler` under Generators) |
| **Routing, Buses, I/O, Math, Logic & Analysis** | `157` | `math.*` (`26`), `data.*` (`25`), `route.*` (`21`, incl. `route.matrix_8x8` & Mid/Side), `logic.*` (`19`), `util.*` (`17`, incl. `util.recorder`, `util.audio_player`, `util.folder_list`, `util.file_info`, `util.gamepad`, `util.keyboard`), `bus.*` (`14`), `ana.*` (`12`, LUFS, True Peak, FFT, Pitch, Onset), `sys.*` (`10`), `core.*` (`9`, incl. `core.audio_out_bus` up to 16 stereo / 32 ch), `conv.*` (`3`), `audio.*` (`1`) |
| **Scene 2D, 3D PBR, Surfaces & UI Nodes** | `93` | `scene.*` (`26`), `scene3d.*` (`29`, incl. interactive 3D controls, jacks & catenary cables), `ui.*` (`23`), `surface.*` (`8`), `scene2d.*` (`7`) — Full procedural UI, 3D PBR, Jolt physics, spatial audio, 3D modular racks, and 2D game world graphs |
| **ARA2, Machine Learning & Plugin Hosting** | `6` | `ara.*` (`4`: `clip_reader`, `pitch_editor`, `time_align`, `harmony_gen`), `ml.onnx_runtime` (`1`), `host.vst3` (`1`) |
| **Total Unique Built-in Nodes** | **`617`** | Exact sum across all `33` namespaces |

*Counts above are grouped strictly by `typeId` namespace prefix so every node is counted exactly once (`81 + 68 + 79 + 25 + 25 + 73 + 10 + 157 + 93 + 6 = 617`).*

---

## 3. Patch Canvas, Polyphony, MPE, MIDI 2.0 & Multi-Out Routing

- **Infinite Visual Patch Canvas:** Smooth pan/zoom, color-coded Bezier cables matching signal types, live signal/RMS activity indicators, interactive minimap, grid snapping, **Auto-Tidy** layout, collapsible organizational **Frames**, searchable `+ Node` palette, and rich right-click context menus.
- **Inline Custom Node Views:** Specialized nodes embed live interactive controls directly on the canvas—including `InlineOnnxNodeView`, `InlineAraNodeView`, `InlineRecorderNodeView`, `InlineAudioPlayerNodeView`, and `InlineMultisamplerNodeView`.
- **Undo/Redo Command History:** Deterministic message-thread command stack covering node edits, wiring, parameter tweaks, layout moves, and AI Assist applications.
- **Polyphonic & Parallel Containers (`ADR-008`):**
  - `mod.poly_module`: Up to **16 voices**, configurable voice stealing modes, mono note priority, oversampling, stereo voice spread, MIDI panic, and per-voice modulation isolation.
  - `mod.parallel_module`: Multi-lane parallel signal processing and dry/wet blending.
- **MPE & MIDI 2.0 Expression:** Full MPE support (per-note pitch bend, slide CC74, channel pressure, configurable bend range), MIDI 2.0 Universal MIDI Packet (UMP) output via `midi.mpe_out`, and CLAP polyphonic modulation and note expressions on export.
- **Multi-Output & Sidechain Routing:** `core.audio_out_bus` supports up to **16 stereo output pairs (32 discrete channels)** alongside dedicated `core.sidechain_in` for ducking, vocoders, and external keying.

---

## 4. Scene Studio & Commercial UI Engine

Plugit separates **Scene Studio Edit Mode** (design-time visual builder inside `src/editor/`) from **Perform Mode** (lightweight GPU runtime inside `src/runtime/` that powers exported plugins with zero editor overhead).

### All 48 Built-in `SceneWidgetKind` Controls & Displays

| Group | Widgets |
| :--- | :--- |
| **Continuous Controls** | `RotaryKnob`, `VerticalSlider`, `HorizontalSlider`, `XYPad`, `RangeSlider`, `SliderThumbV`, `SliderThumbH`, `Stepper`, `RadioGroup`, `ComboBox` |
| **Buttons & Text** | `ToggleButton`, `MomentaryButton`, `DiceButton`, `Label`, `TextInput` |
| **Meters & Visualizers** | `LevelMeter`, `ScopeDisplay`, `SpectrumAnalyzer`, `EnvelopeView`, `AnalogVuDual`, `TapeReelMeter`, `LedReadout`, `SampleView`, `LoopRing` |
| **Musical & Timeline** | `Keyboard`, `ChordStrip`, `StepLaneGrid`, `RadialStepSequencer`, `MseEditor`, `MidiDragExporter`, `AraTimelineEditor` |
| **State, Presets & Containers** | `TabRack`, `RackCanvas`, `States`, `StateMorpher`, `PresetManager`, `JackIn`, `JackOut` |
| **Graphics, Shaders & Scripting** | `Image`, `FilmStrip`, `FileDrop`, `Shape`, `PolygonShadow`, `ShaderOrb`, `ShaderViewport`, `Viewport3D`, `ScriptCanvas` |

### Boutique Look v2 & Hardware Styling (`ADR-012`)

- **5 Built-in Skin Presets:** `ObsidianCyan`, `Rhythm808Analog`, `NacrePearl`, `GlassLight`, `RadioDeepNavy`.
- **Customizable Control DNA:** `8` look modes, `5` knob styles, `4` slider styles, `4` keyboard styles, `3` meter styles, and `3` toggle styles.
- **Tactile Hardware Framing:** Configurable wooden side cheeks (`hasWoodCheeks`), corner rack screws (`cornerScrews`), brushed/chrome bezels (`bevelChrome`), layer groups, **`75%–200%` HiDPI UI scaling**, and keyboard focus / accessibility labels.

### Three High-Craft Visual Rendering Backends

1. **OpenGL 3.3 Core Shader Engine:** `ShaderViewport` and `ShaderOrb` execute `#version 330 core` GLSL fragment shaders driven by `u_param0..7` live parameter uniforms and audio/RMS reactivity, shipping with **`35` built-in shader presets**.
2. **QuickJS `ScriptCanvas`:** Write procedural 2D custom UI canvases in embedded QuickJS with **3-pass Gaussian frosted blur** and **3D ray-pick** interaction support.
3. **Offline WebView2 HTML/CSS/JS UI Engine:** Opt-in `useWebViewUi` mode powered by Microsoft Edge WebView2 using a bidirectional `window.__PLUGIT__` JavaScript bridge for parameter sync and telemetry. Strictly **offline** (zero external URLs or CDN dependencies), including `3` starter templates (`SHATTER`, `SHOAL`, `ESTELS`).

---

## 5. Datit v2 Live DSP Language, Bytecode VM & C++ Transpiler

**Datit v2** is Plugit's built-in sample-accurate DSP language (`ADR-003`), designed for expressing custom oscillators, nonlinear filters, saturation models, and single-sample feedback networks that cannot be built cleanly at 64-sample block granularity.

- **Clean DSP Syntax:** Supports `@name`, `in` / `out` declarations, `param`, `buffer`, `history`, and per-sample `sample { ... }` execution blocks with true `z^-1` feedback.
- **Zero-Allocation Bytecode VM (`datit.vm`):** Compiles live inside Plugit Studio and runs safely on the real-time audio thread without heap allocations or locks.
- **Integrated Datit IDE:** Dedicated code editor workspace with live compilation feedback, diagnostics, and immediate auditioning.
- **Curated Library:** Ships with **`73` Datit example scripts** plus **`81` pre-built `datit.*` catalog nodes** spanning synthesis, distortion, filters, FX, dynamics, modulation, math, analysis, utilities, and mastering.
- **Native C++20 Transpiler (`plugit-cli transpile`):** During Direct Export, Datit scripts can be transpiled directly into native C++20 DSP code for maximum runtime efficiency in exported VST3/CLAP/Standalone builds.

---

## 6. Machine Learning & Neural Audio

Plugit supports real-time neural audio workflows without locking users into a single hardcoded model family or Python runtime.

### Generic Built-in ONNX Runtime Node (`ml.onnx_runtime`, `ADR-018`)

- **Model-Agnostic Inference:** Load any user-supplied `.onnx` model directly into a patch—enabling stem separation, audio-to-MIDI / pitch detection, neural denoising, transient/timbre classifiers, or custom neural audio effects.
- **Lock-Free Off-Audio-Thread Execution:** Audio frames flow through lock-free SPSC ring buffers to a dedicated inference worker thread, preserving strict real-time safety on `processBlock()` with frame/hop/sample-rate adaptation.
- **Inline Studio UI:** `InlineOnnxNodeView` provides an embedded `.onnx` file picker, model info, inference latency reporting, and runtime status telemetry directly on the patch canvas.
- **Direct Export Packaging:** Automatically bundles the sidecar `onnxruntime.dll` and honors per-patch embedded vs. `user_supplied` `.onnx` model policies.

### Neural Amp Modeling (`fx.neural_amp`)

- Real-time **RTNeural / NAM (Neural Amp Modeler)** engine inside the audio graph for running guitar amp captures, cabinets, and analog hardware profiles with low latency.

---

## 7. ARA2 Vocal & Time/Pitch Studio

Built on the **Celemony ARA SDK 2.3.0** (`ADR-016`), Plugit provides full offline vocal/audio analysis and elastic time/pitch manipulation through **`4` specialized ARA2 nodes** and a dedicated timeline widget:

- **Nodes:** `ara.clip_reader`, `ara.pitch_editor`, `ara.time_align`, `ara.harmony_gen`.
- **Analysis Pipeline:**
  - **YIN Pitch Tracking** & automatic note segmentation
  - **Key & Chord Detection** across analyzed audio clips
  - **HFC Transient & Tempo Detection**
  - **DTW (Dynamic Time Warping) Alignment** for vocal/guide track tightening
  - **Sibilance Protection** during pitch/time manipulation
- **Rendering & Output:**
  - **Signalsmith Stretch** high-quality time-stretching and pitch-shifting
  - **4-Voice Harmony Generation**
  - **Standard MIDI File (SMF) Note Extraction** from analyzed pitch contours
- **Interactive UI:** `AraTimelineEditor` Scene Studio widget and `InlineAraNodeView` on the patch canvas for inspecting and editing detected notes directly.

---

## 8. Sampling, Multisampling & Audio Recording

- **SFZ Multisampler (`gen.multisampler`):** Load SFZ instrument definitions with multi-zone key/velocity mapping, **Direct-From-Disk (DFD)** streaming for large libraries, `.plugsamplepack` bundle format, and the embedded `InlineMultisamplerNodeView`.
- **Specialized Sampler Nodes:** `sampler.multi_zone`, `sampler.clip_track`, `sampler.slicer`, `sampler.drum_pad16`, `sampler.granular_cloud`, `sampler.partials`, and `gen.sampler`.
- **Audio Playback & File Utilities:** `util.audio_player` (with inline waveform/transport view) for clip auditioning and looping, plus `util.folder_list` and `util.file_info` for dynamic sample folder browsing.
- **Mastering-Grade Recorder (`util.recorder`):** Real-time audio capture directly to **WAV / RF64** with optional **TPDF dithering** and inline canvas monitoring.

---

## 9. 3D Jolt Physics, Spatial Audio & 2D Standalone Game Engine

Plugit extends modular audio into interactive 3D visuals, spatial soundscapes, and playable audio-reactive games (`ADR-006`).

### 3D Engine (`scene3d.*` — `29` Nodes)

- **GPU PBR Viewport:** OpenGL 3.3 FBO-backed PBR renderer (`Viewport3D` + `OpenGl3DPbrEngine`) supporting procedural shapes, imported 3D models, PBR materials (`scene3d.material`, `scene3d.material_mix`), and procedural `surface.*` networks (`8` nodes).
- **Interactive 3D Modular Hardware:** Physical ray-picked 3D knobs, sliders, buttons, and toggles (`scene3d.control`), 3D Eurorack patch jacks (`scene3d.jack`) with live signal-level glow, and sagging/draggable 3D catenary patch cables (`scene3d.cable` + automatic live 3D cables between patched jacks).
- **Jolt Physics Simulation:** Rigid bodies, collision shapes, and physical joints (`scene3d.physics`, `scene3d.body`, `scene3d.joint`) controllable via audio/CV/MIDI/gamepad signals.
- **3D Spatial Audio:** Spatialized sound emitters (`scene3d.sound`), listener transforms (`scene3d.listener`), and acoustic reverb zones (`scene3d.reverb_zone`).

### 2D Game Engine (`scene2d.*` — `7` Nodes)

- **Game Primitives:** `scene2d.world`, `scene2d.background`, `scene2d.sprite`, `scene2d.character`, `scene2d.enemy`, `scene2d.item`, plus `scene.game_menu` for HUDs and game states.
- **Hardware Input:** Native `util.gamepad` and `util.keyboard` nodes for real-time interactive control—allowing users to build and **export playable audio-reactive games** as standalone executables.

---

## 10. Offline Multi-LoRA AI Assist, The LAB & Style Engine

Plugit integrates **three AI patch/UI generation engines** (`ADR-009`), led by a **100% offline, multi-adapter specialist LLM stack** that runs locally with zero cloud requirement.

### Three AI Generation Engines

| Engine | Connectivity | Architecture & Strengths |
| :--- | :--- | :--- |
| **Deterministic (`Det`)** | 100% Offline | Zero-latency rule-based heuristic generator for instant synth, FX, and UI creation |
| **Local GGUF (`llama.cpp` v1.1.1)** | 100% Offline | Shared `Qwen2.5-Coder-1.5B-Instruct` (`Q4_K_M`, ~`940 MB`) base + **4 specialist QLoRA adapters** (~`74.9 MB` each) |
| **Cloud BYOK** | Online (Optional) | Bring-your-own-key external LLM endpoint for larger frontier models |

### Local Multi-LoRA Specialist Routing

- **`lora_dsp`:** Signal-chain topology, polyphony, modulation, FX chains, and custom `datit.vm` DSP scripts.
- **`lora_ui`:** Hardware-inspired Scene Studio layouts, OpenGL `#version 330 core` shaders, palette restyles, and offline WebView2 HTML/CSS/JS skins.
- **`lora_edit`:** Surgical `partial: true` patch deltas—tuning nested subgraph parameters, inserting/splicing/deleting nodes, upgrading Datit scripts, and adding aligned UI widgets.
- **`lora_game`:** Interactive 2D/3D audio-reactive scenes, Jolt physics rigs, HUDs, and game loops.

### Reliability, Guardrails & Workflow

- **Strict Grammar Enforcement:** Uses an RFC 8259 JSON GBNF grammar (`plugit_json.gbnf`) to prevent malformed syntax during local sampling.
- **2-Stage Create Orchestrator:** Splits full plugin creation into `DSP -> UI` stages with dedicated Stage-2 UI framing and a **zero-overlap widget auto-reflow** fallback pass.
- **Schema Coercion & Transactional Safety:** Automatic boolean/number schema coercion, full graph compilation, and RMS verification before applying. Invalid candidates never corrupt the active patch.
- **Interactive Modes:** `New`, `Edit`, `DSP`, and `UI` scopes; `Quick`, `Standard`, and `Crafted` token budgets (configurable cap in Settings); `Style` reference profiles; prompt templates; and live `Diff` preview.

### The LAB (Procedural Generator)

- Built-in procedural synthesizer and FX rack generator with musical macro randomization, intelligent parameter bounds, and one-click auditioning/export into the main workspace.

---

## 11. Direct Export, Cross-Platform Pipelines, Custom C++ SDK & Packaging

Plugit compiles visual patches into **clean, self-contained native C++20 audio plugins and executables** with zero Studio bloat (`ADR-002`, `ADR-011`, `ADR-013`, `ADR-017`).

### Direct Export Pipeline

- **Selective Node-Factory Linking (`SelectiveNodes.h`):** Only the specific DSP nodes referenced by the patch are compiled and linked into the output binary.
- **Manifest & Payload Codegen:** Generates `ExportManifest.h` (exact DAW parameter layout) and embeds binary patch data and audio assets via `EmbeddedAudioCodegen` (`32 MB` embed cap plus `user_supplied` external asset policy).
- **Release Optimization:** Strips `src/editor/`, `src/export/`, and unused node registries from shipped binaries.

### Target Platforms & Formats

| Platform | Export Targets | Notes |
| :--- | :--- | :--- |
| **Windows (Primary, `ADR-013`)** | `Standalone (.exe)`, `VST3`, `CLAP` | Native CMake/Ninja/MSVC build; CLAP supports polyphonic modulation & note expressions |
| **Linux / WSL2 (`ADR-017`)** | `Standalone`, `VST3`, `CLAP`, `LV2` | Cross-platform export pipeline & build verification |
| **macOS Source Bundle (`ADR-017`)** | `AU`, `AUv3`, `VST3`, `CLAP`, `Standalone` | Portable source export + generated GitHub Actions CI workflow |

### Commercial Distribution Tooling

- **Windows Installer Generation:** Automatic Inno Setup `.iss` script generation and `Setup.exe` packaging.
- **Code Signing:** Authenticode `signtool` integration hooks for signed commercial releases.
- **Opt-in Product Hooks:** Built-in `PlugitLicensingHooks.h`, `UpdateChecker`, and `CrashReporter` scaffolding for indie and commercial developers.

### Custom C++ Node SDK (`sdk/include/plugit_sdk/PlugitNodeSdk.h`)

- Author custom C++20 DSP nodes using `CustomNodeBase` and `PLUGIT_REGISTER_CUSTOM_NODE`.
- Automated static real-time hazard checking via **`plugit-cli check-sdk`** catches forbidden allocations, locks, or unsafe calls before compilation.

---

## 12. Studio Productivity, Plugin Hosting, Modules, Learn, CLI & MCP

### Out-of-Process VST3 Host & Scanner (`ADR-007`)

- Load third-party VST3 plugins inside any Plugit graph via the **`host.vst3`** node.
- Runs scanning and plugin execution inside an isolated **`PlugitHostWorker`** quarantine sandbox so crashing third-party plugins cannot terminate Plugit Studio.

### Modules, Presets & Live Performance

- **Reusable Modules (`.plugmod` / `.plugmodpack`, `ADR-010`):** Package subgraphs and UIs as drag-and-drop reusable modules inside the built-in **Modules Drawer**.
- **Preset Ecosystem (`ADR-014`):** **Factory Preset Bank Dialog** (bake up to **`128` factory presets** directly into exported plugins), **User Preset Store**, instant **A/B compare**, **64-slot MIDI Learn**, and **runtime parameter undo**.
- **Showcases:** **`56` built-in Showcase patches** ready to play, inspect, reverse-engineer, or export.

### Built-in Learning & Documentation

- **`75` Learn Lessons:** Guided interactive tutorials inside the Studio **Learn** dialog.
- **`610` Interactive Help Patches:** Dedicated `.plugit` help patch for virtually every node in the catalog.

### Command-Line Toolchain (`plugit-cli`)

| Command | Purpose |
| :--- | :--- |
| `list-presets` | List built-in presets and showcases |
| `validate` | Validate patch schema, wiring, and compilation |
| `transpile` | Transpile Datit v2 scripts into native C++20 code |
| `pack-mod` | Package a reusable `.plugmod` / `.plugmodpack` module |
| `export-factory-pack` | Export a bundled factory preset bank |
| `doctor` | Inspect local toolchain, compiler, and environment health |
| `diff` | Compare two `.plugit` patch files structurally |
| `gen-help-patches` | Generate per-node interactive help patches |
| `build-mcpb` | Package the offline MCP documentation server bundle |
| `check-sdk` | Statically audit custom C++ SDK nodes for RT hazards |
| `render` | Headlessly render patch audio output to disk |
| `export` | Run headless Direct Export builds |

### Offline MCP Documentation Server (`plugit-mcp`)

- Ships as **`plugit-docs.mcpb`**, indexing all **`614` built-in nodes** offline so external AI coding agents and IDEs can query exact port layouts, parameters, and node specs without internet access.

---

## 13. Quality Engineering, Real-Time Verification & Architecture Records

### Automated Verification Gates

- **Headless Catch2 Test Suite:** `114` test files (`32,345` test LOC) split across `plugit_tests` (pure C++20 core, nodes, graph compiler, Datit VM, ONNX, export codegen) and `plugit_runtime_tests` (JUCE runtime, parameter routing, audio processor, allocation guards).
- **Audio-Thread Allocation Guard:** Verifies strict zero-allocation execution inside `processBlock()` across **`1.95M+` assertions**.
- **Binary Plugin Validation:** Exported VST3 and CLAP plugins are validated with **`pluginval` Strictness Level 10**.

### Architecture Decision Records (`ADR-001` – `ADR-018`)

| ADR | Summary |
| :--- | :--- |
| **`ADR-001`** | Lock-free atomic tape pointer publish & epoch reclamation |
| **`ADR-002`** | Strict runtime/editor split & Direct Export architecture |
| **`ADR-003`** | Datit v2 sample-accurate bytecode VM |
| **`ADR-004`** | 64-sample feedback granularity & automatic N-to-1 port merging |
| **`ADR-005`** | Standalone Studio shell & responsive layout system |
| **`ADR-006`** | Scene graph, Jolt Physics & 3D spatial audio bridge |
| **`ADR-007`** | Out-of-process VST3 quarantine sandbox (`PlugitHostWorker`) |
| **`ADR-008`** | Polyphonic/parallel module containers & expanded node catalog |
| **`ADR-009`** | The LAB, AI Assist, Style profiles & offline MCP server |
| **`ADR-010`** | Modules drawer, parameter morphing, HiDPI scaling & accessibility |
| **`ADR-011`** | Showcase patches & release export pipeline |
| **`ADR-012`** | Boutique Look v2 visual system & inline canvas views |
| **`ADR-013`** | Windows-primary native product scope (`VST3`, `CLAP`, `Standalone`) |
| **`ADR-014`** | Factory Preset Bank model (up to 128 baked presets) |
| **`ADR-015`** | Commercial VST expansion (multisampler, recorder, multi-out, MIDI 2.0, WebView2) |
| **`ADR-016`** | ARA2 offline pitch/time/harmony analysis & host bridge |
| **`ADR-017`** | Cross-platform source export & Linux/WSL2 build pipeline |
| **`ADR-018`** | Generic built-in ONNX Runtime node (`ml.onnx_runtime`) |

---

*Tip for PDF Export: Convert directly with `pandoc dfeatures.md -o Plugit_Features.pdf`, or open in VS Code (**Markdown PDF** extension) / Typora / Obsidian and export to PDF. Mermaid diagrams render natively in VS Code preview, Typora, GitHub, and Mermaid-enabled PDF exporters.*
