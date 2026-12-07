#pragma once
#include "plugit/model/PatchDocument.h"
#include "plugit/nodes/NodeRegistry.h"
#include <cstdint>
#include <string>
#include <vector>

namespace plugit::model {

enum class ValidationSeverity : uint8_t {
    Info = 0,
    Warning = 1,
    Error = 2
};

struct PatchDiagnosticItem {
    ValidationSeverity severity = ValidationSeverity::Warning;
    std::string code; // e.g. UNKNOWN_TYPEID, MISSED_CLOCK_PULSE, UNCLOSED_ENV, ORPHAN_3D, GLSL_SYNTAX
    uint64_t nodeId = 0;
    uint64_t cableId = 0;
    uint32_t line1Based = 0;
    std::string nodeLabel;
    std::string message;
    bool autoFixed = false;
};

struct AudioSanityResult {
    bool compiledOk = false;
    bool finiteOutput = true;
    bool nonSilent = false;
    bool withinBounds = true; // [-4.0f, +4.0f]
    float peakAmplitude = 0.0f;
    float rmsLevel = 0.0f;
    uint32_t latencySamples = 0;
    std::string compileError;
};

struct PatchValidationReport {
    bool valid = true;
    uint32_t errorCount = 0;
    uint32_t warningCount = 0;
    uint32_t autoFixedCount = 0;
    std::vector<PatchDiagnosticItem> diagnostics;
    AudioSanityResult sanity{};

    [[nodiscard]] std::string toCopyableString() const;
};

class PatchValidator {
public:
    // Validates PatchDocument + repairs structural/behavioral issues across up to maxPasses iterations.
    // Includes node/pin verification, range clamping, disconnected audio routing, unclosed envelope guards,
    // missed-clock-pulse sub-block edge detection, Scene3D view attachment, QuickJS syntax, & GLSL shader checks.
    static PatchValidationReport validateAndRepair(
        PatchDocument& doc,
        const nodes::NodeRegistry& registry,
        bool allowAutoRepair = true,
        uint32_t maxPasses = 3);

    // Validates without mutating document (useful for pre-write inspection and MCP checks).
    [[nodiscard]] static PatchValidationReport inspectOnly(
        const PatchDocument& doc,
        const nodes::NodeRegistry& registry);

    // Executes a headless 256-sample note/impulse audio render verifying finite, bounded, non-silent audio.
    [[nodiscard]] static AudioSanityResult runAudioSanityCheck(
        PatchDocument& doc,
        const nodes::NodeRegistry& registry,
        double sampleRate = 48000.0,
        size_t totalSamples = 256);

    // Heuristic TypeId alias resolution (e.g. "dist.waveshaper" -> "fx.waveshaper_curve", etc.)
    [[nodiscard]] static std::string resolveBestTypeId(
        std::string_view candidate,
        const nodes::NodeRegistry& registry);

    [[nodiscard]] static std::string formatCopyableReport(const PatchValidationReport& rep);
};

namespace detail {
void runDeepValidationRules(
    const PatchDocument& doc,
    const nodes::NodeRegistry& registry,
    std::vector<PatchDiagnosticItem>& diagnostics);

bool runDeepRepairRules(
    PatchDocument& doc,
    const nodes::NodeRegistry& registry,
    std::vector<PatchDiagnosticItem>& fixLog);
} // namespace detail

} // namespace plugit::model
