#include "plugit/editor/NodeInspectorPolyMatrix.h"
#include "plugit/editor/PlugitLookAndFeel.h"
#include "plugit/nodes/ContainerNodes6B.h"
#include "plugit/nodes/PolyContainerNode.h"
#include <algorithm>
#include <cmath>

namespace plugit::editor {

NodeInspectorPolyMatrix::NodeInspectorPolyMatrix(runtime::PlugitAudioProcessor& processor)
    : processor_(processor)
{
    titleLbl_.setFont(juce::FontOptions(11.0f, juce::Font::bold));
    titleLbl_.setColour(juce::Label::textColourId, theme::live(ThemeToken::MainAccent));
    addAndMakeVisible(titleLbl_);

    panicBtn_.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff5b1a24));
    panicBtn_.setColour(juce::TextButton::textColourOffId, juce::Colours::white);
    panicBtn_.onClick = [this]() {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        if (const auto* nm = processor_.patchDocument().findNode(nodeId_)) {
            if (auto* prov = dynamic_cast<nodes::IContainerTelemetryProvider*>(nm->processor.get()))
                prov->triggerPanic();
        }
        processor_.pushEditorMidi(0xB0u, 123, 0);
    };
    addAndMakeVisible(panicBtn_);
    setSize(280, 178);
    startTimerHz(15);
}

NodeInspectorPolyMatrix::~NodeInspectorPolyMatrix()
{
    stopTimer();
}

void NodeInspectorPolyMatrix::setTargetNodeId(uint64_t nodeId)
{
    nodeId_ = nodeId;
    hasSummary_ = false;
    repaint();
}

void NodeInspectorPolyMatrix::timerCallback()
{
    if (!isVisible() || nodeId_ == 0)
        return;
    std::unique_lock<std::mutex> lock(processor_.modelMutex(), std::try_to_lock);
    if (!lock.owns_lock())
        return;
    hasSummary_ = false;
    isParallel_ = false;
    const auto* nm = processor_.patchDocument().findNode(nodeId_);
    if (!nm || !nm->processor)
        return;

    if (const auto* prov = dynamic_cast<const nodes::IContainerTelemetryProvider*>(nm->processor.get())) {
        hasSummary_ = prov->readContainerSummary(summary_);
        isParallel_ = prov->isParallelCopiesContainer();
    } else if (const auto* pc = dynamic_cast<const nodes::PolyContainerNode*>(nm->processor.get())) {
        const auto pit = nm->params.find("voices");
        summary_.configuredVoices = (pit != nm->params.end())
            ? static_cast<uint32_t>(std::clamp(static_cast<int>(std::round(pit->second)), 1, 32))
            : 16u;
        summary_.activeVoices = static_cast<uint32_t>(pc->activeVoices());
        hasSummary_ = true;
    }
    titleLbl_.setText(
        (isParallel_ ? "PARALLEL COPIES (" : "POLY VOICE MATRIX (")
            + juce::String(summary_.activeVoices) + "/" + juce::String(summary_.configuredVoices) + ")",
        juce::dontSendNotification);
    repaint();
}

void NodeInspectorPolyMatrix::resized()
{
    auto top = getLocalBounds().reduced(6, 4).removeFromTop(22);
    panicBtn_.setBounds(top.removeFromRight(76));
    titleLbl_.setBounds(top);
}

void NodeInspectorPolyMatrix::paint(juce::Graphics& g)
{
    const auto b = getLocalBounds().toFloat().reduced(2.0f);
    g.setColour(theme::live(ThemeToken::Background));
    g.fillRoundedRectangle(b, 6.0f);
    g.setColour(theme::live(ThemeToken::Borders));
    g.drawRoundedRectangle(b, 6.0f, 1.0f);

    const auto grid = b.withTrimmedTop(30.0f).reduced(6.0f, 4.0f);
    const int cols = 4;
    const int rows = 8;
    const float cw = grid.getWidth() / static_cast<float>(cols);
    const float ch = grid.getHeight() / static_cast<float>(rows);

    for (size_t i = 0; i < core::kMaxPolyVoices; ++i) {
        const int r = static_cast<int>(i) / cols;
        const int c = static_cast<int>(i) % cols;
        const auto cell = juce::Rectangle<float>(
            grid.getX() + static_cast<float>(c) * cw + 1.5f,
            grid.getY() + static_cast<float>(r) * ch + 1.5f,
            cw - 3.0f, ch - 3.0f);

        const bool enabled = (i < summary_.configuredVoices);
        const auto& row = summary_.rows[i];
        const bool active = enabled && (hasSummary_ ? row.allocated : (i < summary_.activeVoices));
        const juce::Colour col = !enabled ? juce::Colour(0xff0d1218)
                             : (active ? (row.gate ? theme::live(ThemeToken::MainAccent) : juce::Colour(0xfff59e0b))
                                       : theme::live(ThemeToken::NodeBody));
        g.setColour(col.withAlpha(active ? 0.32f : 1.0f));
        g.fillRoundedRectangle(cell, 3.0f);
        g.setColour(active ? col : theme::live(ThemeToken::Borders));
        g.drawRoundedRectangle(cell, 3.0f, 0.9f);

        if (active && row.lastPeak > 0.001f) {
            const float mw = std::clamp(row.lastPeak, 0.05f, 1.0f) * (cell.getWidth() - 4.0f);
            g.setColour(col);
            g.fillRect(cell.getX() + 2.0f, cell.getBottom() - 3.0f, mw, 2.0f);
        }

        g.setColour(enabled ? juce::Colours::white : juce::Colour(0xff475569));
        g.setFont(8.8f);
        const juce::String lbl = active && row.note >= 0
            ? (isParallel_ ? ("#" + juce::String(i + 1)) : ("N" + juce::String(row.note)))
            : juce::String(i + 1);
        g.drawText(lbl, cell.reduced(2.0f, 0.0f), juce::Justification::centredLeft);
    }
}

} // namespace plugit::editor
