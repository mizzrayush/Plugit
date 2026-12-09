# ADR-005: Standalone-Only `PlugitStudio`, Local Template Start Screen & Calculated Zero-Overlap Layout

- **Status:** Accepted (Explicit Product & Architecture Directive)
- **Date:** 2026-11-27
- **Superseded in part by:** [ADR-013](ADR-013-phase7-windows-only-product-scope.md) — Windows-only product; export formats are `Standalone`/`VST3`/`CLAP`. The AU/`.component` and macOS packaging wording below is historical; it is not changed here.
- **Supersedes / Refines:** Studio VST3 plugin build targets in `01_SYSTEM_ARCHITECTURE.md`, `02_EXPORT_ARCHITECTURE.md`, and `ADR-002` (Exported plugins remain VST3/CLAP/AU/Standalone; `PlugitStudio` itself becomes Standalone-only).

## Context
1. Unlike MNodes (which cannot export native standalone `.vst3`/`.clap`/`.component` binaries and therefore must run the full studio environment inside DAWs as a plugin exposing 128 generic slots), **Plugit includes a native C++20 Direct Export pipeline (`plugit_export`)**. Running the full `PlugitStudio` IDE inside a DAW as a VST3 is architecturally redundant and forces studio UI compromises (fixed 128-slot parameter caps, plugin window keyboard hijacking, constrained DAW child-window bounds).
2. Online hub dependencies, account walls, and DRM slow launch times and lock users to external servers.
3. Complex modular studios often suffer from clipped text, cramped toolbars, overlapping node badges, and squeezed Front Panel controls when resized or viewed on HiDPI displays.

## Decision
1. **`PlugitStudio` Builds Strictly as a Standalone Desktop Application:**
   - Remove/retire VST3/AU/CLAP targets for `PlugitStudio` itself; distribute `PlugitStudio` exclusively as a native Standalone application (`PlugitStudio.exe` / `PlugitStudio.app`) with full ASIO/WASAPI/CoreAudio device routing, multi-channel (`1..8`) I/O + Studio sidechain preview buses, internal Transport, native OS top menu bar (macOS) / window chrome, and unhindered keyboard shortcuts.
   - **`plugit_export` Retains Full Multi-Format Native Plugin Compilation:** User creations compile directly into lean, standalone **`.vst3`**, **`.clap`**, **`.component` (AU via macOS CI)**, and **`.exe`/`.app`** plugins linking only `plugit_runtime` + selectively registered `NodeProcessor` classes + C++-transpiled Datit programs.
   - Verification gates adapt cleanly: `pluginval --strictness-level 10` runs directly on **exported `.vst3` Showcase/Test binaries**, while Catch2 + headless UI geometry tests validate `PlugitStudio` Standalone!
2. **100% Local Start Screen (Zero Online Hub / Zero Account Wall):**
   - Replace online MHub feeds with a clean **Local Start Screen** featuring:
     - **Templates Built in Plugit:** Curated local showcase devices & starter architectures (`Rhythm 808`, `Nacre`, `Radio`, `Orbits`, `Solstice Synth`, `Poly Synth`, `Sequenced Synth`, `Stereo Effect`, `3D Physics Scene`, `Empty Project`) — openable in **Perform** or **Create (Edit)** mode immediately with zero internet access.
     - **Create New Project** & **Open Project...** (`Recent Projects` up to 200 local items).
3. **Calculated, Non-Cluttered, Zero-Overlap Adaptive UI Architecture (`LayoutMetrics`):**
   - Every Studio pane, toolbar, drawer, card grid, node card, and Inspector section MUST compute explicit minimum dimensions (`LayoutBudget`), proportional `FlexBox`/`Grid` constraints, collision-free badge/pin margins, automatic horizontal/vertical scrollbars on overflow, and responsive breakpoint reflow across `100%..200%` DPI scales so **no UI element ever overlaps, truncates illegibly, or feels squeezed**.

## Consequences
- **Positive:** Cleaner UX with full native OS desktop ergonomics, faster DAW load times for users (they load lean exported VST3/CLAP plugins instead of the studio IDE), zero online/DRM dependencies, and mathematically guaranteed visual polish.
- **Migration Action:** Future CMake & `AGENTS.md` updates drop `PlugitStudio_VST3` in favor of `PlugitStudio_Standalone` + exported plugin `pluginval` L10 CI verification.
