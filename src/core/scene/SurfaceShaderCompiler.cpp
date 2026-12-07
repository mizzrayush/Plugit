#include "plugit/core/scene/SurfaceShaderCompiler.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <sstream>

namespace plugit::core::scene {

namespace {

inline float fractF(float x) noexcept { return x - std::floor(x); }

inline Vec3 hash3(Vec3 p) noexcept
{
    const float h1 = fractF(std::sin(p.x * 127.1f + p.y * 311.7f + p.z * 74.7f) * 43758.5453f);
    const float h2 = fractF(std::sin(p.x * 269.5f + p.y * 183.3f + p.z * 246.1f) * 43758.5453f);
    const float h3 = fractF(std::sin(p.x * 113.5f + p.y * 271.9f + p.z * 124.6f) * 43758.5453f);
    return {h1, h2, h3};
}

inline float valueNoise3(Vec3 p) noexcept
{
    const Vec3 i{std::floor(p.x), std::floor(p.y), std::floor(p.z)};
    const Vec3 f{p.x - i.x, p.y - i.y, p.z - i.z};
    const Vec3 u{f.x * f.x * (3.0f - 2.0f * f.x), f.y * f.y * (3.0f - 2.0f * f.y), f.z * f.z * (3.0f - 2.0f * f.z)};

    auto h = [&](float dx, float dy, float dz) noexcept {
        return hash3({i.x + dx, i.y + dy, i.z + dz}).x;
    };
    const float n000 = h(0, 0, 0), n100 = h(1, 0, 0), n010 = h(0, 1, 0), n110 = h(1, 1, 0);
    const float n001 = h(0, 0, 1), n101 = h(1, 0, 1), n011 = h(0, 1, 1), n111 = h(1, 1, 1);

    const float nx00 = n000 + (n100 - n000) * u.x;
    const float nx10 = n010 + (n110 - n010) * u.x;
    const float nx01 = n001 + (n101 - n001) * u.x;
    const float nx11 = n011 + (n111 - n011) * u.x;
    const float nxy0 = nx00 + (nx10 - nx00) * u.y;
    const float nxy1 = nx01 + (nx11 - nx01) * u.y;
    return nxy0 + (nxy1 - nxy0) * u.z;
}

inline float voronoi3x3x3(Vec3 p, int mode) noexcept
{
    const Vec3 n{std::floor(p.x), std::floor(p.y), std::floor(p.z)};
    const Vec3 f{p.x - n.x, p.y - n.y, p.z - n.z};
    float md1 = 8.0f, md2 = 8.0f;
    float bestCell = 0.0f;

    for (int k = -1; k <= 1; ++k) {
        for (int j = -1; j <= 1; ++j) {
            for (int i = -1; i <= 1; ++i) {
                const Vec3 g{static_cast<float>(i), static_cast<float>(j), static_cast<float>(k)};
                const Vec3 o = hash3({n.x + g.x, n.y + g.y, n.z + g.z});
                const Vec3 r = g + o - f;
                const float d = std::sqrt(Vec3::dot(r, r));
                if (d < md1) {
                    md2 = md1;
                    md1 = d;
                    bestCell = o.y;
                } else if (d < md2) {
                    md2 = d;
                }
            }
        }
    }
    if (mode == 1) return bestCell;                  // VoronoiCells
    if (mode == 2) return std::clamp(md2 - md1, 0.0f, 1.0f); // VoronoiEdges
    return std::clamp(md1, 0.0f, 1.0f);              // VoronoiDist
}

} // namespace

float SurfaceShaderCompiler::evaluateNoise3D(SurfaceNoiseKind kind, Vec3 p) noexcept
{
    switch (kind) {
    case SurfaceNoiseKind::Value:
        return valueNoise3(p);
    case SurfaceNoiseKind::FractalFbm: {
        float sum = 0.0f, amp = 0.5f;
        Vec3 q = p;
        for (int o = 0; o < 4; ++o) {
            sum += amp * valueNoise3(q);
            q = q * 2.02f;
            amp *= 0.5f;
        }
        return std::clamp(sum, 0.0f, 1.0f);
    }
    case SurfaceNoiseKind::Ridged: {
        float sum = 0.0f, amp = 0.5f;
        Vec3 q = p;
        for (int o = 0; o < 4; ++o) {
            const float n = 1.0f - std::abs(2.0f * valueNoise3(q) - 1.0f);
            sum += amp * n * n;
            q = q * 2.04f;
            amp *= 0.5f;
        }
        return std::clamp(sum, 0.0f, 1.0f);
    }
    case SurfaceNoiseKind::VoronoiDist:  return voronoi3x3x3(p, 0);
    case SurfaceNoiseKind::VoronoiCells: return voronoi3x3x3(p, 1);
    case SurfaceNoiseKind::VoronoiEdges: return voronoi3x3x3(p, 2);
    }
    return 0.0f;
}

Vec4 SurfaceShaderCompiler::evaluateCpu(
    const SurfaceProgramDesc& prog,
    Vec3 worldPos,
    Vec3 normal,
    Vec3 viewDir,
    Vec2 uv) noexcept
{
    std::array<Vec4, kMaxSurfaceOps> regs{};
    const uint8_t nOps = std::min<uint8_t>(prog.opCount, static_cast<uint8_t>(kMaxSurfaceOps));
    if (nOps == 0) {
        const float nVal = evaluateNoise3D(prog.noiseKind, worldPos * 2.0f);
        return {nVal, nVal, nVal, 1.0f};
    }

    for (uint8_t i = 0; i < nOps; ++i) {
        const auto& op = prog.ops[i];
        auto getR = [&](uint8_t r) noexcept -> Vec4 {
            return (r < i) ? regs[r] : Vec4{0.0f, 0.0f, 0.0f, 1.0f};
        };

        switch (op.kind) {
        case SurfaceOpKind::ConstScalar:
            regs[i] = {op.p0, op.p0, op.p0, 1.0f};
            break;
        case SurfaceOpKind::ConstColor:
            regs[i] = {op.p0, op.p1, op.p2, op.p3};
            break;
        case SurfaceOpKind::Coords: {
            if (prog.coordSpace == SurfaceCoordSpace::UV) regs[i] = {uv.x, uv.y, 0.0f, 1.0f};
            else if (prog.coordSpace == SurfaceCoordSpace::Normal) regs[i] = {normal.x, normal.y, normal.z, 1.0f};
            else if (prog.coordSpace == SurfaceCoordSpace::View) regs[i] = {viewDir.x, viewDir.y, viewDir.z, 1.0f};
            else regs[i] = {worldPos.x, worldPos.y, worldPos.z, 1.0f};
            break;
        }
        case SurfaceOpKind::Mapping: {
            const Vec4 src = getR(op.argA);
            const float sc = (std::abs(op.p3) > 1.0e-5f) ? op.p3 : 1.0f;
            regs[i] = {src.x * sc + op.p0, src.y * sc + op.p1, src.z * sc + op.p2, 1.0f};
            break;
        }
        case SurfaceOpKind::TextureSample: {
            const Vec4 c = getR(op.argA);
            const float u = fractF(c.x), v = fractF(c.y);
            const float chk = ((static_cast<int>(u * 8.0f) + static_cast<int>(v * 8.0f)) & 1) ? 0.85f : 0.25f;
            regs[i] = {chk, chk, chk, 1.0f};
            break;
        }
        case SurfaceOpKind::Fresnel: {
            const float ndv = std::clamp(Vec3::dot(normal.normalized(), viewDir.normalized()), 0.0f, 1.0f);
            const float ior = std::max(1.0f, op.p0 > 0.5f ? op.p0 : 1.45f);
            const float r0 = std::pow((1.0f - ior) / (1.0f + ior), 2.0f);
            const float f = r0 + (1.0f - r0) * std::pow(1.0f - ndv, std::max(1.0f, op.p1 > 0.1f ? op.p1 : 5.0f));
            regs[i] = {f, f, f, 1.0f};
            break;
        }
        case SurfaceOpKind::Noise: {
            const Vec4 coord = getR(op.argA);
            const float scale = (std::abs(op.p0) > 1.0e-5f) ? op.p0 : 2.0f;
            const SurfaceNoiseKind nk = static_cast<SurfaceNoiseKind>(
                std::clamp(static_cast<int>(op.argB), 0, static_cast<int>(SurfaceNoiseKind::VoronoiEdges)));
            const float val = evaluateNoise3D(nk, {coord.x * scale, coord.y * scale, coord.z * scale});
            regs[i] = {val, val, val, 1.0f};
            break;
        }
        case SurfaceOpKind::MathAdd: {
            const Vec4 a = getR(op.argA), b = getR(op.argB);
            regs[i] = {a.x + b.x, a.y + b.y, a.z + b.z, 1.0f};
            break;
        }
        case SurfaceOpKind::MathMul: {
            const Vec4 a = getR(op.argA), b = getR(op.argB);
            regs[i] = {a.x * b.x, a.y * b.y, a.z * b.z, 1.0f};
            break;
        }
        case SurfaceOpKind::Mix: {
            const Vec4 a = getR(op.argA), b = getR(op.argB), t = getR(op.argC);
            const float k = std::clamp(t.x, 0.0f, 1.0f);
            regs[i] = {a.x + (b.x - a.x) * k, a.y + (b.y - a.y) * k, a.z + (b.z - a.z) * k, 1.0f};
            break;
        }
        case SurfaceOpKind::MathSub: {
            const Vec4 a = getR(op.argA), b = getR(op.argB);
            regs[i] = {a.x - b.x, a.y - b.y, a.z - b.z, 1.0f};
            break;
        }
        case SurfaceOpKind::MathDiv: {
            const Vec4 a = getR(op.argA), b = getR(op.argB);
            auto safeDiv = [](float num, float den) noexcept {
                const float d = (std::abs(den) > 1.0e-5f) ? den : (den < 0.0f ? -1.0e-5f : 1.0e-5f);
                return num / d;
            };
            regs[i] = {safeDiv(a.x, b.x), safeDiv(a.y, b.y), safeDiv(a.z, b.z), 1.0f};
            break;
        }
        case SurfaceOpKind::MathMin: {
            const Vec4 a = getR(op.argA), b = getR(op.argB);
            regs[i] = {std::min(a.x, b.x), std::min(a.y, b.y), std::min(a.z, b.z), 1.0f};
            break;
        }
        case SurfaceOpKind::MathMax: {
            const Vec4 a = getR(op.argA), b = getR(op.argB);
            regs[i] = {std::max(a.x, b.x), std::max(a.y, b.y), std::max(a.z, b.z), 1.0f};
            break;
        }
        case SurfaceOpKind::MathAbs: {
            const Vec4 a = getR(op.argA);
            regs[i] = {std::abs(a.x), std::abs(a.y), std::abs(a.z), 1.0f};
            break;
        }
        case SurfaceOpKind::MathInvert: {
            const Vec4 a = getR(op.argA);
            regs[i] = {1.0f - a.x, 1.0f - a.y, 1.0f - a.z, 1.0f};
            break;
        }
        case SurfaceOpKind::MathClamp: {
            const Vec4 a = getR(op.argA);
            regs[i] = {std::clamp(a.x, 0.0f, 1.0f), std::clamp(a.y, 0.0f, 1.0f), std::clamp(a.z, 0.0f, 1.0f), 1.0f};
            break;
        }
        }
    }
    return regs[nOps - 1];
}

CompiledSurfaceGlsl SurfaceShaderCompiler::compileToGlsl(
    const SurfaceProgramDesc& prog,
    const PbrMaterialDesc& baseMat)
{
    CompiledSurfaceGlsl out;
    out.opCountUsed = std::min<uint8_t>(prog.opCount, static_cast<uint8_t>(kMaxSurfaceOps));
    out.textureCountUsed = std::min<uint8_t>(prog.textureCount, static_cast<uint8_t>(kMaxSurfaceTextures));

    if (prog.opCount > kMaxSurfaceOps || prog.textureCount > kMaxSurfaceTextures) {
        out.diagnostic = "Surface clamped to GPU limits (max 32 ops, max 4 textures).";
    }

    out.vertexShader = R"(#version 330 core
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNormal;
layout(location = 2) in vec2 aUv;
uniform mat4 uModel;
uniform mat4 uViewProj;
out vec3 vWorldPos;
out vec3 vWorldNormal;
out vec2 vUv;
void main() {
    vec4 wp = uModel * vec4(aPos, 1.0);
    vWorldPos = wp.xyz;
    vWorldNormal = normalize(mat3(uModel) * aNormal);
    vUv = aUv;
    gl_Position = uViewProj * wp;
}
)";

    std::ostringstream fs;
    fs << "#version 330 core\n"
       << "in vec3 vWorldPos;\nin vec3 vWorldNormal;\nin vec2 vUv;\nout vec4 fragColor;\n"
       << "uniform vec3 uCameraPos;\nuniform vec3 uBaseAlbedo;\n"
       << "uniform float uMetallic;\nuniform float uRoughness;\n"
       << "uniform sampler2D uTex[4];\n"
       << "uniform vec3 uLightDir;\nuniform vec3 uLightColor;\n"
       << "vec3 hash33(vec3 p) { p = fract(p * vec3(0.1031, 0.1030, 0.0973)); p += dot(p, p.yxz + 33.33); return fract((p.xxy + p.yxx) * p.zyx); }\n"
       << "float sValNoise(vec3 p) { vec3 i = floor(p), f = fract(p); vec3 u = f*f*(3.0-2.0*f);\n"
       << "  float a=hash33(i).x, b=hash33(i+vec3(1,0,0)).x, c=hash33(i+vec3(0,1,0)).x, d=hash33(i+vec3(1,1,0)).x;\n"
       << "  float e=hash33(i+vec3(0,0,1)).x, g=hash33(i+vec3(1,0,1)).x, h=hash33(i+vec3(0,1,1)).x, k=hash33(i+vec3(1,1,1)).x;\n"
       << "  return mix(mix(mix(a,b,u.x), mix(c,d,u.x), u.y), mix(mix(e,g,u.x), mix(h,k,u.x), u.y), u.z); }\n"
       << "float sFbm(vec3 p) { float sum = 0.0, amp = 0.5; vec3 q = p; for(int o=0;o<4;++o){ sum += amp * sValNoise(q); q *= 2.02; amp *= 0.5; } return clamp(sum, 0.0, 1.0); }\n"
       << "float sRidged(vec3 p) { float sum = 0.0, amp = 0.5; vec3 q = p; for(int o=0;o<4;++o){ float n = 1.0 - abs(2.0 * sValNoise(q) - 1.0); sum += amp * n * n; q *= 2.04; amp *= 0.5; } return clamp(sum, 0.0, 1.0); }\n"
       << "float sVoronoi(vec3 p, int m) { vec3 n = floor(p), f = fract(p); float d1=8.0, d2=8.0, cid=0.0;\n"
       << "  for(int k=-1;k<=1;++k) for(int j=-1;j<=1;++j) for(int i=-1;i<=1;++i) {\n"
       << "    vec3 g=vec3(i,j,k); vec3 o=hash33(n+g); float d=length(g+o-f);\n"
       << "    if(d<d1){d2=d1;d1=d;cid=o.y;} else if(d<d2){d2=d;}\n"
       << "  } return (m==1)?cid:((m==2)?clamp(d2-d1,0.0,1.0):clamp(d1,0.0,1.0)); }\n"
       << "vec4 evalSurfaceGraph(vec3 N, vec3 V) {\n"
       << "  vec4 regs[32];\n";

    if (out.opCountUsed == 0) {
        fs << "  float baseN = sValNoise(vWorldPos * 2.0);\n"
           << "  return vec4(mix(uBaseAlbedo, vec3(baseN), 0.25), 1.0);\n}\n";
    } else {
        for (uint8_t i = 0; i < out.opCountUsed; ++i) {
            const auto& op = prog.ops[i];
            const int si = static_cast<int>(i);
            const int a = std::min<int>(op.argA, std::max(0, si - 1));
            const int b = std::min<int>(op.argB, std::max(0, si - 1));
            const int c = std::min<int>(op.argC, std::max(0, si - 1));
            fs << "  regs[" << si << "] = ";
            switch (op.kind) {
            case SurfaceOpKind::ConstScalar:
                fs << "vec4(" << op.p0 << ", " << op.p0 << ", " << op.p0 << ", 1.0);\n";
                break;
            case SurfaceOpKind::ConstColor:
                fs << "vec4(" << op.p0 << ", " << op.p1 << ", " << op.p2 << ", " << op.p3 << ");\n";
                break;
            case SurfaceOpKind::Coords:
                if (prog.coordSpace == SurfaceCoordSpace::UV) fs << "vec4(vUv, 0.0, 1.0);\n";
                else if (prog.coordSpace == SurfaceCoordSpace::Normal) fs << "vec4(N, 1.0);\n";
                else fs << "vec4(vWorldPos, 1.0);\n";
                break;
            case SurfaceOpKind::Mapping:
                fs << "vec4(regs[" << a << "].xyz * " << op.p3 << " + vec3(" << op.p0 << ", " << op.p1 << ", " << op.p2 << "), 1.0);\n";
                break;
            case SurfaceOpKind::TextureSample:
                fs << "texture(uTex[" << (static_cast<int>(op.argB) % 4) << "], regs[" << a << "].xy);\n";
                break;
            case SurfaceOpKind::Fresnel:
                fs << "vec4(vec3(pow(1.0 - clamp(dot(N, V), 0.0, 1.0), " << std::max(1.0f, op.p1) << ")), 1.0);\n";
                break;
            case SurfaceOpKind::Noise: {
                const float sc = (op.p0 > 0.0f) ? op.p0 : 2.0f;
                const std::string coordExpr = "regs[" + std::to_string(a) + "].xyz * " + std::to_string(sc);
                std::string nExpr;
                if (op.argB >= 3)      nExpr = "sVoronoi(" + coordExpr + ", " + std::to_string(op.argB - 3) + ")";
                else if (op.argB == 1) nExpr = "sFbm(" + coordExpr + ")";
                else if (op.argB == 2) nExpr = "sRidged(" + coordExpr + ")";
                else                   nExpr = "sValNoise(" + coordExpr + ")";
                fs << "vec4(vec3(" << nExpr << "), 1.0);\n";
                break;
            }
            case SurfaceOpKind::MathAdd:
                fs << "(regs[" << a << "] + regs[" << b << "]);\n";
                break;
            case SurfaceOpKind::MathMul:
                fs << "(regs[" << a << "] * regs[" << b << "]);\n";
                break;
            case SurfaceOpKind::Mix:
                fs << "mix(regs[" << a << "], regs[" << b << "], clamp(regs[" << c << "].x, 0.0, 1.0));\n";
                break;
            case SurfaceOpKind::MathSub:
                fs << "(regs[" << a << "] - regs[" << b << "]);\n";
                break;
            case SurfaceOpKind::MathDiv:
                fs << "(regs[" << a << "] / max(abs(regs[" << b << "]), vec4(1.0e-4)));\n";
                break;
            case SurfaceOpKind::MathMin:
                fs << "min(regs[" << a << "], regs[" << b << "]);\n";
                break;
            case SurfaceOpKind::MathMax:
                fs << "max(regs[" << a << "], regs[" << b << "]);\n";
                break;
            case SurfaceOpKind::MathAbs:
                fs << "vec4(abs(regs[" << a << "].rgb), 1.0);\n";
                break;
            case SurfaceOpKind::MathInvert:
                fs << "vec4(vec3(1.0) - regs[" << a << "].rgb, 1.0);\n";
                break;
            case SurfaceOpKind::MathClamp:
                fs << "vec4(clamp(regs[" << a << "].rgb, 0.0, 1.0), 1.0);\n";
                break;
            }
        }
        fs << "  return regs[" << static_cast<int>(out.opCountUsed - 1) << "];\n}\n";
    }

    fs << "void main() {\n"
       << "  vec3 N = normalize(vWorldNormal);\n"
       << "  vec3 V = normalize(uCameraPos - vWorldPos);\n"
       << "  vec4 surf = evalSurfaceGraph(N, V);\n"
       << "  vec3 albedo = mix(uBaseAlbedo, surf.rgb, 0.65);\n"
       << "  vec3 L = normalize(-uLightDir);\n"
       << "  vec3 H = normalize(V + L);\n"
       << "  float ndl = max(dot(N, L), 0.0);\n"
       << "  float specPow = mix(128.0, 4.0, clamp(uRoughness, 0.04, 1.0));\n"
       << "  float spec = pow(max(dot(N, H), 0.0), specPow);\n"
       << "  vec3 col = albedo * (0.18 + 0.82 * ndl) * uLightColor + vec3(spec * (0.15 + 0.85 * uMetallic));\n"
       << "  fragColor = vec4(col + vec3(" << baseMat.emissionIntensity * baseMat.emission.r << "), " << baseMat.albedo.a << ");\n}\n";

    out.fragmentShader = fs.str();
    return out;
}

} // namespace plugit::core::scene
