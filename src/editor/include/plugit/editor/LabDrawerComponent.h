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
    [[nodiscard]] bool hasPrevSeed() const noexcept { return hasPrevSeed_; }
    [[nodiscard]] uint32_t currentSeed() const noexcept { return seedValue_; }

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
    void styleSegmentedRow();

    runtime::PlugitAudioProcessor& processor_;
    StudioPreferences& prefs_;

    model::LabMode mode_ = model::LabMode::Instrument;
    model::LabVoicing voicing_ = model::LabVoicing::Auto;
    model::LabVoicesChoice voices_ = model::LabVoicesChoice::Auto;
    model::LabGlideChoice glide_ = model::LabGlideChoice::Auto;
    model::LabSourceType source_ = model::LabSourceType::Auto;
    model::LabPanelTheme panelTheme_ = model::LabPanelTheme::Night;
    std::vector<std::string> selectedInstrTags_;
    std::vector<std::string> selectedFxTags_;
    bool createNewPatch_ = true;
    bool wrapFxInSubgraph_ = false;
    bool replaceSelectedSubgraph_ = false;
    bool generateFrontPanel_ = true;
    bool recipeExpanded_ = true;
    bool buildExpanded_ = true;
    bool panelExpanded_ = true;
    uint32_t seedValue_ = 0;
    uint32_t prevSeed_ = 0;
    bool hasPrevSeed_ = false;
    bool abShowingPrev_ = false;
    int prevComplexity_ = 50;
    int prevCreativity_ = 55;

    uint64_t activeContainerId_ = 0;
    uint64_t selectedNodeId_ = 0;
    const model::PatchDocument* activeContainerDoc_ = nullptr;
    model::LabGenerationSummary lastSummary_{};

    std::unique_ptr<juce::LookAndFeel> labLnf_;

    // Header Hero + Patch Type Dropdown (MNodes PDF Superset)
    juce::Label titleLbl_{"", "Generate an instrument or FX chain."};
    juce::Label subtitleLbl_{"", "THE LAB"};
    juce::Label patchTypeLbl_{"", "Patch Type"};
    juce::ComboBox patchTypeCombo_;

    // Scrollable 3 Accordion Cards Viewport
    juce::Viewport viewport_;
    std::unique_ptr<juce::Component> cardsContent_;

    // Card 1: Recipe
    juce::TextButton cardRecipeHdr_{"Recipe"};
    juce::Label presetLbl_{"", "Preset"};
    juce::ComboBox presetCombo_;
    juce::Label voicingLbl_{"", "Voicing"};
    juce::ComboBox voicingCombo_;
    juce::Label voicesLbl_{"", "Voices"};
    juce::ComboBox voicesCombo_;
    juce::Label glideLbl_{"", "Glide"};
    juce::ComboBox glideCombo_;
    juce::Label sourceLbl_{"", "Source"};
    juce::ComboBox sourceCombo_;
    juce::Label tagsLbl_{"", "Flavour Tags"};
    std::vector<std::unique_ptr<juce::TextButton>> instrTagButtons_;
    std::vector<std::unique_ptr<juce::TextButton>> fxTagButtons_;
    juce::Label complexityLbl_{"", "Complexity"};
    juce::Label complexityValLbl_{"", "50%"};
    juce::Slider complexitySlider_;

    // Card 2: Build
    juce::TextButton cardBuildHdr_{"Build"};
    juce::ToggleButton createNewToggle_{"Create new patch"};
    juce::ToggleButton wrapFxToggle_{"Wrap FX in subgraph"};
    juce::ToggleButton replaceSubToggle_{"Replace selected subgraph"};
    juce::Label seedLbl_{"", "Seed"};
    juce::TextEditor seedEdit_;
    juce::TextButton diceBtn_{"Roll"};
    juce::TextButton varyBtn_{"Vary ±15%"};
    juce::TextButton abSeedBtn_{"A/B"};
    juce::Label sanityBadgeLbl_;

    // Card 3: Front Panel
    juce::TextButton cardPanelHdr_{"Front Panel"};
    juce::Label creativityLbl_{"", "Creativity"};
    juce::Label creativityValLbl_{"", "55%"};
    juce::Slider creativitySlider_;
    juce::Label panelThemeLbl_{"", "Theme"};
    juce::ComboBox themeCombo_;
    juce::ToggleButton generatePanelToggle_{"Generate front panel"};
    juce::TextButton regenPanelBtn_{"Regenerate panel"};

    // Sticky Footer
    juce::Label targetCaptionLbl_;
    juce::TextButton generateBtn_{"Generate"};
};

} // namespace plugit::editor
