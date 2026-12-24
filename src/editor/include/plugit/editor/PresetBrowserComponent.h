#pragma once
#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include "plugit/editor/StudioPreferences.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include <array>
#include <functional>
#include <memory>
#include <vector>

namespace plugit::editor {

/**
 * @brief MNodes-parity Files & Preset Browser with List/Cards toggle, Size slider,
 *        All|Factory|User|Favs|Recent|Samples tabs, non-blocking .wav/.aiff waveform audition strip,
 *        Edit Info / Duplicate / Locate Missing / Collect All & Export (.plugitbundle).
 */
class PresetBrowserComponent : public juce::Component,
                               private juce::ListBoxModel,
                               private juce::Timer {
public:
    PresetBrowserComponent(runtime::PlugitAudioProcessor& processor, StudioPreferences* prefs = nullptr);
    ~PresetBrowserComponent() override;

    void paint(juce::Graphics& g) override;
    void resized() override;
    void mouseDown(const juce::MouseEvent& e) override;
    void lookAndFeelChanged() override;
    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override;
    void refreshUserPresets();

    enum class ScopeFilter { All = 0, Factory = 1, User = 2, Favorites = 3, Recent = 4, Samples = 5 };
    enum class SortMode { AToZ = 0, ZToA = 1, Category = 2, Recent = 3 };
    enum class PurposeFilter { All = 0, Instrument = 1, Effect = 2, Midi = 3 };

    void setSortMode(SortMode mode);
    void setPurposeFilter(PurposeFilter purpose);
    [[nodiscard]] size_t filteredRowCount() const noexcept { return filteredRows_.size(); }
    void selectRowForInspection(int row);
    [[nodiscard]] int selectedRowIndex() const noexcept { return listBox_.getSelectedRow(); }
    void setActiveTagFilters(std::vector<std::string> tags);
    [[nodiscard]] const std::vector<std::string>& activeTagFilters() const noexcept { return activeTags_; }
    void showTagsFilterMenu();
    void showVersionsMenu();
    static bool renderPresetPreviewWav(
        const nodes::NodeRegistry& registry,
        const model::PatchDocument& doc,
        const juce::File& outWavFile,
        double sampleRateHz = 48000.0);

    std::function<void()> onPresetLoaded;

private:

    struct PresetRow {
        bool isFactory = true;
        bool isSample = false;
        bool isMissing = false;
        std::string idOrPath;
        std::string name;
        std::string category;
        std::string purpose{"All"};
    };

    int getNumRows() override;
    void paintListBoxItem(int rowNumber, juce::Graphics& g, int width, int height, bool rowIsSelected) override;
    void listBoxItemClicked(int row, const juce::MouseEvent& e) override;
    void listBoxItemDoubleClicked(int row, const juce::MouseEvent& e) override;
    void timerCallback() override;

    void loadRow(const PresetRow& r);
    void confirmAndLoadRow(const PresetRow& r);
    void promptTrashUserPreset(const PresetRow& r);
    void previewSampleFile(const juce::File& f);
    void stopSamplePreview();
    void saveToUserBank();
    void exportPlugitBundle();
    void editPatchInfoDialog(const PresetRow& r);
    void locateMissingPatch(const PresetRow& r);
    void refilter();

    runtime::PlugitAudioProcessor& processor_;
    StudioPreferences* prefs_ = nullptr;
    ScopeFilter scope_ = ScopeFilter::All;
    SortMode sortMode_ = SortMode::AToZ;
    PurposeFilter purposeFilter_ = PurposeFilter::All;
    bool cardsView_ = false;
    int itemSize_ = 36;

    juce::AudioFormatManager formatManager_;
    std::array<float, 96> sampleWaveform_{};
    juce::AudioBuffer<float> previewAudioBuf_;
    int previewReadPos_ = 0;
    juce::String previewSampleName_;
    bool previewPlaying_ = false;
    float previewPhase_ = 0.0f;

    juce::Label headerLabel_;
    juce::TextEditor searchBox_;
    juce::TextButton tabAllBtn_{"All"};
    juce::TextButton tabFactoryBtn_{"Fac"};
    juce::TextButton tabUserBtn_{"User"};
    juce::TextButton tabFavBtn_{"Fav"};
    juce::TextButton tabRecentBtn_{"Rec"};
    juce::TextButton tabSamplesBtn_{"Wav"};
    juce::TextButton viewModeBtn_{"Cards"};
    juce::Slider sizeSlider_;
    juce::TextButton savePresetBtn_{"+ Save"};
    juce::TextButton bundleBtn_{"Bundle"};
    juce::TextButton refreshBtn_{"Sync"};
    juce::TextButton tagsBtn_{"Tags"};
    juce::TextButton versionsBtn_{"Ver"};
    juce::ComboBox sortCombo_;
    juce::ComboBox purposeCombo_;
    std::vector<std::string> activeTags_;
    juce::ListBox listBox_;

    // Non-blocking sample audition footer
    juce::TextButton playPreviewBtn_{"Play"};
    juce::ToggleButton autoPreviewToggle_{"Auto"};
    juce::Slider previewVolSlider_;
    juce::Rectangle<int> previewWaveBounds_;
    std::unique_ptr<juce::FileChooser> fileChooser_;

    std::vector<PresetRow> allRows_;
    std::vector<PresetRow> filteredRows_;
};

} // namespace plugit::editor
