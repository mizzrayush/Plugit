#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include <juce_gui_extra/juce_gui_extra.h>
#include "plugit/core/scene/SceneScriptEngine.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace plugit::editor {

// Unified non-overlapping multipass GLSL 330 & QuickJS ES2023 IDE for scene.shader_code
// and scene.script nodes with syntax highlighting, Variables & Snippets cheat-sheet drawer,
// inline error diagnostic bar, pass filter tabs, console log, and 30Hz live preview (Wave 7).
class SceneShaderIdeDialog final : public juce::Component,
                                     private juce::Timer,
                                     private juce::ListBoxModel {
public:
    enum class IdeMode : uint8_t { GlslMultipass = 0, QuickJsScript = 1 };

    struct VariableSnippet {
        std::string label;
        std::string snippet;
        std::string hint;
    };

    SceneShaderIdeDialog(
        runtime::PlugitAudioProcessor& processor,
        uint64_t targetNodeId,
        IdeMode mode,
        std::function<void()> onApplied);
    ~SceneShaderIdeDialog() override;

    static void launch(
        runtime::PlugitAudioProcessor& processor,
        uint64_t targetNodeId,
        IdeMode mode,
        juce::Component* relativeTo,
        std::function<void()> onApplied);

    void paint(juce::Graphics& g) override;
    void resized() override;
    bool keyPressed(const juce::KeyPress& key) override;

    // Programmatic controls & layout checks (shared by live UI & Catch2 suite)
    void runOrValidateNow();
    bool applyChanges();
    void loadPresetByIndex(int zeroBasedIdx);
    void setFilterPass(int passIdx); // 0=All, 1=A, 2=B, 3=Image
    void insertVariableSnippet(int rowIdx);
    void setVariablesDrawerVisible(bool visible);
    void setCodeText(const std::string& src);

    [[nodiscard]] IdeMode mode() const noexcept { return mode_; }
    [[nodiscard]] bool hasDiagnosticError() const noexcept { return hasError_; }
    [[nodiscard]] std::string diagnosticText() const { return diagnosticLabel_.getText().toStdString(); }
    [[nodiscard]] std::string consoleText() const { return consoleOutput_.getText().toStdString(); }
    [[nodiscard]] std::string codeText() const { return codeDoc_.getAllContent().toStdString(); }
    [[nodiscard]] int numVariables() const noexcept { return static_cast<int>(variables_.size()); }
    [[nodiscard]] bool verifyNonOverlappingLayout() const noexcept;

private:
    class LivePreviewPane;

    void timerCallback() override;
    int getNumRows() override;
    void paintListBoxItem(int rowNumber, juce::Graphics& g, int width, int height, bool rowIsSelected) override;
    void listBoxItemClicked(int row, const juce::MouseEvent& e) override;
    void listBoxItemDoubleClicked(int row, const juce::MouseEvent& e) override;

    void populatePresetsAndVariables();
    void updatePassJumpFilter(int passIdx);

    runtime::PlugitAudioProcessor& processor_;
    uint64_t targetNodeId_ = 0;
    IdeMode mode_ = IdeMode::GlslMultipass;
    std::function<void()> onApplied_;

    std::unique_ptr<juce::CodeTokeniser> tokeniser_;
    juce::CodeDocument codeDoc_;
    std::unique_ptr<juce::CodeEditorComponent> codeEditor_;
    std::unique_ptr<LivePreviewPane> previewPane_;
    std::unique_ptr<core::scene::SceneScriptWorker> previewScriptWorker_;

    juce::Label modeBadge_;
    juce::ComboBox presetBox_;
    juce::TextButton passAllBtn_{"All"};
    juce::TextButton passABtn_{"Buf A"};
    juce::TextButton passBBtn_{"Buf B"};
    juce::TextButton passImgBtn_{"Image"};
    juce::ToggleButton varsToggleBtn_{"Variables"};
    juce::TextButton runBtn_{"Run (Ctrl+Enter)"};
    juce::TextButton applyBtn_{"Apply"};

    juce::Label diagnosticLabel_;
    juce::TextEditor consoleOutput_;
    juce::ListBox variablesList_{"Variables", this};

    std::vector<VariableSnippet> variables_;
    std::vector<std::pair<std::string, std::string>> presets_;
    bool showVarsDrawer_ = true;
    bool hasError_ = false;
    int activePassFilter_ = 0;
    float previewPhaseSec_ = 0.0f;
};

} // namespace plugit::editor
