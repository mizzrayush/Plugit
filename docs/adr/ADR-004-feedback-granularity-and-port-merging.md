# ADR-004: 64-Sample Inter-Node Feedback vs. 1-Sample Intra-Node Feedback & N-to-1 Port Merging

- **Status:** Accepted
- **Date:** 2026-11-27

## Context
Processing in fixed `kSubBlockSize = 64` sample blocks gives excellent cache locality and SIMD friendliness, but creates two architectural questions in a modular graph:
1. How do multiple cables wired into the same destination input port (`N-to-1` fan-in) behave?
2. What latency applies when a user wires a feedback loop between nodes?

## Decision
1. **Compiler-Inserted N-to-1 Merge Steps:**
   - When `GraphCompiler` detects `> 1` incoming cable on a single destination port, it allocates a scratch buffer in `CompiledExecutionTape` and inserts a `SumAudioStep` (for `Audio`/`CV`) or `MergeMidiStep`/`MergeDataStep` (for timestamped `Midi`/`Data` events) immediately before the consuming node's `ExecutionStep`.
   - Single-cable connections and `1-to-N` fan-out share buffers with zero copies.
2. **Explicit Feedback Granularity Boundary:**
   - **Inter-node graph cycles:** Broken automatically by `GraphCompiler` inserting a `UnitSubBlockDelayNode` (exactly `kSubBlockSize = 64` samples = ~1.33 ms @ 48 kHz).
   - **Sample-accurate (`z^-1` = 1-sample) feedback:** Must reside *inside* a single `NodeProcessor` (e.g. `flt.svf`, `fx.delay`, `osc.fm`) or inside a **Datit** per-sample program (`src/core/datit/`), both of which iterate sample-by-sample inside each 64-sample sub-block.

## Consequences
- **Positive:** Predictable, bug-free modular routing (multiple cables into one input work intuitively like hardware/Reaktor), and `GraphCompiler` remains fast and simple without falling back to sample-by-sample scheduling across the whole graph.
- **Negative:** Users wanting 1-sample feedback across custom algorithms must write/wire them inside a Datit node rather than patching external graph cables in a loop (documented clearly in UI tooltips).
