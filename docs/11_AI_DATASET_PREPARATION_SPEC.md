# 11 — Plugit AI Dataset Preparation & Fine-Tuning Specification (`model.gguf`)

> **Purpose:** Self-contained, code-verified engineering specification for preparing a high-precision synthetic + curated instruction dataset (target: **5,000+ validated examples**, `.jsonl` ChatML format) to fine-tune a small local LLM (e.g., **Qwen2.5-Coder-1.5B-Instruct** exported to **`assets/models/model.gguf`**) or benchmark BYOK cloud models for **Plugit Studio**.
>
> Any model or engineer reading only this document has **every schema, runtime contract, prompt template, shader/WebView2/Datit v2 grammar, and automated CLI validation rule** required to generate a leak-free, zero-NaN, 100%-schema-valid training corpus.

---

## 1. Exact Runtime Serving Contract (Zero Train/Serve Skew)

At inference time inside Plugit Studio (`src/editor/LocalGgufClient.cpp` + `src/model/AssistExternalJson.cpp`), Plugit talks to the local `.gguf` model with **exact Qwen / ChatML delimiters** and **`AssistEngine::buildPromptContextSlice()`**. Your training records **MUST match this byte-for-byte format**.

### 1.1 Exact ChatML Prompt Wire Format (`LocalGgufClient.cpp`)

Every `.jsonl` training example MUST serialize a `"messages"` array (`system`, `user`, `assistant`) or exact ChatML string matching `LocalGgufClient.cpp`:

```text
<|im_start|>system
{SYSTEM_INSTRUCTIONS_FOR_SCOPE}
{OPTIONAL_STYLE_SUMMARY}
{RELEVANT_BUILTIN_NODES_LIST}<|im_end|>
<|im_start|>user
{USER_NATURAL_LANGUAGE_PROMPT}
Context:
{MINIFIED_CONTEXT_SLICE_JSON}<|im_end|>
<|im_start|>assistant
{TARGET_JSON_OR_CODE_OUTPUT}<|im_end|>
```

### 1.2 Runtime Context Budgets & Generation Caps (`LocalGgufClient.cpp`)

| Parameter | Runtime Value | Dataset Preparation Rule |
|---|---|---|
| Context Window (`n_ctx`) | Default `4096` tokens (user-configurable `1024..16384`) | Keep **95%+ of training examples `<= 3,200` total tokens** and **100% `<= 3,900` tokens** so neither context nor output ever truncates at default `4096`. |
| Generation Cap (`maxGen`) | `1024` (`Quick` / `UiAndShaderOnly`), `2048` (`Standard`), `3072` (`Crafted`) | Keep `UiAndShaderOnly` targets `<= 900` tokens and `CreateNew` `<= 2,600` tokens (compact/minified JSON whitespace inside `"messages"`). |
| Sampling Temp / Top-K / Top-P | `temp = 0.25`, `top_k = 40`, `top_p = 0.92` | Outputs MUST be deterministic, strict, valid JSON (never markdown prose outside the JSON block unless training a pure Datit/GLSL mode that `extractCandidatePatchJson` / `LocalGgufClient` parses). |

### 1.3 System Prompts Emitted per Scope (`AssistEditScope`)

Generate the `"system"` turn dynamically from the exact four `AssistEditScope` modes implemented in `src/model/include/plugit/model/AssistEngine.h`:

| `AssistEditScope` Value | UI Pill | Expected Assistant Output Shape | Exact Runtime System Prompt Header (`LocalGgufClient.cpp`) |
|---|---|---|---|
| `0` (`CreateNew`) | **New** | Full `.plugit` `PatchDocument` JSON (`schemaVersion: 1`, `meta`, `graph`, `scene`) | `You are Plugit Studio AI. Output ONLY strictly valid JSON matching Plugit PatchDocument schema: {"schemaVersion":1,"meta":{"name":"...","pluginRole":"instrument\|effect"},"graph":{"nodes":[{"id":1,"typeId":"...","label":"...","pos":{"x":100,"y":100},"params":{}}],"cables":[{"id":2,"signalType":"Audio\|CV\|Midi\|Data","srcNodeId":1,"srcPort":0,"dstNodeId":2,"dstPort":0}]},"scene":{"width":920,"height":520,"backgroundColor":4279046684,"accentColor":4280472558,"panelTitle":"...","customFragmentShader":"","widgets":[]}}` + Rules (`core.audio_out`, `mod.poly_module` with `poly.voice_info` + `poly.audio_out`). |
| `1` (`ModifyCurrent`) | **Edit** | Partial delta JSON (`partial: true`, `paramUpdates`, `addNodes`, `addCables`, `removeNodeIds`, optional `scene` tweaks) OR full restructured JSON | `You are Plugit Patch Modifier. Output ONLY strictly valid JSON delta on the open patch: {"partial":true,"paramUpdates":[{"nodeId":1,"params":{"cutoff":1400}}],"addNodes":[],"addCables":[],"removeNodeIds":[],"scene":{}} Keep untouched nodes and cables intact.` |
| `2` (`UiAndShaderOnly`) | **UI** | Scene delta JSON (`partial: true`, `scene: {...}` with colors/styles/shader/HTML/CSS/JS) **without touching nodes/cables** | `You are Plugit UI & Shader Designer. Modify ONLY visuals of the provided scene slice. Output strictly valid JSON matching {"partial":true,"scene":{"panelTitle":"...","backgroundColor":4279046684,"accentColor":4280472558,"lookMode":"...","knobStyle":"...","customFragmentShader":"...","webUiHtml":"...","webUiCss":"...","webUiJs":"..."}} Preserve existing node wiring and widget param bindings.` |
| `3` (`BackendDspOnly`) | **DSP** | Backend DSP delta (`partial: true`, `addNodes`, `addCables`, `removeNodeIds`, `paramUpdates`, `widgetBindings` / `scene.widgetUpdates`) OR `{"graph":..., "widgetBindings":[...]}` with **Scene UI locked in C++** | `You are Plugit DSP & Backend Architect. Build or modify ONLY DSP nodes, cables, and params for existing uiControls. Output valid JSON: {"partial":true,"addNodes":[],"addCables":[],"paramUpdates":[],"widgetBindings":[{"id":1,"targetNodeId":2,"targetParamName":"mix"}]} Or {"graph":{"nodes":[...],"cables":[...]},"widgetBindings":[...]}. Do NOT change UI layout, colors, or shaders.` |

> **Style Block & Node Hint Injection:** When generating synthetic examples for `CreateNew`, `ModifyCurrent`, and `BackendDspOnly`, include `Built-in Nodes:` (`8–12` `McpDocsIndex::searchAll` hits showing `- <typeId> (<port0>, <port1>, ...)`) and optional `Style(<folder>): look=..., knobs=..., meters=...` so the model learns to ground its node IDs and style tokens in the exact retrieved context!

---

## 2. Target Corpus Composition (5,000 Validated Examples)

To prevent a 1.5B parameter model from collapsing (for example, regenerating an entire synth when asked to change knob color, or overwriting a custom UI when asked to wire a reverb backend), balance the **5,000 final validated examples** across modes:

| Bucket | Target Share | Target Count (of 5,000) | Scope Tag | Sub-Mix & Training Purpose |
|---|---|---|---|---|
| **A. Create New (`CreateNew`)** | **45%** | **2,250** | `[CREATE]` | • **900** Poly Synths (`mod.poly_module` subtractive, FM, wavetable, supersaw, physical modal, West Coast)<br>• **550** Audio FX Racks (reverb, delay, distortion/saturation, dynamics, spectral/glitch, chorus/phaser)<br>• **400** Custom GLSL Shader Synths/FX (`shaderPresetId: "custom"` + `#version 330 core` audio-reactive backdrops)<br>• **400** Custom WebView2 (`useWebViewUi: true`) Synths/FX with dark glass/hardware HTML/CSS/JS + `window.__PLUGIT__` bindings (200 also include `mod.datit_v2` custom DSP) |
| **B. Modify Current (`ModifyCurrent`)** | **25%** | **1,250** | `[EDIT]` | • **400** Parameter tuning & envelope/filter/mix tweaks (`paramUpdates`)<br>• **450** Node insertion/chaining & swap edits (`addNodes` + `addCables` + splice rewiring)<br>• **200** Datit v2 code edits inside existing `mod.datit_v2` nodes (`state.source`)<br>• **200** Combined DSP + front-panel widget addition (`addNodes` + `scene.widgets` append) |
| **C. UI-First Backend Wiring (`BackendDspOnly`)** | **15%** | **750** | `[DSP]` | • **450** Unbound custom UI (`uiControls` knobs/sliders/toggles) → wire full synth or FX graph + `widgetBindings` matching control labels/IDs (`targetNodeId`, `targetParamName`)<br>• **300** Swap or expand existing backend (e.g., replace chorus with shimmer FDN, add analog saturation stage) + update `widgetBindings` without outputting scene mutations |
| **D. Visual / Shader / Datit Focused (`UiAndShaderOnly` & Pure Code)** | **15%** | **750** | `[UI]` / `[DATIT]` | • **350** `[UI]` Theme & layout restyling (`backgroundColor`, `accentColor`, `plateColor`, `knobsColor`, `lookMode`, `knobStyle`, `meterStyle`, `widgetUpdates`)<br>• **250** `[UI]` Custom GLSL `#version 330 core` fragment shaders (`shaderPresetId: "custom"`, `gpuShaderEnabled: true`, `customFragmentShader`) + WebView2 HTML/CSS/JS skins<br>• **150** `[DATIT]` Standalone `mod.datit_v2` patches implementing custom wavefolders, filters, delays, wavetables (`shared data` + `init`), or spectral (`spectral name(N, ov)`) FX |

---

## 3. Extracting Ground-Truth Seed Data from This Repository

Do **not** invent node names, port numbers, parameter keys, or preset idioms from memory. Extract them directly from Plugit's compiled binary & repo assets:

### 3.1 Built-in Repo Seed Artifacts

| Source in Repository | Contents | How to Extract / Inspect |
|---|---|---|
| `assets/showcase/*.plugit` (**56 patches**) | High-effort hand-crafted flagship synths, FX, boutique custom shaders, WebView2 skins, and poly rigs | Parse directly as JSON (`schemaVersion`, `graph`, `scene`). Strip `"assistHistory"` and `"uiState"` before feeding into training targets! |
| Built-in Factory Presets (**87 presets**) | Full verified preset bank compiled into `plugit-cli` | Run `plugit-cli list-presets` and inspect/dump via `plugit-cli doctor --preset <id>` or export. |
| **613 Built-in Nodes** (`Plugit Docs Archive`) | Every node's `typeId`, `displayName`, category, exact input/output port indices & `SignalType`, parameters (`min`, `max`, `default`, `step`, `unit`), and description | Run `plugit-cli build-mcpb --out build/plugit-docs.mcpb` (`.mcpb` is a ZIP containing full indexed JSON node docs!) and run `plugit-cli gen-help-patches --out build/help_seeds` (generates minimal runnable `.plugit` wiring fixtures for every node). |
| Custom Datit v2 Fixtures | Working v2 syntax fixtures verified against transpiler & VM | Read `tests/fixtures/*.datit` and `docs/07_DATIT_V2_AND_STUDIO_UX_SPEC.md`. |
| Boutique Theme & Shader Catalog | Real color tokens & verified OpenGL 330 Core shaders | Read `src/runtime/ShaderPresets.cpp` (+ Part2/Part3) and `assets/showcase/themes/*.pluglook`. |

### 3.2 Recommended Seed Extraction Commands (Windows PowerShell)

```powershell
# 1. Build/refresh CLI & full 613-node MCPB docs archive
.\build\win-release\src\cli\plugit-cli.exe build-mcpb --out build\dataset_work\plugit-docs.mcpb

# 2. List all 87 built-in presets
.\build\win-release\src\cli\plugit-cli.exe list-presets > build\dataset_work\presets.txt

# 3. Generate playable help seed patches for every registered node
.\build\win-release\src\cli\plugit-cli.exe gen-help-patches --out build\dataset_work\help_patches
```

From `plugit-docs.mcpb` (standard ZIP archive), extract the JSON catalog of all **613 node definitions** (`typeId`, ordered input ports `0..N-1`, ordered output ports `0..M-1`, signal types, parameter names, and valid min/max bounds) into a lookup dictionary used by your dataset generator and static checker.

---

## 4. Exact Schema & Contracts Every Example Must Obey

### 4.1 Exact `buildPromptContextSlice` Context Shapes (User Turn `"Context:\n..."`)

Plugit builds the `"Context:\n..."` JSON automatically via `AssistEngine::buildPromptContextSlice(doc, scope)` (`src/model/AssistExternalJson.cpp`):

1. **`CreateNew` (`scope = 0`):**
   ```json
   {"mode":"create","role":"instrument"}
   ```
   *(where `"role"` is `"instrument"`, `"effect"`, or `"midi_effect"`)*

2. **`ModifyCurrent` (`scope = 1`):** Full `AssistEngine::buildStructuralOutline(doc)` + `"mode": "modify"`:
   ```json
   {
     "mode": "modify",
     "name": "Velvet Lead",
     "author": "User",
     "role": "instrument",
     "nodeCount": 5,
     "cableCount": 4,
     "widgetCount": 4,
     "statesCount": 0,
     "panelTitle": "Velvet Lead",
     "lookMode": "Night",
     "knobStyle": "ArcGlow",
     "meterStyle": "Segmented",
     "fontName": "Inter",
     "hasWoodCheeks": false,
     "backgroundColor": 4279046684,
     "accentColor": 4280472558,
     "nodes": [
       {"id": 1, "typeId": "core.midi_in", "label": "MIDI In", "bypassed": false, "params": {}},
       {"id": 2, "typeId": "mod.poly_module", "label": "Poly Voice", "bypassed": false, "params": {"voices": 8.0}, "subgraph": {"nodes": [...], "cables": [...]}}
     ],
     "cables": [
       {"id": 10, "signalType": 2, "srcNodeId": 1, "srcPort": 0, "dstNodeId": 2, "dstPort": 0}
     ],
     "widgets": [
       {"id": 101, "kind": "RotaryKnob", "label": "Cutoff", "targetNodeId": 12, "targetParamName": "cutoff", "dawSlotIndex": -1}
     ]
   }
   ```
   *(Note: inside `buildStructuralOutline`, `cables[i].signalType` is integer enum: `0=Audio`, `1=CV`, `2=Midi`, `3=Data`; inside `PatchDocument` output JSON, `signalType` uses string `"Audio"`, `"CV"`, `"Midi"`, `"Data"`. Train on this exact distinction!)*

3. **`UiAndShaderOnly` (`scope = 2`):**
   ```json
   {
     "mode": "ui_and_shader",
     "name": "Aurora Keys",
     "role": "instrument",
     "scene": {
       "width": 920, "height": 520, "panelTitle": "Aurora Keys",
       "lookMode": "Night", "knobStyle": "ArcGlow", "meterStyle": "Segmented",
       "fontName": "Inter", "backgroundColor": 4279046684, "accentColor": 4280472558,
       "plateColor": 4279573276, "textColor": 4293981692, "knobsColor": 4280472558,
       "hasWoodCheeks": false, "gpuShaderEnabled": false, "shaderPresetId": "obsidian_grid",
       "useWebViewUi": false,
       "widgets": [{"id": 101, "kind": "RotaryKnob", "label": "Cutoff", "bounds": [32, 64, 88, 104], "targetNodeId": 12, "targetParamName": "cutoff"}]
     },
     "bindableParams": [
       {"nodeId": 12, "typeId": "flt.moog_ladder_nl", "label": "Ladder", "params": ["cutoff", "res", "drive"]}
     ]
   }
   ```
   *(Optional strings `customFragmentShader` [up to 3200 chars], `webUiHtml` [3200], `webUiCss` [2400], `webUiJs` [2400] appear only when non-empty.)*

4. **`BackendDspOnly` (`scope = 3`):** Structural graph + lightweight UI control inventory (`mode: "backend_dsp_only"`, `uiLocked: true`, heavy shader/HTML omitted):
   ```json
   {
     "mode": "backend_dsp_only",
     "uiLocked": true,
     "name": "Velvet Hall UI",
     "role": "effect",
     "nodeCount": 0, "cableCount": 0, "widgetCount": 2,
     "panelTitle": "Velvet Hall UI",
     "nodes": [],
     "cables": [],
     "widgets": [...],
     "uiControls": [
       {"id": 701, "kind": "RotaryKnob", "label": "Decay", "minVal": 0.0, "maxVal": 1.0, "targetNodeId": 0, "targetParamName": ""},
       {"id": 702, "kind": "RotaryKnob", "label": "Mix", "minVal": 0.0, "maxVal": 1.0, "targetNodeId": 0, "targetParamName": ""}
     ]
   }
   ```

---

### 4.2 Full `PatchDocument` Schema (`CreateNew` Output Contract)

```json
{
  "schemaVersion": 1,
  "meta": {
    "name": "Solstice Shimmer Pad",
    "author": "Plugit AI",
    "category": "Synth",
    "pluginRole": "instrument"
  },
  "graph": {
    "masterAudioOutNodeId": 4,
    "nodes": [
      {"id": 1, "typeId": "core.midi_in", "label": "MIDI In", "pos": {"x": 80, "y": 140}, "params": {}},
      {"id": 2, "typeId": "mod.poly_module", "label": "Poly Engine", "pos": {"x": 280, "y": 140},
       "params": {"voices": 8.0, "stealMode": 0.0, "polyGain": 0.72, "mpeMode": 0.0, "mpeBendRange": 48.0, "oversample": 0.0},
       "subgraph": {
         "nodes": [
           {"id": 11, "typeId": "poly.voice_info", "label": "Voice Info", "pos": {"x": 60, "y": 100}, "params": {}},
           {"id": 12, "typeId": "osc.basic", "label": "Osc A", "pos": {"x": 260, "y": 80}, "params": {"waveform": 1.0, "detune": 0.0}},
           {"id": 13, "typeId": "mod.adsr", "label": "Amp Env", "pos": {"x": 260, "y": 240}, "params": {"attack": 0.12, "decay": 0.4, "sustain": 0.7, "release": 0.65}},
           {"id": 14, "typeId": "util.gain", "label": "VCA", "pos": {"x": 460, "y": 120}, "params": {"gain": 0.0}},
           {"id": 15, "typeId": "poly.audio_out", "label": "Voice Out", "pos": {"x": 640, "y": 120}, "params": {}}
         ],
         "cables": [
           {"id": 101, "signalType": "CV", "srcNodeId": 11, "srcPort": 0, "dstNodeId": 12, "dstPort": 0},
           {"id": 102, "signalType": "Audio", "srcNodeId": 11, "srcPort": 1, "dstNodeId": 13, "dstPort": 0},
           {"id": 103, "signalType": "Audio", "srcNodeId": 12, "srcPort": 0, "dstNodeId": 14, "dstPort": 0},
           {"id": 104, "signalType": "CV", "srcNodeId": 13, "srcPort": 0, "dstNodeId": 14, "dstPort": 2},
           {"id": 105, "signalType": "Audio", "srcNodeId": 14, "srcPort": 0, "dstNodeId": 15, "dstPort": 0},
           {"id": 106, "signalType": "Audio", "srcNodeId": 14, "srcPort": 0, "dstNodeId": 15, "dstPort": 1}
         ]
       }},
      {"id": 3, "typeId": "fx.fdn_reverb", "label": "Space", "pos": {"x": 520, "y": 140}, "params": {"decay": 0.65, "damping": 6500.0, "mix": 0.3}},
      {"id": 4, "typeId": "core.audio_out", "label": "Audio Out", "pos": {"x": 760, "y": 140}, "params": {}}
    ],
    "cables": [
      {"id": 201, "signalType": "Midi", "srcNodeId": 1, "srcPort": 0, "dstNodeId": 2, "dstPort": 0},
      {"id": 202, "signalType": "Audio", "srcNodeId": 2, "srcPort": 0, "dstNodeId": 3, "dstPort": 0},
      {"id": 203, "signalType": "Audio", "srcNodeId": 2, "srcPort": 1, "dstNodeId": 3, "dstPort": 1},
      {"id": 204, "signalType": "Audio", "srcNodeId": 3, "srcPort": 0, "dstNodeId": 4, "dstPort": 0},
      {"id": 205, "signalType": "Audio", "srcNodeId": 3, "srcPort": 1, "dstNodeId": 4, "dstPort": 1}
    ]
  },
  "scene": {
    "width": 920,
    "height": 520,
    "panelTitle": "SOLSTICE SHIMMER PAD",
    "lookMode": "Night",
    "knobStyle": "ArcGlow",
    "meterStyle": "Segmented",
    "fontName": "Inter",
    "backgroundColor": 4279046684,
    "accentColor": 4280472558,
    "plateColor": 4279573276,
    "textColor": 4293981692,
    "knobsColor": 4280472558,
    "gpuShaderEnabled": false,
    "shaderPresetId": "obsidian_grid",
    "customFragmentShader": "",
    "useWebViewUi": false,
    "widgets": [
      {
        "id": 501,
        "kind": "RotaryKnob",
        "label": "Attack",
        "bounds": {"x": 40, "y": 80, "w": 84, "h": 100},
        "binding": {"targetNodeId": 13, "targetParamName": "attack", "min": 0.002, "max": 4.0, "defaultValue": 0.12, "unit": "s"}
      },
      {
        "id": 502,
        "kind": "Keyboard",
        "label": "Play",
        "bounds": {"x": 36, "y": 404, "w": 848, "h": 92}
      }
    ]
  }
}
```

#### Critical DSP Topology Rules (Checked by `PatchValidator`)
1. **Instrument patches (`pluginRole: "instrument"`):**
   - Root graph MUST have `core.audio_out` (master stereo output) and `core.midi_in` (MIDI source).
   - Polyphonic voices belong inside `mod.poly_module`'s `subgraph` (`core.midi_in` → `mod.poly_module` `Midi` port `0`, then `poly.voice_info` inside subgraph driving pitch/gate/vel, terminated into `poly.audio_out` L/R ports `0` and `1`).
   - Always check **port types & indices** against `plugit-docs.mcpb`! Mismatched `signalType` (e.g., wiring `CV` directly into a `Midi` pin) or out-of-range `srcPort`/`dstPort` fails validation.
   - **Never create stuck-note drone bugs on keyboard instruments:** when `mod.adsr` drives a VCA (`util.gain`), wire `mod.adsr` CV output into `util.gain`'s `modCv` port AND initialize `util.gain` base `"gain": 0.0` so silence holds at idle until MIDI Note On arrives! (Remember to test release tails cleanly via `plugit-cli render`!)
2. **Effect patches (`pluginRole: "effect"`):**
   - Root graph uses `core.audio_in` (`outL=0, outR=1`) → FX chain → `core.audio_out` (`inL=0, inR=1`). Do **not** put `core.audio_in` inside `mod.poly_module` unless vocoding/ring-modding explicitly.
3. **Never emit `host.vst3` paths pointing to machine-specific `D:\...` or user folders** in synthetic `.plugit` examples.
4. **Keep canvas node positions clean and readable:** Left-to-right flow with `~200–240px` X spacing (`x: 60, 280, 500, 740`) and non-overlapping `y` lanes.
5. **Colors:** Accept unsigned ARGB integers (e.g., `4280472558` = `0xFF22D3EE`) or `#RRGGBB` / `#AARRGGBB` hex strings (normalized automatically by `normalizeColorFields`), though teaching canonical ARGB `uint32_t` in full `CreateNew` JSON and `#RRGGBB` or `uint32_t` in `UiAndShaderOnly` deltas matches runtime serialization directly.

---

### 4.3 Partial Delta Schemas (`ModifyCurrent`, `UiAndShaderOnly`, `BackendDspOnly`)

Plugit's `AssistEngine::mergeCandidateDeltaIntoPatchJson()` supports compact partial deltas with `"partial": true`:

#### A. `ModifyCurrent` Delta Keys
```json
{
  "partial": true,
  "meta": {"name": "New Name"},
  "removeNodeIds": [9],
  "paramUpdates": [
    {"nodeId": 12, "params": {"cutoff": 1400.0, "res": 0.45}}
  ],
  "addNodes": [
    {"id": -1, "typeId": "fx.tape_sat", "label": "Tape Warmth", "pos": {"x": 620, "y": 140}, "params": {"drive": 2.4, "mix": 0.65}}
  ],
  "addCables": [
    {"id": -2, "signalType": "Audio", "srcNodeId": 3, "srcPort": 0, "dstNodeId": -1, "dstPort": 0},
    {"id": -3, "signalType": "Audio", "srcNodeId": -1, "srcPort": 0, "dstNodeId": 4, "dstPort": 0}
  ],
  "scene": {
    "widgetUpdates": [{"id": 501, "accentColor": "#10B981"}]
  }
}
```
* **Temp ID Convention:** New nodes/cables in partial deltas MAY use negative IDs (`-1`, `-2`, ...); Plugit deterministically assigns fresh positive IDs (`> maxJsonId`) and remaps `addCables` and `widgetBindings` endpoints automatically!
* Wait for subgraph updates: `paramUpdates` recurses into `mod.poly_module` subgraphs automatically (`applyParamUpdateRecursive`), so tweaking an oscillator/filter/ADSR parameter inside a poly synth by its `nodeId` works directly!

#### B. `UiAndShaderOnly` Delta Keys
```json
{
  "partial": true,
  "scene": {
    "panelTitle": "EMERALD GLASS HALL",
    "lookMode": "Glass",
    "knobStyle": "MinimalLine",
    "meterStyle": "NeonBar",
    "backgroundColor": "#06110E",
    "plateColor": "#0B1D17",
    "accentColor": "#10B981",
    "knobsColor": "#34D399",
    "textColor": "#ECFDF5",
    "gpuShaderEnabled": true,
    "shaderPresetId": "custom",
    "customFragmentShader": "#version 330 core\nin vec2 v_uv;\nout vec4 fragColor;\nuniform vec2 u_resolution;\nuniform float u_time;\nuniform float u_rms;\nuniform float u_peak;\nuniform vec3 u_accent;\nvoid main() { ... fragColor = vec4(col, 1.0); }",
    "widgetUpdates": [
      {"id": 501, "accentColor": "#34D399"}
    ]
  }
}
```
*(Plugit also supports top-level convenience keys in `UiAndShaderOnly`: `"customFragmentShader"`, `"shader"`, `"shaderPresetId"`, `"webUiHtml"`, `"webUiCss"`, `"webUiJs"`, `"useWebViewUi"`, `"backgroundColor"`, `"accentColor"`, `"plateColor"`, `"textColor"`, `"knobsColor"`, `"dockColor"`.)*

#### C. `BackendDspOnly` Delta Keys (`uiControls` Preserved 100%)
```json
{
  "partial": true,
  "addNodes": [
    {"id": -1, "typeId": "core.audio_in", "label": "Audio In", "pos": {"x": 80, "y": 140}},
    {"id": -2, "typeId": "fx.fdn_reverb", "label": "Velvet Hall", "pos": {"x": 320, "y": 140}, "params": {"decay": 0.78, "damping": 5800.0, "mix": 0.35}},
    {"id": -3, "typeId": "core.audio_out", "label": "Audio Out", "pos": {"x": 580, "y": 140}}
  ],
  "addCables": [
    {"id": -10, "signalType": "Audio", "srcNodeId": -1, "srcPort": 0, "dstNodeId": -2, "dstPort": 0},
    {"id": -11, "signalType": "Audio", "srcNodeId": -1, "srcPort": 1, "dstNodeId": -2, "dstPort": 1},
    {"id": -12, "signalType": "Audio", "srcNodeId": -2, "srcPort": 0, "dstNodeId": -3, "dstPort": 0},
    {"id": -13, "signalType": "Audio", "srcNodeId": -2, "srcPort": 1, "dstNodeId": -3, "dstPort": 1}
  ],
  "widgetBindings": [
    {"id": 701, "targetNodeId": -2, "targetParamName": "decay"},
    {"id": 702, "targetNodeId": -2, "targetParamName": "mix"}
  ]
}
```
* **Important:** Never emit `"scene": {...}` style changes in `[DSP]` examples—only `"widgetBindings"` or `"scene": {"widgetUpdates": [...]}` containing ONLY `id` / `label`, `targetNodeId`, and `targetParamName`!

---

## 5. Scene UI, OpenGL 330 Core Shaders, WebView2 & Datit v2 Contracts

### 5.1 Scene Widget Kinds (All 48 Valid `SceneWidgetKind` Strings)

Only emit exact case-sensitive strings from `src/model/include/plugit/model/SceneModel.h`:

| Category | Exact Valid `kind` Strings |
|---|---|
| **Continuous Controls** | `"RotaryKnob"`, `"VerticalSlider"`, `"HorizontalSlider"`, `"SliderThumbV"`, `"SliderThumbH"`, `"RangeSlider"`, `"XYPad"`, `"Stepper"` |
| **Buttons / Selectors** | `"ToggleButton"`, `"MomentaryButton"`, `"RadioGroup"`, `"ComboBox"`, `"DiceButton"`, `"TabRack"`, `"ChordStrip"`, `"PresetManager"` |
| **Visuals / Meters / Scopes** | `"LevelMeter"`, `"AnalogVuDual"`, `"TapeReelMeter"`, `"LedReadout"`, `"ScopeDisplay"`, `"SpectrumAnalyzer"`, `"MseEditor"`, `"EnvelopeView"`, `"LoopRing"`, `"SampleView"`, `"Sampler"`, `"Keyboard"` |
| **Shaders / 3D / Scripting / Modular** | `"ShaderOrb"`, `"ShaderViewport"`, `"Viewport3D"`, `"ScriptCanvas"`, `"RackCanvas"`, `"StepLaneGrid"`, `"RadialStepSequencer"` |
| **States / Layout / Decoration / IO** | `"Label"`, `"TextInput"`, `"Image"`, `"FilmStrip"`, `"FileDrop"`, `"MidiDragExporter"`, `"Shape"`, `"PolygonShadow"`, `"States"`, `"StateMorpher"`, `"JackIn"`, `"JackOut"` |

**UI Geometry Rules:**
- Canonical canvas size: `920 x 520` (unless compact FX rack like `760 x 380`).
- Zero overlapping interactive controls (`RotaryKnob`, `Slider`, `XYPad`, `ComboBox`, `Keyboard`). Leave `>= 8px` margins and place labels legibly inside widget footprints (`RotaryKnob` works cleanly at `76x92`..`96x112`; `Keyboard` strips belong along bottom ~`y: 410, h: 90`).
- Style tokens (`lookMode`: `"Night"`, `"Day"`, `"Flat"`, `"Glass"`, `"Hardware"`; `knobStyle`: `"ArcGlow"`, `"HardwareCap"`, `"MinimalLine"`, `"ClassicFluted"`; `meterStyle`: `"Segmented"`, `"Gradient"`, `"NeonBar"`, `"AnalogArc"`).

### 5.2 OpenGL 3.3 Core Shader Contract (`SceneGpuRenderer.cpp`)

**CRITICAL:** Plugit uses **OpenGL 3.3 Core**, NOT ShaderToy ES (`mainImage`). Every custom shader MUST satisfy:

1. Scene fields: `"gpuShaderEnabled": true`, `"shaderPresetId": "custom"`, `"customFragmentShader": "..."`.
2. Required GLSL preamble paired with `ShaderPresets::sharedVertexShader()`:
   ```glsl
   #version 330 core
   in vec2 v_uv;
   out vec4 fragColor;

   uniform vec2 u_resolution;
   uniform float u_time;
   uniform float u_rms;
   uniform float u_peak;
   uniform vec3 u_accent;
   uniform vec2 u_xy;
   uniform float u_spectrum[32];
   uniform float u_param0;
   uniform float u_param1;
   uniform float u_param2;
   uniform float u_param3;
   uniform float u_param4;
   uniform float u_param5;
   uniform float u_param6;
   uniform float u_param7;

   void main() {
       // Normalized centered aspect-corrected coords:
       vec2 uv = (v_uv - 0.5) * vec2(u_resolution.x / max(1.0, u_resolution.y), 1.0);
       ...
       fragColor = vec4(col, 1.0);
   }
   ```
3. Optional `"shaderUniformBindings"` links normalized DSP node parameters `[0..1]` onto `u_param0..u_param7`:
   ```json
   {"uniformIndex": 0, "targetNodeId": 12, "targetParamName": "cutoff", "minValue": 20.0, "maxValue": 20000.0, "skew": 0.3}
   ```
4. **Do NOT** generate infinite loops, `discard` breaking fullscreen backdrop alpha unintentionally, or uninitialized variables (`float x;` without `= 0.0;`). Always clamp output luminance cleanly (`clamp(col, 0.0, 1.0)`).

### 5.3 WebView2 HTML/CSS/JS UI Contract (`WebViewSceneHost.cpp`)

When generating bespoke modern skins with WebView2:
1. Scene fields: `"useWebViewUi": true`, `"webUiHtml": "..."`, `"webUiCss": "..."`, `"webUiJs": "..."`.
2. **Offline Security Rule:** Zero external `<script src="https://...">`, zero Google Fonts CDN URLs, zero external images! All SVG icons, CSS gradients, fonts (`system-ui` / monospace), and JS MUST be self-contained inline inside `webUiHtml` / `webUiCss` / `webUiJs`.
3. **Exact JS ↔ C++ DSP Bridge API (`window.__PLUGIT__` injected before scripts):**
   * `await window.__PLUGIT__.getParams()` → returns array of `{ index, id, name, value, normValue, min, max, label, unit }`
   * `window.__PLUGIT__.setParam(idOrIdx, normVal)` → updates DSP parameter with normalized `[0.0..1.0]` float
   * `window.__PLUGIT__.noteOn(midiNote, velocity)` / `window.__PLUGIT__.noteOff(midiNote)`
   * `await window.__PLUGIT__.getPresets()` / `window.__PLUGIT__.recallPreset(idx)`
   * `window.__PLUGIT__.onTelemetry(data => { /* data.rmsL, data.rmsR, data.peakL, ... */ })`
   * `window.__PLUGIT__.onParamChanged(p => { /* sync UI slider/knob when DAW automates */ })`
4. Keep `webUiHtml + webUiCss + webUiJs` clean, responsive (`width: 100vw; height: 100vh; overflow: hidden; user-select: none;`), and within **~3,500–5,500 chars** in synthetic `[CREATE]` examples so total chat tokens remain comfortably under `4096`.

### 5.4 Datit v2 Custom DSP DSL (`mod.datit_v2`)

Inside `.plugit` JSON, a custom Datit node has `"typeId": "mod.datit_v2"` and stores its source code in `"state": {"source": "..."}` alongside any declared parameters inside `"params": {...}`.

**Hard Real-Time Bounds & Syntax (`docs/07_DATIT_V2_AND_STUDIO_UX_SPEC.md` & `tests/fixtures/datit_v2_equiv_dsp.datit`):**
* **Max I/O & Params:** Up to `16` audio inputs (`in1..in16`), `16` outputs (`out1..out16`), `32` `param` declarations.
* **Delay / Table Memory Ceiling:** `16,777,216` total float32 samples (`~64 MB`).
* **Audio-Thread Loop Ceiling:** Keep inner `for` loops strictly bounded (`< 64` iterations per sample, runtime trap at avg `2048` iterations/sample).
* **Declarations & Blocks:**
  ```datit
  @name "WarmTapeFold";
  @category "Distortion";

  param drive(min=1.0, max=10.0, default=2.2, skew=1.0);
  param tone(min=400.0, max=16000.0, default=6500.0, unit="Hz");
  param mix(min=0.0, max=1.0, default=0.5);

  history z1 = 0.0, z2 = 0.0;
  delay satDly(4096);
  shared data shapeLut(1024);
  latency 0;

  init {
      for (var i = 0; i < 1024; i = i + 1) {
          shapeLut.write(i, tanh((i / 512.0 - 1.0) * 2.5));
      }
  }

  sample {
      var wetL = onepole(dcblock(fold(tanh(in1 * drive), -0.85, 0.85)), tone);
      var wetR = onepole(dcblock(fold(tanh(in2 * drive), -0.85, 0.85)), tone);
      out1 = mix(in1, wetL, mix);
      out2 = mix(in2, wetR, mix);
  }
  ```
* **Verified Built-in Math & DSP Intrinsics:**
  `sin`, `cos`, `tanh`, `sinh`, `cosh`, `exp`, `exp2`, `log`, `log2`, `log10`, `sqrt`, `pow`, `abs`, `floor`, `ceil`, `round`, `trunc`, `fract`, `sign`, `hypot`, `atan2`, `min`, `max`, `clamp`, `mix`, `wrap(x, lo, hi)`, `fold(x, lo, hi)`, `mtof(n)`, `ftom(f)`, `dbtoa(db)`, `atodb(g)`, `dcblock(x)`, `delta(x)`, `sah(x, trig)`, `phasor(hz)`, `cycle(hz)`, `svf(x, fc, q, mode)`, `onepole(x, fc)`, `delay.write(x)`, `delay.read(t)`, `delay.cubic(t)`, `data.write(i, v)`, `data.read(i)`, `data.lookup(ph)`, `spectral name(frame, overlap)`.

---

## 6. Automated Dataset Generation & Multi-Stage Validation Pipeline

**Never put unvalidated LLM outputs straight into training `.jsonl`.** Run a strict 5-stage Python pipeline (~500–700 LOC) backed by Plugit's native C++ engine (`plugit-cli.exe`):

```text
  [1] Seed Corpus (56 showcases + 87 factory presets + 613 node catalog + Datit fixtures)
          │
          ▼
  [2] Prompt & Graph/UI Synthesizer (Claude / Gemini / GPT / rule-mutator)
      ├── [CREATE] 2,250 full patches (poly synths, FX racks, GLSL 330, WebView2, Datit)
      ├── [EDIT]   1,250 paired (before.plugit -> context_slice -> delta.json -> after.plugit)
      ├── [DSP]      750 paired (ui_only.plugit -> backend_dsp_only slice -> dsp+bindings -> wired.plugit)
      └── [UI]       750 scene/shader/Datit-only refinements & custom DSP algorithms
          │
          ▼
  [3] Hard Static & Schema Gate (Python)
      ├── Valid JSON parse; exact ChatML keys; token length <= 3,900
      ├── Every typeId exists in plugit-docs.mcpb; every srcPort/dstPort < portCount & matches signalType
      ├── Zero external http/https URLs in webUiHtml/Css/Js
      └── Shaders must contain `#version 330 core`, `v_uv`, `fragColor`, `void main(`
          │
          ▼
  [4] Native Plugit Engine & Audio Sanity Gate (`plugit-cli.exe`)  <-- MANDATORY FILTER
      ├── `plugit-cli validate --patch candidate.plugit`        (exit 0)
      ├── `plugit-cli doctor candidate.plugit`                  (0 errors, 0 dead chains)
      └── `plugit-cli render --patch candidate.plugit --seconds 1.5 --tail 1.0 --bits 32 --out test.wav`
          │   Check reconstructed WAV in Python:
          │   • ZERO NaN / Inf samples
          │   • Non-silent peak (> 1e-4 for synths/generators; finite bounded < 4.0)
          │   • Release tail decay check on MIDI notes (no infinite stuck oscillators!)
          ▼
  [5] Deduplication, Prompt Paraphrasing & Split Export
      ├── AST/structural hash dedup + MinHash prompt dedup (3–5 natural phrasings per recipe)
      ├── Format exact `LocalGgufClient.cpp` ChatML rows -> `train.jsonl` (95%) + `val.jsonl` (5%)
      └── Train QLoRA -> Merge -> Convert GGUF (`Q4_K_M`) -> Drop into `assets/models/model.gguf`
```

### 6.1 Generating Clean `[EDIT]` and `[DSP]` Paired Examples

To avoid noisy synthetic diffs, **never synthesize deltas blind**—derive them by applying deterministic mutations cleanly and computing exact deltas:

1. **For `[EDIT]` (`ModifyCurrent`):**
   - Start from a validated base patch `P_before`.
   - Pick an atomic or compound edit: (a) retune 2–4 parameters (e.g., `"make the attack punchier and open the filter"`), (b) splice a new node before `core.audio_out` (e.g., `"add warm tape saturation before the output"`), (c) drop/bypass a modulation stage, or (d) swap a node (`fx.chorus` → `fx.phaser_allpass`).
   - Apply it to create `P_after` and validate `P_after` via `plugit-cli validate` + `plugit-cli render`.
   - Record `(buildPromptContextSlice(P_before, ModifyCurrent), natural_prompt) -> exact minimal delta JSON`.

2. **For `[DSP]` (`BackendDspOnly` UI-First):**
   - Start from a validated rich UI patch (with knobs, sliders, XY pads, custom GLSL 330 shader, or WebView2 controls).
   - Strip all DSP nodes & zero out `targetNodeId` / `targetParamName` on widgets to create `P_ui_only`.
   - Compute `ctx = buildPromptContextSlice(P_ui_only, BackendDspOnly)` (containing `uiControls` IDs, labels, and ranges).
   - Map `P_after`'s validated nodes, cables, and exact `widgetBindings` as the target output JSON.
   - Verify programmatically that **zero** visual keys (`panelTitle`, `backgroundColor`, `accentColor`, `customFragmentShader`, `webUiHtml`, `widgets`) appear in the target output outside `"widgetBindings"`!

3. **Prompt Diversity Paraphrasing:**
   Write diverse user prompts matching real musician & sound-designer phrasing rather than robotic JSON key dumps:
   - Good: *"Lush dark ambient shimmer pad with emerald glass backdrop and stereo wideners"*
   - Good: *"Wire a warm 4-pole ladder filter, overdrive saturation, and plate reverb to these Attack/Decay/Cutoff/Drive knobs without touching my shader"*
   - Avoid: *"Create node osc.basic nodeId 2 parameter waveform 1 connect to node 3 port 0"*

---

## 7. Fine-Tuning & Exporting `assets/models/model.gguf`

### 7.1 Recommended Base Model & QLoRA Settings (Google Colab L4 / A100 or 24GB GPU)

| Setting | Recommended Value | Rationale |
|---|---|---|
| Base Model | `Qwen/Qwen2.5-Coder-1.5B-Instruct` | Already speaks native Qwen/ChatML (`<|im_start|>`), strong JSON + C/GLSL/JS/CSS syntax priors, runs comfortably in `Q4_K_M` (~`1.0–1.15 GB`) on 16 GB CPU laptops or Vulkan/CUDA GPUs. |
| Max Sequence Length | `4096` | Matches `LocalGgufClient`'s default `assistLocalContextSize = 4096`. |
| LoRA Rank / Alpha | `r = 32`, `lora_alpha = 64`, `lora_dropout = 0.0` | Captures multi-mode JSON + Datit v2 + GLSL 330 syntax without overfitting 5,000 examples. |
| Target Modules | `q_proj, k_proj, v_proj, o_proj, gate_proj, up_proj, down_proj` | Adapts both attention routing and MLP syntax memory. |
| Epochs / LR | `2–3` epochs, cosine LR `2e-4`, `loss_on_assistant_only = True` | Mask system/context tokens from cross-entropy loss so 100% of gradient trains assistant output formatting! |
| Quantization | **`Q4_K_M`** via `llama.cpp` `convert_hf_to_gguf.py` + `llama-quantize` | High structured-JSON reliability at `~1.05 GB` file size. (`Q5_K_M` ~`1.25 GB` if extra accuracy margin desired.) |

### 7.2 Drop-In Verification in Plugit Studio

1. Place the compiled model at:
   ```text
   assets/models/model.gguf
   ```
   *(Or select any path in `Settings -> AI Assist -> Local Model (.gguf)`).*
2. Verify Plugit loads and validates it cleanly:
   - Run `plugit_runtime_tests.exe "[local_llm]"` (verifies non-placeholder GGUF inspection once real weights replace the stub, plus hardware probe).
   - Launch `PlugitStudio.exe` → open **AI Assist** drawer → select **Local** engine → test all four modes (**New**, **Edit**, **DSP**, **UI**) against real prompts and inspect **Check** diagnostics + **Audio On** playback.
3. Also benchmark held-out validation rows (`val.jsonl`, 250 samples) across:
   - JSON parse rate (**target `>= 98%`**)
   - `plugit-cli validate` pass rate (**target `>= 93%`**)
   - `plugit-cli render` non-NaN & non-stuck audio pass rate (**target `>= 90%`**)
   - Zero-leak UI lock rate on `[DSP]` held-out split (**`100%` guaranteed by C++ `BackendDspOnly` guard**)
