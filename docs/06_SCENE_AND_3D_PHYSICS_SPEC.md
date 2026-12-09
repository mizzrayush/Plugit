# 06 — Node-Based Scene 2D, 3D PBR, Composable Surface, Jolt Physics, Spatial Audio & Game Worlds Spec

This document specifies the exact architecture, pin/parameter contracts, GPU pipelines, Jolt Physics bridge, spatial acoustics, and 2D/3D game-world serialization implemented inside **`plugit_runtime`** (so Studio Perform Mode and Direct-Exported VST3/CLAP plugins behave identically).

---

## 1. Graphics Architecture & Render Pipeline (`plugit_runtime/gfx/`)

### A. Multi-Backend Abstraction (`GfxBackend`)
| Backend | Platform / Context | Capabilities |
|---|---|---|
| `OpenGL3Core` | Windows / Linux (`juce::OpenGLContext`) | GL 3.3+, float ping-pong `#pass A/B/Image` FBOs, `glDrawElementsInstanced` (`4096` clones), `16` shadow depth maps, `4` planar reflection FBOs, `ShaderCache v1` |
| `MetalParity` | macOS (`NSView` / Metal) — **not built**: the product is Windows-only ([`ADR-013`](adr/ADR-013-phase7-windows-only-product-scope.md)) | Identical PBR/Surface/Post-FX uniform layout & multipass FBO pipeline |
| `SoftwareFallback` | Headless CI / `pluginval` / Non-GPU | Deterministic 2D/UI control layout, raycast physics bounds, zone event dispatch, software gradient/wave fallback |

### B. GLSL Multipass (`Scene`) Execution Order per Frame (`30` or `60` fps)
1. **Drain `VisualTelemetryBridge` (Wait-Free):** Copy latest `u_rms` (L/R), `u_peak` (L/R), `u_correlation`, **`iWave` (`4096 x 2` float PCM texture: row 0 `In A`, row 1 `In B`)**, `u_fft[64..256]` logarithmic spectrum bands, and `u_cv[0..15]` plus `P1..P60` smoothed uniforms.
2. **Execute `#pass A` -> `BufferA_next`** (binds `iBufferA` / `iBufferB` prior frames, `iImage0`, `iImage1`, `iWave`, `iChannel0/1`).
3. **Execute `#pass B` -> `BufferB_next`** (reads `iBufferA` and `iBufferB`).
4. **Execute `#pass Image`** (composites final 2D shader layer, auto-displaying `iBufferA` if `#pass A`/`B` exist without `#pass Image`; optional `Transparent` alpha background).
5. **Render 2D Primitive Graph (`Scene Group` .. `Scene Path`) & `Scene Controls` (`Knob..XYPad`)** using signed-distance / triangle batching (`Percent | Pixels`, `Trail` accumulation FBO fading at configurable `0..10s` decay!).
6. **Render Interactive Zones (`Show Zones` / `Edit Zones` overlay)** and **3D Transform Gizmos (`Edit Objects` Move/Rot XYZ)** when enabled in Editor (all GPU/Scene rendering pauses automatically when window/plugin editor is hidden or minimized).

### C. Disk `ShaderCache v1` Binary Persistence
- Location: `<AppData>/Plugit/ShaderCache/v1/<sha256_source>_<gpu_slug>.bin` + `manifest.json`.
- Stores `glGetProgramBinary` format + blob on first compile; invalidates gracefully if GL driver string changes.

---

## 2. `Scene` Root & 2D Primitive / Script Specifications

### A. `scene.root` Complete Pin Contract
| Direction | Pin Name | Type | Description |
|---|---|---|---|
| **In** | `In A`, `In B` | `Audio` | Stereo audio signal fed to `iWave`, `u_fft`, meters & `Scene Wave` |
| **In** | `Code` | `Data` (Text) | Live GLSL source from dedicated **`Shader Code`** node (w/ `.glsl` watcher + `Variables` sheet) or `Scene` header `Edit Code`; displays copyable compile error + exact line number directly on node |
| **In** | `Zones` | `Data` (JSON) | Array (`<= 32`) supporting **8 zone types (`knob`, `slider`, `button`, `toggle`, `radio`, `XY`, `rotate`, `drag`)** + daisy-chained `Scene Zone` adding dynamic named outputs on `Scene` |
| **In** | `Set` | `Data` (JSON) | Partial property update `{objectId, x, y, rot, scale, color, text, visible}` |
| **In** | `Objects` | `SceneObject` | Composed tree from `Scene Group` / `Scene 3D View` / `Scene Controls` / 2D shapes |
| **In** | `P1` .. `P60` | `CV` / `Data` | 60 scalar uniforms bound directly inside GLSL (`uniform float u_p[60];`) & Scene properties |
| **In** | `Speed`, `Reset` | `CV`, `Data` | Animation time multiplier & simulation/trail reset trigger |
| **Out** | `Out A`, `Out B` | `Audio` | Clean pass-through stereo audio |
| **Out** | `Zone Output`, `Zone Value`, `Zone Name` | `CV` / `Data` | Emits selected interactive zone state & identifier on pointer interaction |
| **Out** | `Label Text` | `Data` | Hover/focused zone or hovered `Scene Control` dynamic readout string |
| **Out** | `Mouse X`, `Mouse Y`, `Mouse Down`, `Wheel`, `FPS` | `CV` / `Data` | Normalized `[0..1]` pointer coords, click gate, scroll delta, live frame rate |

### B. `Script` Retained-Mode Scene Graph **`1`-Indexed `canvas(1..8)` / `scene(1..8)` API (`script.canvas_js`)**
- Runs on **1 dedicated worker thread per Script node** (`2s` top-level & `onStart` cap; persistent project-saved `state` object; `out(n, val)`, `print()`, `time()`, `Copy as Script`, `Edit Full Size` + `Esc`):
  - **Canvas Methods & Custom Classes:** `c.size(w, h, fit)`, `c.background(col)`, `c.showCode(on)`, `c.clear()`, `c.find(id)`, `c.on`/`off`, `c.theme({...})`, **`c.add(Kind, {...})`** + **`canvas.Component`** (`build()`, `draw()`, `set(v)`).
  - **2D Makers, Sprite Sheets, Gradients & Masking:** `rect`, `circle`, `line`, `arc`, `polygon`, `polyline`, `triangle`, `star`, `ngon`, `image` (`frameW`, `frameH`, `frame`), `group` (`reveal`/`revealFrom` wipe mask, max `8` trails/Scene), linear/radial/conic gradients + procedural `stripes/dots/checker/grid/noise` patterns, CSS units (`"calc(50%w + 10)"`), up to **`65,536` animations** (`18` easings), `13` pointer/anim events, declarative zero-code `bind`, plus **`c.meter`**, **`c.steps`**, **`c.select`**.
  - **3D & 2D Game Script Extensions:** `c.view3d` makers (`box/sphere/cylinder/cone/torus/plane/mesh/light/group/clones/particles/join/subdivide/displace/fog/sound/listener/zone`) + **`v.ray(from, to)`** + `o.push/velocity/body/restart`; `tilemap` 10 procedural `shape`s; `gamepad(n).kind`; `save.slots()`.

### C. Scene Controls & Custom Replaceable Sub-Objects
All 7 controls (`scene.knob`, `scene.slider`, `scene.button`, `scene.toggle`, `scene.menu`, `scene.game_menu`, `scene.xy_pad`) emit normalized `[0..1]` or scaled CV + `Data` change/click events AND expose typed `SceneObject` override pins (`Body`, `Pointer`, `Track`, `Fill`, `Thumb`). If unwired, clean hardware-vector defaults draw automatically; if wired, child `Scene Group`/`Path`/`Polygon`/`Image` sub-trees inherit normalized rotation/translation transforms!
- **`scene.button` (`Glissando Group`):** Assigning shared integer group ID (`1..16`) lets dragging mouse across sibling buttons smoothly exit the previous key and trigger the newly entered button — ideal for ribbon keyboards, chord strips, and drum pads!

---

## 3. 3D PBR Engine, Composable `Surface` Shaders & Modifiers

### A. `scene3d.view` Post-Processing Stack (Up to `4096 x 4096`)
| Feature | Parameters / Range | Technical Implementation |
|---|---|---|
| **Render Quality** | `High` / `Balanced` / `Low` | Scales MSAA/TAA history, shadow map resolution (`2048/1024/512`), and SSAO tap counts |
| **Bloom** | `Threshold`, `Intensity`, `Radius` | 5-level dual-filter Kawase downsample/upsample HDR bloom pyramid |
| **Depth of Field (`DoF`)** | `Focus Blur`, `Focus Distance`, **`Tilt-Shift`** | Circle-of-confusion depth gather + linear/band Tilt-Shift blur mask |
| **Ambient Occlusion (`AO`)** | `Strength`, `Radius`, `Bias` | Screen-space GTAO horizon-based occlusion pass |
| **Temporal AA (`TAA`)** | `On / Off`, `Feedback 0.85..0.96` | Halton `(2,3)` sub-pixel jitter + velocity-clamped YCoCg neighborhood reprojection |
| **Edge `Outline`** | `Thickness`, `Threshold`, `Color` | Sobel depth + view-normal discontinuity cel outline pass |
| **Color Grading** | `Saturation`, `Contrast`, `Warmth`, `Vignette` | Final ACES Filmic tone-mapping + lift/gamma/gain + radial vignette |
| **Planar `Mirror`** | Up to `4` reflective surfaces per view | Stencil-masked reflected camera pass (`Scene 3D Shape` -> `Mirror: true`) |
| **Projected 3D Labels** | `Hide Labels Behind: true/false` | World-to-screen projection w/ depth-buffer occlusion test fading labels behind meshes |

### B. 17 Factory `Scene 3D Material` Presets
Calibrated Metallic/Roughness/IOR/Clearcoat/Transmission PBR presets available inside the Material Browser with interactive preview sphere:
`Gold`, `Silver`, `Chrome`, `Copper`, `Brass`, `Iron`, `Plastic`, `Rubber`, `Glass` (screen-space refraction/Fresnel transmission), `Ceramic`, `Wood`, `Marble`, `Bricks`, `Tiles`, `Concrete`, `Neon` (emissive glow driving Bloom), `Lamp` (warm area glow).

### C. Composable GPU `Surface` Graph Compiler (`<= 32` Ops, `<= 4` Samplers)
Instead of writing raw GLSL per object, `surface.*` nodes (`Value`, `Coordinates`, `Mapping`, `Texture`, `Noise`, `Fresnel`, `Math`, `Mix`) wire into `Scene 3D Material` (`Base Color`, `Roughness`, `Metallic`, `Normal Bump`, `Emission`, `Displace`):
1. Message Thread flattens the DAG into a deterministic linear **GPU Instruction Array** (`SurfaceOp[32]`, each `{ opCode, arg0, arg1, arg2, outReg }`) + up to `4` bound 2D texture slots.
2. Evaluates cleanly inside the unified PBR fragment shader (no runtime GLSL string stitching failures!).
3. **`surface.noise` Modes:** `Value 3D`, `Fractal fBm` (octaves `1..8`, roughness, lacunarity), `Ridged Multifractal`, `Voronoi Distance`, `Voronoi Cells` (random cell ID/color), `Voronoi Edges` (true bevelled border distance across 3x3x3 = `27`-cell neighborhood).
4. **`surface.texture` Projections:** `UV` (mesh texcoords), `Planar XY` (orthographic projection), and seamless **`Triplanar World`** (blends X/Y/Z projections weighted by `pow(abs(worldNormal), sharpness)` eliminating UV seams on joined/displaced SDF shapes!).

### D. Geometry Modifiers, Instancing & Particles
- **`scene3d.model` (`.obj` + `.gltf`/`.glb`):** Supports embedded base64/external PBR textures, node hierarchy, **skeletal skinning (max 128 bones/mesh), animation clip selector, playback speed, and phase CV scrubbing**.
- **`scene3d.clones`:** `Line`, `Grid`, `Circle`, `Spiral`, `Sphere`, `Random` up to **`4,096` instanced draws**, per-instance progressive color/scale/rotation + **`Spectrum` Height Pin** directly displacing clone Y-scale/emission from `u_fft` bands!
- **`scene3d.join`:** Async background mesh worker computing signed-distance booleans (**`Merge`**, **`Blend Smooth`**, **`Intersect`**, **`Cut`**) via Dual Contouring / Marching Cubes, publishing fresh indexed VAOs cleanly without UI stalls.
- **`scene3d.particles`:** `32,768` default / `131,072` max instances (`Sphere | Box | Sprite PNG | Model OBJ`), `Burst` Data triggers, continuous rate, curl turbulence, gravity, drag, size-over-life & gradient curves.

---

## 4. Multi-Threaded Jolt Physics & `Orbits` / `Pendulum` Execution Contract

### A. `scene3d.physics` Fixed-Timestep & `Tempo` Sync
- Linked directly into `plugit_runtime` via pinned Jolt Physics CMake `FetchContent`.
- Default mode: **`60 Hz` deterministic physics tick** (`dt = 1/60s`) with accumulator catchup (clamped `maxSubSteps = 4` to prevent spiral-of-death on OS lag).
- **`Tempo` Sync Mode:** Scales physics step delta proportionally to `(hostBPM / 120.0)` when `Tempo > 0`, keeping swinging pendulums (`scene3d.joint` Hinges) and harmonic orbital sweeps phase-locked to DAW bars & beats!

### B. `scene3d.body` & `scene3d.joint` Real-Time Event Contract
- Up to **`65,536` physics bodies** (`Static | Dynamic | Kinematic`), configurable `Bounce`, `Friction`, `Mass`, `Push` impulse trigger, **`Sensor`** (trigger volume without physical impulse), **`Upright`** (locks pitch/roll for actors), and **`Fast CCD`** (swept linear cast preventing high-speed ball/bullet tunneling).
- **6 Joint Types (`Hinge`, `Spring`, `Rope`, `Ball`, `Fixed`, `Slider`)** with angular/linear limits, stiffness/damping, `Motor` target velocity/torque, and live outputs **`Value`** (radian angle / extension distance) + **`Speed`**.
- **Lock-Free `PhysicsToAudioRing`:** Physics job worker writes `{ bodyOrJointId, eventType: Hit|Threshold|State, value, strength, sampleFraction }` into a fixed capacity `4096`-slot SPSC lock-free ring drained by `ScenePhysicsBridgeNode` in `plugit_core` at every `64`-sample `executeSubBlock()` (`0` heap allocs, `0` mutexes!).

---

## 5. Spatial 3D Audio Engine (`scene3d.sound`, `listener`, `reverb_zone`)

1. **Distance Attenuation & Air Absorption:** Inverse/Linear/Exponential distance falloff + physical HF attenuation above `4 kHz` proportional to distance (`airAbsorption`).
2. **Physical Doppler (`343 u/s`):** Computes radial relative velocity $v_{\text{rel}}$ along source-listener ray -> smooth fractional delay-line pitch factor $\frac{343}{343 + v_{\text{rel}}}$ clamped cleanly to `[0.25x, 4.0x]`.
3. **Jolt Geometry Occlusion Raycast:** Fires single raycast from Listener to `Scene 3D Sound`; intervening `Static` colliders attenuate direct dry gain and engage a resonant 12 dB/oct occlusion LPF (`20000 Hz -> 900 Hz`) smoothly over `30 ms`.
4. **Binaural `Headphones` HRTF Mode:** Combines geometric azimuth **ITD (`0 .. 0.66 ms` fractional delay on contralateral ear)** + **ILD (high-shelf head-shadow filter up to `-9 dB` above 1.2 kHz)** + subtle front/back elevation cue!
5. **`30 Hz` Headless Audio-Only Update Timer:** Driven cleanly by `PlugitAudioProcessor` so spatial sound trajectories, Doppler, and `Reverb Zone` fades continue running even when the DAW GUI editor is closed.

---

## 6. No-Code `Scene 2D World`, Pixel-Art `Sprite`, & `Scene 3D World` Specs

- **`scene2d.world` / `background` / `tileset` / `body` / `sprite`:** Supports `1..8` tile levels, **`Scene 2D Background`** (up to `6` parallax layers behind/in-front), **`Scene 2D Tileset`**, **`Scene 2D Body`** (`Dynamic` pushable crates + `Moving` platforms w/ `Travel X/Y`), draggable entities on painter, multi-game focus border (`Esc` releases), `Rows` (`Inputs`/`Events`), persistent **`Save`/`Load` (`1..99`)**, and **`16x16` / `32x32` Pixel Sprite Editor**.
- **`scene3d.world` (`256 x 256` Grid, Heights `0..9`, Split 2D/3D Painter):** `Add -> A Game / Enemy / Someone to Talk To / Item`, split 2D block painter + live mini 3D orbit viewport, `Height` (`Add` or `1..8`), 15-char ASCII `Map` (`.` Grass, `#` Rock, **4-way Ramps `/ \ A V`**, `=` Ledge, `~` Water, `I` Ice, `S` Spring, `^` Spikes, `o` Coin, `G` Goal, `C` Checkpoint, `P` Start; **`Height 0` = pit**), acts as full `Scene 3D View` w/ default behind-hero camera + `Hurt`/`Stomp`/`Pause`/`Restart`, Character `Health (3)`/`Fall`/`Died`/`Near`/`Talk`/`Actions`, Enemy hazard avoidance + `Follows`, Item `Picked`/`Left`.
- **Multi-Controller `Gamepad` (`1..4`):** Cross-platform XInput/HID polling mapping left/right sticks, L2/R2 triggers, D-pad, and face buttons cleanly to CV/Data outputs inside patches and 2D/3D games.

---

## 7. Exact C++ Runtime Contracts (`src/runtime/gfx/` & `src/runtime/physics/`)

```cpp
namespace plugit::runtime::gfx {

enum class BackendKind { OpenGL3Core, MetalParity, SoftwareFallback };

struct SurfaceInstruction {
    uint8_t opCode;   // Value, Coords, Mapping, SampleTex, Noise, Fresnel, Math, Mix
    uint8_t dstReg;   // 0..15 float4 register
    uint8_t srcA, srcB, srcC;
    float   imm[4];
};

struct CompiledSurfaceProgram {
    static constexpr size_t kMaxOps = 32;
    static constexpr size_t kMaxSamplers = 4;
    std::array<SurfaceInstruction, kMaxOps> ops{};
    uint32_t opCount = 0;
    std::array<uint64_t, kMaxSamplers> textureAssetIds{};
    uint32_t samplerCount = 0;
};

struct PhysicsAudioEvent {
    enum class Kind : uint8_t { CollisionHit, ThresholdCross, JointTelemetry };
    uint64_t sourceNodeId = 0;
    Kind     kind = Kind::CollisionHit;
    float    value = 0.0f;     // Impact strength / joint angle / body speed
    float    x = 0.0f, y = 0.0f, z = 0.0f;
};

} // namespace plugit::runtime::gfx
```

### Complete Pin & Parameter Tables for 3D, Physics & Audio Nodes

| Node (`typeId`) | Inputs | Outputs | Key Parameters & Bounds |
|---|---|---|---|
| `scene3d.view` | `Objects`, `Camera`, `Lights`, `Environment`, `P1..P8` | `SceneObject` | `Resolution` (`<=4096`), `Quality` (`High|Balanced|Low`), `Bloom`, `DoF Blur/Dist/TiltShift`, `AO`, `TemporalAA`, `Outline`, `Saturation`, `Contrast`, `Warmth`, `Vignette`, `MouseCamera`, `Orthographic`, `HideLabelsBehind`, `ShowLights` |
| `scene3d.camera` | `Follow Target (Obj)`, `X/Y/Z`, `LookX/Y/Z` | `Scene3dCamera` | `FOV` (`15..120`), `Near/Far`, `Follow` (`Off|Behind|Above`), `KeepOutOfWalls` (`bool`), `Spin`, `Turntable` |
| `scene3d.shape` | `Material`, `X/Y/Z`, `RotX/Y/Z`, `Scale` | `SceneObject`, `Hover`, `Clicked`, `HitX/Y/Z` | `Shape` (`Box|Sphere|Cylinder|Cone|Torus|Plane`), `Mirror` (`bool`, `<=4` views), `Collider` (`bool`), `MouseHitTest` (`Off|Bounds|Surface`) |
| `scene3d.model` | `Material Override`, `AnimClip`, `Speed`, `Phase` | `SceneObject`, `AnimDone` | `Asset` (`.obj`/`.gltf`/`.glb`), `UseEmbeddedTextures`, `SkeletalSkinning`, `ColliderMode` |
| `scene3d.light` | `Color`, `Intensity`, `X/Y/Z` | `SceneLight` | `Type` (`Directional|Point|Spot|Panel|Environment`), `CastShadows` (`<=16`), `ShadowBias`, `Angle` |
| `scene3d.clones` | `Child (Obj)`, `Count`, `Radius/Spread` | `SceneObject` | `Mode` (`Line|Grid|Circle|Spiral|Sphere|Random`), `MaxCount` (`<=4096`), `SpectrumHeightAmt` (`0..4`), `StepColor` |
| `scene3d.join` | `Shape A`, `Shape B` | `SceneObject` | `Op` (`Merge|BlendSmooth|Intersect|Cut`), `SmoothK` (`0..2`), `VoxelRes` (`32..192`, async worker) |
| `scene3d.particles` | `EmitterObj`, `Burst (Data)`, `Rate`, `Gravity` | `SceneObject` | `RenderType` (`Sphere|Box|SpritePNG|ModelOBJ`), `MaxParticles` (`32768..131072`), `Lifetime`, `Curl`, `Drag` |
| `scene3d.physics` | `GravityX/Y/Z`, `Speed`, `TempoSync (Bool)`, `Reset` | `Hit (Data)`, `HitX/Y/Z`, `BodyCount` | `FixedHz` (`60`), `TempoBPM` (from `core.transport`), `MaxBodies` (`<=65536`) |
| `scene3d.body` | `TargetObj`, `PushX/Y/Z`, `PushTrig` | `SceneObject`, `Hit (Data)`, `Strength`, `X`, `Y`, `Z`, `Speed` | `Motion` (`Static|Dynamic|Kinematic`), `Bounce` (`0..1`), `Friction` (`0..2`), `Mass`, `Sensor` (`bool`), `Upright` (`bool`), `FastCCD` (`bool`) |
| `scene3d.joint` | `Body A`, `Body B`, `AnchorXYZ`, `MotorTarget` | `SceneJoint`, `Value (Angle/Len)`, `Speed` | `Type` (`Hinge|Spring|Rope|Ball|Fixed|Slider`), `MinLimit`, `MaxLimit`, `Stiffness`, `Damping`, `MotorMaxTorque` |
| `scene3d.sound` | `In L/R (Audio)`, `Listener`, `X/Y/Z`, `Object` | `Out L/R (Audio)`, `AudibleGain`, `Occluded` | `MinDist`, `MaxDist`, `Rolloff`, `AirAbsorption`, `DopplerScale` (`343 u/s`), `OcclusionRaycast` (`bool`), `HeadphonesHRTF` (`ITD<=0.66ms + ILD`) |
| `scene3d.reverb_zone` | `In L/R`, `Listener`, `X/Y/Z` | `Wet L/R (Audio)` | `Shape` (`Box|Sphere`), `SizeXYZ`, `Fade` (`0..20`), `Decay`, `Damping`, `Predelay`, `Mix` |

---

## 8. Flagship Physics Reference Blueprints (`Orbits` & `Pendulum`)

1. **`Orbits` Wiring Pattern:**
   - Central Sun (`scene3d.shape` Sphere + `Neon` Material) surrounded by 7 planetary `scene3d.body` spheres (`Kinematic`/`Dynamic`) constrained via `scene3d.joint` (`Hinge` at origin with angular `Motor` scaled cleanly by `Speed` and optional DAW `Tempo`).
   - Crossing an invisible vertical `Sensor` plane or orbital threshold fires `Hit` `Data` bangs -> `math.scala_quantize` (`Key` + `Scale`) -> polyphonic FM/pluck voices -> stereo echo + `Reverb`!
   - Each planet emits glowing particle `Trail` (`scene.group` / `scene3d.particles`) and displays dynamic orbital status + 8 morphable `States`.
2. **`Pendulum` Wiring Pattern:**
   - 8 suspended chrome bobs chained via `scene3d.joint` (`Hinge` with tuned harmonic pendulum lengths $L_k \propto 1 / f_k^2$ + zero friction + `Tempo` sync) swinging past central ray/sensor arc.
   - Interactive mouse flick applies live `Push` impulse directly into any bob in Studio or Exported `.vst3`!

### Detailed Node Contracts: 2D Primitives & 2D/3D Game World Nodes
| Node (`typeId`) | Inputs | Outputs | Key Parameters & Asset Packing |
|---|---|---|---|
| `scene.group` | `Children (SceneObject)`, `X/Y/Rot/Scale/Alpha` | `SceneObject` | `Units` (`Percent|Pixels`), `Trail` (`0..10s` fade FBO), `ClipChildren`, `Visible` |
| `scene.rect` / `circle` / `line` / `arc` / `polygon` | `X/Y`, `Size/Radius`, `Color`, `Stroke` | `SceneObject` | `CornerRadius`, `Polygon Sides` (`3..32`), `StarMode` (`InnerRadius`), `StrokeWidth`, `Dash` |
| `scene.path` | `PathD (Text)`, `Stroke`, `Fill`, `Progress` | `SceneObject` | Full SVG path grammar (`M/L/H/V/C/S/Q/T/A/Z`), stroke trim start/end |
| `scene.text` | `Text (Data)`, `X/Y`, `Color`, `FontSize` | `SceneObject` | Fonts (`Montserrat|Inter|Poppins|JetBrainsMono|Orbit` + custom `.ttf`/`.otf`), **`RTL` shaping**, `letterSpacing`, `maxTextWidth` |
| `scene.wave` | `Audio Reference`, `Color`, `Scale` | `SceneObject` | `Mode` (`Waveform|Spectrum`), `Style` (`Line|Fill|Bars|Mirror`), `Bands` (`16..256` logarithmic) |
| `scene2d.world` / `sprite` / `character` / `enemy` / `item` | `Levels (1..8)`, `MoveXY`, `Jump`, `Action`, `SaveSlot (1..99)` | `SceneObject`, `Hit/Coin/Goal (Data)`, `PlayerX/Y` | Built-in **Tileset Cutter**, `Floor`/`Over` layers, ASCII `Map`/`Heights`, `Rooms` cam, **`16x16` / `32x32` Pixel Sprite Editor** |
| `scene3d.world` / `character` / `enemy` / `item` | `Map (ASCII)`, `Heights (ASCII)`, `MoveXYZ`, `Jump`, `Gamepad (1..4)` | `SceneObject`, `Coin/Water/Ice/Spring/Spikes/Goal (Data)` | Grid up to **`256x256`**, heights `0..9`, 11 behaviors (`Grass, Rock, Ramp, Ledge, Water, Ice, Spring, Spikes, Coin, Goal, Checkpoint`) |

---

## 9. Complete GLSL Shader Uniforms, Anti-Echo Zone Rules & `Script` Extended API

### A. Exact Scene GLSL Uniform & Built-in Reference
| Built-in Symbol | Type / Signature | Semantics & Behavior |
|---|---|---|
| `iResolution` | `vec3` (`.xy` px) | Viewport drawing dimensions (`Full / Half / Quarter` scale) |
| `iTime`, `iFrame` | `float`, `int` | Seconds elapsed / frame count; `Reset` zeroes both + clears `Buffer A/B` |
| `P1` .. `P60` | `float` uniforms | Patch-driven pins (`P Count` selector); updates at 60Hz **without shader recompile** |
| `iMouse`, `MouseX`, `MouseY` | `vec4`, `float` | Pointer position & click state |
| `zoneValue(Name)` / `zoneOutput(Name)` | `float` | Normalized `0..1` value OR real `[min, max]` output for named Zone (spaces -> `_`, numeric fallback if digit-leading) |
| `zoneCenter(Name)` / `zoneSize(Name)` | `vec2` (px) | Pixel-space interactive bounding box center & extent |
| `zoneHover(Name)` / `zonePressed(Name)` | `bool` | Real-time hover & active drag flags |
| `iChannel0`, `iChannel1` | `sampler2D` | Spectrum & FFT audio analysis textures for `In A` & `In B` |
| **`iWave`** | `sampler2D` (`4096x2`) | Last `4096` raw audio PCM samples (`row 0 = In A`, `row 1 = In B`, range `-1..+1`) |
| `iImage0`, `iImage1` | `sampler2D` | User texture slots `Image 1` & `Image 2` |
| `#pass A` / `#pass B` / `#pass Image` | Pass directives | Code before first `#pass` shares cleanly; `A -> B -> Image`; **`readA(coord)` / `readB(coord)`** sample unbounded floats from prior frame! |
| `Keep Drawing on Resize` | Flag (`bool`) | Rescales ping-pong buffers smoothly on resize (ideal for `Paint`) instead of clearing |
| `labelText`, `zoneName`, `drawNumber` | Shader helpers | Text / numeric glyph drawing using `Font Family` (`Montserrat`, `Inter`, `Poppins`, `JetBrains Mono`, `Orbit`) or `.ttf`/`.otf` (`Latin-1`) |

### B. Anti-Echo Zone Inputs vs. `Scene Set` & Coordinate Conventions
- **Coordinate System Split:**
  - JSON `Zones[]` use normalized **`[0..1]` fractions measured from BOTTOM-LEFT** (`x, y, w, h`), fitting circles inside `[w, h]`.
  - Native 2D Primitives (`Scene Group`, `Scene Rect`, `Script c.rect`) use **TOP-LEFT** (`Percent` or `Pixels`, plus CSS-style `calc(50%w + 10)`).
- **`Zone Inputs` vs. `Scene Set` Anti-Echo Contract:**
  - Enabling **`Zone Inputs`** adds an input pin per Zone taking **real range values** (`35` on `0..100`), updating display **AND re-emitting** downstream output.
  - **`Scene Set`** (`{ "Amount": 65, "Pad": [0.2, 0.7] }`) updates stored Zone visual & internal state **WITHOUT re-emitting output**, preventing graph feedback loops!
- **Accessibility & `Glissando Group`:** With `Scene Keyboard` off, `Tab` cycles visible controls/zones, Arrows adjust (`Shift` = fine), `Home`/`End` jump bounds, XY axes get independent stops. Buttons sharing a `Glissando Group` name automatically release the held key before firing the newly touched key on mouse drag/leave.

### C. `Script` Complete Audio/MIDI/Save/Tilemap/2D-Physics API (`script.canvas_js`)
- **Callbacks:** `onStart()`, `onInput(n, value, time)` (with `CV Inputs` on: triggers on rising `>0.5` edge w/ exact sample `time`), `onTick(dt)` (`Tick` rate OR locked to display refresh when driving Scene), `onKey(name, down)` (active only if script uses `onKey`/`keyDown`, ignored in text inputs), `onButton(name, down, pad)` (`pad: 1..4` supporting Xbox XInput + native Windows **PlayStation DualShock 4 / DualSense** mapping Cross=`A`, Circle=`B`, Square=`X`, Triangle=`Y`, L1/R1=`LB/RB`, L2/R2=`lt/rt`, L3/R3=`LS/RS`, Options=`Start`, Share=`Back`!).
- **Sample-Accurate DSP Bridge (`CV Outputs 0..8`, `MIDI Outputs 0..4`):**
  - `cv(n, value, { at, glide })`, `note(n, pitch, vel, len, { at, ch })`, `noteOn/Off`, `cc`, `bend`, `allNotesOff`, `now()`, `transport()` (`{ playing, bpm, beat, beatInBar, beatsPerBar, time }`), `atBeat(beat)`.
- **App & Local Savegame API (`1.1.6/1.1.8`):**
  - `app.standalone()`, `app.fullScreen(bool)`, `app.isFullScreen()`, `app.quit()` (guarded outside Standalone & first `1.5s`).
  - `save.game(name).slot(slotName).perInstance(bool)` + `.get(k, def)` / `.set(k, v)` / `.remove(k)` / `.list()` / `.clear()` (`<= 256 KB` local JSON; never dirties `.plugit` project!).
- **Script `world.tilemap({...})` + `2D Physics` (`c.group({ physics: { gravity, speed, paused, tempo, metre: 32 } })`):**
  - `tilemap`: `rows` ASCII strings or color-keyed pixel-map PNG, `kinds` (`solid`, `slope: "up"|"down"`, `oneWay`, `sensor`, `slide`, `spring`, `back`, `ladder`, `swim`, `shape`, **`auto: true` 4-bit 16-variant auto-tiling**!), `get/set/at/find/on('tile')`.
  - **2D Platformer Character (`body: "character"`):** `walk/jump/drop/climb/dash/crouch`, `speed`, `jump`, `jumpTime`, `airJumps`, `coyote`, `buffer`, `wallJump`, `wallSlide`, `passes` (max 64 pass-through tags); events `step`, `jump`, `airjump`, `spring`, `bump`, `dash`, `walljump`, `stroke`, `land (e.fall)`, `ground`, `tile`, `crouch`, `ladder` carrying sample-accurate **`e.at` (`1/60s` clock)**!
- **Raycast Picking (`v.pointAt(x, y)`):** Converts 2D pointer/Scene coords cleanly onto 3D `z=0` / `{x|y|z|facing}` world planes (`e.world`).
- **Execution Limits:** `1–8` Data I/O, `250 ms` per-callback guard, `2 s` startup/`onStart` timeout, stack overflow trap (`~600` Win / `~2000` Mac) with auto-recovery on edit.

---

## 10. No-Code `Making a 2D Game` Builder Specification (`Scene 2D World`)

- **Auto-Setup:** `Scene 2D World -> Add -> A Game` creates & wires `Scene`, hero `Scene 2D Character`, and `Scene 2D Camera`.
- **18 Painted Tile Behaviors (`Tile` units = `1 metre`, `1..8` levels, drag paint / right-click erase / `Exit 2..8` level portals):**
  - `Start`, `Rock`, `Ledge`, `Water`, `Ice`, `Spring`, `Spikes`, `Coin`, `Goal`, `Checkpoint`, `Exit (Door)`, `Bricks`, `Prize`, `Lock` (opened by `Item "key" -> World.Key`), `Ladder`, `Crumble`, `Mark` (numbered trigger emitting `World.Mark`), plus custom `Scene 2D Tileset` mappings.
- **Layers & Modes:** `Side` scrolling platformer OR **`Top Down`** RPG (`Floor` layer under `Level` treetops/walls + **`Camera: Room by Room`** emitting `Camera.Room` -> `Adaptive Music`, 4/8-way sword & NPC `Talk`/`Near`!).
- **Level-Specific Placement & Dynamic Rows (`Inputs`/`Events`):** Painter shows Start positions; right-click sets `All Levels` or exact `Level`; `Inputs` & `Events` Inspector toggles reveal full game pins (`Coin/Hurt/Goal/Checkpoint/Exit/Hit/Strength/Mark/Room`, Character `Step/Jump/Air Jump/Land/Bump/Shot/Died/Talk/Near/Action`).
- **Character `Control` (`Player | Enemy | NPC | Patch`) & Custom Actions:** AI Patrol/Follow/Fly/Shoot/Multi-hit `Enemy`, `+ Add Action` custom named triggers auto-matching Sprite animation state names, 2-player shared keyboard OR dual `Gamepad`.
- **Built-in Sprite Generator (`Make`):** Instant 1-click pixel hero generator (**`Hero`, `Knight`, `Wizard`, `Slime`, `Robot`, `Cat`**) with color customization + custom horizontal sprite sheet slicer + `Scene 2D Body` pushable crates / `Moving` elevator platforms (`Travel X/Y`) + **`Scene Game Menu`** (`Music: 0 to 10 (8)`, `Starts Open`, `Opens With: Pause Keys`, nested `Options -> Back` stack!).
