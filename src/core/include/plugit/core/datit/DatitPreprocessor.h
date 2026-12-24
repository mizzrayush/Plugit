#pragma once
#include "plugit/core/datit/SourceLocation.h"
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace plugit::core::datit {

/**
 * @brief Pure C++20 preprocessor for multi-file `#include "..."` directives in Datit scripts.
 * Supports built-in embedded `std/*.datit` headers (filters, waveshapers, envelopes, oscillators)
 * as well as user `.datit` libraries across configured search directories with cycle detection.
 */
class DatitPreprocessor {
public:
    static constexpr int kMaxIncludeDepth = 8;

    [[nodiscard]] static std::string expand(
        std::string_view source,
        const std::vector<std::filesystem::path>& searchDirs,
        DiagnosticBag& diagnostics);

    [[nodiscard]] static std::string_view lookupBuiltinHeader(std::string_view includePath) noexcept;
    [[nodiscard]] static std::vector<std::string> builtinHeaderNames();
};

} // namespace plugit::core::datit
