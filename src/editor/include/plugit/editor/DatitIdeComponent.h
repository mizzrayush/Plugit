#pragma once
#include <juce_gui_extra/juce_gui_extra.h>
#include "plugit/core/datit/DatitCompiler.h"
#include "plugit/core/datit/DatitCppTranspiler.h"
#include "plugit/editor/DatitIdeCompletion.h"
#include "plugit/editor/DatitDspAnalyzerPanel.h"
#include "plugit/editor/DatitReferenceDrawer.h"
#include "plugit/editor/DatitVisualGraphView.h"
#include "plugit/model/DatitAstSync.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include <cstdint>
#include <functional>
#include <memory>
#include <utility>
#include <vector>

namespace plugit::editor {

class DatitTokeniser final : public juce::CodeTokeniser {
public:
    enum TokenType {
        tokenType_plain = 0,
        tokenType_keyword,
        tokenType_type,
        tokenType_builtin,
        tokenType_directive,
        tokenType_number,
        tokenType_string,
        tokenType_comment,
        tokenType_operator
    };

    int readNextToken(juce::CodeDocument::Iterator& source) override;
    juce::CodeEditorComponent::ColourScheme getDefaultColourScheme() override;
};

class DatitIdeComponent final : public juce::Component,
                                private juce::CodeDocument::Listener,
                                private juce::KeyListener,
                                private juce::Timer {
public:
    class ProfilerStripComponent final : public juce::Component {
    public:
        explicit ProfilerStripComponent(DatitIdeComponent& owner);
        void paint(juce::Graphics& g) override;
        void mouseDown(const juce::MouseEvent& e) override;
    private:
        DatitIdeComponent& owner_;
    };

    class SplitDividerComponent final : public juce::Component {
    public:
        SplitDividerComponent(bool isVertical,
                              std::function<void(int)> onDragDelta,
                              std::function<void()> onDoubleClick);
        void paint(juce::Graphics& g) override;
        void mouseEnter(const juce::MouseEvent& e) override;
        void mouseExit(const juce::MouseEvent& e) override;
        void mouseDown(const juce::MouseEvent& e) override;
        void mouseDrag(const juce::MouseEvent& e) override;
        void mouseUp(const juce::MouseEvent& e) override;
        void mouseDoubleClick(const juce::MouseEvent& e) override;

    private:
        bool isVertical_ = true;
        std::function<void(int)> onDragDelta_;
        std::function<void()> onDoubleClick_;
        bool hovered_ = false;
        bool dragging_ = false;
        int lastScreenPos_ = 0;
    };

    explicit DatitIdeComponent(runtime::PlugitAudioProcessor& processor);
    ~DatitIdeComponent() override;

    void refreshNodeList();
    void focusNode(uint64_t nodeId);
    void jumpToSourceLine(int line1Based);
    void setFindBarVisible(bool visible);
    void exportAsCustomCppSdkNode();
    [[nodiscard]] const DatitDspAnalyzerPanel& analyzerPanel() const noexcept { return analyzerPanel_; }

    std::function<void()> onPatchMutated;

    void paint(juce::Graphics& g) override;
    void resized() override;
    void visibilityChanged() override;
    void mouseUp(const juce::MouseEvent& e) override;
    void mouseMove(const juce::MouseEvent& e) override;
    void mouseExit(const juce::MouseEvent& e) override;

private:
    enum class OutputTab { Diagnostics = 0, Bytecode = 1, CppTranspile = 2, DspAnalyzer = 3 };
    enum class IdeViewMode { CodeOnly = 0, PatchOnly = 1, Split = 2 };

    void codeDocumentTextInserted(const juce::String&, int) override;
    void codeDocumentTextDeleted(int, int) override;
    bool keyPressed(const juce::KeyPress& key, juce::Component* originatingComponent) override;
    void timerCallback() override;

    void loadSourceFromSelectedNode();
    void createNewDatitNode();
    void compileAndApply(bool applyToProcessor, bool resetNodeStateFirst = false);
    void syncVisualToDatit();
    void syncDatitToVisual();
    void updateAutocompleteHint();
    void showCompletionPopup(bool forceAll);
    void acceptCompletion(const DatitCompletionEntry& entry);
    void hideHoverTooltip();
    void updateTelemetryDisplay();
    void setOutputTab(OutputTab tab);
    void setIdeViewMode(IdeViewMode mode);
    void toggleReferenceDrawer();
    void toggleEditOutside();
    void toggleLineProfiler();
    void populateTemplateSelector();
    void setActiveNodeProfiling(bool enabled);
    void pollLineProfiler();
    void pollExternalFileWatcher();
    void triggerFeedWavDialog();
    void saveCurrentToLibrary();

    runtime::PlugitAudioProcessor& processor_;
    uint64_t selectedNodeId_ = 0;
    uint64_t profiledNodeId_ = 0;
    std::vector<uint64_t> datitNodeIds_;
    OutputTab activeOutputTab_ = OutputTab::Diagnostics;
    IdeViewMode viewMode_ = IdeViewMode::Split;
    bool showReference_ = false;
    int lastCaretLine_ = 1;

    DatitTokeniser tokeniser_;
    juce::CodeDocument codeDoc_;
    juce::CodeEditorComponent codeEditor_;
    ProfilerStripComponent profilerStrip_;
    DatitVisualGraphView visualGraph_;
    SplitDividerComponent codeGraphDivider_;
    SplitDividerComponent diagDivider_;
    DatitReferenceDrawer referenceDrawer_;
    DatitCompletionPopup completionPopup_;
    DatitHoverTooltip hoverTooltip_;
    DatitDspAnalyzerPanel analyzerPanel_;
    std::shared_ptr<const core::datit::DatitBytecodeProgram> lastCompiledProgram_;

    bool findBarVisible_ = false;
    juce::TextEditor findInput_;
    juce::TextEditor replaceInput_;
    juce::TextButton findNextBtn_{"Next"};
    juce::TextButton replaceAllBtn_{"Replace All"};
    juce::TextButton findCloseBtn_{"x"};

    float splitRatio_ = 0.50f;
    float diagHeightRatio_ = 0.24f;
    int lastSplitAreaW_ = 1;
    int lastMainAreaH_ = 1;

    juce::TextButton modeCodeBtn_{"Code"};
    juce::TextButton modePatchBtn_{"Patch"};
    juce::TextButton modeSplitBtn_{"Split"};

    juce::ComboBox nodeSelector_;
    juce::ComboBox templateSelector_;
    juce::TextButton newNodeBtn_{"+ New"};
    juce::TextButton compileBtn_{"Run"};
    juce::TextButton saveLibBtn_{"Save Lib"};
    juce::TextButton feedWavBtn_{"Feed .wav"};
    juce::ToggleButton autoCompileToggle_{"Live"};
    juce::TextButton refBtn_{"Reference"};
    juce::TextButton editOutsideBtn_{"Edit Outside"};
    juce::TextButton visToDatitBtn_{"Visual -> Datit"};
    juce::TextButton datitToVisBtn_{"Datit -> Visual"};
    juce::TextButton fileToolsBtn_{"File & Tools v"};
    juce::TextButton syncDocsBtn_{"Sync & Docs v"};
    juce::TextButton topOverflowBtn_{"..."};

    juce::Label autocompleteLabel_;
    juce::Label telemetryLabel_;

    juce::TextButton tabDiagBtn_{"Diagnostics"};
    juce::TextButton tabAsmBtn_{"Bytecode ASM"};
    juce::TextButton tabCppBtn_{"Transpiled C++"};
    juce::TextButton tabAnalyzerBtn_{"DSP Analyzer"};
    juce::TextEditor outputBox_;

    std::string cachedDiagnostics_;
    std::string cachedAsm_;
    std::string cachedCpp_;
    bool lastCompileOk_ = true;
    bool suppressAutoCompile_ = false;
    bool pendingCompile_ = false;
    int pendingCountdownTicks_ = 0;

    // Per-line profiler cache (ns/sample indexed by 1-based line; opt-in via Profile Line CPU)
    bool profilerEnabled_ = false;
    std::vector<std::string> userLibSources_;
    std::vector<std::pair<uint32_t, double>> lineProfile_;
    double maxLineNs_ = 1.0;

    // External editor file watcher state (5.56)
    bool watchingExternalFile_ = false;
    juce::File watchedFile_;
    juce::Time watchedLastMod_;
    int64_t watchedLastSize_ = -1;
    int externalReloadCountdown_ = 0;
    std::unique_ptr<juce::FileChooser> feedChooser_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(DatitIdeComponent)
};

} // namespace plugit::editor
