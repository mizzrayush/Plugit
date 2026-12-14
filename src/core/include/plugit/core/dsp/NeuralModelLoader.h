#pragma once
#include <cstddef>
#include <memory>
#include <string>
#include <string_view>

namespace plugit::core::dsp {

enum class NeuralArchKind : int {
    Unknown  = 0,
    WaveNet  = 1,
    LSTM     = 2,
    Conv1D   = 3,
    AidaX    = 4,
    RTNeural = 5,
};

struct NeuralModelMetadata {
    std::string modelName;
    std::string architecture{"Unknown"};
    NeuralArchKind archKind = NeuralArchKind::Unknown;
    double sampleRate = 48000.0;
    bool hasCalibration = false;
    double inputLevelDbu = 12.0;
    double outputLevelDbu = 12.0;
    double loudness = -18.0;
    size_t layerCount = 0;
    size_t weightCount = 0;
};

// Pure C++20 zero-allocation audio inference interface.
// Instances are constructed and pre-warmed exclusively on a non-audio worker thread,
// then swapped cleanly onto the audio thread via atomic pointer + epoch reclamation.
class INeuralEngine {
public:
    virtual ~INeuralEngine() = default;
    virtual void reset() noexcept = 0;
    virtual float processSample(float x) noexcept = 0;
    virtual void processMonoBlock(const float* in, float* out, size_t count) noexcept
    {
        for (size_t i = 0; i < count; ++i)
            out[i] = processSample(in[i]);
    }
    [[nodiscard]] virtual double expectedSampleRate() const noexcept = 0;
    [[nodiscard]] virtual const NeuralModelMetadata& metadata() const noexcept = 0;
};

struct NeuralParseResult {
    bool valid = false;
    std::string errorMessage;
    NeuralModelMetadata metadata;
    std::shared_ptr<INeuralEngine> engine;
};

// Strict schema-validating loader supporting Neural Amp Modeler (`.nam` WaveNet / LSTM / Conv1D),
// AIDA-X (`.aidax`), and sequential RTNeural / Keras JSON weights. Zero JUCE dependency.
class NeuralModelLoader {
public:
    static NeuralParseResult loadFromJsonText(std::string_view jsonText, std::string_view nameHint = "");
    static NeuralParseResult loadFromFile(std::string_view utf8Path);
};

} // namespace plugit::core::dsp
