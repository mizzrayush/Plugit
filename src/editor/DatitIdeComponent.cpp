#include "plugit/editor/DatitIdeComponent.h"
#include "plugit/editor/LayoutMetrics.h"
#include "plugit/model/McpDocsIndex.h"
#include "plugit/nodes/DatitV2Programs.h"
#include "plugit/nodes/DatitVmNode.h"
#include <algorithm>
#include <cmath>
#include <sstream>
#include <unordered_set>

namespace plugit::editor {

namespace {

bool isIdentStartCh(juce::juce_wchar c) noexcept
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}

bool isIdentBodyCh(juce::juce_wchar c) noexcept
{
    return isIdentStartCh(c) || (c >= '0' && c <= '9');
}

const std::unordered_set<std::string>& datitKeywords()
{
    static const std::unordered_set<std::string> k = {
        "in", "out", "param", "state", "history", "buffer", "table", "struct",
        "fn", "function", "let", "var", "const", "init", "control", "sample",
        "if", "else", "switch", "case", "default", "for", "while", "return",
        "break", "continue", "true", "false", "as", "z1", "prev",
        "shared", "delay", "feed", "latency", "spectral", "step"
    };
    return k;
}

const std::unordered_set<std::string>& datitTypes()
{
    static const std::unordered_set<std::string> k = {
        "float", "int", "bool", "audio", "cv", "midi", "data", "Math",
        "SR", "INV_SR", "NYQUIST", "PI", "TAU", "E", "SAMPLE_INDEX", "SUBBLOCK_SIZE",
        "samplerate", "pi", "twopi", "halfpi", "bin", "bins", "freq", "mag", "phase"
    };
    return k;
}

} // namespace

int DatitTokeniser::readNextToken(juce::CodeDocument::Iterator& source)
{
    source.skipWhitespace();
    if (source.isEOF()) return tokenType_plain;

    const juce::juce_wchar c = source.peekNextChar();
    if (c == '/') {
        source.nextChar();
        const juce::juce_wchar c2 = source.peekNextChar();
        if (c2 == '/') {
            source.skipToEndOfLine();
            return tokenType_comment;
        }
        if (c2 == '*') {
            source.nextChar();
            int depth = 1;
            while (!source.isEOF() && depth > 0) {
                const juce::juce_wchar ch = source.nextChar();
                if (ch == '/' && source.peekNextChar() == '*') { source.nextChar(); ++depth; }
                else if (ch == '*' && source.peekNextChar() == '/') { source.nextChar(); --depth; }
            }
            return tokenType_comment;
        }
        return tokenType_operator;
    }

    if (c == '"') {
        source.nextChar();
        while (!source.isEOF()) {
            const juce::juce_wchar ch = source.nextChar();
            if (ch == '\\' && !source.isEOF()) { source.nextChar(); continue; }
            if (ch == '"' || ch == '\n') break;
        }
        return tokenType_string;
    }

    if (c == '@') {
        source.nextChar();
        while (!source.isEOF() && isIdentBodyCh(source.peekNextChar()))
            source.nextChar();
        return tokenType_directive;
    }

    if (c >= '0' && c <= '9') {
        while (!source.isEOF()) {
            const juce::juce_wchar n = source.peekNextChar();
            if (isIdentBodyCh(n) || n == '.')
                source.nextChar();
            else
                break;
        }
        return tokenType_number;
    }

    if (isIdentStartCh(c)) {
        std::string word;
        while (!source.isEOF() && isIdentBodyCh(source.peekNextChar()))
            word.push_back(static_cast<char>(source.nextChar()));

        if (datitKeywords().contains(word)) return tokenType_keyword;
        if (datitTypes().contains(word))    return tokenType_type;
        if (core::datit::BuiltinCatalog::find(word) != nullptr) return tokenType_builtin;
        return tokenType_plain;
    }

    source.nextChar();
    return tokenType_operator;
}

juce::CodeEditorComponent::ColourScheme DatitTokeniser::getDefaultColourScheme()
{
    juce::CodeEditorComponent::ColourScheme cs;
    cs.set("Plain",     juce::Colour(0xffe6edf3));
    cs.set("Keyword",   juce::Colour(0xffff7b72));
    cs.set("Type",      juce::Colour(0xffd2a8ff));
    cs.set("Builtin",   juce::Colour(0xff79c0ff));
    cs.set("Directive", juce::Colour(0xffffa657));
    cs.set("Number",    juce::Colour(0xffa5d6ff));
    cs.set("String",    juce::Colour(0xff7ee787));
    cs.set("Comment",   juce::Colour(0xff8b949e));
    cs.set("Operator",  juce::Colour(0xffc9d1d9));
    return cs;
}

DatitIdeComponent::DatitIdeComponent(runtime::PlugitAudioProcessor& processor)
    : processor_(processor)
    , codeEditor_(codeDoc_, &tokeniser_)
    , profilerStrip_(*this)
    , visualGraph_(processor.registry())
    , codeGraphDivider_(true,
        [this](int dx) {
            splitRatio_ = std::clamp(splitRatio_ + static_cast<float>(dx) / static_cast<float>(std::max(1, lastSplitAreaW_)),
                                     0.20f, 0.80f);
            resized();
        },
        [this]() {
            splitRatio_ = 0.50f;
            resized();
        })
    , diagDivider_(false,
        [this](int dy) {
            diagHeightRatio_ = std::clamp(diagHeightRatio_ - static_cast<float>(dy) / static_cast<float>(std::max(1, lastMainAreaH_)),
                                          0.12f, 0.55f);
            resized();
        },
        [this]() {
            diagHeightRatio_ = 0.24f;
            resized();
        })
{
    codeEditor_.setColour(juce::CodeEditorComponent::backgroundColourId, juce::Colour(0xff0d1117));
    codeEditor_.setColour(juce::CodeEditorComponent::defaultTextColourId, juce::Colour(0xffe6edf3));
    codeEditor_.setColour(juce::CodeEditorComponent::lineNumberBackgroundId, juce::Colour(0xff161b22));
    codeEditor_.setColour(juce::CodeEditorComponent::lineNumberTextId, juce::Colour(0xff6e7681));
    codeEditor_.setColour(juce::CaretComponent::caretColourId, juce::Colour(0xff38bdf8));
    codeEditor_.setFont(juce::FontOptions(juce::Font::getDefaultMonospacedFontName(), 14.0f, juce::Font::plain));
    codeEditor_.setTabSize(4, true);
    codeEditor_.addKeyListener(this);
    codeEditor_.addMouseListener(this, false);
    addAndMakeVisible(codeEditor_);
    addAndMakeVisible(profilerStrip_);
    addAndMakeVisible(visualGraph_);
    addAndMakeVisible(codeGraphDivider_);
    addAndMakeVisible(diagDivider_);
    addChildComponent(referenceDrawer_);
    completionPopup_.onAccept = [this](const DatitCompletionEntry& e) { acceptCompletion(e); };
    addChildComponent(completionPopup_);
    addChildComponent(hoverTooltip_);
    referenceDrawer_.onInsertSnippet = [this](const juce::String& snippet) {
        codeDoc_.insertText(codeEditor_.getCaretPos(), snippet);
        codeEditor_.grabKeyboardFocus();
    };
    codeDoc_.addListener(this);

    nodeSelector_.setTextWhenNothingSelected("No datit.vm node");
    nodeSelector_.onChange = [this]() {
        const int idx = nodeSelector_.getSelectedItemIndex();
        if (idx >= 0 && static_cast<size_t>(idx) < datitNodeIds_.size()) {
            selectedNodeId_ = datitNodeIds_[static_cast<size_t>(idx)];
            loadSourceFromSelectedNode();
        }
    };
    addAndMakeVisible(nodeSelector_);

    templateSelector_.setTextWhenNothingSelected("Load Template...");
    populateTemplateSelector();
    addAndMakeVisible(templateSelector_);

    auto styleBtn = [this](juce::TextButton& b, uint32_t bg = 0xff21262d) {
        b.setColour(juce::TextButton::buttonColourId, juce::Colour(bg));
        b.setColour(juce::TextButton::textColourOffId, juce::Colours::white);
        addAndMakeVisible(b);
    };
    styleBtn(newNodeBtn_, 0xff1f6feb);
    styleBtn(compileBtn_, 0xff238636);
    styleBtn(saveLibBtn_, 0xff1f6feb);
    styleBtn(feedWavBtn_, 0xff0e7490);
    styleBtn(refBtn_, 0xff1f2937);
    styleBtn(editOutsideBtn_, 0xff1f2937);
    styleBtn(visToDatitBtn_, 0xff30363d);
    styleBtn(datitToVisBtn_, 0xff30363d);
    styleBtn(fileToolsBtn_, 0xff1f2937);
    styleBtn(syncDocsBtn_, 0xff1f2937);
    styleBtn(topOverflowBtn_, 0xff1f2937);
    addChildComponent(topOverflowBtn_);
    styleBtn(tabDiagBtn_);

    fileToolsBtn_.setTooltip("Create Node, Save to Library, Feed Audio & External Editor");
    fileToolsBtn_.onClick = [this]() {
        juce::PopupMenu m;
        m.addItem(1, "+ New Datit VM Node");
        m.addItem(2, "Save Current Code to Library...");
        m.addItem(3, "Feed Audio File (.wav/.aiff/.flac/.mp3)...");
        m.addItem(5, "Find & Replace... (Ctrl+F)");
        m.addItem(6, "Export as Custom C++ SDK Node...");
        m.addSeparator();
        m.addItem(4, "Edit in External Editor", true, watchingExternalFile_);
        juce::Component::SafePointer<DatitIdeComponent> safeThis(this);
        m.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&fileToolsBtn_), [safeThis](int r) {
            if (!safeThis || r <= 0) return;
            if (r == 1) safeThis->createNewDatitNode();
            else if (r == 2) safeThis->saveCurrentToLibrary();
            else if (r == 3) safeThis->triggerFeedWavDialog();
            else if (r == 4) safeThis->toggleEditOutside();
            else if (r == 5) safeThis->setFindBarVisible(true);
            else if (r == 6) safeThis->exportAsCustomCppSdkNode();
        });
    };

    syncDocsBtn_.setTooltip("AST <-> Code Sync & Datit Language Reference");
    syncDocsBtn_.onClick = [this]() {
        juce::PopupMenu m;
        m.addItem(1, "Visual Graph -> Datit Code");
        m.addItem(2, "Datit Code -> Visual Graph");
        m.addSeparator();
        m.addItem(3, "Show Datit Language Reference", true, showReference_);
        m.addItem(4, "Profile Line CPU (RT Overhead)", true, profilerEnabled_);
        juce::Component::SafePointer<DatitIdeComponent> safeThis(this);
        m.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&syncDocsBtn_), [safeThis](int r) {
            if (!safeThis || r <= 0) return;
            if (r == 1) safeThis->syncVisualToDatit();
            else if (r == 2) safeThis->syncDatitToVisual();
            else if (r == 3) safeThis->toggleReferenceDrawer();
            else if (r == 4) safeThis->toggleLineProfiler();
        });
    };

    topOverflowBtn_.setTooltip("More Datit IDE Actions");
    topOverflowBtn_.onClick = [this]() {
        juce::PopupMenu m;
        if (!fileToolsBtn_.isVisible()) m.addItem(1, "File & Tools...");
        if (!syncDocsBtn_.isVisible()) m.addItem(2, "Sync & Docs...");
        if (!autoCompileToggle_.isVisible()) m.addItem(3, "Toggle Live Compile", true, autoCompileToggle_.getToggleState());
        juce::Component::SafePointer<DatitIdeComponent> safeThis(this);
        m.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&topOverflowBtn_), [safeThis](int r) {
            if (!safeThis || r <= 0) return;
            if (r == 1) safeThis->fileToolsBtn_.triggerClick();
            else if (r == 2) safeThis->syncDocsBtn_.triggerClick();
            else if (r == 3) safeThis->autoCompileToggle_.triggerClick();
        });
    };
    styleBtn(tabAsmBtn_);
    styleBtn(tabCppBtn_);
    styleBtn(tabAnalyzerBtn_);
    styleBtn(modeCodeBtn_);
    styleBtn(modePatchBtn_);
    styleBtn(modeSplitBtn_);

    modeCodeBtn_.onClick = [this]() { setIdeViewMode(IdeViewMode::CodeOnly); };
    modePatchBtn_.onClick = [this]() { setIdeViewMode(IdeViewMode::PatchOnly); };
    modeSplitBtn_.onClick = [this]() { setIdeViewMode(IdeViewMode::Split); };
    refBtn_.onClick = [this]() { toggleReferenceDrawer(); };
    editOutsideBtn_.onClick = [this]() { toggleEditOutside(); };

    visualGraph_.onFocusSourceLine = [this](int line1Based) { jumpToSourceLine(line1Based); };
    visualGraph_.onSourceRewritten = [this](const std::string& newSrc) {
        if (newSrc == codeDoc_.getAllContent().toStdString())
            return;
        suppressAutoCompile_ = true;
        codeDoc_.replaceAllContent(newSrc);
        suppressAutoCompile_ = false;
        compileAndApply(true, false);
    };

    autoCompileToggle_.setToggleState(true, juce::dontSendNotification);
    autoCompileToggle_.setColour(juce::ToggleButton::textColourId, juce::Colour(0xffc9d1d9));
    addAndMakeVisible(autoCompileToggle_);

    newNodeBtn_.onClick = [this]() { createNewDatitNode(); };
    compileBtn_.onClick = [this]() { compileAndApply(true, true); };
    saveLibBtn_.onClick = [this]() { saveCurrentToLibrary(); };
    feedWavBtn_.onClick = [this]() { triggerFeedWavDialog(); };
    visToDatitBtn_.onClick = [this]() { syncVisualToDatit(); };
    datitToVisBtn_.onClick = [this]() { syncDatitToVisual(); };
    tabDiagBtn_.onClick = [this]() { setOutputTab(OutputTab::Diagnostics); };
    tabAsmBtn_.onClick  = [this]() { setOutputTab(OutputTab::Bytecode); };
    tabCppBtn_.onClick  = [this]() { setOutputTab(OutputTab::CppTranspile); };
    tabAnalyzerBtn_.onClick = [this]() { setOutputTab(OutputTab::DspAnalyzer); };

    findInput_.setTextToShowWhenEmpty("Find...", juce::Colour(0xff6e7681));
    replaceInput_.setTextToShowWhenEmpty("Replace with...", juce::Colour(0xff6e7681));
    findNextBtn_.onClick = [this]() {
        const auto needle = findInput_.getText();
        if (needle.isEmpty()) return;
        const auto full = codeDoc_.getAllContent();
        const int cur = codeEditor_.getCaretPos().getPosition();
        int idx = full.indexOfIgnoreCase(cur + 1, needle);
        if (idx < 0) idx = full.indexOfIgnoreCase(0, needle);
        if (idx >= 0) {
            codeEditor_.setHighlightedRegion(juce::Range<int>(idx, idx + needle.length()));
            codeEditor_.scrollToLine(juce::CodeDocument::Position(codeDoc_, idx).getLineNumber());
        }
    };
    replaceAllBtn_.onClick = [this]() {
        const auto needle = findInput_.getText();
        if (needle.isEmpty()) return;
        const auto updated = codeDoc_.getAllContent().replace(needle, replaceInput_.getText());
        codeDoc_.replaceAllContent(updated);
        compileAndApply(true);
    };
    findCloseBtn_.onClick = [this]() { setFindBarVisible(false); };
    addChildComponent(findInput_);
    addChildComponent(replaceInput_);
    addChildComponent(findNextBtn_);
    addChildComponent(replaceAllBtn_);
    addChildComponent(findCloseBtn_);
    addChildComponent(analyzerPanel_);

    autocompleteLabel_.setColour(juce::Label::textColourId, juce::Colour(0xff79c0ff));
    autocompleteLabel_.setFont(juce::FontOptions(12.0f));
    addAndMakeVisible(autocompleteLabel_);

    telemetryLabel_.setColour(juce::Label::textColourId, juce::Colour(0xff34d399));
    telemetryLabel_.setFont(juce::FontOptions(12.0f));
    telemetryLabel_.setJustificationType(juce::Justification::centredRight);
    telemetryLabel_.addMouseListener(this, false);
    addAndMakeVisible(telemetryLabel_);

    outputBox_.setMultiLine(true);
    outputBox_.setReadOnly(true);
    outputBox_.setScrollbarsShown(true);
    outputBox_.setFont(juce::FontOptions(juce::Font::getDefaultMonospacedFontName(), 12.5f, juce::Font::plain));
    outputBox_.setColour(juce::TextEditor::backgroundColourId, juce::Colour(0xff0d1117));
    outputBox_.setColour(juce::TextEditor::textColourId, juce::Colour(0xffc9d1d9));
    outputBox_.setColour(juce::TextEditor::outlineColourId, juce::Colour(0xff30363d));
    outputBox_.addMouseListener(this, false);
    addAndMakeVisible(outputBox_);

    setOutputTab(OutputTab::Diagnostics);
    setIdeViewMode(IdeViewMode::Split);
    refreshNodeList();
    if (selectedNodeId_ == 0) {
        const auto& starterTmpls = core::datit::DatitCompilerFrontend::starterTemplates();
        if (!starterTmpls.empty()) {
            suppressAutoCompile_ = true;
            codeDoc_.replaceAllContent(starterTmpls.front().source);
            suppressAutoCompile_ = false;
            compileAndApply(false);
        }
    }
    startTimerHz(10);
}

DatitIdeComponent::~DatitIdeComponent()
{
    stopTimer();
    setActiveNodeProfiling(false);
    outputBox_.removeMouseListener(this);
    telemetryLabel_.removeMouseListener(this);
    codeEditor_.removeMouseListener(this);
    codeEditor_.removeKeyListener(this);
    codeDoc_.removeListener(this);
}

void DatitIdeComponent::codeDocumentTextInserted(const juce::String&, int)
{
    if (!suppressAutoCompile_) {
        pendingCompile_ = true;
        pendingCountdownTicks_ = 3;
    }
    updateAutocompleteHint();
}

void DatitIdeComponent::codeDocumentTextDeleted(int, int)
{
    if (!suppressAutoCompile_) {
        pendingCompile_ = true;
        pendingCountdownTicks_ = 3;
    }
    updateAutocompleteHint();
}

bool DatitIdeComponent::keyPressed(const juce::KeyPress& key, juce::Component*)
{
    if (key.getModifiers().isCommandDown() && key.getKeyCode() == juce::KeyPress::returnKey) {
        completionPopup_.setVisible(false);
        compileAndApply(true, true);
        return true;
    }
    if (key.getModifiers().isCommandDown() && key.getKeyCode() == juce::KeyPress::spaceKey) {
        showCompletionPopup(true);
        return true;
    }
    if (completionPopup_.isVisible()) {
        if (key.getKeyCode() == juce::KeyPress::upKey) {
            completionPopup_.moveSelection(-1);
            return true;
        }
        if (key.getKeyCode() == juce::KeyPress::downKey) {
            completionPopup_.moveSelection(1);
            return true;
        }
        if (key.getKeyCode() == juce::KeyPress::escapeKey) {
            completionPopup_.setVisible(false);
            return true;
        }
        if (key.getKeyCode() == juce::KeyPress::tabKey
            || (key.getKeyCode() == juce::KeyPress::returnKey && !key.getModifiers().isCommandDown()))
        {
            if (const auto sel = completionPopup_.selectedItem()) {
                acceptCompletion(*sel);
                return true;
            }
        }
    }
    if (key.getModifiers().isCommandDown() && (key.getKeyCode() == 'F' || key.getKeyCode() == 'f' || key.getKeyCode() == 'H' || key.getKeyCode() == 'h')) {
        setFindBarVisible(!findBarVisible_);
        return true;
    }
    return false;
}

void DatitIdeComponent::timerCallback()
{
    if (pendingCompile_ && autoCompileToggle_.getToggleState()) {
        if (--pendingCountdownTicks_ <= 0) {
            pendingCompile_ = false;
            compileAndApply(true);
        }
    }
    if (watchingExternalFile_)
        pollExternalFileWatcher();
    if (isShowing() && profilerEnabled_)
        pollLineProfiler();

    updateTelemetryDisplay();
    const int caretLine = codeEditor_.getCaretPos().getLineNumber() + 1;
    if (caretLine != lastCaretLine_) {
        lastCaretLine_ = caretLine;
        visualGraph_.highlightLineFromEditor(caretLine);
    }
}

void DatitIdeComponent::refreshNodeList()
{
    std::vector<std::pair<uint64_t, std::string>> items;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        for (const auto& nm : processor_.patchDocument().nodes()) {
            if (nm.typeId == "datit.vm")
                items.emplace_back(nm.id, nm.label);
        }
    }

    datitNodeIds_.clear();
    nodeSelector_.clear(juce::dontSendNotification);

    int itemIdx = 1;
    int selectedIdx = 0;
    for (const auto& [nid, label] : items) {
        datitNodeIds_.push_back(nid);
        nodeSelector_.addItem("Node #" + juce::String(nid) + " (" + label + ")", itemIdx);
        if (nid == selectedNodeId_) selectedIdx = itemIdx;
        ++itemIdx;
    }
    if (!datitNodeIds_.empty()) {
        if (selectedIdx == 0) {
            selectedIdx = 1;
            selectedNodeId_ = datitNodeIds_[0];
        }
        nodeSelector_.setSelectedId(selectedIdx, juce::dontSendNotification);
        loadSourceFromSelectedNode();
    } else {
        selectedNodeId_ = 0;
        setActiveNodeProfiling(false);
    }
}

void DatitIdeComponent::focusNode(uint64_t nodeId)
{
    selectedNodeId_ = nodeId;
    refreshNodeList();
}

void DatitIdeComponent::loadSourceFromSelectedNode()
{
    if (selectedNodeId_ == 0) return;
    std::string src;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        if (const auto* nm = processor_.patchDocument().findNodeRecursive(selectedNodeId_)) {
            if (nm->state.is_object() && nm->state.contains("source") && nm->state["source"].is_string())
                src = nm->state["source"].get<std::string>();
            else if (nm->processor)
                src = std::string(nm->processor->getProgramSource());
        }
    }
    if (!src.empty()) {
        suppressAutoCompile_ = true;
        codeDoc_.replaceAllContent(src);
        suppressAutoCompile_ = false;
        compileAndApply(false);
    }
    setActiveNodeProfiling(isShowing() && profilerEnabled_);
}

void DatitIdeComponent::createNewDatitNode()
{
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        auto& doc = processor_.patchDocument();
        selectedNodeId_ = doc.addNode(processor_.registry(), "datit.vm", 360.0f, 200.0f, true);
        if (auto* nm = doc.findNode(selectedNodeId_)) {
            nm->state = nlohmann::json{{"source", codeDoc_.getAllContent().toStdString()}};
            if (nm->processor)
                nm->processor->setProgramSource(nm->state["source"].get<std::string>());
        }
    }
    processor_.recompileGraph();
    refreshNodeList();
    if (onPatchMutated) onPatchMutated();
}

void DatitIdeComponent::compileAndApply(bool applyToProcessor, bool resetNodeStateFirst)
{
    const std::string src = codeDoc_.getAllContent().toStdString();
    const auto compiled = core::datit::DatitCompiler::compile(src);
    lastCompileOk_ = compiled.success;

    if (compiled.success) {
        const auto tx = core::datit::DatitCppTranspiler::transpileSource(src);
        const auto& opt = compiled.bytecode->optStats;
        const int32_t savedOps = static_cast<int32_t>(opt.originalOpCount) - static_cast<int32_t>(opt.finalOpCount);
        std::string optSummary;
        if (opt.originalOpCount > 0) {
            optSummary = ", opt: " + std::to_string(savedOps >= 0 ? -savedOps : 0) + " ops ("
                       + std::to_string(opt.constantsFolded) + " folded, "
                       + std::to_string(opt.strengthReduced) + " reduced, "
                       + std::to_string(opt.cseEliminated) + " cse)";
        }
        const uint32_t reportedPdc = compiled.bytecode->hasExplicitLatency
            ? compiled.bytecode->evaluatedConstantLatency
            : compiled.bytecode->spectralMaxLatencySamples;
        cachedDiagnostics_ = compiled.diagnostics.warningCount() > 0
            ? ("Compiled cleanly with warnings:\n" + compiled.diagnostics.format(src))
            : ("OK — Ready (" + std::to_string(compiled.bytecode->code.size()) + " instructions" + optSummary + ", OS="
               + std::to_string(compiled.bytecode->meta.oversampleFactor) + "x, Z1="
               + std::to_string(compiled.bytecode->numZ1Slots) + " slots, PDC="
               + std::to_string(reportedPdc) + " spl)\n");
        cachedAsm_ = compiled.disassembly;
        cachedCpp_ = tx.success ? tx.cppCode : "// Transpile failed";
        lastCompiledProgram_ = compiled.bytecode;
        analyzerPanel_.analyzeProgram(lastCompiledProgram_, src, processor_.currentSampleRateHz());

        if (applyToProcessor && selectedNodeId_ != 0) {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            if (auto* nm = processor_.patchDocument().findNodeRecursive(selectedNodeId_)) {
                if (!nm->state.is_object())
                    nm->state = nlohmann::json::object();
                nm->state["source"] = src;
                if (auto* vmNode = dynamic_cast<nodes::DatitVmNode*>(nm->processor.get())) {
                    vmNode->setProgramSource(src);
                    if (resetNodeStateFirst) vmNode->resetProgramState();
                    vmNode->setProfilingEnabled(isShowing() && profilerEnabled_);
                } else if (nm->processor) {
                    nm->processor->setProgramSource(src);
                }
            }
        }
    } else {
        cachedDiagnostics_ = compiled.diagnostics.format(src);
        cachedAsm_ = "; Fix compile errors to view disassembly.";
        cachedCpp_ = "// Fix compile errors to generate C++20 code.";
    }

    setOutputTab(activeOutputTab_);
    visualGraph_.rebuildFromSource(src);
    updateTelemetryDisplay();
    const int caretLine = codeEditor_.getCaretPos().getLineNumber() + 1;
    if (caretLine != lastCaretLine_) {
        lastCaretLine_ = caretLine;
        visualGraph_.highlightLineFromEditor(caretLine);
    }
}

void DatitIdeComponent::populateTemplateSelector()
{
    templateSelector_.clear(juce::dontSendNotification);
    userLibSources_.clear();

    const auto& v1Templates = core::datit::DatitCompilerFrontend::starterTemplates();
    const auto& v2Showcase = nodes::allDatitV2ShowcasePrograms();
    const auto& lib73 = model::McpDocsIndex::datit73Programs();
    int tmplItemId = 1;
    for (size_t i = 0; i < v1Templates.size(); ++i)
        templateSelector_.addItem(v1Templates[i].name, tmplItemId++);
    templateSelector_.addSeparator();
    const int v2BaseId = tmplItemId;
    for (size_t i = 0; i < v2Showcase.size(); ++i)
        templateSelector_.addItem(v2Showcase[i].name, tmplItemId++);
    templateSelector_.addSeparator();
    const int lib73BaseId = tmplItemId;
    for (size_t i = 0; i < lib73.size(); ++i)
        templateSelector_.addItem("[" + lib73[i].category + "] " + lib73[i].name, tmplItemId++);

    const juce::File libDir = juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
        .getChildFile("Plugit")
        .getChildFile("datit_library");
    const int userBaseId = tmplItemId;
    if (libDir.isDirectory()) {
        auto files = libDir.findChildFiles(juce::File::findFiles, false, "*.datit");
        files.sort();
        if (!files.isEmpty())
            templateSelector_.addSeparator();
        for (const auto& f : files) {
            const std::string body = f.loadFileAsString().toStdString();
            if (body.empty()) continue;
            juce::String title = f.getFileNameWithoutExtension();
            juce::String cat = "User Library";
            const juce::File metaFile = f.withFileExtension(".json");
            if (metaFile.existsAsFile()) {
                try {
                    const auto j = nlohmann::json::parse(metaFile.loadFileAsString().toStdString());
                    if (j.is_object()) {
                        if (j.contains("name") && j["name"].is_string() && !j["name"].get<std::string>().empty())
                            title = juce::String(j["name"].get<std::string>());
                        if (j.contains("category") && j["category"].is_string() && !j["category"].get<std::string>().empty())
                            cat = juce::String(j["category"].get<std::string>());
                    }
                } catch (...) {}
            }
            userLibSources_.push_back(body);
            templateSelector_.addItem("[User / " + cat + "] " + title, tmplItemId++);
        }
    }

    templateSelector_.onChange = [this, v2BaseId, lib73BaseId, userBaseId]() {
        const int id = templateSelector_.getSelectedId();
        if (id <= 0) return;
        const auto& tmpls = core::datit::DatitCompilerFrontend::starterTemplates();
        const auto& v2s = nodes::allDatitV2ShowcasePrograms();
        const auto& libs = model::McpDocsIndex::datit73Programs();
        std::string chosen;
        if (id < v2BaseId && static_cast<size_t>(id - 1) < tmpls.size())
            chosen = tmpls[static_cast<size_t>(id - 1)].source;
        else if (id >= v2BaseId && id < lib73BaseId && static_cast<size_t>(id - v2BaseId) < v2s.size())
            chosen = v2s[static_cast<size_t>(id - v2BaseId)].source;
        else if (id >= lib73BaseId && id < userBaseId && static_cast<size_t>(id - lib73BaseId) < libs.size())
            chosen = libs[static_cast<size_t>(id - lib73BaseId)].source;
        else if (id >= userBaseId && static_cast<size_t>(id - userBaseId) < userLibSources_.size())
            chosen = userLibSources_[static_cast<size_t>(id - userBaseId)];
        if (!chosen.empty()) {
            suppressAutoCompile_ = true;
            codeDoc_.replaceAllContent(chosen);
            suppressAutoCompile_ = false;
            compileAndApply(true, true);
        }
    };
}

void DatitIdeComponent::saveCurrentToLibrary()
{
    const std::string src = codeDoc_.getAllContent().toStdString();
    const auto compiled = core::datit::DatitCompiler::compile(src);
    std::string rawTitle = (compiled.success && compiled.bytecode && !compiled.bytecode->meta.name.empty())
        ? compiled.bytecode->meta.name
        : ("datit_preset_" + std::to_string(selectedNodeId_));
    std::string rawCat = (compiled.success && compiled.bytecode && !compiled.bytecode->meta.category.empty())
        ? compiled.bytecode->meta.category
        : "Custom";
    std::string safeName;
    for (char c : rawTitle) {
        const auto uc = static_cast<unsigned char>(c);
        safeName.push_back((std::isalnum(uc) || c == '-' || c == '_') ? c : '_');
    }
    if (safeName.empty()) safeName = "datit_preset";

    const juce::File libDir = juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
        .getChildFile("Plugit")
        .getChildFile("datit_library");
    libDir.createDirectory();
    const juce::File outFile = libDir.getChildFile(safeName + ".datit");
    const juce::File metaFile = libDir.getChildFile(safeName + ".json");
    nlohmann::json meta = {
        {"name", rawTitle},
        {"category", rawCat},
        {"savedAt", juce::Time::getCurrentTime().toISO8601(true).toStdString()},
        {"latencySamples", (compiled.success && compiled.bytecode) ? compiled.bytecode->evaluatedConstantLatency : 0u}
    };
    const bool ok = outFile.replaceWithText(src);
    if (ok) {
        metaFile.replaceWithText(meta.dump(2));
        populateTemplateSelector();
        autocompleteLabel_.setText("Saved to Datit Library: " + outFile.getFileName(), juce::dontSendNotification);
    } else {
        autocompleteLabel_.setText("Failed saving Datit preset to " + outFile.getFullPathName(), juce::dontSendNotification);
    }
}

void DatitIdeComponent::syncVisualToDatit()
{
    model::DatitSyncReport rep;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        rep = model::DatitAstSync::exportGraphToDatit(processor_.patchDocument());
    }
    if (rep.success) {
        suppressAutoCompile_ = true;
        codeDoc_.replaceAllContent(rep.datitSource);
        suppressAutoCompile_ = false;
        compileAndApply(false);
        if (!rep.warnings.empty()) {
            std::string warnHeader = "Synced " + std::to_string(rep.nodesSynced) + " visual nodes:\n";
            for (const auto& w : rep.warnings) warnHeader += "  * " + w + "\n";
            cachedDiagnostics_ = warnHeader + "\n" + cachedDiagnostics_;
            setOutputTab(OutputTab::Diagnostics);
        }
    }
}

void DatitIdeComponent::syncDatitToVisual()
{
    const std::string src = codeDoc_.getAllContent().toStdString();
    model::DatitSyncReport rep;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        rep = model::DatitAstSync::importDatitToGraph(src, processor_.patchDocument(), processor_.registry(), true);
    }
    if (rep.success) {
        processor_.recompileGraph();
        if (onPatchMutated) onPatchMutated();
        cachedDiagnostics_ = "Synthesized " + std::to_string(rep.nodesSynced) + " visual nodes & "
                           + std::to_string(rep.cablesSynced) + " cables cleanly.";
        setOutputTab(OutputTab::Diagnostics);
    } else if (!rep.warnings.empty()) {
        cachedDiagnostics_ = rep.warnings.front();
        setOutputTab(OutputTab::Diagnostics);
    }
}

void DatitIdeComponent::updateAutocompleteHint()
{
    if (watchingExternalFile_)
        return;
    const auto caret = codeEditor_.getCaretPos();
    const juce::String lineText = caret.getLineText();
    const int col = caret.getIndexInLine();
    std::string prefix;
    for (int i = col - 1; i >= 0 && isIdentBodyCh(lineText[i]); --i)
        prefix.insert(prefix.begin(), static_cast<char>(lineText[i]));

    if (prefix.size() < 2) {
        completionPopup_.setVisible(false);
        autocompleteLabel_.setText("Ctrl+Space: Autocomplete  |  Ctrl+Enter: Run & Reset  |  v2: spectral, shared data, feed, latency", juce::dontSendNotification);
        return;
    }

    if (!suppressAutoCompile_)
        showCompletionPopup(false);

    std::ostringstream os;
    int shown = 0;
    for (const auto& entry : DatitCompletionCatalog::queryPrefix(prefix, 3)) {
        if (shown > 0) os << "  |  ";
        os << entry.signature << " (" << entry.summary << ")";
        ++shown;
    }
    autocompleteLabel_.setText(shown > 0 ? os.str() : ("Symbol: " + prefix), juce::dontSendNotification);
}

void DatitIdeComponent::showCompletionPopup(bool forceAll)
{
    const auto caret = codeEditor_.getCaretPos();
    const juce::String lineText = caret.getLineText();
    const int col = caret.getIndexInLine();
    std::string prefix;
    for (int i = col - 1; i >= 0 && isIdentBodyCh(lineText[i]); --i)
        prefix.insert(prefix.begin(), static_cast<char>(lineText[i]));

    if (!forceAll && prefix.size() < 2) {
        completionPopup_.setVisible(false);
        return;
    }

    auto matches = DatitCompletionCatalog::queryPrefix(prefix, 8);
    if (matches.empty() || (!forceAll && matches.size() == 1 && matches[0].name == prefix)) {
        completionPopup_.setVisible(false);
        return;
    }

    completionPopup_.setItems(std::move(matches));
    const auto charRect = codeEditor_.getCharacterBounds(caret);
    const auto editorTopLeft = codeEditor_.getPosition();
    const int px = std::clamp(editorTopLeft.x + charRect.getX(),
                              8, std::max(8, getWidth() - completionPopup_.getWidth() - 8));
    int py = editorTopLeft.y + charRect.getBottom() + 2;
    if (py + completionPopup_.getHeight() > codeEditor_.getBottom())
        py = std::max(8, editorTopLeft.y + charRect.getY() - completionPopup_.getHeight() - 2);
    completionPopup_.setTopLeftPosition(px, py);
    completionPopup_.setVisible(true);
    completionPopup_.toFront(false);
}

void DatitIdeComponent::acceptCompletion(const DatitCompletionEntry& entry)
{
    const auto caret = codeEditor_.getCaretPos();
    const juce::String lineText = caret.getLineText();
    const int col = caret.getIndexInLine();
    int startCol = col;
    while (startCol > 0 && isIdentBodyCh(lineText[startCol - 1]))
        --startCol;

    const juce::CodeDocument::Position startPos(codeDoc_, caret.getLineNumber(), startCol);
    const juce::CodeDocument::Position endPos(codeDoc_, caret.getLineNumber(), col);
    const bool nextIsParen = (col < lineText.length() && lineText[col] == '(');
    juce::String insertText(entry.name);
    if (entry.isFunction && !nextIsParen)
        insertText += "(";

    codeDoc_.replaceSection(startPos.getPosition(), endPos.getPosition(), insertText);
    codeEditor_.moveCaretTo(juce::CodeDocument::Position(codeDoc_, caret.getLineNumber(), startCol + insertText.length()), false);
    completionPopup_.setVisible(false);
    codeEditor_.grabKeyboardFocus();
}

void DatitIdeComponent::hideHoverTooltip()
{
    if (hoverTooltip_.isVisible())
        hoverTooltip_.setVisible(false);
}

void DatitIdeComponent::mouseMove(const juce::MouseEvent& e)
{
    if (e.eventComponent != &codeEditor_) {
        hideHoverTooltip();
        return;
    }
    const auto pos = codeEditor_.getPositionAt(e.getPosition().x, e.getPosition().y);
    const juce::String lineText = pos.getLineText();
    const int col = pos.getIndexInLine();
    if (col < 0 || col >= lineText.length() || !isIdentBodyCh(lineText[col])) {
        hideHoverTooltip();
        return;
    }
    int left = col;
    int right = col;
    while (left > 0 && isIdentBodyCh(lineText[left - 1])) --left;
    while (right + 1 < lineText.length() && isIdentBodyCh(lineText[right + 1])) ++right;
    const std::string word = lineText.substring(left, right + 1).toStdString();
    if (const auto match = DatitCompletionCatalog::findExact(word)) {
        hoverTooltip_.setEntry(*match);
        const auto edPos = codeEditor_.getPosition();
        const int tx = std::clamp(edPos.x + e.getPosition().x + 8, 8, std::max(8, getWidth() - hoverTooltip_.getWidth() - 8));
        int ty = edPos.y + e.getPosition().y - hoverTooltip_.getHeight() - 8;
        if (ty < 8)
            ty = edPos.y + e.getPosition().y + 18;
        hoverTooltip_.setTopLeftPosition(tx, ty);
        hoverTooltip_.setVisible(true);
        hoverTooltip_.toFront(false);
    } else {
        hideHoverTooltip();
    }
}

void DatitIdeComponent::mouseExit(const juce::MouseEvent& e)
{
    if (e.eventComponent == &codeEditor_)
        hideHoverTooltip();
}

void DatitIdeComponent::paint(juce::Graphics& g)
{
    g.fillAll(juce::Colour(0xff0d131a));
}

void DatitIdeComponent::resized()
{
    auto area = getLocalBounds().reduced(8);
    auto topBar = area.removeFromTop(34);

    // Hide individual secondary buttons (grouped into File & Tools / Sync & Docs dropdowns)
    juce::Component* hiddenSecondary[] = {
        &newNodeBtn_, &saveLibBtn_, &feedWavBtn_, &refBtn_,
        &editOutsideBtn_, &visToDatitBtn_, &datitToVisBtn_
    };
    for (auto* c : hiddenSecondary) c->setVisible(false);

    juce::Component* topItems[] = {
        &modeCodeBtn_, &modePatchBtn_, &modeSplitBtn_,
        &nodeSelector_, &templateSelector_,
        &compileBtn_, &autoCompileToggle_, &fileToolsBtn_, &syncDocsBtn_
    };
    const std::vector<int> topWidths = {58, 60, 56, 152, 162, 56, 56, 102, 104};
    const auto solvedTop = LayoutMetrics::layoutHorizontalRowWithOverflow(topBar, topWidths, 8, 34);
    for (size_t i = 0; i < topWidths.size(); ++i) {
        const auto& rb = solvedTop.visibleBounds[i];
        topItems[i]->setVisible(!rb.isEmpty());
        if (!rb.isEmpty()) topItems[i]->setBounds(rb);
    }
    topOverflowBtn_.setVisible(solvedTop.overflowCount > 0);
    if (solvedTop.overflowCount > 0)
        topOverflowBtn_.setBounds(solvedTop.overflowButtonBounds);

    area.removeFromTop(6);
    if (findBarVisible_) {
        auto fBar = area.removeFromTop(26);
        findCloseBtn_.setVisible(true);
        findCloseBtn_.setBounds(fBar.removeFromRight(26));
        fBar.removeFromRight(4);
        replaceAllBtn_.setVisible(true);
        replaceAllBtn_.setBounds(fBar.removeFromRight(78));
        fBar.removeFromRight(4);
        findNextBtn_.setVisible(true);
        findNextBtn_.setBounds(fBar.removeFromRight(52));
        fBar.removeFromRight(6);
        const int halfF = std::max(60, (fBar.getWidth() - 6) / 2);
        findInput_.setVisible(true);
        findInput_.setBounds(fBar.removeFromLeft(halfF));
        fBar.removeFromLeft(6);
        replaceInput_.setVisible(true);
        replaceInput_.setBounds(fBar);
        area.removeFromTop(6);
    } else {
        findInput_.setVisible(false);
        replaceInput_.setVisible(false);
        findNextBtn_.setVisible(false);
        replaceAllBtn_.setVisible(false);
        findCloseBtn_.setVisible(false);
    }
    auto bottomBar = area.removeFromBottom(20);
    telemetryLabel_.setBounds(bottomBar.removeFromRight(std::min(340, bottomBar.getWidth() / 2)));
    autocompleteLabel_.setBounds(bottomBar);
    area.removeFromBottom(4);

    lastMainAreaH_ = std::max(1, area.getHeight());
    constexpr int kDiagDividerH = 8;
    const int minEditorH = std::min(120, std::max(40, area.getHeight() / 2));
    const int maxDiagH = std::max(60, area.getHeight() - minEditorH - kDiagDividerH);
    const int minDiagH = std::min(96, maxDiagH);
    const int desiredDiagH = static_cast<int>(std::lround(static_cast<float>(lastMainAreaH_) * diagHeightRatio_));
    const int diagH = std::clamp(desiredDiagH, minDiagH, maxDiagH);
    auto diagPane = area.removeFromBottom(diagH);
    diagDivider_.setBounds(area.removeFromBottom(kDiagDividerH));
    diagDivider_.setVisible(true);
    auto tabRow = diagPane.removeFromTop(26);
    constexpr int kTabGap = 6;
    const int tw = std::min(136, std::max(40, (tabRow.getWidth() - kTabGap * 3) / 4));
    tabDiagBtn_.setBounds(tabRow.removeFromLeft(tw));
    tabRow.removeFromLeft(kTabGap);
    tabAsmBtn_.setBounds(tabRow.removeFromLeft(tw));
    tabRow.removeFromLeft(kTabGap);
    tabCppBtn_.setBounds(tabRow.removeFromLeft(tw));
    tabRow.removeFromLeft(kTabGap);
    tabAnalyzerBtn_.setBounds(tabRow.removeFromLeft(std::min(tw, tabRow.getWidth())));
    diagPane.removeFromTop(5);
    outputBox_.setBounds(diagPane);
    analyzerPanel_.setBounds(diagPane);

    if (showReference_) {
        referenceDrawer_.setBounds(area.removeFromRight(std::min(300, area.getWidth() / 3)));
        area.removeFromRight(6);
    }

    const int profW = profilerEnabled_ ? 68 : 0;
    if (viewMode_ == IdeViewMode::CodeOnly) {
        profilerStrip_.setVisible(profilerEnabled_);
        if (profilerEnabled_) profilerStrip_.setBounds(area.removeFromRight(profW));
        codeEditor_.setBounds(area);
        codeGraphDivider_.setVisible(false);
        codeGraphDivider_.setBounds({});
    } else if (viewMode_ == IdeViewMode::PatchOnly) {
        profilerStrip_.setVisible(false);
        visualGraph_.setBounds(area);
        codeGraphDivider_.setVisible(false);
        codeGraphDivider_.setBounds({});
    } else {
        constexpr int kSplitDividerW = 8;
        const int availW = std::max(0, area.getWidth() - kSplitDividerW);
        lastSplitAreaW_ = std::max(1, availW);
        const int minPaneW = std::min(180, availW / 3);
        const int leftW = std::clamp(static_cast<int>(std::lround(static_cast<float>(availW) * splitRatio_)),
                                     minPaneW,
                                     std::max(minPaneW, availW - minPaneW));
        auto codeSlice = area.removeFromLeft(leftW);
        profilerStrip_.setVisible(profilerEnabled_);
        if (profilerEnabled_) profilerStrip_.setBounds(codeSlice.removeFromRight(profW));
        codeEditor_.setBounds(codeSlice);
        codeGraphDivider_.setBounds(area.removeFromLeft(kSplitDividerW));
        codeGraphDivider_.setVisible(true);
        visualGraph_.setBounds(area);
    }
}

} // namespace plugit::editor
