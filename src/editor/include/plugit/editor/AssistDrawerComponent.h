#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "plugit/editor/AssistByokClient.h"
#include "plugit/editor/LocalGgufClient.h"
#include "plugit/editor/PlugitLookAndFeel.h"
#include "plugit/editor/ReferenceImageDecoder.h"
#include "plugit/editor/StudioPreferences.h"
#include "plugit/model/AssistEngine.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include <atomic>
#include <functional>
#include <memory>
#include <vector>

namespace plugit::editor {

class AssistDrawerComponent final : public juce::Component {
public:
    AssistDrawerComponent(runtime::PlugitAudioProcessor& processor, StudioPreferences& prefs);
    ~AssistDrawerComponent() override;

    void setPromptText(const juce::String& text);
    void setEffortTier(model::AssistEffortTier tier);
    void setEngineMode(const std::string& mode);
    void setEditScope(model::AssistEditScope scope);
    void setRestrictToSelection(bool enabled);
    [[nodiscard]] bool restrictToSelection() const noexcept { return restrictToSelection_; }
    void setActiveSelection(std::vector<uint64_t> nodeIds, std::vector<uint64_t> widgetIds);
    void setSelectedNodeIds(std::vector<uint64_t> nodeIds);
    void setSelectedWidgetIds(std::vector<uint64_t> widgetIds);
    void generateThreeCandidates();
    bool selectCandidate(int index);
    bool applySelectedCandidate();
    void dismissCandidates();
    [[nodiscard]] size_t candidateCount() const noexcept { return candidates_.size(); }
    bool revertTurnAt(size_t index);
    bool branchTurnAt(size_t index);
    void attachAudioReferenceWav(const std::filesystem::path& wavPath);
    [[nodiscard]] const std::string& attachedAudioDescriptor() const noexcept { return attachedAudioDescriptor_; }
    void cancelActiveRequest();
    void setStyleEnabled(bool enabled);
    void reloadActiveStyleProfile();
    void syncHistoryFromDocument();
    void submitPrompt(bool dryRunDiffOnly = false);
    void handleAsyncResponse(const std::string& prompt,
                             const model::AssistExecutionOptions& opts,
                             bool dryRunDiffOnly,
                             bool useLocal,
                             ByokResponse resp,
                             nlohmann::json beforeSnapshot = {});
    void validateCurrentPatch();
    void copyLastDiagnostics();

    [[nodiscard]] const std::vector<model::AssistTurnRecord>& history() const noexcept { return history_; }
    [[nodiscard]] const model::StyleProfile& activeStyle() const noexcept { return loadedStyle_; }
    [[nodiscard]] bool showsFolderNotFoundWarning() const noexcept;
    [[nodiscard]] juce::String styleStatusText() const { return styleStatusLbl_.getText(); }

    void paint(juce::Graphics& g) override;
    void resized() override;
    void mouseDown(const juce::MouseEvent& e) override;

    [[nodiscard]] size_t renderedSwatchCount() const noexcept { return swatchChips_.size(); }
    bool clickSwatchAtIndex(size_t index, bool applyRestyleNow);
    [[nodiscard]] juce::String lastSwatchActionText() const { return lastSwatchNote_; }

    std::function<void()> onPatchMutated;
    std::function<void()> onUndoRequested;
    std::function<void(const std::string&, const model::AssistExecutionOptions&)> onOpenDiffDialog;
    std::function<void(const std::filesystem::path&)> onOpenStyleEditor;

private:
    class HistoryListPanel;

    void showStyleFolderMenu();
    void openNewStyleFolderDialog(std::string_view exampleId);
    void openChooseStyleFolderDialog();
    void updateSelectionScopeNote();
    void updateStyleStatusUi();
    void rebuildSwatchChips();
    void refreshModeButtonsUi();

    struct SwatchChip {
        juce::Rectangle<float> bounds;
        uint32_t argb = 0;
    };
    std::vector<SwatchChip> swatchChips_;
    juce::String lastSwatchNote_;

    runtime::PlugitAudioProcessor& processor_;
    StudioPreferences& prefs_;

    model::AssistEffortTier effort_ = model::AssistEffortTier::Standard;
    model::AssistEditScope scope_ = model::AssistEditScope::CreateNew;
    model::StyleProfile loadedStyle_{};
    std::vector<model::AssistTurnRecord> history_;
    std::shared_ptr<std::atomic<bool>> cancelAsync_{std::make_shared<std::atomic<bool>>(false)};
    bool requestInFlight_ = false;

    // Header
    juce::Label titleLbl_{"", "AI Assist"};
    juce::TextButton validateBtn_{"Check"};
    juce::TextButton copyDiagBtn_{"Copy"};
    juce::TextButton clearHistBtn_{"Clear"};

    // Quick Style Bar + Reference Swatches Strip (6.74-6.77)
    juce::TextButton styleTogglePill_{"Style: ON"};
    juce::TextButton styleMenuBtn_{"Style..."};
    juce::Label styleStatusLbl_;
    juce::Label rulesMeterLbl_;

    // Conversation History & Diff Preview Viewport
    juce::Viewport histViewport_;
    std::unique_ptr<juce::Component> histPanel_;

    // Bottom Sticky Composer
    juce::TextButton engDetBtn_{"Det"};
    juce::TextButton engLocalBtn_{"Local"};
    juce::TextButton engCloudBtn_{"Cloud"};
    juce::TextButton scopeNewBtn_{"New"};
    juce::TextButton scopeEditBtn_{"Edit"};
    juce::TextButton scopeDspBtn_{"DSP"};
    juce::TextButton scopeUiBtn_{"UI"};
    juce::TextButton scopeSelBtn_{"Sel"};
    juce::TextButton candABtn_{"A"};
    juce::TextButton candBBtn_{"B"};
    juce::TextButton candCBtn_{"C"};
    juce::TextButton candApplyBtn_{"Apply"};
    juce::TextButton candCloseBtn_{"x"};
    bool restrictToSelection_ = false;
    std::vector<uint64_t> selectedNodeIds_;
    std::vector<uint64_t> selectedWidgetIds_;
    std::string attachedAudioDescriptor_;
    nlohmann::json pendingBeforeSnap_;
    struct AssistCandidateSlot {
        std::string label;
        nlohmann::json patchJson;
        model::AssistTurnRecord turn;
    };
    std::vector<AssistCandidateSlot> candidates_;
    int activeCandidateIdx_ = -1;
    nlohmann::json preCandidateSnapshot_;
    juce::TextButton effQuickBtn_{"Quick"};
    juce::TextButton effStdBtn_{"Standard"};
    juce::TextButton effCraftBtn_{"Crafted"};
    juce::TextButton restyleOpenBtn_{"Restyle Panel"};
    juce::TextButton promptsBtn_{"Prompts..."};
    juce::TextButton diffBtn_{"Diff"};
    juce::TextEditor promptEdit_;
    juce::TextButton sendBtn_{"Send"};

    std::unique_ptr<juce::FileChooser> fileChooser_;
};

} // namespace plugit::editor
