"""
Boutique commercial VST3/CLAP UI, OpenGL 3.3 Core GLSL shaders (reflections, wood,
brushed metal, volumetric nebula, vacuum tubes, 3D orbital chrome), self-contained
WebView2 HTML/CSS/JS skins, and pixel-aligned native widget layouts.

All coordinates obey 920x520 (or 860x480) scene bounds with flush bottom Keyboard
alignment and zero interactive widget overlaps.
"""

from __future__ import annotations

from typing import Any

# ---------------------------------------------------------------------------
# OpenGL 3.3 Core Shaders (#version 330 core + v_uv + fragColor)
# ---------------------------------------------------------------------------

SHADER_NEBULA_COSMIC = """#version 330 core
in vec2 v_uv;
out vec4 fragColor;
uniform vec2 u_resolution;
uniform float u_time;
uniform float u_rms;
uniform float u_peak;
uniform vec3 u_accent;
uniform float u_param0;
float h21(vec2 p){return fract(sin(dot(p,vec2(127.1,311.7)))*43758.5453);}
float n2(vec2 p){vec2 i=floor(p),f=fract(p);f=f*f*(3.0-2.0*f);return mix(mix(h21(i),h21(i+vec2(1,0)),f.x),mix(h21(i+vec2(0,1)),h21(i+vec2(1,1)),f.x),f.y);}
float fbm(vec2 p){float v=0.0,a=0.5;for(int i=0;i<4;i++){v+=a*n2(p);p*=2.05;a*=0.5;}return v;}
void main(){
    vec2 uv=(v_uv-0.5)*vec2(u_resolution.x/max(1.0,u_resolution.y),1.0);
    float sw=fbm(uv*2.6+vec2(u_time*0.12,-u_time*0.09));
    float c2=fbm(uv*4.8-vec2(sw*1.4,u_time*0.18));
    float core=exp(-length(uv)*2.1)*(0.45+u_rms*1.2);
    float stars=pow(h21(floor(v_uv*220.0)),28.0)*(0.6+0.4*sin(u_time*2.0+v_uv.x*40.0));
    vec3 base=vec3(0.03,0.05,0.12);
    vec3 col=base+mix(vec3(0.06,0.18,0.55),u_accent,0.55+0.45*u_param0)*(sw*0.7+c2*0.45+core)+vec3(0.85,0.92,1.0)*stars;
    fragColor=vec4(clamp(col,0.0,1.0),1.0);
}"""

SHADER_CHROME_ORBIT_REFLECT = """#version 330 core
in vec2 v_uv;
out vec4 fragColor;
uniform vec2 u_resolution;
uniform float u_time;
uniform float u_rms;
uniform float u_peak;
uniform vec3 u_accent;
uniform float u_param0;
void main(){
    vec2 uv=(v_uv-0.5)*vec2(u_resolution.x/max(1.0,u_resolution.y),1.0);
    float mirrorMask=smoothstep(0.02,-0.25,uv.y);
    vec2 p=vec2(uv.x,abs(uv.y+0.12)-0.12);
    float d=length(p-vec2(0.0,0.06));
    float sphere=smoothstep(0.16,0.145,d);
    vec2 nrm=normalize(p-vec2(0.0,0.06)+1e-4);
    float spec=pow(max(0.0,dot(nrm,normalize(vec2(0.45,0.75)))),18.0);
    float r1=exp(-abs(length(vec2(uv.x*0.9,(uv.y-0.05)*2.1))-0.26)*42.0);
    float r2=exp(-abs(length(vec2(uv.x*1.6,(uv.y-0.05)*1.1))-0.23)*42.0);
    float refl=exp(-abs(uv.y+0.22)*8.0)*(0.25+u_rms*0.6);
    vec3 metal=mix(vec3(0.18,0.22,0.28),vec3(0.95,0.78,0.52),0.5+0.5*nrm.y)+vec3(1.0)*spec;
    vec3 rings=(u_accent*1.2+vec3(0.9,0.65,0.4))*(r1+r2)*(0.7+u_peak*0.8);
    vec3 col=vec3(0.02,0.02,0.03)+metal*sphere*(1.0-0.65*mirrorMask)+rings+vec3(0.4,0.35,0.3)*refl*mirrorMask;
    fragColor=vec4(clamp(col,0.0,1.0),1.0);
}"""

SHADER_BRUSHED_HARDWARE = """#version 330 core
in vec2 v_uv;
out vec4 fragColor;
uniform vec2 u_resolution;
uniform float u_time;
uniform float u_rms;
uniform vec3 u_accent;
float hash(float x){return fract(sin(x*91.7)*43758.5);}
void main(){
    float grain=(hash(floor(v_uv.y*u_resolution.y))-0.5)*0.035;
    float sheen=exp(-pow(v_uv.y-0.28,2.0)*6.5)*0.09+exp(-pow(v_uv.x-0.5,2.0)*2.5)*0.04;
    float vig=1.0-0.38*length(v_uv-0.5);
    float glow=exp(-length(v_uv-vec2(0.5,0.35))*3.2)*u_rms*0.18;
    vec3 col=(vec3(0.075,0.09,0.12)+grain+sheen)*vig+u_accent*glow;
    fragColor=vec4(clamp(col,0.0,1.0),1.0);
}"""

SHADER_CELESTIAL_SPHERES = """#version 330 core
in vec2 v_uv;
out vec4 fragColor;
uniform vec2 u_resolution;
uniform float u_time;
uniform float u_rms;
uniform float u_peak;
uniform vec3 u_accent;
void main(){
    vec2 uv=(v_uv-0.5)*vec2(u_resolution.x/max(1.0,u_resolution.y),1.0);
    vec3 col=vec3(0.02,0.04,0.08);
    float core=exp(-length(uv)*14.0)*(1.1+u_peak);
    col+=vec3(0.65,0.92,1.0)*core;
    for(int i=0;i<4;i++){
        float fi=float(i);
        float a=0.25+fi*0.09;
        float t=u_time*(0.35+fi*0.12);
        vec2 q=mat2(cos(t),-sin(t),sin(t),cos(t))*uv;
        float d=abs(length(vec2(q.x,q.y*(1.6+fi*0.25)))-a);
        col+=u_accent*exp(-d*55.0)*(0.45+u_rms*0.9);
        vec2 dotPos=vec2(cos(t*2.0+fi),sin(t*2.0+fi)*0.6)*a;
        col+=vec3(0.8,0.97,1.0)*exp(-length(q-dotPos)*45.0);
    }
    fragColor=vec4(clamp(col,0.0,1.0),1.0);
}"""

SHADER_TUBE_FILAMENT_GLOW = """#version 330 core
in vec2 v_uv;
out vec4 fragColor;
uniform vec2 u_resolution;
uniform float u_time;
uniform float u_rms;
uniform float u_peak;
uniform vec3 u_accent;
void main(){
    vec2 uv=v_uv;
    vec3 col=vec3(0.04,0.025,0.015);
    for(int i=0;i<3;i++){
        float cx=0.22+float(i)*0.28;
        float d=length(vec2((uv.x-cx)*2.2,(uv.y-0.5)));
        float glass=exp(-abs(uv.x-cx)*26.0)*smoothstep(0.08,0.2,uv.y)*smoothstep(0.92,0.75,uv.y);
        float warm=exp(-d*6.5)*(0.65+0.35*u_rms+0.2*sin(u_time*5.0+float(i)));
        col+=vec3(1.0,0.48,0.12)*warm+vec3(0.9,0.75,0.55)*glass*0.18;
    }
    fragColor=vec4(clamp(col,0.0,1.0),1.0);
}"""

SHADER_MAP = {
    "nebula": SHADER_NEBULA_COSMIC,
    "chrome_reflect": SHADER_CHROME_ORBIT_REFLECT,
    "brushed": SHADER_BRUSHED_HARDWARE,
    "spheres": SHADER_CELESTIAL_SPHERES,
    "tubes": SHADER_TUBE_FILAMENT_GLOW,
}


# ---------------------------------------------------------------------------
# Helpers for Zero-Overlap, Pixel-Aligned Native Scene Panels
# ---------------------------------------------------------------------------

def make_widget(
    wid: int,
    kind: str,
    label: str,
    x: float,
    y: float,
    w: float,
    h: float,
    node_id: int = 0,
    param_name: str = "",
    mn: float = 0.0,
    mx: float = 1.0,
    default: float = 0.5,
    accent: int | None = None,
    bg: int | None = None,
    text: int | None = None,
    corner: float = 8.0,
    shader_src: str = "",
    shader_id: str = "",
    scope_id: int = 0,
    unit: str = "",
) -> dict[str, Any]:
    obj: dict[str, Any] = {
        "id": wid,
        "kind": kind,
        "label": label,
        "bounds": {"x": float(x), "y": float(y), "w": float(w), "h": float(h)},
    }
    style: dict[str, Any] = {}
    if accent is not None:
        style["accentColor"] = accent
    if bg is not None:
        style["bgColor"] = bg
    if text is not None:
        style["textColor"] = text
    if corner != 8.0:
        style["cornerRadius"] = float(corner)
    if shader_id:
        style["shaderPresetId"] = shader_id
    if shader_src:
        style["shaderPresetId"] = "custom"
        style["customFragmentShader"] = shader_src
    if style:
        obj["style"] = style
    if node_id > 0 and param_name:
        b: dict[str, Any] = {
            "targetNodeId": node_id,
            "targetParamName": param_name,
            "min": float(mn),
            "max": float(mx),
            "defaultValue": float(default),
        }
        if unit:
            b["unit"] = unit
        obj["binding"] = b
    if scope_id > 0:
        obj["scopeNodeId"] = scope_id
    return obj


def make_screw_and_bay_bg(start_id: int, x: float, y: float, w: float, h: float, title: str, plate_bg: int, border_acc: int, text_col: int) -> list[dict[str, Any]]:
    return [
        make_widget(start_id, "Shape", "", x, y, w, h, accent=border_acc, bg=plate_bg, corner=10.0),
        make_widget(start_id + 1, "Label", title, x + 12, y + 6, w - 24, 18, text=text_col),
    ]


# ---------------------------------------------------------------------------
# Archetype Panel Builders (920x520 Boutique Commercial Hardware/Modern UI)
# ---------------------------------------------------------------------------

def build_nebula_panel(
    title: str,
    ids: dict[str, int],
    palette: tuple[int, int, int, int],
    shader_src: str = SHADER_NEBULA_COSMIC,
) -> dict[str, Any]:
    bg_col, plate_col, acc_col, txt_col = palette
    wid = 100
    widgets: list[dict[str, Any]] = []
    # Top brand header
    widgets.append(make_widget(wid, "Label", title, 20, 12, 320, 26, text=txt_col)); wid += 1
    widgets.append(make_widget(wid, "Label", "POLYPHONIC DREAM SYNTH", 680, 14, 220, 22, text=acc_col)); wid += 1

    # Recessed bays (Background Shapes + Labels)
    widgets.extend(make_screw_and_bay_bg(wid, 20, 44, 460, 174, "CORE", plate_col, acc_col, txt_col)); wid += 2
    widgets.extend(make_screw_and_bay_bg(wid, 20, 228, 460, 168, "TEXTURE", plate_col, acc_col, txt_col)); wid += 2
    widgets.extend(make_screw_and_bay_bg(wid, 490, 44, 108, 352, "OUTPUT", plate_col, acc_col, txt_col)); wid += 2
    widgets.extend(make_screw_and_bay_bg(wid, 610, 44, 290, 166, "NEBULA FIELD", plate_col, acc_col, txt_col)); wid += 2
    widgets.extend(make_screw_and_bay_bg(wid, 610, 220, 290, 176, "ENVELOPE", plate_col, acc_col, txt_col)); wid += 2

    # CORE knobs (x: 42, 192, 342 — roomy 104x124 cells, zero overlap!)
    osc_id = ids.get("osc", 12)
    flt_id = ids.get("flt", 13)
    rev_id = ids.get("rev", 3)
    adsr_id = ids.get("adsr", 14)
    sat_id = ids.get("sat", 4)
    out_id = ids.get("gain", 15)

    widgets.append(make_widget(wid, "RotaryKnob", "Shape", 46, 74, 106, 124, osc_id, "waveform" if "waveform" in ids.get("osc_p", "") else "morph", 0.0, 3.0, 1.0, acc_col, plate_col, txt_col)); wid += 1
    widgets.append(make_widget(wid, "RotaryKnob", "Cutoff", 196, 74, 106, 124, flt_id, "cutoffHz", 40.0, 16000.0, 3200.0, acc_col, plate_col, txt_col, unit="Hz")); wid += 1
    widgets.append(make_widget(wid, "RotaryKnob", "Space", 346, 74, 106, 124, rev_id, "mix", 0.0, 1.0, 0.35, acc_col, plate_col, txt_col)); wid += 1

    # TEXTURE 5 knobs (x: 32, 120, 208, 296, 384; w=78 -> right gap 10px!)
    widgets.append(make_widget(wid, "RotaryKnob", "Detune", 32, 260, 78, 114, osc_id, ids.get("osc_det", "detune"), 0.0, 1.0, 0.28, acc_col, plate_col, txt_col)); wid += 1
    widgets.append(make_widget(wid, "RotaryKnob", "Resonance", 120, 260, 78, 114, flt_id, "resonance", 0.0, 0.96, 0.32, acc_col, plate_col, txt_col)); wid += 1
    widgets.append(make_widget(wid, "RotaryKnob", "Contour", 208, 260, 78, 114, flt_id, "drive", 0.5, 4.0, 1.2, acc_col, plate_col, txt_col)); wid += 1
    widgets.append(make_widget(wid, "RotaryKnob", "Drive", 296, 260, 78, 114, sat_id, "drive", 1.0, 8.0, 1.6, acc_col, plate_col, txt_col)); wid += 1
    widgets.append(make_widget(wid, "RotaryKnob", "Room", 384, 260, 78, 114, rev_id, "decay", 0.1, 0.96, 0.78, acc_col, plate_col, txt_col)); wid += 1

    # OUTPUT vertical fader + level meter
    widgets.append(make_widget(wid, "VerticalSlider", "Volume", 502, 74, 48, 264, ids.get("poly", 2), "polyGain", 0.0, 1.0, 0.72, acc_col, plate_col, txt_col)); wid += 1
    widgets.append(make_widget(wid, "LevelMeter", "Out", 558, 74, 26, 264, scope_id=rev_id, accent=acc_col, bg=bg_col)); wid += 1

    # Shader viewport top-right + Parchment EnvelopeView bottom-right
    widgets.append(make_widget(wid, "ShaderViewport", "Cosmos", 622, 72, 266, 126, accent=acc_col, bg=bg_col, shader_src=shader_src)); wid += 1
    widgets.append(make_widget(wid, "EnvelopeView", "ADSR", 622, 248, 266, 134, adsr_id, "attack", 0.005, 3.0, 0.12, accent=acc_col, bg=0xfff4efe2, text=0xff1e293b)); wid += 1

    # Flush aligned full-width Keyboard along bottom (y=406, h=96 -> bottom=502 inside 520!)
    widgets.append(make_widget(wid, "Keyboard", "Keys", 20, 406, 880, 96, accent=acc_col))
    return {
        "width": 920,
        "height": 520,
        "panelTitle": title,
        "lookMode": "Hardware",
        "knobStyle": "ClassicFluted",
        "meterStyle": "NeonBar",
        "fontName": "Inter",
        "backgroundColor": bg_col,
        "plateColor": plate_col,
        "accentColor": acc_col,
        "textColor": txt_col,
        "knobsColor": acc_col,
        "gpuShaderEnabled": True,
        "shaderPresetId": "custom",
        "customFragmentShader": shader_src,
        "widgets": widgets,
    }


def build_reel_echo_panel(title: str, ids: dict[str, int]) -> dict[str, Any]:
    bg_col, silver_col, cream_col, acc_col, dark_txt = 0xff1c1714, 0xffd2d6dc, 0xffebe4d3, 0xffea580c, 0xff1e293b
    dly_id = ids.get("dly", 2)
    sat_id = ids.get("sat", 3)
    rev_id = ids.get("rev", 4)
    wid = 100
    widgets: list[dict[str, Any]] = [
        # Upper silver tape bay + lower cream panel
        make_widget(wid, "Shape", "", 22, 16, 876, 198, accent=0xff94a3b8, bg=silver_col, corner=6.0),
        make_widget(wid + 1, "Shape", "", 22, 224, 876, 278, accent=0xffcbbda4, bg=cream_col, corner=6.0),
        make_widget(wid + 2, "Label", title, 40, 240, 260, 26, text=dark_txt),
        make_widget(wid + 3, "Label", "TUBE TAPE ECHO", 40, 266, 220, 18, text=0xff64748b),
        # Dual Rotating Tape Reels top-left + Dual Analog VU + Tube glow top-right
        make_widget(wid + 4, "TapeReelMeter", "Supply", 54, 28, 172, 172, scope_id=dly_id, accent=0xff475569, bg=0xff111827),
        make_widget(wid + 5, "TapeReelMeter", "Takeup", 254, 28, 172, 172, scope_id=dly_id, accent=0xff475569, bg=0xff111827),
        make_widget(wid + 6, "AnalogVuDual", "VU L/R", 472, 26, 402, 86, scope_id=sat_id, accent=acc_col, bg=0xfffef3c7),
        make_widget(wid + 7, "ShaderViewport", "Tubes", 472, 120, 402, 82, accent=acc_col, bg=0xff1c1008, shader_src=SHADER_TUBE_FILAMENT_GLOW),
        # Lower bay: LED Time display + large Time knob + 5 silver controls + 3 head switches + orange Echo slider
        make_widget(wid + 8, "LedReadout", "DELAY MS", 388, 240, 210, 44, dly_id, "timeL", 20.0, 1200.0, 280.0, acc_col, 0xff290a04, 0xfffb923c, unit="ms"),
        make_widget(wid + 9, "RotaryKnob", "Time", 66, 308, 152, 168, dly_id, "timeL", 20.0, 1200.0, 280.0, acc_col, cream_col, dark_txt, unit="ms"),
        make_widget(wid + 10, "RotaryKnob", "Feedback", 260, 296, 86, 98, dly_id, "feedback", 0.0, 0.92, 0.48, acc_col, cream_col, dark_txt),
        make_widget(wid + 11, "RotaryKnob", "Saturation", 362, 296, 86, 98, sat_id, "drive", 1.0, 8.0, 2.2, acc_col, cream_col, dark_txt),
        make_widget(wid + 12, "RotaryKnob", "Wow", 260, 400, 86, 96, dly_id, "modRate", 0.1, 6.0, 1.2, acc_col, cream_col, dark_txt),
        make_widget(wid + 13, "RotaryKnob", "Flutter", 362, 400, 86, 96, dly_id, "modDepth", 0.0, 1.0, 0.25, acc_col, cream_col, dark_txt),
        make_widget(wid + 14, "RotaryKnob", "Tone", 464, 400, 86, 96, sat_id, "hfRolloff", 800.0, 18000.0, 7500.0, acc_col, cream_col, dark_txt),
        make_widget(wid + 15, "ToggleButton", "Head 1", 600, 316, 134, 34, dly_id, "pingPong", 0.0, 1.0, 1.0, acc_col, cream_col, dark_txt),
        make_widget(wid + 16, "ToggleButton", "Head 2", 600, 362, 134, 34, sat_id, "bias", 0.0, 1.0, 0.35, acc_col, cream_col, dark_txt),
        make_widget(wid + 17, "ToggleButton", "Hall", 600, 408, 134, 34, rev_id, "mix", 0.0, 1.0, 0.28, acc_col, cream_col, dark_txt),
        make_widget(wid + 18, "VerticalSlider", "Echo", 784, 296, 62, 194, dly_id, "mix", 0.0, 1.0, 0.42, acc_col, cream_col, dark_txt),
    ]
    return {
        "width": 920,
        "height": 520,
        "panelTitle": title,
        "lookMode": "Hardware",
        "knobStyle": "HardwareCap",
        "meterStyle": "AnalogArc",
        "fontName": "Inter",
        "hasWoodCheeks": True,
        "backgroundColor": bg_col,
        "plateColor": cream_col,
        "accentColor": acc_col,
        "textColor": dark_txt,
        "knobsColor": silver_col,
        "gpuShaderEnabled": False,
        "widgets": widgets,
    }


def build_lumen_reflection_panel(title: str, ids: dict[str, int]) -> dict[str, Any]:
    bg_col, chassis_col, brass_col, txt_col = 0xff090708, 0xff36150b, 0xfff59e0b, 0xfffef3c7
    adsr_id = ids.get("adsr", 14)
    flt_id = ids.get("flt", 13)
    rev_id = ids.get("rev", 3)
    poly_id = ids.get("poly", 2)
    widgets = [
        # Top reflective 3D Metallic Gyro Stage + Mirror Reflection Shader
        make_widget(100, "ShaderViewport", "Chrome Gyro", 20, 12, 880, 206, accent=brass_col, bg=0xff050507, shader_src=SHADER_CHROME_ORBIT_REFLECT),
        # Lower mahogany rack faceplate
        make_widget(101, "Shape", "", 20, 226, 880, 172, accent=0xff78350f, bg=chassis_col, corner=8.0),
        make_widget(102, "Label", title, 36, 240, 210, 28, text=txt_col),
        make_widget(103, "Label", "CHROME PAD", 36, 268, 160, 18, text=0xffd97706),
        make_widget(104, "ToggleButton", "Hold", 36, 326, 76, 40, adsr_id, "sustain", 0.0, 1.0, 0.72, brass_col, 0xff1c0b05, txt_col),
        make_widget(105, "RotaryKnob", "Attack", 196, 250, 96, 120, adsr_id, "attack", 0.005, 4.0, 0.25, brass_col, chassis_col, txt_col),
        make_widget(106, "RotaryKnob", "Release", 312, 250, 96, 120, adsr_id, "release", 0.05, 5.0, 0.85, brass_col, chassis_col, txt_col),
        make_widget(107, "RotaryKnob", "Cutoff", 428, 250, 96, 120, flt_id, "cutoffHz", 80.0, 14000.0, 2600.0, brass_col, chassis_col, txt_col),
        make_widget(108, "LedReadout", "SPACE", 548, 246, 210, 126, rev_id, "mix", 0.0, 1.0, 0.45, brass_col, 0xff78350f, 0xfffef3c7),
        make_widget(109, "VerticalSlider", "Volume", 784, 246, 76, 126, poly_id, "polyGain", 0.0, 1.0, 0.75, brass_col, chassis_col, txt_col),
        make_widget(110, "Keyboard", "Keys", 20, 406, 880, 96, accent=brass_col, bg=0xfff5ebd6),
    ]
    return {
        "width": 920,
        "height": 520,
        "panelTitle": title,
        "lookMode": "Hardware",
        "knobStyle": "ClassicFluted",
        "meterStyle": "AnalogArc",
        "fontName": "Inter",
        "backgroundColor": bg_col,
        "plateColor": chassis_col,
        "accentColor": brass_col,
        "textColor": txt_col,
        "knobsColor": brass_col,
        "gpuShaderEnabled": True,
        "shaderPresetId": "custom",
        "customFragmentShader": SHADER_CHROME_ORBIT_REFLECT,
        "widgets": widgets,
    }


def build_tessera_panel(title: str, ids: dict[str, int]) -> dict[str, Any]:
    bg_col, cream_p, orange_acc, blue_p, txt_col = 0xffeef0ec, 0xfff8f9f7, 0xfff97316, 0xffe0f2fe, 0xff1e293b
    osc_id = ids.get("osc", 12)
    flt_id = ids.get("flt", 13)
    adsr_id = ids.get("adsr", 14)
    sat_id = ids.get("sat", 4)
    rev_id = ids.get("rev", 3)
    widgets = [
        make_widget(100, "Label", title, 26, 16, 220, 28, text=txt_col),
        make_widget(101, "Label", "POLYPHONIC SYNTH / 16 STEPS", 26, 44, 260, 18, text=0xff64748b),
        make_widget(102, "ScopeDisplay", "WAVE", 316, 16, 294, 72, scope_id=rev_id, accent=orange_acc, bg=0xff475569),
        make_widget(103, "HorizontalSlider", "Tempo", 640, 32, 240, 40, rev_id, "modDepth", 0.0, 1.0, 0.45, orange_acc, cream_p, txt_col),
        # Bay backgrounds
        make_widget(104, "Shape", "", 22, 102, 200, 186, accent=0xffcbd5e1, bg=cream_p, corner=10.0),
        make_widget(105, "Shape", "", 232, 102, 320, 186, accent=0xfffdba74, bg=0xfffff7ed, corner=10.0),
        make_widget(106, "Shape", "", 562, 102, 130, 186, accent=0xff93c5fd, bg=blue_p, corner=10.0),
        make_widget(107, "Shape", "", 702, 102, 196, 186, accent=0xffcbd5e1, bg=cream_p, corner=10.0),
        # Knobs aligned with zero overlap inside each card
        make_widget(108, "RotaryKnob", "Detune", 34, 134, 80, 128, osc_id, ids.get("osc_det", "detune"), 0.0, 1.0, 0.28, 0xff475569, cream_p, txt_col),
        make_widget(109, "RotaryKnob", "Level", 126, 134, 80, 128, osc_id, "level", 0.0, 1.0, 0.78, 0xff475569, cream_p, txt_col),
        make_widget(110, "RotaryKnob", "Cutoff", 244, 124, 120, 148, flt_id, "cutoffHz", 40.0, 16000.0, 2800.0, orange_acc, 0xfffff7ed, txt_col),
        make_widget(111, "RotaryKnob", "Reso", 376, 140, 78, 120, flt_id, "resonance", 0.0, 0.96, 0.35, orange_acc, 0xfffff7ed, txt_col),
        make_widget(112, "RotaryKnob", "Drive", 464, 140, 78, 120, flt_id, "drive", 0.5, 4.0, 1.2, orange_acc, 0xfffff7ed, txt_col),
        make_widget(113, "RotaryKnob", "Decay", 582, 140, 90, 120, adsr_id, "decay", 0.02, 3.0, 0.45, 0xff2563eb, blue_p, txt_col),
        make_widget(114, "RotaryKnob", "Saturate", 714, 140, 82, 120, sat_id, "drive", 1.0, 8.0, 1.8, 0xff475569, cream_p, txt_col),
        make_widget(115, "RotaryKnob", "Space", 806, 140, 82, 120, rev_id, "mix", 0.0, 1.0, 0.32, 0xff475569, cream_p, txt_col),
        # 16-step orange pulse row + flush crisp keyboard
        make_widget(116, "StepLaneGrid", "Steps", 22, 300, 876, 84, accent=orange_acc, bg=cream_p),
        make_widget(117, "Keyboard", "Keys", 22, 396, 876, 104, accent=orange_acc),
    ]
    return {
        "width": 920,
        "height": 520,
        "panelTitle": title,
        "lookMode": "Day",
        "knobStyle": "ArcGlow",
        "meterStyle": "Segmented",
        "fontName": "Inter",
        "backgroundColor": bg_col,
        "plateColor": cream_p,
        "accentColor": orange_acc,
        "textColor": txt_col,
        "knobsColor": orange_acc,
        "gpuShaderEnabled": False,
        "widgets": widgets,
    }


def build_shatter_fx_panel(title: str, ids: dict[str, int]) -> dict[str, Any]:
    bg_col, hdr_col, acc_col, plate_col, txt_col = 0xff090b08, 0xffd9f928, 0xffd9f928, 0xff141812, 0xfff8fafc
    sat_id = ids.get("sat", 2)
    rev_id = ids.get("rev", 3)
    dly_id = ids.get("dly", 4)
    widgets = [
        make_widget(100, "Shape", "", 0, 0, 920, 44, accent=hdr_col, bg=hdr_col, corner=0.0),
        make_widget(101, "Label", title, 18, 8, 220, 28, text=0xff090b08),
        make_widget(102, "PresetManager", "Glitch Presets", 310, 6, 300, 32, accent=acc_col, bg=0xff11150f),
        make_widget(103, "RadialStepSequencer", "Matrix", 32, 74, 420, 412, accent=acc_col, bg=plate_col),
        make_widget(104, "Shape", "", 480, 66, 416, 424, accent=0xff273020, bg=plate_col, corner=8.0),
        make_widget(105, "MomentaryButton", "SHATTER", 498, 86, 380, 46, dly_id, "feedback", 0.2, 0.9, 0.65, acc_col, hdr_col, 0xff090b08),
        make_widget(106, "ToggleButton", "AUTO", 498, 146, 184, 38, dly_id, "pingPong", 0.0, 1.0, 1.0, acc_col, plate_col, txt_col),
        make_widget(107, "ToggleButton", "FREEZE", 700, 146, 178, 38, rev_id, "decay", 0.1, 0.96, 0.88, acc_col, plate_col, txt_col),
        make_widget(108, "Stepper", "Chaos", 498, 206, 118, 52, sat_id, "drive", 1.0, 10.0, 3.2, acc_col, plate_col, txt_col),
        make_widget(109, "Stepper", "Density", 628, 206, 118, 52, dly_id, "modRate", 0.1, 8.0, 2.4, acc_col, plate_col, txt_col),
        make_widget(110, "Stepper", "Mutate", 758, 206, 120, 52, dly_id, "modDepth", 0.0, 1.0, 0.45, acc_col, plate_col, txt_col),
        make_widget(111, "RotaryKnob", "Metal", 500, 344, 86, 116, sat_id, "folds", 1.0, 6.0, 2.2, acc_col, plate_col, txt_col),
        make_widget(112, "RotaryKnob", "Space", 598, 344, 86, 116, rev_id, "mix", 0.0, 1.0, 0.38, acc_col, plate_col, txt_col),
        make_widget(113, "RotaryKnob", "Echo", 696, 344, 86, 116, dly_id, "mix", 0.0, 1.0, 0.42, acc_col, plate_col, txt_col),
        make_widget(114, "RotaryKnob", "Mix", 794, 344, 86, 116, sat_id, "mix", 0.0, 1.0, 0.75, acc_col, plate_col, txt_col),
    ]
    return {
        "width": 920,
        "height": 520,
        "panelTitle": title,
        "lookMode": "Flat",
        "knobStyle": "MinimalLine",
        "meterStyle": "NeonBar",
        "fontName": "Inter",
        "backgroundColor": bg_col,
        "plateColor": plate_col,
        "accentColor": acc_col,
        "textColor": txt_col,
        "knobsColor": acc_col,
        "gpuShaderEnabled": False,
        "widgets": widgets,
    }


def build_arcturus_analog_panel(title: str, ids: dict[str, int]) -> dict[str, Any]:
    bg_col, plate_col, acc_col, txt_col = 0xff120c09, 0xff1e1410, 0xfff97316, 0xfffef2f2
    osc_id = ids.get("osc", 12)
    flt_id = ids.get("flt", 13)
    adsr_id = ids.get("adsr", 14)
    rev_id = ids.get("rev", 3)
    poly_id = ids.get("poly", 2)
    widgets = [
        make_widget(100, "Label", title, 28, 14, 240, 28, text=txt_col),
        make_widget(101, "ScopeDisplay", "WARM STAGE", 320, 10, 280, 56, scope_id=rev_id, accent=acc_col, bg=0xff451404),
        make_widget(102, "RotaryKnob", "Master", 820, 10, 68, 66, poly_id, "polyGain", 0.0, 1.0, 0.72, acc_col, plate_col, txt_col),
        # Upper row: Oscillator 1 & 2, Filter curve + Ladder
        make_widget(103, "Shape", "", 22, 82, 420, 148, accent=0xff431407, bg=plate_col, corner=8.0),
        make_widget(104, "Shape", "", 454, 82, 444, 148, accent=0xff431407, bg=plate_col, corner=8.0),
        make_widget(105, "RotaryKnob", "Wave", 38, 102, 86, 114, osc_id, ids.get("osc_p", "waveform"), 0.0, 3.0, 1.0, acc_col, plate_col, txt_col),
        make_widget(106, "RotaryKnob", "Detune", 138, 102, 86, 114, osc_id, ids.get("osc_det", "detune"), 0.0, 1.0, 0.22, acc_col, plate_col, txt_col),
        make_widget(107, "RotaryKnob", "Drive", 238, 102, 86, 114, flt_id, "drive", 0.5, 4.0, 1.6, acc_col, plate_col, txt_col),
        make_widget(108, "SpectrumAnalyzer", "24dB Ladder", 470, 96, 232, 120, scope_id=rev_id, accent=acc_col, bg=0xff0d0704),
        make_widget(109, "RotaryKnob", "Cutoff", 714, 102, 84, 114, flt_id, "cutoffHz", 40.0, 16000.0, 2400.0, acc_col, plate_col, txt_col),
        make_widget(110, "RotaryKnob", "Res", 804, 102, 84, 114, flt_id, "resonance", 0.0, 0.96, 0.35, acc_col, plate_col, txt_col),
        # Middle row: Dual envelopes + Reverb / Echo
        make_widget(111, "EnvelopeView", "Filter Env", 22, 240, 260, 134, adsr_id, "attack", 0.005, 3.0, 0.04, acc_col, 0xff0f0805, txt_col),
        make_widget(112, "EnvelopeView", "Amp Env", 296, 240, 260, 134, adsr_id, "release", 0.04, 4.0, 0.55, acc_col, 0xff0f0805, txt_col),
        make_widget(113, "RotaryKnob", "Decay", 574, 246, 92, 120, rev_id, "decay", 0.1, 0.96, 0.72, acc_col, plate_col, txt_col),
        make_widget(114, "RotaryKnob", "Space", 680, 246, 92, 120, rev_id, "mix", 0.0, 1.0, 0.32, acc_col, plate_col, txt_col),
        make_widget(115, "RotaryKnob", "Level", 786, 246, 92, 120, osc_id, "level", 0.0, 1.0, 0.8, acc_col, plate_col, txt_col),
        # Wheels + 5-octave keyboard along bottom
        make_widget(116, "VerticalSlider", "Pitch", 22, 392, 40, 108, osc_id, ids.get("osc_det", "detune"), 0.0, 1.0, 0.5, acc_col, plate_col, txt_col),
        make_widget(117, "VerticalSlider", "Mod", 70, 392, 40, 108, flt_id, "morph", 0.0, 1.0, 0.25, acc_col, plate_col, txt_col),
        make_widget(118, "Keyboard", "Keys", 124, 392, 774, 108, accent=acc_col),
    ]
    return {
        "width": 920,
        "height": 520,
        "panelTitle": title,
        "lookMode": "Hardware",
        "knobStyle": "ClassicFluted",
        "meterStyle": "NeonBar",
        "fontName": "Inter",
        "hasWoodCheeks": True,
        "backgroundColor": bg_col,
        "plateColor": plate_col,
        "accentColor": acc_col,
        "textColor": txt_col,
        "knobsColor": acc_col,
        "gpuShaderEnabled": False,
        "widgets": widgets,
    }


def build_walnut_six_panel(title: str, ids: dict[str, int], shader_src: str | None = None) -> dict[str, Any]:
    bg_col, brushed_col, sky_acc, txt_col = 0xff1c140e, 0xffd1d5db, 0xfff59e0b if shader_src else 0xff38bdf8, 0xff111827
    osc_id = ids.get("osc", 12)
    flt_id = ids.get("flt", 13)
    adsr_id = ids.get("adsr", 14)
    rev_id = ids.get("rev", 3)
    poly_id = ids.get("poly", 2)
    top_display = (
        make_widget(103, "ShaderViewport", "Tube Glow", 34, 52, 852, 134, accent=sky_acc, bg=0xff120a05, shader_src=shader_src)
        if shader_src else
        make_widget(103, "SpectrumAnalyzer", "Filter", 34, 52, 852, 134, scope_id=flt_id, accent=sky_acc, bg=0xff0a1322)
    )
    widgets = [
        make_widget(100, "Shape", "", 18, 12, 884, 386, accent=0xff9ca3af, bg=brushed_col, corner=6.0),
        make_widget(101, "Label", title, 34, 20, 220, 26, text=txt_col),
        make_widget(102, "Label", "8 VOICE ANALOG POLYSYNTH", 680, 22, 200, 20, text=0xff4b5563),
        top_display,
        # Three left waveform selector buttons
        make_widget(104, "ToggleButton", "SAW", 34, 210, 88, 36, osc_id, ids.get("osc_p", "waveform"), 0.0, 2.0, 1.0, sky_acc, 0xff1f2937, 0xfff8fafc),
        make_widget(105, "ToggleButton", "PULSE", 34, 256, 88, 36, osc_id, ids.get("osc_p", "waveform"), 0.0, 2.0, 2.0, sky_acc, 0xff1f2937, 0xfff8fafc),
        make_widget(106, "ToggleButton", "SINE", 34, 302, 88, 36, osc_id, ids.get("osc_p", "waveform"), 0.0, 2.0, 0.0, sky_acc, 0xff1f2937, 0xfff8fafc),
        # Brushed steel knobs across Oscillator, Filter Env, Output
        make_widget(107, "RotaryKnob", "Detune", 150, 224, 86, 120, osc_id, ids.get("osc_det", "detune"), 0.0, 1.0, 0.25, sky_acc, brushed_col, txt_col),
        make_widget(108, "RotaryKnob", "Sub", 248, 224, 86, 120, osc_id, "level", 0.0, 1.0, 0.8, sky_acc, brushed_col, txt_col),
        make_widget(109, "RotaryKnob", "Cutoff", 376, 224, 86, 120, flt_id, "cutoffHz", 40.0, 16000.0, 2800.0, sky_acc, brushed_col, txt_col),
        make_widget(110, "RotaryKnob", "Attack", 476, 224, 86, 120, adsr_id, "attack", 0.005, 3.0, 0.04, sky_acc, brushed_col, txt_col),
        make_widget(111, "RotaryKnob", "Release", 576, 224, 86, 120, adsr_id, "release", 0.04, 4.0, 0.65, sky_acc, brushed_col, txt_col),
        make_widget(112, "RotaryKnob", "Space", 698, 224, 86, 120, rev_id, "mix", 0.0, 1.0, 0.32, sky_acc, brushed_col, txt_col),
        make_widget(113, "VerticalSlider", "Volume", 808, 212, 56, 142, poly_id, "polyGain", 0.0, 1.0, 0.72, sky_acc, brushed_col, txt_col),
        make_widget(114, "Keyboard", "Keys", 18, 404, 884, 98, accent=sky_acc),
    ]
    return {
        "width": 920,
        "height": 520,
        "panelTitle": title,
        "lookMode": "Hardware",
        "knobStyle": "HardwareCap",
        "meterStyle": "Segmented",
        "fontName": "Inter",
        "hasWoodCheeks": True,
        "backgroundColor": bg_col,
        "plateColor": brushed_col,
        "accentColor": sky_acc,
        "textColor": txt_col,
        "knobsColor": 0xff1f2937,
        "gpuShaderEnabled": bool(shader_src),
        **({"shaderPresetId": "custom", "customFragmentShader": shader_src} if shader_src else {}),
        "widgets": widgets,
    }


def build_gyre16_panel(title: str, ids: dict[str, int]) -> dict[str, Any]:
    bg_col, plate_col, acc_col, txt_col = 0xff06070a, 0xff0c0e14, 0xffa855f7, 0xfff8fafc
    osc_id = ids.get("osc", 12)
    flt_id = ids.get("flt", 13)
    adsr_id = ids.get("adsr", 14)
    sat_id = ids.get("sat", 4)
    rev_id = ids.get("rev", 3)
    poly_id = ids.get("poly", 2)
    widgets = [
        make_widget(100, "RadialStepSequencer", "Orbit", 24, 24, 412, 366, accent=acc_col, bg=0xff050608),
        make_widget(101, "Label", title, 456, 16, 220, 28, text=txt_col),
        make_widget(102, "ToggleButton", "Run", 790, 14, 106, 30, rev_id, "mix", 0.0, 1.0, 0.35, acc_col, plate_col, txt_col),
        make_widget(103, "Shape", "", 456, 54, 440, 144, accent=0xff1e293b, bg=plate_col, corner=8.0),
        make_widget(104, "Shape", "", 456, 208, 440, 182, accent=0xff1e293b, bg=plate_col, corner=8.0),
        make_widget(105, "RotaryKnob", "Shape", 472, 74, 92, 114, osc_id, ids.get("osc_p", "waveform"), 0.0, 3.0, 1.0, 0xfff59e0b, plate_col, txt_col),
        make_widget(106, "RotaryKnob", "Detune", 576, 74, 92, 114, osc_id, ids.get("osc_det", "detune"), 0.0, 1.0, 0.28, 0xfff59e0b, plate_col, txt_col),
        make_widget(107, "RotaryKnob", "Cutoff", 680, 74, 92, 114, flt_id, "cutoffHz", 40.0, 16000.0, 3200.0, 0xfff43f5e, plate_col, txt_col),
        make_widget(108, "RotaryKnob", "Res", 784, 74, 92, 114, flt_id, "resonance", 0.0, 0.96, 0.35, 0xff38bdf8, plate_col, txt_col),
        make_widget(109, "RotaryKnob", "Bright", 472, 232, 130, 144, flt_id, "drive", 0.5, 4.0, 1.5, acc_col, plate_col, txt_col),
        make_widget(110, "RotaryKnob", "Decay", 614, 232, 90, 144, adsr_id, "decay", 0.02, 3.0, 0.45, acc_col, plate_col, txt_col),
        make_widget(111, "RotaryKnob", "Drive", 712, 232, 90, 144, sat_id, "drive", 1.0, 8.0, 2.0, 0xff22d3ee, plate_col, txt_col),
        make_widget(112, "VerticalSlider", "Level", 814, 226, 62, 152, poly_id, "polyGain", 0.0, 1.0, 0.72, 0xfff59e0b, plate_col, txt_col),
        make_widget(113, "Keyboard", "Keys", 24, 402, 872, 98, accent=0xffe2e8f0),
    ]
    return {
        "width": 920,
        "height": 520,
        "panelTitle": title,
        "lookMode": "Night",
        "knobStyle": "ArcGlow",
        "meterStyle": "NeonBar",
        "fontName": "Inter",
        "backgroundColor": bg_col,
        "plateColor": plate_col,
        "accentColor": acc_col,
        "textColor": txt_col,
        "knobsColor": acc_col,
        "gpuShaderEnabled": True,
        "shaderPresetId": "custom",
        "customFragmentShader": SHADER_CELESTIAL_SPHERES,
        "widgets": widgets,
    }


def build_game_3d_scene(
    title: str,
    zone_label: str,
    counter_label: str,
    accent: int = 0xff22d3ee,
    bg: int = 0xff091119,
) -> dict[str, Any]:
    return {
        "width": 920,
        "height": 520,
        "panelTitle": title,
        "lookMode": "Night",
        "knobStyle": "ArcGlow",
        "meterStyle": "NeonBar",
        "fontName": "Inter",
        "backgroundColor": bg,
        "plateColor": 0xff111c28,
        "accentColor": accent,
        "textColor": 0xfff8fafc,
        "knobsColor": accent,
        "gpuShaderEnabled": False,
        "widgets": [
            make_widget(100, "Label", zone_label, 18, 12, 280, 32, text=0xfff8fafc),
            make_widget(101, "LedReadout", counter_label, 720, 8, 182, 40, accent=accent, bg=0xff0f172a, text=accent),
            make_widget(102, "Viewport3D", title, 18, 54, 884, 404, accent=accent, bg=0xff060a10),
            make_widget(103, "HorizontalSlider", "Cam Zoom", 18, 468, 260, 40, accent=accent, bg=0xff111c28, text=0xfff8fafc),
            make_widget(104, "ToggleButton", "Reset World", 726, 468, 176, 40, accent=accent, bg=0xff111c28, text=0xfff8fafc),
        ],
    }


# ---------------------------------------------------------------------------
# Self-Contained Offline WebView2 HTML/CSS/JS Builders (Reflections & Metal)
# ---------------------------------------------------------------------------

def build_webview_boutique_skin(
    title: str,
    subtitle: str,
    style_variant: str,
    ctrl_specs: list[tuple[str, int, str, float, float, float]],
    has_keyboard: bool = True,
) -> dict[str, Any]:
    """
    Compact, responsive, photorealistic WebView2 skin with glass/brushed-metal gradients,
    floor reflections, SVG glow, and live window.__PLUGIT__ bindings (< 3.5 KB total).
    """
    palettes = {
        "nebula": ("#0d1428", "#131d3a", "#6366f1", "#eef2ff", "linear-gradient(155deg,#172347,#0a0f20)"),
        "reel": ("#ebe3d1", "#d4d8de", "#ea580c", "#1e293b", "linear-gradient(180deg,#dce0e6 0%,#b8bfc9 40%,#ebe3d1 41%)"),
        "lumen": ("#090708", "#3b170c", "#f59e0b", "#fef3c7", "radial-gradient(circle at 50% 24%,#4a2c16,#080607 68%)"),
        "tessera": ("#eceee9", "#ffffff", "#f97316", "#1e293b", "linear-gradient(160deg,#f7f8f5,#dde2dc)"),
        "arcturus": ("#140d09", "#241610", "#f97316", "#fff7ed", "linear-gradient(165deg,#24150e,#0e0806)"),
        "game3d": ("#081410", "#11221b", "#34d399", "#ecfdf5", "radial-gradient(circle at 50% 45%,#1d4b2f,#081410)"),
    }
    bg, card, acc, txt, chassis_grad = palettes.get(style_variant, palettes["nebula"])

    knobs_html = "".join(
        f'<div class="ctl"><div class="knob" data-nid="{nid}" data-p="{pname}" data-min="{mn}" data-max="{mx}" data-v="{df}">'
        f'<div class="cap"><span class="ind"></span></div></div><label>{lbl}</label></div>'
        for lbl, nid, pname, mn, mx, df in ctrl_specs
    )
    keys_html = '<div class="keys" id="kb"></div>' if has_keyboard else ""

    html = (
        f'<div class="chassis"><header><div><h1>{title}</h1><span>{subtitle}</span></div>'
        f'<div class="led" id="led">LIVE 0.0 dB</div></header>'
        f'<div class="stage"><canvas id="viz" width="420" height="72"></canvas></div>'
        f'<div class="grid">{knobs_html}</div>{keys_html}</div>'
    )
    css = (
        f'*{{box-sizing:border-box;user-select:none;font-family:system-ui,sans-serif}}'
        f'body{{margin:0;height:100vh;background:{bg};color:{txt};display:flex;align-items:center;justify-content:center;overflow:hidden}}'
        f'.chassis{{width:96%;height:94%;border-radius:14px;background:{chassis_grad};padding:14px 18px;display:flex;flex-direction:column;gap:10px;'
        f'box-shadow:0 22px 50px rgba(0,0,0,.65),inset 0 1px 0 rgba(255,255,255,.16);border:1px solid rgba(255,255,255,.12)}}'
        f'header{{display:flex;justify-content:space-between;align-items:center}}'
        f'h1{{margin:0;font-size:16px;letter-spacing:.18em}}header span{{font-size:10px;opacity:.65;letter-spacing:.1em}}'
        f'.led{{padding:4px 10px;border-radius:6px;background:rgba(0,0,0,.45);border:1px solid {acc};color:{acc};font-size:11px;font-weight:700}}'
        f'.stage{{height:76px;border-radius:10px;background:rgba(5,9,18,.78);border:1px solid rgba(255,255,255,.1);box-shadow:inset 0 2px 14px rgba(0,0,0,.85);overflow:hidden}}'
        f'#viz{{width:100%;height:100%}}.grid{{display:flex;flex:1;align-items:center;justify-content:space-around;gap:8px;'
        f'background:rgba(0,0,0,.18);border-radius:10px;padding:8px 12px}}'
        f'.ctl{{display:flex;flex-direction:column;align-items:center;gap:6px;font-size:11px}}'
        f'.knob{{width:56px;height:56px;border-radius:50%;background:radial-gradient(circle at 32% 28%,#475569,#0f172a);'
        f'box-shadow:0 8px 14px rgba(0,0,0,.55),0 0 0 2px {acc};cursor:ns-resize;position:relative}}'
        f'.cap{{position:absolute;inset:6px;border-radius:50%;transform:rotate(-135deg)}}'
        f'.ind{{position:absolute;top:4px;left:50%;width:3px;height:10px;margin-left:-1.5px;background:{acc};border-radius:2px}}'
        f'.keys{{height:68px;display:flex;border-radius:6px;overflow:hidden;border:1px solid rgba(0,0,0,.5);box-shadow:0 12px 24px rgba(0,0,0,.55)}}'
        f'.k{{flex:1;background:linear-gradient(180deg,#fff,#e2e8f0);border-right:1px solid #94a3b8;position:relative;cursor:pointer}}'
        f'.k.b{{flex:0 0 60%;margin:0 -6px;height:62%;background:linear-gradient(180deg,#334155,#090d16);z-index:2;border-radius:0 0 3px 3px}}'
        f'.k.on{{background:{acc}}}'
    )
    js = (
        'const P=window.__PLUGIT__;document.querySelectorAll(".knob").forEach(k=>{let sy=0,nv=.5;'
        'const mn=+k.dataset.min,mx=+k.dataset.max,cap=k.querySelector(".cap");'
        'const rot=v=>{cap.style.transform=`rotate(${-135+v*270}deg)`};rot((+k.dataset.v-mn)/(mx-mn||1));'
        'k.onpointerdown=e=>{sy=e.clientY;k.setPointerCapture(e.pointerId);'
        'k.onpointermove=m=>{nv=Math.max(0,Math.min(1,nv+(sy-m.clientY)/120));sy=m.clientY;rot(nv);'
        'if(P)P.setParam(k.dataset.p,nv)};k.onpointerup=()=>{k.onpointermove=null}}});'
        'const kb=document.getElementById("kb");if(kb){[60,61,62,63,64,65,66,67,68,69,70,71,72].forEach(n=>{'
        'const b=[1,3,6,8,10].includes(n%12),d=document.createElement("div");d.className=b?"k b":"k";'
        'd.onpointerdown=()=>{d.classList.add("on");if(P)P.noteOn(n,105)};'
        'const up=()=>{d.classList.remove("on");if(P)P.noteOff(n)};d.onpointerup=up;d.onpointerleave=up;kb.appendChild(d)});}'
        'const c=document.getElementById("viz"),x=c?c.getContext("2d"):null;'
        'if(P&&x){P.onTelemetry(t=>{const r=Math.min(1,(t.rmsL||0)+(t.rmsR||0));'
        'const l=document.getElementById("led");if(l)l.textContent=`RMS ${(r*100).toFixed(0)}%`;'
        'x.clearRect(0,0,420,72);x.strokeStyle="' + acc + '";x.lineWidth=2;x.beginPath();'
        'for(let i=0;i<64;i++){const px=i/63*420,py=36+Math.sin(i*.35+Date.now()*.005)*26*(0.1+r);'
        'i?x.lineTo(px,py):x.moveTo(px,py)}x.stroke()})}'
    )

    widgets = [
        make_widget(101 + idx, "RotaryKnob", lbl, 40 + idx * 120, 410, 88, 96, nid, pname, mn, mx, df)
        for idx, (lbl, nid, pname, mn, mx, df) in enumerate(ctrl_specs)
    ]
    return {
        "width": 920,
        "height": 520,
        "panelTitle": title,
        "lookMode": "Glass",
        "knobStyle": "ArcGlow",
        "meterStyle": "NeonBar",
        "fontName": "Inter",
        "backgroundColor": int("0xff" + bg.lstrip("#"), 16),
        "plateColor": int("0xff" + card.lstrip("#"), 16),
        "accentColor": int("0xff" + acc.lstrip("#"), 16),
        "textColor": int("0xff" + txt.lstrip("#"), 16),
        "knobsColor": int("0xff" + acc.lstrip("#"), 16),
        "gpuShaderEnabled": False,
        "useWebViewUi": True,
        "webUiHtml": html,
        "webUiCss": css,
        "webUiJs": js,
        "widgets": widgets,
    }
