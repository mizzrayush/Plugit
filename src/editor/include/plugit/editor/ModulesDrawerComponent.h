#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "plugit/editor/PlugitLookAndFeel.h"
#include "plugit/editor/StudioPreferences.h"
#include "plugit/model/FactoryModuleLibrary6B.h"
#include "plugit/model/ModulePackager.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace plugit::editor {

/**
 * @brief MNodes-faithful + Superset Modules Browser Drawer (Phase 6D).
 * Supports 64 factory modules across 8 curated packs, installed .plugmod/.plugmodpack
 * packs, saved .plugsubgraph files, folded-by-default collection banners persisted
 * per project, inline magnifier search per collection, card Size zoom slider,
 * drag-and-drop onto Canvas/Front-Panel Rack, and live .plugmprst A<->B Preset Morph.
 */
class ModulesDrawerComponent final : public juce::Component,
                                     public juce::FileDragAndDropTarget,
                                     private juce::Timer {
public:
    enum class FilterKind { All = 0, Modules = 1, Racks = 2, Subgraphs = 3 };

    struct ModuleCardEntry {
        bool isFactory = true;
        bool isRackReady = false;
        model::ModuleItemKind kind = model::ModuleItemKind::Module;
        std::string id;
        std::string name;
        std::string author{"Plugit Factory"};
        std::string category;
        std::string description;
        std::string packId;
        std::string packName;
        std::string glyphTag{"MOD"};
        std::vector<std::string> tags;
        int widthHp = 12;
        uint32_t accentColorArgb = 0xff22d3eeu;
        std::filesystem::path sourcePath;
    };

    struct ModuleCollectionSection {
        std::string key;
        std::string title;
        std::string subtitle;
        uint32_t accentColorArgb = 0xff22d3eeu;
        bool isUserPack = false;
        bool isSubgraphGroup = false;
        bool folded = true;
        bool inlineSearchOpen = false;
        std::string inlineSearchQuery;
        std::string coverPngBase64;
        std::filesystem::path coverImagePath;
        juce::Image cachedCoverImage;
        std::vector<ModuleCardEntry> allCards;
        std::vector<ModuleCardEntry> visibleCards;
    };

    enum class DisplayRowKind { CollectionHeader, InlineSearch, ModuleCard };

    struct DisplayRow {
        DisplayRowKind kind = DisplayRowKind::CollectionHeader;
        size_t sectionIndex = 0;
        size_t cardIndex = 0;
        juce::Rectangle<int> bounds;
        juce::Rectangle<int> chevronBounds;
        juce::Rectangle<int> magnifierBounds;
        juce::Rectangle<int> starBounds;
    };

    ModulesDrawerComponent(runtime::PlugitAudioProcessor& processor, StudioPreferences& prefs);
    ~ModulesDrawerComponent() override;

    void paint(juce::Graphics& g) override;
    void paintOverChildren(juce::Graphics& g) override;
    void resized() override;
    bool keyPressed(const juce::KeyPress& key) override;
    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override;

    bool isInterestedInFileDrag(const juce::StringArray& files) override;
    void fileDragEnter(const juce::StringArray& files, int x, int y) override;
    void fileDragExit(const juce::StringArray& files) override;
    void filesDropped(const juce::StringArray& files, int x, int y) override;

    void setFilterKind(FilterKind kind);
    [[nodiscard]] FilterKind filterKind() const noexcept { return filterKind_; }
    void setGlobalSearch(const juce::String& query);
    [[nodiscard]] juce::String globalSearch() const { return searchBox_.getText(); }
    void setTagFilter(const std::string& tag);
    void setFavoritesOnly(bool only);
    void setAllFolded(bool folded);
    void toggleCollectionFold(size_t sectionIdx);
    void setInlineSearchOpen(size_t sectionIdx, bool open);
    void setInlineSearchQuery(size_t sectionIdx, const std::string& query);
    void setCardThumbnailHeight(int heightPx);
    [[nodiscard]] int cardThumbnailHeight() const noexcept { return cardHeightPx_; }

    void refreshCatalog(bool syncFoldFromDocument = true);
    void syncMorphSelectionWithCanvasNode(uint64_t selectedNodeId);
    void focusSearch();

    [[nodiscard]] size_t sectionCount() const noexcept { return sections_.size(); }
    [[nodiscard]] const std::vector<ModuleCollectionSection>& sections() const noexcept { return sections_; }
    [[nodiscard]] const std::vector<DisplayRow>& displayRows() const noexcept { return displayRows_; }
    [[nodiscard]] const std::string& selectedCardId() const noexcept { return selectedCardId_; }
    [[nodiscard]] bool cardMatchesFilters(const ModuleCardEntry& c, const std::string& inlineQuery) const;

    //Callbacks
    std::function<void(const std::string& specId)> onInsertFactoryModule;
    std::function<void(const std::filesystem::path& filePath, const std::string& moduleId)> onInsertPackagedModule;
    std::function<void(const std::filesystem::path& filePath)> onImportSubgraph;
    std::function<void(const std::string& specId)> onOpenModuleHelp;
    std::function<void()> onOpenPackager;
    std::function<void()> onDocumentMutated;

    // Helpers accessed by Cards & Morph implementation translation units
    void drawCollectionHeaderRow(juce::Graphics& g, const DisplayRow& row, bool isHovered, bool isFocused);
    void drawModuleCardRow(juce::Graphics& g, const DisplayRow& row, bool isHovered, bool isSelected, bool isFocused);
    void handleRowMouseDown(const DisplayRow& row, const juce::MouseEvent& e);
    void handleRowMouseDoubleClick(const DisplayRow& row);
    void handleRowMouseDrag(const DisplayRow& row, const juce::MouseEvent& e);
    void showCardContextMenu(const ModuleCardEntry& entry, juce::Point<int> screenPos);

    void rebuildMorphPresetList(const ModuleCardEntry* card);
    void applyMorphBlend(float morphT);
    void applyMorphQuadXY(float morphX, float morphY);
    void setQuadMorphEnabled(bool enabled);
    [[nodiscard]] bool isQuadMorphEnabled() const noexcept { return quadMorphEnabled_; }
    [[nodiscard]] float quadMorphX() const noexcept { return quadMorphX_; }
    [[nodiscard]] float quadMorphY() const noexcept { return quadMorphY_; }
    void setArpAuditionMode(bool arpEnabled);
    [[nodiscard]] bool isArpAuditionMode() const noexcept { return arpAuditionMode_; }
    [[nodiscard]] size_t morphPresetCount() const noexcept { return activePresets_.size(); }

    bool installArchiveFile(const juce::File& file);
    bool installFactoryLibrary(bool forceReinstall = false);
    bool duplicateUserModule(const std::filesystem::path& srcPath, const std::string& newName);
    bool renameUserModule(const std::filesystem::path& srcPath, const std::string& newName);
    bool deleteUserModule(const std::filesystem::path& srcPath);

    void saveSelectedNodePresetInteractive();
    void auditionTestNoteC3();
    void auditionModuleCard(const ModuleCardEntry& entry);
    bool breedActivePresets(uint32_t seed = 0);
    bool randomizeActivePreset(uint32_t seed = 0);
    void openAuthoringDialog();
    static bool renderModuleAuditionPcm(
        const nodes::NodeRegistry& registry,
        const std::string& factorySpecId,
        double sampleRateHz,
        size_t numFrames,
        std::vector<float>& outL,
        std::vector<float>& outR);

private:
    class CardsCanvas;
    class QuadMorphPad;

    void timerCallback() override;
    void rebuildSectionsCatalog();
    void rebuildVisibleDisplayRows();
    void syncInlineSearchEditorBounds();
    void updateFooterSummary();
    void selectCard(const ModuleCardEntry& entry);
    void layoutMorphFooter(juce::Rectangle<int> area);
    [[nodiscard]] juce::Image resolveCoverImage(ModuleCollectionSection& sec);

    runtime::PlugitAudioProcessor& processor_;
    StudioPreferences& prefs_;

    juce::Label titleLbl_{"", "Modules"};
    juce::TextButton foldAllBtn_{"Fold All"};
    juce::TextButton favFilterBtn_{"Favs"};
    juce::TextButton installPackBtn_{"Install..."};
    juce::TextButton packagerBtn_{"..."};

    juce::TextButton tabAllBtn_{"All"};
    juce::TextButton tabModulesBtn_{"Modules"};
    juce::TextButton tabRacksBtn_{"Racks"};
    juce::TextButton tabSubgraphsBtn_{"Subgraphs"};
    juce::TextButton overflowTabsBtn_{"..."};

    juce::TextEditor searchBox_;
    juce::TextButton clearSearchBtn_{"x"};
    juce::ComboBox tagCombo_;

    std::unique_ptr<juce::Viewport> viewport_;
    std::unique_ptr<juce::Component> cardsCanvas_;
    std::unique_ptr<juce::TextEditor> inlineSearchEditor_;
    std::unique_ptr<juce::TextButton> inlineClearBtn_;
    int activeInlineSectionIdx_ = -1;

    // Collapsible .plugmprst Preset & Morph A<->B + Quad A/B/C/D Footer Section
    juce::TextButton morphToggleBtn_{"Module Presets & Morph"};
    juce::TextButton quadToggleBtn_{"Quad"};
    juce::ComboBox presetACombo_;
    juce::ComboBox presetBCombo_;
    juce::ComboBox presetCCombo_;
    juce::ComboBox presetDCombo_;
    juce::Slider morphSlider_;
    std::unique_ptr<juce::Component> quadPad_;
    juce::Label morphTargetLbl_{"", "Select module or node"};
    juce::Label morphValLbl_{"", "50%"};
    juce::TextButton applyABtn_{"A"};
    juce::TextButton applyBBtn_{"B"};
    juce::TextButton saveMprstBtn_{"Save .plugmprst"};
    juce::TextButton arpToggleBtn_{"Arp"};
    juce::TextButton auditionBtn_{"Audition C3"};
    juce::TextButton rndPresetBtn_{"Rnd"};
    juce::TextButton breedPresetBtn_{"Breed"};
    std::unique_ptr<juce::Component> authoringOverlay_;
    bool morphExpanded_ = true;
    bool quadMorphEnabled_ = false;
    bool arpAuditionMode_ = false;
    float quadMorphX_ = 0.5f;
    float quadMorphY_ = 0.5f;
    int arpStepIdx_ = 0;
    int arpLastMidiNote_ = -1;
    bool fileDragHover_ = false;

    juce::Label sizeLbl_{"", "Size"};
    juce::Slider sizeSlider_;
    juce::Label statusLbl_;

    FilterKind filterKind_ = FilterKind::All;
    std::string activeTagFilter_{"All"};
    bool favoritesOnly_ = false;
    bool allFoldedState_ = true;
    int cardHeightPx_ = 54;

    std::vector<ModuleCollectionSection> sections_;
    std::vector<DisplayRow> displayRows_;
    std::string selectedCardId_;
    uint64_t activeTargetNodeId_ = 0;
    std::vector<model::ModulePresetArchive> activePresets_;
    int hoveredRowIdx_ = -1;
    int focusedRowIdx_ = 0;
    bool dragStartedForPress_ = false;
    bool auditionActive_ = false;

    std::unique_ptr<juce::FileChooser> fileChooser_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(ModulesDrawerComponent)
};

} // namespace plugit::editor
