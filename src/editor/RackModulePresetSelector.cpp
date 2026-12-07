#include "plugit/editor/RackModulePresetSelector.h"
#include "plugit/editor/PlugitLookAndFeel.h"
#include <algorithm>
#include <cctype>

namespace plugit::editor {
namespace {

std::string toLowerAscii(std::string s)
{
    for (char& ch : s)
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return s;
}

} // namespace

RackModulePresetSelector::RackModulePresetSelector(
    runtime::PlugitAudioProcessor& processor,
    std::filesystem::path libraryRoot)
    : processor_(processor)
    , libraryRoot_(libraryRoot.empty()
                       ? std::filesystem::path(juce::File::getSpecialLocation(
                             juce::File::userApplicationDataDirectory).getChildFile("Plugit/ModulePresets").getFullPathName().toStdString())
                       : std::move(libraryRoot))
{
    titleLbl_.setFont(juce::FontOptions(13.5f, juce::Font::bold));
    titleLbl_.setColour(juce::Label::textColourId, theme::live(ThemeToken::MainAccent));
    addAndMakeVisible(titleLbl_);

    searchBox_.setTextToShowWhenEmpty(
        "Search " + juce::String(model::FactoryModuleLibrary6B::allSpecs().size()) + " factory modules or tags...",
        juce::Colour(theme::kTextMuted));
    searchBox_.onTextChange = [this]() { setSearchText(searchBox_.getText().toStdString()); };
    addAndMakeVisible(searchBox_);

    categoryBox_.addItem("All Categories", 1);
    std::vector<std::string> cats;
    for (const auto& sp : model::FactoryModuleLibrary6B::allSpecs()) {
        if (std::find(cats.begin(), cats.end(), sp.category) == cats.end())
            cats.push_back(sp.category);
    }
    int itemId = 2;
    for (const auto& c : cats)
        categoryBox_.addItem(c, itemId++);
    categoryBox_.setSelectedId(1, juce::dontSendNotification);
    categoryBox_.onChange = [this]() {
        const int idx = categoryBox_.getSelectedId();
        setCategoryFilter(idx <= 1 ? "All" : categoryBox_.getText().toStdString());
    };
    addAndMakeVisible(categoryBox_);

    insertBtn_.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff0f4c5c));
    insertBtn_.setColour(juce::TextButton::textColourOffId, juce::Colours::white);
    insertBtn_.onClick = [this]() {
        if (!selectedSpecId_.empty() && onInsertFactoryModule)
            onInsertFactoryModule(selectedSpecId_);
    };
    addAndMakeVisible(insertBtn_);

    refreshBtn_.onClick = [this]() { refreshModulesAndPresets(); };
    addAndMakeVisible(refreshBtn_);

    statusLbl_.setFont(juce::FontOptions(11.5f));
    statusLbl_.setColour(juce::Label::textColourId, theme::live(ThemeToken::SecondaryText));
    addAndMakeVisible(statusLbl_);

    setSize(680, 440);
    refreshModulesAndPresets();
}

void RackModulePresetSelector::setLibraryRoot(std::filesystem::path root)
{
    libraryRoot_ = std::move(root);
    scanPresetsForSelection();
    repaint();
}

void RackModulePresetSelector::setCategoryFilter(std::string category)
{
    categoryFilter_ = category.empty() ? "All" : std::move(category);
    rebuildFilteredList();
    repaint();
}

void RackModulePresetSelector::setSearchText(std::string query)
{
    searchQuery_ = std::move(query);
    rebuildFilteredList();
    repaint();
}

void RackModulePresetSelector::refreshModulesAndPresets()
{
    rebuildFilteredList();
    scanPresetsForSelection();
    repaint();
}

bool RackModulePresetSelector::saveActiveNodeAsModulePreset(
    uint64_t nodeId,
    const std::string& presetName,
    std::string* errOut)
{
    std::lock_guard<std::mutex> lock(processor_.modelMutex());
    const auto* nm = processor_.patchDocument().findNode(nodeId);
    if (!nm) {
        if (errOut) *errOut = "Node ID not found in active patch";
        return false;
    }
    const std::string title = nm->label.empty() ? nm->typeId : nm->label;
    const auto dst = model::ModulePackager::resolveModulePresetPath(libraryRoot_, false, title, presetName);
    const bool ok = model::ModulePackager::saveModulePreset(*nm, presetName, dst, errOut);
    if (ok) {
        scanPresetsForSelection();
        repaint();
    }
    return ok;
}

bool RackModulePresetSelector::loadPresetPathToNode(
    uint64_t nodeId,
    const std::filesystem::path& presetFile,
    std::string* errOut)
{
    model::ModulePresetArchive ar;
    if (!model::ModulePackager::loadModulePreset(presetFile, ar, errOut))
        return false;

    bool updated = false;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        auto& doc = processor_.patchDocument();
        for (const auto& [k, v] : ar.params) {
            if (doc.setNodeParam(nodeId, k, v, false))
                updated = true;
        }
        if (auto* nm = doc.findNode(nodeId)) {
            if (!ar.customState.is_null() && ar.customState.is_object())
                nm->state = ar.customState;
            updated = true;
        }
    }
    if (updated) {
        processor_.recompileGraph();
        if (onLoadModulePreset)
            onLoadModulePreset(presetFile);
    }
    return updated;
}

void RackModulePresetSelector::rebuildFilteredList()
{
    filteredSpecs_.clear();
    const std::string qLow = toLowerAscii(searchQuery_);
    for (const auto& sp : model::FactoryModuleLibrary6B::allSpecs()) {
        if (categoryFilter_ != "All" && sp.category != categoryFilter_)
            continue;
        if (!qLow.empty()) {
            std::string hay = sp.id + " " + sp.name + " " + sp.category + " "
                            + sp.primaryNodeTypeId + " " + sp.secondaryNodeTypeId + " " + sp.description;
            for (const auto& t : sp.tags) { hay += ' '; hay += t; }
            if (toLowerAscii(std::move(hay)).find(qLow) == std::string::npos)
                continue;
        }
        filteredSpecs_.push_back(sp);
    }

    if (selectedSpecId_.empty() && !filteredSpecs_.empty())
        selectedSpecId_ = filteredSpecs_.front().id;

    cards_.clear();
    const auto grid = getLocalBounds().reduced(12).withTrimmedTop(76).withTrimmedBottom(28);
    const int cols = std::max(1, grid.getWidth() / 210);
    const int cw = std::max(140, grid.getWidth() / cols);
    const int ch = 64;
    for (size_t i = 0; i < filteredSpecs_.size(); ++i) {
        const int r = static_cast<int>(i) / cols;
        const int c = static_cast<int>(i) % cols;
        CardRect card;
        card.spec = filteredSpecs_[i];
        card.bounds = juce::Rectangle<int>(grid.getX() + c * cw + 3, grid.getY() + r * ch + 3, cw - 6, ch - 6);
        cards_.push_back(std::move(card));
    }

    statusLbl_.setText(
        "Showing " + juce::String(filteredSpecs_.size()) + " / "
            + juce::String(model::FactoryModuleLibrary6B::allSpecs().size())
            + " factory modules  |  Local .plugmprst presets: " + juce::String(visiblePresets_.size()),
        juce::dontSendNotification);
    insertBtn_.setEnabled(!selectedSpecId_.empty());
}

void RackModulePresetSelector::scanPresetsForSelection()
{
    visiblePresets_.clear();
    if (selectedSpecId_.empty())
        return;
    if (const auto* sp = model::FactoryModuleLibrary6B::findSpec(selectedSpecId_))
        visiblePresets_ = model::ModulePackager::scanModulePresetsForTitle(libraryRoot_, sp->name);
}

void RackModulePresetSelector::resized()
{
    auto area = getLocalBounds().reduced(12);
    auto top = area.removeFromTop(26);
    refreshBtn_.setBounds(top.removeFromRight(76));
    top.removeFromRight(6);
    insertBtn_.setBounds(top.removeFromRight(106));
    titleLbl_.setBounds(top);

    area.removeFromTop(6);
    auto filterRow = area.removeFromTop(26);
    categoryBox_.setBounds(filterRow.removeFromRight(170));
    filterRow.removeFromRight(8);
    searchBox_.setBounds(filterRow);

    statusLbl_.setBounds(area.removeFromBottom(22));
    rebuildFilteredList();
}

void RackModulePresetSelector::paint(juce::Graphics& g)
{
    g.fillAll(theme::live(ThemeToken::Background));
    const auto panel = getLocalBounds().toFloat().reduced(6.0f);
    g.setColour(juce::Colour(theme::kBgPanel));
    g.fillRoundedRectangle(panel, 8.0f);

    const auto clip = getLocalBounds().reduced(10).withTrimmedTop(74).withTrimmedBottom(28);
    g.saveState();
    g.reduceClipRegion(clip);
    for (const auto& card : cards_) {
        if (!card.bounds.intersects(clip))
            continue;
        const bool sel = (card.spec.id == selectedSpecId_);
        const auto rf = card.bounds.toFloat();
        g.setColour(sel ? juce::Colour(0xff13384a) : juce::Colour(theme::kBgCard));
        g.fillRoundedRectangle(rf, 6.0f);
        g.setColour(sel ? theme::live(ThemeToken::MainAccent) : theme::live(ThemeToken::Borders).withAlpha(0.55f));
        g.drawRoundedRectangle(rf, 6.0f, sel ? 1.5f : 1.0f);

        g.setColour(theme::live(ThemeToken::InterfaceText));
        g.setFont(juce::FontOptions(12.0f, juce::Font::bold));
        g.drawText(card.spec.name, rf.reduced(8.0f, 5.0f).removeFromTop(18.0f), juce::Justification::centredLeft, true);

        g.setColour(theme::live(ThemeToken::SecondaryText));
        g.setFont(juce::FontOptions(10.5f));
        g.drawText(card.spec.category + " • " + card.spec.primaryNodeTypeId,
                   rf.reduced(8.0f, 5.0f).withTrimmedTop(20.0f).removeFromTop(15.0f),
                   juce::Justification::centredLeft, true);
    }
    g.restoreState();
}

void RackModulePresetSelector::mouseUp(const juce::MouseEvent& e)
{
    for (const auto& card : cards_) {
        if (card.bounds.contains(e.getPosition())) {
            selectedSpecId_ = card.spec.id;
            scanPresetsForSelection();
            if (e.getNumberOfClicks() >= 2 && onInsertFactoryModule)
                onInsertFactoryModule(selectedSpecId_);
            repaint();
            return;
        }
    }
}

} // namespace plugit::editor
