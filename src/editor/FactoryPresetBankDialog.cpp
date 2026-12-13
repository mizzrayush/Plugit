#include "plugit/editor/FactoryPresetBankDialog.h"
#include "plugit/editor/PlugitLookAndFeel.h"
#include <algorithm>
#include <cmath>

namespace plugit::editor {

namespace {

constexpr int kRowHeight = 30;

void styleEditor(juce::TextEditor& ed)
{
    ed.setColour(juce::TextEditor::backgroundColourId, theme::live(ThemeToken::Background));
    ed.setColour(juce::TextEditor::textColourId, theme::live(ThemeToken::InterfaceText));
    ed.setColour(juce::TextEditor::outlineColourId, theme::live(ThemeToken::Borders));
    ed.setFont(juce::FontOptions(12.5f));
}

void styleLabel(juce::Label& label)
{
    label.setColour(juce::Label::textColourId, theme::live(ThemeToken::SecondaryText));
    label.setFont(juce::FontOptions(11.5f));
}

} // namespace

FactoryPresetBankDialog::FactoryPresetBankDialog(runtime::PlugitAudioProcessor& processor)
    : processor_(processor)
{
    titleLabel_.setText("FACTORY PRESETS  -  BAKED INTO THE EXPORTED PLUGIN", juce::dontSendNotification);
    titleLabel_.setColour(juce::Label::textColourId, theme::live(ThemeToken::MainAccent));
    titleLabel_.setFont(juce::FontOptions(15.0f, juce::Font::bold));
    addAndMakeVisible(titleLabel_);

    hintLabel_.setText("An exported plugin keeps one fixed graph, so a preset is exposed parameter "
                       "values and front panel widget state only.",
                       juce::dontSendNotification);
    styleLabel(hintLabel_);
    addAndMakeVisible(hintLabel_);

    statusLabel_.setColour(juce::Label::textColourId, theme::live(ThemeToken::SecondaryText));
    statusLabel_.setFont(juce::FontOptions(11.5f));
    addAndMakeVisible(statusLabel_);

    styleLabel(nameLabel_);
    styleLabel(categoryLabel_);
    styleLabel(defaultLabel_);
    nameLabel_.setText("Name", juce::dontSendNotification);
    categoryLabel_.setText("Category", juce::dontSendNotification);
    defaultLabel_.setText("Default", juce::dontSendNotification);
    addAndMakeVisible(nameLabel_);
    addAndMakeVisible(categoryLabel_);
    addAndMakeVisible(defaultLabel_);

    styleEditor(nameEdit_);
    styleEditor(categoryEdit_);
    nameEdit_.onReturnKey = [this]() { (void)renameSelected(nameEdit_.getText().toStdString()); };
    nameEdit_.onFocusLost = [this]() { (void)renameSelected(nameEdit_.getText().toStdString()); };
    categoryEdit_.onReturnKey = [this]() { (void)setSelectedCategory(categoryEdit_.getText().toStdString()); };
    categoryEdit_.onFocusLost = [this]() { (void)setSelectedCategory(categoryEdit_.getText().toStdString()); };
    addAndMakeVisible(nameEdit_);
    addAndMakeVisible(categoryEdit_);

    defaultToggle_.onClick = [this]() { (void)setSelectedDefault(); };
    includeToggle_.onClick = [this]() {
        (void)setSelectedIncludeInExport(includeToggle_.getToggleState());
    };
    addAndMakeVisible(defaultToggle_);
    addAndMakeVisible(includeToggle_);

    listBox_.setModel(this);
    listBox_.setRowHeight(kRowHeight);
    listBox_.setColour(juce::ListBox::backgroundColourId, juce::Colour(0xff0d1117));
    listBox_.setColour(juce::ListBox::outlineColourId, juce::Colour(0xff30363d));
    listBox_.setOutlineThickness(1);
    listBox_.setMultipleSelectionEnabled(false);
    addAndMakeVisible(listBox_);

    auto setupButton = [this](juce::TextButton& btn, juce::Colour colour) {
        btn.setColour(juce::TextButton::buttonColourId, colour);
        btn.setColour(juce::TextButton::textColourOffId, juce::Colour(0xffc9d1d9));
        addAndMakeVisible(btn);
    };
    setupButton(captureBtn_, juce::Colour(0xff1f6feb));
    setupButton(renameBtn_, juce::Colour(0xff21262d));
    setupButton(categoryBtn_, juce::Colour(0xff21262d));
    setupButton(duplicateBtn_, juce::Colour(0xff21262d));
    setupButton(deleteBtn_, juce::Colour(0xffb91c1c));
    setupButton(upBtn_, juce::Colour(0xff21262d));
    setupButton(downBtn_, juce::Colour(0xff21262d));
    setupButton(previewBtn_, juce::Colour(0xff21262d));
    setupButton(dropStaleBtn_, juce::Colour(0xff21262d));
    setupButton(saveBtn_, juce::Colour(0xff21262d));
    setupButton(openBtn_, juce::Colour(0xff21262d));
    setupButton(importBtn_, juce::Colour(0xff21262d));
    setupButton(revealBtn_, juce::Colour(0xff21262d));
    setupButton(closeBtn_, juce::Colour(0xff238636));

    captureBtn_.onClick = [this]() { promptCapture(); };
    renameBtn_.onClick = [this]() { promptRename(); };
    categoryBtn_.onClick = [this]() { promptCategory(); };
    duplicateBtn_.onClick = [this]() { (void)duplicateSelected(); };
    deleteBtn_.onClick = [this]() { (void)deleteSelected(); };
    upBtn_.onClick = [this]() { (void)moveSelected(-1); };
    downBtn_.onClick = [this]() { (void)moveSelected(1); };
    previewBtn_.onClick = [this]() { (void)previewSelected(); };
    dropStaleBtn_.onClick = [this]() { (void)dropStaleValues(); };
    saveBtn_.onClick = [this]() { promptSaveAs(); };
    openBtn_.onClick = [this]() { promptOpen(); };
    importBtn_.onClick = [this]() { promptImportFolder(); };
    revealBtn_.onClick = [this]() {
        const auto target = revealTargetPath();
        if (!target.empty())
            juce::File(target.string()).revealToUser();
    };
    closeBtn_.onClick = [this]() { confirmClose(); };

    reloadBank();
}

FactoryPresetBankDialog::~FactoryPresetBankDialog()
{
    if (!previewSnapshotJson_.empty())
        cancelPreview();
}

void FactoryPresetBankDialog::reloadBank()
{
    std::lock_guard<std::mutex> lock(processor_.modelMutex());
    working_ = processor_.patchDocument().exportFactoryBank();
    savedSerialized_ = model::FactoryPresetBankCodec::serialize(working_);
    stale_ = model::findStaleFactoryPresetValues(working_, processor_.patchDocument());
    listBox_.updateContent();
    updateButtons();
    updateHeader();
    repaint();
}

bool FactoryPresetBankDialog::hasUnsavedChanges() const
{
    return model::FactoryPresetBankCodec::serialize(working_) != savedSerialized_;
}

bool FactoryPresetBankDialog::commit(const char* description)
{
    std::lock_guard<std::mutex> lock(processor_.modelMutex());
    processor_.patchDocument().setExportFactoryBank(working_, true);
    (void)description;
    return true;
}

void FactoryPresetBankDialog::commitAndRefresh(const char* description)
{
    commit(description);
    savedSerialized_ = model::FactoryPresetBankCodec::serialize(working_);
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        stale_ = model::findStaleFactoryPresetValues(working_, processor_.patchDocument());
    }
    listBox_.updateContent();
    updateButtons();
    updateHeader();
    repaint();
    if (onBankChanged)
        onBankChanged();
}

void FactoryPresetBankDialog::refreshAfterEdit(int selectRowIndex)
{
    listBox_.updateContent();
    if (selectRowIndex >= 0 && selectRowIndex < static_cast<int>(working_.size()))
        selectRow(selectRowIndex);
    updateButtons();
    updateHeader();
    repaint();
}

void FactoryPresetBankDialog::updateHeader()
{
    std::string text = std::to_string(working_.size()) + " preset(s)";
    if (!working_.empty())
        text += ", " + std::to_string(model::FactoryPresetBankCodec::serialize(working_).size()) + " bytes";
    if (stale_.any()) {
        text += "   |   " + std::to_string(stale_.staleParamValues + stale_.staleWidgetValues)
            + " stale value(s) in " + std::to_string(stale_.presetIds.size()) + " preset(s)";
    }
    if (!lastError_.empty())
        text += "   |   " + lastError_;
    statusLabel_.setText(text, juce::dontSendNotification);
    statusLabel_.setColour(juce::Label::textColourId,
                           stale_.any() || !lastError_.empty() ? theme::live(ThemeToken::MainAccent)
                                                              : theme::live(ThemeToken::SecondaryText));
}

const model::FactoryPresetSpec* FactoryPresetBankDialog::selectedPreset() const
{
    if (selectedRow_ < 0 || static_cast<size_t>(selectedRow_) >= working_.size())
        return nullptr;
    return &working_.presets()[static_cast<size_t>(selectedRow_)];
}

void FactoryPresetBankDialog::selectRow(int row)
{
    selectedRow_ = (row >= 0 && row < static_cast<int>(working_.size())) ? row : -1;
    listBox_.selectRow(selectedRow_);
    updateButtons();
}

void FactoryPresetBankDialog::updateButtons()
{
    const bool has = selectedPreset() != nullptr;
    renameBtn_.setEnabled(has);
    categoryBtn_.setEnabled(has);
    duplicateBtn_.setEnabled(has && working_.size() < model::kMaxFactoryPresets);
    deleteBtn_.setEnabled(has);
    upBtn_.setEnabled(has && selectedRow_ > 0);
    downBtn_.setEnabled(has && selectedRow_ + 1 < static_cast<int>(working_.size()));
    previewBtn_.setEnabled(has);
    defaultToggle_.setEnabled(has);
    includeToggle_.setEnabled(has);
    dropStaleBtn_.setEnabled(stale_.any());
    captureBtn_.setEnabled(working_.size() < model::kMaxFactoryPresets);
    if (const auto* preset = selectedPreset()) {
        if (!nameEdit_.hasKeyboardFocus(true))
            nameEdit_.setText(preset->name, juce::dontSendNotification);
        if (!categoryEdit_.hasKeyboardFocus(true))
            categoryEdit_.setText(preset->category, juce::dontSendNotification);
        defaultToggle_.setToggleState(preset->isDefault, juce::dontSendNotification);
        includeToggle_.setToggleState(preset->includeInExport, juce::dontSendNotification);
    } else {
        nameEdit_.clear();
        categoryEdit_.clear();
        defaultToggle_.setToggleState(false, juce::dontSendNotification);
        includeToggle_.setToggleState(false, juce::dontSendNotification);
    }
}

std::filesystem::path FactoryPresetBankDialog::revealTargetPath() const
{
    std::error_code ec;
    if (!lastBankFilePath_.empty() && std::filesystem::exists(lastBankFilePath_, ec))
        return lastBankFilePath_;
    const auto fallback = juce::File::getSpecialLocation(juce::File::userDocumentsDirectory)
                              .getChildFile("PlugitExports");
    return std::filesystem::path(fallback.getFullPathName().toStdString());
}

void FactoryPresetBankDialog::cancelPreview()
{
    if (previewSnapshotJson_.empty())
        return;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        auto& doc = processor_.patchDocument();
        auto snapshot = nlohmann::json::parse(previewSnapshotJson_, nullptr, false);
        if (!snapshot.is_discarded())
            (void)doc.fromJson(snapshot, processor_.registry());
        previewSnapshotJson_.clear();
    }
    processor_.recompileGraph();
    reloadBank();
}

void FactoryPresetBankDialog::confirmClose()
{
    if (!hasUnsavedChanges() && previewSnapshotJson_.empty()) {
        if (onClose)
            onClose();
        return;
    }
    auto* aw = new juce::AlertWindow("Unsaved Factory Preset Edits",
                                     "The bank has active preview or unsaved edits. Close and discard?",
                                     juce::AlertWindow::WarningIcon);
    aw->addButton("Close", 1, juce::KeyPress(juce::KeyPress::returnKey));
    aw->addButton("Keep Editing", 0, juce::KeyPress(juce::KeyPress::escapeKey));
    juce::Component::SafePointer<FactoryPresetBankDialog> safeThis(this);
    aw->enterModalState(true, juce::ModalCallbackFunction::create([safeThis, aw](int r) {
        std::unique_ptr<juce::AlertWindow> cleanup(aw);
        if (r != 1 || !safeThis)
            return;
        safeThis->cancelPreview();
        if (safeThis->onClose)
            safeThis->onClose();
    }));
}

bool FactoryPresetBankDialog::keyPressed(const juce::KeyPress& key)
{
    if (key == juce::KeyPress::escapeKey) {
        cancelPreview();
        confirmClose();
        return true;
    }
    return false;
}

int FactoryPresetBankDialog::getNumRows()
{
    return static_cast<int>(working_.size());
}

void FactoryPresetBankDialog::paintListBoxItem(int row, juce::Graphics& g, int width, int height, bool selected)
{
    if (row < 0 || static_cast<size_t>(row) >= working_.size())
        return;
    const auto& preset = working_.presets()[static_cast<size_t>(row)];
    g.fillAll(selected ? juce::Colour(0xff1f6feb).withAlpha(0.28f)
                       : (row % 2 == 0 ? juce::Colour(0xff0f172a) : juce::Colour(0xff131d33)));

    g.setColour(preset.isDefault ? juce::Colour(0xfffbbf24) : juce::Colour(0xff475569));
    g.setFont(juce::FontOptions(11.0f));
    g.drawText(preset.isDefault ? "*" : "-", 6, 0, 14, height, juce::Justification::centred);

    g.setColour(juce::Colour(0xffe2e8f0));
    g.setFont(juce::FontOptions(12.0f, juce::Font::bold));
    const int nameW = std::max(60, width - 210);
    g.drawText(preset.name, 24, 0, nameW, height, juce::Justification::centredLeft, true);

    g.setColour(juce::Colour(0xff94a3b8));
    g.setFont(juce::FontOptions(10.5f));
    g.drawText(preset.category, width - 186, 0, 92, height, juce::Justification::centredRight, true);
    g.drawText("order " + juce::String(preset.order), width - 92, 0, 52, height,
               juce::Justification::centredRight, true);

    g.setColour(preset.includeInExport ? juce::Colour(0xff34d399) : juce::Colour(0xff64748b));
    g.drawText(preset.includeInExport ? "IN" : "OUT", width - 38, 0, 32, height,
               juce::Justification::centredRight);
}

juce::var FactoryPresetBankDialog::getDragSourceDescription(const juce::SparseSet<int>& rows)
{
    if (rows.size() != 1)
        return {};
    const int row = rows[0];
    if (row < 0 || static_cast<size_t>(row) >= working_.size())
        return {};
    return juce::String(working_.presets()[static_cast<size_t>(row)].id);
}

bool FactoryPresetBankDialog::isInterestedInDragSource(const SourceDetails& details)
{
    return details.description.toString().isNotEmpty();
}

void FactoryPresetBankDialog::itemDropped(const SourceDetails& details)
{
    const auto pos = listBox_.getLocalPoint(this, details.localPosition);
    const int row = listBox_.getRowContainingPosition(pos.x, pos.y);
    moveRowTo(details.description.toString().toStdString(), row);
}

void FactoryPresetBankDialog::moveRowTo(const std::string& id, int insertIndex)
{
    if (id.empty())
        return;
    const int from = working_.indexOfId(id);
    if (from < 0 || insertIndex < 0)
        return;
    int target = insertIndex;
    if (target > from)
        --target;
    target = std::clamp(target, 0, static_cast<int>(working_.size()) - 1);
    std::string err;
    if (!working_.movePreset(id, static_cast<size_t>(target), &err)) {
        lastError_ = err;
        updateHeader();
        return;
    }
    commitAndRefresh("Reorder Factory Presets");
    selectRow(target);
}

void FactoryPresetBankDialog::selectedRowsChanged(int lastRowSelected)
{
    selectedRow_ = lastRowSelected;
    updateButtons();
}

void FactoryPresetBankDialog::listBoxItemDoubleClicked(int row, const juce::MouseEvent&)
{
    selectRow(row);
    (void)previewSelected();
}

void FactoryPresetBankDialog::paint(juce::Graphics& g)
{
    g.fillAll(juce::Colour(0xe6040914));
    cardBounds_ = getLocalBounds().reduced(12);
    g.setColour(juce::Colour(0xff0b1220));
    g.fillRoundedRectangle(cardBounds_.toFloat(), 10.0f);
    g.setColour(juce::Colour(0xff38bdf8).withAlpha(0.42f));
    g.drawRoundedRectangle(cardBounds_.toFloat(), 10.0f, 1.2f);
}

void FactoryPresetBankDialog::resized()
{
    auto area = cardBounds_.reduced(18);
    if (area.getWidth() < 420 || area.getHeight() < 320)
        return;

    auto top = area.removeFromTop(24);
    closeBtn_.setBounds(top.removeFromRight(80));
    top.removeFromRight(8);
    titleLabel_.setBounds(top);

    hintLabel_.setBounds(area.removeFromTop(18));
    statusLabel_.setBounds(area.removeFromTop(20));
    area.removeFromTop(4);

    auto footer = area.removeFromBottom(96);
    area.removeFromBottom(6);

    auto editRow = footer.removeFromTop(26);
    nameLabel_.setBounds(editRow.removeFromLeft(58));
    nameEdit_.setBounds(editRow.removeFromLeft(200));
    editRow.removeFromLeft(8);
    categoryLabel_.setBounds(editRow.removeFromLeft(62));
    categoryEdit_.setBounds(editRow.removeFromLeft(150));
    editRow.removeFromLeft(10);
    includeToggle_.setBounds(editRow.removeFromLeft(130));

    footer.removeFromTop(6);
    auto toggleRow = footer.removeFromTop(24);
    defaultToggle_.setBounds(toggleRow.removeFromLeft(150));
    toggleRow.removeFromLeft(8);
    saveBtn_.setBounds(toggleRow.removeFromLeft(90));
    toggleRow.removeFromLeft(6);
    openBtn_.setBounds(toggleRow.removeFromLeft(80));
    toggleRow.removeFromLeft(6);
    importBtn_.setBounds(toggleRow.removeFromLeft(120));
    toggleRow.removeFromLeft(6);
    revealBtn_.setBounds(toggleRow.removeFromLeft(140));

    footer.removeFromTop(6);
    auto actionRow = footer.removeFromTop(26);
    auto place = [&actionRow](juce::TextButton& b, int w, int gap) {
        if (actionRow.getWidth() < w)
            return;
        b.setBounds(actionRow.removeFromLeft(w));
        actionRow.removeFromLeft(gap);
    };
    place(captureBtn_, 150, 6);
    place(renameBtn_, 72, 6);
    place(categoryBtn_, 88, 6);
    place(duplicateBtn_, 78, 6);
    place(deleteBtn_, 66, 6);
    place(upBtn_, 74, 4);
    place(downBtn_, 84, 6);
    place(previewBtn_, 108, 6);
    place(dropStaleBtn_, 124, 0);

    auto right = area.removeFromRight(0);
    listBox_.setBounds(area);
    juce::ignoreUnused(right);
}

} // namespace plugit::editor
