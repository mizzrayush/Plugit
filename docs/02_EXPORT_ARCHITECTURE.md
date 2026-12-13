# 02 — Direct Export Architecture (Windows: Standalone / VST3 / CLAP)

One of Plugit's defining advantages over MNodes is **Direct Binary Export**: turning any user-created patch + Scene Studio front panel into a standalone, distributable instrument, audio FX, or MIDI effect plugin (**Windows `Standalone` `.exe`, `.vst3` and `.clap`**) without requiring the end-user to own or load Plugit Studio. Per [ADR-005](adr/ADR-005-standalone-studio-and-responsive-layout.md), **`PlugitStudio` itself runs strictly as a Standalone App**, while user creations export into those 3 Windows formats ([ADR-013](adr/ADR-013-phase7-windows-only-product-scope.md)).

---

## 1. Chosen Strategy: Slim `plugit_runtime` + `ExportManifest.h` + CMake Build

Per [ADR-002](adr/ADR-002-runtime-editor-split-and-export.md), Direct Export generates a dedicated minimal C++ manifest and compiles against **`plugit_runtime`** (verified via **`pluginval --strictness-level 10`** on exported `.vst3` binaries):

### Why This Beats Wrapping a Generic Player
1. **True DAW Parameter Names & Counts:** Instead of exposing 128 generic `Param_001..Param_128` sliders or clogging host automation menus, the exported plugin registers *only* the exact parameters exposed in Scene/Inspector (`"Oscillator Mix"`, `"Filter Cutoff"`, `"Reverb Decay"`), with `XY Pad` cleanly expanding to dual X/Y host lanes and deterministic collision suffixing if duplicate labels exist.
2. **Up to 4 Stereo DAW Sidechains (`Sidechain 1..4`):** When a patch contains `core.sidechain_in`, `ExportManifest.h` automatically configures up to `4` stereo sidechain input buses (`Sidechain`, `Sidechain 2`, `Sidechain 3`, `Sidechain 4`, inactive until host routes audio).
3. **Custom Plugin Identity & Roles:** Generates unique `PLUGIN_NAME`, `COMPANY_NAME`, `BUNDLE_ID`, `PLUGIN_MANUFACTURER_CODE`, `PLUGIN_CODE`, and exact role flags (`Instrument` w/ MIDI+Audio, `FX` w/ Audio+Sidechains, or `MIDI FX` for `VST3`/`CLAP` MIDI processors).
4. **Minimal Binary Footprint:** Links only `plugit_core`, `plugit_runtime`, and the node factories actually used in the patch (tree-shaking unused nodes, omitting `plugit_editor`, `Datit` IDE, `The Lab`, `Assist`, and `Vst3Host`).
5. **Native Speed for Datit Nodes:** During export, `Datit` ASTs (`spectral` STFT loops, `feed` setup tables, per-sample loops) transpile straight to inline C++20 compiled with `-O2`/`/O2`.
6. **Complete `.plugprtz` / `.plugmodpack` Resource Collection:** Collects referenced `.wav`/`.aiff`/`.flac` samples, PNG/JPG/SVG images, filmstrips, wavetables, `.scl` microtuning scales, pattern files, `.gltf`/`.obj` 3D meshes, and `.ttf`/`.otf` fonts into `EmbeddedPatchData.cpp` (remapping paths portably, while gracefully omitting missing external files with diagnostic alerts).

---

## 2. Export Pipeline Flow

```mermaid
flowchart LR
    P[".plugit Patch JSON"] --> V["1. ExportValidator<br/>(Checks I/O, params, 3rd-party VST3)"]
    V --> M["2. ManifestCodegen<br/>Emits ExportManifest.h +<br/>UsedNodesRegister.cpp"]
    V --> B["3. BinaryPayloadPacker<br/>Compresses patch + assets<br/>into EmbeddedPatchData.cpp"]
    M --> C["4. CMake + Ninja Build<br/>Links plugit_runtime +<br/>clap-juce-extensions"]
    B --> C
    C --> OUT["5. Output Artifacts<br/>.exe / .vst3 / .clap (Windows)"]
    OUT --> VAL["6. Optional pluginval Verification"]
```

---

## 3. Generated Artifacts Structure

When the user triggers **Export** (via UI wizard or headless CLI `plugit-export`), `src/export/` writes a clean build staging directory (e.g. `<ExportOut>/<PluginSlug>/build_src/`):

### A. `ExportManifest.h` (Generated)
Contains compile-time constants consumed by `PlugitExportedProcessor`:
- `kPluginName`, `kCompanyName`, `kBundleId`, `kPluginCode`, `kManufacturerCode`, `kVersionString`
- `kIsSynth`, `kNeedsMidiInput`, `kNeedsMidiOutput`, `kIsMidiEffect`
- `kExposedParameters[]`: array of `{ id, displayName, minVal, maxVal, defaultVal, skew, unit, targetNodeId, targetParamIndex }`

### B. `UsedNodesRegister.cpp` (Generated)
Calls explicit registration functions *only* for the `typeId`s present in the patch (and its `PolyContainer` subgraphs), e.g.:
```cpp
void registerUsedPlugitNodes(plugit::nodes::NodeRegistry& reg) {
    reg.registerNode<plugit::nodes::OscillatorNode>();
    reg.registerNode<plugit::nodes::SvfFilterNode>();
    reg.registerNode<plugit::nodes::AdsrNode>();
    reg.registerNode<plugit::nodes::AudioOutNode>();
}
```
*(No dead-code linker stripping guesswork required—unused nodes aren't even compiled into the target.)*

### C. `EmbeddedPatchData.cpp` (Generated)
Embeds the validated `.plugit` JSON + any referenced wavetables/samples/GLSL shaders via JUCE `BinaryData` (or generated `constexpr std::array<uint8_t, N>`).

### D. `CMakeLists.txt` (Generated)
References the installed/local `Plugit` SDK root (`PLUGIT_SDK_DIR`) and invokes `juce_add_plugin` + `clap_juce_extensions_support` for the user-selected `FORMATS` (`Standalone`, `VST3`, `CLAP`).

---

## 4. Build Reality — Windows Only (`ADR-013`)

Plugit builds and ships on **Windows** only. There is no macOS job, no codesigning step and no notarization step.

| Target Format | Windows (local MSVC + Ninja) | Notes |
|---|---|---|
| **Standalone** | `.exe` (built locally) | Primary distribution format for non-DAW users |
| **VST3** | `.vst3` bundle (built locally) | Validated with `pluginval --strictness-level 10` |
| **CLAP** | `.clap` (built locally via `clap-juce-extensions`) | Validated with `clap-info` |

### Formats deliberately out of scope

| Format | Why it is out |
|---|---|
| **AAX** (Pro Tools) | Pro Tools-only. Reach it with a third-party VST3-to-AAX wrapper. |
| **AU / AUv3 / `.component`** | macOS/iOS-only Apple format. It cannot be built or verified on a Windows-only product. |
| **VST2** | Legacy. It stays disabled (`JUCE_VST3_CAN_REPLACE_VST2=0`); `VST3` replaces it. |
| **macOS CI / signing / notarization** | No macOS machine or Apple certificate is in scope. |

The decision and its reasons are recorded in [ADR-013](adr/ADR-013-phase7-windows-only-product-scope.md).

### What the export dialog offers

Three checkboxes only: `Standalone`, `VST3`, `CLAP`. An older saved config that carries `AU` or a macOS flag loads with those entries dropped and one log line. `ExportValidator` returns `FORMAT_NOT_SUPPORTED_AU` / `_AAX` / `_AUv3` / `_VST2` when a caller asks for a format outside this set (`7.2`–`7.4`).

---

## 5. Edge Cases & Validation Rules (`ExportValidator`)

Before invoking CMake, `ExportValidator` checks:
1. **Valid I/O:** Synth has MIDI In + Audio Out; FX has Audio In + Audio Out.
2. **Parameter Uniqueness:** All exposed Scene parameter IDs and display names are unique and non-empty.
3. **Unique 4-Char `PLUGIN_CODE`:** Warns/auto-hashes from plugin name + timestamp if left default so DAWs don't collide.
4. **Asset Path Portability:** Bundles external wavetables/samples into `EmbeddedPatchData` rather than hardcoding absolute disk paths (`C:\Users\...`).
5. **Third-Party Hosted VST3 Nodes:** Blocks export with a clear diagnostic if the patch relies on an external sandboxed VST3 node (since third-party plugins cannot legally or technically be statically linked inside a new plugin binary).
6. **Headless CLI Mode:** `plugit_export` exposes a CLI (`plugit-cli export --patch my.plugit --formats VST3,CLAP,Standalone --out ./dist`) so exported plugins can be tested automatically in CI and checked with `pluginval`.

---

## 6. Commercial Phase 5–6 Export Extensions (`Phase 5.41–6.140`)

1. **Datit v2 Native C++ Transpilation (`ManifestCodegen`):**
   - `spectral name(N, overlap)` compiles into zero-allocation C++20 `plugit::dsp::SpectralStftRunner<N, overlap>` loops directly inside the exported plugin DLL/binary (`noexcept`).
   - `feed targetSharedData { ... }` emits deterministic C++ setup lambdas invoked once inside `PlugitExportedProcessor::prepareToPlay()`, baking harmonics and lookup tables cleanly before audio starts.
   - `latency <expr>` feeds `setLatencySamples()` statically/dynamically inside `PlugitExportedProcessor` for exact DAW PDC compensation.
2. **Scene 2D/3D, Jolt Physics, `.gltf`/`.glb`, Fonts & Spatial Audio Preservation:**
   - All `Scene` GLSL (`#pass A/B/Image`), Composable `SurfaceInstruction[32]` material programs, `.obj`/`.gltf`/`.glb` skeletal models, custom `.ttf`/`.otf` fonts, pixel-art `2D Sprite` sheets, and `2D/3D World` ASCII maps pack directly into `EmbeddedPatchData.cpp` (never reading arbitrary `C:\Users\...` paths at end-user runtime!).
   - **Jolt Physics** and **Spatial 3D Audio (`30 Hz` headless timer + Doppler/Occlusion/HRTF)** live strictly inside `plugit_runtime`, so exported `.vst3` / `.clap` / `.exe` builds of **`Orbits`**, **`Pendulum`**, and **`Pluja`** behave identically to Studio Perform Mode.
   - **Disk `ShaderCache v1`:** Exported plugins share `<AppData>/Plugit/ShaderCache/v1/` (or `<PluginData>/<BundleSlug>/ShaderCache/v1/`) so 3D PBR + multipass shaders warm-boot in `< 15 ms`.
3. **Host Parameter Mode vs. `States` / `Rack Canvas` / `Preset Manager` Widgets:**
   - Exported plugins expose exact user-bound parameters via `kExposedParameters[]` (`ExportManifest.h`), while in-panel `Preset Manager`, `States` / `State Morpher`, `MIDI Drag Exporter`, and Front Panel `Jack In` / `Jack Out` live modular sockets remain 100% interactive inside the exported plugin window!
4. **Batch Showcase Export & Verification Gate (`plugit-cli`):**
   - `plugit-cli export-batch --manifest assets/showcase/export_suite.json --formats VST3,CLAP,Standalone --validate-pluginval-level 10`
   - Verifies zero `plugit_editor`, `LabGenerator`, `AssistLayoutPlanner`, or `Vst3HostNode` symbols exist in exported binaries via symbol/import inspection + `pluginval --strictness-level 10` (`SUCCESS`).

---

## 7. Phase 7 Export Extensions (`7.1` – `7.150`, planned)

Phase 7 is specified task by task in [`05_MASTER_ROADMAP.md`](05_MASTER_ROADMAP.md) Part III. The export pipeline gains:

1. **Factory Preset Bank (`7.11`–`7.48`):** `ExportManifest.h` gains `kFactoryPresets[]`, `kFactoryPresetCount` and `kDefaultFactoryPresetIndex`. **An exported plugin keeps one fixed graph, so a preset is parameter and widget state only** — it can never add, remove or rewire a node. Capture therefore stores exposed parameter values (normalized `0..1`) plus Scene widget state, because the exported graph is fixed. `EmbeddedPatchData.cpp` must not carry the bank, so the data exists once. The exported `DevicePresetBrowserOverlay` `Factory` tab reads the compiled array and skips the disk scan.

### 7.1 Authoring the Factory Preset Bank

Open **Export → Factory Presets (N) → Edit...**. The authoring dialog edits a working copy of the bank; each confirmed action commits the whole bank to the project as one undo step, so Rename, Category, Duplicate, Delete, drag reorder, Set Default and Include in Export all restore exactly the previous bank.

- **Capture Current State** snapshots every exposed parameter (normalized `0..1`, so the preset survives range edits) plus front panel widget values, including `ui.text_input` strings. Hidden parameters are dropped from the parameter list with one report line and kept as widget state.
- **Order** is the list order. `order` is rewritten to `0..n-1` after every edit, and codegen sorts by `order` then `id`, so the generated header is byte-stable.
- **Categories** group the list in the exported browser. Every preset needs a non-empty category.
- **Default preset** is `-1` (host state wins), `0` (first preset) or an explicit index. It is applied on the first `prepareToPlay` only, and never over a host-restored state. An `Init` preset is offered, never forced.
- **Caps:** 128 presets and 256 KB of serialized bank. The dialog shows the measured size and a de-duplication hint; export is blocked with the same message. A generated manifest above 512 KB fails before CMake and leaves no staging directory.
- **Include in Export** removes a preset from the baked bank without deleting it from the project. Excluded presets never reach `ExportManifest.h`.
- **Stale values:** when an exposed widget or id disappears from the graph, the row reports it and **Drop Stale Values** removes only the missing entries.
- **Bulk import** reads `.plugfactorybank`, `.plugmprst` and `.plugpreset` files from a folder, keeps folder order, skips duplicate names and reports every skip.
- **Preview Recall** applies a preset to the live patch without closing the dialog; `Esc` restores the pre-preview state.
- **Project persistence:** the bank is stored in the `.plugit` file under `exportFactoryBank`. `EmbeddedPatchData.cpp` never carries it.

A preset can never add, remove or rewire a node, change the plugin identity, or carry an absolute path. It carries exposed parameter values and front panel state only.

2. **Recorder and player assets (`7.49`–`7.102`):** `util.recorder` writes user `.wav` files at runtime and never embeds them (with Section C2 hardening `7.82`–`7.84`). `util.audio_player` embeds its source file into `EmbeddedPatchData.cpp` so the plugin plays without the maker's folder.
3. **Runtime file access (`7.103`–`7.118`):** `util.folder_list` / `util.file_info` and `ui.widget_file_drop` let the end user pick IRs and samples at runtime. The export asks the maker whether those files are user-supplied or must be embedded, and records the answer in the manifest.
4. **MPE / MIDI 2.0 (`7.119`–`7.132`):** `midi.mpe_out` plus `UmpCodec.h` emit per-note channels (`Lower` ch `2..16` w/ master ch `1`, `Upper` ch `15..1` w/ master ch `16`, MIDI 2.0 UMP when negotiated or transparent MIDI 1.0 fallback). The manifest emits `kSupportsMidi2`, and `PRODUCES_MIDI_OUT` / `isMidiEffect` stay exact when no audio out is present.
5. **Offline render CLI (`7.133`–`7.140`):** Deterministic headless renderer (`OfflinePatchRenderer`) + `WavStreamWriter` (`16|24|32`-float PCM/IEEE). Examples:
   - Single preset/patch WAV render:
     `plugit-cli render --preset init_poly --seconds 1 --bits 24 --out build/phase7_g/init_poly_demo.wav`
   - External `.mid` file + tail + seed:
     `plugit-cli render --patch my_synth.plugit --midi perf.mid --seconds 4 --tail 1.5 --sr 48000 --bits 24 --seed 1337 --out take.wav`
   - Batch showcase demos:
     `plugit-cli render --batch-showcases --seconds 0.75 --limit 3 --out build/demos`
   - Real-audio benchmarks table (`docs/BENCHMARKS.md`):
     `plugit-cli benchmark --out docs/BENCHMARKS.md`
6. **Licensing:** none is built in. `PlugitLicensingHooks.h` behind `PLUGIT_CUSTOM_LICENSING` (`7.143`) is the only extension point, and a default build contains no licensing code.
7. **Exported UX Parity (`ADR-015`, `7.145`–`7.156`):** Exported plugins support per-vendor `%APPDATA%` User Presets, A/B compare, runtime parameter Undo/Redo, runtime MIDI CC Learn persisted in DAW state, formatted parameter text/parsing, and scale persistence without depending on Studio editor code.
8. **Multi-Out & Global Oversampling (`7.157`–`7.171`):** `ExportConfig::auxOutputBusCount` (`0..15`) emits up to `16` stereo buses (`kAuxOutputBusCount`) with disabled-bus Main fallback; graph/container `1x/2x/4x/8x` oversampling and `flt.linear_phase_eq` update `setLatencySamples()` PDC automatically.
9. **Neural, Stretch & SFZ Multisampler Asset Packaging (`7.172`–`7.200`):** Curated `.nam` / AIDA-X weights and compact kits embed in `EmbeddedPatchData.cpp`, while large SFZ/DFD libraries package as checksummed companion `.plugsamplepack` archives next to the binary or accept runtime user-folder selection.
10. **CLAP Poly-Mod & Custom Native C++ Node SDK (`7.201`–`7.214`):** `ManifestCodegen` emits `polyModulatable` flags (`CLAP_PARAM_IS_MODULATABLE_PER_NOTE_ID`) for CLAP with transparent VST3 fallback, and compiles/links patch-attached `PlugitNodeSdk.h` `.cpp` nodes via `registerCustomNodes()`.
11. **Per-Export Windows Installer & Opt-In Signing (`7.215`–`7.221`):** `InstallerCodegen` generates deterministic Inno Setup `.iss` scripts (`ISCC.exe` optional) and invokes `signtool.exe` only when explicitly enabled by the maker (zero passwords stored in `.plugit`).
