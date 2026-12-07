#include "plugit/editor/SceneShaderEditorModal.h"
#include "plugit/editor/PlugitLookAndFeel.h"

namespace plugit::editor {

SceneShaderEditorDialog::SceneShaderEditorDialog(runtime::PlugitAudioProcessor& processor,
                                                 std::function<void()> onApplied)
    : processor_(processor)
    , onApplied_(std::move(onApplied))
{
    presetLoader_.addItem("Load Preset Into Editor...", 1);
    const auto& cat = runtime::ShaderPresets::catalog();
    for (int i = 0; i < static_cast<int>(cat.size()); ++i)
        presetLoader_.addItem(cat[static_cast<size_t>(i)].name, i + 2);
    presetLoader_.setSelectedId(1, juce::dontSendNotification);
    presetLoader_.onChange = [this]() {
        const int idx = presetLoader_.getSelectedId() - 2;
        const auto& c = runtime::ShaderPresets::catalog();
        if (idx >= 0 && static_cast<size_t>(idx) < c.size()) {
            codeEditor_.setText(c[static_cast<size_t>(idx)].fragmentSource, juce::dontSendNotification);
            validateAndShowStatus();
        }
    };
    addAndMakeVisible(presetLoader_);

    uniformHint_.setText("Uniforms: u_resolution (vec2), u_time, u_rms, u_peak, u_accent (vec3), u_xy (vec2), u_spectrum[32]",
                         juce::dontSendNotification);
    uniformHint_.setFont(11.0f);
    uniformHint_.setColour(juce::Label::textColourId, juce::Colour(theme::kAccentCyan));
    addAndMakeVisible(uniformHint_);

    codeEditor_.setMultiLine(true, true);
    codeEditor_.setReturnKeyStartsNewLine(true);
    codeEditor_.setTabKeyUsedAsCharacter(true);
    codeEditor_.setFont(juce::FontOptions(juce::Font::getDefaultMonospacedFontName(), 13.0f, juce::Font::plain));
    codeEditor_.setColour(juce::TextEditor::backgroundColourId, juce::Colour(0xff0b1117));
    codeEditor_.setColour(juce::TextEditor::textColourId, juce::Colour(0xffe6edf3));
    addAndMakeVisible(codeEditor_);

    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        const auto& sc = processor_.patchDocument().scene();
        if (!sc.customFragmentShader.empty()) {
            codeEditor_.setText(sc.customFragmentShader, juce::dontSendNotification);
        } else if (const auto* p = runtime::ShaderPresets::find(sc.shaderPresetId)) {
            codeEditor_.setText(p->fragmentSource, juce::dontSendNotification);
        } else {
            codeEditor_.setText(runtime::ShaderPresets::catalog().front().fragmentSource, juce::dontSendNotification);
        }
    }

    statusLabel_.setFont(11.5f);
    addAndMakeVisible(statusLabel_);

    validateBtn_.onClick = [this]() { validateAndShowStatus(); };
    addAndMakeVisible(validateBtn_);

    applyBtn_.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff103d52));
    applyBtn_.setColour(juce::TextButton::textColourOffId, juce::Colour(theme::kAccentCyan));
    applyBtn_.onClick = [this]() {
        validateAndShowStatus();
        const auto src = codeEditor_.getText().toStdString();
        const auto res = runtime::ShaderPresets::validateFragmentSource(src);
        if (!res.valid)
            return;
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            auto& doc = processor_.patchDocument();
            doc.commitHistoryCheckpoint();
            doc.scene().customFragmentShader = src;
            doc.scene().shaderPresetId = "custom";
            doc.scene().gpuShaderEnabled = true;
        }
        if (onApplied_) onApplied_();
    };
    addAndMakeVisible(applyBtn_);

    validateAndShowStatus();
    setSize(680, 480);
}

void SceneShaderEditorDialog::validateAndShowStatus()
{
    const auto res = runtime::ShaderPresets::validateFragmentSource(codeEditor_.getText().toStdString());
    if (res.valid) {
        statusLabel_.setColour(juce::Label::textColourId, juce::Colour(0xff34d399));
        statusLabel_.setText("GLSL Ready: Valid syntax & entrypoints", juce::dontSendNotification);
    } else {
        statusLabel_.setColour(juce::Label::textColourId, juce::Colour(0xfff87171));
        statusLabel_.setText("Error: " + juce::String(res.errorMessage), juce::dontSendNotification);
    }
}

void SceneShaderEditorDialog::launch(runtime::PlugitAudioProcessor& processor,
                                     juce::Component* relativeTo,
                                     std::function<void()> onApplied)
{
    juce::DialogWindow::LaunchOptions opts;
    opts.dialogTitle = "Scene GLSL Fragment Shader IDE";
    opts.dialogBackgroundColour = juce::Colour(0xff0d131a);
    opts.content.setOwned(new SceneShaderEditorDialog(processor, std::move(onApplied)));
    opts.componentToCentreAround = relativeTo;
    opts.resizable = true;
    opts.useNativeTitleBar = true;
    opts.launchAsync();
}

void SceneShaderEditorDialog::paint(juce::Graphics& g)
{
    g.fillAll(juce::Colour(0xff0d131a));
}

void SceneShaderEditorDialog::resized()
{
    auto area = getLocalBounds().reduced(10);
    auto top = area.removeFromTop(28);
    presetLoader_.setBounds(top.removeFromLeft(220));
    top.removeFromLeft(8);
    uniformHint_.setBounds(top);
    area.removeFromTop(6);

    auto bot = area.removeFromBottom(28);
    applyBtn_.setBounds(bot.removeFromRight(120));
    bot.removeFromRight(6);
    validateBtn_.setBounds(bot.removeFromRight(110));
    bot.removeFromRight(8);
    statusLabel_.setBounds(bot);
    area.removeFromBottom(6);
    codeEditor_.setBounds(area);
}

} // namespace plugit::editor
