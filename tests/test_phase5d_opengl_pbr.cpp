#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include "AllocGuard.h"
#include "plugit/core/VisualTelemetry.h"
#include "plugit/core/scene/GlslShaderTranspiler.h"
#include "plugit/core/scene/HdrEnvironmentLoader.h"
#include "plugit/core/scene/MeshGeometry.h"
#include "plugit/core/scene/SceneGraphTypes.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/runtime/OpenGl3DPbrEngine.h"
#include "plugit/runtime/OpenGl3DPbrShaders.h"
#include "plugit/runtime/OpenGlMultipassFbo.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include "plugit/runtime/Scene3DPbrRenderer.h"
#include "plugit/runtime/SceneGpuRenderer.h"
#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

using namespace plugit::core;
using namespace plugit::core::scene;
using namespace plugit::runtime;

namespace {

uint64_t hashImagePixels(const juce::Image& img)
{
    uint64_t h = 0x517cc1b727220a95ull;
    for (int y = 0; y < img.getHeight(); y += 3) {
        for (int x = 0; x < img.getWidth(); x += 3) {
            h ^= static_cast<uint64_t>(img.getPixelAt(x, y).getARGB()) + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2);
        }
    }
    return h;
}

} // namespace

TEST_CASE("HdrEnvironmentLoader decodes/encodes Radiance .hdr RLE and builds Split-Sum GGX IBL bundles",
          "[phase5d][wave5][hdr][ibl]")
{
    for (int p = 0; p < static_cast<int>(BuiltinHdrPreset::Count); ++p) {
        const auto preset = static_cast<BuiltinHdrPreset>(p);
        const HdrImage hdr = HdrEnvironmentLoader::generateBuiltinPreset(preset, 64, 32);
        REQUIRE(hdr.valid());
        float maxChan = 0.0f;
        for (float v : hdr.rgb) {
            REQUIRE(std::isfinite(v));
            REQUIRE(v >= 0.0f);
            maxChan = std::max(maxChan, v);
        }
        REQUIRE(maxChan > 1.5f); // Real HDR dynamic range > 1.0
    }

    // Radiance RLE encode -> decode roundtrip
    const HdrImage src = HdrEnvironmentLoader::generateBuiltinPreset(BuiltinHdrPreset::SunsetHorizon, 32, 16);
    const auto rleBytes = HdrEnvironmentLoader::encodeRadianceHdrRle(src);
    REQUIRE(rleBytes.size() > 64);

    HdrImage decoded;
    std::string err;
    REQUIRE(HdrEnvironmentLoader::loadRadianceHdrFromBytes(rleBytes, decoded, &err));
    REQUIRE(err.empty());
    REQUIRE(decoded.width == src.width);
    REQUIRE(decoded.height == src.height);

    for (size_t i = 0; i < src.rgb.size(); ++i) {
        const float relErr = std::abs(decoded.rgb[i] - src.rgb[i]) / std::max(0.05f, src.rgb[i]);
        REQUIRE(relErr < 0.05f);
    }

    // Reject invalid header cleanly
    const uint8_t bad[] = {'N', 'O', 'T', '_', 'H', 'D', 'R', '\n', 'b', 'a', 'd', '\n', '0', '1', '2', '3'};
    REQUIRE_FALSE(HdrEnvironmentLoader::loadRadianceHdrFromBytes(bad, decoded, &err));
    REQUIRE_FALSE(err.empty());

    // Build full Split-Sum IBL bundle (Irradiance + 5-mip GGX Prefilter + BRDF LUT)
    const auto ibl = HdrEnvironmentLoader::buildIblBundle(src, 24, 12, 32, 16, 5, 32);
    REQUIRE(ibl.valid());
    REQUIRE(ibl.prefilteredSpecularMips.size() == 5);
    REQUIRE(ibl.prefilteredSpecularMips[4].width < ibl.prefilteredSpecularMips[0].width);
    const Vec2 brdfSample = ibl.sampleBrdfLut(0.75f, 0.25f);
    REQUIRE(brdfSample.x >= 0.0f);
    REQUIRE(brdfSample.x <= 1.05f);
    REQUIRE(brdfSample.y >= 0.0f);
    REQUIRE(brdfSample.y <= 1.05f);
}

TEST_CASE("GlslShaderTranspiler compiles multipass ShaderToy/MNodes GLSL 330, maps error lines & packs 4096x2 iWave",
          "[phase5d][wave5][glsl]")
{
    constexpr std::string_view kMultiShader = R"(// @buffer A
void mainImage(out vec4 fragColor, in vec2 fragCoord) {
    vec2 uv = fragCoord / iResolution.xy;
    vec4 prev = readA(uv);
    fragColor = mix(prev, vec4(fftAt(uv.x), waveL(uv.x) * 0.5 + 0.5, iParam[0], 1.0), 0.2);
}

// @buffer B
void mainImage(out vec4 fragColor, in vec2 fragCoord) {
    fragColor = texelAt(iBufferA, ivec2(fragCoord));
}

// @image
void mainImage(out vec4 fragColor, in vec2 fragCoord) {
    vec2 uv = fragCoord / iResolution.xy;
    fragColor = mix(readA(uv), readB(uv), iMouse.z > 0.0 ? 0.5 : 0.2);
}
)";

    const auto prog = GlslShaderTranspiler::transpile(kMultiShader);
    REQUIRE(prog.valid);
    REQUIRE(prog.usesBufferA);
    REQUIRE(prog.usesBufferB);
    REQUIRE(prog.usesWave);
    REQUIRE(prog.usesMouse);
    REQUIRE(prog.usesAudio);
    REQUIRE((prog.usedParamsMask & 1ULL) != 0ULL);
    REQUIRE(prog.passes.size() == 3);

    std::string synErr;
    for (const auto& pass : prog.passes) {
        REQUIRE(OpenGl3DPbrShaders::validateGlsl330Syntax(pass.vertexGlsl, synErr));
        REQUIRE(OpenGl3DPbrShaders::validateGlsl330Syntax(pass.fragmentGlsl, synErr));
        REQUIRE(pass.fragmentGlsl.find("uniform sampler2D iWave;") != std::string::npos);
        REQUIRE(pass.fragmentGlsl.find("void main()") != std::string::npos);
    }

    // Driver GLSL error line number maps accurately back to user code lines
    const auto diags = GlslShaderTranspiler::parseDriverErrorLog(
        prog.passes[2],
        "ERROR: 0:" + std::to_string(prog.passes[2].preambleLines + 3u) + ": 'foo' : undeclared identifier");
    REQUIRE(diags.size() == 1);
    REQUIRE(diags[0].stage == "Image");
    REQUIRE(diags[0].line1Based == prog.passes[2].userStartLine1Based + 2u);

    // 4096x2 RGBA8 iWave packing performs ZERO heap allocations
    VisualTelemetryFrame tele{};
    tele.waveformSamples.fill(0.5f);
    tele.spectrumBins.fill(0.8f);
    std::vector<uint8_t> rgba(GlslShaderTranspiler::kWaveTexByteSize, 0u);
    {
        plugit::testing::ScopedNoAllocs guard;
        GlslShaderTranspiler::packWaveTexture4096x2(tele, rgba);
        REQUIRE(guard.count() == 0);
    }
    REQUIRE(rgba[0] > 180u); // Row 0 (+0.5 wave -> ~191)
    REQUIRE(rgba[GlslShaderTranspiler::kWaveTexWidth * 4u] > 195u); // Row 1 (0.8 FFT -> ~204)
}

TEST_CASE("OpenGl3DPbrShaders validates all 10 GLSL 330 shaders & IBL Scene3DPbrRenderer produces distinct presets + headless safety",
          "[phase5d][wave5][pbr_gl]")
{
    SurfaceProgramDesc surf;
    surf.coordSpace = SurfaceCoordSpace::World;
    surf.ops[0] = SurfaceOp{SurfaceOpKind::Coords};
    surf.ops[1] = SurfaceOp{SurfaceOpKind::Noise, 0, static_cast<uint8_t>(SurfaceNoiseKind::VoronoiEdges), 0, 3.0f};
    surf.ops[2] = SurfaceOp{SurfaceOpKind::Fresnel, 0, 0, 0, 2.2f};
    surf.ops[3] = SurfaceOp{SurfaceOpKind::Mix, 1, 2, 0, 0.5f};
    surf.opCount = 4;

    const std::array<std::string, 12> shaders = {
        OpenGl3DPbrShaders::shadowDepthVertexShader(),
        OpenGl3DPbrShaders::shadowDepthFragmentShader(),
        OpenGl3DPbrShaders::pbrGeometryVertexShader(),
        OpenGl3DPbrShaders::pbrGeometryFragmentShader(std::nullopt),
        OpenGl3DPbrShaders::pbrGeometryFragmentShader(surf),
        OpenGl3DPbrShaders::skyDomeFragmentShader(),
        OpenGl3DPbrShaders::particleVertexShader(),
        OpenGl3DPbrShaders::particleFragmentShader(),
        OpenGl3DPbrShaders::gtaoFragmentShader(),
        OpenGl3DPbrShaders::dofFragmentShader(),
        OpenGl3DPbrShaders::taaResolveFragmentShader(),
        OpenGl3DPbrShaders::tonemapGradeFragmentShader(),
    };

    std::string err;
    for (const auto& s : shaders) {
        INFO(err);
        REQUIRE(OpenGl3DPbrShaders::validateGlsl330Syntax(s, err));
    }
    const auto bloomEx = OpenGl3DPbrShaders::bloomExtractFragmentShader();
    const auto bloomBl = OpenGl3DPbrShaders::bloomBlurFragmentShader();
    const auto celSh = OpenGl3DPbrShaders::celOutlineFragmentShader();
    REQUIRE(OpenGl3DPbrShaders::validateGlsl330Syntax(bloomEx, err));
    REQUIRE(OpenGl3DPbrShaders::validateGlsl330Syntax(bloomBl, err));
    REQUIRE(OpenGl3DPbrShaders::validateGlsl330Syntax(celSh, err));

    // Software PBR with real Split-Sum IBL renders distinct lighting per .hdr preset & rotation
    Scene3DPbrRenderer renderer;
    const auto sphere = MeshGenerator::createParametric(Shape3DKind::Sphere, 0.75f, 18);
    Scene3DRenderPacket pkt;
    pkt.width = 128;
    pkt.height = 96;
    pkt.cameraEye = {0.0f, 1.2f, 3.8f};
    pkt.cameraTarget = {0.0f, 0.0f, 0.0f};
    pkt.showEnvBackdrop = true;
    pkt.envPreset = BuiltinHdrPreset::StudioSoftbox;
    pkt.envRotationDeg = 0.0f;
    pkt.objects.push_back({&sphere, Mat4::identity(), calibratedPbrPreset(PbrMaterialPreset::Chrome), std::nullopt, false, false});

    const juce::Image imgStudio = renderer.renderPacketToImage(pkt).createCopy();
    REQUIRE(imgStudio.isValid());

    pkt.envPreset = BuiltinHdrPreset::MidnightNeon;
    pkt.envRotationDeg = 140.0f;
    pkt.envBlur = 0.75f;
    const juce::Image imgNeon = renderer.renderPacketToImage(pkt);
    REQUIRE(imgNeon.isValid());
    REQUIRE(hashImagePixels(imgStudio) != hashImagePixels(imgNeon));

    // Headless OpenGl3DPbrEngine, OpenGlMultipassFbo & SceneGpuRenderer safety + 0 audio allocs
    PlugitAudioProcessor proc;
    plugit::nodes::registerAllBuiltinNodes(proc.registry());
    proc.prepareToPlay(48000.0, 256);

    SceneGpuRenderer gpu(proc);
    REQUIRE_FALSE(gpu.isGl3DPbrActive());
    gpu.updateShaderConfig("custom", "void mainImage(out vec4 c, in vec2 u){ c=vec4(fftAt(0.2),0,0,1); }", 0xff38bdf8u, 0.5f, 0.5f);
    gpu.gl3DEngine().setPendingIblPreset(BuiltinHdrPreset::MidnightNeon);

    OpenGlMultipassFbo mp;
    mp.setSource("void mainImage(out vec4 c, in vec2 u){ c=vec4(1.0); }");
    REQUIRE_FALSE(mp.isInitialized());

    juce::AudioBuffer<float> audio(2, 256);
    audio.clear();
    juce::MidiBuffer midi;
    {
        plugit::testing::ScopedNoAllocs guard;
        proc.processBlock(audio, midi);
        REQUIRE(guard.count() == 0);
    }
}
