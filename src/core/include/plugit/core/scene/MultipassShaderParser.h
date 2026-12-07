#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace plugit::core::scene {

struct ShaderPassSection {
    std::string passName; // "A", "B", or "Image"
    std::string userCode;
    std::string synthesizedGlsl;
    uint32_t userStartLine1Based = 1;
    uint32_t preambleLineCount = 0;
};

struct ParsedMultipassShader {
    bool valid = true;
    bool hasPassA = false;
    bool hasPassB = false;
    bool hasPassImage = false;
    bool autoDisplayBufferA = false;
    std::vector<ShaderPassSection> passes;
    std::string errorMessage;
    uint32_t errorLine1Based = 0;
};

class MultipassShaderParser {
public:
    static constexpr uint32_t kPreambleLineCount = 24;

    [[nodiscard]] static ParsedMultipassShader parse(std::string_view source);

    [[nodiscard]] static std::string synthesizePassGlsl(
        std::string_view passCode,
        std::string_view passName);

    [[nodiscard]] static uint32_t mapGlslErrorLineToUserLine(
        const ShaderPassSection& pass,
        uint32_t glslLine1Based) noexcept;
};

} // namespace plugit::core::scene
