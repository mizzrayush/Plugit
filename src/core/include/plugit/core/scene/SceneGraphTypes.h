#pragma once
#include "plugit/core/scene/SceneMath.h"
#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace plugit::core::scene {

inline constexpr size_t kMaxSceneZones = 32;
inline constexpr size_t kMaxSceneLabels = 16;
inline constexpr size_t kMaxSceneCvParams = 60;
inline constexpr size_t kMaxSurfaceOps = 32;
inline constexpr size_t kMaxSurfaceTextures = 4;
inline constexpr size_t kMaxSceneLights = 32;
inline constexpr size_t kMaxSceneShadowMaps = 16;
inline constexpr size_t kMaxSceneMirrors = 4;
inline constexpr size_t kMaxSceneClones = 4096;
inline constexpr size_t kMaxSceneParticles = 131072;
inline constexpr size_t kMaxScriptAnimations = 65536;
inline constexpr size_t kMaxJoltBodies = 65536;

enum class GfxBackend : uint8_t {
    OpenGL = 0,
    Software = 1
};

enum class SceneResolutionMode : uint8_t { Full = 0, Half = 1, Quarter = 2 };
enum class SceneFrameRateMode : uint8_t { Fps30 = 0, Fps60 = 1 };
enum class SceneCoordUnit : uint8_t { Percent = 0, Pixels = 1 };
enum class SceneBlendMode : uint8_t { Normal = 0, Additive = 1, Multiply = 2, Screen = 3 };

struct SceneConfigDesc {
    SceneResolutionMode resolution = SceneResolutionMode::Full;
    SceneFrameRateMode frameRate = SceneFrameRateMode::Fps60;
    bool transparentBackground = false;
    bool captureKeyboard = false;
    bool pauseWhenHidden = true;
    float speed = 1.0f;
    std::string fontFamily{"Inter"};
    std::string customFontPath;
};

// All 8 interactive Zone types (5.78)
enum class ZoneType : uint8_t {
    Knob = 0,
    Slider = 1,
    Button = 2,
    Toggle = 3,
    Radio = 4,
    XY = 5,
    Rotate = 6,
    Drag = 7
};

struct ZoneDesc {
    uint32_t zoneIndex = 0; // 0..31
    ZoneType type = ZoneType::Knob;
    std::string name{"Zone"};
    float x = 0.1f, y = 0.1f, w = 0.2f, h = 0.2f;
    float minValue = 0.0f, maxValue = 1.0f, defaultValue = 0.5f;
    float step = 0.0f;
    float positionX = 0.5f, positionY = 0.5f;
    bool momentary = false;
    bool showZones = true;
};

// Headless interactive controls w/ replaceable Body / Pointer / Track / Fill / Thumb slots (5.87)
enum class SceneControlKind : uint8_t {
    Knob = 0,
    Slider = 1,
    Button = 2,
    Toggle = 3,
    Menu = 4,
    GameMenu = 5,
    XyPad = 6
};

struct SceneControlDesc {
    uint64_t nodeId = 0;
    SceneControlKind kind = SceneControlKind::Knob;
    std::string label{"Control"};
    std::string glissandoGroup;
    std::string menuSpec{"Resume|Restart|Options|Back"};
    float value = 0.5f;
    float valueY = 0.5f;
    bool active = true;
    uint64_t customBodyObjId = 0;
    uint64_t customPointerObjId = 0;
    uint64_t customTrackObjId = 0;
    uint64_t customFillObjId = 0;
    uint64_t customThumbObjId = 0;
};

// 2D Primitives & Visual Nodes (5.82 - 5.86)
enum class Scene2DPrimKind : uint8_t {
    Group = 0,
    Rect = 1,
    Circle = 2,
    Line = 3,
    Arc = 4,
    Polygon = 5,
    PathSvg = 6,
    Text = 7,
    Wave = 8,
    Image = 9,
    ObjectJson = 10
};

struct Scene2DNodeDesc {
    uint64_t nodeId = 0;
    Scene2DPrimKind kind = Scene2DPrimKind::Rect;
    SceneCoordUnit coordUnit = SceneCoordUnit::Percent;
    SceneBlendMode blendMode = SceneBlendMode::Normal;
    float x = 0.5f, y = 0.5f, w = 0.25f, h = 0.25f;
    float rotationDeg = 0.0f;
    float strokeWidth = 2.0f;
    float cornerRadius = 8.0f;
    float startAngleDeg = 0.0f;
    float endAngleDeg = 270.0f;
    int sides = 5;
    bool starMode = false;
    float innerRadiusRatio = 0.45f;
    float trailSeconds = 0.0f; // 0..10s on Group
    uint32_t fillArgb = 0xff22d3eeu;
    uint32_t strokeArgb = 0xffffffffu;
    std::string textOrSvgOrPath;
    bool rtlLayout = false;
    float letterSpacing = 0.0f;
    float maxTextWidth = 0.0f;
    bool waveSpectrumMode = false;
    int waveStyle = 0; // 0=Line, 1=Fill, 2=Bars, 3=Mirror
    int spectrumBands = 64; // Up to 256
    std::array<float, 4> cvModulators{}; // A..D on ObjectJson
};

// All 17 calibrated factory PBR material presets (5.93)
enum class PbrMaterialPreset : uint8_t {
    Gold = 0, Silver, Chrome, Copper, Brass, Iron,
    Plastic, Rubber, Glass, Ceramic, Wood, Marble,
    Bricks, Tiles, Concrete, Neon, Lamp, Count
};

struct PbrMaterialDesc {
    PbrMaterialPreset preset = PbrMaterialPreset::Chrome;
    ColorRgba albedo{0.85f, 0.88f, 0.92f, 1.0f};
    float metallic = 0.9f;
    float roughness = 0.18f;
    float clearcoat = 0.0f;
    float transmission = 0.0f;
    float ior = 1.5f;
    float bumpStrength = 0.0f;
    ColorRgba emission{0.0f, 0.0f, 0.0f, 1.0f};
    float emissionIntensity = 0.0f;
    std::string albedoTexPath;
};

[[nodiscard]] inline PbrMaterialDesc calibratedPbrPreset(PbrMaterialPreset p) noexcept
{
    PbrMaterialDesc m{};
    m.preset = p;
    switch (p) {
    case PbrMaterialPreset::Gold:     m.albedo = {1.00f, 0.78f, 0.34f, 1.0f}; m.metallic = 1.0f; m.roughness = 0.18f; break;
    case PbrMaterialPreset::Silver:   m.albedo = {0.97f, 0.96f, 0.92f, 1.0f}; m.metallic = 1.0f; m.roughness = 0.14f; break;
    case PbrMaterialPreset::Chrome:   m.albedo = {0.88f, 0.90f, 0.93f, 1.0f}; m.metallic = 1.0f; m.roughness = 0.05f; break;
    case PbrMaterialPreset::Copper:   m.albedo = {0.95f, 0.64f, 0.54f, 1.0f}; m.metallic = 1.0f; m.roughness = 0.22f; break;
    case PbrMaterialPreset::Brass:    m.albedo = {0.89f, 0.77f, 0.42f, 1.0f}; m.metallic = 1.0f; m.roughness = 0.25f; break;
    case PbrMaterialPreset::Iron:     m.albedo = {0.56f, 0.57f, 0.58f, 1.0f}; m.metallic = 1.0f; m.roughness = 0.48f; break;
    case PbrMaterialPreset::Plastic:  m.albedo = {0.20f, 0.65f, 0.95f, 1.0f}; m.metallic = 0.0f; m.roughness = 0.32f; m.clearcoat = 0.3f; break;
    case PbrMaterialPreset::Rubber:   m.albedo = {0.14f, 0.15f, 0.17f, 1.0f}; m.metallic = 0.0f; m.roughness = 0.88f; break;
    case PbrMaterialPreset::Glass:    m.albedo = {0.92f, 0.97f, 1.00f, 0.35f}; m.metallic = 0.0f; m.roughness = 0.04f; m.transmission = 0.92f; m.ior = 1.52f; break;
    case PbrMaterialPreset::Ceramic:  m.albedo = {0.94f, 0.93f, 0.89f, 1.0f}; m.metallic = 0.0f; m.roughness = 0.16f; m.clearcoat = 0.75f; break;
    case PbrMaterialPreset::Wood:     m.albedo = {0.52f, 0.33f, 0.18f, 1.0f}; m.metallic = 0.0f; m.roughness = 0.68f; m.bumpStrength = 0.25f; break;
    case PbrMaterialPreset::Marble:   m.albedo = {0.90f, 0.89f, 0.86f, 1.0f}; m.metallic = 0.0f; m.roughness = 0.15f; m.clearcoat = 0.5f; break;
    case PbrMaterialPreset::Bricks:   m.albedo = {0.62f, 0.26f, 0.20f, 1.0f}; m.metallic = 0.0f; m.roughness = 0.85f; m.bumpStrength = 0.45f; break;
    case PbrMaterialPreset::Tiles:    m.albedo = {0.72f, 0.76f, 0.80f, 1.0f}; m.metallic = 0.0f; m.roughness = 0.30f; m.bumpStrength = 0.30f; break;
    case PbrMaterialPreset::Concrete: m.albedo = {0.55f, 0.56f, 0.54f, 1.0f}; m.metallic = 0.0f; m.roughness = 0.90f; m.bumpStrength = 0.35f; break;
    case PbrMaterialPreset::Neon:     m.albedo = {0.10f, 0.90f, 1.00f, 1.0f}; m.metallic = 0.0f; m.roughness = 0.15f; m.emission = {0.10f, 0.90f, 1.00f, 1.0f}; m.emissionIntensity = 4.5f; break;
    case PbrMaterialPreset::Lamp:     m.albedo = {1.00f, 0.94f, 0.82f, 1.0f}; m.metallic = 0.0f; m.roughness = 0.20f; m.emission = {1.00f, 0.90f, 0.72f, 1.0f}; m.emissionIntensity = 8.0f; break;
    default: break;
    }
    return m;
}

// Composable GPU Surface graph instruction IR (<= 32 ops, <= 4 textures per Material) (5.95 - 5.97)
enum class SurfaceCoordSpace : uint8_t { UV = 0, Local = 1, World = 2, Normal = 3, View = 4 };
enum class SurfaceNoiseKind : uint8_t { Value = 0, FractalFbm = 1, Ridged = 2, VoronoiDist = 3, VoronoiCells = 4, VoronoiEdges = 5 };
enum class SurfaceTexProj : uint8_t { Uv = 0, PlanarXy = 1, TriplanarWorld = 2 };

enum class SurfaceOpKind : uint8_t {
    ConstScalar = 0,
    ConstColor = 1,
    Coords = 2,
    Mapping = 3,
    TextureSample = 4,
    Fresnel = 5,
    Noise = 6,
    MathAdd = 7,
    MathMul = 8,
    Mix = 9,
    MathSub = 10,
    MathDiv = 11,
    MathMin = 12,
    MathMax = 13,
    MathAbs = 14,
    MathInvert = 15,
    MathClamp = 16
};

struct SurfaceOp {
    SurfaceOpKind kind = SurfaceOpKind::ConstScalar;
    uint8_t argA = 0;
    uint8_t argB = 0;
    uint8_t argC = 0;
    float p0 = 0.0f, p1 = 0.0f, p2 = 0.0f, p3 = 1.0f;
};

struct SurfaceProgramDesc {
    std::array<SurfaceOp, kMaxSurfaceOps> ops{};
    uint8_t opCount = 0;
    uint8_t textureCount = 0;
    SurfaceCoordSpace coordSpace = SurfaceCoordSpace::World;
    SurfaceNoiseKind noiseKind = SurfaceNoiseKind::FractalFbm;
    SurfaceTexProj texProj = SurfaceTexProj::TriplanarWorld;
    std::array<std::string, kMaxSurfaceTextures> texturePaths{};
};

// 3D Geometry, Lights, Atmosphere, Clones, Particles & Physics (5.89 - 5.115)
enum class Shape3DKind : uint8_t { Box = 0, Sphere = 1, Cylinder = 2, Cone = 3, Torus = 4, Plane = 5, Mirror = 6 };
enum class Light3DKind : uint8_t { Directional = 0, Point = 1, Spot = 2, PanelArea = 3, Environment = 4 };
enum class ClonePattern : uint8_t { Line = 0, Grid = 1, Circle = 2, Spiral = 3, Sphere = 4, Random = 5 };
enum class SdfJoinOp : uint8_t { Merge = 0, BlendSmooth = 1, Intersect = 2, Cut = 3 };
enum class PhysicsBodyMotion : uint8_t { Static = 0, Dynamic = 1, Kinematic = 2 };
enum class PhysicsJointKind : uint8_t { Hinge = 0, Spring = 1, Rope = 2, Ball = 3, Fixed = 4, Slider = 5 };

struct Light3DDesc {
    Light3DKind kind = Light3DKind::Directional;
    Vec3 position{3.0f, 6.0f, 4.0f};
    Vec3 direction{-0.4f, -0.8f, -0.4f};
    ColorRgba color{1.0f, 0.98f, 0.94f, 1.0f};
    float intensity = 2.5f;
    float range = 25.0f;
    float spotAngleDeg = 42.0f;
    bool castShadows = true;
};

struct SkyDesc {
    float sunHeightDeg = 35.0f;
    float sunTurnDeg = 45.0f;
    float turbidity = 2.2f;
    float starVisibility = 0.8f;
};

struct FogDesc {
    float density = 0.02f;
    float baseHeight = 0.0f;
    float heightFalloff = 0.15f;
    ColorRgba color{0.55f, 0.68f, 0.82f, 1.0f};
};

struct Camera3DDesc {
    float fovDeg = 52.0f;
    float distance = 6.0f;
    float pitchDeg = 18.0f;
    float yawDeg = 32.0f;
    float turntableRadSec = 0.0f;
    int followMode = 0; // 0=Off, 1=Behind, 2=Above
};

struct PostProcess3DDesc {
    bool bloomEnabled = true;
    float bloomThreshold = 1.0f;
    float bloomIntensity = 0.35f;
    bool dofEnabled = false;
    float dofFocusDistance = 5.0f;
    float dofBlurAmount = 0.25f;
    bool gtaoEnabled = false;
    bool taaEnabled = false;
    bool celOutline = false;
    float saturation = 1.0f;
    float contrast = 1.0f;
    float warmth = 0.0f;
    float vignette = 0.15f;
    bool orthographic = false;
    bool hideLabelsBehind = true;
    bool showLights = false;
};

struct CloneArrayDesc {
    ClonePattern pattern = ClonePattern::Grid;
    uint32_t count = 16; // up to kMaxSceneClones (4096)
    Vec3 spacing{1.5f, 1.5f, 1.5f};
    float radius = 4.0f;
    float twistDeg = 0.0f;
    bool bindAudioSpectrum = false;
    float spectrumScaleAmount = 1.0f;
};

struct ParticleEmitterDesc {
    uint32_t maxParticles = 32768; // up to kMaxSceneParticles (131072)
    float emitRatePerSec = 120.0f;
    uint32_t burstCount = 0;
    float lifetimeSec = 2.4f;
    float gravityY = -9.81f;
    float curlTurbulence = 0.35f;
    float drag = 0.05f;
    Vec3 initialVel{0.0f, 3.0f, 0.0f};
    ColorRgba colorStart{0.98f, 0.42f, 0.14f, 0.90f};
    ColorRgba colorEnd{0.32f, 0.88f, 1.45f, 0.0f};
    float particleSize = 0.16f;
    uint8_t shapeKind = 0; // 0=Circle, 1=SoftGlow, 2=Quad, 3=Spark
};

struct PhysicsBodyDesc {
    uint64_t bodyId = 0;
    PhysicsBodyMotion motion = PhysicsBodyMotion::Dynamic;
    Shape3DKind colliderShape = Shape3DKind::Box;
    Transform3D transform{};
    Vec3 halfExtents{0.5f, 0.5f, 0.5f};
    float radius = 0.5f;
    float mass = 1.0f;
    float restitution = 0.45f;
    float friction = 0.45f;
    bool isSensor = false;
    bool fastCcd = false;
    bool keepUpright = false;
};

struct PhysicsJointDesc {
    PhysicsJointKind kind = PhysicsJointKind::Hinge;
    uint64_t bodyA = 0;
    uint64_t bodyB = 0; // 0 = World anchor
    Vec3 anchorA{0.0f, 2.0f, 0.0f};
    Vec3 axis{0.0f, 0.0f, 1.0f};
    float stiffness = 40.0f;
    float damping = 1.2f;
    float restLength = 1.5f;
    float motorVelocity = 0.0f;
};

struct SpatialSoundDesc {
    uint32_t sourceSlot = 0; // 0..63
    Vec3 position{0.0f, 0.0f, 0.0f};
    Vec3 velocity{0.0f, 0.0f, 0.0f};
    float minDistance = 1.0f;
    float maxDistance = 40.0f;
    float rolloff = 1.0f;
    bool dopplerEnabled = true;
    bool occlusionRaycast = true;
    bool headphonesBinaural = true;
};

struct ReverbZoneDesc {
    uint32_t zoneSlot = 0; // 0..7
    bool isSphere = true;
    Vec3 center{0.0f, 0.0f, 0.0f};
    Vec3 halfExtents{6.0f, 4.0f, 6.0f};
    float radius = 6.0f;
    float fadeDistance = 2.0f;
    float roomSize = 0.65f;
    float decaySec = 2.2f;
    float wetLevel = 0.35f;
};

// 2D & 3D Game World Descriptors (5.117 - 5.121)
struct World2DDesc {
    uint32_t widthTiles = 32;
    uint32_t heightTiles = 18;
    uint32_t activeLevel = 1; // 1..8
    uint32_t parallaxLayers = 6;
    float gravity = 28.0f;
    std::string tilemapSerialized;
    std::string pieceMaskSerialized;
};

struct Sprite2DDesc {
    uint32_t gridSize = 16; // 16 or 32
    std::string templateKind{"Hero"}; // Hero|Knight|Wizard|Slime|Robot|Cat
    std::vector<uint32_t> pixelsArgb;
};

struct World3DBlockMapDesc {
    uint32_t width = 64;  // up to 256
    uint32_t depth = 64;  // up to 256
    std::string asciiLayout; // '.', '#', '/', '\\', 'A', 'V', '=', '~', 'I', 'S', '^', 'o', 'G', 'C', 'P'
};

// Interactive 3D Modular Hardware Controls, Patch Jacks & Catenary Cables
enum class Control3DKind : uint8_t {
    Knob = 0,
    Slider = 1,
    Button = 2,
    Toggle = 3
};

struct Control3DDesc {
    Control3DKind kind = Control3DKind::Knob;
    float value = 0.5f;
    Vec3 position{0.0f, 0.0f, 0.0f};
    Vec3 rotationDeg{0.0f, 0.0f, 0.0f};
    float scale = 1.0f;
    float travel = 0.6f;
    float minAngleDeg = -135.0f;
    float maxAngleDeg = 135.0f;
    uint8_t colorIndex = 0; // 0..7 palette index
};

struct Jack3DDesc {
    bool isOutput = false;
    uint8_t signalKind = 0; // 0 = Audio, 1 = CV
    Vec3 position{0.0f, 0.0f, 0.0f};
    Vec3 rotationDeg{0.0f, 0.0f, 0.0f};
    float scale = 1.0f;
    uint8_t colorIndex = 1; // 0..7 palette index
};

struct Cable3DDesc {
    float sag = 0.55f;
    float thickness = 0.032f;
    float bowZ = 0.25f;
    uint8_t colorIndex = 2; // 0..7 palette index
    uint32_t segments = 20u;
};

} // namespace plugit::core::scene
