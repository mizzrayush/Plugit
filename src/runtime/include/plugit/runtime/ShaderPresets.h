#pragma once
#include <string>
#include <string_view>
#include <vector>

namespace plugit::runtime {

struct GlslShaderPreset {
    std::string id;
    std::string name;
    std::string category;
    std::string description;
    std::string fragmentSource;
};

struct ShaderValidationResult {
    bool valid = true;
    std::string errorMessage;
};

class ShaderPresets {
public:
    [[nodiscard]] static const std::vector<GlslShaderPreset>& catalog();
    [[nodiscard]] static const GlslShaderPreset* find(std::string_view id) noexcept;
    [[nodiscard]] static const char* sharedVertexShader() noexcept;
    [[nodiscard]] static ShaderValidationResult validateFragmentSource(std::string_view glsl) noexcept;
};

} // namespace plugit::runtime
