# ADR-012: Boutique UI Skinning Engine (`.pluglook v2`), Look & Shader Studio & Live Inline Canvas Nodes

- **Status:** Accepted (`2026-12-08`)
- **Milestone:** Commercial UI Parity (`10_BOUTIQUE_UI_AND_CANVAS_ROADMAP.md`)
- **Superseded in part by:** [ADR-013](ADR-013-phase7-windows-only-product-scope.md) — exported binaries are Windows `Standalone`/`VST3`/`CLAP` only. The `AU` wording below is historical; it is not changed here.

## Context
MNodes-grade instruments and effects combine frameless GPU shader canvases, embedded custom typography (`Roboto`/`Pixel` fonts), 3D ceramic knobs, segmented retro meters, contrasting split-cockpit chrome, interactive chord/step strips, embedded `Nucli`-style code+graph nodes inside the patch canvas, and visual VST3 thumbnails on hosted plugin cards. To bring Plugit Studio and every Direct-Exported plugin binary (`VST3`, `CLAP`, `AU`, `Standalone`) up to that bar without breaking the strict 6-layer DAG (`AGENTS.md` §3) or `JUCE_WEB_BROWSER=0` lightweight exports, we designed a pure C++/OpenGL/JUCE skinning and Look Studio system layered cleanly across `model`, `runtime`, `host_worker`, and `editor`.

## Decisions

1. **`.pluglook v2` Schema, Design Tokens & `LookLibraryStore` (`src/model/`):**
   - Extended `SceneModel` (`SceneModel.h`, `PatchSerialization.cpp`, `PatchDocumentTools2.cpp`) with layout/chrome/typography/widget tokens (`layoutStyle`, `showSectionPlates`, `borderRadiusPx`, `headerStyle`, `borderOpacity`, `letterTracking`, `customFontName`, `customFontDataBase64`, `sliderStyle`, `toggleStyle`, `keyboardStyle`, `dockPosition`, `dockSizePx`, `dockColor`, `plateColor`, `textColor`, `backgroundImageDataBase64`), `ShaderUniformBinding` (`u_param0..u_param7`), per-widget `widgetStyle` / `itemsList`, and interactive `SceneWidgetKind::ChordStrip` (37) / `StepLaneGrid` (38).
   - Upgraded `.pluglook` bundles to `"format": "plugit.pluglook.v2"` (`pluglookVersion = 2`) with automatic `v1` fallback and created `LookLibraryStore` with 8 built-in factory look packs (`aurora_silk`, `pixel_raid_8bit`, `stillwater_caustics`, `radio_cockpit`, `solstice_warm`, `solstice_light`, `rhythm_808`, `obsidian_cyan`) plus user `.pluglook` disk persistence.

2. **Embedded Bundled Fonts, GLSL `u_param0..7` & Bespoke Widgets (`src/runtime/`, `assets/fonts/`):**
   - Embedded `Roboto-Regular.ttf` (Apache-2.0) and original `PlugitPixel.ttf` directly inside `plugit_runtime` (`PlugitEmbeddedFontsData.cpp`) managed by `PlugitFontManager` (with standard RFC-4648 Base64 custom `.ttf/.otf` decoding + JUCE Base64 fallback) so Standalone Studio and every Direct-Exported plugin carry crisp typography with zero host-font dependencies.
   - Added 3 audio-reactive `#version 330 core` GLSL backdrop shaders (`aurora_ribbons`, `stillwater_caustics`, `pixel_starfield` — `35` total in `ShaderPresets`) with lock-free `u_param0..u_param7` uniform binding resolution and RFC-4648 Base64 artwork decoding inside `ScenePerformComponent` and `SceneGpuRenderer`.
   - Implemented `BoutiqueWidgetStyles` (`ceramic_3d` 3D knobs, `segmented_bar` & `hairline` sliders, `pill_switch` & `pixel_btn` toggles, `frosted_scale` / `pixel_flat` / `mini_scale` keyboards, `ChordStrip`, `StepLaneGrid`) and frameless/split-dock header/chrome rendering inside `HardwareSkinRenderer`, `WidgetRenderer`, and `WidgetRendererExtra`, plus interactive chord/step hit-testing in `ScenePerformComponent` without holding `modelMutex()` across nested helpers.

3. **Unified `Scene` Look & Shader Studio (`src/editor/`):**
   - Kept the 4-tab Studio navigation intact (`Patch | Scene | Perform | Datit IDE`) and added a **`Layout | Look & Shader`** sub-mode switcher inside `SceneEditComponent` driving `SceneLookStudioPanel` (`SceneLookStudioPanel.cpp`, `SceneLookStudioActions.cpp`) with a live 2-column `.pluglook v2` swatch gallery, `+ Save Look Pack (.pluglook)`, zero-code typography/chrome/widget/color pickers, Base64 `.ttf/.otf` and PNG/JPG importers, docked live-compiled GLSL `CodeEditorComponent`, and `u_param0..u_param3` DSP parameter bindings.

4. **Embedded Split `datit.vm` Canvas Node & Out-of-Process `host.vst3` Thumbnails (`src/core/`, `src/host_worker/`, `src/nodes/`, `src/editor/`):**
   - Added `ControlCommandKind::CaptureEditorThumbnail = 17` across `Vst3IpcProtocol.h`, `WorkerControlServer`, `Vst3WorkerSupervisor`, and `Vst3HostNode` to snapshot hosted VST3 native editors out-of-process (`<= 280x180` PNG Base64) for cached `Vst3PluginCard` previews and inline `Select Plugin` / `Open Editor` actions.
   - Built `InlineDatitNodeView` (top 20Hz audio scope, toolbar, live `CodeEditorComponent`, and synced `DatitVisualGraphView`) managed via `NodeCanvasComponent::syncInlineNodeComponents()` with camera synchronization and `zoom >= 0.45f && isVisible()` LOD hiding.

5. **Boutique Showcases (`DefaultPatches6E_Boutique.cpp`, `HeroPart1.cpp`, `HeroPart2.cpp`):**
   - Upgraded `radio_ambient` (split-cockpit left dock, `ChordStrip`, dual `StepLaneGrid`s) and `pluja_storm` (frameless `stillwater_caustics` shader + bottom hairline dock), and added `aurora_prism_keys` and `pixel_raid_8bit` (`56` flagship showcases, `87` factory presets).

## Consequences
- Direct-Exported VST3/CLAP/AU plugins inherit embedded fonts, GLSL `u_param0..7` bindings, Base64 backgrounds, and bespoke widgets automatically because `ManifestCodegen` links `plugit_runtime` directly.
- All `294 / 294` CTest suites (`100%`) pass, including real-time allocation-free checks (`ScopedNoAllocs`), headless showcase validation (`56/56`), GLSL validation (`35/35`), `.pluglook v2` persistence, `InlineDatitNodeView` LOD lifecycle, `SceneLookStudioPanel`, and out-of-process `PlugitCrashDummy.vst3` thumbnail capture.
