#include "plugit/editor/AssistDiffDialogComponent.h"
#include "plugit/editor/AssistByokClient.h"
#include <algorithm>
#include <sstream>

namespace plugit::editor {

AssistDiffDialogComponent::AssistDiffDialogComponent(
    runtime::PlugitAudioProcessor& processor,
    StudioPreferences& prefs,
    std::string promptText,
    model::AssistExecutionOptions options)
    : processor_(processor)
    , prefs_(prefs)
    , promptText_(std::move(promptText))
    , options_(std::move(options))
{
    titleLbl_.setFont(juce::FontOptions(14.0f, juce::Font::bold));
    titleLbl_.setColour(juce::Label::textColourId, theme::live(ThemeToken::MainAccent));
    addAndMakeVisible(titleLbl_);

    promptLbl_.setFont(11.5f);
    promptLbl_.setColour(juce::Label::textColourId, theme::live(ThemeToken::SecondaryText));
    promptLbl_.setText("Prompt: \"" + juce::String(promptText_) + "\"", juce::dontSendNotification);
    addAndMakeVisible(promptLbl_);

    summaryBox_.setMultiLine(true);
    summaryBox_.setReadOnly(true);
    summaryBox_.setColour(juce::TextEditor::backgroundColourId, theme::live(ThemeToken::Chrome));
    summaryBox_.setColour(juce::TextEditor::textColourId, theme::live(ThemeToken::InterfaceText));
    addAndMakeVisible(summaryBox_);

    auditionBtn_.onClick = [this]() { auditionNote(); };
    cancelBtn_.onClick = [this]() {
        stopAudition();
        if (onDismiss) onDismiss();
    };
    applyBtn_.setColour(juce::TextButton::buttonColourId, theme::live(ThemeToken::MainAccent));
    applyBtn_.setColour(juce::TextButton::textColourOffId, theme::live(ThemeToken::TextOnAccent));
    applyBtn_.onClick = [this]() {
        stopAudition();
        applyCandidateToStudio();
    };

    addAndMakeVisible(auditionBtn_);
    addAndMakeVisible(cancelBtn_);
    addAndMakeVisible(applyBtn_);

    recomputePreview();
}

AssistDiffDialogComponent::~AssistDiffDialogComponent()
{
    if (cancelAsync_)
        cancelAsync_->store(true, std::memory_order_release);
    stopAudition();
}

void AssistDiffDialogComponent::recomputePreview()
{
    model::PatchDocument beforeClone;
    nlohmann::json beforeJson;
    nlohmann::json outlineJson;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        beforeJson = processor_.patchDocument().toJson();
        beforeClone.fromJson(beforeJson, processor_.registry());
        candidateDoc_.fromJson(beforeJson, processor_.registry());
        outlineJson = model::AssistEngine::buildStructuralOutline(processor_.patchDocument());
    }

    auto opts = options_;
    opts.dryRunDiffOnly = false;
    opts.recordUndo = false;
    previewRec_ = model::AssistEngine::executeOffline(candidateDoc_, promptText_, opts, processor_.registry());
    rebuildDiffDisplay(beforeClone);

    if (AssistByokClient::isConfigured(prefs_)) {
        remoteStatusNote_ = "Querying " + juce::String(prefs_.assistByokProvider) + " in background...";
        promptLbl_.setText("Prompt: \"" + juce::String(promptText_) + "\"  [" + remoteStatusNote_ + "]",
                           juce::dontSendNotification);
        juce::Component::SafePointer<AssistDiffDialogComponent> safeThis(this);
        AssistByokClient::requestPatchJsonAsync(
            prefs_, promptText_, std::move(beforeJson), std::move(outlineJson), opts, cancelAsync_,
            [safeThis, opts](ByokResponse resp) mutable {
                if (!safeThis) return;
                if (!resp.success) {
                    safeThis->remoteStatusNote_ = juce::String(resp.diagnostic);
                    safeThis->promptLbl_.setText(
                        "Prompt: \"" + juce::String(safeThis->promptText_) + "\"  [Offline fallback: " + safeThis->remoteStatusNote_ + "]",
                        juce::dontSendNotification);
                    return;
                }
                model::PatchDocument beforeC, remoteCand;
                {
                    std::lock_guard<std::mutex> lock(safeThis->processor_.modelMutex());
                    const auto curJ = safeThis->processor_.patchDocument().toJson();
                    beforeC.fromJson(curJ, safeThis->processor_.registry());
                    remoteCand.fromJson(curJ, safeThis->processor_.registry());
                }
                opts.dryRunDiffOnly = false;
                opts.recordUndo = false;
                const auto rec = model::AssistEngine::applyExternalPatchJson(
                    remoteCand, resp.candidatePatchJson, safeThis->promptText_, opts, safeThis->processor_.registry());
                if (rec.appliedToDocument && rec.validation.sanity.compiledOk) {
                    safeThis->candidateDoc_.fromJson(remoteCand.toJson(), safeThis->processor_.registry());
                    safeThis->previewRec_ = rec;
                    safeThis->remoteStatusNote_ = "BYOK Candidate Ready";
                    safeThis->promptLbl_.setText(
                        "Prompt: \"" + juce::String(safeThis->promptText_) + "\"  [BYOK: " + juce::String(safeThis->prefs_.assistByokProvider) + "]",
                        juce::dontSendNotification);
                    safeThis->rebuildDiffDisplay(beforeC);
                }
            });
    }
}

void AssistDiffDialogComponent::rebuildDiffDisplay(const model::PatchDocument& beforeClone)
{
    diffLines_.clear();
    diffReport_ = model::PatchDiffEngine6B::diff(beforeClone, candidateDoc_);

    for (const auto& an : diffReport_.addedNodes)
        diffLines_.push_back({"+", juce::String(an.typeId) + " (" + juce::String(an.label) + ")", 0xff10b981u});
    for (const auto& rn : diffReport_.removedNodes)
        diffLines_.push_back({"-", juce::String(rn.typeId) + " (" + juce::String(rn.label) + ")", 0xfff43f5eu});
    for (const auto& pc : diffReport_.paramChanges) {
        diffLines_.push_back({"~", juce::String(pc.nodeLabel) + "." + juce::String(pc.paramName)
                                   + ": " + juce::String(pc.beforeValue, 3) + " -> " + juce::String(pc.afterValue, 3), 0xfff59e0bu});
    }
    for (const auto& d : previewRec_.validation.diagnostics) {
        if (d.autoFixed || d.severity != model::ValidationSeverity::Info) {
            diffLines_.push_back({"!", "[" + juce::String(d.code) + "] " + juce::String(d.message),
                                  d.autoFixed ? 0xff22d3eeu : 0xfff59e0bu});
        }
    }

    std::ostringstream oss;
    oss << "=== Structural Diff ===\n" << diffReport_.formatSummary() << "\n\n";
    oss << "=== 256-Sample Sanity Gate ===\n"
        << "Compiled: " << (previewRec_.validation.sanity.compiledOk ? "YES" : "NO")
        << "  |  Finite: " << (previewRec_.validation.sanity.finiteOutput ? "YES" : "NO")
        << "  |  Non-Silent: " << (previewRec_.validation.sanity.nonSilent ? "YES" : "NO")
        << "  |  RMS: " << previewRec_.validation.sanity.rmsLevel
        << "  |  Peak: " << previewRec_.validation.sanity.peakAmplitude
        << "  |  Latency: " << previewRec_.validation.sanity.latencySamples << " samples\n\n";
    oss << "=== Changes & Validator Auto-Fixes ===\n";
    for (const auto& dl : diffLines_)
        oss << "[" << dl.tag.toStdString() << "] " << dl.text.toStdString() << "\n";
    if (diffLines_.empty())
        oss << "(Style/Front Panel theme metadata updated)\n";

    summaryBox_.setText(oss.str(), juce::dontSendNotification);
    repaint();
}

void AssistDiffDialogComponent::applyCandidateToStudio()
{
    model::AssistHistoryItem hi;
    hi.prompt = previewRec_.userPrompt;
    hi.effort = static_cast<int>(previewRec_.effort);
    hi.styleName = previewRec_.activeStyleName;
    hi.summary = previewRec_.summaryMarkdown;
    hi.diagnosticsCopy = previewRec_.validation.toCopyableString();
    hi.rmsLevel = previewRec_.validation.sanity.rmsLevel;
    hi.nodesAdded = diffReport_.addedNodes.size();
    hi.cablesAdded = diffReport_.addedCables.size();
    hi.applied = true;
    hi.elapsedMs = previewRec_.elapsedMs;

    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        processor_.patchDocument().commitHistoryCheckpoint("Assist Diff Apply: " + previewRec_.parsed.normalizedTitle);
        processor_.patchDocument().fromJson(candidateDoc_.toJson(), processor_.registry());
        // Preserve per-patch Assist turn record accurately
        if (processor_.patchDocument().assistHistory().empty()
            || processor_.patchDocument().assistHistory().back().prompt != hi.prompt) {
            hi.turnId = processor_.patchDocument().assistHistory().size() + 1;
            processor_.patchDocument().addAssistHistoryItem(std::move(hi));
        }
    }
    processor_.recompileGraph();
    previewRec_.appliedToDocument = true;
    if (onApplied)
        onApplied(previewRec_);
}

void AssistDiffDialogComponent::auditionNote()
{
    stopAudition();
    // Audition candidate sanity + emit clean time-bounded MIDI triad with auto NoteOff!
    const auto san = model::PatchValidator::runAudioSanityCheck(candidateDoc_, processor_.registry());
    if (san.compiledOk) {
        promptLbl_.setText(
            "Candidate Audition OK (RMS " + juce::String(san.rmsLevel, 4) + ", Peak " + juce::String(san.peakAmplitude, 3) + ")",
            juce::dontSendNotification);
    }
    processor_.pushEditorMidi(0x90, 60, 108);
    processor_.pushEditorMidi(0x90, 64, 96);
    processor_.pushEditorMidi(0x90, 67, 92);
    auditionActive_ = true;
    startTimer(420);
}

void AssistDiffDialogComponent::stopAudition() noexcept
{
    stopTimer();
    if (auditionActive_) {
        processor_.pushEditorMidi(0x80, 60, 0);
        processor_.pushEditorMidi(0x80, 64, 0);
        processor_.pushEditorMidi(0x80, 67, 0);
        auditionActive_ = false;
    }
}

void AssistDiffDialogComponent::timerCallback()
{
    stopAudition();
}

void AssistDiffDialogComponent::paint(juce::Graphics& g)
{
    g.fillAll(theme::live(ThemeToken::Chrome).withAlpha(0.78f));

    const auto card = getLocalBounds().reduced(std::max(28, getWidth() / 8), std::max(28, getHeight() / 8)).toFloat();
    g.setColour(theme::live(ThemeToken::Surfaces));
    g.fillRoundedRectangle(card, 12.0f);
    g.setColour(theme::live(ThemeToken::MainAccent).withAlpha(0.75f));
    g.drawRoundedRectangle(card, 12.0f, 1.5f);

    // Paint 4 KPI Badges
    auto kpiArea = card.toNearestInt().reduced(16).withTrimmedTop(56).withHeight(46);
    const int kw = (kpiArea.getWidth() - 18) / 4;
    struct Kpi { juce::String name; juce::String val; uint32_t col; };
    const Kpi kpis[4] = {
        {"NODES + / -", "+" + juce::String(diffReport_.addedNodes.size()) + " / -" + juce::String(diffReport_.removedNodes.size()), 0xff10b981u},
        {"CABLES DELTA", "+" + juce::String(diffReport_.addedCables.size()) + " / -" + juce::String(diffReport_.removedCables.size()), 0xff38bdf8u},
        {"PARAM EDITS", juce::String(diffReport_.paramChanges.size()), 0xfff59e0bu},
        {"AUDIO RMS", juce::String(previewRec_.validation.sanity.rmsLevel, 4), previewRec_.validation.sanity.nonSilent ? 0xff10b981u : 0xfff59e0bu}
    };
    for (int i = 0; i < 4; ++i) {
        const auto box = juce::Rectangle<int>(kpiArea.getX() + i * (kw + 6), kpiArea.getY(), kw, 44).toFloat();
        g.setColour(theme::live(ThemeToken::Chrome));
        g.fillRoundedRectangle(box, 6.0f);
        g.setColour(theme::live(ThemeToken::Borders));
        g.drawRoundedRectangle(box, 6.0f, 1.0f);
        g.setColour(theme::live(ThemeToken::SecondaryText));
        g.setFont(9.5f);
        g.drawText(kpis[i].name, box.reduced(6.0f, 4.0f).withHeight(14.0f), juce::Justification::centredLeft);
        g.setColour(juce::Colour(kpis[i].col));
        g.setFont(juce::FontOptions(13.0f, juce::Font::bold));
        g.drawText(kpis[i].val, box.reduced(6.0f, 4.0f).withTrimmedTop(16.0f), juce::Justification::centredLeft);
    }
}

void AssistDiffDialogComponent::resized()
{
    auto card = getLocalBounds().reduced(std::max(28, getWidth() / 8), std::max(28, getHeight() / 8)).reduced(16);
    titleLbl_.setBounds(card.removeFromTop(26));
    promptLbl_.setBounds(card.removeFromTop(22));
    card.removeFromTop(58); // Space for KPI badges painted cleanly above
    auto footer = card.removeFromBottom(32);
    auditionBtn_.setBounds(footer.removeFromLeft(118));
    applyBtn_.setBounds(footer.removeFromRight(178));
    footer.removeFromRight(8);
    cancelBtn_.setBounds(footer.removeFromRight(84));
    card.removeFromBottom(8);
    summaryBox_.setBounds(card);
}

} // namespace plugit::editor
