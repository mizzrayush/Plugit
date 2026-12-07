# 02 — Direct Export Architecture (Standalone / VST3 / CLAP / AU)

One of Plugit's defining advantages over MNodes is **Direct Binary Export**: turning any user-created patch + Scene Studio front panel into a standalone, distributable instrument, audio FX, or MIDI effect plugin (**Standalone `.exe`/`.app`, `.vst3`, `.clap`, and `.component` AU**) without requiring the end-user to own or load Plugit Studio. Per [ADR-005](adr/ADR-005-standalone-studio-and-responsive-layout.md), **`PlugitStudio` itself runs strictly as a Standalone App**, while user creations export into all 4 plugin/app formats!

---

## 1. Chosen Strategy: Slim `plugit_runtime` + `ExportManifest.h` + CMake Build

Per [ADR-002](adr/ADR-002-runtime-editor-split-and-export.md), Direct Export generates a dedicated minimal C++ manifest and compiles against **`plugit_runtime`** (verified via **`pluginval --strictness-level 10`** on exported `.vst3` binaries):

### Why This Beats Wrapping a Generic Player
1. **True DAW Parameter Names & Counts:** Instead of exposing 128 generic `Param_001..Param_128` sliders or clogging host automation menus, the exported plugin registers *only* the exact parameters exposed in Scene/Inspector (`"Oscillator Mix"`, `"Filter Cutoff"`, `"Reverb Decay"`), with `XY Pad` cleanly expanding to dual X/Y host lanes and deterministic collision suffixing if duplicate labels exist.
2. **Up to 4 Stereo DAW Sidechains (`Sidechain 1..4`):** When a patch contains `core.sidechain_in`, `ExportManifest.h` automatically configures up to `4` stereo sidechain input buses (`Sidechain`, `Sidechain 2`, `Sidechain 3`, `Sidechain 4`, inactive until host routes audio).
3. **Custom Plugin Identity & Roles:** Generates unique `PLUGIN_NAME`, `COMPANY_NAME`, `BUNDLE_ID`, `PLUGIN_MANUFACTURER_CODE`, `PLUGIN_CODE`, and exact role flags (`Instrument` w/ MIDI+Audio, `FX` w/ Audio+Sidechains, or `MIDI FX` for AU/CLAP/VST3 MIDI processors).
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
    C --> OUT["5. Output Artifacts<br/>.exe / .vst3 / .clap (+ .component on macOS)"]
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
References the installed/local `Plugit` SDK root (`PLUGIT_SDK_DIR`) and invokes `juce_add_plugin` + `clap_juce_extensions_support` for the user-selected `FORMATS` (`Standalone`, `VST3`, `CLAP`, `AU`).

---

## 4. Cross-Platform Build Reality (Windows vs. macOS)

| Target Format | Windows Host (`d:\MyApps\Plugit`) | macOS Host / GitHub Actions `macos-latest` |
|---|---|---|
| **Standalone** | `.exe` (Built locally via MSVC + Ninja) | `.app` (Built via Xcode/Ninja) |
| **VST3** | `.vst3` bundle (Built locally) | Universal `.vst3` (`arm64` + `x86_64`) |
| **CLAP** | `.clap` (Built locally via `clap-juce-extensions`) | Universal `.clap` |
| **AU (Audio Unit)** | *Not supported by Apple SDK on Windows* | `.component` (Built via macOS CI / Mac) |

### Strategy for Windows Users Wanting macOS/AU Exports
1. **Local Immediate Export:** Windows builds Standalone, VST3, and CLAP locally in seconds using cached `plugit_core` / `plugit_runtime` prebuilt libraries + Ninja.
2. **Export Bundle / CI Pack:** `plugit_export` can also emit a self-contained **"Source Export Bundle"** (`.zip` with `ExportManifest.h`, `EmbeddedPatchData.cpp`, `CMakeLists.txt`, and a pre-configured `.github/workflows/build_plugin.yml`) so pushing to GitHub automatically compiles signed macOS AU/VST3/CLAP/Standalone artifacts alongside Windows binaries.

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
