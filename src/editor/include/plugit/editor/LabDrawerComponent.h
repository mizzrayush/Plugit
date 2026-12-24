#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "plugit/editor/PlugitLookAndFeel.h"
#include "plugit/editor/ReferenceImageDecoder.h"
#include "plugit/editor/StudioPreferences.h"
#include "plugit/model/LabEngine.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace plugit::editor {

class LabDrawerComponent final : public juce::Component {
public:
    LabDrawerComponent(runtime::PlugitAudioProcessor& processor, StudioPreferences& prefs);
    ~LabDrawerComponent() override;

    void refreshDestinationCaption(
        const model::PatchDocument* activeContainerDoc = nullptr,
        uint64_t activeContainerNodeId = 0,
        uint64_t selectedNodeId = 0);

    [[nodiscard]] model::LabRecipe currentRecipe() const;
    [[nodiscard]] const model::LabGenerationSummary& lastSummary() const noexcept { return lastSummary_; }
    [[nodiscard]] bool areVoiceButtonsEnabled() const noexcept { return voicesCombo_.isEnabled(); }
    [[nodiscard]] juce::String targetCaptionText() const { return targetCaptionLbl_.getText(); }
    [[nodiscard]] bool hasOverlappingVisibleChildren() const noexcept;

    void setLabMode(model::LabMode mode);
    void setVoicing(model::LabVoicing v);
    void setCreateNewPatch(bool v);
    void setReplaceSelectedSubgraph(bool v);
    void applyPresetById(std::string_view presetIdOrName);
    void triggerGenerate();
    void triggerRegeneratePanel();
    void triggerVariation();
    void toggleAbSeed();

    // Endless Lab extensions (user presets, seed history, favorites, breeding, section locks & partial re-roll)
    void saveCurrentAsUserPreset(const std::string& name);
    bool deleteSelectedUserPreset();
    void toggleCurrentSeedFavorite();
    void triggerBreedWithHistory();
    void triggerSectionReroll(model::LabSectionTarget target);
    void setSectionLock(model::LabSectionTarget target, bool locked);
    void selectHistoryIndex(size_t idx);

    [[nodiscard]] bool hasPrevSeed() const noexcept { return hasPrevSeed_; }
    [[nodiscard]] uint32_t currentSeed() const noexcept { return seedValue_; }
    [[nodiscard]] size_t seedHistoryCount() const noexcept { return prefs_.labSeedHistory.size(); }
    [[nodiscard]] size_t userPresetCount() const noexcept { return prefs_.userLabPresets.size(); }

    void paint(juce::Graphics& g) override;
    void resized() override;

    std::function<void(const model::LabGenerationSummary&)> onPatchGenerated;
    std::function<model::PatchDocument*()> getActiveContainerDoc;
    std::function<uint64_t()> getActiveContainerId;
    std::function<uint64_t()> getSelectedNodeId;

private:
    class CardsContent;
    class MNodesLabLookAndFeel;

    void initCardsViewport();
    void addCardChild(juce::Component& c);
    void syncControlsFromState();
    void applyRecipeToPrefs() const;
    void applyRecipeToUi(const model::LabRecipe& r);
    void rebuildPresetCombo();
    void rebuildHistoryCombo();
    void recordSeedInHistory(const model::LabGenerationSummary& sum, const model::LabRecipe& rec);
    void updateFxStageSummaryLabel();
    void updateFavoriteButtonState();
    void styleSegmentedRow();

    runtime::PlugitAudioProcessor& processor_;
    StudioPreferences& prefs_;

    model::LabMode mode_ = model::LabMode::Instrument;
    model::LabVoiceArchitecture architecture_ = model::LabVoiceArchitecture::Auto;
    model::LabVoicing voicing_ = model::LabVoicing::Auto;
    model::LabVoicesChoice voices_ = model::LabVoicesChoice::Auto;
    model::LabGlideChoice glide_ = model::LabGlideChoice::Auto;
    model::LabSourceType source_ = model::LabSourceType::Auto;
    model::LabFilterFamily filterFamily_ = model::LabFilterFamily::Auto;
    model::LabModSource modSource_ = model::LabModSource::Auto;
    model::LabLayerMode layerMode_ = model::LabLayerMode::Auto;
    bool velocityMod_ = true;
    bool keyTrack_ = true;
    bool perNoteDrift_ = true;
    bool autoPlayClock_ = false;
    bool blendFlavourTags_ = true;
    std::vector<std::string> selectedInstrTags_;
    std::vector<std::string> selectedFxTags_;
    std::vector<std::string> explicitFxStageIds_;
    bool createNewPatch_ = true;
    bool wrapFxInSubgraph_ = false;
    bool replaceSelectedSubgraph_ = false;
    bool generateFrontPanel_ = true;
    model::LabPanelTheme panelTheme_ = model::LabPanelTheme::Night;
    model::LabPanelSkinChoice panelSkin_ = model::LabPanelSkinChoice::Auto;
    model::LabPanelLayoutChoice panelLayout_ = model::LabPanelLayoutChoice::Auto;
    bool useWebViewSkin_ = false;
    model::LabSectionLocks sectionLocks_{};
    model::LabSectionSeeds lastSectionSeeds_{};

    bool recipeExpanded_ = true;
    bool locksExpanded_ = true;
    bool buildExpanded_ = true;
    bool panelExpanded_ = true;
    uint32_t seedValue_ = 0;
    uint32_t prevSeed_ = 0;
    bool hasPrevSeed_ = false;
    bool abShowingPrev_ = false;
    int prevComplexity_ = 50;
    int prevCreativity_ = 55;
    std::string selectedUserPresetId_;

    uint64_t activeContainerId_ = 0;
    uint64_t selectedNodeId_ = 0;
    const model::PatchDocument* activeContainerDoc_ = nullptr;
    model::LabGenerationSummary lastSummary_{};

    std::unique_ptr<juce::LookAndFeel> labLnf_;

    // Header Hero + Patch Type Dropdown (7 modes)
    juce::Label titleLbl_{"", "Generate synths, drums, FX & rigs."};
    juce::Label subtitleLbl_{"", "THE LAB"};
    juce::Label patchTypeLbl_{"", "Mode"};
    juce::ComboBox patchTypeCombo_;

    // Scrollable 4 Accordion Cards Viewport
    juce::Viewport viewport_;
    std::unique_ptr<juce::Component> cardsContent_;

    // Card 1: Recipe
    juce::TextButton cardRecipeHdr_{"Recipe"};
    juce::Label presetLbl_{"", "Preset"};
    juce::ComboBox presetCombo_;
    juce::TextEditor presetNameEdit_;
    juce::TextButton savePresetBtn_{"Save"};
    juce::TextButton deletePresetBtn_{"Del"};
    juce::Label archLbl_{"", "Arch"};
    juce::ComboBox archCombo_;
    juce::Label voicingLbl_{"", "Voicing"};
    juce::ComboBox voicingCombo_;
    juce::Label voicesLbl_{"", "Voices"};
    juce::ComboBox voicesCombo_;
    juce::Label glideLbl_{"", "Glide"};
    juce::ComboBox glideCombo_;
    juce::Label sourceLbl_{"", "Source"};
    juce::ComboBox sourceCombo_;
    juce::Label layerLbl_{"", "Layer"};
    juce::ComboBox layerCombo_;
    juce::Label filterLbl_{"", "Filter"};
    juce::ComboBox filterCombo_;
    juce::Label modLbl_{"", "Mod"};
    juce::ComboBox modCombo_;
    juce::ToggleButton velModToggle_{"Velocity mod"};
    juce::ToggleButton keyTrackToggle_{"Key track"};
    juce::ToggleButton driftToggle_{"Per-note drift"};
    juce::ToggleButton autoClockToggle_{"Auto clock"};
    juce::ToggleButton blendTagsToggle_{"Blend tags"};
    juce::Label tagsLbl_{"", "Flavour Tags"};
    std::vector<std::unique_ptr<juce::TextButton>> instrTagButtons_;
    std::vector<std::unique_ptr<juce::TextButton>> fxTagButtons_;
    juce::Label fxStageLbl_{"", "FX Slot"};
    juce::ComboBox fxStageCombo_;
    juce::TextButton fxStageAddBtn_{"+"};
    juce::TextButton fxStageClearBtn_{"Clr"};
    juce::Label fxStageSummaryLbl_;
    juce::Label complexityLbl_{"", "Complexity"};
    juce::Label complexityValLbl_{"", "50%"};
    juce::Slider complexitySlider_;

    // Card 2: Section Locks & Partial Re-roll
    juce::TextButton cardLocksHdr_{"Section Locks & Re-roll"};
    juce::ToggleButton lockOscBtn_{"Lock Osc"};
    juce::ToggleButton lockFltBtn_{"Lock Filter"};
    juce::ToggleButton lockEnvBtn_{"Lock Env"};
    juce::ToggleButton lockModBtn_{"Lock Mod"};
    juce::ToggleButton lockFxBtn_{"Lock FX"};
    juce::ToggleButton lockPanelBtn_{"Lock Panel"};
    juce::TextButton rerollOscBtn_{"Re-roll Osc"};
    juce::TextButton rerollFltBtn_{"Re-roll Flt"};
    juce::TextButton rerollEnvBtn_{"Re-roll Env"};
    juce::TextButton rerollModBtn_{"Re-roll Mod"};
    juce::TextButton rerollFxBtn_{"Re-roll FX"};
    juce::TextButton rerollPanelBtn_{"Re-roll UI"};

    // Card 3: Build, History & Breeding
    juce::TextButton cardBuildHdr_{"Build & History"};
    juce::ToggleButton createNewToggle_{"Create new patch"};
    juce::ToggleButton wrapFxToggle_{"Wrap FX in subgraph"};
    juce::ToggleButton replaceSubToggle_{"Replace selected subgraph"};
    juce::Label seedLbl_{"", "Seed"};
    juce::TextEditor seedEdit_;
    juce::TextButton diceBtn_{"Roll"};
    juce::TextButton varyBtn_{"Vary ±15%"};
    juce::TextButton abSeedBtn_{"A/B"};
    juce::Label historyLbl_{"", "History"};
    juce::ComboBox historyCombo_;
    juce::TextButton favSeedBtn_{"Fav"};
    juce::TextButton breedBtn_{"Breed A×B"};
    juce::Label sanityBadgeLbl_;

    // Card 4: Front Panel
    juce::TextButton cardPanelHdr_{"Front Panel"};
    juce::Label creativityLbl_{"", "Creativity"};
    juce::Label creativityValLbl_{"", "55%"};
    juce::Slider creativitySlider_;
    juce::Label panelThemeLbl_{"", "Theme"};
    juce::ComboBox themeCombo_;
    juce::Label panelSkinLbl_{"", "Skin"};
    juce::ComboBox panelSkinCombo_;
    juce::Label panelLayoutLbl_{"", "Layout"};
    juce::ComboBox panelLayoutCombo_;
    juce::ToggleButton useWebViewToggle_{"WebView2 HTML skin"};
    juce::ToggleButton generatePanelToggle_{"Generate front panel"};
    juce::TextButton regenPanelBtn_{"Regenerate panel"};

    // Sticky Footer
    juce::Label targetCaptionLbl_;
    juce::TextButton generateBtn_{"Generate"};
};

} // namespace plugit::editor
