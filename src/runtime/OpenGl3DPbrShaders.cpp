#include "plugit/runtime/OpenGl3DPbrShaders.h"
#include "plugit/core/scene/SurfaceShaderCompiler.h"
#include <sstream>

namespace plugit::runtime {
namespace {

std::string extractSurfaceEvalFunction(const std::optional<core::scene::SurfaceProgramDesc>& surfaceProg)
{
    if (!surfaceProg.has_value() || surfaceProg->opCount == 0) {
        return
            "vec4 evalSurface(vec3 N, vec3 V) {\n"
            "    return vec4(1.0, 1.0, 1.0, 0.0);\n"
            "}\n";
    }
    const auto compiled = core::scene::SurfaceShaderCompiler::compileToGlsl(
        *surfaceProg, core::scene::calibratedPbrPreset(core::scene::PbrMaterialPreset::Chrome));
    const auto& src = compiled.fragmentShader;
    const size_t hPos = src.find("vec3 hash33(");
    const size_t mainPos = src.find("void main()");
    if (hPos == std::string::npos || mainPos == std::string::npos || mainPos <= hPos) {
        return
            "vec4 evalSurface(vec3 N, vec3 V) {\n"
            "    return vec4(1.0, 1.0, 1.0, 0.0);\n"
            "}\n";
    }
    std::string block = src.substr(hPos, mainPos - hPos);
    const size_t fnPos = block.find("evalSurfaceGraph(");
    if (fnPos != std::string::npos)
        block.replace(fnPos, std::string("evalSurfaceGraph(").size(), "evalSurface(");
    // Remap uBaseAlbedo -> vec3(1.0) inside Surface function if fallback triggers
    size_t uPos = 0;
    while ((uPos = block.find("uBaseAlbedo", uPos)) != std::string::npos) {
        block.replace(uPos, std::string("uBaseAlbedo").size(), "uAlbedo.rgb");
    }
    return block;
}

} // namespace

std::string OpenGl3DPbrShaders::shadowDepthVertexShader()
{
    return
        "#version 330 core\n"
        "layout(location = 0) in vec3 aPos;\n"
        "layout(location = 3) in mat4 aInstModel;\n"
        "uniform mat4 uLightViewProj;\n"
        "uniform mat4 uModel;\n"
        "uniform int uUseInstancing;\n"
        "void main()\n"
        "{\n"
        "    mat4 m = (uUseInstancing != 0) ? aInstModel : uModel;\n"
        "    gl_Position = uLightViewProj * m * vec4(aPos, 1.0);\n"
        "}\n";
}

std::string OpenGl3DPbrShaders::shadowDepthFragmentShader()
{
    return
        "#version 330 core\n"
        "out vec4 outDepth;\n"
        "void main()\n"
        "{\n"
        "    float d = gl_FragCoord.z;\n"
        "    outDepth = vec4(d, d, d, 1.0);\n"
        "}\n";
}

std::string OpenGl3DPbrShaders::pbrGeometryVertexShader()
{
    return
        "#version 330 core\n"
        "layout(location = 0) in vec3 aPos;\n"
        "layout(location = 1) in vec3 aNormal;\n"
        "layout(location = 2) in vec2 aUv;\n"
        "layout(location = 3) in mat4 aInstModel;\n"
        "layout(location = 7) in float aInstFft;\n"
        "uniform mat4 uModel;\n"
        "uniform mat4 uViewProj;\n"
        "uniform int uUseInstancing;\n"
        "out vec3 vWorldPos;\n"
        "out vec3 vWorldNormal;\n"
        "out vec2 vUv;\n"
        "out float vFft;\n"
        "void main()\n"
        "{\n"
        "    mat4 m = (uUseInstancing != 0) ? aInstModel : uModel;\n"
        "    vec4 wp = m * vec4(aPos, 1.0);\n"
        "    vWorldPos = wp.xyz;\n"
        "    vWorldNormal = normalize(mat3(transpose(inverse(m))) * aNormal);\n"
        "    vUv = aUv;\n"
        "    vFft = (uUseInstancing != 0) ? aInstFft : 0.0;\n"
        "    gl_Position = uViewProj * wp;\n"
        "}\n";
}

std::string OpenGl3DPbrShaders::pbrGeometryFragmentShader(
    const std::optional<core::scene::SurfaceProgramDesc>& surfaceProg)
{
    const bool hasSurf = (surfaceProg.has_value() && surfaceProg->opCount > 0);
    std::ostringstream os;
    os << "#version 330 core\n"
       << "in vec3 vWorldPos;\n"
       << "in vec3 vWorldNormal;\n"
       << "in vec2 vUv;\n"
       << "in float vFft;\n"
       << "out vec4 outColor;\n"
       << "uniform vec3 uCameraPos;\n"
       << "uniform vec4 uAlbedo;\n"
       << "uniform float uMetallic;\n"
       << "uniform float uRoughness;\n"
       << "uniform float uClearcoat;\n"
       << "uniform vec3 uEmission;\n"
       << "uniform float uEmissionInt;\n"
       << "uniform int uLightCount;\n"
       << "uniform vec4 uLightPosType[32];\n"
       << "uniform vec4 uLightDirSpot[32];\n"
       << "uniform vec4 uLightColorInt[32];\n"
       << "uniform int uLightShadowIdx[32];\n"
       << "uniform mat4 uLightViewProj[16];\n"
       << "uniform sampler2DArray uShadowMaps;\n"
       << "uniform sampler2D uTex[4];\n"
       << "uniform int uHasAlbedoTex;\n"
       << "uniform sampler2D uEnvMap;\n"
       << "uniform sampler2D uIrradianceMap;\n"
       << "uniform sampler2D uPrefilterMap;\n"
       << "uniform sampler2D uBrdfLut;\n"
       << "uniform float uEnvRotRad;\n"
       << "uniform float uEnvIntensity;\n"
       << "uniform float uEnvBlur;\n"
       << "uniform vec3 uFogColor;\n"
       << "uniform float uFogDensity;\n"
       << "uniform float uFogBaseHeight;\n"
       << "uniform float uFogFalloff;\n"
       << "uniform int uIsMirror;\n"
       << "uniform mat4 uMirrorViewProj;\n"
       << "uniform sampler2D uMirrorTex;\n"
       << "const float PI = 3.14159265359;\n"
       << extractSurfaceEvalFunction(surfaceProg)
       << "vec2 dirToEqui(vec3 d) {\n"
       << "    vec3 n = normalize(d);\n"
       << "    float u = fract(atan(n.x, n.z) / (2.0 * PI) + 0.5 + uEnvRotRad / (2.0 * PI));\n"
       << "    float v = 1.0 - acos(clamp(n.y, -1.0, 1.0)) / PI;\n"
       << "    return vec2(u, clamp(v, 0.0, 1.0));\n"
       << "}\n"
       << "float distGgx(vec3 N, vec3 H, float r) {\n"
       << "    float a = r * r; float a2 = a * a;\n"
       << "    float ndh = max(dot(N, H), 0.0);\n"
       << "    float denom = ndh * ndh * (a2 - 1.0) + 1.0;\n"
       << "    return a2 / max(1e-5, PI * denom * denom);\n"
       << "}\n"
       << "float geoSchlick(float ndv, float r) {\n"
       << "    float k = (r + 1.0); k = (k * k) / 8.0;\n"
       << "    return ndv / max(1e-5, ndv * (1.0 - k) + k);\n"
       << "}\n"
       << "float geoSmith(vec3 N, vec3 V, vec3 L, float r) {\n"
       << "    return geoSchlick(max(dot(N, V), 0.0), r) * geoSchlick(max(dot(N, L), 0.0), r);\n"
       << "}\n"
       << "float sampleShadowPcf(int layer, vec3 wp, vec3 N, vec3 L) {\n"
       << "    if (layer < 0 || layer >= 16) return 1.0;\n"
       << "    vec4 lc = uLightViewProj[layer] * vec4(wp, 1.0);\n"
       << "    vec3 proj = (lc.xyz / max(1e-4, lc.w)) * 0.5 + 0.5;\n"
       << "    if (proj.x < 0.0 || proj.x > 1.0 || proj.y < 0.0 || proj.y > 1.0 || proj.z > 1.0) return 1.0;\n"
       << "    float bias = max(0.004 * (1.0 - max(dot(N, L), 0.0)), 0.0008);\n"
       << "    vec2 texel = 1.0 / max(vec2(1.0), vec2(textureSize(uShadowMaps, 0).xy));\n"
       << "    float sh = 0.0;\n"
       << "    for (int y = -1; y <= 1; ++y) for (int x = -1; x <= 1; ++x) {\n"
       << "        float sd = texture(uShadowMaps, vec3(proj.xy + vec2(x, y) * texel, float(layer))).r;\n"
       << "        sh += (proj.z - bias > sd) ? 0.0 : 1.0;\n"
       << "    }\n"
       << "    return sh / 9.0;\n"
       << "}\n"
       << "void main()\n"
       << "{\n"
       << "    vec3 N = normalize(vWorldNormal);\n"
       << "    vec3 V = normalize(uCameraPos - vWorldPos);\n"
       << "    if (!gl_FrontFacing) N = -N;\n"
       << "    vec3 albedo = uAlbedo.rgb;\n"
       << "    if (uHasAlbedoTex != 0) albedo *= texture(uTex[0], vUv).rgb;\n";
    if (hasSurf) {
        os << "    vec4 surf = evalSurface(N, V);\n"
           << "    albedo = mix(albedo, surf.rgb, 0.72);\n";
    }
    os << "    float rough = clamp(uRoughness, 0.04, 1.0);\n"
       << "    float metal = clamp(uMetallic, 0.0, 1.0);\n"
       << "    vec3 F0 = mix(vec3(0.04), albedo, metal);\n"
       << "    vec3 Lo = vec3(0.0);\n"
       << "    int lcCount = clamp(uLightCount, 0, 32);\n"
       << "    for (int i = 0; i < lcCount; ++i) {\n"
       << "        int lType = int(uLightPosType[i].w + 0.5);\n"
       << "        vec3 L = normalize(-uLightDirSpot[i].xyz);\n"
       << "        float atten = 1.0;\n"
       << "        if (lType == 1 || lType == 2 || lType == 3) {\n"
       << "            vec3 toL = uLightPosType[i].xyz - vWorldPos;\n"
       << "            float d = length(toL);\n"
       << "            L = toL / max(1e-4, d);\n"
       << "            atten = 1.0 / (1.0 + 0.09 * d + 0.032 * d * d);\n"
       << "            if (lType == 2) {\n"
       << "                float spotCos = dot(-L, normalize(uLightDirSpot[i].xyz));\n"
       << "                atten *= smoothstep(uLightDirSpot[i].w, uLightDirSpot[i].w + 0.12, spotCos);\n"
       << "            }\n"
       << "        }\n"
       << "        vec3 H = normalize(V + L);\n"
       << "        float D = distGgx(N, H, rough);\n"
       << "        float G = geoSmith(N, V, L, rough);\n"
       << "        vec3 F = F0 + (1.0 - F0) * pow(clamp(1.0 - max(dot(H, V), 0.0), 0.0, 1.0), 5.0);\n"
       << "        vec3 spec = (D * G * F) / max(1e-4, 4.0 * max(dot(N, V), 0.0) * max(dot(N, L), 0.0));\n"
       << "        vec3 kD = (vec3(1.0) - F) * (1.0 - metal);\n"
       << "        float ndl = max(dot(N, L), 0.0);\n"
       << "        float vis = sampleShadowPcf(uLightShadowIdx[i], vWorldPos, N, L);\n"
       << "        Lo += (kD * albedo / PI + spec) * (uLightColorInt[i].rgb * uLightColorInt[i].w) * atten * ndl * vis;\n"
       << "    }\n"
       << "    float ndv = max(dot(N, V), 0.0);\n"
       << "    vec3 Fibl = F0 + (max(vec3(1.0 - rough), F0) - F0) * pow(clamp(1.0 - ndv, 0.0, 1.0), 5.0);\n"
       << "    vec3 irr = texture(uIrradianceMap, dirToEqui(N)).rgb;\n"
       << "    vec3 pref = textureLod(uPrefilterMap, dirToEqui(reflect(-V, N)), rough * 4.0).rgb;\n"
       << "    vec2 brdf = texture(uBrdfLut, vec2(ndv, rough)).rg;\n"
       << "    vec3 ambient = ((vec3(1.0) - Fibl) * (1.0 - metal) * irr * albedo + pref * (Fibl * brdf.x + brdf.y)) * max(0.0, uEnvIntensity);\n"
       << "    if (uClearcoat > 0.01) {\n"
       << "        ambient += pref * (0.18 * uClearcoat * max(0.0, uEnvIntensity));\n"
       << "    }\n"
       << "    vec3 color = Lo + ambient + uEmission * uEmissionInt + vFft * 0.15 * albedo;\n"
       << "    if (uIsMirror != 0) {\n"
       << "        vec4 mc = uMirrorViewProj * vec4(vWorldPos, 1.0);\n"
       << "        vec2 mUv = (mc.xy / max(1e-4, abs(mc.w))) * 0.5 + 0.5;\n"
       << "        vec3 mirrorCol = texture(uMirrorTex, clamp(mUv, vec2(0.002), vec2(0.998))).rgb;\n"
       << "        float fresnelM = clamp(0.18 + 0.82 * pow(1.0 - ndv, 4.0), 0.0, 1.0);\n"
       << "        color = mix(color, mirrorCol, fresnelM * (1.0 - rough * 0.65));\n"
       << "    }\n"
       << "    if (uFogDensity > 1e-5) {\n"
       << "        float d = length(vWorldPos - uCameraPos);\n"
       << "        float hf = exp(-max(0.0, vWorldPos.y - uFogBaseHeight) * max(0.0, uFogFalloff));\n"
       << "        float fAmt = 1.0 - exp(-uFogDensity * d * hf);\n"
       << "        color = mix(color, uFogColor, clamp(fAmt, 0.0, 1.0));\n"
       << "    }\n"
       << "    outColor = vec4(color, uAlbedo.a);\n"
       << "}\n";
    return os.str();
}

std::string OpenGl3DPbrShaders::skyDomeVertexShader()
{
    return fullscreenQuadVertexShader();
}

std::string OpenGl3DPbrShaders::skyDomeFragmentShader()
{
    return
        "#version 330 core\n"
        "in vec2 vUv;\n"
        "out vec4 outColor;\n"
        "uniform vec3 uCamFwd;\n"
        "uniform vec3 uCamRight;\n"
        "uniform vec3 uCamUp;\n"
        "uniform float uAspect;\n"
        "uniform float uTanHalfFov;\n"
        "uniform vec3 uSunDir;\n"
        "uniform vec3 uZenithCol;\n"
        "uniform vec3 uHorizonCol;\n"
        "uniform vec3 uFogColor;\n"
        "uniform float uFogDensity;\n"
        "uniform sampler2D uEnvMap;\n"
        "uniform int uShowEnv;\n"
        "uniform float uEnvRotRad;\n"
        "uniform float uEnvIntensity;\n"
        "uniform float uEnvBlur;\n"
        "const float PI = 3.14159265359;\n"
        "void main()\n"
        "{\n"
        "    vec2 ndc = vUv * 2.0 - 1.0;\n"
        "    vec3 rd = normalize(uCamFwd + uCamRight * (ndc.x * uAspect * uTanHalfFov) + uCamUp * (ndc.y * uTanHalfFov));\n"
        "    vec3 col;\n"
        "    if (uShowEnv != 0) {\n"
        "        float u = fract(atan(rd.x, rd.z) / (2.0 * PI) + 0.5 + uEnvRotRad / (2.0 * PI));\n"
        "        float v = clamp(1.0 - acos(clamp(rd.y, -1.0, 1.0)) / PI, 0.0, 1.0);\n"
        "        col = textureLod(uEnvMap, vec2(u, v), clamp(uEnvBlur, 0.0, 1.0) * 4.0).rgb * uEnvIntensity;\n"
        "    } else {\n"
        "        float h = pow(clamp(1.0 - max(rd.y, 0.0), 0.0, 1.0), 2.4);\n"
        "        col = mix(uZenithCol, uHorizonCol, h);\n"
        "        float sd = max(dot(rd, normalize(uSunDir)), 0.0);\n"
        "        col += vec3(1.0, 0.92, 0.76) * (pow(sd, 64.0) * 1.8 + pow(sd, 8.0) * 0.16);\n"
        "        if (rd.y < 0.0) col = mix(col, vec3(0.06, 0.07, 0.09), clamp(-rd.y * 3.0, 0.0, 1.0));\n"
        "    }\n"
        "    if (uFogDensity > 1e-5) {\n"
        "        float hb = clamp((1.0 - abs(rd.y)) * uFogDensity * 10.0, 0.0, 0.85);\n"
        "        col = mix(col, uFogColor, hb);\n"
        "    }\n"
        "    outColor = vec4(col, 1.0);\n"
        "}\n";
}

std::string OpenGl3DPbrShaders::particleVertexShader()
{
    return
        "#version 330 core\n"
        "layout(location = 0) in vec2 aCorner;\n"
        "layout(location = 1) in vec4 aPosScale;\n"
        "layout(location = 2) in vec4 aColorLife;\n"
        "uniform mat4 uViewProj;\n"
        "uniform vec3 uCamRight;\n"
        "uniform vec3 uCamUp;\n"
        "out vec2 vQuad;\n"
        "out vec4 vCol;\n"
        "void main()\n"
        "{\n"
        "    vQuad = aCorner;\n"
        "    vCol = aColorLife;\n"
        "    vec3 wp = aPosScale.xyz + (uCamRight * aCorner.x + uCamUp * aCorner.y) * aPosScale.w;\n"
        "    gl_Position = uViewProj * vec4(wp, 1.0);\n"
        "}\n";
}

std::string OpenGl3DPbrShaders::particleFragmentShader()
{
    return
        "#version 330 core\n"
        "in vec2 vQuad;\n"
        "in vec4 vCol;\n"
        "uniform int uParticleShape;\n"
        "out vec4 outColor;\n"
        "void main()\n"
        "{\n"
        "    float a = vCol.a;\n"
        "    if (uParticleShape == 1) {\n"
        "        float r2 = dot(vQuad, vQuad);\n"
        "        if (r2 > 1.0) discard;\n"
        "        a *= exp(-r2 * 2.8) * (1.0 - r2);\n"
        "    } else if (uParticleShape == 2) {\n"
        "        float e = max(abs(vQuad.x), abs(vQuad.y));\n"
        "        if (e > 1.0) discard;\n"
        "        a *= (1.0 - smoothstep(0.82, 1.0, e));\n"
        "    } else if (uParticleShape == 3) {\n"
        "        float d = abs(vQuad.x) + abs(vQuad.y);\n"
        "        if (d > 1.0) discard;\n"
        "        a *= (1.0 - d) * (1.0 - d);\n"
        "    } else {\n"
        "        float r2 = dot(vQuad, vQuad);\n"
        "        if (r2 > 1.0) discard;\n"
        "        a *= (1.0 - r2);\n"
        "    }\n"
        "    outColor = vec4(vCol.rgb * a, a);\n"
        "}\n";
}

std::string OpenGl3DPbrShaders::fullscreenQuadVertexShader()
{
    return
        "#version 330 core\n"
        "layout(location = 0) in vec2 aPos;\n"
        "out vec2 vUv;\n"
        "void main()\n"
        "{\n"
        "    vUv = aPos * 0.5 + 0.5;\n"
        "    gl_Position = vec4(aPos, 0.0, 1.0);\n"
        "}\n";
}

std::string OpenGl3DPbrShaders::gtaoFragmentShader()
{
    return
        "#version 330 core\n"
        "in vec2 vUv;\n"
        "out vec4 outColor;\n"
        "uniform sampler2D uColorTex;\n"
        "uniform sampler2D uDepthTex;\n"
        "uniform float uRadiusPx;\n"
        "uniform float uStrength;\n"
        "void main()\n"
        "{\n"
        "    vec4 c = texture(uColorTex, vUv);\n"
        "    float d0 = texture(uDepthTex, vUv).r;\n"
        "    if (d0 >= 0.9999) { outColor = c; return; }\n"
        "    vec2 px = vec2(uRadiusPx) / max(vec2(1.0), vec2(textureSize(uDepthTex, 0)));\n"
        "    float occ = 0.0;\n"
        "    const vec2 offs[8] = vec2[8](vec2(1,0), vec2(-1,0), vec2(0,1), vec2(0,-1), vec2(0.7,0.7), vec2(-0.7,0.7), vec2(0.7,-0.7), vec2(-0.7,-0.7));\n"
        "    for (int i = 0; i < 8; ++i) {\n"
        "        float ds = texture(uDepthTex, vUv + offs[i] * px).r;\n"
        "        float diff = clamp((d0 - ds) * 32.0, 0.0, 1.0);\n"
        "        occ += diff;\n"
        "    }\n"
        "    float ao = clamp(1.0 - (occ / 8.0) * uStrength, 0.25, 1.0);\n"
        "    outColor = vec4(c.rgb * ao, c.a);\n"
        "}\n";
}

std::string OpenGl3DPbrShaders::bloomExtractFragmentShader()
{
    return
        "#version 330 core\n"
        "in vec2 vUv;\n"
        "out vec4 outColor;\n"
        "uniform sampler2D uColorTex;\n"
        "uniform float uThreshold;\n"
        "void main()\n"
        "{\n"
        "    vec3 c = texture(uColorTex, vUv).rgb;\n"
        "    float lum = dot(c, vec3(0.2126, 0.7152, 0.0722));\n"
        "    float k = max(0.0, lum - uThreshold) / max(0.05, lum);\n"
        "    outColor = vec4(c * k, 1.0);\n"
        "}\n";
}

std::string OpenGl3DPbrShaders::bloomBlurFragmentShader()
{
    return
        "#version 330 core\n"
        "in vec2 vUv;\n"
        "out vec4 outColor;\n"
        "uniform sampler2D uTex;\n"
        "uniform vec2 uDir;\n"
        "void main()\n"
        "{\n"
        "    vec2 stepUv = uDir / max(vec2(1.0), vec2(textureSize(uTex, 0)));\n"
        "    vec3 sum = texture(uTex, vUv).rgb * 0.227027;\n"
        "    sum += texture(uTex, vUv + stepUv * 1.3846).rgb * 0.316216;\n"
        "    sum += texture(uTex, vUv - stepUv * 1.3846).rgb * 0.316216;\n"
        "    sum += texture(uTex, vUv + stepUv * 3.2308).rgb * 0.070270;\n"
        "    sum += texture(uTex, vUv - stepUv * 3.2308).rgb * 0.070270;\n"
        "    outColor = vec4(sum, 1.0);\n"
        "}\n";
}

std::string OpenGl3DPbrShaders::dofFragmentShader()
{
    return
        "#version 330 core\n"
        "in vec2 vUv;\n"
        "out vec4 outColor;\n"
        "uniform sampler2D uColorTex;\n"
        "uniform sampler2D uDepthTex;\n"
        "uniform float uFocusDepth;\n"
        "uniform float uAperture;\n"
        "void main()\n"
        "{\n"
        "    vec4 base = texture(uColorTex, vUv);\n"
        "    float d = texture(uDepthTex, vUv).r;\n"
        "    float coc = clamp(abs(d - uFocusDepth) * uAperture, 0.0, 1.0);\n"
        "    if (coc < 0.01) { outColor = base; return; }\n"
        "    vec2 texel = (coc * 5.0) / max(vec2(1.0), vec2(textureSize(uColorTex, 0)));\n"
        "    vec3 acc = base.rgb;\n"
        "    const vec2 disk[6] = vec2[6](vec2(1,0), vec2(-1,0), vec2(0.5,0.86), vec2(-0.5,0.86), vec2(0.5,-0.86), vec2(-0.5,-0.86));\n"
        "    for (int i = 0; i < 6; ++i) acc += texture(uColorTex, vUv + disk[i] * texel).rgb;\n"
        "    outColor = vec4(acc / 7.0, base.a);\n"
        "}\n";
}

std::string OpenGl3DPbrShaders::taaResolveFragmentShader()
{
    return
        "#version 330 core\n"
        "in vec2 vUv;\n"
        "out vec4 outColor;\n"
        "uniform sampler2D uCurrentTex;\n"
        "uniform sampler2D uHistoryTex;\n"
        "uniform float uHistoryBlend;\n"
        "void main()\n"
        "{\n"
        "    vec3 cur = texture(uCurrentTex, vUv).rgb;\n"
        "    vec3 hist = texture(uHistoryTex, vUv).rgb;\n"
        "    vec2 px = 1.0 / max(vec2(1.0), vec2(textureSize(uCurrentTex, 0)));\n"
        "    vec3 mn = cur, mx = cur;\n"
        "    for (int y = -1; y <= 1; ++y) for (int x = -1; x <= 1; ++x) {\n"
        "        vec3 s = texture(uCurrentTex, vUv + vec2(x, y) * px).rgb;\n"
        "        mn = min(mn, s); mx = max(mx, s);\n"
        "    }\n"
        "    hist = clamp(hist, mn, mx);\n"
        "    outColor = vec4(mix(cur, hist, clamp(uHistoryBlend, 0.0, 0.94)), 1.0);\n"
        "}\n";
}

std::string OpenGl3DPbrShaders::celOutlineFragmentShader()
{
    return
        "#version 330 core\n"
        "in vec2 vUv;\n"
        "out vec4 outColor;\n"
        "uniform sampler2D uColorTex;\n"
        "uniform sampler2D uDepthTex;\n"
        "void main()\n"
        "{\n"
        "    vec4 base = texture(uColorTex, vUv);\n"
        "    vec2 px = 1.0 / max(vec2(1.0), vec2(textureSize(uDepthTex, 0)));\n"
        "    float dx = abs(texture(uDepthTex, vUv + vec2(px.x, 0.0)).r - texture(uDepthTex, vUv - vec2(px.x, 0.0)).r);\n"
        "    float dy = abs(texture(uDepthTex, vUv + vec2(0.0, px.y)).r - texture(uDepthTex, vUv - vec2(0.0, px.y)).r);\n"
        "    float edge = smoothstep(0.008, 0.025, dx + dy);\n"
        "    outColor = vec4(mix(base.rgb, base.rgb * 0.14, edge), base.a);\n"
        "}\n";
}

std::string OpenGl3DPbrShaders::tonemapGradeFragmentShader()
{
    return
        "#version 330 core\n"
        "in vec2 vUv;\n"
        "out vec4 outColor;\n"
        "uniform sampler2D uHdrTex;\n"
        "uniform sampler2D uBloomTex;\n"
        "uniform float uBloomGain;\n"
        "uniform float uSaturation;\n"
        "uniform float uContrast;\n"
        "uniform float uWarmth;\n"
        "uniform float uVignette;\n"
        "vec3 acesFilmic(vec3 x) {\n"
        "    return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0);\n"
        "}\n"
        "void main()\n"
        "{\n"
        "    vec3 hdr = texture(uHdrTex, vUv).rgb + texture(uBloomTex, vUv).rgb * uBloomGain;\n"
        "    vec3 c = acesFilmic(max(hdr, vec3(0.0)));\n"
        "    float lum = dot(c, vec3(0.2126, 0.7152, 0.0722));\n"
        "    c = mix(vec3(lum), c, uSaturation);\n"
        "    c = (c - 0.5) * uContrast + 0.5 + vec3(uWarmth * 0.06, 0.0, -uWarmth * 0.06);\n"
        "    vec2 ndc = vUv * 2.0 - 1.0;\n"
        "    float vf = clamp(1.0 - uVignette * min(1.5, dot(ndc, ndc)) * 0.45, 0.15, 1.0);\n"
        "    c = clamp(c * vf, 0.0, 1.0);\n"
        "    outColor = vec4(pow(c, vec3(1.0 / 2.2)), 1.0);\n"
        "}\n";
}

bool OpenGl3DPbrShaders::validateGlsl330Syntax(std::string_view src, std::string& outError)
{
    outError.clear();
    if (src.find("#version 330 core") == std::string_view::npos) {
        outError = "Missing '#version 330 core' header.";
        return false;
    }
    if (src.find("void main") == std::string_view::npos) {
        outError = "Missing 'void main()' entry point.";
        return false;
    }
    int braces = 0, parens = 0;
    for (size_t i = 0; i < src.size(); ++i) {
        const char c = src[i];
        if (c == '{') ++braces;
        else if (c == '}') --braces;
        else if (c == '(') ++parens;
        else if (c == ')') --parens;
        if (braces < 0 || parens < 0) {
            outError = "Unmatched closing brace or parenthesis.";
            return false;
        }
    }
    if (braces != 0 || parens != 0) {
        outError = "Unclosed brace or parenthesis.";
        return false;
    }
    return true;
}

} // namespace plugit::runtime
