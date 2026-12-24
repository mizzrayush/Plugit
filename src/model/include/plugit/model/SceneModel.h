#pragma once
#include "plugit/model/RackCanvasModel.h"
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace plugit::model {

enum class SceneSkinPreset : uint8_t {
    ObsidianCyan = 0,
    Rhythm808Analog = 1,
    NacrePearl = 2,
    GlassLight = 3,
    RadioDeepNavy = 4
};

[[nodiscard]] inline const char* skinPresetToStr(SceneSkinPreset s) noexcept
{
    switch (s) {
    case SceneSkinPreset::ObsidianCyan:    return "ObsidianCyan";
    case SceneSkinPreset::Rhythm808Analog: return "Rhythm808Analog";
    case SceneSkinPreset::NacrePearl:      return "NacrePearl";
    case SceneSkinPreset::GlassLight:      return "GlassLight";
    case SceneSkinPreset::RadioDeepNavy:   return "RadioDeepNavy";
    }
    return "ObsidianCyan";
}

[[nodiscard]] inline SceneSkinPreset strToSkinPreset(const std::string& s) noexcept
{
    if (s == "Rhythm808Analog") return SceneSkinPreset::Rhythm808Analog;
    if (s == "NacrePearl")      return SceneSkinPreset::NacrePearl;
    if (s == "GlassLight")      return SceneSkinPreset::GlassLight;
    if (s == "RadioDeepNavy")   return SceneSkinPreset::RadioDeepNavy;
    return SceneSkinPreset::ObsidianCyan;
}

enum class SceneWidgetKind : uint8_t {
    RotaryKnob = 0,
    VerticalSlider = 1,
    HorizontalSlider = 2,
    XYPad = 3,
    ToggleButton = 4,
    MomentaryButton = 5,
    Label = 6,
    Keyboard = 7,
    LevelMeter = 8,
    ScopeDisplay = 9,
    MseEditor = 10,
    ShaderOrb = 11,
    SpectrumAnalyzer = 12,
    TabRack = 13,
    DiceButton = 14,
    SliderThumbV = 15,
    SliderThumbH = 16,
    RangeSlider = 17,
    RadioGroup = 18,
    TextInput = 19,
    Image = 20,
    FilmStrip = 21,
    FileDrop = 22,
    SampleView = 23,
    Sampler = 24,
    MidiDragExporter = 25,
    LoopRing = 26,
    PresetManager = 27,
    EnvelopeView = 28,
    Shape = 29,
    PolygonShadow = 30,
    States = 31,
    StateMorpher = 32,
    JackIn = 33,
    JackOut = 34,
    RackCanvas = 35,
    ComboBox = 36,
    ChordStrip = 37,
    StepLaneGrid = 38,
    ShaderViewport = 39,
    Viewport3D = 40,
    ScriptCanvas = 41,
    RadialStepSequencer = 42,
    Stepper = 43,
    LedReadout = 44,
    AnalogVuDual = 45,
    TapeReelMeter = 46,
    AraTimelineEditor = 47,
    DynamicEq = 48,
    CustomNativeView = 49
};

struct ShaderUniformBinding {
    uint32_t uniformIndex = 0; // 0..7 -> u_param0..u_param7
    uint64_t targetNodeId = 0;
    std::string targetParamName;
    float minValue = 0.0f;
    float maxValue = 1.0f;
    float skew = 1.0f;
};

struct ParameterBindingModel {
    uint64_t widgetId = 0;
    uint64_t targetNodeId = 0;
    std::string targetParamName;
    std::string exposedParamId;
    std::string label;
    int32_t dawSlotIndex = -1; // Ordered export parameter index (-1 = unexposed)
    float minValue = 0.0f;
    float maxValue = 1.0f;
    float defaultValue = 0.5f;
    float skew = 1.0f;
    std::string unit;
    std::string prefix;
    std::string suffix;
    float step = 0.0f;
    std::string choiceLabels;
    bool polyModulatable = false;
};

struct SceneLayerGroup {
    uint64_t id = 0;
    std::string name{"Group"};
    uint64_t parentGroupId = 0; // 0 = top-level root
    bool visible = true;
    bool locked = false;
    float x = 0.0f;
    float y = 0.0f;
    float w = 240.0f;
    float h = 180.0f;
};

struct PanelJackWire {
    uint64_t id = 0;
    uint64_t srcWidgetId = 0;
    uint64_t dstWidgetId = 0;
    uint8_t signalType = 1; // core::SignalType cast cleanly without dependency
};

struct StatesSnapshot {
    std::string name{"State 1"};
    std::unordered_map<uint64_t, float> widgetValues;
    std::unordered_map<uint64_t, bool> layerVisibility;
    std::vector<PanelJackWire> panelWires;
    float statePosX = 0.5f; // Normalized 2D XY pad coordinate for StateMorpher (6.90+)
    float statePosY = 0.5f;
};

struct SceneRect {
    float x = 0.0f;
    float y = 0.0f;
    float w = 0.0f;
    float h = 0.0f;
};

struct SceneWidgetModel {
    uint64_t id = 0;
    SceneWidgetKind kind = SceneWidgetKind::RotaryKnob;
    std::string label{"Knob"};
    std::string tooltip;
    float x = 32.0f;
    float y = 64.0f;
    float w = 88.0f;
    float h = 104.0f;
    bool anchorLeft = true;
    bool anchorRight = false;
    bool anchorTop = true;
    bool anchorBottom = false;
    uint32_t accentColor = 0xff38bdf8u;
    uint32_t bgColor = 0xff1c222eu;
    uint32_t textColor = 0xfff0f6fcu;
    float fontSize = 13.0f;
    float cornerRadius = 8.0f;
    float shadowBlur = 0.0f;
    int gridDiv = 4;
    bool snapGrid = true;
    bool visible = true;
    bool locked = false;
    uint64_t parentGroupId = 0; // Layer tree parent group (0 = root)
    int tabGroupIndex = -1;     // -1 = always visible across all tabs; 0..3 = visible when activeTab[tabGroupIndex] == tabPageIndex
    int tabPageIndex = 0;
    int tabOrder = 0;           // Deterministic Perform keyboard Tab focus index (5.32)
    std::string tabLabels{"REVERB|DELAY|TONE"};

    // Knob/Slider modulation display + Relative Depth (v1.1.9)
    bool modulationDisplay = false;
    bool knobRelativeDepth = false;
    bool knobRangeWhileMoving = false;
    float knobModAmount = 0.5f;

    // Front Panel Jack metadata (JackIn / JackOut)
    uint8_t jackSignalType = 1; // 0=Audio, 1=CV, 2=Midi, 3=Data
    bool jackOutput = false;
    bool jackMultipleCables = false;
    bool jackNormalledCv = true;
    std::string stereoPairGroup; // Non-empty for stereo L/R 1-cable linking
    std::string stereoChannel;   // "L" or "R"
    float jackCableAlpha = 1.0f;
    float jackConnAlpha = 1.0f;

    ParameterBindingModel binding{};
    ParameterBindingModel bindingY{}; // Used by XYPad, ShaderOrb & RangeSlider max
    uint64_t scopeNodeId = 0;         // Used by ScopeDisplay, MseEditor & Jack backing node
    uint64_t appearanceNodeId = 0;    // Optional live ui.colour / ui.appearance_changer / ui.box_shadow link

    // Real Media, Shape Geometry, Parent Hierarchy & Modular RackCanvas State
    std::string imagePath;
    int filmstripFrames = 32;
    bool filmstripHorizontal = false;
    int shapeType = 0;                // 0=RoundedRect, 1=Circle, 2=Triangle, 3=Arc, 4=Line, 5=Polygon
    int polygonSides = 6;
    float strokeWidth = 1.5f;
    float arcStartDeg = -135.0f;
    float arcEndDeg = 135.0f;
    float shadowOffsetX = 4.0f;
    float shadowOffsetY = 6.0f;
    uint64_t parentWidgetId = 0;
    std::string widgetStyle; // Empty = inherit scene style; or explicit override ("ceramic_3d", "led_ring_dotted", "luminous_arc", "chrome_conical", "metal_toggle", "beveled_3d", "segmented_bar", "hairline", "pixel_flat", etc.)
    std::string itemsList{"Cmaj9|Am9|Fmaj9|Dm7|G6/9|Em7|C6|Fmaj9"}; // Used by ChordStrip / StepLaneGrid / RadialStepSequencer / ComboBox
    std::string shaderPresetId;       // Used by inset ShaderViewport widget
    std::string customFragmentShader; // Optional custom GLSL source for inset ShaderViewport widget
    int stepCount = 16;               // Used by RadialStepSequencer (4..32 steps per ring)
    int ringCount = 6;                // Used by RadialStepSequencer (1..10 concentric rings)
    std::string stepperFormat{"< {val} >"}; // Used by Stepper widget
    uint64_t pickParamNodeId = 0;     // 3D ray-pick DSP target node ID (Viewport3D / Scene3D)
    std::string pickParamName;        // 3D ray-pick DSP target param ID
    uint32_t bgGradientEndColor = 0;  // 0 = flat bgColor fill; non-zero = smooth vertical linear gradient
    std::string audioReactiveTarget;  // "" | "glow" | "accent" | "scale" (driven by live RMS in Perform)
    RackCanvasState rackState{};
};

struct SceneModel {
    float width = 920.0f;
    float height = 520.0f;
    uint32_t backgroundColor = 0xff12151cu;
    uint32_t accentColor = 0xff38bdf8u;
    std::string panelTitle{"Plugit Instrument"};
    bool snapToGrid = true;
    int gridSize = 16;
    bool panelLocked = false; // Separate layout lock (Ctrl+click) vs Perform Mode (Ctrl+P)
    bool gridInFront = false;
    float cableAlpha = 0.72f;
    SceneSkinPreset skin = SceneSkinPreset::ObsidianCyan;
    bool gpuShaderEnabled = true;
    std::string shaderPresetId{"obsidian_grid"};
    std::string customFragmentShader;
    std::string backgroundImagePath;
    int backgroundImageMode = 0; // 0=Fill, 1=Fit, 2=Stretch, 3=Tile
    uint32_t tooltipBgColor = 0xe80a1017u;
    uint32_t tooltipTextColor = 0xffffffffu;
    int activeTabByGroup[4] = {0, 0, 0, 0};
    int activeStateIndex = 0;
    bool morphLockPositions = false;
    float morphPadX = 0.5f;
    float morphPadY = 0.5f;
    std::string deviceId;
    std::string activeDevicePresetName{"Init"};
    std::string activeDevicePresetCategory{"Default"};
    std::string fontName{"Inter"};
    std::string customFontName;
    std::string customFontDataBase64;
    std::string lookMode{"Night"}; // software | vector | hardware | Night | Day | Flat | Warm
    std::string layoutStyle{"boxed_rack"}; // boxed_rack | frameless_shader | pixel_flat | split_cockpit
    bool showSectionPlates = true;
    float borderRadiusPx = 8.0f;
    std::string headerStyle{"studio_full"}; // studio_full | minimal_pill | none
    float borderOpacity = 0.16f;
    float letterTracking = 0.0f;
    std::string knobStyle{"standard"}; // standard | brushed_cap | minimal | hardware_dial | ceramic_3d
    std::string sliderStyle{"standard"}; // standard | hairline | segmented_bar | fader_cap
    std::string toggleStyle{"standard"}; // standard | pill_switch | pixel_btn
    std::string keyboardStyle{"standard"}; // standard | frosted_scale | pixel_flat | mini_scale
    std::string meterStyle{"bar"}; // bar | needle_vu | seg_led
    std::string dockPosition{"none"}; // none | bottom | left | right
    float dockSizePx = 110.0f;
    uint32_t dockColor = 0xd80b1016u;
    uint32_t plateColor = 0xa8121926u;
    uint32_t textColor = 0xfff0f6fcu;
    uint32_t knobsColor = 0xff38bdf8u;
    bool hasWoodCheeks = false;
    bool noSectionBadges = false;
    bool singleAccentOnly = false;
    bool uppercaseLabels = false;
    bool cornerScrews = false;
    bool bevelChrome = false;
    bool responsiveLayout = false;
    bool showPerformUtilityBar = false; // Opt-in 26px top A/B/Undo/ModDrag/Scope strip (default OFF preserves exact viewport coords)
    bool useWebViewUi = false;
    std::string webUiHtml;
    std::string webUiCss;
    std::string webUiJs;
    std::string backgroundImageDataBase64;
    std::vector<ShaderUniformBinding> shaderUniformBindings;
    std::vector<SceneWidgetModel> widgets;
    std::vector<SceneLayerGroup> layerGroups;
    std::vector<PanelJackWire> panelWires;
    std::vector<StatesSnapshot> states;

    [[nodiscard]] bool usesResponsiveLayout() const noexcept
    {
        if (responsiveLayout)
            return true;
        for (const auto& w : widgets) {
            if (w.anchorRight || w.anchorBottom || !w.anchorLeft || !w.anchorTop)
                return true;
        }
        return false;
    }

    void computeViewportTransform(
        float compW,
        float compH,
        float& outScale,
        float& outOffX,
        float& outOffY,
        float& outLogicalW,
        float& outLogicalH) const noexcept
    {
        const float safeW = std::max(100.0f, width);
        const float safeH = std::max(100.0f, height);
        const float safeCompW = std::max(1.0f, compW);
        const float safeCompH = std::max(1.0f, compH);
        const float sx = safeCompW / safeW;
        const float sy = safeCompH / safeH;
        if (!usesResponsiveLayout()) {
            outScale = std::min(sx, sy);
            outOffX = (safeCompW - safeW * outScale) * 0.5f;
            outOffY = (safeCompH - safeH * outScale) * 0.5f;
            outLogicalW = safeW;
            outLogicalH = safeH;
            return;
        }
        outScale = std::max(0.05f, std::min(1.0f, std::min(sx, sy)));
        outOffX = 0.0f;
        outOffY = 0.0f;
        outLogicalW = std::max(safeW, safeCompW / outScale);
        outLogicalH = std::max(safeH, safeCompH / outScale);
    }

    [[nodiscard]] SceneRect resolveWidgetRect(
        const SceneWidgetModel& w,
        float logicalW,
        float logicalH) const noexcept
    {
        const float dx = logicalW - std::max(100.0f, width);
        const float dy = logicalH - std::max(100.0f, height);
        float rx = w.x;
        float ry = w.y;
        float rw = w.w;
        float rh = w.h;
        if (w.anchorLeft && w.anchorRight) {
            rw = std::max(24.0f, w.w + dx);
        } else if (!w.anchorLeft && w.anchorRight) {
            rx = w.x + dx;
        } else if (!w.anchorLeft && !w.anchorRight) {
            rx = w.x + dx * 0.5f;
        }
        if (w.anchorTop && w.anchorBottom) {
            rh = std::max(18.0f, w.h + dy);
        } else if (!w.anchorTop && w.anchorBottom) {
            ry = w.y + dy;
        } else if (!w.anchorTop && !w.anchorBottom) {
            ry = w.y + dy * 0.5f;
        }
        return SceneRect{rx, ry, rw, rh};
    }

    [[nodiscard]] SceneWidgetModel* findWidget(uint64_t widgetId) noexcept
    {
        for (auto& w : widgets) {
            if (w.id == widgetId)
                return &w;
        }
        return nullptr;
    }

    [[nodiscard]] const SceneWidgetModel* findWidget(uint64_t widgetId) const noexcept
    {
        for (const auto& w : widgets) {
            if (w.id == widgetId)
                return &w;
        }
        return nullptr;
    }

    [[nodiscard]] SceneLayerGroup* findLayerGroup(uint64_t groupId) noexcept
    {
        for (auto& g : layerGroups) {
            if (g.id == groupId)
                return &g;
        }
        return nullptr;
    }

    [[nodiscard]] const SceneLayerGroup* findLayerGroup(uint64_t groupId) const noexcept
    {
        for (const auto& g : layerGroups) {
            if (g.id == groupId)
                return &g;
        }
        return nullptr;
    }

    [[nodiscard]] bool isWidgetEffectivelyVisible(const SceneWidgetModel& w) const noexcept
    {
        if (!w.visible)
            return false;
        if (w.kind != SceneWidgetKind::TabRack
            && w.tabGroupIndex >= 0 && w.tabGroupIndex < 4
            && activeTabByGroup[w.tabGroupIndex] != w.tabPageIndex)
        {
            return false;
        }
        uint64_t pid = w.parentGroupId;
        int guard = 0;
        while (pid != 0 && guard++ < 16) {
            const auto* grp = findLayerGroup(pid);
            if (!grp)
                break;
            if (!grp->visible)
                return false;
            pid = grp->parentGroupId;
        }
        return true;
    }

    [[nodiscard]] bool isWidgetEffectivelyLocked(const SceneWidgetModel& w) const noexcept
    {
        if (w.locked)
            return true;
        uint64_t pid = w.parentGroupId;
        int guard = 0;
        while (pid != 0 && guard++ < 16) {
            const auto* grp = findLayerGroup(pid);
            if (!grp)
                break;
            if (grp->locked)
                return true;
            pid = grp->parentGroupId;
        }
        return false;
    }
};

[[nodiscard]] inline const char* widgetKindToStr(SceneWidgetKind k) noexcept
{
    switch (k) {
    case SceneWidgetKind::RotaryKnob:       return "RotaryKnob";
    case SceneWidgetKind::VerticalSlider:   return "VerticalSlider";
    case SceneWidgetKind::HorizontalSlider: return "HorizontalSlider";
    case SceneWidgetKind::XYPad:            return "XYPad";
    case SceneWidgetKind::ToggleButton:     return "ToggleButton";
    case SceneWidgetKind::MomentaryButton:  return "MomentaryButton";
    case SceneWidgetKind::Label:            return "Label";
    case SceneWidgetKind::Keyboard:         return "Keyboard";
    case SceneWidgetKind::LevelMeter:       return "LevelMeter";
    case SceneWidgetKind::ScopeDisplay:     return "ScopeDisplay";
    case SceneWidgetKind::MseEditor:        return "MseEditor";
    case SceneWidgetKind::ShaderOrb:        return "ShaderOrb";
    case SceneWidgetKind::SpectrumAnalyzer: return "SpectrumAnalyzer";
    case SceneWidgetKind::TabRack:          return "TabRack";
    case SceneWidgetKind::DiceButton:       return "DiceButton";
    case SceneWidgetKind::SliderThumbV:     return "SliderThumbV";
    case SceneWidgetKind::SliderThumbH:     return "SliderThumbH";
    case SceneWidgetKind::RangeSlider:      return "RangeSlider";
    case SceneWidgetKind::RadioGroup:       return "RadioGroup";
    case SceneWidgetKind::TextInput:        return "TextInput";
    case SceneWidgetKind::Image:            return "Image";
    case SceneWidgetKind::FilmStrip:        return "FilmStrip";
    case SceneWidgetKind::FileDrop:         return "FileDrop";
    case SceneWidgetKind::SampleView:       return "SampleView";
    case SceneWidgetKind::Sampler:          return "Sampler";
    case SceneWidgetKind::MidiDragExporter: return "MidiDragExporter";
    case SceneWidgetKind::LoopRing:         return "LoopRing";
    case SceneWidgetKind::PresetManager:    return "PresetManager";
    case SceneWidgetKind::EnvelopeView:     return "EnvelopeView";
    case SceneWidgetKind::Shape:            return "Shape";
    case SceneWidgetKind::PolygonShadow:    return "PolygonShadow";
    case SceneWidgetKind::States:           return "States";
    case SceneWidgetKind::StateMorpher:     return "StateMorpher";
    case SceneWidgetKind::JackIn:           return "JackIn";
    case SceneWidgetKind::JackOut:          return "JackOut";
    case SceneWidgetKind::RackCanvas:       return "RackCanvas";
    case SceneWidgetKind::ComboBox:         return "ComboBox";
    case SceneWidgetKind::ChordStrip:          return "ChordStrip";
    case SceneWidgetKind::StepLaneGrid:        return "StepLaneGrid";
    case SceneWidgetKind::ShaderViewport:      return "ShaderViewport";
    case SceneWidgetKind::Viewport3D:          return "Viewport3D";
    case SceneWidgetKind::ScriptCanvas:        return "ScriptCanvas";
    case SceneWidgetKind::RadialStepSequencer: return "RadialStepSequencer";
    case SceneWidgetKind::Stepper:             return "Stepper";
    case SceneWidgetKind::LedReadout:          return "LedReadout";
    case SceneWidgetKind::AnalogVuDual:        return "AnalogVuDual";
    case SceneWidgetKind::TapeReelMeter:       return "TapeReelMeter";
    case SceneWidgetKind::AraTimelineEditor:   return "AraTimelineEditor";
    case SceneWidgetKind::DynamicEq:           return "DynamicEq";
    case SceneWidgetKind::CustomNativeView:    return "CustomNativeView";
    }
    return "RotaryKnob";
}

[[nodiscard]] inline SceneWidgetKind strToWidgetKind(const std::string& s) noexcept
{
    if (s == "VerticalSlider")   return SceneWidgetKind::VerticalSlider;
    if (s == "HorizontalSlider") return SceneWidgetKind::HorizontalSlider;
    if (s == "XYPad")            return SceneWidgetKind::XYPad;
    if (s == "ToggleButton")     return SceneWidgetKind::ToggleButton;
    if (s == "MomentaryButton")  return SceneWidgetKind::MomentaryButton;
    if (s == "Label")            return SceneWidgetKind::Label;
    if (s == "Keyboard")         return SceneWidgetKind::Keyboard;
    if (s == "LevelMeter")       return SceneWidgetKind::LevelMeter;
    if (s == "ScopeDisplay")     return SceneWidgetKind::ScopeDisplay;
    if (s == "MseEditor")        return SceneWidgetKind::MseEditor;
    if (s == "ShaderOrb")        return SceneWidgetKind::ShaderOrb;
    if (s == "SpectrumAnalyzer") return SceneWidgetKind::SpectrumAnalyzer;
    if (s == "TabRack")          return SceneWidgetKind::TabRack;
    if (s == "DiceButton")       return SceneWidgetKind::DiceButton;
    if (s == "SliderThumbV")     return SceneWidgetKind::SliderThumbV;
    if (s == "SliderThumbH")     return SceneWidgetKind::SliderThumbH;
    if (s == "RangeSlider")      return SceneWidgetKind::RangeSlider;
    if (s == "RadioGroup")       return SceneWidgetKind::RadioGroup;
    if (s == "TextInput")        return SceneWidgetKind::TextInput;
    if (s == "Image")            return SceneWidgetKind::Image;
    if (s == "FilmStrip")        return SceneWidgetKind::FilmStrip;
    if (s == "FileDrop")         return SceneWidgetKind::FileDrop;
    if (s == "SampleView")       return SceneWidgetKind::SampleView;
    if (s == "Sampler")          return SceneWidgetKind::Sampler;
    if (s == "MidiDragExporter") return SceneWidgetKind::MidiDragExporter;
    if (s == "LoopRing")         return SceneWidgetKind::LoopRing;
    if (s == "PresetManager")    return SceneWidgetKind::PresetManager;
    if (s == "EnvelopeView")     return SceneWidgetKind::EnvelopeView;
    if (s == "Shape")            return SceneWidgetKind::Shape;
    if (s == "PolygonShadow")    return SceneWidgetKind::PolygonShadow;
    if (s == "States")           return SceneWidgetKind::States;
    if (s == "StateMorpher")     return SceneWidgetKind::StateMorpher;
    if (s == "JackIn")           return SceneWidgetKind::JackIn;
    if (s == "JackOut")          return SceneWidgetKind::JackOut;
    if (s == "RackCanvas")       return SceneWidgetKind::RackCanvas;
    if (s == "ComboBox")         return SceneWidgetKind::ComboBox;
    if (s == "ChordStrip")          return SceneWidgetKind::ChordStrip;
    if (s == "StepLaneGrid")        return SceneWidgetKind::StepLaneGrid;
    if (s == "ShaderViewport")      return SceneWidgetKind::ShaderViewport;
    if (s == "Viewport3D")          return SceneWidgetKind::Viewport3D;
    if (s == "ScriptCanvas")        return SceneWidgetKind::ScriptCanvas;
    if (s == "RadialStepSequencer") return SceneWidgetKind::RadialStepSequencer;
    if (s == "Stepper")             return SceneWidgetKind::Stepper;
    if (s == "LedReadout")          return SceneWidgetKind::LedReadout;
    if (s == "AnalogVuDual")        return SceneWidgetKind::AnalogVuDual;
    if (s == "TapeReelMeter")       return SceneWidgetKind::TapeReelMeter;
    if (s == "AraTimelineEditor")   return SceneWidgetKind::AraTimelineEditor;
    if (s == "DynamicEq")           return SceneWidgetKind::DynamicEq;
    if (s == "CustomNativeView")    return SceneWidgetKind::CustomNativeView;
    return SceneWidgetKind::RotaryKnob;
}

} // namespace plugit::model
