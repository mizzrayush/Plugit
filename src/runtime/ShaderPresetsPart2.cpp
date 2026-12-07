#include "plugit/runtime/ShaderPresets.h"

namespace plugit::runtime::detail {

void appendShaderPresetsPart2(std::vector<GlslShaderPreset>& out)
{
    static const GlslShaderPreset kPart2[] = {
        {
            "voronoi_caustics",
            "Voronoi Water Caustics",
            "Atmospheric",
            "Shimmering cellular underwater caustics pulsing with audio RMS and peak transients",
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

vec2 hash22(vec2 p) {
    p = vec2(dot(p, vec2(127.1, 311.7)), dot(p, vec2(269.5, 183.3)));
    return fract(sin(p) * 43758.5453);
}

void main() {
    vec2 uv = (v_uv - 0.5) * vec2(u_resolution.x / max(1.0, u_resolution.y), 1.0) * 5.0;
    vec2 iuv = floor(uv);
    vec2 fuv = fract(uv);
    float md = 8.0;
    for (int y = -1; y <= 1; ++y) {
        for (int x = -1; x <= 1; ++x) {
            vec2 nb = vec2(float(x), float(y));
            vec2 pt = hash22(iuv + nb);
            pt = 0.5 + 0.45 * sin(u_time * 0.75 + 6.2831 * pt + (u_xy - 0.5) * 2.0);
            float d = length(nb + pt - fuv);
            md = min(md, d);
        }
    }
    float ridge = pow(clamp(1.0 - md, 0.0, 1.0), 3.0) * (0.45 + u_rms * 0.8 + u_peak * 0.4);
    vec3 col = vec3(0.03, 0.06, 0.09) + u_accent * ridge * 0.72;
    fragColor = vec4(col, 1.0);
}
)GLSL"
        },
        {
            "synthwave_sun_grid",
            "Synthwave Solar Horizon",
            "Retro",
            "Segmented neon sun over audio-driven perspective retrowave wireframe grid",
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
    float hor = 0.48;
    vec3 col = mix(vec3(0.06, 0.02, 0.12), vec3(0.02, 0.04, 0.09), clamp(uv.y, 0.0, 1.0));
    if (uv.y >= hor) {
        vec2 p = vec2((uv.x - 0.5) * (u_resolution.x / max(1.0, u_resolution.y)), uv.y - hor - 0.16);
        float d = length(p);
        float sun = smoothstep(0.24 + u_rms * 0.04, 0.22, d);
        float stripes = step(0.18, fract((uv.y - hor) * 28.0 - u_time * 0.2));
        vec3 sunCol = mix(vec3(1.0, 0.28, 0.45), vec3(1.0, 0.85, 0.35), clamp((uv.y - hor) * 3.0, 0.0, 1.0));
        col += sunCol * sun * stripes * 0.75;
    } else {
        float z = (hor - uv.y) + 0.05;
        float gx = abs(fract((uv.x - 0.5) / z * 1.4) - 0.5);
        float gz = abs(fract(0.32 / z + u_time * 0.9) - 0.5);
        float grid = smoothstep(0.08, 0.0, min(gx, gz)) * (0.28 + u_peak * 0.7);
        col += u_accent * grid * 0.65;
    }
    fragColor = vec4(col, 1.0);
}
)GLSL"
        },
        {
            "pearl_refraction_glass",
            "Nacre Refractive Pearl",
            "Orb / Metallic",
            "Opalescent mother-of-pearl sheen with subtle iridescent Fresnel contours",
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
    vec2 p = (v_uv - 0.5) * vec2(u_resolution.x / max(1.0, u_resolution.y), 1.0);
    float ang = atan(p.y, p.x);
    float rad = length(p);
    float ripple = sin(rad * 14.0 - u_time * 0.9 + sin(ang * 3.0 + u_time * 0.4) * 1.5);
    vec3 irid = 0.5 + 0.5 * cos(vec3(0.0, 2.1, 4.2) + ripple * 0.9 + u_xy.x * 3.0);
    vec3 base = vec3(0.16, 0.22, 0.22);
    vec3 col = mix(base, irid * 0.38 + u_accent * 0.24, (0.25 + u_rms * 0.55) * exp(-rad * 1.4));
    fragColor = vec4(col, 1.0);
}
)GLSL"
        },
        {
            "oscilloscope_tunnel",
            "Harmonic Vector Tunnel",
            "Wavefield",
            "Concentric geometric oscilloscope rings modulated by real-time stereo spectrum",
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
    float r = max(0.04, length(uv - (u_xy - 0.5) * 0.2));
    int bin = int(clamp(abs(uv.x) * 31.0, 0.0, 31.0));
    float ring = abs(fract(1.0 / (r * 2.2) - u_time * 0.55) - 0.5);
    float glow = exp(-ring * 18.0) * (0.25 + u_spectrum[bin] * 0.8 + u_rms * 0.4);
    vec3 col = vec3(0.03, 0.045, 0.07) + u_accent * glow * 0.72;
    fragColor = vec4(col, 1.0);
}
)GLSL"
        },
        {
            "crt_phosphor_scan",
            "CRT Phosphor Raster",
            "Retro",
            "Deep dark broadcast CRT chassis with fine scanlines and phosphor beam bloom",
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
    float scan = 0.88 + 0.12 * sin(v_uv.y * u_resolution.y * 1.4);
    float wave = 0.5 + 0.18 * sin(v_uv.x * 12.0 + u_time * 2.4) * (0.3 + u_rms * 1.2);
    float beam = exp(-abs(v_uv.y - wave) * 26.0) * (0.28 + u_peak * 0.55);
    float vign = 1.0 - dot(v_uv - 0.5, v_uv - 0.5) * 0.9;
    vec3 col = (vec3(0.035, 0.055, 0.065) + u_accent * beam * 0.75) * scan * vign;
    fragColor = vec4(col, 1.0);
}
)GLSL"
        },
        {
            "fluid_ink_bloom",
            "Liquid Ink Turbulence",
            "Organic",
            "Silky multi-octave domain-warped ink field driven by RMS amplitude and XY cursor",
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
    vec2 p = (v_uv - 0.5) * 3.0;
    for (int i = 1; i <= 4; ++i) {
        float fi = float(i);
        p += vec2(sin(p.y * fi + u_time * 0.5 + u_xy.x), cos(p.x * fi - u_time * 0.4 + u_xy.y)) * (0.35 / fi);
    }
    float f = 0.5 + 0.5 * sin(p.x + p.y);
    vec3 col = mix(vec3(0.04, 0.05, 0.08), u_accent * 0.45, pow(f, 2.2) * (0.4 + u_rms * 0.8));
    fragColor = vec4(col, 1.0);
}
)GLSL"
        },
        {
            "solar_corona_3d",
            "Solar Eclipse Corona",
            "Orb / Metallic",
            "Glowing stellar corona rim pulsing radially with low-frequency spectrum energy",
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
    float flare = 0.5 + 0.5 * sin(atan(uv.y, uv.x) * 8.0 + u_time * 1.4);
    float ring = exp(-abs(d - 0.28) * 14.0) * (0.45 + u_rms * 0.9 + flare * 0.2);
    float core = smoothstep(0.26, 0.25, d);
    vec3 col = vec3(0.03, 0.025, 0.04) + u_accent * ring * (1.0 - core * 0.92);
    fragColor = vec4(col, 1.0);
}
)GLSL"
        },
        {
            "nebula_starfield",
            "Deep Space Nebula",
            "Atmospheric",
            "Multi-depth drifting starfield and cosmic dust cloud for planetary 3D scenes",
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
    vec2 uv = v_uv * 24.0;
    vec2 g = floor(uv);
    vec2 f = fract(uv) - 0.5;
    float rnd = fract(sin(dot(g, vec2(12.9898, 78.233))) * 43758.5453);
    float star = step(0.94, rnd) * smoothstep(0.18, 0.02, length(f)) * (0.5 + 0.5 * sin(u_time * 3.0 + rnd * 40.0));
    float dust = exp(-length(v_uv - 0.5) * 2.2) * (0.22 + u_rms * 0.45);
    vec3 col = vec3(0.02, 0.03, 0.065) + u_accent * dust * 0.5 + vec3(0.9, 0.95, 1.0) * star;
    fragColor = vec4(col, 1.0);
}
)GLSL"
        },
        {
            "vinyl_groove_sheen",
            "Analog Vinyl Turntable",
            "Hardware",
            "Spinning concentric micro-grooves with anisotropic studio specular reflection",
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
    float a = atan(uv.y, uv.x);
    float groove = 0.5 + 0.5 * sin(r * 160.0);
    float spec = pow(abs(cos(a + u_time * 0.25)), 6.0);
    vec3 col = vec3(0.06, 0.065, 0.075) + vec3(0.08) * groove * spec + u_accent * (spec * u_rms * 0.35);
    fragColor = vec4(col, 1.0);
}
)GLSL"
        },
        {
            "brushed_champagne_metal",
            "Brushed Anodized Alloy",
            "Hardware",
            "Precision horizontal brushed titanium faceplate gradient with warm edge sheen",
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
    float grain = fract(sin(floor(v_uv.y * u_resolution.y) * 91.7) * 43758.5453) * 0.025;
    float sheen = exp(-abs(v_uv.x - (0.35 + 0.3 * sin(u_time * 0.2))) * 2.4) * 0.07;
    vec3 col = vec3(0.11, 0.115, 0.125) + vec3(grain + sheen) + u_accent * (u_rms * 0.08);
    fragColor = vec4(col, 1.0);
}
)GLSL"
        },
        {
            "warm_walnut_studio",
            "Warm Boutique Walnut",
            "Hardware",
            "Dark walnut and dark brass console backdrop with soft ambient warmth",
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
    float w = sin(v_uv.y * 42.0 + sin(v_uv.x * 7.0) * 1.6) * 0.015;
    float v = 1.0 - dot(v_uv - 0.5, v_uv - 0.5) * 0.55;
    vec3 col = (vec3(0.13, 0.095, 0.075) + vec3(w * 0.8, w * 0.5, w * 0.3)) * v + u_accent * (u_rms * 0.10);
    fragColor = vec4(col, 1.0);
}
)GLSL"
        },
        {
            "cyber_hex_mesh",
            "Cyber Hex Lattice",
            "Geometric",
            "Hexagonal honeycomb circuit grid illuminating across live spectrum bins",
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
    vec2 p = v_uv * vec2(12.0 * (u_resolution.x / max(1.0, u_resolution.y)), 12.0);
    vec2 r = vec2(1.0, 1.73205);
    vec2 h = r * 0.5;
    vec2 a = mod(p, r) - h;
    vec2 b = mod(p - h, r) - h;
    vec2 gv = (dot(a, a) < dot(b, b)) ? a : b;
    float edge = 0.5 - max(abs(gv.x), dot(abs(gv), normalize(r)));
    float line = smoothstep(0.05, 0.0, edge) * (0.22 + u_rms * 0.75);
    vec3 col = vec3(0.035, 0.048, 0.072) + u_accent * line * 0.6;
    fragColor = vec4(col, 1.0);
}
)GLSL"
        }
    };
    for (const auto& s : kPart2)
        out.push_back(s);
}

} // namespace plugit::runtime::detail
