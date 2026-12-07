#pragma once
#include "plugit/runtime/PlugitAudioProcessor.h"
#include "plugit/runtime/Vst3WorkerSupervisor.h"
#include <juce_gui_basics/juce_gui_basics.h>
#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

namespace plugit::editor {

// Embedded inspector card for `host.vst3` nodes inside NodeInspectorComponent.
// Exposes Sandbox telemetry, Open GUI / Reload / Swap, Programs, Bypass Tails,
// Unused Outputs, Run Inside isolation mode, and full searchable parameter matrix
// with Pin, Padlock, Read-Only (`RO`), and `+UI` bindings.
class Vst3InspectorSection final : public juce::Component,
                                   private juce::Timer {
public:
    explicit Vst3InspectorSection(runtime::PlugitAudioProcessor& processor);
    ~Vst3InspectorSection() override;

    void setNodeId(uint64_t nodeId);
    [[nodiscard]] uint64_t nodeId() const noexcept { return nodeId_; }
    void rebuild();
    [[nodiscard]] int desiredHeight() const noexcept { return desiredHeight_; }

    void paint(juce::Graphics& g) override;
    void resized() override;

    std::function<void(uint64_t nodeId)> onRequestOpenGui;
    std::function<void()> onMutated;
    std::function<void(uint32_t paramIdx, const std::string& name, float value)> onBindParamToUi;

private:
    class MatrixParamRow;
    void timerCallback() override;
    void openSwapMenu();
    void toggleInputPin(uint32_t pluginParamIdx);
    void toggleReadOnlyPin(uint32_t pluginParamIdx);
    void togglePadlock(uint32_t pluginParamIdx);
    void updateLiveTelemetryLabels();

    runtime::PlugitAudioProcessor& processor_;
    uint64_t nodeId_ = 0;
    int desiredHeight_ = 360;

    juce::Label headerLbl_{"", "VST3 SANDBOX HOST"};
    juce::Label statusLbl_{"", "Unloaded"};
    juce::Label metricsLbl_{"", "IPC: -- | PDC: 0 smp"};
    juce::TextButton openGuiBtn_{"Open GUI"};
    juce::TextButton reloadBtn_{"Reload"};
    juce::TextButton swapBtn_{"Swap..."};

    juce::Label progLbl_{"", "Program:"};
    juce::ComboBox programCombo_;

    juce::Label tailLbl_{"", "Bypass Tails:"};
    juce::ComboBox tailCombo_;
    juce::Label unusedLbl_{"", "Unused Outs:"};
    juce::ComboBox unusedOutCombo_;
    juce::Label isolationLbl_{"", "Run Inside:"};
    juce::ComboBox isolationCombo_;

    juce::TextEditor paramFilterEdit_;
    juce::Viewport matrixViewport_;
    std::unique_ptr<juce::Component> matrixContent_;
    std::vector<std::unique_ptr<MatrixParamRow>> paramRows_;
    std::unique_ptr<juce::FileChooser> fileChooser_;
};

} // namespace plugit::editor
