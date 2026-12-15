#include "plugit/editor/AssistDiffDialogComponent.h"
#include "plugit/editor/AssistByokClient.h"
#include "plugit/editor/LocalGgufClient.h"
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
    nlohmann::json sliceJson;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        beforeJson = processor_.patchDocument().toJson();
        beforeClone.fromJson(beforeJson, processor_.registry());
        candidateDoc_.fromJson(beforeJson, processor_.registry());
        sliceJson = model::AssistEngine::buildPromptContextSlice(processor_.patchDocument(), options_.scope);
    }

    auto opts = options_;
    opts.dryRunDiffOnly = false;
    opts.recordUndo = false;
    previewRec_ = model::AssistEngine::executeOffline(candidateDoc_, promptText_, opts, processor_.registry());
    rebuildDiffDisplay(beforeClone);

    const bool useLocal = (prefs_.assistEngineMode == "Local" && LocalGgufClient::isRealModelReady(prefs_));
    const bool useCloud = !useLocal && (prefs_.assistEngineMode != "Deterministic") && AssistByokClient::isConfigured(prefs_);
    if (useLocal || useCloud) {
        remoteStatusNote_ = useLocal ? "Querying Local model.gguf..." : ("Querying " + juce::String(prefs_.assistByokProvider) + " in background...");
        promptLbl_.setText("Prompt: \"" + juce::String(promptText_) + "\"  [" + remoteStatusNote_ + "]",
                           juce::dontSendNotification);
        juce::Component::SafePointer<AssistDiffDialogComponent> safeThis(this);
        auto onResp = [safeThis, opts, useLocal](ByokResponse resp) mutable {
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
                safeThis->remoteStatusNote_ = useLocal ? "Local AI Candidate Ready" : "BYOK Candidate Ready";
                safeThis->promptLbl_.setText(
                    "Prompt: \"" + juce::String(safeThis->promptText_) + "\"  ["
                    + (useLocal ? juce::String("Local AI") : juce::String("BYOK: " + safeThis->prefs_.assistByokProvider)) + "]",
                    juce::dontSendNotification);
                safeThis->rebuildDiffDisplay(beforeC);
            }
        };
        if (useLocal) {
            LocalGgufClient::requestPatchJsonAsync(
                prefs_, promptText_, std::move(beforeJson), std::move(sliceJson), opts, cancelAsync_, std::move(onResp));
        } else {
            AssistByokClient::requestPatchJsonAsync(
                prefs_, promptText_, std::move(beforeJson), std::move(sliceJson), opts, cancelAsync_, std::move(onResp));
        }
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
    const double sr = std::max(44100.0, processor_.currentSampleRateHz());
    const auto san = model::PatchValidator::runAudioSanityCheck(candidateDoc_, processor_.registry());
    const auto compiled = candidateDoc_.compile(sr, core::kSubBlockSize, processor_.registry());
    if (!compiled.success || !compiled.tape) {
        promptLbl_.setText("Candidate Audition Failed: compile error", juce::dontSendNotification);
        return;
    }

    const int nSamples = std::min<int>(static_cast<int>(std::round(0.75 * sr)), processor_.previewAudioFreeSpace());
    if (nSamples <= static_cast<int>(core::kSubBlockSize))
        return;

    bool hasMidiRole = (candidateDoc_.meta().pluginRole == "instrument");
    if (!hasMidiRole) {
        for (const auto& n : candidateDoc_.nodes()) {
            if (n.typeId == "core.midi_in" || n.typeId == "mod.poly_module" || n.typeId == "core.poly_container") {
                hasMidiRole = true;
                break;
            }
        }
    }

    std::vector<float> bufL(static_cast<size_t>(nSamples), 0.0f);
    std::vector<float> bufR(static_cast<size_t>(nSamples), 0.0f);
    std::array<float, core::kSubBlockSize> inL{}, inR{};
    std::array<core::MidiEvent, 8> midiBuf{};
    const int noteOffSample = static_cast<int>(0.45 * sr);

    double phase = 0.0;
    for (int offset = 0; offset + static_cast<int>(core::kSubBlockSize) <= nSamples; offset += static_cast<int>(core::kSubBlockSize)) {
        size_t mCount = 0;
        if (hasMidiRole) {
            if (offset == 0) {
                midiBuf[mCount++] = core::MidiEvent{0x90, 60, 108, 0};
                midiBuf[mCount++] = core::MidiEvent{0x90, 64, 96, 0};
                midiBuf[mCount++] = core::MidiEvent{0x90, 67, 92, 0};
            } else if (offset <= noteOffSample && offset + static_cast<int>(core::kSubBlockSize) > noteOffSample) {
                midiBuf[mCount++] = core::MidiEvent{0x80, 60, 0, 0};
                midiBuf[mCount++] = core::MidiEvent{0x80, 64, 0, 0};
                midiBuf[mCount++] = core::MidiEvent{0x80, 67, 0, 0};
            }
            inL.fill(0.0f);
            inR.fill(0.0f);
        } else {
            for (size_t s = 0; s < core::kSubBlockSize; ++s) {
                const double t = static_cast<double>(offset + static_cast<int>(s)) / sr;
                const float env = (t < 0.40) ? static_cast<float>(std::exp(-t * 5.0)) : 0.0f;
                const float sig = env * (0.45f * static_cast<float>(std::sin(phase)) + 0.22f * static_cast<float>(std::sin(phase * 2.0)));
                inL[s] = sig;
                inR[s] = sig;
                phase += (2.0 * 3.14159265358979323846 * 220.0) / sr;
            }
        }

        core::ProcessContext ctx{};
        ctx.sampleRate = sr;
        ctx.numSamples = core::kSubBlockSize;
        ctx.bpm = 120.0;
        ctx.hostAudioInLeft = inL.data();
        ctx.hostAudioInRight = inR.data();
        ctx.hostAudioOutLeft = bufL.data() + offset;
        ctx.hostAudioOutRight = bufR.data() + offset;
        ctx.hostMidiIn = std::span<const core::MidiEvent>(midiBuf.data(), mCount);
        compiled.tape->executeSubBlock(ctx);
    }

    float peak = 0.0f;
    for (int i = 0; i < nSamples; ++i) {
        if (!std::isfinite(bufL[static_cast<size_t>(i)])) bufL[static_cast<size_t>(i)] = 0.0f;
        if (!std::isfinite(bufR[static_cast<size_t>(i)])) bufR[static_cast<size_t>(i)] = 0.0f;
        peak = std::max(peak, std::max(std::abs(bufL[static_cast<size_t>(i)]), std::abs(bufR[static_cast<size_t>(i)])));
    }
    if (peak > 0.75f) {
        const float g = 0.75f / peak;
        for (int i = 0; i < nSamples; ++i) {
            bufL[static_cast<size_t>(i)] *= g;
            bufR[static_cast<size_t>(i)] *= g;
        }
    }

    processor_.clearPreviewAudio();
    processor_.pushPreviewAudio(bufL.data(), bufR.data(), nSamples);
    if (san.compiledOk) {
        promptLbl_.setText(
            "Candidate Auditioning (RMS " + juce::String(san.rmsLevel, 4) + ", Peak " + juce::String(peak, 3) + ")",
            juce::dontSendNotification);
    }
    auditionActive_ = true;
    startTimer(780);
}

void AssistDiffDialogComponent::stopAudition() noexcept
{
    stopTimer();
    if (auditionActive_) {
        processor_.clearPreviewAudio();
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
