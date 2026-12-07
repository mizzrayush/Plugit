#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "plugit/runtime/PlugitAudioProcessor.h"
#include "plugit/runtime/ShaderPresets.h"
#include <functional>

namespace plugit::editor {

class SceneShaderEditorDialog final : public juce::Component {
public:
    explicit SceneShaderEditorDialog(runtime::PlugitAudioProcessor& processor,
                                     std::function<void()> onApplied);

    static void launch(runtime::PlugitAudioProcessor& processor,
                       juce::Component* relativeTo,
                       std::function<void()> onApplied);

    void paint(juce::Graphics& g) override;
    void resized() override;

private:
    void validateAndShowStatus();

    runtime::PlugitAudioProcessor& processor_;
    std::function<void()> onApplied_;

    juce::ComboBox presetLoader_;
    juce::Label uniformHint_;
    juce::TextEditor codeEditor_;
    juce::Label statusLabel_;
    juce::TextButton validateBtn_{"Validate GLSL"};
    juce::TextButton applyBtn_{"Apply Shader"};
};

} // namespace plugit::editor
