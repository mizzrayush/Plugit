#pragma once
#include "plugit/model/ModulePackager.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include <juce_gui_basics/juce_gui_basics.h>
#include <filesystem>
#include <functional>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace plugit::runtime {

/**
 * @brief Commercial searchable Device (.plugdevpreset) & Factory Patch preset browser overlay
 * for ScenePerformComponent (both Studio Perform Mode and standalone/VST3 Exported builds).
 * Purely depends on plugit_model + plugit_runtime + juce_gui_basics (zero editor dependencies).
 */
class DevicePresetBrowserOverlay final
    : public juce::Component
    , private juce::ListBoxModel
{
public:
    enum class FilterTab {
        All = 0,
        Factory,
        User,
        Favorites
    };

    struct CatalogEntry {
        bool isFactoryPatch = false;
        bool isUserPreset = false;
        std::string idOrPath;
        std::string name;
        std::string category{"Custom"};
        std::string author{"User"};
        std::string deviceId;
        std::string tagsSummary;
        size_t paramCount = 0;
        size_t cableCount = 0;
        bool isFavorite = false;
        std::string favoriteKey;
    };

    DevicePresetBrowserOverlay(
        PlugitAudioProcessor& processor,
        std::filesystem::path libraryRoot);
    ~DevicePresetBrowserOverlay() override;

    void setLibraryRoot(std::filesystem::path root);
    void refreshCatalog();

    void setFilterTab(FilterTab tab);
    [[nodiscard]] FilterTab filterTab() const noexcept { return activeTab_; }
    void setSearchQuery(const juce::String& query);
    void setCategoryFilter(const juce::String& category);

    [[nodiscard]] int visibleEntryCount() const noexcept { return static_cast<int>(filtered_.size()); }
    [[nodiscard]] int totalEntryCount() const noexcept { return static_cast<int>(allEntries_.size()); }
    [[nodiscard]] const CatalogEntry* selectedEntry() const noexcept;
    [[nodiscard]] int selectedRowIndex() const noexcept { return selectedRow_; }

    void selectRow(int row);
    bool loadSelected();
    bool toggleFavoriteSelected();
    bool saveCurrentPanelAsPreset(const std::string& presetName, const std::string& category, std::string* errOut = nullptr);
    bool saveCurrentAsUserPreset(const std::string& presetName, const std::string& category, const std::string& tags = "", std::string* errOut = nullptr);
    bool duplicateSelected(const std::string& newName, std::string* errOut = nullptr);
    bool renameSelected(const std::string& newName, std::string* errOut = nullptr);
    bool deleteSelected(std::string* errOut = nullptr);
    bool revealUserPresetFolder() const;

    void paint(juce::Graphics& g) override;
    void resized() override;
    bool keyPressed(const juce::KeyPress& key) override;
    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override;

    std::function<void()> onPresetApplied;
    std::function<void()> onRequestClose;

private:
    int getNumRows() override;
    void paintListBoxItem(int rowNumber, juce::Graphics& g, int width, int height, bool rowIsSelected) override;
    void selectedRowsChanged(int lastRowSelected) override;
    void listBoxItemDoubleClicked(int row, const juce::MouseEvent&) override;

    void applyFilters();
    void updateDetailsPane();
    void loadFavoritesFromDisk();
    void saveFavoritesToDisk() const;
    void promptSaveAsDialog();
    void promptRenameDialog();
    void triggerImportDialog();
    void triggerExportDialog();

    PlugitAudioProcessor& processor_;
    std::filesystem::path libraryRoot_;

    FilterTab activeTab_ = FilterTab::All;
    juce::String searchQuery_;
    juce::String categoryFilter_{"All Categories"};

    std::vector<CatalogEntry> allEntries_;
    std::vector<CatalogEntry> filtered_;
    std::set<std::string> favoriteKeys_;
    int selectedRow_ = -1;

    juce::Label titleLabel_;
    juce::TextButton closeBtn_{"Close"};
    juce::TextButton tabAllBtn_{"All"};
    juce::TextButton tabFactoryBtn_{"Factory"};
    juce::TextButton tabUserBtn_{"User"};
    juce::TextButton tabFavsBtn_{"Favs"};
    juce::TextEditor searchBox_;
    juce::ComboBox categoryBox_;
    juce::ListBox listBox_{"PresetList", this};

    juce::Label detailTitleLabel_;
    juce::Label detailMetaLabel_;
    juce::Label detailStatsLabel_;
    juce::TextButton favBtn_{"Favorite"};
    juce::TextButton loadBtn_{"Load Preset"};
    juce::TextButton saveAsBtn_{"Save As..."};
    juce::TextButton dupBtn_{"Duplicate"};
    juce::TextButton renameBtn_{"Rename"};
    juce::TextButton delBtn_{"Delete"};
    juce::TextButton revealBtn_{"Reveal"};
    juce::TextButton importBtn_{"Import..."};
    juce::TextButton exportBtn_{"Export..."};

    std::unique_ptr<juce::FileChooser> activeChooser_;
};

} // namespace plugit::runtime
