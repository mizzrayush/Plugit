#include "plugit/editor/AssistDrawerComponent.h"
#include "plugit/model/ReferenceAudioAnalyzer.h"
#include <algorithm>

namespace plugit::editor {

void AssistDrawerComponent::updateSelectionScopeNote()
{
    if (!restrictToSelection_) {
        if (lastSwatchNote_.startsWith("Scoped:") || lastSwatchNote_.startsWith("Sel ON"))
            lastSwatchNote_.clear();
        return;
    }
    const int nn = static_cast<int>(selectedNodeIds_.size());
    const int nw = static_cast<int>(selectedWidgetIds_.size());
    if (nn == 0 && nw == 0) {
        lastSwatchNote_ = "Sel ON — select nodes or widgets";
    } else if (nn > 0 && nw > 0) {
        lastSwatchNote_ = "Scoped: " + juce::String(nn) + " node(s), " + juce::String(nw) + " widget(s)";
    } else if (nn > 0) {
        lastSwatchNote_ = "Scoped: " + juce::String(nn) + " node(s)";
    } else {
        lastSwatchNote_ = "Scoped: " + juce::String(nw) + " widget(s)";
    }
}

void AssistDrawerComponent::setRestrictToSelection(bool enabled)
{
    restrictToSelection_ = enabled;
    scopeSelBtn_.setToggleState(enabled, juce::dontSendNotification);
    scopeSelBtn_.setColour(juce::TextButton::buttonColourId,
                           enabled ? theme::live(ThemeToken::MainAccent).withAlpha(0.28f) : theme::live(ThemeToken::NodeBody));
    scopeSelBtn_.setColour(juce::TextButton::textColourOffId,
                           enabled ? theme::live(ThemeToken::MainAccent) : theme::live(ThemeToken::SecondaryText));
    updateSelectionScopeNote();
    repaint();
}

void AssistDrawerComponent::setActiveSelection(std::vector<uint64_t> nodeIds, std::vector<uint64_t> widgetIds)
{
    selectedNodeIds_ = std::move(nodeIds);
    selectedWidgetIds_ = std::move(widgetIds);
    if (restrictToSelection_) {
        updateSelectionScopeNote();
        repaint();
    }
}

void AssistDrawerComponent::setSelectedNodeIds(std::vector<uint64_t> nodeIds)
{
    selectedNodeIds_ = std::move(nodeIds);
    if (restrictToSelection_) {
        updateSelectionScopeNote();
        repaint();
    }
}

void AssistDrawerComponent::setSelectedWidgetIds(std::vector<uint64_t> widgetIds)
{
    selectedWidgetIds_ = std::move(widgetIds);
    if (restrictToSelection_) {
        updateSelectionScopeNote();
        repaint();
    }
}

void AssistDrawerComponent::attachAudioReferenceWav(const std::filesystem::path& wavPath)
{
    const auto features = model::ReferenceAudioAnalyzer::analyzeWavFile(wavPath);
    if (!features.valid) {
        lastSwatchNote_ = "Could not parse reference WAV";
        repaint();
        return;
    }
    attachedAudioDescriptor_ = features.descriptorSummary;
    lastSwatchNote_ = "WAV Ref: " + juce::String(features.descriptorSummary);
    repaint();
}

void AssistDrawerComponent::generateThreeCandidates()
{
    const auto q = promptEdit_.getText().trim().toStdString();
    if (q.empty()) {
        lastSwatchNote_ = "Enter a prompt before generating A/B/C";
        repaint();
        return;
    }
    reloadActiveStyleProfile();

    candidates_.clear();
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        preCandidateSnapshot_ = processor_.patchDocument().toJson();
    }

    static constexpr const char* kLabels[3] = {"A", "B", "C"};
    const uint32_t baseSeed = static_cast<uint32_t>(std::max<int64_t>(1, juce::Time::currentTimeMillis() & 0xffff));
    for (int i = 0; i < 3; ++i) {
        model::PatchDocument clone;
        std::string err;
        if (!clone.fromJson(preCandidateSnapshot_, processor_.registry(), &err))
            continue;

        model::AssistExecutionOptions opts;
        opts.effort = effort_;
        opts.scope = scope_;
        opts.applyStyle = prefs_.assistStyleEnabled && loadedStyle_.folderExists;
        opts.activeStyle = loadedStyle_;
        opts.dryRunDiffOnly = false;
        opts.recordUndo = false;
        opts.seed = baseSeed + static_cast<uint32_t>(i * 101);
        opts.restrictToSelection = restrictToSelection_;
        opts.selectedNodeIds = selectedNodeIds_;
        opts.selectedWidgetIds = selectedWidgetIds_;
        opts.attachedAudioDescriptor = attachedAudioDescriptor_;

        std::string effectivePrompt = q;
        if (!attachedAudioDescriptor_.empty())
            effectivePrompt += " [Audio ref: " + attachedAudioDescriptor_ + "]";

        auto turn = model::AssistEngine::executeOffline(clone, effectivePrompt, opts, processor_.registry());
        candidates_.push_back(AssistCandidateSlot{kLabels[i], clone.toJson(), std::move(turn)});
    }

    if (!candidates_.empty()) {
        activeCandidateIdx_ = 0;
        (void)selectCandidate(0);
        lastSwatchNote_ = "Generated 3 candidates — audition A/B/C then Apply";
    }
    resized();
    repaint();
}

bool AssistDrawerComponent::selectCandidate(int index)
{
    if (index < 0 || static_cast<size_t>(index) >= candidates_.size())
        return false;
    activeCandidateIdx_ = index;
    bool ok = false;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        ok = processor_.patchDocument().fromJson(candidates_[static_cast<size_t>(index)].patchJson, processor_.registry());
    }
    if (ok) {
        processor_.recompileGraph();
        if (onPatchMutated) onPatchMutated();
    }
    auto styleCand = [&](juce::TextButton& b, bool on) {
        b.setColour(juce::TextButton::buttonColourId,
                    on ? theme::live(ThemeToken::MainAccent).withAlpha(0.28f) : theme::live(ThemeToken::NodeBody));
        b.setColour(juce::TextButton::textColourOffId,
                    on ? theme::live(ThemeToken::MainAccent) : theme::live(ThemeToken::SecondaryText));
    };
    styleCand(candABtn_, index == 0);
    styleCand(candBBtn_, index == 1);
    styleCand(candCBtn_, index == 2);
    repaint();
    return ok;
}

bool AssistDrawerComponent::applySelectedCandidate()
{
    if (activeCandidateIdx_ < 0 || static_cast<size_t>(activeCandidateIdx_) >= candidates_.size())
        return false;
    auto chosen = candidates_[static_cast<size_t>(activeCandidateIdx_)];
    chosen.turn.beforePatchSnapshot = preCandidateSnapshot_;
    chosen.turn.appliedToDocument = true;
    chosen.turn.turnId = history_.size() + 1;

    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        auto& doc = processor_.patchDocument();
        if (preCandidateSnapshot_.is_object()) {
            doc.fromJson(preCandidateSnapshot_, processor_.registry());
            doc.commitHistoryCheckpoint("AI Assist Candidate " + chosen.label);
        }
        doc.fromJson(chosen.patchJson, processor_.registry());
    }
    history_.push_back(std::move(chosen.turn));
    if (history_.size() > 12)
        history_.front().beforePatchSnapshot = nullptr;
    candidates_.clear();
    activeCandidateIdx_ = -1;
    preCandidateSnapshot_ = nullptr;
    processor_.recompileGraph();
    if (onPatchMutated) onPatchMutated();
    resized();
    repaint();
    return true;
}

void AssistDrawerComponent::dismissCandidates()
{
    if (candidates_.empty()) return;
    if (preCandidateSnapshot_.is_object()) {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        processor_.patchDocument().fromJson(preCandidateSnapshot_, processor_.registry());
    }
    candidates_.clear();
    activeCandidateIdx_ = -1;
    preCandidateSnapshot_ = nullptr;
    processor_.recompileGraph();
    if (onPatchMutated) onPatchMutated();
    resized();
    repaint();
}

bool AssistDrawerComponent::revertTurnAt(size_t index)
{
    if (index >= history_.size()) return false;
    const auto& snap = history_[index].beforePatchSnapshot;
    if (!snap.is_object()) return false;
    bool ok = false;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        processor_.patchDocument().commitHistoryCheckpoint("Revert AI Turn #" + std::to_string(index + 1));
        ok = processor_.patchDocument().fromJson(snap, processor_.registry());
    }
    if (ok) {
        processor_.recompileGraph();
        if (onPatchMutated) onPatchMutated();
        lastSwatchNote_ = "Reverted to before turn #" + juce::String(static_cast<int>(index + 1));
        repaint();
    }
    return ok;
}

bool AssistDrawerComponent::branchTurnAt(size_t index)
{
    if (index >= history_.size()) return false;
    const auto prompt = history_[index].userPrompt;
    (void)revertTurnAt(index);
    history_.resize(index);
    promptEdit_.setText(prompt, juce::dontSendNotification);
    lastSwatchNote_ = "Branched from turn #" + juce::String(static_cast<int>(index + 1));
    resized();
    repaint();
    return true;
}

} // namespace plugit::editor
