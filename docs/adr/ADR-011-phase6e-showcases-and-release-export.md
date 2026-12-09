# ADR-011: Phase 6E Commercial Showcases, Boutique UI, AU MIDI FX Export & Release CI

- **Status:** Accepted (`2026-12-07`)
- **Phase:** Phase 6E (`6.106–6.140`) — Commercial Release Ready
- **Superseded in part by:** [ADR-013](ADR-013-phase7-windows-only-product-scope.md) — the `AU aumi` export type and macOS Universal packaging are out of scope; Windows `VST3` MIDI-output plugins replace them. The AU wording below is historical and not changed here.

## Context
With Phases 0–6D delivering the 599-node DSP/MIDI/Scene engine, Datit v2 VM & C++20 transpiler, sandboxed VST3 hosting, `The Lab`, `plugit-mcp`, and bespoke modular rigs, Phase 6E closes the commercial product bar across showcase instruments/FX, visual chrome, Direct Export plugin-type rules (`AU aumi` MIDI FX, `PRODUCES_MIDI_OUT`, `Expose to DAW`), macOS Universal/Windows packaging, and automated multi-rate/fuzz/help-patch CI release gates.

## Decisions

1. **54 Declarative Commercial Showcases & Boutique Visual Layer (`src/model/`, `src/runtime/`):**
   - Added `ShowcasePanelBuilder` / `ShowcaseThemes6E` + `DefaultPatches6E_*.cpp` delivering **54** non-overlapping flagship showcases spanning drums (`Rhythm 808`), pearlescent shimmer spaces (`Nacre Reverb`), shortwave ambient (`Radio Ambient`), kinetic synths (`Orbits Planetary`, `Pendulum Bells`), granular FX (`Pluja Storm`), 3-look workstations (`Solstice Dark` / `Warm` / `Light` + `.pluglook` themes), `Matrix DX`, `Westfold Buchla`, `Spectral Glass`, `Tape Lab`, `Harmonic Partials Lab`, interactive 2D/3D/scripted worlds (`Pong Synth`, `Paint Synth`, `World Runner 3D`, `Pixel Quest 2D`), 12 synths, 12 FX/mastering rigs, 6 sequencers/MIDI FX (incl. `midi_humanize_chord_fx`), and 6 Eurorack/Datit/loudness rigs.
   - Expanded `ShaderPresets` from 8 to **32 audio-reactive `#version 330 core` GLSL shaders** (`ShaderPresetsPart2.cpp`, `ShaderPresetsPart3.cpp`).
   - Upgraded `HardwareSkinRenderer`, `HardwareSkinWidgets`, `WidgetRenderer`, and `SceneGpuRenderer` with brushed metal grain, hex screw speculars, pearl translucent glass cards, illuminated Radio MHz dial, 808 bezel LED, soft chassis shadows, oscilloscope/spectrum phosphor bloom, and dual-ring XY reticles, preserving all dark/light contrasts (both `GlassLight` and `NacrePearl` light-skin polarity).
   - Fixed `SceneEditComponent::pasteWidgets()` (`duplicateSelectedWidgets()`) to reset `dawSlotIndex = -1` on duplicated bindings so DAW automation slots never collide.

2. **Direct Export `AU MIDI FX (aumi)`, `PRODUCES_MIDI_OUT` & `Expose to DAW` Contract (`src/export/`):**
   - `ExportValidator::validate()` recursively inspects subgraphs/poly containers for `core.audio_out`, `core.audio_in`, `core.midi_in`, `core.midi_out`, and `scene.script`. Presence of `core.midi_out` or `scene.script` enables `needsMidiOutput`; `hasMidiIn && hasMidiOut && !hasAudioOut` resolves `isMidiEffect = true` (`isSynth = false`).
   - `ManifestCodegen::renderCMakeLists()` emits `AU_MAIN_TYPE kAudioUnitType_MIDIProcessor` (`kAudioUnitType_MusicDevice` for synths, `kAudioUnitType_Effect` for FX), `PRODUCES_MIDI_OUT TRUE`, `EDITOR_WANTS_KEYBOARD_FOCUS`, and `CLAP_FEATURES note-effect utility` cleanly.
   - When any widget binding carries `dawSlotIndex >= 0`, `ExportValidator` exports ONLY `dawSlotIndex >= 0` parameters sorted deterministically by `(dawSlotIndex, widgetIndex)` while preserving legacy all-binding fallback for patches where all slots are `-1`.
   - `GraphDoctor6B::analyze()` exempts pure `isMidiEffect` patches with `core.midi_out` from `MISSING_AUDIO_OUT`.

3. **Commercial CLI Tooling, Installers & CI/Verification Gates (`src/cli/`, `.github/workflows/`, `packaging/`, `tests/`):**
   - Added `CliPhase6ETools.cpp` supporting `export-showcases` (exports all 54 `.plugit` + 3 `.pluglook` themes to `assets/showcase/`), `export-docs` (generates static HTML portal indexing 599 nodes + 54 showcases in `docs/site/`), and `benchmark` (measures real 48 kHz render CPU % in `docs/BENCHMARKS.md`).
   - Added cross-platform Windows + macOS Universal (`CMAKE_OSX_ARCHITECTURES="arm64;x86_64"`) workflows in `.github/workflows/ci.yml` and `.github/workflows/build_plugin.yml`, plus Inno Setup (`packaging/PlugitStudio.iss`) and portable ZIP packaging (`packaging/build_portable_bundle.ps1`).
   - Verified with `test_phase6e_showcases_and_export.cpp` (54 showcases + zero-overlap + `PatchValidator` + `ScopedNoAllocs` audio/MIDI + 32 GLSL shaders + `aumi`/DAW export rules + 5 offscreen skin renders) and `test_phase6e_stress_and_ci_gates.cpp` (audio fuzz soak `6.127`, 44.1k–192k 599-node gate `6.128`, 599 help-patch CI gate `6.129`).

## Consequences
- All `261 / 261` CTest suites (`100%`), `plugit-mcp --self-test` (`15` tools, `EXIT=0`), and all 5 Direct Exported flagship `VST3` + `CLAP` plugins (`Rhythm808`, `NacreReverb`, `RadioAmbient`, `OrbitsSynth`, `SolsticeWarm`) passed synchronous `pluginval` Strictness Level 10 (`ExitCode = 0`).
