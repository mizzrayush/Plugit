# ADR-013: Phase 7 Product Scope — Windows-Only, Factory Preset Bank, Runtime File Nodes, MPE/UMP & Offline Render

- **Status:** Accepted (`2026-12-09`)
- **Milestone:** Phase 7 (`docs/05_MASTER_ROADMAP.md`, tasks `7.1–7.225`)
- **Supersedes (in part):** [ADR-005](ADR-005-standalone-studio-and-responsive-layout.md) (AU/`.component` and macOS packaging wording), [ADR-002](ADR-002-runtime-editor-split-and-export.md) (format list)
- **Extended by:** [ADR-015](ADR-015-phase7-option-b-commercial-vst-expansion.md) (Option B Commercial VST Expansion, tasks `7.79–7.225`)

## Context

Phases 0–6E closed the node catalog (`599` registered `typeId`s), the Direct Export pipeline (`Standalone`, `VST3`, `CLAP`, `AU`), the sandboxed `host.vst3`, Datit v2, the Scene 2D/3D worlds and the boutique UI engine. The remaining distance between "a patch can be exported" and "a commercial plugin can be shipped" is narrow and specific:

1. **Platform.** Plugit Studio is a Windows desktop application in daily use on `D:\MyApps\Plugit`. AU is a macOS-only format. `.component` bundles, macOS CI runners, codesigning and notarization are documented, but no macOS machine is in scope, so those paths cannot be built, run or verified.
2. **Format demand.** `VST3` and `CLAP` cover every professional Windows DAW. AAX is Pro Tools-only and is reachable through third-party VST3-to-AAX wrappers. AUv3 is a macOS/iOS app-extension format. VST2 is legacy and deliberately disabled (`JUCE_VST3_CAN_REPLACE_VST2=0`).
3. **Factory presets.** `ManifestCodegen.cpp` emits only `kExposedParameters[]` (line 98). An exported plugin ships `DevicePresetBrowserOverlay` with a `Factory` tab, but there is no curated bank to list, so a maker cannot ship designed sounds as "Factory".
4. **Whole plugin classes.** `util.recorder`, `util.folder_list` and `util.file_info` are listed as `[6B]` in `docs/04`, but no `register_*` function for them exists in `src/nodes`. There is no plain Audio Player node. `midi.mpe_split`, `midi.mpe_router` and `midi.micro_tune_mpe` cover MPE **input**, but nothing generates MPE or MIDI 2.0 (UMP) **output**. These four gaps block stem-capture tools, backing-track plugins, IR-loader plugins and expressive-controller plugins.
5. **Licensing.** Every commercial plugin needs copy protection, but a shared activation backend would make Plugit a trust middleman and would weaken the "you own the project file" promise.

## Decisions

1. **Windows-only product, three export formats.**
   - Direct Export builds **`Standalone` (`.exe`), `VST3` and `CLAP`** only.
   - **Out of scope:** `AAX` (Pro Tools; wrap the exported VST3), `AU` / `AUv3` / `.component` (macOS/iOS), `VST2` (legacy), `ARA2` (removed/deferred due to Celemony SDK licensing and high host-quirk complexity vs ROI), macOS CI, codesigning, notarization, `.pkg` / `.app` packaging.
   - AU code paths in `ManifestCodegen` / `ExportPlanner` sit behind macOS compile guards or are removed. No export dialog offers them. `ExportValidator` returns an actionable message that names this ADR.

2. **Factory Preset Bank is baked into the exported binary.**
   - A preset in an exported plugin is a set of **exposed parameter values + Scene widget state**. The graph is fixed at export time.
   - Studio authors the bank in `FactoryPresetBankEditorDialog`, stores it in the project (`.plugit` `exportFactoryBank`) and can save a portable `.plugfactorybank` file.
   - `ManifestCodegen` emits `kFactoryPresets[]`, `kFactoryPresetCount` and `kDefaultFactoryPresetIndex` into `ExportManifest.h`. The existing `DevicePresetBrowserOverlay` `Factory` tab reads that array inside the exported plugin, with no disk scan.
   - Which sounds ship is the maker's decision. Phase 7 builds the mechanism and an authoring flow, not a fixed list.

3. **No built-in licensing.**
   - Plugit ships **no** serial check, trial timer, activation server or nag screen. Each plugin maker owns licensing, because the maker owns and distributes the exported binary.
   - The only addition is an optional, documented extension point: `PlugitLicensingHooks.h` with weak functions and a `PLUGIT_CUSTOM_LICENSING` CMake flag. A default build contains no licensing code.
   - Third-party activation services are out of scope. Plugit adds no key, account or network call.

4. **Tier 2 gap nodes are first-party.**
   - `util.recorder`: `.wav` recorder using `WavAudioFormat`, a worker-thread writer, a lock-free ring, `1..8` channels, `16/24/32f` bit depth, punch and loop modes.
   - `util.audio_player`: transport-synced file player with loop, position, speed and click-free seek.
   - `util.folder_list` + `util.file_info`: runtime folder scan and file metadata, feeding `ui.widget_combobox`, `ui.widget_file_drop`, IR and sample selection inside the exported plugin.
   - `midi.mpe_out` + a UMP encoder: MPE per-note channel allocation and MIDI 2.0 output, with MIDI 1.0 fallback.

5. **Tier 3 differentiators, without VST2 or ARA2.**
   - **Offline render CLI**: `plugit-cli render --patch ... --seconds ... --out ...` for deterministic demos and audio-based benchmarks.
   - **Update check and crash reporter**: both opt-in, both off by default, neither uploads data.

## Consequences

- `docs/02` §4 describes only the Windows build reality: `Standalone`, `VST3`, `CLAP`. `AU`, `AUv3`, `AAX` and `VST2` are marked out of scope.
- `docs/04` marks the four runtime nodes honestly as `[PHASE 7]` and lists their pin contracts.
- `docs/05` gains a `7.1–7.225` specification with one verification gate per task (`7.79–7.225` defined by [ADR-015](ADR-015-phase7-option-b-commercial-vst-expansion.md)). No Phase 7 item becomes `[DONE]` before its Catch2 test and its `pluginval` Level 10 run pass on Windows.
- `docs/STATUS.md` lists Phase 7 as `Planned (0/150)`, so the release ledger never claims unbuilt work.
- A maker who needs AAX, AU or AUv3 must wrap the exported VST3, or wait for a future ADR that reopens the platform decision.

## Licensing Responsibility & Hook Sample (`7.144`)

- **Maker Responsibility:** Exported `Standalone`, `VST3`, and `CLAP` binaries belong to the plugin maker. Plugit intentionally ships **zero** DRM, serial validation, trial expiration, hardware fingerprinting, or network activation inside the SDK or exported runtime. Third-party activation backends are out of scope.
- **Default Builds (`PLUGIT_CUSTOM_LICENSING=OFF`):** `PlugitLicensingHooks.h` resolves to inline constexpr no-ops emitting zero licensing symbols.
- **Custom Licensing Override (`-DPLUGIT_CUSTOM_LICENSING=1`):** Makers link one `.cpp` implementing the `extern "C"` hooks:

```cpp
#include "plugit/runtime/PlugitLicensingHooks.h"

extern "C" {
int plugit_license_on_load(const plugit::runtime::licensing::LicenseContext* ctx,
                           plugit::runtime::licensing::LicenseState* stateOut) noexcept {
    if (stateOut) *stateOut = {ctx != nullptr, 0};
    return 1;
}
int plugit_license_on_periodic_check(const plugit::runtime::licensing::LicenseContext*,
                                     plugit::runtime::licensing::LicenseState* stateOut) noexcept {
    if (stateOut) *stateOut = {true, 0};
    return 1;
}
int plugit_license_on_state_query(const plugit::runtime::licensing::LicenseContext*,
                                  plugit::runtime::licensing::LicenseState* stateOut) noexcept {
    if (stateOut) *stateOut = {true, 0};
    return 1;
}
}
```
