#pragma once
#include "plugit/core/VisualTelemetry.h"
#include "plugit/core/scene/MultipassShaderParser.h"
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace plugit::core::scene {

struct GlslCompileDiagnostic {
    std::string stage; // "A", "B", "Image", or "Vertex"
    uint32_t line1Based = 1;
    uint32_t column1Based = 1;
    bool isError = true;
    std::string message;
};

struct TranspiledPassGlsl {
    std::string passName; // "A", "B", or "Image"
    std::string vertexGlsl;
    std::string fragmentGlsl;
    uint32_t userStartLine1Based = 1;
    uint32_t preambleLines = 0;
};

struct TranspiledMultipassProgram {
    bool valid = true;
    bool usesBufferA = false;
    bool usesBufferB = false;
    bool usesWave = false;
    bool usesMouse = false;
    bool usesAudio = false;
    uint64_t usedParamsMask = 0; // Bit k set when iParam[k] or Pk+1 is referenced
    std::vector<TranspiledPassGlsl> passes;
    std::vector<GlslCompileDiagnostic> diagnostics;
};

// Compiles MNodes / ShaderToy GLSL (with // @buffer A, // @buffer B, // @image or #pass directives,
// iWave 4096x2 audio texture, iBufferA/B ping-pong, iParam[60], mainImage wrapper, & line-mapped
// GLSL driver error diagnostics) into clean #version 330 core vertex + fragment shaders.
class GlslShaderTranspiler {
public:
    static constexpr int kWaveTexWidth = 4096;
    static constexpr int kWaveTexHeight = 2;
    static constexpr size_t kWaveTexByteSize = static_cast<size_t>(kWaveTexWidth) * static_cast<size_t>(kWaveTexHeight) * 4u;

    [[nodiscard]] static TranspiledMultipassProgram transpile(std::string_view userSource);

    [[nodiscard]] static std::vector<GlslCompileDiagnostic> parseDriverErrorLog(
        const TranspiledPassGlsl& pass,
        std::string_view driverLog);

    static void packWaveTexture4096x2(
        const VisualTelemetryFrame& tele,
        std::span<uint8_t> rgbaOut) noexcept;
};

} // namespace plugit::core::scene
