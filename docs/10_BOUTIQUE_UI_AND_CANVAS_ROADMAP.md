# 10 — Boutique Perform UI & Next-Gen Patch Canvas Roadmap

> **Purpose:** Concrete engineering blueprint to elevate Plugit's **Patch Canvas UX** (live inline `Datit` IDE+graph node, `VST3` GUI thumbnails, clean parameter pins) and **Perform / Exported Plugin UI** to boutique commercial quality (`PIXEL RAID`, `aurora`, `PLUJA`, `MNodes Radio` benchmark tier), while preserving Plugit's strict 6-layer DAG and zero-allocation real-time audio rules.

---

## 1. Executive Reality Check: Where Plugit Stands Today

Plugit's **audio, DSP, modularity, and export architecture** (`plugit_core`, `plugit_nodes`, `plugit_model`, `plugit_export`) is already capable of commercial instruments and FX. The visual gap seen when comparing Plugit's current showcase presets against top-tier commercial modular plugins comes from **four specific editor/runtime layers**:

1. **Patch Canvas Component Mounting (`src/editor/`):**
   - `NodeCanvasComponent::paint()` (`src/editor/NodeCanvasComponent.cpp`) delegates inline visuals to `InlineNodePainter::paintInlineWidget()` (`src/editor/InlineNodeEditors.cpp`), which paints static/telemetry graphics onto `layout.inlineEditorBounds` rather than hosting live child `juce::Component` views inside expanded node cards.
   - `classifyInlineNode()` (`src/editor/InlineNodeEditors.cpp`) does **not** handle `datit.vm` or `host.vst3`. As a result, Datit editing is isolated in the separate `DatitIdeComponentV2` / `DatitVisualGraphView` tabs, and `host.vst3` nodes lack inline GUI thumbnails or inline `Select Plugin` / `Open Editor` controls.
2. **Template-Boxed Perform Layouts (`src/model/DefaultPatches6E_*.cpp` + `src/runtime/HardwareSkinRenderer.cpp`):**
   - Most showcases are assembled via `ShowcasePanelBuilder`, forcing every instrument/FX into the same skeleton: a `40px` chrome bar (`Preset + Dice + S1..S4 Morph`), 2–3 outlined `SectionPlate` boxes, uniform glowing-arc `paintSkinnedKnob()` dials, spectrum/scope boxes, and a bottom piano strip.
   - Commercial flagship plugins are **art-directed compositions** rather than filled templates: full-bleed uninterrupted shaders with floating hairline sliders (`PLUJA`), zero-box gradient worlds with floating 3D matte knobs (`aurora`), sharp `0px`-radius pixel-art consoles (`PIXEL RAID`), or high-contrast light/dark split workstations with domain-specific grids (`MNodes Radio`).
3. **CPU Fallback Graphics vs. Full-Viewport GPU Shaders (`src/runtime/SceneGpuRenderer.cpp` & `HardwareSkinWidgets.cpp`):**
   - `HardwareSkinWidgets::paintShaderOrbWidget()` draws circular spheres filled with a loop of `42` `g.fillEllipse(...)` dots inside a `SectionPlate`.
   - `SceneGpuRenderer::paintSoftwareShaderBackdrop()` draws radial blur ellipses, `2px` star circles, and 40-segment `juce::Path` waves when software-painted.
   - Full-bleed GLSL shaders (`SceneGpuRenderer::renderPresetShader()`) already exist in OpenGL mode, but UI chrome and `SectionPlate` boxes cover them up instead of letting custom shaders own `100%` of the viewport behind clean transparent controls.
4. **Typography & Control Primitive Variety:**
   - `HardwareSkinRenderer` relies on OS-resolved `"Inter"` / default `juce::FontOptions(...)` without bundled embedded typefaces (`juce::Typeface::createSystemTypefaceFor`), and lacks native widget painters for segmented pixel sliders, 3D shaded ceramic knobs, minimal hairline sliders, chord-selector strips, and theme-matched keyboards.

---

## 2. Part A — Patch Canvas Upgrades (Zero Audio-Thread Impact)

> **Layer Scope:** Strictly `src/editor/` + sandbox IPC (`src/nodes/Vst3HostNode` / sandbox bridge). Zero changes to `src/core/` or audio callbacks.

### A1. Live Split-Pane `datit.vm` Node on the Patch Canvas (Like `Nucli`)

Plugit already has every required sub-engine implemented separately:
- DSP engine: `DatitVmNode` (`src/nodes/DatitVmNode.cpp`) with dynamic `activePorts_` and `exposedParams_`.
- Code editor: `DatitIdeComponentV2` (`src/editor/DatitIdeComponentV2.cpp`).
- AST-to-node visualizer: `DatitVisualGraphView` (`src/editor/DatitVisualGraphView.cpp`), which already converts Datit AST nodes into interactive visual blocks (`previewDoc_`).

**Implementation Steps:**
1. **Camera-Synced Child Component Pool in `NodeCanvasComponent`:**
   - Add an `InlineComponentSlot` registry inside `NodeCanvasComponent` mapping `nodeId -> std::unique_ptr<juce::Component>`.
   - On canvas pan, zoom, or node drag (`updateNodeLayouts()`), map `layout.inlineEditorBounds` from world space to screen space via `worldToScreen()` and call `comp->setBounds(...)` + `setVisible(zoom_ >= 0.45f)`.
   - When zoomed below `45%`, hide the live child component and paint a lightweight cached LOD wireframe/waveform preview so zooming out over large graphs remains 60fps.
2. **Create `InlineDatitNodeView` (`src/editor/InlineDatitNodeView.h/.cpp`):**
   - **Expand/Collapse Toggle:** Add a `"Live Split"` toggle button in the `datit.vm` node header. Collapsed = standard compact node (`~220x120`); Expanded = studio card (`~640x320`, resizable via corner grip).
   - **Top Strip (`36px`):** Real-time audio/CV oscilloscope waveform from `node.processor->readScopePreview()`.
   - **Toolbar (`24px`):** `New`, `Run / Compile`, `Save`, `Examples`, `Pop Out to Datit Tab`.
   - **Left Pane (`50%` width):** Compact `juce::CodeEditorComponent` with Datit syntax tokenizer (`param`, `delay`, `history`, `phasor`, `lowpass`, `out1/out2`), bound directly to the `NodeModel`'s source text (with debounced Undo transactions).
   - **Right Pane (`50%` width):** Embedded instance of `DatitVisualGraphView` synchronized on every successful parse/compile, allowing either code edits or micro-node edits without leaving the Patch Canvas.
3. **Sync with Standalone `Datit IDE` Tab:**
   - Both `InlineDatitNodeView` and `DatitIdeComponentV2` read/write the same `NodeModel` source string and trigger the same `PatchDocument` recompile notification, keeping them permanently in sync.

---

### A2. MNodes-Style `host.vst3` Cards, Thumbnails & Parameter Pins

Plugit already renders `ui.widget_knob` directly on the canvas (`InlineNodeEditors.cpp:479-498`), renders hybrid CV/Data split pins (`NodeCanvasComponent.cpp:871-880`), and exposes VST3 parameters via `Vst3HostNode::rebuildDynamicPortsAndParams()` (`src/nodes/Vst3HostNode.cpp`).

**Implementation Steps:**
1. **Out-of-Process VST3 GUI Thumbnail Capture (Sandbox Worker -> Host):**
   - Extend the out-of-process VST3 sandbox IPC protocol with a `CaptureEditorThumbnail` request/response (throttled: triggered once on plugin load, after `Open Editor` closes, or at `~2 Hz` only while the plugin editor window is open).
   - Worker opens/captures an offscreen or active `IPlugView` snapshot, downscales to `~320x200` RGBA or PNG bytes, and passes it back to `Vst3HostNode` / `NodeModel` cache.
2. **Inline `host.vst3` Painting & Hitboxes (`InlineNodeEditors.cpp` + `CanvasInteractions.cpp`):**
   - Add `InlineNodeKind::Vst3PluginCard` in `classifyInlineNode()` for `"host.vst3"`.
   - Inside `inlineEditorBounds`, draw:
     - Top inner label with loaded plugin display name (`pluginDisplayName_`).
     - Rounded thumbnail frame displaying the cached GUI snapshot (or sleek plugin badge + vendor when headless/unloaded).
     - Two clean bottom inline buttons: **`Select Plugin`** (opens `Vst3Browser` / swap picker) and **`Open Editor`** (triggers the sandboxed editor command already wired to menu item `49` in `CanvasInteractions.cpp`).
3. **Pinned Top Parameter Exposure:**
   - Allow pinning any subset of `Vst3HostNode`'s dynamic parameters (`kMaxExposedParams`) as **Top-Row Modulator Pins** on the card (rendering the parameter name cleanly on both left input and optional pass-through output pins), instead of listing 30+ ports vertically down the card.
4. **Canvas Chrome Polish (`NodeCanvasComponent`):**
   - Replace bright saturated card outlines on unselected nodes with muted `1px` `rgba(255,255,255,0.10)` borders (`#14191e` card fill, subtle outer drop shadow).
   - Add generous horizontal padding (`14–18px`) between port labels and inline widgets.
   - Surface the grid/snap/zoom pill dock cleanly centered at the bottom edge.

---

## 3. Part B — Boutique Perform & Exported UI Architecture

> **Layer Scope:** `src/model/SceneModel.*`, `src/runtime/HardwareSkinRenderer.*`, `src/runtime/SceneGpuRenderer.*`, `src/runtime/ScenePerformComponent.*`, and showcase factories in `src/model/`. Preserves the strict rule that `src/runtime/` never depends on `src/editor/` or `src/export/`.

### Phase 1: Bundled Typography & Design System Tokens
- **Bundle 4–5 Curated Typefaces via CMake `juce_add_binary_data` (`BinaryData` -> `juce::Typeface::createSystemTypefaceFor`):**
  1. `PlugitSans` (Regular/Medium/Bold — geometric UI sans, e.g., Inter / Geist / Plus Jakarta) for modern instruments & workstations.
  2. `PlugitDisplayLight` (Light 300 — clean wide-tracked sans) for atmospheric titles (`a u r o r a`, `P L U J A`).
  3. `PlugitMono` (JetBrains Mono / Space Mono) for numeric values, `dB`/`Hz`/`ms` readouts, and `Nucli` code.
  4. `PlugitPixel` (crisp pixel bitmap TTF, hinted at integer sizes) for `PIXEL RAID`-style retro interfaces.
- **Strict Typographic Discipline in `HardwareSkinRenderer`:**
  - Use explicit `FontOptions` with `withKerningFactor()` / letter tracking (`0.08em–0.18em` on uppercase labels and brand headers) and tabular figures for animated parameter values so numbers never jitter when turning knobs.
  - Eliminate arbitrary raw `g.setFont(10.0f)` calls that bypass the active `SceneModel::fontName`.

### Phase 2: Frameless Art-Directed Layouts (Decouple from Mandatory `ShowcasePanelBuilder` Chrome)
Extend `SceneModel` (`src/model/SceneModel.h`) with declarative art-direction tokens:
- `layoutStyle`: `"boxed_rack"` | `"frameless_shader"` | `"pixel_flat"` | `"split_cockpit"`
- `chromeConfig`:
  - `showSectionPlates` (`bool`) — `false` lets widgets float directly over the full-bleed background/shader (`aurora`, `PLUJA`).
  - `borderRadiusPx` (`float`) — `0.0f` for crisp 8-bit retro (`PIXEL RAID`), `12.0f–999.0f` for pill/glass UIs (`aurora`).
  - `headerStyle`: `"studio_full"` | `"minimal_pill"` | `"none"` — allows `< ★ Preset > Save` without forcing `Dice` or `S1..S4 Morph` strips onto instruments that don't need them.
  - `dockBackdropAlpha` & `dockPosition` — supports a semi-transparent bottom/side dock over a full-bleed shader (`PLUJA` bottom bar, `MNodes Radio` bright left sidebar contrasting a deep navy cockpit).
- **Stroke & Contrast Rule:** Stop putting colored (`cyan`/`orange`) `1.2px` outlines around every container. Use `1px` neutral borders at `8%–14%` white/black opacity, reserving accent color strictly for **active audio state, active slider fill, and focal highlights**.

### Phase 3: Expand Native `WidgetStyle` Primitives (`HardwareSkinRenderer` + `ScenePerformComponent`)
Move beyond one rotary dial silhouette (`paintSkinnedKnob`) by implementing skin-native control styles:
1. **`Knob3DCeramic` (`aurora` style):**
   - Soft multi-step ambient drop shadow beneath cap (`0% -> 18%` black radial falloff), subtle directional radial sheen across a matte sphere cap, thin outer progress ring (`1.5px`), and a crisp dark recessed pointer line.
2. **`SegmentedBarSlider` (`PIXEL RAID` style):**
   - Sharp `0px`-radius `1px` outline box filled bottom-up with discrete `2px`-tall horizontal bars separated by `1px` gaps; bottom readout in `PlugitPixel` (`75%`, `180MS`, `10000HZ`).
3. **`HairlineSlider` (`PLUJA` style):**
   - Thin `2px` horizontal track (`rgba(255,255,255,0.18)`), bright accent fill to thumb, crisp circular glowing thumb (`10–12px`), label left-aligned above track, numeric readout right-aligned above track.
4. **`ChordStrip` & `StepLaneGrid` (`MNodes Radio` style):**
   - Interactive horizontal chord-pill array (`Cmaj9`, `Am9`, `Fmaj9`, etc.) + multi-lane clickable step sequencer rows with velocity/probability pill cells and active playhead sweep — rendered directly inside `ScenePerformComponent` without needing clunky external node editors.
5. **`ThemeMatchedKeyboard`:**
   - Support variants: `Standard`, `FrostedTranslucent` (pastels highlighting scale notes as in `aurora`), `PixelFlat` (0px corners, hot-accent pressed key as in `PIXEL RAID`), and `MiniScaleBar` (compact 1-octave indicator in header as in `PLUJA`).

### Phase 4: True Full-Viewport GPU Shaders (`SceneGpuRenderer`)
- When `gpuShaderEnabled` is true and OpenGL is active, let `SceneGpuRenderer::renderPresetShader()` cover **100% of `ScenePerformComponent` bounds** behind all transparent controls, instead of clipping shaders inside small circular orbs or `SectionPlate` boxes.
- Upgrade flagship preset GLSL shaders to multi-pass / high-math procedural art:
  - **Caustic Water / Ripple Heightfield (`PLUJA`):** Interactive drop spawn uniforms (`u_dropEvents[]`, `u_xy`, `u_rms`) driving concentric damped wave normals + subtle specular refractions across dark teal water.
  - **Domain-Warped Silk Ribbons (`aurora`):** Layered additive smoothstep SDF curves warped by FBM noise and audio spectrum bands (`u_spectrum[32]`), composited over a clean gradient.
- Pass `devicePixelRatio` / HiDPI framebuffer scaling properly into `OpenGLContext` (`glContext_.getRenderingScale()`) so shaders, vector UI overlays (`overlayTex_`), and text composite at full native Retina/4K sharpness with zero scaling blur.
- Deprecate primitive fallback loops like the 42-dot loop in `HardwareSkinWidgets::paintShaderOrbWidget()`.

### Phase 5 (Optional Alternative / Multiplier): WebView2 (`juce::WebBrowserComponent`) UI Target
If desired long-term alongside Native JUCE:
- JUCE 8 includes native `juce::WebBrowserComponent` with bidirectional parameter relays (`WebSliderRelay`, `WebToggleButtonRelay`, `WebComboBoxRelay`).
- Enabling an optional HTML/CSS/Canvas/WebGL UI bundle inside `ScenePerformComponent` gives designers Tailwind/CSS typography, SVG filters, backdrop-blur glassmorphism, and WebGL2 shaders out of the box—while keeping Plugit's **Native JUCE + GLSL** path as the default zero-dependency lightweight export target.

---

## 4. Critical Question: *"If I DON'T add these upgrades, can I still reach that level of plugins if I code from scratch?"*

The honest answer depends on **where** you are coding from scratch:

### Scenario A: Coding from scratch *inside* Plugit Studio (writing GLSL + QuickJS + Datit inside a `.plugit` patch, **without** modifying Plugit's C++ source)

#### What You **CAN** Already Achieve Today:
1. **The DSP quality (100% possible):** Using `datit.vm` + built-in DSP nodes, you can write Serum-class wavetable synths, physical models, granular processors, or generative sequencers (`MNodes Radio` engine) from scratch with zero limits on sound quality.
2. **Full-viewport GPU shader art (mostly possible):** `SceneGpuRenderer` (`src/runtime/SceneGpuRenderer.cpp:361-420`) already compiles custom GLSL fragment shaders (`customFragmentShader` / `scene.shader_code`) with uniforms `u_resolution`, `u_time`, `u_rms`, `u_peak`, `u_accent`, `u_xy`, and `u_spectrum[32]`, and composites the UI overlay on top. So you *can* code `aurora`-grade ribbons or `PLUJA`-grade water ripples in GLSL today.
3. **Custom interactive 2D surfaces inside a `LiveSceneView` (`scene.script` in QuickJS):** `ScriptCanvasRenderer` (`src/runtime/ScriptCanvasRenderer.cpp`) already supports retained-mode `Rect`, `Circle`, `Triangle`, `Star`, `Ngon`, `Polyline`, `Text`, `Image` (PNG files loaded from disk), `Tilemap`, and `View3D`, plus pointer zones (`LiveSceneZones`) feeding values back to the DSP graph. So inside a large `LiveSceneView`, you *could* hand-code custom hit-testing, custom PNG knob/slider sprite sheets, segmented bars, or chord pads in JavaScript.

#### What Is **HARD-BLOCKED** (Not Possible From Inside a `.plugit` Patch Alone, Even Coding From Scratch):
1. **No Custom Embedded Fonts:** `ScriptCanvasRenderer` (`src/runtime/ScriptCanvasRenderer.cpp:342-345`) and `HardwareSkinRenderer` (`src/runtime/HardwareSkinRenderer.cpp:195`) only accept system font names resolved by the OS—there is **no script or schema API to load a `.ttf`/`.otf` pixel font or geometric display font** from bytes/bundle. Without C++ changes, you cannot get authentic `PIXEL RAID` bitmap typography unless you pre-render text as PNG `Image` sprites.
2. **Forced Perform Chrome & Native Widget Limitations:** `HardwareSkinRenderer::paintPanelHeaderAndChrome()` and `ScenePerformComponent` own the top bar chrome, `SectionPlate` boxes, `paintSkinnedKnob()`, and `LevelMeter`. A patch script cannot replace `paintSkinnedKnob()`'s look across standard bound knobs, nor turn off native header chrome cleanly to create `aurora`'s frameless top bar.
3. **Missing High-Definition 2D Vector Primitives in `scene.script`:** `ScriptCanvasRenderer` draws `Polyline` with a hardcoded `2.2f` stroke (`ScriptCanvasRenderer.cpp:339`), has no script API for multi-stop linear/radial gradients, soft blurred drop shadows, clipping paths on arbitrary polygons, or HiDPI vector subpixel text tracking.
4. **Patch Canvas Features (`Nucli` inside `datit.vm` & `host.vst3` thumbnails):** Impossible from user scripts or patches—`NodeCanvasComponent` and the VST3 sandbox bridge are strictly compiled C++ studio editor internals.

**Bottom line for Scenario A:** *You can match the **audio/DSP** and **GLSL background shader** quality today from scratch, and fake about 60–70% of a bespoke UI inside a full-canvas `scene.script` view using pre-rendered PNG sprite assets — **but you hit a hard ceiling on fonts, HiDPI vector gradients/shadows, native knob/slider polish, frameless window chrome, and inline `Nucli`/`VST3` canvas nodes** without modifying Plugit's C++ runtime/editor.*

---

### Scenario B: Coding from scratch in **C++20 / JUCE** (either upgrading Plugit's own `src/runtime/` & `src/editor/`, OR modifying the CMake/C++ plugin project generated by `src/export/`)

**Yes — 100% possible with ZERO ceiling.**
- Look at `ManifestCodegen.cpp` (`src/export/ManifestCodegen.cpp:175-245`): Plugit's Direct Export literally generates a real **CMake + JUCE C++20 plugin project** (`createPluginFilter()`, `PlugitExportedProcessor`, `ExportManifest.h`).
- MNodes itself is built on the exact same technology stack (C++ + JUCE + OpenGL/custom vector rendering). Once you touch C++ (`juce::Graphics`, `juce::Typeface`, `juce::OpenGLShaderProgram`, or JUCE 8 `juce::WebBrowserComponent`), there is no engine limitation left anywhere in Plugit—every single visual detail in `PIXEL RAID`, `aurora`, `PLUJA`, `MNodes Radio`, and `Nucli` is directly achievable.
