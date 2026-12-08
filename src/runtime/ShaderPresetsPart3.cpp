#include "plugit/runtime/ShaderPresets.h"

namespace plugit::runtime::detail {

void appendShaderPresetsPart3(std::vector<GlslShaderPreset>& out)
{
    static const GlslShaderPreset kPart3[] = {
        {
            "prism_dispersion",
            "Optical Prism Dispersion",
            "Orb / Metallic",
            "Refractive RGB chromatic spectral sweep responsive to XY modulation and level",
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
    float shift = 0.06 + u_rms * 0.14;
    float x = v_uv.x - (u_xy.x - 0.5) * 0.25;
    float r = exp(-abs(x - 0.5 - shift) * 6.0);
    float g = exp(-abs(x - 0.5) * 6.0);
    float b = exp(-abs(x - 0.5 + shift) * 6.0);
    vec3 col = vec3(0.05, 0.06, 0.09) + vec3(r, g, b) * (0.26 + u_peak * 0.35);
    fragColor = vec4(col, 1.0);
}
)GLSL"
        },
        {
            "harmonic_lissajous",
            "Lissajous Phase Scope",
            "Wavefield",
            "Harmonic X/Y phase Lissajous glow trace driven by XY pad and audio intensity",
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
    float lx = 0.28 * sin(u_time * 1.7 + uv.y * 6.0);
    float ly = 0.24 * cos(u_time * 1.3 + uv.x * 5.0 + u_xy.x * 3.14);
    float d = length(uv - vec2(lx, ly));
    float glow = exp(-d * 10.0) * (0.35 + u_rms * 0.85);
    vec3 col = vec3(0.03, 0.05, 0.08) + u_accent * glow;
    fragColor = vec4(col, 1.0);
}
)GLSL"
        },
        {
            "analog_tape_reels",
            "Dual Tape Reel Transport",
            "Hardware",
            "Subtle rotating reel-to-reel studio transport glow beneath brushed tape deck plates",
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
    vec2 uv = v_uv;
    float ar = u_resolution.x / max(1.0, u_resolution.y);
    vec2 p1 = vec2((uv.x - 0.28) * ar, uv.y - 0.52);
    vec2 p2 = vec2((uv.x - 0.72) * ar, uv.y - 0.52);
    float r1 = exp(-abs(length(p1) - 0.22) * 32.0);
    float r2 = exp(-abs(length(p2) - 0.22) * 32.0);
    float sp1 = pow(abs(sin(atan(p1.y, p1.x) * 3.0 + u_time * 2.1)), 6.0) * smoothstep(0.24, 0.05, length(p1));
    float sp2 = pow(abs(sin(atan(p2.y, p2.x) * 3.0 + u_time * 2.1)), 6.0) * smoothstep(0.24, 0.05, length(p2));
    vec3 col = vec3(0.09, 0.085, 0.08) + u_accent * ((r1 + r2) * 0.28 + (sp1 + sp2) * (0.14 + u_rms * 0.25));
    fragColor = vec4(col, 1.0);
}
)GLSL"
        },
        {
            "frost_crystal_glass",
            "Arctic Frost Glass",
            "Minimal",
            "Bright frosted Nordic glass backdrop with crisp soft-blue ambient gradients",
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
    float g = exp(-length(v_uv - vec2(0.5, 0.35)) * 1.8);
    vec3 col = mix(vec3(0.84, 0.89, 0.92), vec3(0.95, 0.98, 0.99), g) + u_accent * (u_rms * 0.06);
    fragColor = vec4(col, 1.0);
}
)GLSL"
        },
        {
            "emerald_matrix_rain",
            "Matrix Code Cascade",
            "Digital",
            "Vertical spectral phosphor columns cascading softly in deep obsidian slate",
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
    float colIdx = floor(v_uv.x * 32.0);
    int b = int(clamp(colIdx, 0.0, 31.0));
    float spd = 0.6 + fract(sin(colIdx * 17.3) * 4375.5) * 1.4;
    float drop = fract(v_uv.y + u_time * spd * 0.35 + colIdx * 0.13);
    float trail = pow(1.0 - drop, 4.0) * (0.25 + u_spectrum[b] * 0.9);
    vec3 col = vec3(0.025, 0.042, 0.05) + u_accent * trail * 0.45;
    fragColor = vec4(col, 1.0);
}
)GLSL"
        },
        {
            "velvet_bokeh_lights",
            "Studio Bokeh Warmth",
            "Atmospheric",
            "Soft out-of-focus studio lights drifting smoothly behind translucent controls",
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
    float acc = 0.0;
    for (int i = 0; i < 6; ++i) {
        float fi = float(i);
        vec2 c = vec2(sin(u_time * 0.3 + fi * 1.7), cos(u_time * 0.25 + fi * 2.3)) * 0.35;
        float d = length(uv - c);
        acc += smoothstep(0.22, 0.14, d) * 0.14;
    }
    vec3 col = vec3(0.05, 0.055, 0.085) + u_accent * acc * (0.6 + u_rms * 0.9);
    fragColor = vec4(col, 1.0);
}
)GLSL"
        },
        {
            "deep_ocean_sonar",
            "Deep Ocean Sonar Ping",
            "Atmospheric",
            "Sweeping radar sonar beam with fading sub-marine acoustic pings",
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
    float ang = mod(atan(uv.y, uv.x) - u_time * 1.1, 6.28318);
    float sweep = exp(-ang * 1.8) * smoothstep(0.6, 0.02, r);
    float rings = exp(-abs(fract(r * 5.0) - 0.5) * 24.0) * 0.2;
    vec3 col = vec3(0.02, 0.05, 0.08) + u_accent * (sweep * (0.28 + u_rms * 0.5) + rings);
    fragColor = vec4(col, 1.0);
}
)GLSL"
        },
        {
            "sunset_horizon_eq",
            "Amber Dusk Spectrum",
            "Spectral",
            "Warm dusk atmospheric gradient overlaid with smooth 32-band silhouette EQ",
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
    int b = int(clamp(v_uv.x * 31.0, 0.0, 31.0));
    float env = 0.22 + u_spectrum[b] * 0.42;
    float fill = smoothstep(env + 0.02, env - 0.02, v_uv.y);
    vec3 sky = mix(vec3(0.14, 0.06, 0.08), vec3(0.04, 0.05, 0.09), v_uv.y);
    vec3 col = mix(sky, u_accent * 0.42, fill * 0.55);
    fragColor = vec4(col, 1.0);
}
)GLSL"
        },
        {
            "monolith_topo_lines",
            "Topographic Elevation Map",
            "Minimal",
            "Fine contour elevation lines drifting smoothly like precision cartography",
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
    float h = sin(v_uv.x * 5.0 + u_time * 0.2) * cos(v_uv.y * 4.0 - u_time * 0.15)
            + 0.4 * sin(v_uv.x * 9.0 + v_uv.y * 7.0);
    float topo = exp(-abs(fract(h * 6.0) - 0.5) * 26.0) * (0.14 + u_rms * 0.28);
    vec3 col = vec3(0.055, 0.068, 0.088) + u_accent * topo;
    fragColor = vec4(col, 1.0);
}
)GLSL"
        },
        {
            "solstice_dark_aura",
            "Solstice Dark Studio",
            "Solstice Theme",
            "Deep anodized obsidian studio backdrop with electric cyan modulation aura",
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
    float d = length(v_uv - vec2(0.5, 0.45));
    float ring = exp(-abs(d - 0.34) * 16.0) * (0.2 + u_rms * 0.55);
    vec3 col = vec3(0.048, 0.058, 0.082) * (1.08 - d * 0.55) + u_accent * (ring + 0.06 * exp(-d * 2.2));
    fragColor = vec4(col, 1.0);
}
)GLSL"
        },
        {
            "solstice_warm_brass",
            "Solstice Warm Hardware",
            "Solstice Theme",
            "Boutique bronze-charcoal hardware faceplate with amber tube warmth vignette",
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
    float grain = fract(sin(floor(v_uv.y * u_resolution.y) * 57.1) * 23451.7) * 0.018;
    float warmth = exp(-length(v_uv - 0.5) * 1.9) * (0.2 + u_rms * 0.35);
    vec3 col = vec3(0.11, 0.095, 0.085) + vec3(grain) + vec3(0.88, 0.52, 0.22) * warmth * 0.32;
    fragColor = vec4(col, 1.0);
}
)GLSL"
        },
        {
            "solstice_light_porcelain",
            "Solstice Light & Flat",
            "Solstice Theme",
            "Architectural crisp matte porcelain light studio canvas with clean teal aura",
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
    vec3 col = mix(vec3(0.93, 0.95, 0.96), vec3(0.84, 0.88, 0.91), clamp(r * 1.1, 0.0, 1.0));
    col += u_accent * (u_rms * 0.05 * exp(-r * 2.0));
    fragColor = vec4(col, 1.0);
}
)GLSL"
        },
        {
            "aurora_ribbons",
            "Aurora Silk Ribbons",
            "Boutique Glass",
            "Layered silky chromatic prism ribbons floating over pastel morning mist with u_param modulation",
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
uniform float u_param0;
uniform float u_param1;

void main() {
    vec3 baseL = vec3(0.89, 0.85, 0.94);
    vec3 baseR = vec3(0.96, 0.87, 0.83);
    vec3 bg = mix(baseL, baseR, smoothstep(0.05, 0.95, v_uv.x));
    float env = smoothstep(0.10, 0.35, v_uv.x) * (1.0 - smoothstep(0.65, 0.92, v_uv.x));
    vec3 accum = vec3(0.0);
    float morph = u_param0 * 2.4 + (u_xy.x - 0.5) * 1.5;
    float spread = 0.08 + u_param1 * 0.14 + u_rms * 0.08;
    for (int i = 0; i < 9; ++i) {
        float fi = float(i) / 8.0;
        float sp = u_spectrum[min(31, i * 3)];
        float yWave = 0.51 + sin(v_uv.x * 5.2 + fi * 0.55 + u_time * 0.65 + morph) * spread * env
                           + cos(v_uv.x * 8.4 - fi * 0.7 + sp * 2.2) * 0.03 * env;
        float dist = abs(v_uv.y - yWave);
        float glow = exp(-dist * (36.0 + fi * 18.0)) * (0.16 + u_peak * 0.22);
        vec3 ribCol = mix(u_accent, vec3(0.45, 0.78, 0.95), fi);
        accum += ribCol * glow * env;
    }
    vec3 outCol = mix(bg, vec3(1.0), clamp(length(accum) * 0.25, 0.0, 0.4)) + accum * 0.55 - (1.0 - env) * 0.01;
    fragColor = vec4(clamp(outCol, 0.0, 1.0), 1.0);
}
)GLSL"
        },
        {
            "stillwater_caustics",
            "Stillwater Caustic Ripple",
            "Wavefield",
            "Abyssal teal organic fluid surface with overlapping raindrop rings and u_param shimmer",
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
uniform float u_param0;
uniform float u_param1;

float hash21(vec2 p) {
    p = fract(p * vec2(123.34, 456.21));
    p += dot(p, p + 45.32);
    return fract(p.x * p.y);
}

void main() {
    float ar = u_resolution.x / max(1.0, u_resolution.y);
    vec2 uv = vec2(v_uv.x * ar, v_uv.y);
    float waves = 0.0;
    for (int i = 0; i < 4; ++i) {
        float fi = float(i);
        float age = fract(u_time * 0.22 + fi * 0.25);
        vec2 drop = vec2((0.28 + 0.45 * fract(fi * 0.37)) * ar, 0.32 + 0.35 * fract(fi * 0.61));
        vec2 dVec = uv - drop;
        dVec.y *= 1.9;
        float dist = length(dVec);
        float front = age * 0.65;
        float ring = sin((dist - front) * 95.0) * exp(-abs(dist - front) * 28.0) * (1.0 - age);
        waves += ring;
    }
    float caust = sin(uv.x * 11.0 + sin(uv.y * 8.0 + u_time * 0.6)) * cos(uv.y * 13.0 - u_time * 0.45);
    vec3 deepCol = vec3(0.032, 0.088, 0.105);
    vec3 surfCol = deepCol + vec3(0.04, 0.11, 0.13) * smoothstep(-0.5, 1.0, caust + u_param0 * 0.4)
                 + u_accent * (clamp(waves, -0.5, 1.0) * (0.28 + u_rms * 0.5 + u_param1 * 0.35));
    float vig = 1.0 - smoothstep(0.35, 0.85, length(v_uv - 0.5));
    fragColor = vec4(clamp(surfCol * (0.65 + 0.35 * vig), 0.0, 1.0), 1.0);
}
)GLSL"
        },
        {
            "pixel_starfield",
            "Pixel Retro Starfield",
            "Hardware",
            "Sharp grid-snapped cosmic pixel dustfield for 8-bit retro console layouts",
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
    vec2 cell = floor(v_uv * vec2(180.0, 110.0));
    float h = fract(sin(dot(cell, vec2(127.1, 311.7))) * 43758.5453);
    float star = step(0.992, h) * (0.4 + 0.6 * abs(sin(u_time * (1.5 + h * 4.0) + h * 20.0)));
    vec3 base = mix(vec3(0.055, 0.05, 0.14), vec3(0.035, 0.075, 0.16), v_uv.y);
    vec3 col = base + mix(u_accent, vec3(1.0, 0.45, 0.72), fract(h * 19.0)) * star * (0.6 + u_rms * 0.8);
    fragColor = vec4(col, 1.0);
}
)GLSL"
        }
    };
    for (const auto& s : kPart3)
        out.push_back(s);
}

} // namespace plugit::runtime::detail
