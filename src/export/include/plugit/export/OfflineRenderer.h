#pragma once
#include "plugit/model/PatchDocument.h"
#include "plugit/nodes/NodeRegistry.h"
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace plugit::exporter {

// Phase 7 Section G (7.133 - 7.138): Deterministic non-realtime patch & showcase renderer.
struct OfflineRenderConfig {
    double sampleRate = 48000.0;
    double seconds = 2.0;
    double tailSeconds = 0.0;
    int bitDepth = 24; // 16 | 24 | 32
    double bpm = 120.0;
    uint32_t seed = 1337u;
    bool autoTriggerMidiIfSynth = true;
    std::filesystem::path midiFile;
    std::filesystem::path outWav;
};

struct OfflineRenderResult {
    bool success = false;
    uint64_t frames = 0;
    double sampleRate = 48000.0;
    int channels = 2;
    int bitDepth = 24;
    double durationSec = 0.0;
    float peak = 0.0f;
    double rms = 0.0;
    uint64_t nanCount = 0;
    double wallMs = 0.0;
    double realtimeFactor = 0.0;
    std::string summaryLine;
    std::string errorMessage;
};

struct BatchDemoEntry {
    std::string id;
    std::filesystem::path wavPath;
    OfflineRenderResult render;
};

class OfflinePatchRenderer {
public:
    [[nodiscard]] static OfflineRenderResult renderDocument(
        model::PatchDocument& doc,
        nodes::NodeRegistry& registry,
        const OfflineRenderConfig& cfg);

    [[nodiscard]] static OfflineRenderResult renderPreset(
        const std::string& presetId,
        nodes::NodeRegistry& registry,
        const OfflineRenderConfig& cfg);

    [[nodiscard]] static OfflineRenderResult renderPatchFile(
        const std::filesystem::path& patchPath,
        nodes::NodeRegistry& registry,
        const OfflineRenderConfig& cfg);

    [[nodiscard]] static std::vector<BatchDemoEntry> renderShowcaseDemos(
        const std::filesystem::path& outDir,
        nodes::NodeRegistry& registry,
        size_t maxCount = 0,
        double seconds = 0.75,
        double sampleRate = 48000.0,
        int bitDepth = 24);
};

} // namespace plugit::exporter
