# 01 — System Architecture

Plugit is a real-time modular synthesizer, audio/MIDI effect workstation, visual patching studio, and standalone plugin exporter built in **C++20** on **JUCE 8+** and **`clap-juce-extensions`**.

---

## 1. Strict 6-Layer Dependency Architecture

To support **Direct Standalone / VST3 / CLAP Export** (Windows-only, [ADR-013](adr/ADR-013-phase7-windows-only-product-scope.md)) cleanly without shipping the node-graph editor, VST3 scanner, or Hub inside exported plugins, the codebase is partitioned into 6 strictly ordered CMake targets:

```mermaid
flowchart TD
    core["plugit_core<br/>(Pure C++20, Zero JUCE)"]
    nodes["plugit_nodes<br/>(Pure C++20 DSP/MIDI/CV)"]
    model["plugit_model<br/>(PatchDocument, JSON v1, Undo/Redo)"]
    runtime["plugit_runtime<br/>(AudioProcessor, ParameterRouter, Perform UI)"]
    editor["plugit_editor<br/>(Node Canvas, Datit IDE, Lab, Hub, VST3 Host)"]
    export["plugit_export<br/>(ExportManifest Codegen & CMake Builder)"]

    core --> nodes
    core --> model
    nodes --> model
    model --> runtime
    runtime --> editor
    model --> export
    editor --> app["PlugitStudio Desktop App<br/>(Standalone Only — ADR-005)"]
    export --> app
    runtime -. "linked solo (no editor/export)" .-> exported["Exported User Plugin<br/>(VST3 / CLAP / Standalone)"]
```

### Layer Contracts & Standalone Studio Split ([ADR-002](adr/ADR-002-runtime-editor-split-and-export.md), [ADR-005](adr/ADR-005-standalone-studio-and-responsive-layout.md))
| Target | Allowed Dependencies | Forbidden Dependencies |
|---|---|---|
| `plugit_core` | C++20 STL only | JUCE, OpenGL, OS sockets, UI |
| `plugit_nodes` | `plugit_core` | JUCE UI, `model`, `runtime`, `editor` |
| `plugit_model` | `plugit_core`, `plugit_nodes`, `nlohmann_json` | JUCE GUI, `runtime`, `editor` |
| `plugit_runtime` | `plugit_model`, JUCE Audio/GUI/OpenGL, `clap-juce-extensions`, Jolt | `plugit_editor`, `plugit_export` |
| `plugit_editor` | `plugit_runtime`, `plugit_export` | (Standalone Studio App ONLY — never built as VST3/CLAP) |
| `plugit_export` | `plugit_model` | `plugit_editor` |

> **Architectural Invariant (`ADR-005`):** **`PlugitStudio` runs EXCLUSIVELY as a Standalone Desktop Application** (`PlugitStudio.exe`). Because `plugit_export` compiles finished creations into lean, self-contained VST3/CLAP/Standalone plugins (Windows-only, [ADR-013](adr/ADR-013-phase7-windows-only-product-scope.md)) directly, hosting the full IDE as a DAW plugin is deliberately avoided.

---

## 2. Real-Time Audio Engine (`plugit_core`)

### A. Fixed Sub-Block Processing
All graph execution runs in fixed **`kSubBlockSize = 64`** sample chunks.
- `PlugitAudioProcessor::processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&)` slices arbitrary DAW buffer sizes (e.g., 32, 64, 128, 240, 512) into `<= 64`-sample slices.
- Sample-accurate MIDI offsets and parameter automation ramps are sliced per sub-block.
- Entry guards: `juce::ScopedNoDenormals` at top of `processBlock()`, NaN/Inf sanitization at master output.

### B. Typed Signals, Hybrid Precedence & Float32 Precision (`Pin & Data Types`)
1. **`Audio`** (`std::span<float>`, 64 samples, 32-bit float, no internal clip; safety-clamped at `Audio Out`)
2. **`CV`** (`std::span<float>`, 64 samples, continuous per-sample stream modulation, integers exact up to `2^24 = 16,777,216`)
3. **`Midi`** (`std::span<MidiEvent>` + `size_t* midiCount`, MIDI 1.0 sub-block offsets `[0..63]`)
4. **`Data`** (`std::span<DataAtom>` + `size_t* dataCount`, event-driven floats, `int32` exact `±2.14B`, bools, strings, bangs)
5. **`Hybrid (Data/CV)` Precedence:** Hybrid pins & nodes (e.g., `Add`, `Multiply`, `Map`) accept **either** Data events or CV streams. Receiving a CV stream promotes the node dynamically (`CV` header badge) and **suspends any simultaneous Data cable cleanly without deleting it** until CV disconnects (`0` speed/depth LFO remains CV until cable unplugged!).
6. **`SceneObject` / `SceneMaterial` / `SceneSurface`** *(Phase 5D)*: Strongly typed GPU visual streams routed cleanly alongside DSP nodes.
7. **Bypass (`B`) Exception Contract:** Bypassing audio/filter/container nodes crossfades dry-through cleanly and skips DSP CPU while preserving reported PDC latency; bypassing measurement/CV-output nodes (`Envelope Follower`, `Pitch Detector`, `Meter`, `Compressor` GR, `Ring Mod`) zeroes their CV outputs cleanly so downstream targets rest safely.
8. **`Device Input` (`Audio In` / `Sidechain In`):** Toggling `Device Input` lets nested `Modules` or `Rack Modules` tap hardware/DAW main or sidechain channels directly from any container depth.

### C. Node Lifecycle & State Persistence
`NodeProcessor` instances are owned by a persistent **Node Pool** on the Message Thread and survive graph recompilations so oscillator phase, filter integrator states (`z1`, `z2`), and delay buffers do not glitch when rewiring unrelated cables.
- **Invariant:** A node instance's `prepare()` / `reset()` / destructor only runs on the Message Thread when no active `CompiledExecutionTape` references it.

### D. Graph Compilation, N-to-1 Merging & Cycle Breaking (`GraphCompiler`)
When `PatchDocument` changes on the Message Thread:
1. Validate cable signal compatibility (`SignalTypes`).
2. Identify any destination port receiving `> 1` incoming cable:
   - Allocate a dedicated scratch buffer in `CompiledExecutionTape`.
   - Insert an internal `SumAudioStep` (for Audio/CV) or `MergeEventStep` (for Midi/Data) immediately prior to the destination node ([ADR-004](adr/ADR-004-feedback-granularity-and-port-merging.md)).
3. Run **Kahn's Topological Sort**:
   - If cycles remain (unvisited nodes with `inDegree > 0`), select a back-edge and break it by inserting a **`UnitSubBlockDelayNode`** (1 sub-block = 64 samples delay).
   - **Rule:** Inter-node graph loops always have 64-sample latency; 1-sample (`z^-1`) feedback MUST live inside a single `NodeProcessor` or inside a **Datit** program ([ADR-004](adr/ADR-004-feedback-granularity-and-port-merging.md)).
4. Emit a contiguous, flat `CompiledExecutionTape` containing pre-sized arenas (`audioArena`, `midiArena`, `dataArena`) and `ExecutionStep` structs with pre-bound `PortView` spans.

### E. Lock-Free Tape Hot-Swapping & Epoch Reclamation ([ADR-001](adr/ADR-001-lock-free-tape-reclamation.md))

```mermaid
sequenceDiagram
    participant MT as Message Thread
    participant AT as Audio Thread
    Note over MT: User edits graph -> GraphCompiler::compile()
    MT->>MT: Allocate unique_ptr<CompiledExecutionTape> (tapeB)
    MT->>MT: Retire old tapeA into retiredQueue with current compileEpoch
    MT->>AT: activeTape.store(tapeB.get(), release)
    loop Every processBlock()
        AT->>AT: audioEpoch.fetch_add(1, acq_rel) (odd = busy)
        AT->>AT: tape = activeTape.load(acquire)
        AT->>AT: tape->executeSubBlock(...)
        AT->>AT: audioEpoch.fetch_add(1, release) (even = idle)
    end
    Note over MT: juce::Timer polls audioEpoch
    MT->>MT: When audioEpoch indicates no block holds tapeA -> delete tapeA
```

This guarantees:
- **Zero `std::shared_ptr` refcounting or `delete` on the audio thread.**
- **`std::atomic<CompiledExecutionTape*>::is_always_lock_free == true`.**
- Smooth parameter/gain ramping during tape swap (optional 64-sample crossfade node if topology changed drastically).

---

## 3. Polyphonic Subgraphs (`PolyContainer`)

A `PolyContainer` encapsulates a child `PatchDocument` subgraph into up to **`kMaxPolyVoices = 16`** parallel voices:
- On compile, `GraphCompiler` compiles the subgraph template and instantiates 16 independent `NodeProcessor` voice banks + 16 voice sub-tapes inside the parent `CompiledExecutionTape`.
- A `VoiceAllocator` (round-robin + oldest-note stealing, sustain-pedal aware) dispatches incoming `Midi` note-on/off/pitch-bend/MPE events to individual voice `Midi` inputs.
- Each voice processes only while active (or tailing out via envelope-active flag) to conserve CPU.
- Active voice `Audio` outputs are summed into the `PolyContainer`'s output `Audio` buffers.

---

## 4. Dual-Mode Parameter Routing (`plugit_runtime` & `ADR-005`)

`ParameterRouter` supports two distinct workflows cleanly over the exact same `NodeProcessor::setParameter()` API:

1. **Standalone Studio Mode (`PlugitStudio` Desktop App Only):**
   - Zero artificial 128-generic-DAW-slot ceiling (`Param_001..Param_128` retired for Studio).
   - Routes unlimited Scene Studio widgets, local hardware MIDI controllers (`MIDI Learn`), `Script`, and internal modulators directly to `NodeProcessor::setParameter()`.
   - Inspector's **`DAW Export` Order Panel** lets creators tag, name, bound-check, and drag-order which patch controls will compile into `kExposedParameters[]` upon Direct Export (showing an optional 2-slot preview badge on `XY Pad` controls).
2. **Exported Plugin Mode (`VST3 / CLAP / Standalone` via [02_EXPORT_ARCHITECTURE.md](02_EXPORT_ARCHITECTURE.md)):**
   - Reads `ExportManifest.h` generated at export time.
   - Registers **only** the patch's exposed parameters in JUCE `APVTS` with their exact user-defined names (collision disambiguation appends `[slot]` cleanly), ranges, skews, units, and default values — plus up to **4 stereo DAW Sidechain buses** when `core.sidechain_in` is present and accurate PDC latency (`getLatencySamples()`).
   - Parameter changes flow lock-free from DAW automation lanes → atomic dirty array read at each `processBlock()` start → `NodeProcessor::setParameter()`.

---

## 5. Datit Sample-by-Sample DSP Engine (Phase 4, [ADR-003](adr/ADR-003-datit-bytecode-vm.md))

- **Language:** Typed C/JS-like expression & statement language (`in1`, `in2`, `out1`, `out2`, persistent `state` scalars and fixed ring arrays `buf[N]`, `z1` unit delays, math intrinsics `sin/tanh/clamp`).
- **Execution in Studio:** Compiled asynchronously on a background thread into a flat **register/stack bytecode program** (`DatitProgram`), swapped into `DatitNode` via epoch-safe pointer swap with crossfade smoothing. Zero allocations during VM execution; bounded loop iteration counts prevent infinite-loop audio freezes.
- **Bidirectional AST Sync:** A restricted, deterministic subset of the AST (arithmetic, trig, delays, conditionals, gains) syncs 1:1 with a visual sub-graph of primitive math/delay nodes.
- **Execution in Direct Export:** Either embeds the tiny bytecode VM (`< 15 KB` code) OR transpiles the Datit AST directly to inline C++ inside the exported binary for full native compiler optimization.

---

## 6. Scene Studio (2D/3D GPU Front Panel & Perform Mode)

- **Edit Mode (`src/editor/`):** Drag-and-drop canvas for knobs, sliders, XY pads, keyboards, labels, meters, and shader layers; binds widgets to node parameters and DAW slots.
- **Perform Mode (`src/runtime/`):** Clean playable front panel rendered identically inside both `PlugitStudio` and **exported Standalone/VST3/CLAP binaries**.
- **GPU Rendering & Audio-to-Uniform Bridge (Phase 5):**
  - `juce::OpenGLContext` (OpenGL 3.3+ on Windows) renders GLSL shader layers behind/inside widgets.
  - Audio thread pushes RMS, peak, 64-bin FFT magnitudes, and selected CV taps into a lock-free SPSC `VisualTelemetryFifo`. The GPU render thread drains the latest frame into uniforms (`u_rms`, `u_fft[64]`, `u_cv[16]`, `u_time`).

---

## 7. Out-of-Process Sandboxed VST3 Hosting (Phase 6, `src/editor/`)

- External third-party VST3 plugins run inside a separate helper binary **`PlugitHostWorker.exe`** (one process per hosted plugin instance or per sandbox group).
- **IPC Bridge:**
  - OS shared memory (`CreateFileMapping` on Windows) carries pre-allocated input/output audio buffers, MIDI ring buffers, and parameter modulation arrays.
  - Lock-free event/semaphore signaling coordinates sub-block/block processing with timeout watchdog.
- **Crash Isolation:** If a third-party VST3 segfaults, `PlugitHostWorker` exits, the node outputs silence + shows an offline badge, and `PlugitStudio` / the host DAW stays alive.
- **Export Policy:** Patches containing third-party hosted VST3 nodes display a clear diagnostic error during Direct Export (exported self-contained binaries require native Plugit/Datit nodes).

---

## 8. Scene 3D Rendering, Multi-Threaded Jolt Physics & Spatial 3D Audio (`Phase 5D`)

All 2D/3D rendering, physics simulation, and spatial acoustics execute directly inside **`plugit_runtime`** (never inside `plugit_editor`), guaranteeing **100% identical runtime visuals and physics interaction inside exported VST3/CLAP plugins**:

1. **Gfx Backend Abstraction (`plugit_runtime/gfx/`):**
   - Windows/Linux: OpenGL 3.3 Core Profile (`juce::OpenGLContext`) supporting multipass ping-pong `#pass A/B/Image` framebuffers, instanced rendering (`4096` clones), up to `16` shadow depth maps, planar reflections (`4` mirrors), and Kawase Bloom / GTAO / DoF / Temporal AA.
   - macOS Metal view parity is **not built**: the product is Windows-only ([`ADR-013`](adr/ADR-013-phase7-windows-only-product-scope.md)).
   - Headless CI / Safe Fallback: Deterministic CPU rasterizer fallback allowing `plugit_runtime_tests` and `pluginval` on headless build servers without GPU contexts.
   - **GLSL `ShaderCache v1`:** Compiled shaders & Composable Surface instruction programs (`<= 32` ops, `<= 4` textures) cache to disk under `<AppData>/Plugit/ShaderCache/v1/` keyed by source hash + GPU driver signature.
2. **Jolt Physics Threading & Deterministic Audio Bridge:**
   - Dedicated Jolt Physics `JobSystemThreadPool` runs fixed **`60 Hz` sub-steps** (`16.666 ms` step + clamped accumulator catchup, or DAW `Tempo` BPM-scaled step rate) supporting up to `65,536` bodies and `6` joint types (`Hinge`, `Spring`, `Rope`, `Ball`, `Fixed`, `Slider`).
   - Physics thread pushes discrete collision bangs (`Hit`, `Strength`) and joint telemetry (`Value`, `Speed`) into a lock-free pre-allocated **SPSC `PhysicsToAudioRing`**.
   - Audio thread drains queued events at `kSubBlockSize = 64` boundaries inside `ScenePhysicsBridgeNode` with **zero locks and zero allocations**.
3. **30 Hz Headless Spatial 3D Audio Engine:**
   - `Scene3dSpatialRouter` computes source-to-listener distance attenuation, air-absorption LPF, Doppler pitch ratio (`343 u/s`), Jolt raycast wall occlusion, `Reverb Zone` crossfades, and binaural `Headphones` ITD (`<= 0.66 ms`) + ILD shelves.
   - A `30 Hz` non-GUI `juce::Timer` inside `PlugitAudioProcessor` keeps spatial math + smoothed parameter updates active **even when the DAW plugin editor window is closed**.

---

## 9. Datit v2 Off-Thread `feed`, `shared data`, `spectral` STFT & Host PDC (`Phase 5.41–5.75`)

1. **`shared data` Cross-Voice Memory:** Tables declared `shared data name(N)` allocate once per `PolyContainer` / `Module` parent rather than multiplying `N * 16` per voice. Audio voices hold read-only atomic pointers to immutable pre-allocated buffers.
2. **Asynchronous `feed` Worker Thread:** `feed targetTable { ... }` executes heavy audio-file decoding, harmonic additive baking, or offline DSP generation on a dedicated Message/Worker thread (`DatitFeedWorker`), atomically publishing the finished table via `EpochReclaimer` (`0` audio thread blocking).
3. **Native `spectral` STFT Framework:** Programs declaring `spectral fn(frame, overlap) { ... }` instantiate pre-allocated real/complex FFT overlap-add ring buffers during `prepare()`, run bin-by-bin (`bin`, `bins`, `freq`, `mag`, `phase`) sample-synchronized without heap allocation, propagate `latency` to `PlugitAudioProcessor::setLatencySamples()`, and transpile into templated C++ `SpectralStftRunner` in `plugit_export`.

---

## 10. Out-of-Process Sandboxed VST3 IPC Handshake (`Phase 6A`)

```mermaid
sequenceDiagram
    participant AT as Plugit Audio Thread
    participant SHM as OS Shared Memory Ring
    participant HW as PlugitHostWorker.exe
    participant VST as 3rd-Party .vst3
    AT->>SHM: Write 64-spl Audio In + MIDI + Param Deltas (lock-free)
    AT->>HW: Signal Sem_ProcessStart
    HW->>VST: processBlock(shmAudio, shmMidi)
    VST-->>HW: Output samples + updated latency
    HW->>SHM: Write 64-spl Audio Out + Status
    HW-->>AT: Signal Sem_ProcessDone (within watchdog deadline)
    Note over AT: If worker crashes or times out -> output silence + mark Offline; DAW never crashes
```
