#include <string>

namespace plugit::model::detail {

std::string melodyaBackgroundGlsl()
{
    return R"GLSL(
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
    float aspect = u_resolution.x / max(1.0, u_resolution.y);
    vec2 uv = (v_uv - 0.5) * vec2(aspect, 1.0);
    float t = u_time * 0.22;

    float snap = clamp(u_param0, 0.0, 1.0);
    float formant = clamp((u_param1 + 12.0) / 24.0, 0.0, 1.0);
    float warp = clamp(u_param2, 0.0, 1.0);
    float shimmer = clamp(u_param3, 0.0, 1.0);

    vec3 deepSlate = vec3(0.025, 0.032, 0.058);
    vec3 indigo = vec3(0.24, 0.22, 0.72);
    vec3 cyanSilk = vec3(0.16, 0.78, 0.94);
    vec3 goldFormant = vec3(0.98, 0.72, 0.28);

    float wave1 = sin(uv.x * 4.5 + t * 1.4 + uv.y * 2.1);
    float wave2 = cos(uv.x * 6.2 - t * 1.1 - uv.y * 3.0);
    float veil = smoothstep(-0.3, 0.9, wave1 * 0.5 + wave2 * 0.5);

    int binIdx = int(clamp(v_uv.x * 26.0, 0.0, 31.0));
    float spec = clamp(u_spectrum[binIdx], 0.0, 1.0);

    vec3 tint = mix(indigo, mix(cyanSilk, goldFormant, formant * 0.65), 0.35 + snap * 0.45);
    vec3 col = deepSlate + tint * veil * (0.14 + u_rms * 0.22 + shimmer * 0.08);

    float line = exp(-abs(uv.y - 0.09 * sin(uv.x * 5.0 + t * 2.2) - spec * 0.14) * 26.0);
    col += mix(u_accent, goldFormant, warp) * line * (0.08 + spec * 0.28 + u_peak * 0.16);

    float vig = 1.0 - smoothstep(0.45, 1.38, length(uv * vec2(0.75, 1.05)));
    col *= (0.62 + 0.38 * vig);
    fragColor = vec4(clamp(col, 0.0, 1.0), 1.0);
}
)GLSL";
}

} // namespace plugit::model::detail
