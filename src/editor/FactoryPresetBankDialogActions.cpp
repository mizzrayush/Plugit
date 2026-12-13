#include "plugit/editor/FactoryPresetBankDialog.h"
#include <nlohmann/json.hpp>
#include <algorithm>

// Phase 7 Section B2 (tasks 7.22 - 7.29): the authoring actions. Every action
// edits the working copy, then commits the whole bank as one undo step.

namespace plugit::editor {

namespace {

std::string trimmed(const juce::String& s)
{
    return s.trim().toStdString();
}

} // namespace

std::string FactoryPresetBankDialog::uniquePresetId() const
{
    int n = static_cast<int>(working_.size()) + 1;
    std::string id = "preset_" + std::to_string(n);
    while (working_.findById(id) != nullptr) {
        ++n;
        id = "preset_" + std::to_string(n);
    }
    return id;
}

bool FactoryPresetBankDialog::captureCurrentState(const std::string& name, const std::string& category)
{
    lastError_.clear();
    if (name.empty()) {
        lastError_ = "Preset name must not be empty.";
        updateHeader();
        return false;
    }
    if (working_.size() >= model::kMaxFactoryPresets) {
        lastError_ = "The bank already holds the maximum of "
            + std::to_string(model::kMaxFactoryPresets) + " presets.";
        updateHeader();
        return false;
    }

    model::FactoryPresetSpec spec;
    std::string author;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        const auto& doc = processor_.patchDocument();
        (void)model::captureFactoryPreset(doc, spec);
        const auto& company = doc.exportConfig().companyName;
        const auto& metaAuthor = doc.meta().author;
        author = !company.empty() ? company : (!metaAuthor.empty() ? metaAuthor : "Plugit Factory");
    }
    spec.id = uniquePresetId();
    spec.name = name;
    spec.category = category.empty() ? "Init" : category;
    spec.author = std::move(author);
    spec.includeInExport = true;

    std::string err;
    if (!working_.addPreset(std::move(spec), &err)) {
        lastError_ = err;
        updateHeader();
        return false;
    }
    // Default rule: the first preset becomes the default only when none is set.
    if (working_.defaultPresetIndex() == model::kDefaultPresetIndexHostWins && working_.size() == 1)
        (void)working_.setDefaultPresetIndex(0);

    commitAndRefresh("Capture Factory Preset");
    selectRow(static_cast<int>(working_.size()) - 1);
    return true;
}

bool FactoryPresetBankDialog::renameSelected(const std::string& newName)
{
    lastError_.clear();
    const auto* preset = selectedPreset();
    if (preset == nullptr)
        return false;
    if (preset->name == newName)
        return true;
    std::string err;
    if (!working_.renamePreset(preset->id, newName, &err)) {
        lastError_ = err;
        updateHeader();
        return false;
    }
    const int row = selectedRow_;
    commitAndRefresh("Rename Factory Preset");
    selectRow(row);
    return true;
}

bool FactoryPresetBankDialog::setSelectedCategory(const std::string& category)
{
    lastError_.clear();
    auto* preset = (selectedRow_ >= 0 && static_cast<size_t>(selectedRow_) < working_.size())
        ? working_.findMutableById(working_.presets()[static_cast<size_t>(selectedRow_)].id)
        : nullptr;
    if (preset == nullptr)
        return false;
    if (category.empty()) {
        lastError_ = "Category must not be empty.";
        updateHeader();
        return false;
    }
    if (preset->category == category)
        return true;
    preset->category = category;
    const int row = selectedRow_;
    commitAndRefresh("Change Factory Preset Category");
    selectRow(row);
    return true;
}

bool FactoryPresetBankDialog::duplicateSelected()
{
    lastError_.clear();
    const auto* preset = selectedPreset();
    if (preset == nullptr)
        return false;
    const std::string id = uniquePresetId();
    std::string err;
    if (!working_.duplicatePreset(preset->id, id, preset->name + " Copy", &err)) {
        lastError_ = err;
        updateHeader();
        return false;
    }
    commitAndRefresh("Duplicate Factory Preset");
    selectRow(working_.indexOfId(id));
    return true;
}

bool FactoryPresetBankDialog::deleteSelected()
{
    lastError_.clear();
    const auto* preset = selectedPreset();
    if (preset == nullptr)
        return false;
    std::string err;
    if (!working_.removePreset(preset->id, &err)) {
        lastError_ = err;
        updateHeader();
        return false;
    }
    commitAndRefresh("Delete Factory Preset");
    selectRow(std::min(selectedRow_, static_cast<int>(working_.size()) - 1));
    return true;
}

bool FactoryPresetBankDialog::moveSelected(int delta)
{
    lastError_.clear();
    const auto* preset = selectedPreset();
    if (preset == nullptr)
        return false;
    const int target = selectedRow_ + delta;
    if (target < 0 || target >= static_cast<int>(working_.size()))
        return false;
    std::string err;
    if (!working_.movePreset(preset->id, static_cast<size_t>(target), &err)) {
        lastError_ = err;
        updateHeader();
        return false;
    }
    commitAndRefresh("Reorder Factory Presets");
    selectRow(target);
    return true;
}

bool FactoryPresetBankDialog::setSelectedDefault()
{
    lastError_.clear();
    const auto* preset = selectedPreset();
    if (preset == nullptr)
        return false;
    const std::string id = preset->id;
    std::string err;
    bool ok = false;
    if (defaultToggle_.getToggleState())
        ok = working_.setDefault(id, &err);
    else
        ok = working_.setDefaultPresetIndex(model::kDefaultPresetIndexHostWins, &err);
    if (!ok) {
        lastError_ = err;
        updateHeader();
        return false;
    }
    const int row = selectedRow_;
    commitAndRefresh("Set Default Factory Preset");
    selectRow(row);
    return true;
}

bool FactoryPresetBankDialog::setSelectedIncludeInExport(bool include)
{
    lastError_.clear();
    auto* preset = (selectedRow_ >= 0 && static_cast<size_t>(selectedRow_) < working_.size())
        ? working_.findMutableById(working_.presets()[static_cast<size_t>(selectedRow_)].id)
        : nullptr;
    if (preset == nullptr)
        return false;
    if (preset->includeInExport == include)
        return true;
    preset->includeInExport = include;
    const int row = selectedRow_;
    commitAndRefresh(include ? "Include Preset in Export" : "Exclude Preset from Export");
    selectRow(row);
    return true;
}

bool FactoryPresetBankDialog::dropStaleValues()
{
    lastError_.clear();
    size_t dropped = 0;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        dropped = model::dropStaleFactoryPresetValues(working_, processor_.patchDocument());
    }
    if (dropped == 0)
        return false;
    commitAndRefresh("Drop Stale Factory Preset Values");
    return true;
}

bool FactoryPresetBankDialog::saveBankToFile(const std::filesystem::path& path)
{
    lastError_.clear();
    std::string err;
    if (!model::FactoryPresetBankCodec::save(working_, path, &err)) {
        lastError_ = err;
        updateHeader();
        return false;
    }
    lastBankFilePath_ = path;
    updateHeader();
    return true;
}

bool FactoryPresetBankDialog::loadBankFromFile(const std::filesystem::path& path)
{
    lastError_.clear();
    model::FactoryPresetBank loaded;
    std::string err;
    if (!model::FactoryPresetBankCodec::load(path, loaded, &err)) {
        lastError_ = err;
        updateHeader();
        return false;
    }
    lastBankFilePath_ = path;
    working_ = std::move(loaded);
    commitAndRefresh("Open Factory Preset Bank");
    selectRow(working_.empty() ? -1 : 0);
    return true;
}

model::FactoryPresetImportReport FactoryPresetBankDialog::importFolder(const std::filesystem::path& folder)
{
    lastError_.clear();
    auto report = model::importFactoryPresetsFromFolder(folder, working_, true);
    if (report.imported > 0)
        commitAndRefresh("Import Factory Presets");
    else if (report.filesRead == 0)
        lastError_ = "No .plugfactorybank, .plugmprst or .plugpreset files in that folder.";
    updateHeader();
    return report;
}

bool FactoryPresetBankDialog::previewSelected()
{
    lastError_.clear();
    const auto* preset = selectedPreset();
    if (preset == nullptr)
        return false;

    model::FactoryPresetApplyReport apply;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        auto& doc = processor_.patchDocument();
        if (previewSnapshotJson_.empty())
            previewSnapshotJson_ = doc.toJson().dump();
        // 7.24: recall into the live patch without closing the dialog. Esc restores
        // the snapshot captured here.
        apply = model::applyFactoryPreset(*preset, doc);
    }
    processor_.recompileGraph();
    statusLabel_.setText(juce::String("Preview: ") + juce::String(preset->name)
                             + (apply.allApplied() ? "" : "  (some values missing in this graph)"),
                         juce::dontSendNotification);
    return true;
}

// ------------------------------------------------------------------ prompts

void FactoryPresetBankDialog::promptCapture()
{
    auto* aw = new juce::AlertWindow("Capture Current State",
                                     "Snapshots every exposed parameter and front panel widget value.",
                                     juce::AlertWindow::NoIcon);
    aw->addTextEditor("name", "New Preset", "Preset Name:");
    aw->addTextEditor("cat", "Init", "Category:");
    aw->addButton("Capture", 1, juce::KeyPress(juce::KeyPress::returnKey));
    aw->addButton("Cancel", 0, juce::KeyPress(juce::KeyPress::escapeKey));
    juce::Component::SafePointer<FactoryPresetBankDialog> safeThis(this);
    aw->enterModalState(true, juce::ModalCallbackFunction::create([safeThis, aw](int r) {
        std::unique_ptr<juce::AlertWindow> cleanup(aw);
        if (r != 1 || !safeThis)
            return;
        (void)safeThis->captureCurrentState(trimmed(aw->getTextEditorContents("name")),
                                            trimmed(aw->getTextEditorContents("cat")));
    }));
}

void FactoryPresetBankDialog::promptRename()
{
    const auto* preset = selectedPreset();
    if (preset == nullptr)
        return;
    auto* aw = new juce::AlertWindow("Rename Preset", "New preset name:", juce::AlertWindow::NoIcon);
    aw->addTextEditor("name", preset->name, "Name:");
    aw->addButton("Rename", 1, juce::KeyPress(juce::KeyPress::returnKey));
    aw->addButton("Cancel", 0, juce::KeyPress(juce::KeyPress::escapeKey));
    juce::Component::SafePointer<FactoryPresetBankDialog> safeThis(this);
    aw->enterModalState(true, juce::ModalCallbackFunction::create([safeThis, aw](int r) {
        std::unique_ptr<juce::AlertWindow> cleanup(aw);
        if (r != 1 || !safeThis)
            return;
        (void)safeThis->renameSelected(trimmed(aw->getTextEditorContents("name")));
    }));
}

void FactoryPresetBankDialog::promptCategory()
{
    const auto* preset = selectedPreset();
    if (preset == nullptr)
        return;
    auto* aw = new juce::AlertWindow("Preset Category", "Category shown in the exported plugin:",
                                     juce::AlertWindow::NoIcon);
    aw->addTextEditor("cat", preset->category, "Category:");
    aw->addButton("Apply", 1, juce::KeyPress(juce::KeyPress::returnKey));
    aw->addButton("Cancel", 0, juce::KeyPress(juce::KeyPress::escapeKey));
    juce::Component::SafePointer<FactoryPresetBankDialog> safeThis(this);
    aw->enterModalState(true, juce::ModalCallbackFunction::create([safeThis, aw](int r) {
        std::unique_ptr<juce::AlertWindow> cleanup(aw);
        if (r != 1 || !safeThis)
            return;
        (void)safeThis->setSelectedCategory(trimmed(aw->getTextEditorContents("cat")));
    }));
}

void FactoryPresetBankDialog::promptSaveAs()
{
    fileChooser_ = std::make_unique<juce::FileChooser>(
        "Save Factory Preset Bank",
        juce::File::getSpecialLocation(juce::File::userDocumentsDirectory)
            .getChildFile("PlugitFactoryBank.plugfactorybank"),
        "*" + juce::String(model::kFactoryPresetBankExtension));
    juce::Component::SafePointer<FactoryPresetBankDialog> safeThis(this);
    fileChooser_->launchAsync(juce::FileBrowserComponent::saveMode
                                  | juce::FileBrowserComponent::canSelectFiles
                                  | juce::FileBrowserComponent::warnAboutOverwriting,
                              [safeThis](const juce::FileChooser& fc) {
                                  if (!safeThis)
                                      return;
                                  const auto file = fc.getResult();
                                  if (file == juce::File{})
                                      return;
                                  (void)safeThis->saveBankToFile(
                                      std::filesystem::path(file.getFullPathName().toStdString()));
                              });
}

void FactoryPresetBankDialog::promptOpen()
{
    fileChooser_ = std::make_unique<juce::FileChooser>(
        "Open Factory Preset Bank",
        juce::File::getSpecialLocation(juce::File::userDocumentsDirectory),
        "*" + juce::String(model::kFactoryPresetBankExtension));
    juce::Component::SafePointer<FactoryPresetBankDialog> safeThis(this);
    fileChooser_->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                              [safeThis](const juce::FileChooser& fc) {
                                  if (!safeThis)
                                      return;
                                  const auto file = fc.getResult();
                                  if (file == juce::File{})
                                      return;
                                  (void)safeThis->loadBankFromFile(
                                      std::filesystem::path(file.getFullPathName().toStdString()));
                              });
}

void FactoryPresetBankDialog::promptImportFolder()
{
    fileChooser_ = std::make_unique<juce::FileChooser>(
        "Import Presets from Folder",
        juce::File::getSpecialLocation(juce::File::userDocumentsDirectory), juce::String{});
    fileChooser_->launchAsync(juce::FileBrowserComponent::openMode
                                  | juce::FileBrowserComponent::canSelectDirectories,
                              [safeThis = juce::Component::SafePointer<FactoryPresetBankDialog>(this)](
                                  const juce::FileChooser& fc) {
                                  if (!safeThis)
                                      return;
                                  const auto file = fc.getResult();
                                  if (file == juce::File{})
                                      return;
                                  const auto report = safeThis->importFolder(
                                      std::filesystem::path(file.getFullPathName().toStdString()));
                                  juce::String msg = juce::String(report.imported) + " imported, "
                                      + juce::String(report.skipped) + " skipped.";
                                  if (!report.lines.empty())
                                      msg += "\n" + juce::String(report.lines.front());
                                  juce::AlertWindow::showMessageBoxAsync(
                                      juce::MessageBoxIconType::InfoIcon, "Factory Preset Import", msg);
                              });
}

} // namespace plugit::editor
