# AGENTS.md — Plugit Architecture & Coding Rules

## 1. Project Identity & Stack
- **Product / Namespace:** `Plugit` (`namespace plugit::`, `.plugit` patch extension, `com.plugit.studio`)
- **Language:** C++20 (`-std=c++20`)
- **Framework:** JUCE 8+ (VST3, CLAP, Standalone) + `clap-juce-extensions` (CLAP). **Windows-only** per [`ADR-013`](docs/adr/ADR-013-phase7-windows-only-product-scope.md); AU/AAX/AUv3/VST2 are out of scope.
- **Build System:** CMake + Ninja + Catch2 (headless DSP/Graph unit tests) + `pluginval` (binary validation)
- **Target Architecture:** Real-time modular synthesizer, FX rack, visual patching environment, and **Direct Standalone / VST3 / CLAP Exporter**.

## 2. Non-Negotiable Real-Time Audio Thread Rules
Every function called directly or indirectly from `AudioProcessor::processBlock()` MUST obey these rules:
1. **ZERO Heap Allocations:** Never call `new`, `delete`, `malloc`, `free`, `std::vector::push_back`, `std::string` construction, or `juce::Array::add`. All buffers, arenas, and voice pools must be pre-allocated during `prepareToPlay()` or tape compilation on the Message Thread.
2. **ZERO Locks:** Never use `std::mutex`, `juce::CriticalSection`, `std::condition_variable`, `std::atomic<std::shared_ptr<T>>`, or blocking syscalls. Use guaranteed lock-free `std::atomic` scalars/raw pointers (`is_always_lock_free`), `juce::AbstractFifo`, or lock-free SPSC queues.
3. **ZERO UI / Graph Traversal:** The audio thread NEVER touches `juce::Component`, `PatchDocument`, `std::shared_ptr`, or `std::map`. It only iterates over a flat, contiguous `CompiledExecutionTape`.
4. **Fixed Sub-Block Processing:** All audio/CV processing runs in fixed `kSubBlockSize = 64` sample chunks (handling arbitrary host block sizes via remainder slicing) to guarantee predictable cache locality and uniform inter-node feedback delay latency.
5. **Denormal & NaN Safety:** Use `juce::ScopedNoDenormals` at `processBlock()` entry and sanitize master outputs against NaN/Inf.

## 3. Architectural Separation (Strict 6-Layer DAG)
Dependencies MUST only flow downward; lower layers NEVER include or depend on higher layers:
1. **`src/core/` (`plugit_core` — Pure C++20, Zero JUCE):** `SignalTypes`, `PortView`, `NodeProcessor`, `CompiledExecutionTape`, `EpochReclaimer`, `GraphCompiler` (Kahn's topological sort, N-to-1 port merging, 1-sub-block cycle breaking), Datit bytecode VM, and header-only DSP math in `src/core/dsp/`. Must compile headlessly for Catch2 unit tests.
2. **`src/nodes/` (`plugit_nodes` — Pure C++20 + `core`):** Individual DSP, MIDI, CV, and Data `NodeProcessor` implementations (`OscillatorNode`, `SvfFilterNode`, `AdsrNode`, etc.) + static `NodeRegistry` supporting selective linking for Direct Export. Zero JUCE UI dependencies.
3. **`src/model/` (`plugit_model` — Message Thread State):** `PatchDocument`, `NodeModel`, `CableModel`, `PolyContainerModel`, deterministic versioned JSON schema (`.plugit`), Undo/Redo command stack, and parameter binding descriptors.
4. **`src/runtime/` (`plugit_runtime` — JUCE Audio + Perform UI):** `PlugitAudioProcessor`, dual-mode `ParameterRouter` (128-slot Studio mode vs. exact-parameter Exported mode), and Scene Studio **Perform Mode** renderer (2D/3D GPU runtime). **MUST NOT depend on `src/editor/` or `src/export/`.**
5. **`src/editor/` (`plugit_editor` — Studio App Only):** Infinite node canvas, Bezier cables, searchable node palette, Scene Studio **Edit Mode**, Datit live code/AST IDE, Out-of-Process VST3 Host/Scanner, The LAB, AI Assist, and Community Hub.
6. **`src/export/` (`plugit_export` — Direct Export Pipeline):** `ExportManifest.h` codegen, binary patch payload embedding, selective node-factory linking, and CMake/Ninja invocation to produce standalone self-contained Standalone, VST3 and CLAP binaries (Windows-only, `ADR-013`).

## 4. Graph Compilation & Lock-Free Hot-Swapping Protocol
- On graph mutation, `PatchDocument` (Message Thread) triggers `GraphCompiler::compile()`.
- `GraphCompiler` resolves N-to-1 fan-in by inserting scratch `SumAudioStep` / `MergeMidiStep` / `MergeDataStep` steps, breaks cycles by inserting `UnitSubBlockDelayNode` (64-sample delay; 1-sample `z^-1` feedback lives *inside* per-sample nodes / Datit VM), and produces a `std::unique_ptr<CompiledExecutionTape>`.
- **Lock-Free Atomic Raw Pointer + Epoch Reclamation (ADR-001):**
  - Never use `std::atomic_store(std::shared_ptr)` or `std::atomic<std::shared_ptr<T>>` on the audio thread.
  - Publish the active tape via `std::atomic<CompiledExecutionTape*>` (`memory_order_release`).
  - The audio thread loads the pointer (`memory_order_acquire`), increments an active-reader epoch/sequence counter around `executeSubBlock()`, and never allocates or deletes a tape.
  - A Message Thread `juce::Timer` reclaims retired `std::unique_ptr<CompiledExecutionTape>` instances once the audio thread epoch has moved past retirement.

## 5. Code Style & Output Rules
- Prefer `std::span<float>` for passing audio/CV buffers instead of raw pointers + length.
- Mark all audio-thread methods `noexcept`.
- Keep files modular: max ~400 lines per `.cpp` file. Split complex DSP math into dedicated header-only utilities in `src/core/dsp/`.
- Preserve existing comments/docstrings unrelated to your changes.

## 6. Context Continuity & Mandatory Doc-Sync Protocol
- **Session Boot:** Before planning or editing code, read `AGENTS.md`, `docs/STATUS.md`, and the active phase section of `docs/05_MASTER_ROADMAP.md`. Consult relevant `docs/adr/ADR-*.md` before modifying core architecture.
- **Local Build & Test (Windows):** Run `.\tools\build.ps1` (or `powershell -NoProfile -ExecutionPolicy Bypass -File tools\build.ps1`). It resolves `vcvars64.bat` through `vswhere`, imports the MSVC environment into the shell, configures `win-release` on first use, builds `PlugitStudio_Standalone`, `plugit_tests`, `plugit_runtime_tests` and `plugit-cli`, then runs `ctest --output-on-failure`. **Never** start with a bare `cmake --build build/win-release` from a plain PowerShell window: it fails on `juce_StandardHeader.h` with `Cannot open include file: 'algorithm'` because the MSVC `INCLUDE` paths are not set. Flags: `-Targets plugit_tests -Label phase7` for a focused run, `-SkipTests -AllTargets` to build everything, `-Fresh` to reconfigure from scratch.
- **End-of-Milestone Sync:** Before concluding any milestone or significant feature PR, you MUST:
  1. Run relevant Catch2 tests (including the audio-thread allocation guard) and `pluginval` (when plugin targets change).
  2. Update `docs/STATUS.md` (completed items, test results, known debt, next session handoff).
  3. Add a new `docs/adr/ADR-XXX-*.md` if any architectural invariant or schema contract changed.

## 7. In-Phase Commercial Depth Standard (Zero Deferred MVP Debt)
- **Every Phase Deepened In-Place:** Never treat any milestone or sub-phase (`5A`, `5B`, `5C`, `5D`, `6A`–`6E`, etc.) as a bare skeleton with the excuse of "polishing it later." While executing each phase:
  1. Build complete end-to-end user interactions (drag-and-drop, keyboard shortcuts, context menus, undo/redo checkpoints, persistent preferences, dedicated dialogs/inspectors, and live audio/visual feedback).
  2. Wire real underlying data/audio telemetry rather than fake placeholders or static labels.
  3. Add dedicated unit/integration tests covering all new phase features cleanly alongside full `pluginval` Strictness Level 10 validation before marking that phase Done.
