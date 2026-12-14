#pragma once
#include "plugit/core/dsp/MultisampleModel.h"
#include <filesystem>
#include <string>
#include <vector>

namespace plugit::core::dsp {

struct SfzDiagnostic {
    int line = 0;
    std::string file;
    std::string message;
    bool isError = false;
};

struct SfzParseResult {
    bool success = false;
    MultisampleBank bank;
    std::vector<SfzDiagnostic> diagnostics;
    std::vector<std::string> referencedSamplePaths;
    bool hadUnsafePath = false;
};

class SfzParser {
public:
    static constexpr int kMaxIncludeDepth = 8;

    [[nodiscard]] static SfzParseResult parseFile(
        const std::filesystem::path& sfzPath,
        const std::vector<std::string>& allowedRoots = {});

    [[nodiscard]] static SfzParseResult parseMemory(
        const std::string& sfzText,
        const std::filesystem::path& virtualBaseDir,
        const std::string& bankName = "Embedded",
        const std::vector<std::string>& allowedRoots = {});
};

} // namespace plugit::core::dsp
