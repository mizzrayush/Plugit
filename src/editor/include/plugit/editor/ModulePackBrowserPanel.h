#pragma once
#include "plugit/editor/StudioPreferences.h"
#include "plugit/model/ModulePackager.h"
#include <filesystem>
#include <functional>
#include <juce_gui_basics/juce_gui_basics.h>
#include <vector>

namespace plugit::editor {

// Dedicated searchable Module Pack & Preset browser supporting:
// - Tabs: [ All | Installed | Rack | Presets ]
// - Keyword filtering ("rack", author, module tags)
// - Installing .plugmodpack with clean folder replacement & extracting All to Rack Modules
class ModulePackBrowserPanel : public juce::Component,
                               private juce::ListBoxModel {
public:
    enum class FilterTab { All = 0, Installed = 1, Rack = 2, Presets = 3 };

    explicit ModulePackBrowserPanel(StudioPreferences& prefs);

    void setOnStatusChanged(std::function<void(const juce::String&)> cb) { onStatus_ = std::move(cb); }
    void refreshLibraryScan();

    void paint(juce::Graphics& g) override;
    void resized() override;

private:
    struct CatalogRow {
        std::string title;
        std::string subtitle;
        std::string tags;
        std::filesystem::path path;
        bool isRack = false;
        bool isPreset = false;
    };

    int getNumRows() override;
    void paintListBoxItem(int row, juce::Graphics& g, int w, int h, bool selected) override;
    void selectedRowsChanged(int lastRowSelected) override;

    void setTab(FilterTab t);
    void applyFilter();
    void installPackFromChooser();
    void bulkExtractAllToRack();

    StudioPreferences& prefs_;
    FilterTab activeTab_ = FilterTab::All;
    std::vector<CatalogRow> allRows_;
    std::vector<CatalogRow> visibleRows_;
    int selectedRow_ = -1;
    std::function<void(const juce::String&)> onStatus_;

    juce::TextButton tabAllBtn_{"All"};
    juce::TextButton tabInstalledBtn_{"Installed"};
    juce::TextButton tabRackBtn_{"Rack"};
    juce::TextButton tabPresetsBtn_{"Presets"};
    juce::TextEditor searchEdit_;
    juce::ListBox listBox_{"ModulePackList", this};
    juce::TextButton installPackBtn_{"Install Pack..."};
    juce::TextButton addAllRackBtn_{"Add All to Rack"};
    juce::Label statusLbl_;
    std::unique_ptr<juce::FileChooser> chooser_;
};

} // namespace plugit::editor
