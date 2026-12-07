#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "plugit/editor/PlugitLookAndFeel.h"
#include "plugit/editor/StudioPreferences.h"
#include "plugit/model/AssistEngine.h"
#include "plugit/model/PatchDiffEngine6B.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include <atomic>
#include <functional>
#include <memory>

namespace plugit::editor {

// Side-by-Side Diff Preview, Audio Sanity Report & Audition Overlay for AI Assist (6.81)
class AssistDiffDialogComponent final : public juce::Component, private juce::Timer {
public:
    AssistDiffDialogComponent(
        runtime::PlugitAudioProcessor& processor,
        StudioPreferences& prefs,
        std::string promptText,
        model::AssistExecutionOptions options);
    ~AssistDiffDialogComponent() override;

    void recomputePreview();
    void applyCandidateToStudio();
    void auditionNote();
    void stopAudition() noexcept;

    [[nodiscard]] const model::AssistTurnRecord& previewRecord() const noexcept { return previewRec_; }
    [[nodiscard]] const model::PatchDiffReport& patchDiff() const noexcept { return diffReport_; }
    [[nodiscard]] size_t renderedLineCount() const noexcept { return diffLines_.size(); }

    void paint(juce::Graphics& g) override;
    void resized() override;

    std::function<void(const model::AssistTurnRecord&)> onApplied;
    std::function<void()> onDismiss;

private:
    void timerCallback() override;
    void rebuildDiffDisplay(const model::PatchDocument& beforeClone);

    struct DiffLine {
        juce::String tag; // "+", "-", "~", "!"
        juce::String text;
        uint32_t colorArgb = 0xffe6edf3u;
    };

    runtime::PlugitAudioProcessor& processor_;
    StudioPreferences& prefs_;
    std::string promptText_;
    model::AssistExecutionOptions options_;

    model::PatchDocument candidateDoc_;
    model::AssistTurnRecord previewRec_{};
    model::PatchDiffReport diffReport_{};
    std::vector<DiffLine> diffLines_;
    std::shared_ptr<std::atomic<bool>> cancelAsync_{std::make_shared<std::atomic<bool>>(false)};
    bool auditionActive_ = false;
    juce::String remoteStatusNote_;

    juce::Label titleLbl_{"", "AI ASSIST — LIVE PATCH DIFF & SANITY PREVIEW"};
    juce::Label promptLbl_;
    juce::TextEditor summaryBox_;
    juce::TextButton auditionBtn_{"Audition Note"};
    juce::TextButton cancelBtn_{"Cancel"};
    juce::TextButton applyBtn_{"Apply to Studio (1 Undo)"};
};

} // namespace plugit::editor
