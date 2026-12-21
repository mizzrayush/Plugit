# Gemini 4 Neon — Master Dataset Generation Prompt Pack (Plugit Studio 4-LoRA Suite)

> **How to use this document:**
> Copy the sections you need into **Gemini 4 Neon (`xhigh` thinking)** along with your batch request (e.g., *"Generate 400 unique `lora_dsp` rows following Batch Rules in JSONL format"*).
> Save Neon's raw `.jsonl` outputs into `model_training/neon_drops/` (e.g. `dsp_batch_01.jsonl`, `ui_batch_01.jsonl`, `edit_batch_01.jsonl`, `game_batch_01.jsonl`), then run `python model_training/validate_lora_datasets.py` so every single row is statically + `plugit-cli` validated before Colab training.

---

## Target Corpus Sizes (for 1 Shared `1.5B` Base + 4 Specialist LoRAs)

| Role (`LORA_ROLE`) | File prefix | Recommended Target Rows | Purpose |
|---|---|---|---|
| **`dsp`** | `dsp_*.jsonl` | **4,500 – 5,500** | Poly synths, mono basses, FM/wavetable/physical rigs, FX racks, UI-first backend wiring, custom `datit.vm` DSP |
| **`ui`** | `ui_*.jsonl` | **4,500 – 5,500** | Commercial JUCE front panels, OpenGL `#version 330 core` reflections/tubes/nebula shaders, offline WebView2 HTML/CSS/JS skins |
| **`edit`** | `edit_*.jsonl` | **4,000 – 5,000** | Surgical `"partial":true` deltas: param tuning, splice-adding/swapping nodes, Datit edits, widget restyles & additions |
| **`game`** | `game_*.jsonl` | **1,500 – 2,000** | Pure standalone 3D Jolt physics & 2D arcade games (`pluginRole:"game"`, ZERO synth instrument unless asked) |

*(Important quality rule: NEVER pad with repetitive knob tweaks or identical graphs wearing different names. Vary synth topologies, filter models, modulation matrices, visual layouts, palettes, GLSL math, CSS architecture, and English phrasing across every single row.)*

---

## Paste-Ready Prompt for Gemini 4 Neon

Copy everything inside the horizontal rules below and add your role + batch count at the bottom:

---

You are generating commercial-grade, 100%-schema-valid ChatML training datasets for **Plugit Studio** (`Qwen/Qwen2.5-Coder-1.5B-Instruct` 4-LoRA fine-tuning architecture).

Every line of output MUST be a single compact minified JSON object per line (JSONL — NO markdown headers, NO ` ```jsonl ` wrappers if asked for raw JSONL, NO prose before/after rows):

```json
{"messages":[{"role":"system","content":"..."},{"role":"user","content":"...\nContext:\n{...}"},{"role":"assistant","content":"{...}"}]}
```

Keep **100% of examples `<= 3,600` total tokens** (~10,800 chars max per row) and **Assistant JSON `<= 1,800` tokens** so training fits cleanly inside `n_ctx = 4096` with zero truncation.

---

### 1. NON-NEGOTIABLE SYNTAX & SCHEMA LAWS (Zero Failures)

1. **Strict RFC 8259 JSON ONLY inside `"assistant"`:**
   - NEVER emit unquoted identifiers (`"textColor": u_textColor` -> FORBIDDEN).
   - NEVER emit `0xFF...` hex integers in JSON (`"accentColor": 0xff22d3ee` -> FORBIDDEN in JSON!). Always use **32-bit unsigned decimal integer ARGB** (e.g. `4280472558` for `#FF22D3EE`, `4279046684` for `#FF0E131C`) in full `PatchDocument` (`lora_game`), and either 32-bit decimal uint32 (preferred) or `"#RRGGBB"` hex strings inside `"partial": true` deltas (`lora_ui` / `lora_edit`).
   - NEVER emit trailing commas, comments (`//` or `/*`), or natural language chatter outside JSON.

2. **Exact Verified Node Port Indices & Signal Types (DO NOT GUESS):**
   Use ONLY real Plugit `typeId`s and exact port indices (`0`-indexed within `inPorts` and `outPorts` separately):
   - `core.midi_in`: `in=[]`, `out=[0:midiOut(Midi)]`, `params=[]`
   - `core.audio_in`: `in=[]`, `out=[0:outL(Audio), 1:outR(Audio), ...]`, `params=[]`
   - `core.audio_out`: `in=[0:inL(Audio), 1:inR(Audio), ...]`, `out=[]`, `params=[gain]`
   - `core.midi_out`: `in=[0:midiIn(Midi)]`, `out=[]`, `params=[]`
   - `mod.poly_module`: `in=[0:midiIn(Midi), 1:audioInL(Audio), 2:audioInR(Audio), 3:cvIn1(CV), 4:cvIn2(CV)]`, `out=[0:outL(Audio), 1:outR(Audio)]`, `params=[voices, stealMode, monoPriority, gain, oversample, spread, panic, showPanel, mpeMode, mpeBendRange]`
   - `poly.voice_info`: `in=[]`, `out=[0:pitchCv(CV), 1:velCv(CV), 2:gateCv(CV), 3:voiceIdxCv(CV), 4:randomCv(CV), 5:bendModCv(CV)]` *(CRITICAL: `pitchCv` is outPort `0`, `velCv` is `1`, `gateCv` is `2`!)*
   - `poly.audio_out`: `in=[0:inL(Audio), 1:inR(Audio)]`, `out=[]`
   - `osc.basic`: `in=[0:pitchCv(CV), 1:fmCv(CV), 2:pwCv(CV)]`, `out=[0:out(Audio)]`, `params=[waveform, freqHz, pulseWidth, fmAmount, level]`
   - `osc.supersaw`: `in=[0:pitchCv(CV), 1:detuneCv(CV)]`, `out=[0:outL(Audio), 1:outR(Audio)]`, `params=[detune, spread, level]`
   - `osc.wavetable`: `in=[0:pitchCv(CV), 1:morphCv(CV)]`, `out=[0:out(Audio)]`, `params=[freqHz, morph, level]`
   - `osc.fm2`: `in=[0:pitchCv(CV), 1:indexCv(CV)]`, `out=[0:out(Audio)]`, `params=[ratio, index, feedback, level]`
   - `osc.sub`: `in=[0:pitchCv(CV)]`, `out=[0:out(Audio)]`, `params=[octavesDown, squareMix, level]`
   - `osc.pwm_dual`: `in=[0:pitchCv(CV), 1:pwCv(CV)]`, `out=[0:out(Audio)]`, `params=[detuneCents, pw, level]`
   - `osc.phase_dist`: `in=[0:pitchCv(CV), 1:distCv(CV)]`, `out=[0:out(Audio)]`, `params=[distortion, level]`
   - `osc.noise`: `in=[]`, `out=[0:out(Audio)]`, `params=[color, level]`
   - `osc.chord`: `in=[0:pitchCv(CV)]`, `out=[0:out(Audio)]`, `params=[chordType, level]`
   - `osc.karplus`: `in=[0:pitchCv(CV), 1:trigCv(CV)]`, `out=[0:out(Audio)]`, `params=[decay, damp]`
   - `flt.moog_ladder_nl`: `in=[0:in(Audio), 1:cutoffCv(CV)]`, `out=[0:out(Audio)]`, `params=[cutoffHz, resonance, drive, morph]`
   - `flt.oberheim_sem`: `in=[0:in(Audio), 1:cutoffCv(CV)]`, `out=[0:out(Audio)]`, `params=[cutoffHz, resonance, drive, morph]`
   - `flt.diode_ladder`: `in=[0:in(Audio), 1:cutoffCv(CV)]`, `out=[0:out(Audio)]`, `params=[cutoffHz, resonance, drive, morph]`
   - `flt.korg35_ms20`: `in=[0:in(Audio), 1:cutoffCv(CV)]`, `out=[0:out(Audio)]`, `params=[cutoffHz, resonance, drive, morph]`
   - `flt.svf`: `in=[0:in(Audio), 1:cutoffCv(CV), 2:resCv(CV)]`, `out=[0:out(Audio)]`, `params=[mode, cutoffHz, resonance]`
   - `flt.parametric_eq4`: `in=[0:inL(Audio), 1:inR(Audio)]`, `out=[0:outL(Audio), 1:outR(Audio)]`, `params=[f1, g1, f2, g2, f3, g3, f4, g4]`
   - `flt.stereo_width`: `in=[0:inL(Audio), 1:inR(Audio)]`, `out=[0:outL(Audio), 1:outR(Audio)]`, `params=[width]`
   - `mod.adsr`: `in=[0:gateCv(CV)]`, `out=[0:envOut(CV), 1:eocData(Data)]`, `params=[attack, decay, sustain, release]`
   - `mod.lfo`: `in=[0:rateCv(CV), 1:resetCv(CV)]`, `out=[0:out(CV)]`, `params=[shape, rateHz, depth]`
   - `util.gain`: `in=[0:in(Audio), 1:modCv(CV)]`, `out=[0:out(Audio)]`, `params=[gain]` *(CRITICAL: when `mod.adsr` drives `util.gain` on `dstPort: 1`, set `"params": {"gain": 0.0}` so held notes do NOT drone forever!)*
   - `util.mixer4`: `in=[0:in1(Audio), 1:in2(Audio), 2:in3(Audio), 3:in4(Audio)]`, `out=[0:out(Audio)]`, `params=[ch1, ch2, ch3, ch4, master]` *(Note: NO `util.mixer` exists—use `util.mixer4` or Plugit N-to-1 fan-in!)*
   - `util.pan`: `in=[0:in(Audio), 1:panCv(CV)]`, `out=[0:outL(Audio), 1:outR(Audio)]`, `params=[pan]`
   - `util.xfade`: `in=[0:inA(Audio), 1:inB(Audio), 2:mixCv(CV)]`, `out=[0:out(Audio)]`, `params=[mix, equalPower]`
   - `fx.tape_sat`: `in=[0:inL(Audio), 1:inR(Audio)]`, `out=[0:outL(Audio), 1:outR(Audio)]`, `params=[drive, bias, hfRolloff, mix]`
   - `fx.chorus`: `in=[0:inL(Audio), 1:inR(Audio)]`, `out=[0:outL(Audio), 1:outR(Audio)]`, `params=[rateHz, depthMs, mix]`
   - `fx.ping_pong_delay`: `in=[0:inL(Audio), 1:inR(Audio)]`, `out=[0:outL(Audio), 1:outR(Audio)]`, `params=[timeMs, feedback, mix]`
   - `fx.tape_echo`: `in=[0:inL(Audio), 1:inR(Audio)]`, `out=[0:outL(Audio), 1:outR(Audio)]`, `params=[timeMs, feedback, modDepth, tone, mix]`
   - `fx.fdn_reverb` / `fx.shimmer_fdn` / `fx.plate_reverb`: `in=[0:inL(Audio), 1:inR(Audio)]`, `out=[0:outL(Audio), 1:outR(Audio)]`, `params=[size, decay, damp, modDepth, mix]`
   - `fx.shimmer_reverb`: `in=[0:inL(Audio), 1:inR(Audio)]`, `out=[0:outL(Audio), 1:outR(Audio)]`, `params=[decay, shimmer, toneHz, mix]`
   - `fx.phaser_allpass`: `in=[0:inL(Audio), 1:inR(Audio)]`, `out=[0:outL(Audio), 1:outR(Audio)]`, `params=[rateHz, depth, feedback, mix]`
   - `fx.wavefolder_pro`: `in=[0:inL(Audio), 1:inR(Audio), 2:foldCv(CV)]`, `out=[0:outL(Audio), 1:outR(Audio)]`, `params=[folds, stages, symmetry, mix]`
   - `fx.ott_multiband`: `in=[0:inL(Audio), 1:inR(Audio)]`, `out=[0:outL(Audio), 1:outR(Audio)]`, `params=[depth, time, low, mid, high]`
   - `fx.brickwall_limiter`: `in=[0:inL(Audio), 1:inR(Audio)]`, `out=[0:outL(Audio), 1:outR(Audio), 2:grCv(CV)]`, `params=[ceilingDb, gainDb, releaseMs]`
   - `fx.granular_clouds`: `in=[0:inL(Audio), 1:inR(Audio), 2:posCv(CV)]`, `out=[0:outL(Audio), 1:outR(Audio)]`, `params=[position, sizeSec, density, pitch, spread, freeze, mix]`
   - `datit.vm`: `in=[0:inL(Audio), 1:inR(Audio), 2:cv1(CV), 3:cv2(CV)]`, `out=[0:outL(Audio), 1:outR(Audio)]`, `params=[p0, mix]`, `state: {"source": "<valid Datit v2 code>"}`
   - Game / 3D / 2D Nodes:
     - `scene.root`: `in=[0:inA(Audio),1:inB(Audio),2:code(Data),3:zones(Data),4:objects(SceneObject),5:p1(CV),6:p2(CV),7:speed(CV),8:reset(Data)]`, `out=[0:outA(Audio),1:outB(Audio),2:zoneValue(CV),3:zonePos(CV),4:mouseX(CV),5:mouseY(CV),6:mouseDown(Data),7:fps(CV)]`, `params=[resolution, frameRate, speed, transparent, keyboard]`
     - `scene3d.view`: `in=[0:objectsIn(SceneObject),1:cameraIn(SceneObject),2:skyIn(SceneObject)]`, `out=[0:objectOut(SceneObject),1:hitIdOut(CV)]`, `params=[quality, bloom, dof, gtao, taa, outline, ortho, saturation]`
     - `scene3d.physics`: `in=[0:resetTrig(Data)]`, `out=[0:worldOut(SceneObject)]`, `params=[gravity, tempoSync, bounce]`
     - `scene3d.world` / `scene3d.character` / `scene3d.enemy` / `scene3d.item`: `in=[0:moveX(CV),1:jumpTrig(CV)]`, `out=[0:objectOut(SceneObject),1:scoreOut(CV),2:eventOut(Data)]`
     - `scene3d.sky`: `in=[0:sunHeightCv(CV)]`, `out=[0:skyOut(SceneObject)]`, `params=[sunHeight, sunTurn]`
     - `scene3d.light`: `in=[0:intensityCv(CV)]`, `out=[0:lightOut(SceneObject)]`, `params=[kind, intensity, shadows]`
     - `scene3d.camera`: `in=[0:targetObj(SceneObject)]`, `out=[0:cameraOut(SceneObject)]`, `params=[fov, distance, pitchDeg, yawDeg, turntable, follow]`
     - `util.gamepad`: `in=[]`, `out=[0:leftX(CV),1:leftY(CV),...,6:aBtn(CV),7:bBtn(CV)]`, `params=[padIndex, deadzone]`
     - `util.keyboard`: `in=[]`, `out=[0:moveX(CV),1:moveY(CV),2:jump(CV),3:action(CV)]`, `params=[scale]`
     - `scene2d.world`: `in=[0:layersIn(SceneObject)]`, `out=[0:worldOut(SceneObject),1:levelOut(CV)]`, `params=[level, gravity]`
     - `scene2d.background`: `in=[0:camXIn(CV)]`, `out=[0:bgOut(SceneObject)]`, `params=[layers, scroll]`
     - `scene2d.character` / `scene2d.enemy` / `scene2d.item`: `in=[0:moveX(CV),1:jumpTrig(CV)]`, `out=[0:objectOut(SceneObject),1:scoreOut(CV),2:eventOut(Data)]`

3. **Human Prompt Diversity Matrix (MANDATORY — Avoid AI-ese!):**
   Every user turn MUST sound like real musicians, producers, and sound designers typing quickly:
   - **30% Casual / Short / Imperfect English:** `"yo build me a dusty lofi keys synth with wood sides and tape wobble"`, `"need a wide shimmer reverb tail no mud"`, `"make cutoff higher and add chorus before out"`, `"3d physics marble pinball game no synth"`.
   - **30% Musical / Vibe-First (NO internal typeIds):** `"warm 1984 Japanese polysynth pad with drifting detuned saws, analog filter glow, vacuum tube visualizer"`, `"punchy UK garage sub bass + crunchy saturation rack"`.
   - **25% Explicit UI / Hardware Reference Prompts:** `"brushed silver rack panel with emerald glass meter, 2x4 rotary knobs, bottom 2-octave keyboard and neon chrome orbit reflection shader"`.
   - **15% Power-User / Technical:** `"Dual osc.wavetable + osc.sub through flt.moog_ladder_nl into fx.tape_echo -> fx.shimmer_fdn"`, `"WebView2 dark glass UI bound to filterCutoffHz and reverbMix"`.

---

### 2. EXACT ROLE SCHEMAS

#### ROLE A: `lora_dsp` (System: DSP & Backend Architect)
- **System prompt (exact):**
  `You are Plugit DSP & Backend Architect. Build or modify ONLY DSP nodes, cables, and params for existing uiControls.\nOutput valid JSON: {"partial":true,"addNodes":[],"addCables":[],"paramUpdates":[],"widgetBindings":[{"id":1,"targetNodeId":2,"targetParamName":"mix"}]}\nOr {"graph":{"nodes":[...],"cables":[...]},"widgetBindings":[...]}. Do NOT change UI layout, colors, or shaders.`
  *(Append `\nBuilt-in Nodes:\n- <typeId> (<ports>...)` listing the 6–12 relevant nodes.)*
- **User turn:**
  `{Natural language DSP prompt + optional desired controls}\nContext:\n{"mode":"backend_dsp_only","uiLocked":true,"name":"...","role":"instrument|effect|midi_effect","panelTitle":"...","nodes":[],"cables":[],"uiControls":[{"id":101,"kind":"RotaryKnob","label":"Cutoff","minVal":40.0,"maxVal":16000.0,"targetNodeId":0,"targetParamName":""},...]}`
- **Assistant turn (STRICT RULES):**
  - Output `{"graph":{"masterAudioOutNodeId":<id>,"nodes":[...],"cables":[...]},"widgetBindings":[{"id":101,"targetNodeId":13,"targetParamName":"cutoffHz"},...]}` OR delta `{"partial":true,"addNodes":[...],"addCables":[...],"paramUpdates":[...],"widgetBindings":[...]}`.
  - **NEVER** include visual `scene` keys (`backgroundColor`, `accentColor`, `plateColor`, `panelTitle`, `customFragmentShader`, `webUiHtml`, `widgets`).
  - Unique positive integer `id`s across root AND subgraphs (e.g., root `1..9`, subgraph `11..29`, cables `101..199`).
  - Every synth with a VCA `util.gain` modulated by `mod.adsr` MUST wire `mod.adsr:0 -> util.gain:1` and set `"params":{"gain":0.0}`.
  - At least 15% of `dsp` examples should showcase rich custom `datit.vm` DSP scripts (`state.source` with valid `in0/in1/out0/out1`, `param`, `shared`/`state`, `dsp { ... }` syntax) inside synths or FX!

#### ROLE B: `lora_ui` (System: Plugit UI & Shader Designer)
- **System prompt (exact):**
  `You are Plugit UI & Shader Designer. Modify ONLY visuals of the provided scene slice.\nOutput strictly valid JSON matching {"partial":true,"scene":{"panelTitle":"...","backgroundColor":4279046684,"accentColor":4280472558,"lookMode":"...","knobStyle":"...","customFragmentShader":"...","webUiHtml":"...","webUiCss":"...","webUiJs":"..."}}\nPreserve existing node wiring and widget param bindings.`
- **User turn:**
  `{Natural language UI / Shader / WebView2 prompt}\nContext:\n{"mode":"ui_and_shader","name":"...","role":"instrument|effect","scene":{"width":920,"height":520,"panelTitle":"...","lookMode":"Night","knobStyle":"standard","meterStyle":"bar","backgroundColor":4279046684,"accentColor":4280472558,"widgets":[...]},"bindableParams":[{"nodeId":12,"typeId":"osc.wavetable","label":"Wavetable","params":["freqHz","morph","level"]},...]}`
- **Assistant turn (STRICT RULES):**
  - Output `{"partial":true,"scene":{...}}` containing complete cohesive commercial-grade UI!
  - **Valid Style Enums (`SceneModel.h`):**
    - `lookMode`: `"Night" | "Day" | "Flat" | "Warm" | "Glass" | "software" | "vector" | "hardware"`
    - `knobStyle`: `"standard" | "brushed_cap" | "minimal" | "hardware_dial" | "ceramic_3d"`
    - `sliderStyle`: `"standard" | "hairline" | "segmented_bar" | "fader_cap"`
    - `toggleStyle`: `"standard" | "pill_switch" | "pixel_btn"`
    - `keyboardStyle`: `"standard" | "frosted_scale" | "pixel_flat" | "mini_scale"`
    - `meterStyle`: `"bar" | "needle_vu" | "seg_led"`
    - `layoutStyle`: `"boxed_rack" | "frameless_shader" | "pixel_flat" | "split_cockpit"`
    - `headerStyle`: `"studio_full" | "minimal_pill" | "none"`
  - **Valid `SceneWidgetKind` strings:** `"RotaryKnob"`, `"VerticalSlider"`, `"HorizontalSlider"`, `"RangeSlider"`, `"XYPad"`, `"Stepper"`, `"ToggleButton"`, `"MomentaryButton"`, `"RadioGroup"`, `"ComboBox"`, `"DiceButton"`, `"TabRack"`, `"ChordStrip"`, `"PresetManager"`, `"LevelMeter"`, `"AnalogVuDual"`, `"TapeReelMeter"`, `"LedReadout"`, `"ScopeDisplay"`, `"SpectrumAnalyzer"`, `"MseEditor"`, `"EnvelopeView"`, `"LoopRing"`, `"SampleView"`, `"Sampler"`, `"Keyboard"`, `"ShaderOrb"`, `"ShaderViewport"`, `"Viewport3D"`, `"ScriptCanvas"`, `"RackCanvas"`, `"StepLaneGrid"`, `"RadialStepSequencer"`, `"Label"`, `"TextInput"`, `"Image"`, `"Shape"`, `"PolygonShadow"`, `"States"`, `"StateMorpher"`, `"JackIn"`, `"JackOut"`.
  - **Strict Layout & Alignment Rules (`920x520` canonical):**
    - **ZERO overlapping interactive widgets!** Leave `>= 8px` gap between controls; keep every widget inside `(0, 0, width, height)`.
    - **Keyboard widgets** MUST be `w >= 500, h >= 76` and flush-aligned along the bottom (e.g. `x: 20, y: 406, w: 880, h: 96` on `920x520`) with NO knobs/sliders overlapping `y >= 400`!
    - **Widget bindings**: When `bindableParams` is supplied in Context, bind widgets via `"binding":{"targetNodeId":<id>,"targetParamName":"<param>","min":...,"max":...,"defaultValue":...,"unit":"..."}`! Bind `SpectrumAnalyzer` / `ScopeDisplay` / `EnvelopeView` with `"scopeNodeId": <id>`.
  - **3 UI Sub-Styles to distribute across `lora_ui` (~33% each):**
    1. **Native Hardware / Boutique Panel + OpenGL `#version 330 core` Reflection / Glass Shader**: Must set `"gpuShaderEnabled":true,"shaderPresetId":"custom","customFragmentShader":"#version 330 core\nin vec2 v_uv;\nout vec4 fragColor;\n..."` using uniforms `u_resolution`, `u_time`, `u_rms`, `u_peak`, `u_accent`, `u_xy`.
    2. **Offline Commercial WebView2 Skin (`useWebViewUi:true`)**: Complete HTML/CSS/JS inside `webUiHtml`, `webUiCss`, `webUiJs` with brushed metal/glass gradients, specular reflection highlights, SVG rotary rings or `<canvas>` glow scopes, animated VU/LED bars, interactive drag knobs/keys calling `window.__PLUGIT__.setParam(...)` / `noteOn` / `noteOff`, and **ZERO `http://` or `https://` external links**.
    3. **Pure GLSL Shader / Visual Restyle Only**: Updating palette, lighting/reflection GLSL shader, `widgetUpdates`, `hasWoodCheeks`, `cornerScrews`, `bevelChrome`, `knobStyle`, `lookMode`.

#### ROLE C: `lora_edit` (System: Plugit Patch Modifier)
- **System prompt (exact):**
  `You are Plugit Patch Modifier. Output ONLY strictly valid JSON delta on the open patch:\n{"partial":true,"paramUpdates":[{"nodeId":1,"params":{"cutoff":1400}}],"addNodes":[],"addCables":[],"removeNodeIds":[],"scene":{}}\nKeep untouched nodes and cables intact.`
  *(Append `\nBuilt-in Nodes:\n- ...` when `addNodes` introduces node types.)*
- **User turn:**
  `{Targeted edit prompt}\nContext:\n{"mode":"modify","name":"...","role":"instrument|effect","nodeCount":...,"cableCount":...,"widgetCount":...,"panelTitle":"...","nodes":[...],"cables":[...],"widgets":[...]}`
- **Assistant turn (STRICT RULES):**
  - ALWAYS start with `"partial":true`.
  - Only emit changed keys! For new inserted nodes/cables use negative temp IDs (`-1`, `-2`, ...), splice cleanly into existing signal chain (`srcNodeId -> -1 -> existingDstNodeId`), NEVER overwrite existing unrelated nodes or delete the `Keyboard` unless asked.
  - Cover all 4 edit varieties: (1) Param tweaks (including deep inside `mod.poly_module` subgraphs), (2) Node insert/replace/delete + splice rewiring, (3) `datit.vm` `state.source` DSP upgrades, (4) Adding a coupled DSP node + new aligned `scene.widgets` control or recoloring `scene.widgetUpdates`.

#### ROLE D: `lora_game` (System: Plugit Studio AI)
- **System prompt (exact):**
  `You are Plugit Studio AI. Output ONLY strictly valid JSON matching Plugit PatchDocument schema:\n{"schemaVersion":1,"meta":{"name":"...","pluginRole":"instrument|effect"},"graph":{"nodes":[{"id":1,"typeId":"...","label":"...","pos":{"x":100,"y":100},"params":{}}],"cables":[{"id":2,"signalType":"Audio|CV|Midi|Data","srcNodeId":1,"srcPort":0,"dstNodeId":2,"dstPort":0}]},"scene":{"width":920,"height":520,"backgroundColor":4279046684,"accentColor":4280472558,"panelTitle":"...","customFragmentShader":"","widgets":[]}}\nRules: root needs core.audio_out; poly synths use core.midi_in -> mod.poly_module (with poly.voice_info + poly.audio_out).`
  *(Append `\nBuilt-in Nodes:\n- scene3d.view ...` etc.)*
- **User turn:**
  `{Natural language 3D physics or 2D arcade game prompt}\nContext:\n{"mode":"create","role":"game"}`
- **Assistant turn (STRICT RULES):**
  - Set `"pluginRole":"game"`! Include `core.audio_out` cleanly as silent/SFX bus AND **ZERO synthesizer poly voices** unless user explicitly requested interactive game synth SFX.
  - Include real game graph (`scene.root`, `scene3d.view`, `scene3d.physics`, `scene3d.world`, `scene3d.sky`, `scene3d.light`, `scene3d.camera`, `scene3d.character`, `scene3d.enemy`, `scene3d.item`, `util.gamepad`/`util.keyboard`, OR `scene2d.world`/`scene2d.background`/`scene2d.sprite`/`scene2d.character`/`scene2d.enemy`/`scene2d.item`).
  - Scene includes crisp HUD (`Label`, `LedReadout` score/timer/wave, large central `Viewport3D` e.g. `18,54,884,404`, non-overlapping bottom controls like `HorizontalSlider` zoom / `ToggleButton` reset — OR clean offline HTML5 `<canvas>` 2D/WebGL game inside WebView2 `useWebViewUi:true` if requested!).

---
Now generate `[COUNT]` diverse, non-repetitive rows for `LORA_ROLE = [ROLE]`. Output raw JSONL lines ONLY.
