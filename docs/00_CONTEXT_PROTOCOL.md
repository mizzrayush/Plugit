# 00 — AI Context Continuity & Engineering Protocol

Because **Plugit** is a multi-month, 100k+ LOC C++20/JUCE project built iteratively across many sessions, **zero-drift continuity** is treated as a first-class engineering subsystem.

---

## 1. Mandatory Session Boot Sequence

Every new session (human or AI) MUST read files in this exact order before proposing or writing code:

1. [`AGENTS.md`](../AGENTS.md) — Non-negotiable real-time rules, 6-layer dependency DAG, and style limits.
2. [`docs/STATUS.md`](STATUS.md) — Current active phase, completed milestones, test health, known tech debt, and the exact "Next Session Handoff" target.
3. Active section of [`docs/05_MASTER_ROADMAP.md`](05_MASTER_ROADMAP.md) — Acceptance criteria and exit gates for the current phase.
4. Subsystem specs relevant to the task:
   - Core/Audio/Threading/VM/UI → [`docs/01_SYSTEM_ARCHITECTURE.md`](01_SYSTEM_ARCHITECTURE.md)
   - Export pipeline / targets → [`docs/02_EXPORT_ARCHITECTURE.md`](02_EXPORT_ARCHITECTURE.md)
   - Patch JSON / serialization → [`docs/03_DATA_SCHEMAS.md`](03_DATA_SCHEMAS.md)
   - Node contracts / catalog → [`docs/04_NODE_TAXONOMY_AND_SPEC.md`](04_NODE_TAXONOMY_AND_SPEC.md)
   - Scene 2D/3D PBR, Surface, Jolt & Spatial Audio → [`docs/06_SCENE_AND_3D_PHYSICS_SPEC.md`](06_SCENE_AND_3D_PHYSICS_SPEC.md)
   - Datit v2, Studio UX, Lab & Assist (`style.md`) → [`docs/07_DATIT_V2_AND_STUDIO_UX_SPEC.md`](07_DATIT_V2_AND_STUDIO_UX_SPEC.md)
   - Calculated Zero-Overlap UI, Local Start Screen, Wiring/Jacks & Modular Rack → [`docs/08_UI_LAYOUT_AND_MODULAR_RACK_SPEC.md`](08_UI_LAYOUT_AND_MODULAR_RACK_SPEC.md)
   - Local AI (`plugit-mcp`), Portability & 73 Built-in Datit Library Programs → [`docs/09_AI_CLI_AND_SHOWCASE_PARITY_SPEC.md`](09_AI_CLI_AND_SHOWCASE_PARITY_SPEC.md)
   - Past irreversible choices → `docs/adr/ADR-*.md` (`ADR-001`..`ADR-005`)

> **Rule:** Never reinvent or override a documented decision in `docs/adr/` silently. If new evidence invalidates an ADR, propose updating it explicitly and write a superseding ADR.

---

## 2. Anti-Drift Guardrails

### A. Interface-First Development
For every new subsystem:
1. Author `.h` interface contracts first and audit them against `AGENTS.md` §2 (no allocations, no locks, no UI types in `core`/`nodes`).
2. Implement the subsystem in `<= 400`-line `.cpp` units.
3. Write headless Catch2 unit tests (including allocation guards for audio-thread paths) *before* wiring UI components.

### B. Strict Dependency Hygiene
Enforce layering at the **CMake target level** (not just by convention):
- `plugit_core` links **nothing** external (only C++20 STL).
- `plugit_nodes` links `plugit_core`.
- `plugit_model` links `plugit_core`, `plugit_nodes` (metadata/factory registration).
- `plugit_runtime` links `plugit_model` + JUCE audio/GUI modules + `clap-juce-extensions`. **Never** links `plugit_editor` or `plugit_export`.
- `plugit_editor` links `plugit_runtime` + `plugit_export`.

If a developer accidentally `#include`s an editor header inside `src/runtime/` or `src/core/`, CMake compilation MUST fail immediately.

### C. File Size, Complexity Budget & Commercial-Parity Rule
- Max ~400 lines per `.cpp` file.
- Pure DSP math (filters, oscillators, interpolators, waveshapers, FFT helpers) lives in header-only files under `src/core/dsp/` so both `plugit_nodes` and future exported C++ codegen can share it cleanly.
- **No Toy-Stub Shortcuts on Phases 4–6:** Execute the commercial sub-phases in [`docs/05_MASTER_ROADMAP.md`](05_MASTER_ROADMAP.md) (`4A`–`4D`, `5A`–`5D`, `6A`–`6E`) sequentially at full feature & LOC depth (~115k–150k+ LOC total). Never collapse an entire multi-milestone phase into a single skeletal stub.

---

## 3. Mandatory Verification Gates

No milestone is marked `Done` in `docs/STATUS.md` unless its gate passes after the final edit:

| Layer Changed | Required Automated Gate |
|---|---|
| `src/core/`, `src/nodes/`, `src/model/` | `ctest --output-on-failure` (Catch2 suite + zero-allocation `operator new` hook check on `executeSubBlock`) |
| `src/runtime/`, `src/editor/` | Catch2 suite + CMake build of `VST3`, `CLAP`, `Standalone` + `pluginval --strictness-level 5` (level 10 before phase exit) |
| `src/export/` | Headless export test generating a sample plugin + `pluginval` on the **exported** VST3/CLAP binary |

---

## 4. End-of-Session Doc-Sync Checklist

At the end of any meaningful coding session:
1. Update [`docs/STATUS.md`](STATUS.md):
   - Move finished items to **Completed**, record exact test/build commands and observed pass results.
   - Document any discovered bugs or tech debt honestly.
   - Write a crisp **Next Session Handoff** (exact files and next small task).
2. If a JSON schema version, CMake target, or node port rule changed, update the corresponding `docs/0X_*.md` and add an ADR in `docs/adr/`.
