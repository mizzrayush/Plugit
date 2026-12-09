# ADR-006: Node-Based Scene Graph, Pinned Jolt Physics & Lock-Free Spatial Audio Bridge

- **Status:** Accepted
- **Date:** 2026-12-01
- **Milestone:** Phase 5D (`5.76–5.125`)
- **Superseded in part by:** [ADR-013](ADR-013-phase7-windows-only-product-scope.md) — exported binaries are Windows `Standalone`/`VST3`/`CLAP` only. The `AU` wording below is historical; it is not changed here.

## Context
Plugit's Visual Scene Studio is transitioning from a fixed front-panel widget canvas (`SceneModel`) into a full node-based 2D/3D GPU rendering, scripting, physics simulation, and spatialized 3D audio engine where visual nodes wire cleanly inside the modular patch graph alongside audio/CV/MIDI/Data nodes and compile deterministically into exported Standalone / VST3 / CLAP / AU binaries.

## Decisions

### 1. Typed Scene Graph Signals (`core::SignalType`)
- Extend `core::SignalType` with three non-audio graph-topology domains:
  - `SceneObject = 4` (2D/3D render objects, geometry, transforms, particle emitters, cameras, lights)
  - `SceneMaterial = 5` (calibrated PBR material payloads)
  - `SceneSurface = 6` (composable GPU shader node chains compiled down to fixed `<= 32` instruction arrays)
- Add helper `core::isDataLikeSignal(SignalType)` returning `true` for `Data`, `SceneObject`, `SceneMaterial`, `SceneSurface`.
- In `GraphCompiler` and `CompiledExecutionTape`, all data-like signals share the pre-allocated, lock-free `dataArena` / `dataCounters` and `delayDataBuffers` with `silentInputPool(kSignalTypeCount)`.
- **Invariant Preserved:** Audio-thread execution remains strictly allocation-free (`ScopedNoAllocs`) and supports N-to-1 fan-in (`MergeData`) and cycle-breaking sub-block delays identically for typed scene streams without adding per-frame allocations.

### 2. Lock-Free Bridges (`core/scene/`)
- **`PhysicsToAudioRing<1024>` (`SPSC`):** Carries physics collision impulses (`Hit`, `Strength`, `X/Y/Z`, body speed) and spatial trigger bangs from the off-audio-thread physics loop into audio nodes (`processSubBlock`) at `64`-sample boundaries using acquire/release atomics (`0` locks, `0` allocs).
- **`SpatialAudioStateBank`:** Double-buffered / atomic per-source snapshot (`distanceAtten`, `lpfCutoffHz`, `dopplerRatio`, `occlusionGain`, `itdSamplesL/R`, `ildGainL/R`, `reverbWet`, up to `64` sources + `8` reverb zones) updated on a headless `30 Hz` background spatial timer and read wait-free on the audio thread even when plugin windows are closed.
- **`SceneInputStateBank`:** Wait-free snapshot holding `Zone[32]` values/positions, pointer coordinates, `256`-key bitmask, `4` gamepad snapshots, `P1..P60` CV uniforms, and fixed-capacity `Scene Labels[16]`.

### 3. Physics Engine Packaging (`plugit_runtime`)
- Pinned Jolt Physics (`v5.3.0`, `GIT_SHALLOW TRUE`) via CMake `FetchContent` links directly into `plugit_runtime` (zero `src/editor` dependency) so Direct Exported VST3/CLAP/Standalone plugins execute identical deterministic rigid-body, CCD, sensor, raycast, and 6-joint (`Hinge`, `Spring`, `Rope`, `Ball`, `Fixed`, `Slider`) physics at `60 Hz` or BPM-synced `Tempo` lock.

### 4. Software Raster Fallback Parity
- A pure `GfxBackend::Software` pipeline mirrors OpenGL compositing, 2D/3D transforms, PBR lighting approximation, SVG paths, and headless physics/scene state for CI Catch2 tests and systems without an active GL peer.

## Consequences
- No circular dependencies are introduced (`src/core` and `src/nodes` remain pure C++20 with zero JUCE/OpenGL/Jolt linkage; Jolt and OpenGL live in `src/runtime`).
- Exporting a 3D Jolt synth/FX VST3 requires zero Studio dependencies and passes `pluginval` Strictness Level 10 cleanly.
