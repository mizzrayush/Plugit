#include <string>

namespace plugit::model::detail {

std::string solarisBackgroundGlsl()
{
    std::string s;
    s.reserve(5500);
    s += R"GLSL(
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

float hash21(vec2 p) {
    p = fract(p * vec2(123.34, 456.21));
    p += dot(p, p + 45.32);
    return fract(p.x * p.y);
}

float noise2(vec2 p) {
    vec2 i = floor(p);
    vec2 f = fract(p);
    vec2 u = f * f * (3.0 - 2.0 * f);
    float a = hash21(i);
    float b = hash21(i + vec2(1.0, 0.0));
    float c = hash21(i + vec2(0.0, 1.0));
    float d = hash21(i + vec2(1.0, 1.0));
    return mix(mix(a, b, u.x), mix(c, d, u.x), u.y);
}

float fbm(vec2 p) {
    float v = 0.0;
    float a = 0.5;
    mat2 rot = mat2(0.80, -0.60, 0.60, 0.80);
    for (int i = 0; i < 4; ++i) {
        v += a * noise2(p);
        p = rot * p * 2.03 + vec2(1.7, 9.2);
        a *= 0.5;
    }
    return v;
}

void main() {
    float aspect = u_resolution.x / max(1.0, u_resolution.y);
    vec2 uv = (v_uv - 0.5) * vec2(aspect, 1.0);
    float t = u_time * 0.18;

    float vowel = clamp(u_param0, 0.0, 1.0);
    float cloud = clamp(u_param1, 0.0, 1.0);
    float shimmer = clamp(u_param2, 0.0, 1.0);
    float morph = clamp(u_param4, 0.0, 1.0);

    vec2 warp = vec2(
        fbm(uv * 2.1 + vec2(t, -t * 0.7)),
        fbm(uv * 2.1 + vec2(-t * 0.8, t * 0.9) + vec2(4.2, 1.3))
    );
    float veil = fbm(uv * 2.6 + warp * (1.2 + cloud * 1.4));

    int bLow = int(clamp(v_uv.x * 24.0, 0.0, 31.0));
    float specEnergy = clamp(u_spectrum[bLow], 0.0, 1.0);

    vec3 deepAbyss = vec3(0.016, 0.028, 0.058);
    vec3 tealGlow = vec3(0.11, 0.78, 0.72);
    vec3 solarAmber = vec3(0.98, 0.68, 0.28);
    vec3 coralBloom = vec3(0.94, 0.36, 0.58);

    float auroraBand = smoothstep(0.35, 0.88, veil + 0.16 * sin(uv.x * 3.0 + uv.y * 2.2 - t * 2.1));
    vec3 mistColor = mix(tealGlow, mix(coralBloom, solarAmber, vowel), morph * 0.65 + 0.25);

    vec3 col = deepAbyss;
    col += mistColor * auroraBand * (0.14 + u_rms * 0.22 + shimmer * 0.09);

    // Horizon caustic ripple driven by spectrum
    float ribbon = exp(-abs(uv.y + 0.08 * sin(uv.x * 4.5 + t * 2.6) - (specEnergy * 0.12 - 0.04)) * 18.0);
    col += mix(u_accent, solarAmber, 0.35) * ribbon * (0.05 + specEnergy * 0.18 + u_peak * 0.12);

    // Subtle micro-dust stars
    vec2 starGrid = fract(uv * 26.0) - 0.5;
    vec2 starCell = floor(uv * 26.0);
    float rnd = hash21(starCell);
    float twinkle = 0.5 + 0.5 * sin(u_time * (1.4 + rnd * 2.2) + rnd * 6.2831);
    float star = smoothstep(0.14, 0.0, length(starGrid)) * step(0.90, rnd) * twinkle;
    col += mix(vec3(0.75, 0.96, 1.0), solarAmber, rnd) * star * (0.30 + shimmer * 0.45);

    // Soft vignette so glass panels read crisply
    float vig = 1.0 - smoothstep(0.45, 1.35, length(uv * vec2(0.78, 1.05)));
    col *= (0.58 + 0.42 * vig);

    fragColor = vec4(clamp(col, 0.0, 1.0), 1.0);
}
)GLSL";
    return s;
}

std::string solarisCoronaOrbGlsl()
{
    std::string s;
    s.reserve(7500);
    s += R"GLSL(
#version 330 core
in vec2 v_uv;
out vec4 fragColor;

uniform vec2 u_resolution;
uniform float u_time;
uniform float u_rms;
uniform float u_peak;
uniform vec3 u_accent;
uniform vec2 u_xy;
uniform vec4 u_mouse;
uniform float u_spectrum[32];
uniform float u_param0;
uniform float u_param1;
uniform float u_param2;
uniform float u_param3;
uniform float u_param4;
uniform float u_param5;
uniform float u_param6;
uniform float u_param7;

mat2 rot2(float a) {
    float c = cos(a);
    float s = sin(a);
    return mat2(c, -s, s, c);
}

float sdBiolumCore(vec3 p, float t, float vowel, float cloud, float rms) {
    vec3 q = p;
    q.xz *= rot2(t * 0.55 + vowel * 2.4);
    q.yz *= rot2(t * 0.37 + cloud * 1.8);

    float r = 0.62 + 0.05 * rms;
    float wave = sin(q.x * (3.6 + vowel * 3.0) + t * 1.9)
               * sin(q.y * (3.4 + cloud * 3.2) - t * 1.5)
               * sin(q.z * 3.5 + t * 1.3);
    float orb = length(q) - r - wave * (0.055 + 0.075 * cloud + 0.06 * rms);

    // Inner gyroid lattice carving for liquid-crystal refraction feel
    float gy = abs(dot(sin(q * 4.8 + t * 0.9), cos(q.yzx * 4.8))) * 0.14 - 0.025;
    return mix(orb, max(orb, -gy * 0.55), 0.35 + 0.35 * vowel);
}

vec3 calcNormal(vec3 p, float t, float vowel, float cloud, float rms) {
    vec2 e = vec2(0.0025, 0.0);
    return normalize(vec3(
        sdBiolumCore(p + e.xyy, t, vowel, cloud, rms) - sdBiolumCore(p - e.xyy, t, vowel, cloud, rms),
        sdBiolumCore(p + e.yxy, t, vowel, cloud, rms) - sdBiolumCore(p - e.yxy, t, vowel, cloud, rms),
        sdBiolumCore(p + e.yyx, t, vowel, cloud, rms) - sdBiolumCore(p - e.yyx, t, vowel, cloud, rms)
    ));
}

void main() {
    float aspect = u_resolution.x / max(1.0, u_resolution.y);
    vec2 uv = (v_uv - 0.5) * vec2(aspect, 1.0);
    float t = u_time;

    float vowel   = clamp(u_param0, 0.0, 1.0);
    float cloud   = clamp(u_param1, 0.0, 1.0);
    float shimmer = clamp(u_param2, 0.0, 1.0);

    vec3 col = vec3(0.020, 0.036, 0.072);
    col += mix(vec3(0.05, 0.24, 0.28), vec3(0.28, 0.14, 0.22), vowel) * exp(-length(uv) * 2.2) * (0.45 + u_rms * 0.6);

    // 32-band circular spectral halo around the crystal core
    float rad = length(uv);
    float ang = atan(uv.y, uv.x);
    float binF = fract(ang / 6.2831853 + 1.0) * 31.0;
    int idx0 = int(floor(binF));
    int idx1 = min(31, idx0 + 1);
    float binMix = fract(binF);
    float specVal = mix(u_spectrum[idx0], u_spectrum[idx1], binMix);

    float ringR = 0.30 + 0.025 * sin(ang * 4.0 + t * 1.4) + specVal * 0.075;
    float halo = exp(-abs(rad - ringR) * 42.0) * (0.35 + specVal * 1.2 + u_peak * 0.5);
    vec3 irid = 0.5 + 0.5 * cos(ang * 2.0 + t * 0.8 + vec3(0.0, 2.1, 4.2));
    col += mix(u_accent, irid, 0.55) * halo * 0.85;

    // Orbital glowing dust satellites
    for (int k = 0; k < 5; ++k) {
        float fk = float(k);
        float a = t * (0.65 + fk * 0.17) + fk * 1.2566;
        vec2 sat = vec2(cos(a) * (0.35 + 0.03 * fk), sin(a * 1.3) * 0.23);
        float dSat = length(uv - sat);
        float gSat = exp(-dSat * (26.0 - shimmer * 8.0));
        col += mix(vec3(0.22, 0.94, 0.82), vec3(1.0, 0.72, 0.34), fract(fk * 0.37)) * gSat * 0.42;
    }

    // Raymarched 3D iridescent glass core (framed cleanly inside Solaris Core viewport)
    vec3 ro = vec3(0.0, 0.0, 2.62);
    vec3 rd = normalize(vec3(uv, -1.65));
    float dist = 0.0;
    bool hit = false;
    for (int step = 0; step < 34; ++step) {
        vec3 p = ro + rd * dist;
        float d = sdBiolumCore(p, t, vowel, cloud, u_rms);
        if (d < 0.0025) { hit = true; break; }
        dist += d * 0.85;
        if (dist > 4.2) break;
    }

    if (hit) {
        vec3 p = ro + rd * dist;
        vec3 n = calcNormal(p, t, vowel, cloud, u_rms);
        float fresnel = pow(1.0 - max(dot(n, -rd), 0.0), 2.6);
        vec3 keyL = normalize(vec3(0.65, 0.80, 0.70));
        float diff = max(dot(n, keyL), 0.0);
        vec3 hVec = normalize(keyL - rd);
        float spec = pow(max(dot(n, hVec), 0.0), 36.0);

        vec3 spectrumTint = 0.52 + 0.48 * cos(n.x * 2.8 + n.y * 2.2 + t * 0.6 + vec3(0.2, 2.0, 3.8) + vowel * 2.0);
        vec3 glassCore = mix(vec3(0.06, 0.16, 0.24), spectrumTint, 0.65) * (0.28 + 0.72 * diff);
        glassCore += vec3(0.32, 0.95, 0.88) * fresnel * (0.95 + shimmer * 0.55);
        glassCore += vec3(1.0, 0.92, 0.78) * spec * 0.85;
        col = mix(col, glassCore, 0.92);
    }

    // Interactive XY morph reticle reflecting current Vowel X / Cloud Mix Y
    vec2 targetUv = (vec2(vowel, cloud) - 0.5) * vec2(aspect * 0.82, 0.82);
    float cd = length(uv - targetUv);
    float reticle = exp(-abs(cd - 0.042) * 110.0) * 0.85 + exp(-cd * 48.0) * 0.55;
    col += mix(vec3(0.98, 0.78, 0.35), vec3(0.45, 0.98, 0.90), 0.5) * reticle;

    fragColor = vec4(clamp(col, 0.0, 1.0), 1.0);
}
)GLSL";
    return s;
}

} // namespace plugit::model::detail
