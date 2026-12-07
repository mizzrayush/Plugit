# 03 — Deterministic Data Schemas (`.plugit` JSON v1)

Every subsystem in Plugit—Undo/Redo commands, DAW state save/restore, Direct Export, The LAB procedural generator, AI Prompt-to-Patch, and Community Hub—operates on **one single canonical, deterministic JSON schema** (`schemaVersion: 1`).

---

## 1. Schema Design Rules

1. **Deterministic Key Ordering & Stable IDs:**
   - All nodes, cables, subgraphs, widgets, and parameters use stable unsigned 64-bit integer IDs (`uint64_t`) or UUID strings—never vector array indices.
   - Serialization outputs canonical sorted arrays by ID so git diffs, checksums, and Undo/Redo snapshots remain deterministic.
2. **Forward-Compatible Schema Versioning:**
   - Root object always includes `"schemaVersion": 1`.
   - `PatchMigrator` upgrades `schemaVersion < kCurrentSchemaVersion` sequentially (`v1 -> v2 -> ...`) on load, never breaking older user patches.
3. **Relative / Bundled Assets:**
   - Wavetables, samples, and custom fonts/images store both a portable asset key (`assetId`) and relative path; during Direct Export, assets are packed directly into `EmbeddedPatchData`.

---

## 2. Canonical `.plugit` Document Structure

```json
{
  "schemaVersion": 1,
  "meta": {
    "patchId": "7f3b9c12-4a11-4f88-9a22-1029384756ab",
    "name": "Glass Pluck Synth",
    "author": "Ayush",
    "category": "Synth",
    "tags": ["poly", "pluck", "fm"],
    "pluginRole": "instrument",
    "createdUtc": "2026-11-27T06:00:00Z"
  },
  "exportConfig": {
    "pluginName": "GlassPluck",
    "companyName": "PlugitLabs",
    "bundleId": "com.plugitlabs.glasspluck",
    "manufacturerCode": "Plgt",
    "pluginCode": "Glpk",
    "version": "1.0.0",
    "isSynth": true,
    "needsMidiInput": true,
    "needsMidiOutput": false,
    "isMidiEffect": false
  },
  "graph": {
    "masterAudioOutNodeId": 10,
    "nodes": [
      {
        "id": 1,
        "typeId": "core.midi_in",
        "label": "MIDI In",
        "pos": { "x": 80.0, "y": 140.0 },
        "params": {},
        "state": {}
      },
      {
        "id": 2,
        "typeId": "core.poly_container",
        "label": "Poly Voice",
        "pos": { "x": 320.0, "y": 140.0 },
        "params": { "voices": 16, "stealMode": 0 },
        "subgraph": {
          "nodes": [
            {
              "id": 201,
              "typeId": "osc.basic",
              "label": "Main Osc",
              "pos": { "x": 160.0, "y": 120.0 },
              "params": { "waveform": 1, "detuneCents": 0.0, "level": 0.8 },
              "state": {}
            }
          ],
          "cables": []
        }
      },
      {
        "id": 10,
        "typeId": "core.audio_out",
        "label": "Master Out",
        "pos": { "x": 720.0, "y": 140.0 },
        "params": { "gain": 0.85 },
        "state": {}
      }
    ],
    "cables": [
      {
        "id": 1001,
        "signalType": "Midi",
        "srcNodeId": 1,
        "srcPort": 0,
        "dstNodeId": 2,
        "dstPort": 0
      },
      {
        "id": 1002,
        "signalType": "Audio",
        "srcNodeId": 2,
        "srcPort": 0,
        "dstNodeId": 10,
        "dstPort": 0
      }
    ]
  },
  "scene": {
    "width": 900,
    "height": 540,
    "background": {
      "color": "#12151C",
      "shaderLayerId": null
    },
    "widgets": [
      {
        "id": 5001,
        "kind": "RotaryKnob",
        "label": "Cutoff",
        "bounds": { "x": 120, "y": 160, "w": 84, "h": 100 },
        "style": { "accentColor": "#38BDF8" },
        "binding": {
          "targetNodeId": 202,
          "targetParamName": "cutoffHz",
          "exposedParamId": "cutoff",
          "dawSlotIndex": 0,
          "min": 20.0,
          "max": 20000.0,
          "defaultValue": 1800.0,
          "skew": 0.35,
          "unit": "Hz"
        }
      }
    ],
    "shaders": []
  },
  "datitPrograms": {},
  "assets": {}
}
```

---

## 3. Section Contracts

### A. `graph.nodes[]`
| Field | Type | Description |
|---|---|---|
| `id` | `uint64` | Globally unique within patch (allocated monotonically by `PatchDocument`) |
| `typeId` | `string` | Namespaced factory identifier (e.g. `osc.basic`, `flt.svf`, `datit.vm`) |
| `params` | `object` | Keyed by canonical parameter name (NOT brittle numeric indices in JSON) |
| `state` | `object` | Optional custom node state (e.g. sequencer steps, wavetable asset ref) |
| `subgraph` | `object?` | Present on `core.poly_container` or `core.macro_group` |

### B. `graph.cables[]`
- `srcPort` / `dstPort` refer to port indices defined by `NodeProcessor::getPorts()` (or canonical port names resolved via `PortDescriptor` on load for future-proof reordering).
- `signalType` must match both endpoints (`Audio`, `CV`, `Midi`, `Data`) — validated by `PatchValidator` on load.

### C. `scene.widgets[]` & Parameter Binding
- **`dawSlotIndex`** (`0..127` or `-1` if unmapped): Used in **Studio Mode** to bind the widget to `Param_001..Param_128`.
- **`exposedParamId` + `label` + `min/max/skew/unit`**: Used in **Direct Export Mode** to generate exact DAW automation parameters in `ExportManifest.h`.

### D. `datitPrograms{}`
Keyed by `datitProgramId` (referenced from `datit.vm` node `state.programId`):
- `source` (text), `astVersion` (int), `astJson` (deterministic AST tree for bidirectional node sync), and `bytecodeHash` (integrity check).

### E. Undo/Redo Transaction Model
- Every user edit constructs a `PatchCommand` storing minimal forward/reverse JSON deltas (or node/cable patch ops) applied on the Message Thread, guaranteeing 100% parity between in-memory editing, Undo/Redo, and `.plugit` file save/load.
- Compound operations (e.g., `Copy/Paste with Front Panel Widgets`, `Apply .pluglook`, `The Lab Generate`, `Group Selected Layers`) wrap all graph + scene mutations inside a **single atomic Undo transaction** (`PatchDocument::undoTo(index)`).

---

## 4. Phase 5–6 Extended Schema Contracts (`schemaVersion: 2` Forward-Compatible)

> All `schemaVersion: 1` fields remain 100% supported; `PatchMigrator` upgrades `v1 -> v2` transparently on load with safe defaults for omitted keys.

### A. Extended `graph.nodes[]` UI & State Persistence (`Phase 5.1–5.18`)
```json
{
  "id": 42,
  "typeId": "flt.svf",
  "label": "Main Filter",
  "pos": { "x": 420.0, "y": 160.0 },
  "size": { "w": 240.0, "h": 190.0 },
  "viewMode": "ui_only",
  "hiddenUnconnected": true,
  "explicitVisiblePins": ["cutoffHz", "resonance"],
  "lockedParams": ["mode"],
  "defaultPreset": "Warm 24dB Ladder",
  "params": { "mode": 0, "cutoffHz": 1200.0, "resonance": 0.71 },
  "state": {
    "vst3PluginId": null,
    "vst3ChunkBase64": null,
    "assetPath": null,
    "assetId": null
  }
}
```
- **`viewMode`**: `"params"` | `"ui_only"` | `"compact"` (saved per node, undoable via `SetNodeViewModeCommand`).
- **`hiddenUnconnected` (`H` key)**: When `true`, unconnected parameter rows & pins are omitted on canvas while showing a `...` header indicator; dragging a compatible wire drops straight into `explicitVisiblePins[]`.
- **`lockedParams[]`**: Parameter keys excluded from Node/Patch Randomize, `The Lab` mutation, and `States` snapshots.

### B. Front Panel Surface, Hierarchical Layers, Jacks & `States` (`Phase 5.19–5.33`)
```json
{
  "scene": {
    "width": 900,
    "height": 360,
    "panelLocked": false,
    "gridEnabled": true,
    "snapEnabled": true,
    "gridSizePx": 16,
    "gridInFront": false,
    "cableAlpha": 0.35,
    "skinPreset": "ObsidianCyan",
    "background": {
      "color": "#0A1018",
      "imageAssetId": null,
      "imageFitMode": "fill",
      "shaderPresetId": "obsidian_grid"
    },
    "layers": [
      {
        "layerId": "grp_filter",
        "name": "Filter Section",
        "isGroup": true,
        "parentId": null,
        "visible": true,
        "locked": false,
        "bounds": { "x": 40, "y": 40, "w": 280, "h": 240 },
        "childIds": ["w_cutoff", "w_res", "jack_fm_in"]
      }
    ],
    "panelJacks": [
      {
        "jackNodeId": 301,
        "direction": "in",
        "signalType": "CV",
        "pos": { "x": 68, "y": 240 },
        "label": "FM"
      }
    ],
    "states": [
      {
        "index": 0,
        "name": "Lead Bright",
        "widgetValues": { "5001": 0.82, "5002": 0.45 },
        "layerVisibility": { "grp_filter": true, "grp_arp": false }
      }
    ]
  }
}
```
- **`layers[]`**: Stores Z-order & parent-child Group containment for the Figma-style Layers Palette (`Ctrl+G` grouping, `F2` rename, `Ctrl+L` lock cascade, proportional resize matrix on children).
- **`states[]`**: Captured by `ui.widget_states` (`<= 32` slots) storing both control normalized values AND Layer Eye visibility toggles, interpolated smoothly by `ui.widget_state_morpher`.

### C. Node-Based 2D/3D Scene Graph, `Zones[32]`, `Surface` AST & Jolt Physics (`Phase 5.76–5.125`)
- **`sceneNodes[]`** (embedded inside `.plugit` graph when `scene.root` or `scene3d.*` nodes exist):
  - `zones[0..31]`: `{ "id": "z1", "name": "FilterPad", "shape": "rect|circle", "rect": [0.1, 0.2, 0.3, 0.3], "mode": "drag|toggle|momentary|wheel", "value": 0.5 }`
  - `multipassShaders[]`: Stores `#pass A`, `#pass B`, and `#pass Image` GLSL blocks alongside `textureRefs[]` (`Image 1`, `Image 2`) and custom `.ttf/.otf` font `assetId`s packed into `EmbeddedPatchData`.
  - `surfaceCompiledProgram`: Deterministic GPU instruction table (`<= 32` instructions, `<= 4` image sampler bindings) serialized for instant warm boot without recompiling the Surface node graph.
  - `physicsConfig`: `{ "fixedHz": 60, "tempoSync": false, "gravity": [0.0, -9.81, 0.0], "speed": 1.0 }`.
  - `world2d` / `world3d`: ASCII tile `map[]` rows + `heights[]` rows + `spriteFrames[]` (`16x16` / `32x32` palette-indexed pixel arrays).
  - `saveSlots`: User runtime progression saved sidecar (`<PatchData>/saves/slot_01..99.json`, keeping game/machine state independent of static preset).

### D. Companion File Formats (`Phase 5.13`, `5.17`, `5.34–5.35`, `6B`, `6D`)
| Extension / File | Purpose | Structure Summary |
|---|---|---|
| **`.plugit`** | Full Studio Patch & Scene | Canonical JSON `schemaVersion: 1|2` + embedded Datit source + relative asset IDs |
| **`.plugmod`** | Reusable Poly/Parallel/Macro Module | Encapsulated `subgraph` + exposed I/O contract + embedded Module Front Panel layout + `semver` |
| **`.plugmprst`** | Module Preset | Parameter + `state` override delta targeting a specific `.plugmod` ID & version |
| **`.plugpreset`** | Single-Node Preset | Node `typeId`, parameter map, `state`, `isFavorite`, `isDefault` (`<UserData>/NodePresets/<typeId>/`) |
| **`.pluglook`** | Front Panel Look Bundle | Color tokens, background shader/image, widget geometry presets, shadows, font settings (applied cleanly in 1 Undo step) |
| **`ShaderCache/v1`** | Disk OpenGL Program Cache | Binary folder `<AppData>/Plugit/ShaderCache/v1/<sha256_src>_<vendor>.bin` + `manifest.json` |
| **`Assist/style.md`** | AI Assist Design Theme | YAML frontmatter (`background`, `plates`, `text`, `light`, `knobs`, `font`, `look: software|vector|hardware`) + `<= 6000` chars plain-English styling & DSP rules, paired with `<= 4` PNG/JPG files in `Assist/references/` |

---

## 5. Priority 1 & 2 Extended Graph, Cable, Jack, Rack & Version Schemas (`schemaVersion: 2`)

### A. `graph.cables[]` Joints, Branching Rings & `graph.cableTies[]`
```json
{
  "cables": [
    {
      "id": 1004,
      "signalType": "CV",
      "srcNodeId": 12,
      "srcPort": 0,
      "dstNodeId": 18,
      "dstPort": 1,
      "joints": [
        { "jointId": 9001, "x": 310.0, "y": 210.0, "isBranchRing": true }
      ]
    }
  ],
  "cableTies": [
    {
      "tieId": 9501,
      "orientation": "vertical",
      "pos": { "x": 460.0, "y": 220.0 },
      "orderedCableIds": [1004, 1005, 1006]
    }
  ]
}
```

### B. Extended `panelJacks[]`, Knob Modulation & `RackCanvas` State
```json
{
  "panelJacks": [
    {
      "jackNodeId": 301,
      "direction": "in",
      "type": "CV",
      "multipleCables": false,
      "normalledCv": true,
      "stereoPairGroup": "main_in",
      "stereoChannel": "L",
      "cableAlpha": 1.0,
      "connectionAlpha": 1.0,
      "pos": { "x": 68, "y": 240 }
    }
  ],
  "rackCanvases": [
    {
      "rackNodeId": 400,
      "gridPx": 10,
      "addInPerform": true,
      "moveInPerform": true,
      "removeInPerform": true,
      "cableAlpha": 1.0,
      "zoom": 1.0,
      "scroll": { "x": 0.0, "y": 0.0 },
      "background": { "mode": "solid|linear|radial", "color": "#060909", "imageAssetId": null, "imageFit": "fill" },
      "placedModules": [
        { "instanceId": 4001, "modId": "plugmod.vco_dual", "gridPos": { "x": 20, "y": 20 }, "params": {} }
      ],
      "dependencies": [{ "name": "Dual VCO", "author": "Plugit", "pack": "Core Rack" }]
    }
  ]
}
```
- **Knob / Slider Modulation Metadata:** Controls expose `"modulationDisplay": true`, `"relativeDepth": true`, `"rangeWhileMoving": true`, `"depthAmount": 0.65`.
- **DAW Export Order (`exportConfig.dawExportOrder[]`):** Replaces Studio-as-VST3 `128-slot` lock (`ADR-005`) with ordered exported parameter descriptors (`XY Pad` emits consecutive `{ label + " X", label + " Y" }` entries).

### C. Portable Archives, Versioning & Git Metadata
| Archive / Metadata | Layout & Retention Rules |
|---|---|
| **`.plugprt` / `.plugprtz`** | Single patch vs. zip-collected portable project bundling `.wav`, images, filmstrips, wavetables, `.scl`, patterns, `.gltf`/`.obj`, `.ttf`/`.otf`, plus user `Rack Modules` (`Collect All & Export` packs last-saved state cleanly) |
| **`.plugmodpack`** | `_pack.json` (`name`, `author`, `description`, `version`), optional `_cover.png`, `{Category}/{Name}.plugmod`, `{Name}.png`, `{Name}_files/` |
| **`Library/Versions/<slug>/`** | Last **50 auto-saves** + **unlimited named bookmark versions** (`< 256 MB` size guard for Looper/Sampler data). `Connect to Git` generates `.gitignore` (omits thumbnail) and flips `readableProjectFiles: true` |
| **`plugit_studio_prefs.json`** | Stores Standalone `audioDeviceType` (`ASIO|WASAPI|DirectSound|CoreAudio`), sampleRate/bufferSize/8ch masks, `showStartScreen`, `startWithTemplate`, `openIn` (`perform|create`), custom `codeEditorPath`, `shortcuts{}` custom keymap, `22` theme hex colours, and `recentProjects[<=200]` |
