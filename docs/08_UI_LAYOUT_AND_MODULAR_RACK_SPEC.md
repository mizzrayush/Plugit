# 08 — Calculated Zero-Overlap UI, Local Start Screen, Wiring/Jacks & Modular Rack Spec

This specification codifies Plugit's **`ADR-005` Standalone-Only Workstation UI**, mathematically enforced zero-overlap responsive layout engine, 100% local Start Screen, complete wiring/cable/tie/jack rules, Subgraph/Module/Rack Canvas workflows, Version Control + Git integration, Performance diagnostics, and complete keyboard shortcut matrix.

---

## 1. Standalone Application Architecture & Audio/MIDI Setup (`ADR-005`)

> **`PlugitStudio` builds and ships EXCLUSIVELY as a Windows Standalone Desktop Application (`PlugitStudio.exe`).** Plugit never ships `PlugitStudio` as a VST3/CLAP studio-inside-DAW wrapper — finished user instruments and FX compile natively into lean **`.vst3`**, **`.clap`** and **`.exe`** plugins via `plugit_export` ([`02_EXPORT_ARCHITECTURE.md`](02_EXPORT_ARCHITECTURE.md), [`ADR-013`](adr/ADR-013-phase7-windows-only-product-scope.md)). `AAX`, `AU`/`AUv3`/`.component` and `VST2` are out of scope.

### A. Standalone Audio & MIDI Preferences (`Settings -> Audio & MIDI`)
| Control | Specification | Notes |
|---|---|---|
| **Audio Device Type** | `ASIO` (lowest latency on Windows), `WASAPI`, `DirectSound` | Persisted in `plugit_studio_prefs.json` (`CoreAudio` is macOS-only and not built, `ADR-013`) |
| **Output / Input Device** | Selectable OS hardware devices + `[ Test ]` sine ping trigger | Supports independent `1..8` active output & input channels |
| **Sample Rate** | `44100`, `48000`, `88200`, `96000`, `176400`, `192000` Hz | Live `prepareToPlay()` propagation |
| **Buffer Size** | `32`, `64`, `128`, `256`, `441 (10ms)`, `512`, `1024`, `2048` samples | Sliced into internal `kSubBlockSize = 64` chunks |
| **Active MIDI Inputs / Out** | Per-port checkboxes + hardware MIDI Out monitor + Auto-Retry on hot-plug | Zero stuck notes on device disconnect |
| **Controllers (`Gamepad 1..4`)** | XInput + **native Windows DualShock 4 / DualSense** (USB/BT, zero middleware) | Polled only when active `Gamepad` or `Script gamepad()` node exists |

### B. Multi-Channel Sidechain Preview in Standalone (`Sidechain 1..4`)
- `core.audio_in` and `core.sidechain_in` support up to **8 channels** (4 stereo buses: `Main`, `Sidechain 1..4` via hardware inputs 3–10 OR internal test/audio player router in Standalone).
- **Export Parity:** When exported to `.vst3`/`.clap`/`.exe`, `ExportManifest.h` exposes up to **4 stereo Sidechain buses** (`Sidechain`, `Sidechain 2`, `Sidechain 3`, `Sidechain 4`) automatically if `core.sidechain_in` is present!
- **`Device Input` Toggle (`Audio In` & `Sidechain In`):** Off by default; enabling allows an `Audio In` inside any deep `Module` or `Rack Module` to read hardware/DAW audio directly without external root wiring.

---

## 2. 100% Local Start Screen ("Plugit Hub" Local Launcher)

Replaces online hubs, account logins, and remote stores with a fast, 100% offline local workspace launcher shown on startup (unless disabled via `Settings -> General -> Show Home Screen on Start`):

1. **Two Clear Entry Doors (Zero Clutter, Equal Weight):**
   - **`Perform` Door:** Launch any curated local Plugit Showcase device or saved user instrument/FX immediately in clean playable **Perform Mode** (`Enter` opens default chosen in `Settings -> General -> Open in`).
   - **`Create` Door:** Jump directly into the **Node Canvas + Inspector + Front Panel Studio** to build patches or customize exported templates.
2. **Local Curated Plugit Templates & Showcase Strip (Made Exclusively in Plugit):**
   - Bundled offline under `assets/templates/` & `assets/showcase/`:
     - **6 Quick Starter Templates:** `Poly Synth`, `Sequenced Synth`, `Stereo Effect`, `Tremolo FX`, `MIDI Effect`, `Empty Project` *(note: `Empty Project` always opens in `Create` mode since it has no Front Panel)*.
     - **Flagship Plugit Devices (`Built in Plugit`):** `Rhythm 808`, `Nacre Pearl`, `Radio Station`, `Orbits 3D Physics`, `Pendulum`, `Pluja 3D Rain`, `Solstice Synth`.
   - Clicking any card offers instant **`Open in Perform`**, **`Edit Graph`**, or **`Clone to New Project`**.
3. **Create New Project & Open Local File:**
   - **`Create New Project...`**: Template picker (`Instrument | Audio FX | MIDI Tool | 3D Scene | 2D Game | Empty`), initial plugin metadata, auto-numbered project title (`"Untitled 1"`, `"Vent 2"`).
   - **`Open Project...`** (`Ctrl/Cmd + O`) + **`Recent Projects`** grid (`<= 200` recent local paths, live PNG thumbnails, `Show in Explorer`, remove missing entry or `Locate...`).

---

## 3. Calculated Zero-Overlap & Non-Cluttered UI Layout Engine (`LayoutMetrics`)

To guarantee `PlugitStudio` and exported plugin UIs **never clip text, compress toolbars into unusable slivers, or allow widgets/badges to overlap**, every editor view computes explicit constraints via `plugit::editor::LayoutMetrics`:

```cpp
namespace plugit::editor {

struct PaneConstraints {
    int minWidthPx;
    int minHeightPx;
    int idealWidthPx;
    int priorityOrder; // Lower collapses/scrolls first when viewport narrows
};

struct StudioLayoutBudget {
    static constexpr int kWindowMinW        = 1024;
    static constexpr int kWindowMinH        = 640;
    static constexpr int kHeaderBarH        = 42;
    static constexpr int kLeftRailW         = 54;
    static constexpr int kExplorerMinW      = 264;
    static constexpr int kExplorerMaxW      = 420;
    static constexpr int kInspectorMinW     = 288;
    static constexpr int kInspectorMaxW     = 440;
    static constexpr int kCanvasMinW        = 420; // Never starved below 420px!
    static constexpr int kCanvasMinH        = 240;
    static constexpr int kFrontPanelMinH    = 190; // Includes 38px toolbar + margin
    static constexpr int kFloatingBarH      = 36;
    static constexpr int kCardMinW          = 180; // Preset/Template card minimum
    static constexpr int kCardGapPx         = 12;
    static constexpr int kNodeHeaderH       = 26;
    static constexpr int kNodePinPitchPx    = 20;
    static constexpr int kMinHitTargetPx    = 14;  // Pin & Jack hit radius >= 7px
};

} // namespace plugit::editor
```

### Enforced Zero-Overlap Layout Rules
1. **Mutual Starvation Guard on Split Panes:** When total window width shrinks below `kLeftRailW + kExplorerMinW + kCanvasMinW + kInspectorMinW`, `StudioLayoutSolver` cleanly prioritizes `NodeCanvas` (`>= 420 px`): first clamping drawers symmetrically toward their `minW`, then auto-collapsing the least-recently-used side drawer cleanly with a visible toggle pill — **zero overlapping sidebars**.
2. **Adaptive Responsive Card Grids (`Start Screen`, `Files`, `Modules`, `Preset Library`):** Card count per row calculates deterministically: `cols = std::max(1, (availWidth - kCardGapPx) / (cardTargetW + kCardGapPx))`, expanding each card evenly to absorb remainder pixels with vertical `Viewport` scrolling and clean multi-line ellipsis/tooltips — never squeezing 5 cards into cramped 80px strips!
3. **Adaptive Floating Toolbars (`Canvas` & `Front Panel`):** Enforced deterministically via `LayoutMetrics::layoutHorizontalRowWithOverflow()` (verified in `test_phase5_layout_runtime.cpp`): at narrow pane widths, low-frequency items cleanly collapse into an indexed **`...` Overflow Popover** so remaining buttons keep full hit targets and zero icon/inspector collisions (with scrollable `Viewport` on the Front Panel right Inspector)!
4. **Node Card Header Badge Priority Stack:** Node headers reserve `[Title Left | Right Badge Slot]`. Badges (`CV`, `SUB`, `...` Hidden, `11.5%` CPU, `42ms` Latency) lay out strictly right-to-left with `4 px` gaps and elide title left-of-badges cleanly (`TruncateEnd`), ensuring header badges **never overlap** node titles or `Audio/CV` pins.
5. **Pin Column & Inline Graphic Safe-Zone Separation:** In `Show UI Only` and `Compact` modes, `NodeCardLayout` computes `leftPinCols * kPinColW` and `rightPinCols * kPinColW`, locking the central inline graphic editor strictly inside `[leftMargin .. width - rightMargin]` with a minimum `64x48` safe graphic rect (`Ctrl+K` hides body cleanly before overlap can occur).
6. **HiDPI Scale Invariance (`100%..200%`) & Unit-Tested Bounds Check:** Every top-level editor window runs an automated Catch2 geometry verification pass (`test_ui_layout_no_overlap`) at `1024x640`, `1280x720`, `1920x1080`, and `2560x1440` asserting zero sibling `Rectangle<int>::intersects()` violations across toolbars, headers, side drawers, Inspector rows, and Start Screen grids!

---

## 4. Complete Wiring, Hybrid Pins, Precision Limits, Joints & Cable Ties

### A. Pin Signal Types, Exact Storage & Float32 `2^24` Precision Contract
| Signal Type | Default Hex | Wire/Pin Storage | Exact Numeric Limits & Coercion |
|---|---|---|---|
| **Audio** | `#D8B65A` (Gold) | 32-bit float (`64` spl/block) | Unclipped float; safety-clamped at `Audio Out` only |
| **CV** | `#82DCA0` (Mint Green) | 32-bit float (`64` spl/block) | Exact integers up to **`16,777,216` (`2^24`)**; amber out-of-range badge on target parameter |
| **Data** | `#5CB8FF` (Blue) | Variant (`float32`, `int32 ±2.14B`, `bool`, `string`, `event`, **`Colour`**, **`List`**) | Variable-length `string`; semantic check beyond colour highlights only compatible pins on drag |
| **MIDI** | `#FF4D6D` (Red/Rose) | Standard MIDI 1.0 (`16` ch, `0..127`, 14-bit PB) | Sample-accurate offsets `[0..63]` inside each sub-block |
| **Hybrid (Data/CV)** | Split `#5CB8FF` / `#82DCA0` | Switches dynamically per upstream source | **Data** arrives -> event-driven; **CV** arrives -> switches node to continuous `CV` badge! |
| **Object** | `#A47BFF` (Violet) | Scene drawable handle | `Scene`, `Scene 3D View`, `Scene 2D World`, `Controls`, `Shapes` |
| **Material** | `#FF9147` (Orange) | Compiled PBR Material | `Scene 3D Material` / `Material Mix` -> `Shape/Model` |
| **Surface** | `#ED78BF` (Pink) | Compiled GPU `SurfaceOp[32]` | `surface.*` -> `Material Colour/Rough/Metal/Emission Map` |

- **Float32 Exactness Rule for Math & Bit Nodes:** Scalar DSP Math nodes compute in 32-bit float (exact integers `<= 2^24 = 16,777,216`; step size becomes `2` at `2^24`, `4` at `2^25`, `512` at `2^32`). Therefore **`Integer to Bits` and `Bits to Integer` cleanly cap at 24 bits**!
- **Hybrid Precedence & Conflict Rules:**
  - If a Data cable is connected and a CV cable also feeds the pin, CV **takes priority** (suspending Data delivery without deleting the wire) until CV disconnects.
  - Note: Setting an upstream LFO depth/speed to `0` keeps it as a CV stream; user must unplug the CV wire to restore Data control.
  - Dropping CV onto Data-only input auto-offers **`CV To Data`** / **`CV To Event`** inserted cleanly between nodes; dropping Data onto CV-only inserts **`Data To CV`**.
  - **22 Customizable Appearance Tokens & Look Tools (`Settings -> Appearance`):** Full Eyedropper colour sampler (`Esc` cancels), 14-slot custom swatch strip, `Text Contrast` slider (`0..100%`), `Randomise`, `Undo/Redo`, and `.pluglook` import/export.

### B. Graph Cable Gestures, Joints, Branching & Cable Ties
- **Double-Click Cable:** Removes wire immediately (1 Undo); **Select + `Delete`** or right-click **`Delete Cable`**, **`Go to Source/Dest`**, **`New Cable from/to`**.
- **Cable Joints & Branching (`Alt`-Click / `Alt`-Drag):**
  - `Alt + Click` cable -> adds draggable **Joint** waypoint (`Alt + Click` or double-click joint removes it cleanly while keeping wire connected).
  - `Alt + Drag` from cable or existing joint -> creates a **Branching Ring** splitting exact signal to multiple targets (upstream shared segment renders thicker; removing shared segment deletes all downstream branches).
  - `Shift + Click` or marquee selects multiple joints simultaneously; pressing **`Q`** (`Straighten Cables`) aligns selected nodes/joints orthogonally while leaving Cable Ties intact!
- **Cable Ties (`Shift + Right-Drag`):**
  - Dragging a cutting line across `>= 2` cables with **`Shift + Right-Mouse`** binds them cleanly into a slim **Zip-Tie Strap** aligned horizontally or vertically (`Esc` cancels mid-drag).
  - Cables preserve deterministic slot ordering across sequential ties so braided harnesses never self-cross! Moving nodes containing both ends of a tie moves the tie automatically; `Alt + Drag` from a tie branches from the nearest wire.
- **Fast Wiring Shortcuts:** **`Ctrl/Cmd + Drag`** first output pin onto first input pin connects consecutive parallel pins cleanly using **ghost preview wires** (instant stereo L/R wiring!); holding **`Alt`** on drop fans one output cleanly across multiple clicks; **`Shift + Drag` node** onto single cable OR stereo pair splices into L/R simultaneously!

---

## 5. Front Panel Jacks, `Rack Canvas`, `Subgraphs`, `Modules`, `Versions` & `Performance`

### A. Front Panel `Jack In` / `Jack Out` Complete Specification
- **Handled ONLY at Jacks:** Mouse clicks over a sagging patch cable pass directly through to underlying Front Panel knobs/sliders/selection boxes!
- **Hover Highlight:** Faint at rest (`panel.cableAlpha * jackOut.cableAlpha`); hovering any jack turns its attached cables solid and highlights endpoints.
- **Per-Jack Controls:**
  - `Type`: `Audio | CV | MIDI | Data` (mismatched type switches unplug incompatible wires cleanly inside 1 Undo step).
  - **`Multiple Cables`** (Inspector toggle, Audio & CV `Jack In` only): stacks multiple incoming patch cables summed together; clicking multi-wired jack pops disconnect list.
  - **`Normalled CV`** (CV `Jack In` only): exposes a `Normal` pin when unplugged so internal knobs/signals work until overridden by plugging in a patch cable!
  - **`Stereo Pair`** (on adjacent `... L` / `... R` jacks): plugging `Out L -> In L` automatically plugs `Out R -> In R` (and pulling either unplugs both in 1 Undo step!).
  - **`Cable Alpha` & `Connection Alpha` (`0..100%`):** Hide cable lines (`0%`) while keeping visible sockets (`100%`), or vice versa.
  - **`Connected` Out & `Cable` Pin:** Emits boolean connection state; exposes Graph wire <-> Panel Jack hybrid cross-patching (`Wire-to-Jack` draws directly to socket without creating duplicate Module pins; Jack renders plug icon when graph-fed!).
- **Drop Wire Onto Control:** Dropping a panel patch cable onto a **Knob** (with `Modulation` enabled fed by a normalled Jack In), **Toggle**, or **Menu** highlights the control and snaps straight into its CV socket!
- **Knob/Slider Modulation Display & `Relative Depth` (`v1.1.9`):**
  - `Relative Depth`: At `100%` Depth, incoming modulation stops cleanly at the nearest endpoint (`min` or `max`) without clipping/clamping flat plateaus!
  - `Range While Moving`: Hides modulation arc/dot until active CV actually modulates the parameter.
  - **`Shift + Drag` on Knob/Slider:** Directly adjusts modulation `Amount` depth ring right on the Front Panel!

### B. `Subgraphs`, `Modules` (`.plugmod` / `.plugmodpack`), `Poly Modules` & `Rack Canvas`
- **Container Comparison:**
  - `Subgraph` (`Ctrl/Cmd+G`, `.plugsub`): Tidy encapsulation (`SUB` badge); cross-level feedback prevention; `Sub In (CV)` vs `Sub In (Data/CV)`; Inspector **`Inputs`/`Outputs` two-list drag-reorder** & double-click rename; container **`Oversample`**.
  - `Module` (`Ctrl/Cmd+Shift+G`, `.plugmod`): Encapsulated processor **with visible playable Front Panel** (`10x10` min size; `Fit Panel to Controls`; smart full-panel+BG inheritance on `Ctrl+Shift+G`; auto-grow on `Ctrl+C/V`; simultaneous global+module placement; per-module editor state; **`Show Panel` Event/Value popout w/ saved bounds + disconnected-monitor rescue**; **`Module Bypass`**; `.plugmprst` `<ModuleTitle>/` filing; `>= 2` pack rule + auto-collage `_cover.png` + `_pack.json` `version`; **`File -> Create/Install Module Pack...`**; recursive `Collect & Export Module`).
  - `Poly Module` (`Voices 1..32` + `MIDI Panic` + `Show Panel` live on container; internal `Poly Voices` outputs `Voices`, `First/Last Sound`, `Held`, `First/Last Key`, `Last Voice`): Pre-wired starter ports (`1 MIDI In, 2 Audio Out` Poly / `2 Audio In, 2 Audio Out` Parallel), live Poly <-> Parallel switching, shared Data vs per-voice Audio/CV (`Sub Send/Receive` isolation), `Copies` `-1..+1` `Spread` bar, conditional `Note Priority` (`Voices == 1`), release-tail-first -> oldest-voice stealing, `.plugmod`/`.plugmprst` persistence of `Voices` & `Note Priority`.
- **`Rack Canvas` (`mod.rack_canvas`, Complete `19`-Param Spec):**
  - Hosts **only** Modules tagged **`Rack Module`** (`All installed | Project | Missing` browser w/ `Add to Project` + `Add Pack to Project`); `19` params (`Grid`, `Visible`, `Panel Alpha`, `Background Mode/Colour/From/To/Angle/Start/End/CentreXY/Radius`, `Background Image`, `Image Fit` w/ moving/zooming **`Tile`** rails, `Image Opacity`, `Show Grid`, `Grid Colour`, `Border Width/Colour`, `Scroll Bars`, `Cable Alpha`).
  - Non-overlapping auto-placement, edge auto-scroll, mouse wheel always scrolls rack (`Shift+Wheel` horizontal), single-cable input replace in 1 Undo, external jack wires clipped at viewport, **Perform per-rack `Undo`**, `.plugprtz` unsaved-edits check, `States` value morphing + recall.

### C. Versioning, Local Git, DAW Automation / Sidechain / Latency PDC & Diagnostics
- **DAW Automation (`Expose to DAW`) & Export Parity (`ADR-005`):** Value widgets expose a node-bound `Expose to DAW` toggle (uses `Label Text` -> `Node Name` + `[slot]` collision suffix; `XY Pad` publishes 2 params; duplicated widgets start unexposed); Windows `VST3`/`CLAP` exports support **`Instrument`**, **`FX`** and MIDI-effect roles, per [`ADR-013`](adr/ADR-013-phase7-windows-only-product-scope.md) (no `AU`/`AAX`/`VST2`); `VST3`/`CLAP` Instruments set `PRODUCES_MIDI_OUT` when `MIDI Out` is present; **`GraphCompiler` Automatic Parallel-Path Latency Compensation (PDC Phase Alignment)** equalizes parallel paths cleanly alongside latency-preserving bypass.
- **`File -> Versions...` (`Keep a version at every save`, ON by default):** Saves up to last **50 auto-saves** + **unlimited named bookmark versions** per project (`<Library>/Versions/<slug>/`, capped `< 256 MB` for heavy looper/sampler patches). **`Restore`** snapshots current unsaved state first before loading selected version.
- **`Connect to Git` (`Readable project files`):** 1-click initializes `.git` in project folder, generates `.gitignore` (excluding thumbnail churn), flips `Readable project files = ON` (text-diffable Modules/Subgraphs), and commits every `Ctrl+S` with version title (`<Project>: saved` / `<Version Name>`).
- **Diagnostics (`Graph Stats` `Ctrl+Alt+T`, `Show Node CPU` `Ctrl+Alt+C`, `Show Node Latency`):**
  - Enforces **Bypass (`B`) CV Measurement Exceptions** (bypassed Envelope Follower / Meter / Pitch Detector / Compressor GR / Ring Mod output clean zeros so downstream modulated parameters rest safely!).
  - **`Show Node Latency`:** Displays per-node added samples AND cumulative `Total to here` ms tooltip (`Do NOT sum container + child CPU` warning).
  - **Hiding Graph UI (`Perform Mode`, `Compact Node` `Ctrl+K`, closing heavy scopes, minimized window GPU pause):** Drops `UI Draw Time ms` to ~`0 ms` without suspending DSP!

---

## 6. Complete Remappable Keyboard & Mouse Shortcut Reference (`Settings -> Shortcuts`)

Every command supports 1-click `[ Learn ]`, `[ × ]` clear, conflict-reassign toast notice, and `[ Reset all ]`. Plain letter keys (`B`, `F`, `H`, `Q`, arrows, `Delete`) are automatically suppressed while typing in text inputs or inside `Perform` mode:

| Category | Exact Default Bindings |
|---|---|
| **File & Perform Presets** | `Ctrl+N` New, `Ctrl+O` Open, `Ctrl+S` Save, `Ctrl+Shift+S` Save As, `Ctrl+Shift+I` Import Modules, `Ctrl+Shift+←/→` Prev/Next Preset in Perform |
| **Edit & Search** | `Ctrl+Z` Undo, `Ctrl+Y` (`Cmd+Shift+Z` Mac) Redo, `Ctrl+X/C/V/D` Cut/Copy/Paste/Duplicate, `Ctrl+A` Select All, **`Ctrl+F` Deep Find Node** (searches root + all nested Subgraphs/Modules!), `Delete/Backspace`, **`Ctrl+Shift+F` Frame Selection** |
| **Nodes & Subgraphs** | `Ctrl+R` Rename, `Ctrl+G` Group Subgraph, `Ctrl+Shift+G` Group Module, `Enter` Enter Subgraph/Module, `Esc` Exit Parent / Cancel Wire, **`B` Bypass**, **`Ctrl+K` Compact**, **`Ctrl+Shift+K` Expand**, **`Ctrl+U` Show UI Only**, **`H` Hide Unconnected**, `F` Fit View/Selection, **`Q` Straighten Cables** |
| **Align & Distribute** | `Ctrl+Alt+←/→/↑/↓` Align Edges, `Ctrl+Alt+H/V` Align Centre/Middle, `Ctrl+Shift+Alt+H/V` Distribute H/V, `Ctrl+Shift+H/V` Distribute+Align Top/Left, `Ctrl+Shift+L` Auto Layout |
| **Front Panel & Layers** | `Arrow`/`Shift+Arrow` Nudge `1px`/`10px`, **`Ctrl+Left-Click`** empty panel Toggle Panel Lock, Layers `Ctrl+G`/`Ctrl+Shift+G` Group/Ungroup, `Ctrl+L` Lock Layer, `F2` Rename Layer, `Ctrl+↑/↓` Reorder Siblings |
| **Workspace Views & Zoom** | **`Ctrl+P` Perform/Edit**, `Ctrl+Alt+E` Explorer, `Ctrl+I`/`Ctrl+Alt+I` Inspector (active/detached window), `Ctrl+Alt+P` Front Panel, **`Ctrl+Alt+M` Module Panel**, `Ctrl+Alt+W` Only Front Panel, `Ctrl+,` Settings, `Ctrl++`/`-`/`0` Zoom, `Ctrl+Alt+G` Graph Grid, `Ctrl+Shift+Alt+G` Panel Grid, `Ctrl+Alt+T` Stats, `Ctrl+Alt+C` Node CPU, `Ctrl+Shift+Alt+M` Mini Map, `Ctrl+Shift+W` Wires on Top |
