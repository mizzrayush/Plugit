# ADR-003: Datit Per-Sample DSP via Custom Bytecode VM + Export Transpiler

- **Status:** Accepted
- **Date:** 2026-11-27
- **User Decision:** Datit Execution Model Option A (renamed from initial draft codename `Nucli` to `Datit`)
- **Superseded in part by:** [ADR-013](ADR-013-phase7-windows-only-product-scope.md) — exported binaries are Windows `Standalone`/`VST3`/`CLAP` only. The `AU` wording below is historical; it is not changed here.

## Context
Plugit needs a first-class per-sample DSP scripting language (**Datit**) supporting `z^-1` sample feedback, custom filters/oscillators/waveguides, live hot-reloading inside the studio, and bidirectional visual AST sync—without breaking Direct Export or introducing a 50+ MB compiler runtime dependency.

## Decision
1. **In-Studio Execution (Bytecode VM):** Compile Datit source into a typed AST and compact register/stack bytecode executed by a small deterministic VM inside `src/core/datit/`. Compilation runs asynchronously on a background thread and swaps into `DatitNode` (`datit.vm`) via epoch-safe pointer swap with crossfade smoothing.
2. **Safety Guardrails:** Semantic analysis and VM execution enforce static bounds checking on delay/buffer indices and bounded loop iteration counts so user code errors cannot segfault or hang the audio thread.
3. **Bidirectional AST Sync:** Maintain a clean, deterministic AST subset (arithmetic, trig, conditionals, `z1` unit delays, parameters) that maps 1:1 with visual low-level DSP sub-nodes.
4. **Direct Export Optimization:** Exported binaries can embed the lightweight Datit bytecode VM (`< 15 KB`) or transpile the validated Datit AST straight to inline C++ during `ManifestCodegen` for full native compiler optimization.

## Consequences
- **Positive:** Fast compile times (<50 ms), zero external LLVM/Clang runtime footprint, trivially embeddable in exported VST3/CLAP/AU binaries, and crash-safe sandboxing.
- **Negative:** Heavy math scripts inside the Studio VM run slightly slower than native `-O2` C++ (mitigated by clean opcode dispatch and native C++ transpilation on export).
