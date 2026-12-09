# ADR-002: 6-Layer Architecture Split & Direct CMake/Manifest Export

- **Status:** Accepted
- **Date:** 2026-11-27
- **User Decision:** Brand `Plugit`, Direct Export Option A
- **Superseded in part by:** [ADR-013](ADR-013-phase7-windows-only-product-scope.md) — export formats are Windows-only `Standalone`/`VST3`/`CLAP`. The `.app` and `.component` wording below is historical; it is not changed here.

## Context
MNodes lets users build and share patches inside MNodes, but cannot export standalone `.exe`/`.app` or independent `.vst3`/`.clap`/`.component` plugins. Plugit aims to ship Direct Export as a core differentiator.

If the Perform Mode UI or audio engine depends on the Node Graph Editor, Datit IDE, VST3 Scanner, or Community Hub, exported plugins become bloated, slow to compile, and expose 128 generic `Param_001..Param_128` automation parameters instead of real parameter names.

## Decision
1. **Strict 6-Layer CMake DAG:**
   - `plugit_core` → `plugit_nodes` → `plugit_model` → `plugit_runtime` → (`plugit_editor`, `plugit_export`).
   - `plugit_runtime` contains `PlugitAudioProcessor`, dual-mode `ParameterRouter`, and Scene Studio Perform Mode rendering—with **zero** compile-time or link-time dependencies on `plugit_editor` or `plugit_export`.
2. **Direct Export Pipeline (Option A):**
   - Exporting validates the `.plugit` patch, generates `ExportManifest.h` (custom plugin metadata + exact exposed DAW parameters), generates `UsedNodesRegister.cpp` (registering only node types present in the patch), packs assets into `EmbeddedPatchData.cpp`, and builds `Standalone`, `VST3`, `CLAP` (via `clap-juce-extensions`) locally via CMake + Ninja + MSVC (or emits a macOS/GitHub Actions bundle for `.component` AU).

## Consequences
- **Positive:** Exported binaries are lean, fast-loading, brandable, and have native DAW parameter automation names.
- **Negative:** Requires a local C++ toolchain (already present on dev machine) or CI runner for end-user compilation. `plugit_runtime` remains compatible with adding a prebuilt-shell wrapper (Option B) later if desired.
