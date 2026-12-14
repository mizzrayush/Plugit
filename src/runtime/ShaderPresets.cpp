#include "plugit/runtime/ShaderPresets.h"

namespace plugit::runtime {

namespace detail {
void appendShaderPresetsPart2(std::vector<GlslShaderPreset>& out);
void appendShaderPresetsPart3(std::vector<GlslShaderPreset>& out);
} // namespace detail

const char* ShaderPresets::sharedVertexShader() noexcept
{
    return R"GLSL(
#version 330 core
layout(location = 0) in vec2 position;
out vec2 v_uv;
void main() {
    v_uv = position * 0.5 + 0.5;
    gl_Position = vec4(position, 0.0, 1.0);
}
)GLSL";
}

const std::vector<GlslShaderPreset>& ShaderPresets::catalog()
{
    static const std::vector<GlslShaderPreset> kPresets = []() {
        std::vector<GlslShaderPreset> list = {
        {
            "obsidian_grid",
            "Obsidian Cyan Pulse",
            "Atmospheric",
            "Deep obsidian surface with audio-reactive cyan radar grid & sub-bass glow",
            R"GLSL(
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

void main() {
    vec2 uv = (v_uv - 0.5) * vec2(u_resolution.x / max(1.0, u_resolution.y), 1.0);
    float d = length(uv - (u_xy - 0.5));
    float ring = exp(-abs(d - (0.22 + u_rms * 0.25)) * 18.0) * (0.35 + u_peak);
    vec2 g = abs(fract(uv * 8.0 - 0.5) - 0.5) / 0.025;
    float grid = clamp(1.0 - min(g.x, g.y), 0.0, 1.0) * 0.08;
    vec3 col = vec3(0.04, 0.055, 0.08) + u_accent * (grid + ring * 0.55);
    fragColor = vec4(col, 1.0);
}
)GLSL"
        },
        {
            "nacre_pearl",
            "Nacre Shimmer Pearl",
            "Orb / Metallic",
            "Iridescent translucent dark pearl gradient with drifting harmonic bokeh",
            R"GLSL(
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

void main() {
    vec2 uv = (v_uv - 0.5) * vec2(u_resolution.x / max(1.0, u_resolution.y), 1.0);
    float r = length(uv);
    float wave = sin(uv.x * 6.0 + u_time * 0.7) * cos(uv.y * 5.0 - u_time * 0.5) * 0.08;
    float aura = exp(-r * 2.1) * (0.28 + u_rms * 0.65);
    vec3 base = vec3(0.16, 0.22, 0.22) + vec3(0.03, 0.05, 0.05) * wave;
    vec3 col = base + u_accent * aura * 0.42;
    fragColor = vec4(col, 1.0);
}
)GLSL"
        },
        {
            "aurora_ribbon",
            "Aurora Ribbon Flow",
            "Wavefield",
            "Dual ribbon interference aurora modulated by real-time stereo spectrum",
            R"GLSL(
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

void main() {
    float idxF = clamp(v_uv.x * 31.0, 0.0, 31.0);
    int i0 = int(floor(idxF));
    float sp = u_spectrum[i0];
    float y1 = 0.5 + 0.16 * sin(v_uv.x * 7.0 + u_time * 1.1) + sp * 0.14;
    float y2 = 0.5 + 0.14 * cos(v_uv.x * 5.0 - u_time * 0.8) - u_rms * 0.12;
    float d1 = exp(-abs(v_uv.y - y1) * 16.0);
    float d2 = exp(-abs(v_uv.y - y2) * 14.0);
    vec3 col = vec3(0.04, 0.07, 0.11) + u_accent * (d1 * 0.65) + vec3(0.55, 0.35, 0.95) * (d2 * 0.45);
    fragColor = vec4(col, 1.0);
}
)GLSL"
        },
        {
            "plasma_wave",
            "Harmonic Plasma Wave",
            "Spectral",
            "Interference wavefield driven by RMS level and interactive XY coordinates",
            R"GLSL(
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

void main() {
    vec2 p = (v_uv - u_xy) * 6.0;
    float v = sin(p.x + u_time) + sin(p.y - u_time * 0.7) + sin(length(p) * (2.0 + u_rms * 3.0) - u_time * 1.8);
    float glow = clamp(v * 0.2 + 0.35, 0.0, 1.0);
    vec3 col = mix(vec3(0.05, 0.07, 0.10), u_accent * 0.55, glow * (0.4 + u_peak * 0.5));
    fragColor = vec4(col, 1.0);
}
)GLSL"
        },
        {
            "prism_rings",
            "Prism Resonance Rings",
            "Geometric",
            "Concentric resonant pulse rings responding cleanly to mid/high partials",
            R"GLSL(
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

void main() {
    vec2 uv = (v_uv - 0.5) * vec2(u_resolution.x / max(1.0, u_resolution.y), 1.0);
    float d = length(uv);
    float rings = sin(d * 28.0 - u_time * 3.0) * 0.5 + 0.5;
    float mask = exp(-d * 2.5) * pow(rings, 4.0) * (0.25 + u_rms * 1.4);
    vec3 col = vec3(0.05, 0.065, 0.095) + u_accent * mask;
    fragColor = vec4(col, 1.0);
}
)GLSL"
        },
        {
            "808_heat",
            "Analog 808 Warmth",
            "Hardware",
            "Subtle dark brushed charcoal faceplate glow with warm copper-amber pulse",
            R"GLSL(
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

void main() {
    float vign = clamp(1.0 - length(v_uv - 0.5) * 0.85, 0.25, 1.0);
    float pulse = (u_rms * 0.35 + u_peak * 0.25) * exp(-length(v_uv - vec2(0.5, 0.85)) * 2.6);
    vec3 col = vec3(0.115, 0.118, 0.110) * vign + u_accent * pulse;
    fragColor = vec4(col, 1.0);
}
)GLSL"
        },
        {
            "spectrum_horizon",
            "3D Spectrum Horizon",
            "Spectral",
            "Perspective synthwave/studio floor horizon reactive to live 32-band energy",
            R"GLSL(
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

void main() {
    float horizon = 0.52;
    vec3 col = vec3(0.04, 0.06, 0.10);
    if (v_uv.y < horizon) {
        float z = (horizon - v_uv.y) + 0.04;
        float gx = abs(fract((v_uv.x - 0.5) / z * 1.6) - 0.5);
        float gz = abs(fract(0.35 / z + u_time * 0.8) - 0.5);
        float line = smoothstep(0.08, 0.0, min(gx, gz)) * (0.25 + u_rms * 0.8);
        col += u_accent * line * 0.65;
    } else {
        int b = int(clamp(v_uv.x * 31.0, 0.0, 31.0));
        float bar = step(v_uv.y - horizon, u_spectrum[b] * 0.32);
        col += u_accent * bar * 0.25;
    }
    fragColor = vec4(col, 1.0);
}
)GLSL"
        },
        {
            "minimal_matte",
            "Minimal Studio Vignette",
            "Minimal",
            "Clean matte dark studio gradient with subtle reactive accent vignette",
            R"GLSL(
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

void main() {
    float r = length(v_uv - 0.5);
    vec3 col = vec3(0.065, 0.082, 0.112) * (1.05 - r * 0.45) + u_accent * (u_rms * 0.12 * exp(-r * 2.0));
    fragColor = vec4(col, 1.0);
}
)GLSL"
        }
        };
        detail::appendShaderPresetsPart2(list);
        detail::appendShaderPresetsPart3(list);
        return list;
    }();
    return kPresets;
}

const GlslShaderPreset* ShaderPresets::find(std::string_view id) noexcept
{
    if (id == "radio_cosmos") id = "nebula_starfield";
    else if (id == "analog_grid_pulse") id = "obsidian_grid";
    else if (id == "nacre_pearl_waves") id = "nacre_pearl";
    else if (id == "pendulum_phase_arcs") id = "aurora_ribbon";

    for (const auto& p : catalog()) {
        if (p.id == id) return &p;
    }
    return nullptr;
}

ShaderValidationResult ShaderPresets::validateFragmentSource(std::string_view glsl) noexcept
{
    if (glsl.empty())
        return {false, "Fragment shader source is empty"};
    if (glsl.find("main") == std::string_view::npos)
        return {false, "Shader must define void main()"};
    if (glsl.find("gl_FragColor") == std::string_view::npos && glsl.find("fragColor") == std::string_view::npos)
        return {false, "Fragment shader must write gl_FragColor (GLSL 120) or fragColor"};
    int braces = 0;
    for (char c : glsl) {
        if (c == '{') ++braces;
        else if (c == '}') {
            if (--braces < 0) return {false, "Unmatched closing brace '}' in shader"};
        }
    }
    if (braces != 0)
        return {false, "Unclosed '{' brace in shader"};
    return {true, {}};
}

} // namespace plugit::runtime
