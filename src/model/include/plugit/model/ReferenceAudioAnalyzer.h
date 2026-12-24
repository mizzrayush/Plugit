#pragma once
#include <filesystem>
#include <string>

namespace plugit::model {

struct AudioReferenceFeatures {
    bool valid = false;
    double durationSec = 0.0;
    float rms = 0.0f;
    float peak = 0.0f;
    float crestFactor = 1.0f;
    float brightnessNorm = 0.5f;   // 0=dark, 1=bright (zero-crossing rate proxy)
    float attackTimeMs = 10.0f;
    float stereoWidth = 0.0f;      // 0=mono, 1=wide stereo
    std::string descriptorSummary;
};

/**
 * @brief Pure C++20 WAV/PCM reference analyzer for multimodal AI Assist prompts.
 * Extracts brightness, envelope attack, RMS/crest dynamics, and stereo width
 * with zero external libraries.
 */
class ReferenceAudioAnalyzer {
public:
    [[nodiscard]] static AudioReferenceFeatures analyzeWavFile(const std::filesystem::path& path);
    [[nodiscard]] static AudioReferenceFeatures analyzeStereoSamples(
        const float* left, const float* right, size_t numFrames, double sampleRateHz);
};

} // namespace plugit::model
