# ADR-008: Poly/Parallel Module Containers, Wireless BusBank & 591-Node Catalog

- **Status:** Accepted
- **Date:** 2026-12-03
- **Phase:** Phase 6B (`6.29–6.65`)

## Context
Commercial modular synthesizers and effects require:
1. Per-voice polyphonic sub-networks (`1..32` voices) with zero-allocation auto-sleep for silent voices, intelligent release-tail-first voice stealing, monophonic priority modes, and optional `1x/2x/4x` container oversampling (`mod.poly_module`), alongside multi-copy `mod.parallel_module` spread processing (`1..32` copies).
2. Lock-free, zero-allocation wireless signal routing across both project-wide global buses (`bus.*`) and container-private per-voice local buses (`sub.*`) for every typed signal (`Audio`, `CV`, `Midi`, `Data`, `SceneObject`, `SceneMaterial`, `SceneSurface`).
3. A complete, selectively-linkable catalog spanning analog/physical synthesis, partitioned stereo convolution, Hadamard/plate/shimmer/spring reverbs, Hilbert SSB shifting, PaulStretch, microtonal Scala/JI quantization, compositional chord lattices, `16x16` routing matrices, inline interactive node editors, a 19-parameter `RackCanvasModel`, checksum-verified `.plugmod`/`.plugmodpack`/`.plugmprst` archives, `GraphDoctor6B` static diagnostics, and `PatchDiffEngine6B` structural diffs.

## Decision
1. **Poly & Parallel Containers (`src/nodes/ModuleContainerNodes.cpp`, `src/core/include/plugit/core/VoiceAllocator.h`, `src/core/include/plugit/core/dsp/Oversampler.h`):**
   - `mod.poly_module` supports `1..32` voices with `-96 dB` auto-sleep voice culling, release-tail-first voice stealing (`Oldest|Quietest|Newest`), mono note priority (`Last|Lowest|Highest`) when `Voices == 1`, per-container `1x/2x/4x` `StereoOversampler`, nested `SubgraphIoBridge`, live `PolyVoiceSummary` telemetry, and lock-free `MIDI Panic`.
   - `mod.parallel_module` fans out `1..32` parallel subgraph copies with linear `-1..+1` Spread distribution across instances via `poly.voice_stack`.
2. **Typed Lock-Free Wireless `BusBank` (`src/core/include/plugit/core/BusBank.h`, `src/nodes/BusNodes.cpp`):**
   - Pre-allocated `32`-channel × `7`-signal lock-free `BusBank` arenas split cleanly into `ProcessContext::globalBusBank` (`bus.send_*`/`bus.recv_*`) and per-voice `ProcessContext::localBusBank` (`sub.send_*`/`sub.recv_*`) for strict per-voice polyphonic bus isolation with zero audio-thread heap allocations.
3. **591-Node Selective Registry & Commercial Toolchain:**
   - All `591` built-in nodes register metadata and deterministic per-slug `register_<slug>()` selective factories in `SelectiveNodes.h` + `NodeRegistry.cpp`, keeping Direct Export binaries lean.
   - `ModulePackager` secures `.plugmod`, `.plugmodpack`, and `.plugmprst` archives with FNV-1a canonical metadata+payload integrity hashing, `_pack.json` manifest management, clean reinstalls, and bulk rack extraction.
   - `GraphDoctor6B` performs static topology, wireless bus pairing, oversampling CPU weight, feedback cycle, and parameter bound checks with undo-safe auto-fixes (`plugit-cli doctor` & `GraphDoctorDialog`).
   - `PatchDiffEngine6B` computes node, parameter, cable, scene widget, and bus deltas between patches (`plugit-cli diff`).

## Consequences
- Positive: All `591` nodes execute across `44.1k–192k Hz` and sub-block slices `{1, 17, 64}` with `0` heap allocations (`ScopedNoAllocs`) and `0` NaN/Inf outputs; `PolyConvolverStudio.vst3` (combining `mod.poly_module`, `fx.convolver`, `fx.fdn_reverb`, and `fx.sidechain_ducker`) exports via Direct Export and passes `pluginval` Strictness Level 10 (`SUCCESS`).
- Trade-off: `mod.poly_module` and `mod.parallel_module` multiply inner-graph DSP cost linearly by awake voice/copy count and oversampling factor; `GraphDoctor6B` explicitly warns (`HIGH_CONTAINER_CPU`) when `instances >= 16` and `oversample == 4x`.
