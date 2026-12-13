#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "plugit/model/FactoryPresetBank.h"
#include "plugit/model/FactoryPresetCapture.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include <filesystem>
#include <functional>
#include <memory>
#include <string>

namespace plugit::editor {

// Phase 7 Section B2 (tasks 7.21 - 7.29): authoring dialog for the factory
// preset bank that Direct Export bakes into the plugin. Modeless over the
// export dialog. Every edit commits the whole bank through
// `PatchDocument::setExportFactoryBank`, so it is one undo step and the
// project file always carries the latest list.
//
// Styling reuses the existing theme tokens (`theme::live`) and the same
// dark-card layout as `ExportDialogComponent`, so the UI stays consistent.
class FactoryPresetBankDialog final : public juce::Component,
                                      private juce::ListBoxModel,
                                      private juce::DragAndDropTarget {
public:
    explicit FactoryPresetBankDialog(runtime::PlugitAudioProcessor& processor);
    ~FactoryPresetBankDialog() override;

    std::function<void()> onClose;
    std::function<void()> onBankChanged;

    void paint(juce::Graphics& g) override;
    void resized() override;
    bool keyPressed(const juce::KeyPress& key) override;

    // ListBoxModel
    int getNumRows() override;
    void paintListBoxItem(int row, juce::Graphics& g, int width, int height, bool selected) override;
    juce::var getDragSourceDescription(const juce::SparseSet<int>& rows) override;
    void selectedRowsChanged(int lastRowSelected) override;
    void listBoxItemDoubleClicked(int row, const juce::MouseEvent&) override;

    // DragAndDropTarget: drop a dragged row onto another row to reorder (7.23).
    bool isInterestedInDragSource(const SourceDetails& details) override;
    void itemDropped(const SourceDetails& details) override;

    // Testable core (also driven by the buttons). Each returns false and fills
    // `lastError_` when it refuses.
    void reloadBank();
    [[nodiscard]] const model::FactoryPresetBank& bank() const noexcept { return working_; }
    [[nodiscard]] const std::string& lastError() const noexcept { return lastError_; }
    [[nodiscard]] int selectedRow() const noexcept { return selectedRow_; }
    void selectRow(int row);

    bool captureCurrentState(const std::string& name, const std::string& category);
    bool renameSelected(const std::string& newName);
    bool setSelectedCategory(const std::string& category);
    bool duplicateSelected();
    bool deleteSelected();
    bool moveSelected(int delta);
    bool setSelectedDefault();
    bool setSelectedIncludeInExport(bool include);
    bool dropStaleValues();
    bool saveBankToFile(const std::filesystem::path& path);
    bool loadBankFromFile(const std::filesystem::path& path);
    [[nodiscard]] model::FactoryPresetImportReport importFolder(const std::filesystem::path& folder);
    bool previewSelected();
    void cancelPreview();

    [[nodiscard]] bool hasUnsavedChanges() const;
    [[nodiscard]] bool hasActivePreview() const noexcept { return !previewSnapshotJson_.empty(); }
    [[nodiscard]] std::filesystem::path revealTargetPath() const;

private:
    void commitAndRefresh(const char* description);
    bool commit(const char* description);
    void refreshAfterEdit(int selectRowIndex);
    void moveRowTo(const std::string& presetId, int insertIndex);
    void updateButtons();
    void updateHeader();
    [[nodiscard]] const model::FactoryPresetSpec* selectedPreset() const;
    std::string uniquePresetId() const;

    void promptCapture();
    void promptRename();
    void promptCategory();
    void promptSaveAs();
    void promptOpen();
    void promptImportFolder();
    void confirmClose();

    runtime::PlugitAudioProcessor& processor_;
    model::FactoryPresetBank working_;
    std::string savedSerialized_;         // for the unsaved-changes guard
    std::string previewSnapshotJson_;     // pre-preview project state
    std::filesystem::path lastBankFilePath_;
    model::FactoryPresetStaleReport stale_;
    std::string lastError_;
    int selectedRow_ = -1;

    juce::Label titleLabel_;
    juce::Label hintLabel_;
    juce::Label statusLabel_;
    juce::Label nameLabel_;
    juce::Label categoryLabel_;
    juce::Label defaultLabel_;
    juce::TextEditor nameEdit_;
    juce::TextEditor categoryEdit_;
    juce::ToggleButton defaultToggle_{"Set as default"};
    juce::ToggleButton includeToggle_{"Include in Export"};
    juce::ListBox listBox_;
    juce::TextButton closeBtn_{"Close"};
    juce::TextButton captureBtn_{"Capture Current State"};
    juce::TextButton renameBtn_{"Rename"};
    juce::TextButton categoryBtn_{"Category..."};
    juce::TextButton duplicateBtn_{"Duplicate"};
    juce::TextButton deleteBtn_{"Delete"};
    juce::TextButton upBtn_{"Move Up"};
    juce::TextButton downBtn_{"Move Down"};
    juce::TextButton previewBtn_{"Preview Recall"};
    juce::TextButton dropStaleBtn_{"Drop Stale Values"};
    juce::TextButton saveBtn_{"Save As..."};
    juce::TextButton openBtn_{"Open..."};
    juce::TextButton importBtn_{"Import Folder..."};
    juce::TextButton revealBtn_{"Reveal in Explorer"};

    std::unique_ptr<juce::FileChooser> fileChooser_;
    juce::Rectangle<int> cardBounds_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(FactoryPresetBankDialog)
};

} // namespace plugit::editor
