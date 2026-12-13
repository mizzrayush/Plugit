# ADR-015: Phase 7 Option B — Universal Commercial VST Builder Expansion

- **Status:** Accepted (`2026-12-13`)
- **Milestone:** Phase 7 (`docs/05_MASTER_ROADMAP.md`, tasks `7.1–7.225`)
- **Extends:** [ADR-013](ADR-013-phase7-windows-only-product-scope.md), [ADR-014](ADR-014-factory-preset-bank-model.md)
- **Scope:** `src/core/`, `src/nodes/`, `src/model/`, `src/runtime/`, `src/editor/`, `src/export/`, `src/cli/`, and `sdk/` (Windows-only `Standalone`, `VST3`, `CLAP`).

## Context

`ADR-013` locked Plugit to Windows (`Standalone`, `VST3`, `CLAP`), scoped out `AAX`/`AU`/`AUv3`/`VST2`/`ARA2`, and targeted runtime file I/O (`util.audio_player`, `util.folder_list`, `util.file_info`), Factory Preset Banks, `util.recorder`, MPE/UMP output, and an offline render CLI. Meanwhile, an engineering audit of Sections A–C (`7.1`–`7.78`, `~6,363` C++/test LOC) revealed two gaps:

1. **Concrete B2/C hardening debt (`7.79`–`7.86`):** Deadlocks on `modelMutex_` in `FactoryPresetBankDialog`, omitted non-exposed widget export/recall, missing host change gestures in `PlugitExportedProcessor`, fake sine telemetry and broken Reveal path in `InlineRecorderNodeView`, sample-`[0]`-only CV output fills + missing `File` Data pin + non-atomic `takeStartFrame_` in `RecorderNode`, non-compliant RF64 `ds64` framing + clamped Float32 in `WavStreamWriter`, and unused `Phase7FeatureFlags`.
2. **Commercial VST completeness ("Option B"):** Even after Sections A–H, building *every* major class of commercial Windows plugin (Flagship Synths/FX with A/B & MIDI Learn, Multi-Out Drum Machines, Mastering EQs/Clippers with 8x Oversampling, Vocal Pitch/Time FX, Neural `.nam` Amp Sims, SFZ/DFD ROMplers/Multisamplers, CLAP Poly-Mod Synths, arbitrary native C++ DSP, and one-click Windows Installers) requires nine focused commercial pillars.

## Decisions

1. **Mandatory Pre-D Hardening Gate (`Section C2`, `7.79`–`7.86`).**
   - Section B2 and Section C bugs audited from `7.21`–`7.78` MUST be fixed, tested, and committed before starting Section D (`7.87`+).

2. **Nine Commercial-VST Expansion Pillars (`Sections I–Q`, `7.145`–`7.221`).**
   - **Section I (`7.145`–`7.156`) — Exported Plugin UX Parity:** Per-vendor user preset store, Factory+User browser filtering, A/B compare, exported runtime parameter Undo/Redo, runtime MIDI CC Learn persisted in DAW state, DAW parameter value formatting/parsing, numeric direct-entry, and UI scale persistence.
   - **Section J (`7.157`–`7.163`) — Multi-Output Audio Buses (`2..16` Stereo Outs):** `ExportConfig::auxOutputBusCount` (`0..15`), `core.audio_out_bus`, `ProcessContext` aux bus spans, and automatic stereo fallback mixing when aux buses are disabled in a host.
   - **Section K (`7.164`–`7.171`) — Global / Container Oversampling (`1x/2x/4x/8x`) & Linear-Phase EQ:** 8x `Oversampler`, graph-level & container-level HQ oversampling with automatic `setLatencySamples()` PDC updates, Perform header HQ selector, and `flt.linear_phase_eq` (8-band zero-ringing partitioned FFT FIR EQ).
   - **Section L (`7.172`–`7.178`) — Formant Pitch & Time-Stretch (`fx.stretch_pitch`):** Pre-allocated real-time formant-preserving pitch/time-stretch node with auto-PDC and optional `YinPitchTracker` vocal auto-tune scale lock.
   - **Section M (`7.179`–`7.187`) — Neural / ML Inference (`fx.neural_amp`):** Real-time `.nam` (WaveNet/LSTM/Conv1D), AIDA-X, and Keras JSON inference behind worker-thread compilation and lock-free epoch pointer swapping + `Auto-Resample`.
   - **Section N (`7.188`–`7.200`) — Multisampler, SFZ Parser & Direct-From-Disk (DFD) Streaming (`gen.multisampler`):** Pure C++20 SFZ parser, velocity/key/round-robin/choke model, attack-head RAM preload + lock-free SPSC disk streaming for up to 64 voices, Zone Mapping Editor modal, and `.plugsamplepack` / embedded export packaging.
   - **Section O (`7.201`–`7.207`) — CLAP Polyphonic Modulation & Note Expressions:** Per-voice non-destructive modulation deltas (`CLAP_PARAM_IS_MODULATABLE_PER_NOTE_ID` / `PER_KEY`, `CLAP_EXT_VOICE_INFO`) and CLAP note expression routing (`tuning`, `volume`, `pan`, `brightness`, `pressure`, `vibrato`) with transparent VST3/Standalone degradation.
   - **Section P (`7.208`–`7.214`) — Custom Native C++ Node SDK Escape Hatch:** Versioned pure-C++20 `sdk/include/plugit_sdk/PlugitNodeSdk.h` contract (`PLUGIT_REGISTER_CUSTOM_NODE`) allowing makers to attach custom `.h`/`.cpp` nodes to a patch and compile them statically into Direct Export targets.
   - **Section Q (`7.215`–`7.221`) — Per-Export Windows Installer & Optional Authenticode Signing:** Deterministic Inno Setup `.iss` script codegen (`ISCC.exe` optional runner) and opt-in `signtool.exe` hook (default **off**, no certificate passwords stored in `.plugit`).

3. **Real-Time & Layering Non-Negotiables (`AGENTS.md §2–§3`).**
   - Every new DSP engine, DFD ring, oversampler, neural model swap, CLAP voice offset table, and custom C++ node MUST enforce zero audio-thread heap allocations (`ScopedNoAllocs`), zero audio-thread locks/filesystem I/O, and strict downward layer dependencies (`src/core/` and `src/nodes/` remain pure C++20 with zero JUCE UI dependencies).

4. **Permissive Third-Party Dependency Policy.**
   - Only permissive MIT/BSD C++ libraries pinned by release tag/commit in `CMakeLists.txt` may be fetched (`Signalsmith Stretch` MIT for Section L; `RTNeural` BSD-3-Clause for Section M). No GPL/LGPL dependencies.

5. **Scope Boundaries Unchanged & Expected Budget.**
   - `AAX`, `AU`, `AUv3`, `VST2`, `ARA2`, macOS CI/notarization, and any Plugit-hosted DRM/activation backend remain **out of scope**.
   - **Expected Phase 7 LOC Budget:** `~26,000–34,700` total Phase 7 LOC (`~6,363` actual in Sections A–C + `~19,600–28,300` remaining across C2 and Sections D–R), bringing total repository size from `~176k` to `~196k–205k` non-blank LOC.

## Consequences

- `docs/05_MASTER_ROADMAP.md` Part III expands from `7.1–7.140` to **`7.1–7.225`** (preserving `7.1–7.78` unchanged and adding Section C2 + Sections I–Q + exit gate `7.222–7.225`).
- `docs/04_NODE_TAXONOMY_AND_SPEC.md` Category 16 lists the 5 additional planned Phase 7 Option B nodes (`core.audio_out_bus`, `flt.linear_phase_eq`, `fx.stretch_pitch`, `fx.neural_amp`, `gen.multisampler`) while keeping the verified current catalog count at `600` until each new node's `register_*` implementation and Catch2 test land.
- `docs/02_EXPORT_ARCHITECTURE.md` §7 documents the updated task ranges plus multi-out, oversampling, asset packaging, CLAP poly-mod, custom C++ SDK, and installer/signing contracts.
- No Option B task (`7.79–7.225`) may be marked `[DONE]` without its own passing Catch2 (`[phase7]`) test and, where an exported plugin archetype changes, a recorded Windows `pluginval --strictness-level 10` `SUCCESS` log.
