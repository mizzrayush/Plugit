#include "plugit/editor/InlineDatitNodeView.h"
#include "plugit/core/datit/DatitCompiler.h"
#include "plugit/editor/PlugitLookAndFeel.h"
#include "plugit/model/McpDocsIndex.h"
#include "plugit/nodes/DatitV2Programs.h"
#include "plugit/nodes/DatitVmNode.h"
#include <algorithm>
#include <array>

namespace plugit::editor {

void InlineDatitNodeView::ScopeStrip::paint(juce::Graphics& g)
{
    const auto r = getLocalBounds().toFloat();
    g.setColour(juce::Colour(0xff060a0f));
    g.fillRoundedRectangle(r, 4.0f);
    g.setColour(juce::Colour(0x28ffffff));
    g.drawRoundedRectangle(r, 4.0f, 1.0f);

    g.setColour(juce::Colour(0x18ffffff));
    g.drawHorizontalLine(static_cast<int>(r.getCentreY()), r.getX() + 2.0f, r.getRight() - 2.0f);

    std::array<float, 128> buf{};
    size_t got = 0;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        if (const auto* nm = processor_.patchDocument().findNodeRecursive(nodeId_); nm && nm->processor)
            got = nm->processor->readScopePreview(buf);
    }
    if (got > 1) {
        juce::Path p;
        for (size_t i = 0; i < got; ++i) {
            const float x = r.getX() + 4.0f + (static_cast<float>(i) / static_cast<float>(got - 1)) * (r.getWidth() - 8.0f);
            const float y = r.getCentreY() - std::clamp(buf[i], -1.0f, 1.0f) * (r.getHeight() * 0.42f);
            if (i == 0) p.startNewSubPath(x, y);
            else p.lineTo(x, y);
        }
        g.setColour(juce::Colour(0xff34d399).withAlpha(0.28f));
        g.strokePath(p, juce::PathStrokeType(3.5f));
        g.setColour(juce::Colour(0xff34d399));
        g.strokePath(p, juce::PathStrokeType(1.4f));
    }
}

InlineDatitNodeView::InlineDatitNodeView(runtime::PlugitAudioProcessor& processor, uint64_t nodeId)
    : processor_(processor)
    , nodeId_(nodeId)
    , scopeStrip_(processor, nodeId)
    , codeEditor_(codeDoc_, &tokeniser_)
    , visualGraph_(processor.registry())
{
    setOpaque(true);
    addAndMakeVisible(scopeStrip_);

    auto styleBtn = [](juce::TextButton& b, uint32_t bg = 0xff161f29u, uint32_t fg = 0xffe2e8f0u) {
        b.setColour(juce::TextButton::buttonColourId, juce::Colour(bg));
        b.setColour(juce::TextButton::textColourOffId, juce::Colour(fg));
    };
    styleBtn(newBtn_);
    styleBtn(runBtn_, 0xff0d473au, 0xff6ee7b7u);
    styleBtn(examplesBtn_);
    styleBtn(popOutBtn_, 0xff112e3du, 0xff38bdf8u);
    styleBtn(collapseBtn_);

    newBtn_.onClick = [this]() {
        const std::string starter =
            "param cutoff = 1800 (40 .. 12000);\n"
            "out1 = lowpass(in1, cutoff);\n"
            "out2 = lowpass(in2, cutoff);\n";
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            processor_.patchDocument().commitHistoryCheckpoint("Reset Inline Datit Code");
        }
        suppressDocSync_ = true;
        codeDoc_.replaceAllContent(starter);
        suppressDocSync_ = false;
        compileAndApply(true, false);
    };
    runBtn_.onClick = [this]() { compileAndApply(false, true); };
    examplesBtn_.onClick = [this]() { showExamplesMenu(); };
    popOutBtn_.onClick = [this]() { if (onPopOutToIde) onPopOutToIde(nodeId_); };
    collapseBtn_.onClick = [this]() { if (onCollapseRequested) onCollapseRequested(nodeId_); };

    addAndMakeVisible(newBtn_);
    addAndMakeVisible(runBtn_);
    addAndMakeVisible(examplesBtn_);
    addAndMakeVisible(popOutBtn_);
    addAndMakeVisible(collapseBtn_);

    statusLbl_.setFont(juce::FontOptions(9.5f, juce::Font::bold));
    statusLbl_.setColour(juce::Label::textColourId, juce::Colour(0xff34d399));
    statusLbl_.setJustificationType(juce::Justification::centredRight);
    addAndMakeVisible(statusLbl_);

    codeEditor_.setColour(juce::CodeEditorComponent::backgroundColourId, juce::Colour(0xff080c12));
    codeEditor_.setColour(juce::CodeEditorComponent::defaultTextColourId, juce::Colour(0xffe2e8f0));
    codeEditor_.setColour(juce::CodeEditorComponent::lineNumberBackgroundId, juce::Colour(0xff0c121a));
    codeEditor_.setColour(juce::CodeEditorComponent::lineNumberTextId, juce::Colour(0xff64748b));
    codeEditor_.setColourScheme(tokeniser_.getDefaultColourScheme());
    codeEditor_.setFont(juce::FontOptions(juce::Font::getDefaultMonospacedFontName(), 11.2f, juce::Font::plain));
    codeDoc_.addListener(this);
    addAndMakeVisible(codeEditor_);

    visualGraph_.onFocusSourceLine = [this](int line1) {
        const juce::CodeDocument::Position pos(codeDoc_, std::max(0, line1 - 1), 0);
        codeEditor_.moveCaretTo(pos, false);
        codeEditor_.grabKeyboardFocus();
    };
    visualGraph_.onSourceRewritten = [this](const std::string& nextSrc) {
        if (nextSrc == codeDoc_.getAllContent().toStdString())
            return;
        suppressDocSync_ = true;
        codeDoc_.replaceAllContent(nextSrc);
        suppressDocSync_ = false;
        compileAndApply(false, true);
    };
    addAndMakeVisible(visualGraph_);

    syncFromModelIfNeeded();
    startTimerHz(20);
}

InlineDatitNodeView::~InlineDatitNodeView()
{
    stopTimer();
    codeDoc_.removeListener(this);
}

void InlineDatitNodeView::syncFromModelIfNeeded()
{
    std::string modelSrc;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        if (const auto* nm = processor_.patchDocument().findNodeRecursive(nodeId_)) {
            if (nm->state.is_object() && nm->state.contains("source") && nm->state["source"].is_string())
                modelSrc = nm->state["source"].get<std::string>();
            else if (nm->processor)
                modelSrc = std::string(nm->processor->getProgramSource());
        }
    }
    if (modelSrc != lastSyncedSource_) {
        lastSyncedSource_ = modelSrc;
        suppressDocSync_ = true;
        codeDoc_.replaceAllContent(modelSrc);
        suppressDocSync_ = false;
        visualGraph_.rebuildFromSource(modelSrc);
    }
}

void InlineDatitNodeView::codeDocumentTextInserted(const juce::String&, int)
{
    if (suppressDocSync_) return;
    pendingDebouncedCompile_ = true;
    debounceCountdownTicks_ = 6; // ~300ms
}

void InlineDatitNodeView::codeDocumentTextDeleted(int, int)
{
    if (suppressDocSync_) return;
    pendingDebouncedCompile_ = true;
    debounceCountdownTicks_ = 6;
}

void InlineDatitNodeView::timerCallback()
{
    if (!isVisible())
        return;
    scopeStrip_.repaint();
    if (pendingDebouncedCompile_) {
        if (--debounceCountdownTicks_ <= 0) {
            pendingDebouncedCompile_ = false;
            compileAndApply(false, false);
        }
    }
}

void InlineDatitNodeView::compileAndApply(bool resetState, bool recordUndo)
{
    const std::string src = codeDoc_.getAllContent().toStdString();
    const auto compiled = core::datit::DatitCompiler::compile(src);
    if (!compiled.success) {
        statusLbl_.setText("ERR", juce::dontSendNotification);
        statusLbl_.setColour(juce::Label::textColourId, juce::Colour(0xfff87171));
        return;
    }

    statusLbl_.setText(juce::String(compiled.bytecode->code.size()) + " ops", juce::dontSendNotification);
    statusLbl_.setColour(juce::Label::textColourId, juce::Colour(0xff34d399));
    lastSyncedSource_ = src;

    bool needGraphRecompile = false;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        if (recordUndo)
            processor_.patchDocument().commitHistoryCheckpoint("Edit Inline Datit Code");
        if (auto* nm = processor_.patchDocument().findNodeRecursive(nodeId_)) {
            const size_t prevPorts = nm->processor ? nm->processor->getPorts().size() : 0u;
            const size_t prevParams = nm->processor ? nm->processor->getParameters().size() : 0u;
            if (!nm->state.is_object())
                nm->state = nlohmann::json::object();
            nm->state["source"] = src;
            if (auto* vm = dynamic_cast<nodes::DatitVmNode*>(nm->processor.get())) {
                vm->setProgramSource(src);
                if (resetState) vm->resetProgramState();
            } else if (nm->processor) {
                nm->processor->setProgramSource(src);
            }
            const size_t nextPorts = nm->processor ? nm->processor->getPorts().size() : 0u;
            const size_t nextParams = nm->processor ? nm->processor->getParameters().size() : 0u;
            needGraphRecompile = (nextPorts != prevPorts || nextParams != prevParams);
        }
    }
    visualGraph_.rebuildFromSource(src);
    if (needGraphRecompile)
        processor_.recompileGraph();
    if (onGraphOrSourceChanged)
        onGraphOrSourceChanged();
}

void InlineDatitNodeView::showExamplesMenu()
{
    const auto& v1 = core::datit::DatitCompilerFrontend::starterTemplates();
    const auto& v2 = nodes::allDatitV2ShowcasePrograms();
    juce::PopupMenu m;
    int id = 1;
    std::vector<std::string> sources;
    m.addSectionHeader("Starter Templates");
    for (const auto& t : v1) {
        sources.push_back(t.source);
        m.addItem(id++, t.name);
    }
    m.addSeparator();
    m.addSectionHeader("Pro Datit v2");
    for (const auto& t : v2) {
        sources.push_back(t.source);
        m.addItem(id++, t.name);
    }
    juce::Component::SafePointer<InlineDatitNodeView> safeThis(this);
    m.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&examplesBtn_),
        [safeThis, sources = std::move(sources)](int picked) {
            if (!safeThis || picked <= 0 || static_cast<size_t>(picked - 1) >= sources.size())
                return;
            safeThis->suppressDocSync_ = true;
            safeThis->codeDoc_.replaceAllContent(sources[static_cast<size_t>(picked - 1)]);
            safeThis->suppressDocSync_ = false;
            safeThis->compileAndApply(true, true);
        });
}

void InlineDatitNodeView::paint(juce::Graphics& g)
{
    g.fillAll(juce::Colour(0xff0b1017));
    g.setColour(juce::Colour(0x28ffffff));
    g.drawRect(getLocalBounds().toFloat(), 1.0f);
}

void InlineDatitNodeView::resized()
{
    auto b = getLocalBounds().reduced(4);
    scopeStrip_.setBounds(b.removeFromTop(30));
    b.removeFromTop(4);
    auto bar = b.removeFromTop(22);
    newBtn_.setBounds(bar.removeFromLeft(40)); bar.removeFromLeft(3);
    runBtn_.setBounds(bar.removeFromLeft(40)); bar.removeFromLeft(3);
    examplesBtn_.setBounds(bar.removeFromLeft(64)); bar.removeFromLeft(3);
    collapseBtn_.setBounds(bar.removeFromRight(24)); bar.removeFromRight(3);
    popOutBtn_.setBounds(bar.removeFromRight(38)); bar.removeFromRight(4);
    statusLbl_.setBounds(bar);

    b.removeFromTop(4);
    const int leftW = std::max(120, static_cast<int>(b.getWidth() * 0.50f));
    codeEditor_.setBounds(b.removeFromLeft(leftW));
    b.removeFromLeft(4);
    visualGraph_.setBounds(b);
}

} // namespace plugit::editor
