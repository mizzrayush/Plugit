#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "plugit/core/datit/DatitBytecode.h"
#include "plugit/core/datit/DatitVm.h"
#include <array>
#include <memory>
#include <string>
#include <vector>

namespace plugit::editor {

struct DatitAnalyzerMetrics {
    bool valid = false;
    float dcOffset = 0.0f;
    float peakDbFs = -120.0f;
    int nanCount = 0;
    float tail60DbMs = 0.0f;
    double nsPerSample = 0.0;
    std::array<float, 512> impulseResponse{};
    std::array<float, 64> bodeMagDb{};
    std::array<float, 64> bodePhaseRad{};
    std::vector<std::pair<std::string, float>> watchValues;
};

/**
 * @brief Interactive headless DSP analyzer tab for Datit IDE.
 * Evaluates a compiled DatitBytecodeProgram offline to plot impulse response,
 * 64-band log-frequency Bode magnitude/phase, DC offset, NaN traps, tail decay,
 * CPU ns/sample estimate, and `// @watch varName` state probes.
 */
class DatitDspAnalyzerPanel final : public juce::Component {
public:
    DatitDspAnalyzerPanel() = default;

    void analyzeProgram(const std::shared_ptr<const core::datit::DatitBytecodeProgram>& program,
                        const std::string& sourceText,
                        double sampleRateHz = 48000.0);

    [[nodiscard]] const DatitAnalyzerMetrics& metrics() const noexcept { return metrics_; }
    [[nodiscard]] static DatitAnalyzerMetrics evaluateOffline(
        const core::datit::DatitBytecodeProgram& program,
        const std::string& sourceText,
        double sampleRateHz = 48000.0);

    void paint(juce::Graphics& g) override;

private:
    DatitAnalyzerMetrics metrics_{};
};

} // namespace plugit::editor
